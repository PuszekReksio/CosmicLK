#!/usr/bin/env python3
"""Check the raw-deflate CONNSYS firmware images embedded by consys_fw.S."""
import pathlib
import zlib

FW = pathlib.Path(__file__).resolve().parent.parent / "platform/common/boot_menu/fw"
EMI_SIZE = 0x400000
IMAGES = [
    ("soc1_0_ram_mcu_1_1_hdr.bin", 4, 0x000000, 0x68320),
    ("soc1_0_ram_wifi_1_1_hdr.bin", 3, 0x140000, 0x68310),
]

for name, want_type, want_off, bt_off in IMAGES:
    packed = (FW / (name + ".z")).read_bytes()
    d = zlib.decompressobj(-15)
    img = d.decompress(packed) + d.flush()
    assert d.eof and not d.unused_data, name + ": bad raw-deflate stream"
    assert img == (FW / name).read_bytes(), name + ": .bin.z does not match .bin"
    assert img[16:20] == b"ALPS", name + ": bad header"
    addr = int.from_bytes(img[24:28], "little")
    assert (addr & 0xff) == 0x11, name + ": low byte is not the expected flag"
    off = addr & 0x00ffff00
    ptype = int.from_bytes(img[28:32], "big")
    assert (ptype, off) == (want_type, want_off), name + ": wrong type/offset"
    assert off + len(img) - 48 < EMI_SIZE, name + ": body does not fit EMI"
    assert bt_off + 16 <= EMI_SIZE, name + ": build stamp does not fit EMI"
    print("%s: %d -> %d bytes, type %d, EMI+%06x, OK" %
          (name, len(packed), len(img), ptype, off))

print("CONNSYS firmware images OK")
