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


if __name__ == "__main__":
    test_checksum_and_roundtrip()
    test_strip_mod_cars()
    test_cli_repair_backup()
    print("save_tool tests: ok")
