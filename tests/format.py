"""Bit-level fixtures independent of the compressor's block choices."""
import gzip
from pathlib import Path
import struct
import subprocess as sp
import sys
import tempfile
import zlib

exe = Path(sys.argv[1]).resolve()
header = bytes.fromhex("1f8b08000000000000ff")


def wrap(body, data=b""):
    return header + body + struct.pack("<II", zlib.crc32(data), len(data))


def check(blob, data=None, *, quick_only=False):
    for options in ([], ["--verify"]):
        p = sp.run([exe, *options, "-"], input=blob, capture_output=True, timeout=30)
        if data is None or (options and quick_only):
            assert p.returncode == 1 and not p.stdout, p
            assert b"member " in p.stderr and b"offset " in p.stderr, p
        else:
            expected = f"{zlib.crc32(data)} {len(data)}\n".encode()
            assert p.returncode == 0 and p.stdout == expected and not p.stderr, p


def field(value, width):
    return f"{value:0{width}b}"[::-1]


def pack(bits):
    padded = bits + "0" * (-len(bits) % 8)
    return bytes(int(padded[i:i+8][::-1], 2) for i in range(0, len(bits), 8))


def fixed(sym):
    if sym < 144:
        return f"{48 + sym:08b}"
    if sym < 256:
        return f"{400 + sym - 144:09b}"
    if sym < 280:
        return f"{sym - 256:07b}"
    return f"{192 + sym - 280:08b}"


def dynamic(seq, payload="", nl=257, nd=1):
    # Code-length symbols 0,1,2,16,18 have canonical codes 00,01,10,110,111.
    meta = [3, 0, 3, 2] + [0] * 11 + [2, 0, 2]
    prefix = "101" + field(nl - 257, 5) + field(nd - 1, 5) + field(14, 4)
    codes = {0: "00", 1: "01", 2: "10", 16: "11000", 18: "1111111111"}
    return pack(prefix + "".join(field(n, 3) for n in meta) +
                "".join(codes[x] for x in seq) + payload)


data = b"x\x1f\x8b\x08\r\n\x1a"
good = gzip.compress(data, mtime=0)
extra = b"\x1f\x8b\x08" + bytes(65532)
h = header[:3] + b"\x1f" + header[4:] + b"\xff\xff" + extra
h += b"n" * 131072 + b"\0comment\0"
hc = struct.pack("<H", zlib.crc32(h) & 65535)
check(h + hc + good[10:] + good, data * 2)
check(h + bytes([hc[0] ^ 1, hc[1]]) + good[10:])
check(header[:3] + b"\x08" + header[4:] + b"unterminated")
for index, mask in [(0, 1), (1, 1), (2, 1), (3, 32), (3, 64), (3, 128), (-1, 1)]:
    bad = bytearray(good)
    bad[index] ^= mask
    check(bad)
for i in range(len(good)):
    check(good[:i])
for tail in [bytes(1), bytes(20), b"junk", good[:-1]]:
    check(good + tail)
check(wrap(b"\x03\0")[:-8] + struct.pack("<II", 1, 0))
check(wrap(b"\x07"))
check(wrap(b"\x01\0\0\0\0"))
check(wrap(b"\x01\x08\0\xf7\xff" + b"short"))
check(wrap(b"\x01\x01\0\xfe\xffZ", b"A"), b"A", quick_only=True)

end = fixed(256)
match = fixed(257) + "00000"
check(wrap(pack("110" + fixed(65) + fixed(285) + "00000" + end), b"A"*259), b"A"*259)
check(good + wrap(pack("110" + match + end), b"xxx"))
for reserved in (286, 287):
    check(wrap(pack("110" + fixed(reserved) + end)))
for dist in (30, 31):
    check(wrap(pack("110" + fixed(65) + fixed(257) + f"{dist:05b}" + end)))
# Distance 32768 spans a stored block and a fixed block.
for size in (32767, 32768):
    stored = b"\x00" + struct.pack("<HH", size, 65535-size) + bytes(size)
    payload = pack("110" + fixed(257) + "11101" + "1"*13 + end)
    check(wrap(stored + payload, bytes(size+3)), bytes(size+3) if size == 32768 else None)

# Empty distance tree, including a singleton EOB-only literal tree.
check(wrap(dynamic([0]*256 + [1, 0], "0")), b"")
literal = [0]*65 + [1] + [0]*190 + [1, 0]
check(wrap(dynamic(literal, "0001"), b"AAA"), b"AAA")
check(wrap(dynamic(literal, "1", nd=2)[:-3]))
check(wrap(dynamic([0]*258)))  # no end marker
check(wrap(dynamic([1]*258)))  # oversubscribed
check(wrap(dynamic([2]*2 + [0]*254 + [2, 0])))  # incomplete
check(wrap(dynamic([16])))
check(wrap(dynamic([18, 18])))
check(wrap(dynamic([0]*256 + [1, 1, 0], "1", nl=258)))
check(wrap(pack("101" + "0"*14 + "100"*4)))  # invalid meta tree
check(wrap(pack("101" + "11111" + "0"*9)))
check(wrap(pack("101" + "0"*5 + "11111" + "0"*4)))

# Force the deepest possible subtables in both alphabets. The two
# 15-bit leaves in each tree have codes 111...110 and 111...111.
tree = list(range(1, 15)) + [15, 15]
lengths = tree[:-2] + [0] * (256 - 14) + tree[-2:] + tree
meta = "000" * 3 + field(4, 3) * 16
prefix = "101" + field(1, 5) + field(15, 5) + field(15, 4) + meta
prefix += "".join(f"{n:04b}" for n in lengths)
deep = pack(prefix + "0" + "1"*30 + "0"*6 + "1"*14 + "0")
for size in (191, 192):
    stored = b"\x00" + struct.pack("<HH", size, 65535-size) + bytes(size)
    check(wrap(stored + deep, bytes(size+4)), bytes(size+4) if size == 192 else None)

# No manifest is available to distinguish a complete prefix from the
# intended stream or to identify duplicated or reordered members.
a = gzip.compress(b"A", mtime=0)
b = gzip.compress(b"B", mtime=0)
for blob, expected in [(a+b, b"AB"), (a, b"A"), (a+b+b, b"ABB"), (b+a, b"BA")]:
    check(blob, expected)

for args in ([], ["--unknown"], ["--verify"], ["a", "b"], ["--"]):
    p = sp.run([exe, *args], capture_output=True)
    assert p.returncode == 2 and not p.stdout and p.stderr, p
help_text = b" ".join(sp.check_output([exe, "--help"]).split())
for warning in (b"trusts", b"trailer CRC-32", b"BC/IG/MZ", b"ISIZE", b"--verify",
                b"member boundary", b"collisions", b"authenticity"):
    assert warning in help_text, warning
assert b"gzcrc32 " in sp.check_output([exe, "--version"])
with tempfile.TemporaryDirectory() as td:
    for name in ["missing", "."]:
        p = sp.run([exe, name], cwd=td, capture_output=True)
        assert p.returncode == 1 and not p.stdout and p.stderr, p
    Path(td, "-file").write_bytes(good)
    assert sp.check_output([exe, "--", "-file"], cwd=td) == f"{zlib.crc32(data)} {len(data)}\n".encode()
if sys.platform.startswith("linux"):
    with open("/dev/full", "wb") as full:
        p = sp.run([exe, "-"], input=good, stdout=full, stderr=sp.PIPE)
        assert p.returncode == 1 and b"write" in p.stderr, p
print("format passed")
