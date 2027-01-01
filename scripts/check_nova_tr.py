#!/usr/bin/env python3
"""Check nova_gfx.c translation pool NUL separators and table lookups."""
import pathlib
import re

ROOT = pathlib.Path(__file__).resolve().parent.parent
src = (ROOT / "platform/common/boot_menu/nova_gfx.c").read_bytes()
pool_src = src.split(b"static const char g_tr_pool[] =", 1)[1].split(b";", 1)[0]
lits = re.findall(rb'"((?:[^"\\]|\\.)*)"', pool_src)


def unescape(raw):
    out = bytearray()
    i = 0
    while i < len(raw):
        if raw[i] != 92:
            out.append(raw[i])
            i += 1
            continue
        i += 1
        j = i
        while j < len(raw) and j < i + 3 and 48 <= raw[j] <= 55:
            j += 1
        if j > i:
            out.append(int(raw[i:j], 8) & 255)
            i = j
        else:
            out.append({110: 10, 116: 9, 114: 13, 48: 0, 92: 92, 34: 34}.get(raw[i], raw[i]))
            i += 1
    return bytes(out)


pool = b"".join(unescape(x) for x in lits)
tbl_src = src.split(b"static const struct nova_tr_entry g_tr_table[] = {", 1)[1].split(b"};", 1)[0]
assert b"{{" not in tbl_src, "double braces in translation table zero es/pl"
rows = [tuple(int(x) for x in m) for m in
        re.findall(rb"^\s*\{(\d+),\s*(\d+),\s*(\d+)\},", tbl_src, re.M)]
assert rows, "no translation table rows parsed"


def cstr(off):
    if off == 0:
        return None
    end = pool.index(b"\0", off)
    return pool[off:end]


def lookup(text, lang):
    lo, hi = 0, len(rows) - 1
    while lo <= hi:
        mid = (lo + hi) >> 1
        key = cstr(rows[mid][0])
        if text < key:
            hi = mid - 1
        elif text > key:
            lo = mid + 1
        else:
            got = cstr(rows[mid][lang])
            return got if got else text
    return text


keys = [cstr(row[0]) for row in rows]
assert all(a < b for a, b in zip(keys, keys[1:])), "translation table keys not sorted"
for en, es, pl in rows:
    key = cstr(en)
    assert lookup(key, 1) == (cstr(es) or key), key + b": bad Spanish lookup"
    assert lookup(key, 2) == (cstr(pl) or key), key + b": bad Polish lookup"
print("%d translation keys OK (ES/PL lookups)" % len(rows))
