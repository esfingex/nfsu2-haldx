#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Tests for tools/save_tool.py using synthetic profile and GLOBALB data."""
import importlib.util
import math
import struct
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("save_tool", ROOT / "tools" / "save_tool.py")
save_tool = importlib.util.module_from_spec(spec)
sys.modules["save_tool"] = save_tool
spec.loader.exec_module(save_tool)


def chunk(cid: int, payload: bytes) -> bytes:
    return struct.pack("<II", cid, len(payload)) + payload


def make_bun() -> bytes:
    """Minimal GLOBALB.BUN with CarTypeInfo records and a synthetic package table."""
    records = bytearray()
    for index, name in enumerate(save_tool.CAR_TYPES):
        rec = bytearray(save_tool.CARTYPE_RECORD_SIZE)
        encoded = name.encode("ascii")
        rec[:len(encoded)] = encoded
        struct.pack_into("<I", rec, 0xD0, save_tool.bstring_hash(name))
        # CarTypeInfo physics block (+0x110): neutral car with a flat torque curve.
        struct.pack_into("<f", rec, 0x110 + 0x110, 1.0)       # mass (tonnes)
        struct.pack_into("<f", rec, 0x110 + 0x110, 1.0)
        struct.pack_into("<f", rec, 0x110 + 0x1F0, 800.0)    # rpm idle
        struct.pack_into("<f", rec, 0x110 + 0x1F4, 6500.0)
        struct.pack_into("<f", rec, 0x110 + 0x1F8, 7000.0)   # rpm max
        for i in range(9):
            struct.pack_into("<f", rec, 0x110 + 0x200 + i * 4, 0.12)
        struct.pack_into("<f", rec, 0x110 + 0x260, 0.000375)  # drag
        struct.pack_into("<f", rec, 0x110 + 0x290, 0.0)        # no governor
        struct.pack_into("<f", rec, 0x110 + 0x1B0, 0.8)       # efficiency
        struct.pack_into("<f", rec, 0x110 + 0x1B8, 4.0)       # final drive
        struct.pack_into("<f", rec, 0x110 + 0x1BC, 4.0)       # final drive
        struct.pack_into("<f", rec, 0x110 + 0x1CC, 99.0)      # unrelated coefficient
        struct.pack_into("<i", rec, 0x110 + 0x1C8, 5)         # gear count
        struct.pack_into("<f", rec, 0x110 + 0x20, 0.3)        # wheel radius
        for gear in range(5):
            struct.pack_into("<f", rec, 0x110 + 0x1D0 + 4 * (2 + gear), 3.0 - 0.4 * gear)
        # Engine/turbo/ECU helper tables (nonzero so edits change metrics).
        for i in range(9):
            struct.pack_into("<f", rec, 0x110 + 0x420 + i * 4, 0.01)
            struct.pack_into("<f", rec, 0x110 + 0x510 + i * 4, 0.005)
            struct.pack_into("<f", rec, 0x110 + 0x4E0 + i * 4, 0.004)
        records += rec

    cat_chunk = chunk(0x34600, b"\x00" * 8 + bytes(records))

    table = bytearray()
    for category in range(10):
        for level in range(1, 4):
            record = bytearray(save_tool.PERF_RECORD_SIZE)
            package_id = category * 3 + (level - 1)
            struct.pack_into("<III", record, 0, category, level, 1)
            ent = bytearray(save_tool.PERF_ENTRY_SIZE)
            struct.pack_into("<I", ent, 0, package_id)
            effects = [-1.0] * 4
            for k in range(save_tool.PERF_CHANNELS[category]):
                effects[k] = level / 3.0
            struct.pack_into("<4f", ent, save_tool.PERF_ENTRY_TEXTURES_OFFSET, *effects)
            conflicts = [0xFFFFFFFF] * save_tool.PERF_ENTRY_CONFLICT_COUNT
            for lower in range(1, level):
                conflicts[lower - 1] = category * 3 + (lower - 1)
            struct.pack_into(
                f"<{save_tool.PERF_ENTRY_CONFLICT_COUNT}I",
                ent, save_tool.PERF_ENTRY_CONFLICTS_OFFSET, *conflicts,
            )
            record[0xC:0xC + save_tool.PERF_ENTRY_SIZE] = ent
            table += record
    perf_chunk = chunk(0x80034A10, chunk(save_tool.PERF_TABLE_CHUNK, bytes(table)))
    return cat_chunk + perf_chunk


def make_profile(name: str = "TestPlayer", bank: int = 1234) -> bytearray:
    data = bytearray(save_tool.PROFILE_SIZE)
    data[:4] = b"20CM"
    struct.pack_into("<I", data, 4, save_tool.PROFILE_SIZE)
    struct.pack_into("<I", data, 8, 8)
    struct.pack_into("<I", data, 12, save_tool.PAYLOAD)
    struct.pack_into("<I", data, 28, save_tool.VERSION)
    struct.pack_into("<I", data, 32, save_tool.PAYLOAD)
    data[save_tool.NAME:save_tool.NAME + len(name)] = name.encode("ascii")
    struct.pack_into("<I", data, save_tool.MONEY, bank)
    data[save_tool.AUTOSAVE] = 1
    data[save_tool.PROMPT] = 1
    save_tool.seal(data)
    return data


def set_career_car(data: bytearray, catalog: save_tool.PerformanceCatalog,
                   slot: int, car_type: str, flags: bytearray,
                   owned: bool = True, locked: bool = False) -> int:
    record = save_tool.PAYLOAD_START + save_tool.CAREER_AT + slot * save_tool.CAREER_SZ
    struct.pack_into("<I", data, record + 28, save_tool.bstring_hash(car_type))
    data[record + save_tool.OWNED_OFFSET] = int(owned)
    data[record + save_tool.LOCKED_OFFSET] = int(locked)
    data[record + save_tool.PERF_PARTS_OFFSET:
         record + save_tool.PERF_PARTS_OFFSET + save_tool.PERF_PARTS_SIZE] = flags
    levels = catalog.effect_levels(flags)
    struct.pack_into("<10f", data, record + save_tool.PERF_OFFSET, *levels)
    return record


def test_checksum_and_roundtrip() -> None:
    data = make_profile()
    assert save_tool.profile_shape_ok(data) is None
    assert save_tool.sealed_right(data)
    assert save_tool.profile_name(data) == "TestPlayer"
    assert save_tool.save_mode(data) == "autosave"
    assert save_tool.u32(data, save_tool.MONEY) == 1234
    data[save_tool.MONEY] ^= 1
    assert not save_tool.sealed_right(data)
    save_tool.seal(data)
    assert save_tool.sealed_right(data)


def test_strip_mod_cars() -> None:
    data = make_profile()
    base = save_tool.PAYLOAD_START
    struct.pack_into("<I", data, base + 22596 + 28, next(iter(save_tool.CAR_TYPE_HASHES)))
    struct.pack_into("<I", data, base + 22596 + 2034 + 28, 0x1234ABCD)
    assert save_tool.count_mod_cars_in_profile(data) == 1
    assert save_tool.strip_mod_cars_profile(data) == 1
    assert save_tool.count_mod_cars_in_profile(data) == 0


def test_cli_repair_backup_restore() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        profile = folder / "TestPlayer"
        data = make_profile()
        base = save_tool.PAYLOAD_START
        struct.pack_into("<I", data, base + 22596 + 28, 0x1234ABCD)
        profile.write_bytes(data)
        assert save_tool.main(["repair", str(folder), "--strip-mod-cars"]) == 0
        repaired = profile.read_bytes()
        assert save_tool.sealed_right(repaired)
        assert save_tool.count_mod_cars_in_profile(repaired) == 0
        backups = list(folder.glob("TestPlayer.bak-*"))
        assert len(backups) == 1
        assert save_tool.main(["repair", str(profile), "--set-bank", "999999",
                               "--set-save-mode", "prompt"]) == 0
        edited = profile.read_bytes()
        assert save_tool.sealed_right(edited)
        assert save_tool.u32(edited, save_tool.MONEY) == 999999
        assert save_tool.save_mode(edited) == "prompt"
        assert save_tool.main(["restore", str(profile)]) == 0
        # Latest backup is the state before the bank edit.
        assert save_tool.u32(profile.read_bytes(), save_tool.MONEY) == 1234


def test_latest_backup_uses_timestamp_name() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        profile = folder / "sfx"
        current = make_profile(bank=10)
        old = make_profile(bank=20)
        new = make_profile(bank=30)
        profile.write_bytes(current)
        old_bak = folder / "sfx.bak-20260101-000000"
        new_bak = folder / "sfx.bak-20260102-000000"
        old_bak.write_bytes(old)
        new_bak.write_bytes(new)
        # Simulate copy2 preserving old mtimes in an order opposite to the name.
        import os
        os.utime(old_bak, (2_000_000_000, 2_000_000_000))
        os.utime(new_bak, (1_000_000_000, 1_000_000_000))
        assert save_tool.latest_backup(profile) == new_bak
        src, _ = save_tool.restore_latest_backup(profile)
        assert src == new_bak
        assert save_tool.u32(profile.read_bytes(), save_tool.MONEY) == 30


def test_auto_and_manual_backup() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        profile = folder / "sfx"
        profile.write_bytes(make_profile(bank=40))
        pbackup, gbackup = save_tool.ensure_game_backup(profile)
        assert pbackup is not None and gbackup is None
        assert len(list(folder.glob("sfx.bak-*"))) == 1
        # Same content: no duplicate automatic backup.
        assert save_tool.ensure_game_backup(profile) == (None, None)
        assert len(list(folder.glob("sfx.bak-*"))) == 1
        # New game save: automatic backup captures the new content.
        profile.write_bytes(make_profile(bank=50))
        pbackup2, _ = save_tool.ensure_game_backup(profile)
        assert pbackup2 is not None
        assert len(list(folder.glob("sfx.bak-*"))) == 2
        # Manual backup always creates a fresh copy, even if unchanged.
        manual, _ = save_tool.backup_pair(profile)
        assert manual.is_file()
        assert len(list(folder.glob("sfx.bak-*"))) == 3
        assert save_tool.main(["backup", str(profile)]) == 0
        assert len(list(folder.glob("sfx.bak-*"))) == 4


def test_catalog_levels_and_locked_edits(tmp_path: Path) -> None:
    root = tmp_path
    (root / "GLOBAL").mkdir()
    bun_path = root / "GLOBAL" / "GLOBALB.BUN"
    bun_path.write_bytes(make_bun())
    folder = root / "NFS Underground 2" / "sfx"
    folder.mkdir(parents=True)
    profile = folder / "sfx"
    data = make_profile()
    catalog = save_tool.PerformanceCatalog(bun_path)

    flags_car1 = bytearray(save_tool.PERF_PARTS_SIZE)
    flags_car1[3 * 3 + 0] = 1  # Engine level 1
    rec1 = set_career_car(data, catalog, 0, "PEUGOT106", flags_car1)
    flags_car2 = bytearray(save_tool.PERF_PARTS_SIZE)
    flags_car2[5 * 3 + 0] = 1  # Suspension level 1
    rec2 = set_career_car(data, catalog, 1, "SUPRA", flags_car2)
    flags_locked = bytearray(save_tool.PERF_PARTS_SIZE)
    flags_locked[3 * 3 + 0] = 1
    rec3 = set_career_car(data, catalog, 2, "FOCUS", flags_locked, locked=True)
    set_career_car(data, catalog, 3, "CIVIC", bytearray(save_tool.PERF_PARTS_SIZE), owned=False)
    # Locked/not-owned/presets must not appear as owned cars.
    owned = save_tool.owned_cars(data)
    assert [car["car_id"] for car in owned] == ["career:1", "career:2"], owned

    # Visual data, unique tuning flags, dyno setups and record tail are untouched.
    struct.pack_into("<I", data, rec1 + 32, 0x12345678)
    struct.pack_into("<I", data, rec1 + save_tool.PERF_FLAGS_OFFSET, 0x11223344)
    data[rec1 + save_tool.TUNING_OFFSET:rec1 + save_tool.TUNING_OFFSET + 41] = bytes([0x67] * 41)
    data[rec1 + 1074:rec1 + 1080] = b"tail!!"
    assert catalog.effect_levels(flags_car1)[3] == 1.0
    assert catalog.effect_levels(flags_car2)[5] == 1.0

    # Editing an absent category is refused (missing categories stay blocked).
    copy_data = bytearray(data)
    try:
        save_tool.apply_car_edits(copy_data, None, catalog, {"career:1": {0: 1}})
        raise AssertionError("missing category edit should fail")
    except ValueError:
        pass
    # Locked cars are refused as well.
    try:
        save_tool.apply_car_edits(copy_data, None, catalog, {"career:3": {3: 2}})
        raise AssertionError("locked car edit should fail")
    except ValueError:
        pass

    # Manual edit of an owned category changes only that category.
    changed = save_tool.apply_car_edits(data, None, catalog, {"career:1": {3: 3}})
    assert changed, "expected a level change"
    assert data[rec1 + save_tool.PERF_PARTS_OFFSET + 3 * 3 + 2] == 1
    assert data[rec1 + save_tool.PERF_PARTS_OFFSET + 3 * 3 + 0] == 0
    assert abs(struct.unpack_from("<f", data, rec1 + save_tool.PERF_OFFSET + 3 * 4)[0] - 3.0) < 1e-5
    assert abs(struct.unpack_from("<f", data, rec1 + save_tool.PERF_OFFSET)[0]) < 1e-6
    assert struct.unpack_from("<I", data, rec1 + 32)[0] == 0x12345678
    assert struct.unpack_from("<I", data, rec1 + save_tool.PERF_FLAGS_OFFSET)[0] == 0x11223344
    assert data[rec1 + save_tool.TUNING_OFFSET:rec1 + save_tool.TUNING_OFFSET + 41] == bytes([0x67] * 41)
    assert data[rec1 + 1074:rec1 + 1080] == b"tail!!"
    assert save_tool.sealed_right(data)

    # Option C raises only already-owned categories; absent categories stay empty.
    improve_data = bytearray(data)
    before2 = bytes(improve_data[rec2:rec2 + save_tool.CAREER_SZ])
    lines = save_tool.improve_existing_categories(improve_data, None, catalog)
    assert len(lines) == 1 and "SUPRA" in lines[0], lines
    after2_levels = struct.unpack_from("<10f", improve_data, rec2 + save_tool.PERF_OFFSET)
    assert abs(after2_levels[5] - 3.0) < 1e-5
    assert all(abs(after2_levels[i]) < 1e-6 for i in range(10) if i != 5)
    assert improve_data[rec2 + save_tool.PERF_PARTS_OFFSET + 5 * 3 + 2] == 1
    assert sum(1 for v in improve_data[rec2 + save_tool.PERF_PARTS_OFFSET:
                                          rec2 + save_tool.PERF_PARTS_OFFSET + 68] if v) == 1
    assert bytes(improve_data[rec2 + 32:rec2 + 712]) == before2[32:712]
    locked_levels = struct.unpack_from("<10f", improve_data, rec3 + save_tool.PERF_OFFSET)
    assert abs(locked_levels[3] - 1.0) < 1e-5

    # Metrics are computed from game tables; tuning curves alter them.
    default_metrics = catalog.car_metrics(save_tool.bstring_hash("PEUGOT106"),
                                           bytes(flags_car1), save_tool.DEFAULT_TUNING_SETUP)
    custom_setup = bytearray(save_tool.DEFAULT_TUNING_SETUP)
    custom_setup[0x17:0x20] = bytes([120] * 9)
    tuned_metrics = catalog.car_metrics(save_tool.bstring_hash("PEUGOT106"),
                                         bytes(flags_car1), bytes(custom_setup))
    for key in ("power_kw", "power_hp", "torque_nm", "mass_kg", "top_speed_kmh", "rating", "class"):
        assert key in default_metrics
    assert default_metrics["power_hp"] > 0 and default_metrics["top_speed_kmh"] > 0
    # 0x1CC is not the final drive; a bogus value there must not collapse speed.
    assert default_metrics["top_speed_kmh"] > 80.0
    assert default_metrics["rating"] > 0 and default_metrics["class"] in (0, 1, 2, 3)
    assert tuned_metrics["torque_nm"] > default_metrics["torque_nm"]

    # CLI edit with --game-root, GARAGE fingerprint update, backup and restore.
    profile.write_bytes(data)
    garage = folder / "GARAGE.DAT"
    gdata = bytearray(save_tool.GARAGE_SIZE)
    struct.pack_into("<8I", gdata, 0, save_tool.GARAGE_MAGIC, 1,
                     save_tool.garage_fingerprint(data) & 0xFFFFFFFF,
                     save_tool.garage_fingerprint(data) >> 32, 0, 0, 0, 0)
    gdata[32:32 + save_tool.CAREER_SZ] = data[rec1:rec1 + save_tool.CAREER_SZ]
    for slot in range(1, 5):
        off = 32 + slot * save_tool.CAREER_SZ
        gdata[off + save_tool.LOCKED_OFFSET] = 1
    garage.write_bytes(gdata)
    old_fp = (save_tool.u32(gdata, 8), save_tool.u32(gdata, 12))
    assert save_tool.main(["repair", str(profile), "--game-root", str(root),
                           "--set-level", "career:1:3=2", "--set-level", "garage:1:3=2"]) == 0
    after = profile.read_bytes()
    assert save_tool.sealed_right(after)
    gafter = garage.read_bytes()
    assert save_tool.garage_shape_ok(gafter)
    new_fp = (save_tool.u32(gafter, 8), save_tool.u32(gafter, 12))
    expected = save_tool.garage_fingerprint(after)
    assert new_fp == (expected & 0xFFFFFFFF, expected >> 32) and new_fp != old_fp
    assert len(list(folder.glob("sfx.bak-*"))) == 1
    assert len(list(folder.glob("GARAGE.DAT.bak-*"))) == 1
    assert save_tool.main(["restore", str(profile)]) == 0
    assert profile.read_bytes() == data
    assert garage.read_bytes() == gdata
    # Folder resolver ignores timestamped backups even when they are valid profiles.
    profile_backup = folder / "prof.bak-20260101-000000"
    profile_backup.write_bytes(data)
    assert save_tool.resolve_profile(folder) == profile


def test_optimize_fine_tuning(tmp_path: Path) -> None:
    root = tmp_path
    (root / "GLOBAL").mkdir()
    bun_path = root / "GLOBAL" / "GLOBALB.BUN"
    bun_path.write_bytes(make_bun())
    catalog = save_tool.PerformanceCatalog(bun_path)
    data = make_profile(bank=555)

    # Car 1: level 1 NOS/engine/turbo/suspension.  Car 2: engine + suspension only.
    flags1 = bytearray(save_tool.PERF_PARTS_SIZE)
    for category in (2, 3, 4, 5):
        flags1[category * 3 + 0] = 1
    rec1 = set_career_car(data, catalog, 0, "PEUGOT106", flags1)
    flags2 = bytearray(save_tool.PERF_PARTS_SIZE)
    for category in (3, 5):
        flags2[category * 3 + 0] = 1
    rec2 = set_career_car(data, catalog, 1, "SUPRA", flags2)
    struct.pack_into("<I", data, rec1 + 32, 0xCAFEBABE)
    struct.pack_into("<I", data, rec1 + save_tool.PERF_FLAGS_OFFSET, 0x0BADF00D)
    data[rec1 + 1074:rec1 + 1080] = b"tail00"
    for mode in range(5):
        off = rec1 + save_tool.TUNING_OFFSET + mode * save_tool.TUNING_SLOT_SIZE
        data[off:off + save_tool.TUNING_SLOT_SIZE] = bytes([0x64]) * save_tool.TUNING_SLOT_SIZE
    before1 = bytes(data[rec1:rec1 + save_tool.CAREER_SZ])
    before2 = bytes(data[rec2:rec2 + save_tool.CAREER_SZ])

    lines = save_tool.optimize_fine_tuning(data, None, catalog)
    assert len(lines) == 2 and all("ajuste fino optimizado" in line for line in lines), lines
    assert save_tool.sealed_right(data)

    # Only the 5x41 tuning block of each selected car changes.
    after1 = bytes(data[rec1:rec1 + save_tool.CAREER_SZ])
    after2 = bytes(data[rec2:rec2 + save_tool.CAREER_SZ])
    tune_start = save_tool.TUNING_OFFSET
    tune_end = tune_start + save_tool.TUNING_SIZE
    assert after1[:tune_start] == before1[:tune_start]
    assert after1[tune_end:] == before1[tune_end:]
    assert after2[:tune_start] == before2[:tune_start]
    assert after2[tune_end:] == before2[tune_end:]
    # Performance levels/packages were not upgraded to level 3.
    after_flags1 = bytes(data[rec1 + save_tool.PERF_PARTS_OFFSET:
                               rec1 + save_tool.PERF_PARTS_OFFSET + save_tool.PERF_PARTS_SIZE])
    assert after_flags1 == bytes(flags1)
    after_levels1 = struct.unpack_from("<10f", data, rec1 + save_tool.PERF_OFFSET)
    assert abs(after_levels1[3] - 1.0) < 1e-5 and abs(after_levels1[5] - 1.0) < 1e-5
    assert not save_tool._car_from_record("career", 1, data, rec1)["perf_maxed"]

    cars = {str(car["car_id"]): car for car in save_tool.owned_cars(data)}
    car1 = cars["career:1"]
    car2 = cars["career:2"]
    for car in (car1, car2):
        setups = car["tuning_setups"]
        assert len(set(setups)) == 5, "each driving mode should have its own setup"
        for setup in setups:
            assert len(setup) == save_tool.TUNING_SLOT_SIZE
            assert all(0 <= value <= 200 for value in setup)
            assert sum(setup[23:32]) == 900
            assert sum(setup[32:41]) == 900
        assert setups[0][23:32] != setups[4][23:32]
    # Drag setup is tuned for launch: rear shocks softer, final drive shorter.
    drag = car1["tuning_setups"][3]
    circuit = car1["tuning_setups"][4]
    assert drag[3] < circuit[3]
    assert drag[9] > circuit[9]
    assert drag[17] > circuit[17]
    # Car 1 owns NOS/turbo; car 2 does not, so its NOS/turbo bytes stay neutral.
    assert car1["tuning_setups"][0][16:18] != bytes([100, 100])
    assert car1["tuning_setups"][0][32:41] != bytes([100] * 9)
    assert car2["tuning_setups"][0][16:18] == bytes([100, 100])
    assert car2["tuning_setups"][0][32:41] == bytes([100] * 9)

    # Metrics should not regress versus the old/neutral setup for any mode.
    for car in (car1, car2):
        for mode, setup in enumerate(car["tuning_setups"]):
            old_setup = bytes([0x64]) * save_tool.TUNING_SLOT_SIZE
            old_m = catalog.car_metrics(int(car["hash"]), bytes(car["perf_flags"]), old_setup)
            new_m = catalog.car_metrics(int(car["hash"]), bytes(car["perf_flags"]), setup)
            assert new_m["rating"] >= old_m["rating"] - 1e-6, (car["car_id"], mode)
            assert new_m["top_speed_kmh"] >= old_m["top_speed_kmh"] - 1e-6, (car["car_id"], mode)

    # CLI --optimize-tuning-car updates only the requested car and Garage fingerprint.
    data[rec1 + tune_start:rec1 + tune_end] = before1[tune_start:tune_end]
    save_tool.seal(data)
    folder = root / "NFS Underground 2" / "sfx"
    folder.mkdir(parents=True)
    profile = folder / "sfx"
    profile.write_bytes(data)
    garage = folder / "GARAGE.DAT"
    gdata = bytearray(save_tool.GARAGE_SIZE)
    struct.pack_into("<8I", gdata, 0, save_tool.GARAGE_MAGIC, 1,
                     save_tool.garage_fingerprint(data) & 0xFFFFFFFF,
                     save_tool.garage_fingerprint(data) >> 32, 0, 0, 0, 0)
    for slot in range(5):
        off = 32 + slot * save_tool.CAREER_SZ
        gdata[off + save_tool.LOCKED_OFFSET] = 1
    gdata[32:32 + save_tool.CAREER_SZ] = data[rec1:rec1 + save_tool.CAREER_SZ]
    garage.write_bytes(gdata)
    old_fp = (save_tool.u32(gdata, 8), save_tool.u32(gdata, 12))
    rec2_before = bytes(data[rec2:rec2 + save_tool.CAREER_SZ])
    assert save_tool.main([
        "repair", str(profile), "--game-root", str(root),
        "--optimize-tuning-car", "career:1",
        "--optimize-tuning-car", "garage:1",
    ]) == 0
    after_profile = profile.read_bytes()
    assert save_tool.sealed_right(after_profile)
    assert bytes(after_profile[rec2:rec2 + save_tool.CAREER_SZ]) == rec2_before
    assert bytes(after_profile[rec1 + tune_start:rec1 + tune_end]) != bytes(data[rec1 + tune_start:rec1 + tune_end])
    gafter = garage.read_bytes()
    assert save_tool.garage_shape_ok(gafter)
    new_fp = (save_tool.u32(gafter, 8), save_tool.u32(gafter, 12))
    expected = save_tool.garage_fingerprint(after_profile)
    assert new_fp == (expected & 0xFFFFFFFF, expected >> 32) and new_fp != old_fp
    assert bytes(gafter[32 + tune_start:32 + tune_end]) != bytes(gdata[32 + tune_start:32 + tune_end])
    assert len(list(folder.glob("sfx.bak-*"))) == 1
    assert len(list(folder.glob("GARAGE.DAT.bak-*"))) == 1

    # Dry-run does not write files.
    assert save_tool.main([
        "repair", str(profile), "--game-root", str(root),
        "--optimize-tuning", "--dry-run",
    ]) == 0
    assert profile.read_bytes() == after_profile


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        test_catalog_levels_and_locked_edits(Path(tmp))
    test_checksum_and_roundtrip()
    test_strip_mod_cars()
    test_cli_repair_backup_restore()
    test_latest_backup_uses_timestamp_name()
    test_auto_and_manual_backup()
    with tempfile.TemporaryDirectory() as tmp2:
        test_optimize_fine_tuning(Path(tmp2))
    print("save_tool tests: ok")
