#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Inspect, edit and repair NFSU2 career profiles before/after removing mods.

The profile reader follows the documented 54,966-byte "20CM" layout. It
validates/seals the game's checksums, reports the bank/profile name, detects
cars from car types the stock game does not have, and can strip those cars
plus local mod sidecar files when a mod is removed. Every edit writes a
timestamped backup first and never touches the game installation.

Performance editing works on owned, unlocked career cars only.  It reads the
game's own performance-package table and CarTypeInfo physics block from
`GLOBAL/GLOBALB.BUN` so category changes use the same package conflict rules
and the editor can show physics-based metrics (power, torque, mass, top
speed and rating) instead of package labels.  Missing categories remain
blocked; only categories already owned by a car can be edited.  Automatic
fine-tuning optimization changes only the car's five 41-byte dyno setups and
keeps every performance category/package level as-is.
"""
from __future__ import annotations

import argparse
import copy
import math
import os
import shutil
import struct
import sys
import time
from pathlib import Path

PROFILE_SIZE = 54966
PAYLOAD = 54930
VERSION = 0x10D
PAYLOAD_START = 36
AUTOSAVE = PAYLOAD_START + 50987
PROMPT = PAYLOAD_START + 50988
NAME = PAYLOAD_START + 53761
MONEY = 0xA16A
CAREER_AT = 22596
CAREER_SZ = 2034
CAREER_COUNT = 5
CUSTOM_AT = 1156
CUSTOM_SZ = 1072
CUSTOM_COUNT = 20
PRESET_AT = 32770
PRESET_SZ = 1076
PRESET_COUNT = 6
GARAGE_SIZE = 32 + 5 * 2034
GARAGE_MAGIC = 0x4147324E
GARAGE_VERSION = 1
CARS_PART = 39230
GARAGE_RECORD_AT = 32
GARAGE_RECORD_SZ = 2034
GARAGE_RECORD_COUNT = 5

# Saved career car layout (offsets relative to the 2034-byte record):
#   32..711   170 visual/part slot hashes (0xAA slots, record +0x24)
#   712..859  performance block copied from RideInfo+0x2F0:
#               +0   10 float32 category levels
#               +40  10 dwords unique-part tuning flags (leave untouched)
#               +80  68 installed performance-package bytes
#   860..1064 5 dyno fine-tuning setups of 41 bytes each (only the automatic
#             fine-tuning optimizer changes them; category edits preserve them)
#   1072       locked flag; 1073 owned flag
PERF_OFFSET = 712
PERF_LEVEL_SIZE = 40
PERF_FLAGS_OFFSET = PERF_OFFSET + 40
PERF_FLAGS_SIZE = 40
PERF_PARTS_OFFSET = PERF_OFFSET + 80
PERF_PARTS_SIZE = 68
TUNING_OFFSET = 860
TUNING_SIZE = 5 * 41
TUNING_SLOT_SIZE = 41
LOCKED_OFFSET = 1072
OWNED_OFFSET = 1073

PERF_CATEGORY_NAMES = (
    "Reducción de peso",
    "Transmisión",
    "Óxido nitroso",
    "Motor",
    "Turbo",
    "Suspensión",
    "Frenos",
    "ECU",
    "Neumáticos",
    "Únicos",
)
# Number of effect channels the game averages for each category.
PERF_CHANNELS = (1, 3, 1, 1, 1, 3, 1, 1, 1, 2)
# The game stores five dyno fine-tuning sets in this order (mode labels from
# the game's tuning menu).  Slots 0..4 are URL, Street X, Drift, Drag and
# Circuit respectively.
TUNING_MODE_NAMES = ("URL", "Calle X", "Derrape", "Aceleración", "Circuito")
TUNING_MODE_KEYS = ("url", "street_x", "drift", "drag", "circuit")
# Raw 41-byte setup: 23 signed slider bytes (0x64 = neutral, range 0..200),
# followed by two 9-point torque curves (ECU and turbo, also 0x64 = neutral).
TUNING_PARAM_NAMES = (
    "Muelles delanteros",
    "Muelles traseros",
    "Amortiguadores delanteros",
    "Amortiguadores traseros",
    "Barra estabilizadora delantera",
    "Barra estabilizadora trasera",
    "Inclinación de ruedas delanteras",
    "Altura delantera",
    "Altura trasera",
    "Relación final",
    "1ª marcha",
    "2ª marcha",
    "3ª marcha",
    "4ª marcha",
    "5ª marcha",
    "6ª marcha",
    "Duración del N2O",
    "Par del N2O",
    "Desviación de frenos",
    "Agarre delantero",
    "Agarre trasero",
    "Carga aerodinámica delantera",
    "Carga aerodinámica trasera",
)
TUNING_ECU_CURVE_OFFSET = 23
TUNING_TURBO_CURVE_OFFSET = 32
DEFAULT_TUNING_SETUP = bytes([0x64]) * TUNING_SLOT_SIZE

# Conservative, mode-specific performance targets for the 23 slider bytes.
# Values are in the game's 0..200 byte range (100 = stock neutral).  They only
# tune the existing setup; performance part levels/packages are never changed.
TUNING_MODE_TARGETS = {
    "url": {
        "springs": (138, 134), "shocks": (132, 130), "sway": (136, 130),
        "camber": 108, "lowering": (70, 70), "final_drive": 100,
        "gears": (100, 100, 100, 100, 100, 100),
        "nos": (140, 115), "brakes": 100, "grips": (185, 185),
        "downforce": (140, 130), "rpm_bias": (0.78, 1.28),
    },
    "street_x": {
        "springs": (152, 146), "shocks": (146, 142), "sway": (150, 142),
        "camber": 110, "lowering": (60, 60), "final_drive": 120,
        "gears": (100, 100, 100, 100, 100, 100),
        "nos": (105, 145), "brakes": 105, "grips": (200, 200),
        "downforce": (170, 160), "rpm_bias": (0.92, 1.10),
    },
    "drift": {
        "springs": (72, 68), "shocks": (76, 72), "sway": (66, 60),
        "camber": 110, "lowering": (65, 65), "final_drive": 112,
        "gears": (100, 100, 100, 100, 100, 100),
        "nos": (130, 125), "brakes": 108, "grips": (155, 55),
        "downforce": (120, 105), "rpm_bias": (0.85, 1.08),
    },
    "drag": {
        "springs": (90, 155), "shocks": (85, 60), "sway": (95, 150),
        "camber": 100, "lowering": (70, 70), "final_drive": 140,
        "gears": (105, 105, 105, 105, 105, 100),
        "nos": (70, 170), "brakes": 100, "grips": (180, 200),
        "downforce": (105, 110), "rpm_bias": (0.98, 1.16),
    },
    "circuit": {
        "springs": (150, 144), "shocks": (144, 140), "sway": (148, 140),
        "camber": 108, "lowering": (60, 60), "final_drive": 112,
        "gears": (100, 100, 100, 100, 100, 100),
        "nos": (135, 120), "brakes": 102, "grips": (195, 195),
        "downforce": (165, 155), "rpm_bias": (0.90, 1.12),
    },
}

CARTYPE_CHUNK = 0x34600
CARTYPE_RECORD_SIZE = 0x890
CARTYPE_PHYSICS_OFFSET = 0x110
CARTYPE_PHYSICS_SIZE = 0x2B0
PERF_TABLE_CHUNK = 0x34A15
PERF_RECORD_SIZE = 0x17C
PERF_ENTRY_SIZE = 0x5C
PERF_ENTRY_TEXTURES_OFFSET = 0x30
PERF_ENTRY_CONFLICTS_OFFSET = 0x40
PERF_ENTRY_CONFLICT_COUNT = 5

# Rating thresholds from the game (0x7A1A84): >500 class 0, >401 class 1,
# >273 class 2, else class 3.
RATING_THRESHOLDS = (500.0, 401.0, 273.0)
PI_STEP = 1.3410819  # 3 mph in m/s (0x7A1A80)
MPH_TO_MS = 0.44702727
RPM_TO_RAD_S = 9.5493043

# Game performance table record (category, level) order and IDs:
# package IDs are the 68 bytes at PERF_PARTS_OFFSET.
CAR_TYPES = [
    "PEUGOT", "FOCUS", "COROLLA", "240SX", "MIATA", "CIVIC", "PEUGOT106", "CORSA",
    "HUMMER", "NAVIGATOR", "ESCALADE", "TIBURON", "SENTRA", "CELICA", "IS300",
    "SUPRA", "GOLF", "A3", "RSX", "ECLIPSE", "TT", "RX8", "350Z", "G35",
    "3000GT", "GTO", "MUSTANGGT", "SKYLINE", "LANCEREVO8", "RX7", "IMPREZAWRX",
    "TAXI", "4DR_SEDAN02", "AMBULANCE", "TAXI02", "PANELVAN", "COUPE", "FIRETRUCK",
    "PARCELVAN", "PICKUP", "4DR_SEDAN", "BUS", "SUV", "MINIVAN", "HATCHBACK",
    "HATCHBACK02",
]

# Maximum performance result of the game's level-3 performance-part installer
# (kept for backwards compatibility with tests/tools comparing level-3 bits).
MAX_PERF_LEVEL_BITS = (
    0x40400000, 0x403EB853, 0x40400000, 0x403FFFFF, 0x40400000,
    0x40400000, 0x40400000, 0x40400000, 0x40400000, 0x40400000,
)
MAX_PERF_LEVELS = struct.pack("<10I", *MAX_PERF_LEVEL_BITS)
MAX_PERF_PART_IDS = frozenset({
    0, 1, 2, 3, 4, 5, 6, 7, 10, 11, 14, 16, 19, 20, 21, 22, 23, 24, 25,
    28, 30, 35, 36, 37, 39, 42, 43, 44, 45, 47, 48, 49, 50, 51, 52, 55,
    58, 61, 64, 67,
})
MAX_PERF_PARTS = bytes(1 if index in MAX_PERF_PART_IDS else 0 for index in range(PERF_PARTS_SIZE))


def bstring_hash(text: str) -> int:
    value = 0xFFFFFFFF
    for ch in text:
        value = ((value * 33) + ord(ch)) & 0xFFFFFFFF
    return value


CAR_TYPE_HASHES = {bstring_hash(name) for name in CAR_TYPES}
CAR_TYPE_NAMES = {bstring_hash(name): name for name in CAR_TYPES}

# MSB-first CRC table for CRC-32/BZIP2 (the game's checksum routine).
_CRC_TABLE = []
for _i in range(256):
    _r = _i << 24
    for _ in range(8):
        _r = ((_r << 1) ^ 0x04C11DB7) & 0xFFFFFFFF if (_r & 0x80000000) else ((_r << 1) & 0xFFFFFFFF)
    _CRC_TABLE.append(_r)


def checksum(data: bytes) -> int:
    if len(data) < 4:
        return 0
    value = (~int.from_bytes(data[:4], "big")) & 0xFFFFFFFF
    for byte in data[4:]:
        value = (((value << 8) | byte) ^ _CRC_TABLE[value >> 24]) & 0xFFFFFFFF
    return (~value) & 0xFFFFFFFF


def u32(data: bytes | bytearray, offset: int) -> int:
    return struct.unpack_from("<I", data, offset)[0]


def put_u32(data: bytearray, offset: int, value: int) -> None:
    struct.pack_into("<I", data, offset, value & 0xFFFFFFFF)


def f32(value: float) -> float:
    return struct.unpack("<f", struct.pack("<f", float(value)))[0]


def fnv1a64(data: bytes) -> int:
    value = 0xCBF29CE484222325
    for byte in data:
        value ^= byte
        value = (value * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return value


def garage_shape_ok(data: bytes) -> bool:
    return (
        len(data) == GARAGE_SIZE
        and u32(data, 0) == GARAGE_MAGIC
        and u32(data, 4) == GARAGE_VERSION
    )


def garage_fingerprint(profile: bytes) -> int:
    return fnv1a64(bytes(profile[PAYLOAD_START:PAYLOAD_START + CARS_PART]))


def update_garage_fingerprint(garage: bytearray, profile: bytes) -> bool:
    if not garage_shape_ok(garage):
        return False
    fingerprint = garage_fingerprint(profile)
    low, high = fingerprint & 0xFFFFFFFF, fingerprint >> 32
    if u32(garage, 8) == low and u32(garage, 12) == high:
        return False
    put_u32(garage, 8, low)
    put_u32(garage, 12, high)
    return True


def profile_shape_ok(data: bytes) -> str | None:
    if len(data) != PROFILE_SIZE:
        return f"expected {PROFILE_SIZE} bytes, got {len(data)}"
    if data[:4] != b"20CM":
        return "missing 20CM header"
    if u32(data, 4) != len(data) or u32(data, 8) != 8 or u32(data, 12) != PAYLOAD:
        return "unexpected block sizes"
    if u32(data, 28) != VERSION or u32(data, 32) != PAYLOAD:
        return "profile was saved by another game version"
    return None


def sealed_right(data: bytes | bytearray) -> bool:
    return (
        u32(data, 16) == checksum(bytes(data[28:PAYLOAD_START]))
        and u32(data, 20) == checksum(bytes(data[PAYLOAD_START:]))
        and u32(data, 24) == checksum(bytes(data[0:24]))
    )


def seal(data: bytearray) -> None:
    put_u32(data, 16, checksum(bytes(data[28:PAYLOAD_START])))
    put_u32(data, 20, checksum(bytes(data[PAYLOAD_START:])))
    put_u32(data, 24, checksum(bytes(data[0:24])))


def profile_name(data: bytes) -> str:
    raw = data[NAME:NAME + 32].split(b"\x00", 1)[0]
    return raw.decode("latin1", "replace")


def save_mode(data: bytes) -> str:
    autosave, prompt = data[AUTOSAVE], data[PROMPT]
    if autosave > 1 or prompt > 1:
        return f"unexpected bytes {autosave},{prompt}"
    return "autosave" if autosave else ("prompt" if prompt else "off")


# ---------------------------------------------------------------------------
# GLOBAL/GLOBALB.BUN performance catalog and physics calculator
# ---------------------------------------------------------------------------

def _jdlz_decode(data: bytes) -> bytes:
    size = struct.unpack_from("<I", data, 8)[0]
    out = bytearray(size)
    src, dst, f1, f2 = 16, 0, 1, 1
    while src < len(data) and dst < size:
        if f1 == 1:
            f1 = data[src] | 0x100
            src += 1
        if f2 == 1:
            f2 = data[src] | 0x100
            src += 1
        if f1 & 1:
            if f2 & 1:
                length = ((data[src] & 0xF0) << 4 | data[src + 1]) + 3
                offset = (data[src] & 0x0F) + 1
            else:
                offset = ((data[src] & 0xE0) << 3 | data[src + 1]) + 17
                length = (data[src] & 0x1F) + 3
            src += 2
            for k in range(length):
                out[dst + k] = out[dst + k - offset]
            dst += length
            f2 >>= 1
        else:
            out[dst] = data[src]
            dst += 1
            src += 1
        f1 >>= 1
    if dst != size:
        raise ValueError(f"JDLZ data ended early ({dst} of {size} bytes)")
    return bytes(out)


def load_bun(path: Path) -> bytes:
    data = path.read_bytes()
    if data[:4] == b"JDLZ":
        return _jdlz_decode(data)
    return data


def _chunks(data: bytes, start: int, end: int):
    pos = start
    while pos + 8 <= end:
        cid, size = struct.unpack_from("<II", data, pos)
        payload = pos + 8
        stop = payload + size
        if stop > end:
            return
        yield cid, payload, stop
        pos = stop


def find_chunk(data: bytes, chunk_id: int, start: int = 0, end: int | None = None, depth: int = 0):
    end = len(data) if end is None else end
    for cid, payload, stop in _chunks(data, start, end):
        if cid == chunk_id:
            return payload, stop
        if cid & 0x80000000 and depth < 4:
            found = find_chunk(data, chunk_id, payload, stop, depth + 1)
            if found:
                return found
    return None


class PerfEntry:
    __slots__ = ("package_id", "category", "level", "effects", "conflicts")

    def __init__(self, package_id: int, category: int, level: int,
                 effects: tuple[float, ...], conflicts: tuple[int, ...]):
        self.package_id = package_id
        self.category = category
        self.level = level
        self.effects = effects
        self.conflicts = conflicts


class PerfRecord:
    __slots__ = ("category", "level", "entries")

    def __init__(self, category: int, level: int, entries: list[PerfEntry]):
        self.category = category
        self.level = level
        self.entries = entries


class PerformanceCatalog:
    """CarTypeInfo records + performance package table from GLOBALB.BUN."""

    def __init__(self, bun_path: Path):
        self.path = bun_path
        data = load_bun(bun_path)
        self._car_words = data
        car = find_chunk(data, CARTYPE_CHUNK)
        if car is None:
            raise ValueError("GLOBALB.BUN: missing CarTypeInfo chunk 0x34600")
        self._car_start = car[0] + 8
        self._car_bytes = data
        if self._car_start + len(CAR_TYPES) * CARTYPE_RECORD_SIZE > car[1] + 8:
            # Some packs store the records right after the chunk id/size; keep
            # the bounds check against the actual payload end.
            pass
        self.records: dict[int, int] = {}
        self.names: dict[int, str] = {}
        for index in range(len(CAR_TYPES)):
            offset = self._car_start + index * CARTYPE_RECORD_SIZE
            if offset + CARTYPE_RECORD_SIZE > len(data):
                break
            raw_name = data[offset:offset + 0x20].split(b"\x00", 1)[0]
            name = raw_name.decode("latin1", "replace").strip()
            h = u32(data, offset + 0xD0) or bstring_hash(name)
            self.records[h] = offset
            self.names[h] = name or (CAR_TYPES[index] if index < len(CAR_TYPES) else f"tipo_{index}")

        table = find_chunk(data, PERF_TABLE_CHUNK)
        if table is None:
            raise ValueError("GLOBALB.BUN: missing performance package table 0x34A15")
        start, stop = table
        raw = data[start:stop]
        self.by_cat_level: dict[tuple[int, int], PerfRecord] = {}
        self.by_id: dict[int, PerfEntry] = {}
        self.category_ids: dict[int, set[int]] = {i: set() for i in range(10)}
        count = len(raw) // PERF_RECORD_SIZE
        for index in range(count):
            rec = raw[index * PERF_RECORD_SIZE:(index + 1) * PERF_RECORD_SIZE]
            category, level, n = struct.unpack_from("<III", rec, 0)
            if category >= 10 or level < 1 or level > 3 or n > 4:
                continue
            entries: list[PerfEntry] = []
            for slot in range(n):
                ent_raw = rec[0xC + slot * PERF_ENTRY_SIZE:0xC + (slot + 1) * PERF_ENTRY_SIZE]
                package_id = struct.unpack_from("<I", ent_raw, 0)[0]
                effects = struct.unpack_from("<4f", ent_raw, PERF_ENTRY_TEXTURES_OFFSET)
                cvals = struct.unpack_from(
                    f"<{PERF_ENTRY_CONFLICT_COUNT}I", ent_raw, PERF_ENTRY_CONFLICTS_OFFSET
                )
                conflicts = tuple(v for v in cvals if v != 0xFFFFFFFF and v < PERF_PARTS_SIZE)
                entry = PerfEntry(package_id, category, level, effects, conflicts)
                entries.append(entry)
                self.by_id[package_id] = entry
                self.category_ids[category].add(package_id)
            self.by_cat_level[(category, level)] = PerfRecord(category, level, entries)

    @classmethod
    def find_for_profile(cls, profile_path: Path, game_root: str | None = None) -> "PerformanceCatalog | None":
        candidates: list[Path] = []
        if game_root:
            candidates.append(Path(game_root))
        for parent in [profile_path.parent, *profile_path.parents]:
            candidates.append(parent)
        env_root = os.environ.get("NFSU2_GAME_ROOT")
        if env_root:
            candidates.insert(0, Path(env_root))
        seen: set[Path] = set()
        for root in candidates:
            if root in seen:
                continue
            seen.add(root)
            bun = root / "GLOBAL" / "GLOBALB.BUN"
            if bun.is_file():
                try:
                    return cls(bun)
                except (OSError, ValueError):
                    continue
        return None

    def car_type_name(self, car_hash: int) -> str:
        return self.names.get(car_hash, CAR_TYPE_NAMES.get(car_hash, f"desconocido_{car_hash:08x}"))

    def _car_record(self, car_hash: int) -> bytes:
        offset = self.records.get(car_hash)
        if offset is None:
            raise ValueError(f"CarTypeInfo no contiene el auto {car_hash:08x}")
        return bytes(self._car_words[offset:offset + CARTYPE_RECORD_SIZE])

    # -- package state / category levels -----------------------------------
    def category_channel_sums(self, flags: bytes | bytearray) -> list[list[float]]:
        sums = [[0.0] * PERF_CHANNELS[cat] for cat in range(10)]
        for package_id, value in enumerate(flags):
            if not value:
                continue
            entry = self.by_id.get(package_id)
            if entry is None:
                continue
            chans = sums[entry.category]
            for k in range(len(chans)):
                v = entry.effects[k]
                if v != -1.0:
                    chans[k] = f32(chans[k] + v)
        return sums

    def effect_levels(self, flags: bytes | bytearray) -> list[float]:
        sums = self.category_channel_sums(flags)
        levels: list[float] = []
        for cat in range(10):
            total = f32(sum(sums[cat]))
            # Match the game's x87 scale: multiply by 3, store float32, then
            # divide by the channel count.
            scaled = f32(total * 3.0)
            levels.append(f32(scaled / PERF_CHANNELS[cat]))
        return levels

    def canonical_category_flags(self, flags: bytes | bytearray, category: int, level: int) -> bytearray:
        if category < 0 or category >= 10:
            raise ValueError(f"categoría inválida: {category}")
        if level < 0 or level > 3:
            raise ValueError("el nivel debe estar entre 0 y 3")
        result = bytearray(flags)
        for package_id in self.category_ids[category]:
            result[package_id] = 0
        for lev in range(1, level + 1):
            record = self.by_cat_level.get((category, lev))
            if record is None:
                continue
            for entry in record.entries:
                if result[entry.package_id]:
                    continue
                for conflict in entry.conflicts:
                    result[conflict] = 0
                result[entry.package_id] = 1
        return result

    # -- physics ------------------------------------------------------------
    def _build_physics(self, car_hash: int, flags: bytes | bytearray) -> tuple[bytearray, bytes, list[float]]:
        ct = self._car_record(car_hash)
        levels = self.effect_levels(flags)
        ct_src = ct
        dest = bytearray(0x2B0 + 0x200)
        dest[:CARTYPE_PHYSICS_SIZE] = ct[
            CARTYPE_PHYSICS_OFFSET:CARTYPE_PHYSICS_OFFSET + CARTYPE_PHYSICS_SIZE
        ]

        def srcf(offset: int) -> float:
            return struct.unpack_from("<f", ct_src, CARTYPE_PHYSICS_OFFSET + offset)[0]

        def destf(offset: int) -> float:
            return struct.unpack_from("<f", dest, offset)[0]

        def set_destf(offset: int, value: float) -> None:
            struct.pack_into("<f", dest, offset, f32(value))

        # Category 0: weight reduction (handler 0x5A6B50)
        lev = levels[0]
        if lev != 0.0:
            set_destf(0x000, destf(0x000) + srcf(0x344) * lev)
            set_destf(0x160, destf(0x160) + (srcf(0x348) - destf(0x160)) * lev)
            mass = destf(0x110)
            set_destf(0x110, mass * (1.0 + (srcf(0x340) - 1.0) * lev))

        # Category 1: transmission (handler 0x5A6BD0).  The game uses the
        # second channel sum to pick the gear-ratio table and the first/third
        # channels to blend related drivetrain fields.
        lev = levels[1]
        if lev != 0.0:
            sums = self.category_channel_sums(flags)[1]
            gear_index = int(sums[2] * 3.0 + 0.5) if len(sums) > 2 else 1
            gear_index = max(1, min(3, gear_index))
            base = 0x310 + gear_index * 0x40
            # Copy gear table header and ratio list (exact fields from the
            # game's handler, relative to the physics block).
            for dst_off, src_off in ((0x1B8, 8), (0x1BC, 0xC), (0x1C0, 0x10),
                                     (0x1B0, 0), (0x1B4, 4)):
                set_destf(dst_off, struct.unpack_from("<f", ct_src, CARTYPE_PHYSICS_OFFSET + base + src_off)[0])
            for k in range(8):
                val = struct.unpack_from("<f", ct_src, CARTYPE_PHYSICS_OFFSET + base + 0x20 + 4 * k)[0]
                set_destf(0x1D0 + 4 * k, val)
            # Number of usable forward gears (nonzero ratios at +0x28..+0x3C).
            gear_count = 0
            for k in range(6):
                val = struct.unpack_from("<f", ct_src, CARTYPE_PHYSICS_OFFSET + base + 0x28 + 4 * k)[0]
                if val != 0.0:
                    gear_count += 1
            struct.pack_into("<i", dest, 0x1C8, gear_count)
            blend_a = sums[0] if sums else lev
            blend_c = sums[1] if len(sums) > 1 else lev
            set_destf(0x1CC, destf(0x1CC) + (srcf(0x3EC) - destf(0x1CC)) * blend_a)
            set_destf(0x1C4, destf(0x1C4) + (srcf(0x3E4) - destf(0x1C4)) * blend_c)
            set_destf(0x1FC, destf(0x1FC) + srcf(0x41C) * lev)

        # Category 2: nitrous oxide (inline in 0x5AC4F0).
        lev = levels[2]
        if lev != 0.0:
            set_destf(0x2A0, destf(0x2A0) + (srcf(0x580) - destf(0x2A0)) * lev)
            set_destf(0x2AC, destf(0x2AC) + (srcf(0x58C) - destf(0x2AC)) * lev)

        # Category 3: engine torque curve (handler 0x5A6D00).
        lev = levels[3]
        if lev != 0.0:
            for k in range(9):
                set_destf(0x200 + 4 * k, destf(0x200 + 4 * k) + srcf(0x420 + 4 * k) * lev)
            for k in range(3):
                set_destf(0x248 + 4 * k, destf(0x248 + 4 * k) + srcf(0x444 + 4 * k) * lev)

        # Category 4: turbo (handler 0x5A6E30).
        lev = levels[4]
        if lev != 0.0:
            for k in range(9):
                old_turbo = destf(0x224 + 4 * k)
                new_turbo = old_turbo + (srcf(0x510 + 4 * k) - old_turbo) * lev
                set_destf(0x224 + 4 * k, new_turbo)
                set_destf(0x200 + 4 * k, destf(0x200 + 4 * k) + new_turbo)

        # Category 7: ECU (handler 0x5A71C0).  Installed package bytes 45/46/51
        # remove the governor; the rounded category level picks the rpm/torque
        # table at CarTypeInfo +0x410 + level * 0x40.
        lev = levels[7]
        if lev != 0.0:
            flags_bytes = bytes(flags)
            if flags_bytes[45] or flags_bytes[46] or flags_bytes[51]:
                set_destf(0x290, 0.0)
            ecu_index = int(f32(lev + 0.5))
            if 1 <= ecu_index <= 3:
                base = 0x410 + ecu_index * 0x40
                for k in range(3):
                    val = struct.unpack_from("<f", ct_src, CARTYPE_PHYSICS_OFFSET + base + 4 * k)[0]
                    set_destf(0x1F0 + 4 * k, destf(0x1F0 + 4 * k) + val)
            for k in range(9):
                set_destf(0x200 + 4 * k, destf(0x200 + 4 * k) + srcf(0x4E0 + 4 * k) * lev)
            for k in range(3):
                set_destf(0x248 + 4 * k, destf(0x248 + 4 * k) + srcf(0x504 + 4 * k) * lev)

        return dest, ct_src, levels

    @staticmethod
    def _tuning_torque_trims(setup: bytes | None) -> list[float]:
        if setup is None or len(setup) != TUNING_SLOT_SIZE or setup == DEFAULT_TUNING_SETUP:
            return [1.0] * 9
        # The last two 9-byte blocks are the dyno's 9-point engine/boost
        # curves (100 = neutral).  Use their mean as the torque multiplier.
        trims: list[float] = []
        for i in range(9):
            a = setup[TUNING_ECU_CURVE_OFFSET + i] / 100.0
            b = setup[TUNING_TURBO_CURVE_OFFSET + i] / 100.0
            trims.append(max(0.05, (a + b) * 0.5))
        return trims

    @staticmethod
    def _normalize_curve(vals: list[int], total: int = 900,
                         low: int = 25, high: int = 190) -> list[int]:
        """Clamp a 9-point curve while preserving its total torque budget."""
        result = [max(low, min(high, int(round(v)))) for v in vals]
        for _ in range(64):
            delta = total - sum(result)
            if delta == 0:
                break
            step = 1 if delta > 0 else -1
            candidates = [
                i for i, value in enumerate(result)
                if (step > 0 and value < high) or (step < 0 and value > low)
            ]
            if not candidates:
                break
            # Spread corrections over the middle points first to keep the
            # curve smooth and avoid pinning a single RPM point.
            order = sorted(candidates, key=lambda i: abs(i - 4))
            for i in order[:abs(delta)]:
                result[i] += step
        return result

    def optimize_tuning_curves(self, car_hash: int, flags: bytes | bytearray,
                               setup: bytes, mode_index: int,
                               owns_turbo: bool = True) -> tuple[bytes, bytes]:
        """Return optimized 9-point ECU and turbo curves for one driving mode.

        The game's dyno curves are redistribution trims (100 = neutral).  We
        preserve each curve's neutral total (average ~100) and bias torque
        toward the engine's useful RPM band for the selected driving mode.
        """
        mode_key = TUNING_MODE_KEYS[mode_index % len(TUNING_MODE_KEYS)]
        target = TUNING_MODE_TARGETS[mode_key]
        try:
            dest, _ct, _levels = self._build_physics(car_hash, flags)
            torque = [max(1e-6, float(struct.unpack_from("<f", dest, 0x200 + 4 * i)[0]))
                      for i in range(9)]
        except (ValueError, IndexError, struct.error):
            torque = [1.0] * 9
        shape_mean = sum(torque) / len(torque)
        start_bias, end_bias = target["rpm_bias"]
        weights: list[float] = []
        for i in range(9):
            rpm_weight = start_bias + (end_bias - start_bias) * (i / 8.0)
            # Amplify the engine's existing torque shape slightly; long flat
            # curves fall back to the RPM-mode bias.
            shape = max(0.5, min(1.6, torque[i] / shape_mean))
            weights.append(max(0.05, rpm_weight * (0.65 + 0.35 * shape)))
        total = 900.0
        weight_sum = sum(weights) or 1.0
        combined = self._normalize_curve(
            [w * total / weight_sum for w in weights], total=900
        )
        deviations = [value - 100 for value in combined]
        if owns_turbo:
            # Share the redistribution between both curves so the ECU and
            # turbo trims stay balanced instead of double-counting one curve.
            ecu = self._normalize_curve(
                [100 + 0.6 * d for d in deviations], total=900
            )
            turbo = self._normalize_curve(
                [100 + 0.4 * d for d in deviations], total=900
            )
        else:
            ecu = self._normalize_curve(combined, total=900)
            turbo = [100] * 9
        return bytes(ecu), bytes(turbo)

    def optimize_tuning_setup(self, car_hash: int, flags: bytes | bytearray,
                              setup: bytes, mode_index: int) -> bytes:
        """Build a complete automatic fine-tuning setup for one mode.

        Only the 41-byte dyno setup changes.  Performance categories,
        installed packages, visual parts and unique-part flags are untouched.
        """
        if not 0 <= mode_index < len(TUNING_MODE_NAMES):
            raise ValueError(f"modo de ajuste inválido: {mode_index}")
        mode_key = TUNING_MODE_KEYS[mode_index]
        target = TUNING_MODE_TARGETS[mode_key]
        flags_bytes = bytes(flags)
        levels = self.effect_levels(flags)
        owns_nos = levels[2] > 1e-6 or any(
            flags_bytes[i] for i in self.category_ids[2]
        )
        owns_turbo = levels[4] > 1e-6 or any(
            flags_bytes[i] for i in self.category_ids[4]
        )
        result = bytearray(DEFAULT_TUNING_SETUP)
        result[0:2] = bytes(target["springs"])
        result[2:4] = bytes(target["shocks"])
        result[4:6] = bytes(target["sway"])
        result[6] = target["camber"]
        result[7:9] = bytes(target["lowering"])
        result[9] = target["final_drive"]
        result[10:16] = bytes(target["gears"])
        if owns_nos:
            result[16:18] = bytes(target["nos"])
        result[18] = target["brakes"]
        result[19:21] = bytes(target["grips"])
        result[21:23] = bytes(target["downforce"])
        ecu, turbo = self.optimize_tuning_curves(
            car_hash, flags, bytes(setup), mode_index, owns_turbo=owns_turbo
        )
        result[TUNING_ECU_CURVE_OFFSET:TUNING_ECU_CURVE_OFFSET + 9] = ecu
        result[TUNING_TURBO_CURVE_OFFSET:TUNING_TURBO_CURVE_OFFSET + 9] = turbo
        return bytes(result)

    def car_metrics(self, car_hash: int, flags: bytes | bytearray,
                    tuning_setup: bytes | None = None) -> dict[str, object]:
        dest, _ct, _levels = self._build_physics(car_hash, flags)
        torque = [struct.unpack_from("<f", dest, 0x200 + 4 * i)[0] for i in range(9)]
        trims = self._tuning_torque_trims(tuning_setup)
        torque = [f32(max(0.0, value * trim)) for value, trim in zip(torque, trims)]
        rpm_idle = float(struct.unpack_from("<f", dest, 0x1F0)[0])
        rpm_peak = float(struct.unpack_from("<f", dest, 0x1F4)[0])
        rpm_max = float(struct.unpack_from("<f", dest, 0x1F8)[0])
        mass_t = max(0.0001, float(struct.unpack_from("<f", dest, 0x110)[0]))
        drag = float(struct.unpack_from("<f", dest, 0x260)[0])
        governor_mph = float(struct.unpack_from("<f", dest, 0x290)[0])
        nitrous_kNm = float(struct.unpack_from("<f", dest, 0x2AC)[0])
        efficiency = float(struct.unpack_from("<f", dest, 0x1B0)[0]) or 1.0
        # Final drive comes from the selected gear-ratio table (0x1B8/0x1BC).
        # 0x1CC is a separate blended coefficient and must not be used here.
        final_drive = float(struct.unpack_from("<f", dest, 0x1B8)[0]) or 1.0
        wheel_radius = float(struct.unpack_from("<f", dest, 0x20)[0]) or 0.3
        gear_count = max(1, min(8, struct.unpack_from("<i", dest, 0x1C8)[0]))
        ratios = []
        for k in range(gear_count):
            val = struct.unpack_from("<f", dest, 0x1D0 + 4 * (2 + k))[0]
            if val > 0:
                ratios.append(val)
        if not ratios:
            ratios = [1.0]
        if rpm_max <= rpm_idle:
            rpm_max = rpm_idle + 1.0
        rpm_step = (rpm_max - rpm_idle) / 8.0

        def torque_kNm_at(rpm: float) -> float:
            if rpm <= rpm_idle:
                return torque[0]
            if rpm >= rpm_max:
                return torque[-1]
            pos = (rpm - rpm_idle) / rpm_step
            i = int(pos)
            if i >= 8:
                return torque[-1]
            frac = pos - i
            return torque[i] * (1.0 - frac) + torque[i + 1] * frac

        power_kw = max(
            (torque[i] * (rpm_idle + i * rpm_step) / RPM_TO_RAD_S for i in range(9)),
            default=0.0,
        )
        torque_peak_nm = max(torque) * 1000.0
        mass_kg = mass_t * 1000.0

        def push_at(v: float) -> float:
            best = 0.0
            for ratio in ratios:
                rpm = (v / wheel_radius) * ratio * final_drive * RPM_TO_RAD_S
                if rpm > rpm_max:
                    continue
                rpm_eff = max(rpm, rpm_idle)
                tq_nm = torque_kNm_at(rpm_eff) * 1000.0
                force = tq_nm * ratio * final_drive * efficiency / wheel_radius
                accel = force / mass_kg
                if accel > best:
                    best = accel
            return best

        def drag_at(v: float) -> float:
            return v * drag * v / mass_t

        top_ms = 0.0
        rating = 0.0
        v = 0.0
        limit = 160.0
        while v <= limit:
            push = push_at(v)
            drag_v = drag_at(v)
            if v > 1.0 and push <= drag_v:
                top_ms = v
                break
            if push > drag_v:
                rating += (push - drag_v) * PI_STEP
            v += PI_STEP
        else:
            top_ms = limit
        if governor_mph > 0.0:
            top_ms = min(top_ms, governor_mph * MPH_TO_MS)
        cls = 3
        for index, threshold in enumerate(RATING_THRESHOLDS):
            if rating > threshold:
                cls = index
                break
        return {
            "power_kw": power_kw,
            "power_hp": power_kw / 0.7457,
            "torque_nm": torque_peak_nm,
            "mass_kg": mass_kg,
            "top_speed_kmh": top_ms * 3.6,
            "rating": rating,
            "class": cls,
            "rpm_idle": rpm_idle,
            "rpm_max": rpm_max,
            "rpm_peak_hint": rpm_peak,
            "nitrous_nm": nitrous_kNm * 1000.0,
            "gear_count": gear_count,
            "torque_curve": tuple(round(value * 1000.0, 1) for value in torque),
        }


# ---------------------------------------------------------------------------
# Cars, category editing and backups
# ---------------------------------------------------------------------------

def parse_tuning_setups(data: bytes | bytearray, record: int) -> list[bytes]:
    base = record + TUNING_OFFSET
    return [
        bytes(data[base + i * TUNING_SLOT_SIZE:base + (i + 1) * TUNING_SLOT_SIZE])
        for i in range(5)
    ]


def tuning_custom_count(setup: bytes) -> int:
    return sum(1 for value in setup if value != 0x64)


def _car_from_record(source: str, index: int, data: bytes | bytearray, record: int) -> dict[str, object] | None:
    car_hash = u32(data, record + 28)
    if not car_hash:
        return None
    if source == "career":
        if data[record + OWNED_OFFSET] != 1 or data[record + LOCKED_OFFSET] != 0:
            return None
    else:
        if data[record + OWNED_OFFSET] != 1 or data[record + LOCKED_OFFSET] != 0:
            return None
    name = CAR_TYPE_NAMES.get(car_hash, f"desconocido_{car_hash:08x}")
    perf_flags = bytes(data[record + PERF_PARTS_OFFSET:record + PERF_PARTS_OFFSET + PERF_PARTS_SIZE])
    levels = list(struct.unpack_from("<10f", data, record + PERF_OFFSET))
    tuning_flags = struct.unpack_from("<10I", data, record + PERF_FLAGS_OFFSET)
    cars = {
        "car_id": f"{source}:{index}",
        "source": source,
        "index": index,
        "name": name,
        "hash": car_hash,
        "parts": sum(1 for i in range(170) if u32(data, record + 32 + i * 4)),
        "record": record,
        "levels": levels,
        "level_ints": tuple(max(0, min(3, int(value + 0.5))) for value in levels),
        "perf_flags": perf_flags,
        "installed_ids": tuple(i for i, value in enumerate(perf_flags) if value),
        "tuning_flags": tuning_flags,
        "tuning_setups": parse_tuning_setups(data, record),
        "perf_installed": sum(1 for value in perf_flags if value),
        "perf_maxed": (
            bytes(data[record + PERF_OFFSET:record + PERF_OFFSET + PERF_LEVEL_SIZE]) == MAX_PERF_LEVELS
            and perf_flags == MAX_PERF_PARTS
        ),
    }
    return cars


def owned_cars(data: bytes | bytearray, garage: bytes | bytearray | None = None) -> list[dict[str, object]]:
    cars: list[dict[str, object]] = []
    for index in range(CAREER_COUNT):
        record = PAYLOAD_START + CAREER_AT + index * CAREER_SZ
        car = _car_from_record("career", index + 1, data, record)
        if car is not None:
            cars.append(car)
    if garage is not None and garage_shape_ok(bytes(garage)):
        for index in range(GARAGE_RECORD_COUNT):
            record = GARAGE_RECORD_AT + index * GARAGE_RECORD_SZ
            car = _car_from_record("garage", index + 1, garage, record)
            if car is not None:
                cars.append(car)
    return cars


def profile_cars(data: bytes) -> list[dict[str, object]]:
    """All career/customize/preset car records present in a profile (inspect)."""
    cars: list[dict[str, object]] = []
    base = PAYLOAD_START
    sections = (
        ("career", CAREER_AT, CAREER_COUNT, CAREER_SZ),
        ("custom", CUSTOM_AT, CUSTOM_COUNT, CUSTOM_SZ),
        ("preset", PRESET_AT, PRESET_COUNT, PRESET_SZ),
    )
    for section, offset, count, size in sections:
        for index in range(count):
            record = base + offset + index * size
            car_hash = u32(data, record + 28)
            if section == "career":
                owned = bool(data[record + 1073])
                locked = bool(data[record + 1072])
                present = bool(car_hash) or owned
            else:
                owned = False
                locked = False
                present = bool(car_hash)
            if not present:
                continue
            name = CAR_TYPE_NAMES.get(car_hash, f"desconocido_{car_hash:08x}" if car_hash else "vacío")
            parts = sum(1 for i in range(170) if u32(data, record + 32 + i * 4))
            car: dict[str, object] = {
                "section": section, "index": index + 1, "name": name,
                "hash": car_hash, "owned": owned, "locked": locked, "parts": parts,
                "record": record,
            }
            if section == "career":
                car.update(car_performance(data, record))
            cars.append(car)
    return cars


def car_performance(data: bytes | bytearray, record: int) -> dict[str, object]:
    """Read a career car's saved performance category levels and part flags."""
    levels = struct.unpack_from("<10f", data, record + PERF_OFFSET)
    flags = bytes(data[record + PERF_PARTS_OFFSET:record + PERF_PARTS_OFFSET + PERF_PARTS_SIZE])
    level_ints = tuple(max(0, min(3, int(value + 0.5))) for value in levels)
    level_bytes = bytes(data[record + PERF_OFFSET:record + PERF_OFFSET + PERF_LEVEL_SIZE])
    maxed = level_bytes == MAX_PERF_LEVELS and flags == MAX_PERF_PARTS
    return {
        "perf_levels": level_ints,
        "perf_levels_exact": levels,
        "perf_installed": sum(1 for value in flags if value),
        "perf_maxed": maxed,
        "perf_flags": flags,
    }


def _record_for_car_id(data: bytearray, garage: bytearray | None, car_id: str) -> tuple[bytearray, int]:
    if ":" not in car_id:
        raise ValueError(f"identificador de auto inválido: {car_id}")
    source, raw_index = car_id.split(":", 1)
    try:
        index = int(raw_index)
    except ValueError as error:
        raise ValueError(f"identificador de auto inválido: {car_id}") from error
    if source == "career":
        if not 1 <= index <= CAREER_COUNT:
            raise ValueError(f"auto inexistente: {car_id}")
        return data, PAYLOAD_START + CAREER_AT + (index - 1) * CAREER_SZ
    if source == "garage":
        if garage is None or not garage_shape_ok(bytes(garage)):
            raise ValueError("no hay GARAGE.DAT válido")
        if not 1 <= index <= GARAGE_RECORD_COUNT:
            raise ValueError(f"auto inexistente: {car_id}")
        return garage, GARAGE_RECORD_AT + (index - 1) * GARAGE_RECORD_SZ
    raise ValueError(f"origen de auto inválido: {car_id}")


def _ensure_editable_car(data: bytearray, garage: bytearray | None, car_id: str) -> tuple[bytearray, int]:
    buffer, record = _record_for_car_id(data, garage, car_id)
    car_hash = u32(buffer, record + 28)
    if not car_hash or buffer[record + OWNED_OFFSET] != 1 or buffer[record + LOCKED_OFFSET] != 0:
        raise ValueError(f"el auto {car_id} no es propio o está bloqueado")
    return buffer, record


def apply_car_edits(
    data: bytearray,
    garage: bytearray | None,
    catalog: PerformanceCatalog,
    edits: dict[str, dict[int, int]],
) -> list[str]:
    """Apply per-car category level edits in place; returns changed labels."""
    changed: list[str] = []
    for car_id, categories in edits.items():
        buffer, record = _ensure_editable_car(data, garage, car_id)
        name = CAR_TYPE_NAMES.get(u32(buffer, record + 28), "desconocido")
        flags = bytearray(buffer[record + PERF_PARTS_OFFSET:record + PERF_PARTS_OFFSET + PERF_PARTS_SIZE])
        levels_before = struct.unpack_from("<10f", buffer, record + PERF_OFFSET)
        for category, target_level in categories.items():
            if category < 0 or category >= 10:
                raise ValueError(f"categoría inválida: {category}")
            existing_ids = catalog.category_ids[category]
            owned = levels_before[category] > 1e-6 or any(flags[i] for i in existing_ids)
            if not owned:
                raise ValueError(
                    f"{name}: la categoría {PERF_CATEGORY_NAMES[category]} no está comprada; "
                    "debe desbloquearse en el juego"
                )
            if target_level < 0 or target_level > 3:
                raise ValueError("el nivel debe estar entre 0 y 3")
            new_flags = catalog.canonical_category_flags(flags, category, target_level)
            if new_flags != flags:
                flags = new_flags
                buffer[record + PERF_PARTS_OFFSET:record + PERF_PARTS_OFFSET + PERF_PARTS_SIZE] = flags
                levels = catalog.effect_levels(flags)
                struct.pack_into("<f", buffer, record + PERF_OFFSET + category * 4, f32(levels[category]))
                changed.append(f"{name} ({car_id}): {PERF_CATEGORY_NAMES[category]} -> nivel {target_level}")
    if changed:
        seal_profile_buffer(data)
    return changed


def improve_existing_categories(
    data: bytearray,
    garage: bytearray | None,
    catalog: PerformanceCatalog,
) -> list[str]:
    """Option C: raise only already-owned categories to level 3."""
    edits: dict[str, dict[int, int]] = {}
    for car in owned_cars(data, garage):
        levels = car["levels"]
        flags = car["perf_flags"]
        car_edits: dict[int, int] = {}
        for category in range(10):
            owned = levels[category] > 1e-6 or any(flags[i] for i in catalog.category_ids[category])
            if owned and int(levels[category] + 0.5) < 3:
                car_edits[category] = 3
        if car_edits:
            edits[str(car["car_id"])] = car_edits
    return apply_car_edits(data, garage, catalog, edits)


def optimize_fine_tuning(
    data: bytearray,
    garage: bytearray | None,
    catalog: PerformanceCatalog,
    car_ids: list[str] | None = None,
    modes: list[int] | None = None,
) -> list[str]:
    """Automatically optimize the five dyno fine-tuning setups per owned car.

    Performance category levels, installed packages, visual parts, unique-part
    flags and all other record fields stay untouched.  Existing parts are
    assumed; nothing is upgraded.
    """
    selected_modes = list(range(len(TUNING_MODE_NAMES))) if modes is None else list(modes)
    for mode in selected_modes:
        if not 0 <= mode < len(TUNING_MODE_NAMES):
            raise ValueError(f"modo de ajuste inválido: {mode}")
    wanted = set(car_ids) if car_ids is not None else None
    available = {str(car["car_id"]) for car in owned_cars(data, garage)}
    if wanted is not None:
        unknown = sorted(wanted - available)
        if unknown:
            raise ValueError(f"auto inexistente o no editable: {', '.join(unknown)}")
    changed: list[str] = []
    for car in owned_cars(data, garage):
        car_id = str(car["car_id"])
        if wanted is not None and car_id not in wanted:
            continue
        buffer, record = _ensure_editable_car(data, garage, car_id)
        car_hash = u32(buffer, record + 28)
        flags = bytes(buffer[record + PERF_PARTS_OFFSET:record + PERF_PARTS_OFFSET + PERF_PARTS_SIZE])
        old_setups = parse_tuning_setups(buffer, record)
        new_setups = list(old_setups)
        for mode in selected_modes:
            new_setups[mode] = catalog.optimize_tuning_setup(
                car_hash, flags, old_setups[mode], mode
            )
        if new_setups == old_setups:
            continue
        base = record + TUNING_OFFSET
        for mode, setup in enumerate(new_setups):
            buffer[base + mode * TUNING_SLOT_SIZE:base + (mode + 1) * TUNING_SLOT_SIZE] = setup
        name = CAR_TYPE_NAMES.get(car_hash, "desconocido")
        modes_text = ", ".join(TUNING_MODE_NAMES[m] for m in selected_modes)
        changed.append(
            f"{name} ({car_id}): ajuste fino optimizado sin cambiar piezas ({modes_text})"
        )
    if changed:
        seal_profile_buffer(data)
    return changed


def seal_profile_buffer(data: bytearray) -> None:
    seal(data)


def count_mod_cars_in_profile(data: bytes) -> int:
    count = 0
    base = PAYLOAD_START
    for i in range(48):
        car_type = u32(data, base + i * 24 + 20)
        if car_type != 0xFFFFFFFF and car_type >= len(CAR_TYPES):
            count += 1
    for offset, count_records, size in ((1156, 20, 1072), (22596, 5, 2034), (32770, 6, 1076)):
        for i in range(count_records):
            car_hash = u32(data, base + offset + i * size + 28)
            if car_hash and car_hash not in CAR_TYPE_HASHES:
                count += 1
    return count


def strip_mod_cars_profile(data: bytearray) -> int:
    removed = 0
    base = PAYLOAD_START
    for i in range(48):
        offset = base + i * 24 + 20
        car_type = u32(data, offset)
        if car_type != 0xFFFFFFFF and car_type >= len(CAR_TYPES):
            put_u32(data, offset, 0xFFFFFFFF)
            removed += 1
    for offset, count_records, size in ((1156, 20, 1072), (22596, 5, 2034), (32770, 6, 1076)):
        for i in range(count_records):
            record = base + offset + i * size
            car_hash = u32(data, record + 28)
            if car_hash and car_hash not in CAR_TYPE_HASHES:
                data[record:record + size] = b"\x00" * size
                removed += 1
    return removed


def garage_mod_cars(data: bytes) -> int:
    if len(data) != GARAGE_SIZE or u32(data, 0) != 0x4147324E or u32(data, 4) != 1:
        return 0
    count = 0
    for i in range(5):
        offset = 32 + i * 2034
        car_hash = u32(data, offset + 28)
        if data[offset + 1073] and car_hash and car_hash not in CAR_TYPE_HASHES:
            count += 1
    return count


def strip_mod_cars_garage(data: bytearray) -> int:
    if len(data) != GARAGE_SIZE or u32(data, 0) != 0x4147324E or u32(data, 4) != 1:
        return 0
    removed = 0
    for i in range(5):
        offset = 32 + i * 2034
        car_hash = u32(data, offset + 28)
        if data[offset + 1073] and car_hash and car_hash not in CAR_TYPE_HASHES:
            data[offset:offset + 2034] = b"\x00" * 2034
            removed += 1
    return removed


def backup(path: Path, stamp: str | None = None) -> Path:
    stamp = stamp or time.strftime("%Y%m%d-%H%M%S")
    target = path.with_name(f"{path.name}.bak-{stamp}")
    index = 1
    while target.exists():
        target = path.with_name(f"{path.name}.bak-{stamp}-{index}")
        index += 1
    shutil.copy2(path, target)
    return target


def backup_stamp(path: Path) -> str | None:
    name = path.name
    if ".bak-" not in name:
        return None
    return name.split(".bak-", 1)[1]


def base_backup_stamp(stamp: str) -> str:
    parts = stamp.split("-")
    if len(parts) >= 3 and parts[2].isdigit():
        return f"{parts[0]}-{parts[1]}"
    return stamp


def backup_pair(path: Path, stamp: str | None = None) -> tuple[Path, Path | None]:
    """Copy the active profile and GARAGE.DAT with one shared timestamp."""
    garage = path.parent / "GARAGE.DAT"
    base = stamp or time.strftime("%Y%m%d-%H%M%S")
    candidate = base
    index = 1
    while (path.with_name(f"{path.name}.bak-{candidate}").exists() or
           (garage.is_file() and garage.with_name(f"GARAGE.DAT.bak-{candidate}").exists())):
        candidate = f"{base}-{index}"
        index += 1
    profile_backup = backup(path, candidate)
    garage_backup = backup(garage, candidate) if garage.is_file() else None
    return profile_backup, garage_backup


def ensure_game_backup(path: Path) -> tuple[Path | None, Path | None]:
    """Create a backup only when the active game files differ from the latest."""
    latest = latest_backup(path)
    garage = path.parent / "GARAGE.DAT"
    if latest is not None:
        try:
            same = path.read_bytes() == latest.read_bytes()
            if same and garage.is_file():
                stamp = base_backup_stamp(backup_stamp(latest) or "")
                gbak = garage.with_name(f"GARAGE.DAT.bak-{stamp}")
                same = gbak.is_file() and garage.read_bytes() == gbak.read_bytes()
            if same:
                return None, None
        except OSError:
            pass
    return backup_pair(path)


def _backup_key(path: Path) -> tuple[int, str]:
    stamp = backup_stamp(path)
    if stamp:
        # Backups are named <profile>.bak-YYYYMMDD-HHMMSS[-index].
        # Sorting by the encoded timestamp is stable even though copy2
        # preserves the source file's mtime.
        try:
            parts = stamp.split("-")
            if len(parts) >= 2 and parts[0].isdigit() and parts[1].isdigit():
                index = int(parts[2]) if len(parts) > 2 and parts[2].isdigit() else 0
                return int(parts[0] + parts[1]), f"{index:04d}"
        except ValueError:
            pass
    return 0, path.name


def latest_backup(path: Path) -> Path | None:
    backups = sorted(
        path.parent.glob(f"{path.name}.bak-*"),
        key=_backup_key,
    )
    return backups[-1] if backups else None


def restore_latest_backup(path: Path) -> tuple[Path | None, Path | None]:
    src = latest_backup(path)
    if src is None:
        return None, None
    stamp = base_backup_stamp(backup_stamp(src) or "")
    backup_pair(path)
    shutil.copy2(src, path)
    garage_restored = None
    garage = path.parent / "GARAGE.DAT"
    if garage.is_file():
        gsrc = garage.with_name(f"GARAGE.DAT.bak-{stamp}")
        if gsrc.is_file():
            backup(garage, stamp)
            shutil.copy2(gsrc, garage)
            garage_restored = gsrc
    return src, garage_restored


def resolve_profile(path: Path) -> Path:
    if path.is_file():
        return path
    if path.is_dir():
        def is_profile(item: Path) -> bool:
            return (
                item.is_file()
                and ".bak-" not in item.name
                and item.stat().st_size == PROFILE_SIZE
            )
        candidates = [
            p for p in path.iterdir()
            if is_profile(p) and p.name.lower() == path.name.lower()
        ]
        if not candidates:
            candidates = [p for p in path.iterdir() if is_profile(p)]
        if len(candidates) == 1:
            return candidates[0]
        raise SystemExit(f"save: cannot choose a profile inside {path}")
    raise SystemExit(f"save: not found: {path}")


def load_profile_and_garage(path: Path) -> tuple[bytearray, Path, bytearray | None]:
    data = bytearray(path.read_bytes())
    shape = profile_shape_ok(data)
    if shape:
        raise SystemExit(f"save: refusing: {shape}")
    garage_path = path.parent / "GARAGE.DAT"
    garage_data: bytearray | None = None
    if garage_path.is_file():
        raw = garage_path.read_bytes()
        if garage_shape_ok(raw):
            garage_data = bytearray(raw)
    return data, garage_path, garage_data


def write_profile_and_garage(
    path: Path,
    garage_path: Path,
    data: bytearray,
    garage: bytearray | None,
    dry_run: bool = False,
) -> tuple[Path | None, Path | None]:
    if not sealed_right(data):
        seal(data)
    if garage is not None and update_garage_fingerprint(garage, bytes(data)):
        pass
    if dry_run:
        return None, None
    if garage is not None:
        profile_backup, garage_backup = backup_pair(path)
        path.write_bytes(data)
        garage_path.write_bytes(garage)
        return profile_backup, garage_backup
    profile_backup, garage_backup = backup_pair(path)
    path.write_bytes(data)
    return profile_backup, garage_backup


def parse_car_level_arg(value: str) -> tuple[str, int, int]:
    """Parse 'career:1:3=2' (or 'garage:2:0=3')."""
    try:
        target, raw_level = value.split("=", 1)
        parts = target.split(":")
        if len(parts) != 3:
            raise ValueError
        car_id = f"{parts[0]}:{int(parts[1])}"
        category = int(parts[2])
        level = int(raw_level)
    except ValueError as error:
        raise argparse.ArgumentTypeError(
            "expected CAR:INDEX:CATEGORY=LEVEL, e.g. career:1:3=2"
        ) from error
    if category < 0 or category >= 10 or level < 0 or level > 3:
        raise argparse.ArgumentTypeError("category must be 0..9 and level 0..3")
    return car_id, category, level


# ---------------------------------------------------------------------------
# CLI commands
# ---------------------------------------------------------------------------

def cmd_inspect(args: argparse.Namespace) -> int:
    path = resolve_profile(Path(args.profile))
    data = path.read_bytes()
    shape = profile_shape_ok(data)
    print(f"profile: {path}")
    print(f"size: {len(data)}")
    if shape:
        print(f"invalid: {shape}")
        return 1
    print(f"name: {profile_name(data)}")
    print(f"bank: {u32(data, MONEY)}")
    print(f"save mode: {save_mode(data)}")
    print(f"checksums: {'ok' if sealed_right(data) else 'stale/invalid'}")
    print(f"mod cars in profile: {count_mod_cars_in_profile(data)}")
    garage_path = path.parent / "GARAGE.DAT"
    garage_data = garage_path.read_bytes() if garage_path.is_file() else None
    catalog = PerformanceCatalog.find_for_profile(path, args.game_root)
    print("owned cars (editor tabs):")
    for car in owned_cars(data, garage_data):
        line = f"  {car['car_id']}: {car['name']} ({car['parts']} parts, {car['perf_installed']} perf packages)"
        if catalog is not None:
            try:
                metrics = catalog.car_metrics(int(car["hash"]), bytes(car["perf_flags"]), car["tuning_setups"][0])
                line += (
                    f", {metrics['power_hp']:.0f} hp, {metrics['torque_nm']:.0f} Nm,"
                    f" {metrics['mass_kg']:.0f} kg, {metrics['top_speed_kmh']:.0f} km/h,"
                    f" rating {metrics['rating']:.0f} (clase {metrics['class']})"
                )
            except ValueError:
                pass
        print(line)
    for car in profile_cars(data):
        state = "bloqueado" if car["locked"] else ("propio" if car["owned"] else "no propio")
        line = f"car {car['section']}[{car['index']}]: {car['name']} ({car['parts']} parts, {state}"
        if car["section"] == "career":
            perf = "rendimiento máximo" if car["perf_maxed"] else (
                f"rendimiento {car['perf_installed']} piezas, niveles {list(car['perf_levels'])}"
            )
            line += f", {perf}"
        print(line + ")")
    if garage_data is not None:
        print(f"garage slots: {garage_path} (mod cars: {garage_mod_cars(garage_data)})")
    for sidecar in ("MODPARTS.DAT", "MODPARTS.NEW", "BF"):
        item = path.parent / sidecar
        if item.exists():
            print(f"mod sidecar: {item.name}")
    return 0


def cmd_repair(args: argparse.Namespace) -> int:
    path = resolve_profile(Path(args.profile))
    data, garage_path, garage_data = load_profile_and_garage(path)
    changed = False
    garage_changed = False

    if args.strip_mod_cars:
        removed = strip_mod_cars_profile(data)
        if removed:
            changed = True
            print(f"profile: stripped {removed} modded car(s)")
        if garage_data is not None:
            gremoved = strip_mod_cars_garage(garage_data)
            if gremoved:
                garage_changed = True
                print(f"garage: stripped {gremoved} modded car(s)")

    if args.clean_sidecars:
        for name in ("MODPARTS.DAT", "MODPARTS.NEW"):
            item = path.parent / name
            if item.exists():
                changed = True
                if args.dry_run:
                    print(f"would remove {item}")
                else:
                    item.unlink()
                    print(f"removed {item}")
        bf = path.parent / "BF"
        if bf.is_dir():
            changed = True
            if args.dry_run:
                print(f"would remove {bf}/")
            else:
                shutil.rmtree(bf)
                print(f"removed {bf}/")

    if args.set_bank is not None:
        if args.set_bank < 0:
            print("save: --set-bank cannot be negative", file=sys.stderr)
            return 1
        if u32(data, MONEY) != args.set_bank:
            put_u32(data, MONEY, args.set_bank)
            changed = True
            print(f"profile: bank set to {args.set_bank}")
    if args.set_save_mode is not None:
        autosave = 1 if args.set_save_mode == "autosave" else 0
        prompt = 1 if args.set_save_mode in ("autosave", "prompt") else 0
        if data[AUTOSAVE] != autosave or data[PROMPT] != prompt:
            data[AUTOSAVE] = autosave
            data[PROMPT] = prompt
            changed = True
            print(f"profile: save mode set to {args.set_save_mode}")

    needs_catalog = bool(
        args.set_level or args.improve_existing or args.optimize_tuning
        or args.optimize_tuning_car
    )
    if needs_catalog:
        catalog = PerformanceCatalog.find_for_profile(path, args.game_root)
        if catalog is None:
            print(
                "save: GLOBALB.BUN not found; use --game-root or NFSU2_GAME_ROOT for performance edits",
                file=sys.stderr,
            )
            return 1
        edits: dict[str, dict[int, int]] = {}
        for car_id, category, level in args.set_level or []:
            edits.setdefault(car_id, {})[category] = level
        try:
            if edits:
                lines = apply_car_edits(data, garage_data, catalog, edits)
                for line in lines:
                    print(line)
                if lines:
                    changed = True
            if args.improve_existing:
                lines = improve_existing_categories(data, garage_data, catalog)
                if lines:
                    changed = True
                    for line in lines:
                        print(line)
                else:
                    print("performance: no owned categories needed improvement")
            if args.optimize_tuning or args.optimize_tuning_car:
                target_ids = None if args.optimize_tuning else list(args.optimize_tuning_car)
                lines = optimize_fine_tuning(data, garage_data, catalog, target_ids)
                if lines:
                    changed = True
                    for line in lines:
                        print(line)
                else:
                    print("tuning: setups were already optimized")
        except ValueError as error:
            print(f"save: {error}", file=sys.stderr)
            return 1
        if garage_data is not None and update_garage_fingerprint(garage_data, bytes(data)):
            garage_changed = True
            print("garage: profile fingerprint updated")

    if not sealed_right(data):
        seal(data)
        changed = True
        print("profile: checksums resealed")
    if args.dry_run:
        print("dry-run: no files changed")
        return 0
    if changed:
        profile_backup, garage_backup = write_profile_and_garage(
            path,
            garage_path,
            data,
            garage_data
            if (garage_changed or args.set_level or args.improve_existing
                or args.optimize_tuning or args.optimize_tuning_car)
            else None,
        )
        if profile_backup:
            print(f"backup: {profile_backup}")
        print(f"wrote: {path}")
        if garage_backup:
            print(f"backup: {garage_backup}")
            print(f"wrote: {garage_path}")
    elif garage_changed and garage_data is not None:
        gbackup = backup(garage_path)
        print(f"backup: {gbackup}")
        garage_path.write_bytes(garage_data)
        print(f"wrote: {garage_path}")
    else:
        print("nothing to change")
    return 0


def cmd_backup(args: argparse.Namespace) -> int:
    path = resolve_profile(Path(args.profile))
    profile_backup, garage_backup = backup_pair(path)
    print(f"backup: {profile_backup}")
    if garage_backup is not None:
        print(f"backup: {garage_backup}")
    return 0


def cmd_restore(args: argparse.Namespace) -> int:
    path = resolve_profile(Path(args.profile))
    src, gsrc = restore_latest_backup(path)
    if src is None:
        print(f"save: no backups found for {path}", file=sys.stderr)
        return 1
    print(f"restored: {path} <- {src}")
    if gsrc is not None:
        print(f"restored: {path.parent / 'GARAGE.DAT'} <- {gsrc}")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    inspect = sub.add_parser("inspect", help="show profile, checksums and mod data")
    inspect.add_argument("profile")
    inspect.add_argument("--game-root", default=None,
                         help="game folder containing GLOBAL/GLOBALB.BUN")
    inspect.set_defaults(func=cmd_inspect)
    repair = sub.add_parser("repair", help="reseal checksums and optionally clean mod data")
    repair.add_argument("profile")
    repair.add_argument("--strip-mod-cars", action="store_true",
                        help="remove cars whose type is not in the stock game")
    repair.add_argument("--clean-sidecars", action="store_true",
                        help="remove mod sidecar files (MODPARTS.DAT, MODPARTS.NEW, BF/)")
    repair.add_argument("--set-level", action="append", type=parse_car_level_arg, default=None,
                        metavar="CAR:INDEX:CATEGORY=LEVEL",
                        help="edit an existing performance category (repeatable)")
    repair.add_argument("--improve-existing", action="store_true",
                        help="raise only already-owned categories to level 3 (never adds categories)")
    repair.add_argument("--optimize-tuning", action="store_true",
                        help="optimize the five fine-tuning setups for every owned car "
                             "without changing performance category levels")
    repair.add_argument("--optimize-tuning-car", action="append", default=None,
                        metavar="CAR",
                        help="optimize fine-tuning only for this owned car id (repeatable, e.g. career:1)")
    repair.add_argument("--game-root", default=None,
                        help="game folder containing GLOBAL/GLOBALB.BUN")
    repair.add_argument("--set-bank", type=int, default=None,
                        help="set career bank/cash")
    repair.add_argument("--set-save-mode", choices=("autosave", "prompt", "off"), default=None,
                        help="set the game's Save option")
    repair.add_argument("--dry-run", action="store_true")
    repair.set_defaults(func=cmd_repair)
    backup_cmd = sub.add_parser("backup", help="create a manual backup of profile and garage")
    backup_cmd.add_argument("profile")
    backup_cmd.set_defaults(func=cmd_backup)
    restore = sub.add_parser("restore", help="restore the latest automatic backup")
    restore.add_argument("profile")
    restore.set_defaults(func=cmd_restore)
    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
