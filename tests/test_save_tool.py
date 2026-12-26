#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Tests for tools/save_tool.py using a synthetic profile."""
import importlib.util
import struct
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("save_tool", ROOT / "tools" / "save_tool.py")
save_tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(save_tool)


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


def test_checksum_and_roundtrip() -> None:
    data = make_profile()
    assert save_tool.profile_shape_ok(data) is None
    assert save_tool.sealed_right(data)
    assert save_tool.profile_name(data) == "TestPlayer"
    assert save_tool.save_mode(data) == "autosave"
    assert save_tool.u32(data, save_tool.MONEY) == 1234
    # A stale checksum is detected and seal restores it.
    data[save_tool.MONEY] ^= 1
    assert not save_tool.sealed_right(data)
    save_tool.seal(data)
    assert save_tool.sealed_right(data)


def test_strip_mod_cars() -> None:
    data = make_profile()
    base = save_tool.PAYLOAD_START
    # Career slot 0 is a stock car, slot 1 is a car type from a removed mod.
    struct.pack_into("<I", data, base + 22596 + 28, next(iter(save_tool.CAR_TYPE_HASHES)))
    struct.pack_into("<I", data, base + 22596 + 2034 + 28, 0x1234ABCD)
    assert save_tool.count_mod_cars_in_profile(data) == 1
    removed = save_tool.strip_mod_cars_profile(data)
    assert removed == 1
    assert save_tool.count_mod_cars_in_profile(data) == 0


def test_cli_repair_backup() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        profile = folder / "TestPlayer"
        data = make_profile()
        # Mark a career slot as a modded car and make its checksum stale.
        base = save_tool.PAYLOAD_START
        struct.pack_into("<I", data, base + 22596 + 28, 0x1234ABCD)
        profile.write_bytes(data)
        repairs = save_tool.main(["repair", str(folder), "--strip-mod-cars"])
        assert repairs == 0
        repaired = profile.read_bytes()
        assert save_tool.sealed_right(repaired)
        assert save_tool.count_mod_cars_in_profile(repaired) == 0
        backups = list(folder.glob("TestPlayer.bak-*"))
        assert len(backups) == 1
        # Bank and save-mode edits reseal the profile too.
        assert save_tool.main(["repair", str(profile), "--set-bank", "999999",
                               "--set-save-mode", "prompt"]) == 0
        edited = profile.read_bytes()
        assert save_tool.sealed_right(edited)
        assert save_tool.u32(edited, save_tool.MONEY) == 999999
        assert save_tool.save_mode(edited) == "prompt"


def test_max_performance_owned_cars() -> None:
    data = make_profile()
    base = save_tool.PAYLOAD_START
    cars = [
        (base + save_tool.CAREER_AT + i * save_tool.CAREER_SZ,
         save_tool.bstring_hash(name), owned, locked)
        for i, (name, owned, locked) in enumerate((
            ("PEUGOT106", True, False),
            ("TIBURON", True, True),
            ("FOCUS", False, False),
            ("CIVIC", True, False),
        ))
    ]
    for record, car_hash, owned, locked in cars:
        struct.pack_into("<I", data, record + 28, car_hash)
        data[record + 1072] = int(locked)
        data[record + 1073] = int(owned)
    # Visual keys, tuning flags, dyno setups and serialized parts tail of the
    # fourth car must stay untouched.
    record = cars[3][0]
    struct.pack_into("<I", data, record + 32, 0x12345678)
    struct.pack_into("<I", data, record + save_tool.PERF_FLAGS_OFFSET, 0x11223344)
    data[record + save_tool.TUNING_OFFSET:record + save_tool.TUNING_OFFSET + 10] = b"\x01" * 10
    data[record + 1074:record + 1080] = b"tail!!"
    before_skipped = [bytes(data[r:r + save_tool.CAREER_SZ]) for r, _, _, _ in cars[1:3]]

    updated, already = save_tool.maximize_owned_car_performance(data)
    assert updated == ["career[1] PEUGOT106", "career[4] CIVIC"], updated
    assert already == []
    for index in (0, 3):
        record = cars[index][0]
        assert bytes(data[record + save_tool.PERF_OFFSET:
                          record + save_tool.PERF_OFFSET + 40]) == save_tool.MAX_PERF_LEVELS
        assert bytes(data[record + save_tool.PERF_PARTS_OFFSET:
                          record + save_tool.PERF_PARTS_OFFSET + 68]) == save_tool.MAX_PERF_PARTS
        perf = save_tool.car_performance(data, record)
        assert perf["perf_maxed"]
        assert perf["perf_installed"] == len(save_tool.MAX_PERF_PART_IDS) == 40
        assert perf["perf_levels"] == (3,) * 10
    for index in (1, 2):
        record = cars[index][0]
        assert bytes(data[record:record + save_tool.CAREER_SZ]) == before_skipped[index - 1]
    assert struct.unpack_from("<I", data, cars[3][0] + save_tool.PERF_FLAGS_OFFSET)[0] == 0x11223344
    assert bytes(data[cars[3][0] + save_tool.TUNING_OFFSET:
                     cars[3][0] + save_tool.TUNING_OFFSET + 10]) == b"\x01" * 10
    assert bytes(data[cars[3][0] + 1074:cars[3][0] + 1080]) == b"tail!!"
    assert struct.unpack_from("<I", data, cars[3][0] + 32)[0] == 0x12345678
    updated_again, already_again = save_tool.maximize_owned_car_performance(data)
    assert updated_again == []
    assert already_again == ["career[1] PEUGOT106", "career[4] CIVIC"]


def test_cli_max_performance_profile_and_garage() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        profile = folder / "TestPlayer"
        data = make_profile()
        base = save_tool.PAYLOAD_START
        record = base + save_tool.CAREER_AT
        struct.pack_into("<I", data, record + 28, save_tool.bstring_hash("PEUGOT106"))
        data[record + 1073] = 1
        profile.write_bytes(data)
        garage = folder / "GARAGE.DAT"
        gdata = bytearray(save_tool.GARAGE_SIZE)
        struct.pack_into("<8I", gdata, 0, save_tool.GARAGE_MAGIC, 1,
                         save_tool.garage_fingerprint(data) & 0xFFFFFFFF,
                         save_tool.garage_fingerprint(data) >> 32, 0, 0, 0, 0)
        slot = bytes(data[record:record + save_tool.CAREER_SZ])
        gdata[32:32 + save_tool.CAREER_SZ] = slot
        for index in range(1, 5):
            off = 32 + index * save_tool.CAREER_SZ
            gdata[off + 1072] = 1
        old_fp = (save_tool.u32(gdata, 8), save_tool.u32(gdata, 12))
        garage.write_bytes(gdata)

        before = bytes(data)
        assert save_tool.main(["repair", str(profile), "--max-performance", "--dry-run"]) == 0
        assert profile.read_bytes() == before
        assert garage.read_bytes() == gdata
        assert not list(folder.glob("*.bak-*"))

        assert save_tool.main(["repair", str(profile), "--max-performance"]) == 0
        after = profile.read_bytes()
        assert save_tool.sealed_right(after)
        assert save_tool.car_performance(after, save_tool.PAYLOAD_START + save_tool.CAREER_AT)["perf_maxed"]
        gafter = garage.read_bytes()
        assert save_tool.car_performance(gafter, 32)["perf_maxed"]
        new_fp = (save_tool.u32(gafter, 8), save_tool.u32(gafter, 12))
        expected_fp = save_tool.garage_fingerprint(after)
        assert new_fp == (expected_fp & 0xFFFFFFFF, expected_fp >> 32)
        assert new_fp != old_fp
        assert len(list(folder.glob("TestPlayer.bak-*"))) == 1
        assert len(list(folder.glob("GARAGE.DAT.bak-*"))) == 1

        assert save_tool.main(["repair", str(profile), "--max-performance"]) == 0
        assert len(list(folder.glob("TestPlayer.bak-*"))) == 1
        assert len(list(folder.glob("GARAGE.DAT.bak-*"))) == 1


if __name__ == "__main__":
    test_checksum_and_roundtrip()
    test_strip_mod_cars()
    test_cli_repair_backup()
    test_max_performance_owned_cars()
    test_cli_max_performance_profile_and_garage()
    print("save_tool tests: ok")
