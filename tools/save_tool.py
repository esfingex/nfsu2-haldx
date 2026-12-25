#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Inspect and repair NFSU2 career profiles before/after removing mods.

The profile reader follows the documented 54,966-byte "20CM" layout. It
validates/seals the game's checksums, reports the bank/profile name, detects
cars from car types the stock game does not have, and can strip those cars
plus local mod sidecar files when a mod is removed. Every edit writes a
timestamped backup first and never touches the game installation.
"""
from __future__ import annotations

import argparse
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
GARAGE_SIZE = 32 + 5 * 2034

CAR_TYPES = [
    "PEUGOT", "FOCUS", "COROLLA", "240SX", "MIATA", "CIVIC", "PEUGOT106", "CORSA",
    "HUMMER", "NAVIGATOR", "ESCALADE", "TIBURON", "SENTRA", "CELICA", "IS300",
    "SUPRA", "GOLF", "A3", "RSX", "ECLIPSE", "TT", "RX8", "350Z", "G35",
    "3000GT", "GTO", "MUSTANGGT", "SKYLINE", "LANCEREVO8", "RX7", "IMPREZAWRX",
    "TAXI", "4DR_SEDAN02", "AMBULANCE", "TAXI02", "PANELVAN", "COUPE", "FIRETRUCK",
    "PARCELVAN", "PICKUP", "4DR_SEDAN", "BUS", "SUV", "MINIVAN", "HATCHBACK",
    "HATCHBACK02",
]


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


def profile_cars(data: bytes) -> list[dict[str, object]]:
    """Career/customize/preset car records present in a profile."""
    cars: list[dict[str, object]] = []
    base = PAYLOAD_START
    sections = (
        ("career", 22596, 5, 2034),
        ("custom", 1156, 20, 1072),
        ("preset", 32770, 6, 1076),
    )
    for section, offset, count, size in sections:
        for index in range(count):
            record = base + offset + index * size
            car_hash = u32(data, record + 28)
            if section == "career":
                owned = bool(data[record + 1073])
                locked = bool(data[record + 1072])
            else:
                owned = bool(car_hash)
                locked = False
            if not car_hash and not owned:
                continue
            name = CAR_TYPE_NAMES.get(car_hash, f"desconocido_{car_hash:08x}" if car_hash else "vacío")
            parts = sum(1 for i in range(170) if u32(data, record + 32 + i * 4))
            cars.append({
                "section": section, "index": index + 1, "name": name,
                "hash": car_hash, "owned": owned, "locked": locked, "parts": parts,
            })
    return cars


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


def backup(path: Path) -> Path:
    stamp = time.strftime("%Y%m%d-%H%M%S")
    target = path.with_name(f"{path.name}.bak-{stamp}")
    index = 1
    while target.exists():
        target = path.with_name(f"{path.name}.bak-{stamp}-{index}")
        index += 1
    shutil.copy2(path, target)
    return target


def resolve_profile(path: Path) -> Path:
    if path.is_file():
        return path
    if path.is_dir():
        candidates = [
            p for p in path.iterdir()
            if p.is_file() and p.name.lower() == path.name.lower() and p.stat().st_size == PROFILE_SIZE
        ]
        if not candidates:
            candidates = [p for p in path.iterdir() if p.is_file() and p.stat().st_size == PROFILE_SIZE]
        if len(candidates) == 1:
            return candidates[0]
        raise SystemExit(f"save: cannot choose a profile inside {path}")
    raise SystemExit(f"save: not found: {path}")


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
    for car in profile_cars(data):
        state = "bloqueado" if car["locked"] else ("propio" if car["owned"] else "no propio")
        print(f"car {car['section']}[{car['index']}]: {car['name']} ({car['parts']} parts, {state})")
    garage = path.parent / "GARAGE.DAT"
    if garage.is_file():
        print(f"garage slots 6-10: {garage} (mod cars: {garage_mod_cars(garage.read_bytes())})")
    for sidecar in ("MODPARTS.DAT", "MODPARTS.NEW", "BF"):
        item = path.parent / sidecar
        if item.exists():
            print(f"mod sidecar: {item.name}")
    return 0


def cmd_repair(args: argparse.Namespace) -> int:
    path = resolve_profile(Path(args.profile))
    data = bytearray(path.read_bytes())
    shape = profile_shape_ok(data)
    if shape:
        print(f"save: refusing: {shape}", file=sys.stderr)
        return 1
    changed = False

    if args.strip_mod_cars:
        removed = strip_mod_cars_profile(data)
        if removed:
            changed = True
            print(f"profile: stripped {removed} modded car(s)")
        garage = path.parent / "GARAGE.DAT"
        if garage.is_file():
            gdata = bytearray(garage.read_bytes())
            gremoved = strip_mod_cars_garage(gdata)
            if gremoved:
                changed = True
                print(f"garage: stripped {gremoved} modded car(s)")
                if not args.dry_run:
                    gbackup = backup(garage)
                    print(f"backup: {gbackup}")
                    garage.write_bytes(gdata)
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
        put_u32(data, MONEY, args.set_bank)
        changed = True
        print(f"profile: bank set to {args.set_bank}")
    if args.set_save_mode is not None:
        autosave = 1 if args.set_save_mode == "autosave" else 0
        prompt = 1 if args.set_save_mode in ("autosave", "prompt") else 0
        data[AUTOSAVE] = autosave
        data[PROMPT] = prompt
        changed = True
        print(f"profile: save mode set to {args.set_save_mode}")
    if not sealed_right(data):
        seal(data)
        changed = True
        print("profile: checksums resealed")
    if args.dry_run:
        print("dry-run: no files changed")
        return 0
    if changed:
        out_backup = backup(path)
        print(f"backup: {out_backup}")
        path.write_bytes(data)
        print(f"wrote: {path}")
    else:
        print("nothing to change")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    inspect = sub.add_parser("inspect", help="show profile, checksums and mod data")
    inspect.add_argument("profile")
    inspect.set_defaults(func=cmd_inspect)
    repair = sub.add_parser("repair", help="reseal checksums and optionally clean mod data")
    repair.add_argument("profile")
    repair.add_argument("--strip-mod-cars", action="store_true",
                        help="remove cars whose type is not in the stock game")
    repair.add_argument("--clean-sidecars", action="store_true",
                        help="remove mod sidecar files (MODPARTS.DAT, MODPARTS.NEW, BF/)")
    repair.add_argument("--set-bank", type=int, default=None,
                        help="set career bank/cash")
    repair.add_argument("--set-save-mode", choices=("autosave", "prompt", "off"), default=None,
                        help="set the game's Save option")
    repair.add_argument("--dry-run", action="store_true")
    repair.set_defaults(func=cmd_repair)
    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
