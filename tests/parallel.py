"""Cross-check parallel joins, including false starts and cross-block history."""
import gzip
from pathlib import Path
import random
import struct
import subprocess as sp
import sys
import tempfile
import zlib

exe = Path(sys.argv[1]).resolve()
rng = random.Random(0xB10C)
header = bytes.fromhex("1f8b08000000000000ff")


def pack(bits):
    bits += "0" * (-len(bits) % 8)
    return bytes(int(bits[i:i+8][::-1], 2) for i in range(0, len(bits), 8))


def wrap(bits, data):
    return header + pack(bits) + struct.pack("<II", zlib.crc32(data), len(data))


def gzidx(blob, data, positions, version=1):
    result = struct.pack("<5sBBQQIII", b"GZIDX", version, 0, len(blob),
                         len(data), 1 << 20, 32768, len(positions))
    for i, bit in enumerate(positions):
        result += struct.pack("<QQB", (bit + 7)//8, 0, -bit % 8)
        if version:
            result += bytes([int(i > 0)])
    # Deliberately incorrect dictionaries must never supply decoded bytes.
    return result + b"?" * (32768 * (len(positions) - 1))


def gzi(offsets):
    return struct.pack("<Q", len(offsets)) + b"".join(
        struct.pack("<QQ", x, 0) for x in offsets)


def check(blob, raw, index=None, *, modes=(False, True), threads=4):
    path.write_bytes(blob)
    args = [exe, "-t", str(threads), "--stats"]
    if index is not None:
        idx.write_bytes(index)
        args += ["--index", idx]
    if raw is not None and modes == (False, True):
        assert gzip.decompress(blob) == raw
    for verify in modes:
        p = sp.run([*args, *(["--verify"] if verify else []), path],
                   capture_output=True, timeout=120)
        if raw is None:
            assert p.returncode == 1 and not p.stdout and p.stderr, p
        else:
            assert p.returncode == 0 and p.stdout == f"{zlib.crc32(raw)} {len(raw)}\n".encode(), p
            stats = dict(s.split("=") for s in p.stderr.decode().split())
            assert int(stats["threads"]) == threads
    if raw is not None:
        return {k: int(v) for k, v in stats.items()}


with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / "input with spaces.gz"
    idx = Path(tmp) / "index"
    # First fixed block emits A. The next block starts two bits into
    # a byte and copies 258 bytes at distance one, including overlap.
    first = "010" + f"{48+65:08b}" + "0"*7
    match = f"{192+5:08b}" + "00000"
    last = "110" + match + "0"*7
    raw = b"A"*259
    blob = wrap(first + last, raw)
    cut = len(header)*8 + len(first)
    for version in (0, 1):
        stats = check(blob, raw, gzidx(blob, raw, [80, cut], version))
        assert stats["indexed_segments"] == 2 and stats["linked_bytes"] == 258, stats

    # A false checkpoint (even one that decodes) cannot advance the cursor.
    check(blob, raw, gzidx(blob, raw, [81, cut-1]))
    check(blob, raw, gzidx(blob, raw, [80, cut+2]))
    for invalid in [b"bad", gzidx(blob, raw, [80, cut])[:-1],
                    gzidx(blob, raw, [cut, cut]), gzidx(blob, raw, [10**6]),
                    gzidx(blob, raw, [80]) + b"junk", gzi([1]), gzi([len(blob)-1])]:
        check(blob, None, invalid)

    # The distance needs one more prior byte than this member supplies.
    bad = wrap(first + "110" + match[:-5] + "00001" + "0"*7, raw)
    check(bad, None, gzidx(bad, raw, [80, cut]))
    multi = blob + bad
    check(multi, None, gzidx(multi, raw*2, [80, cut, len(blob)*8+cut]))
    check(blob[:-1], None)
    check(blob + bytes(1), None)
    corrupt = bytearray(blob)
    corrupt[-8] ^= 1
    check(corrupt, None, modes=(True,))

    # Independent gzip members, scheduled using byte offsets. Never use
    # the raw offsets in the sidecar as sizes.
    parts = [rng.randbytes(i*157) for i in range(20)]
    blobs = [gzip.compress(part, mtime=0) for part in parts]
    offsets = [sum(map(len, blobs[:i])) for i in range(1, len(parts))]
    stream = b"".join(blobs)
    stats = check(stream, b"".join(parts), gzi(offsets))
    assert stats["independent_members"] == len(offsets) and stats["member_workers"], stats
    check(stream, None, gzi([offsets[1]]))
    check(stream[:-3], None, gzi(offsets))
    corrupt = bytearray(stream)
    corrupt[offsets[9]-8] ^= 1
    check(corrupt, None, gzi(offsets), modes=(True,))

    # Propagate unresolved references through multiple cuts, and ensure a
    # later member cannot use resolved dictionary entries from a past one.
    middle = "010" + match + "0"*7
    chain = wrap(first + middle*4 + last, b"A"*(1+258*5))
    positions = [cut+i*len(middle) for i in range(5)]
    stats = check(chain, b"A"*(1+258*5), gzidx(chain, b"A"*(1+258*5), positions))
    assert stats["indexed_segments"] == 5 and stats["linked_bytes"] == 258*5

    # Stored payload with a planted, decodable but disconnected final
    # block at a checkpoint. The coordinator must consume the real block.
    data = b"1234\x03\x00" + bytes(4096)
    stored = header + b"\x01" + struct.pack("<HH", len(data), 65535-len(data))
    fake = stored + data + struct.pack("<II", zlib.crc32(data), len(data))
    stats = check(fake, data, gzidx(fake, data, [(len(stored)+4)*8]))
    assert not stats["accepted_segments"], stats

    # More than one grid interval with non-byte-aligned dynamic blocks.
    data = rng.randbytes(3 << 20).translate(bytes(x & 31 for x in range(256)))
    encoded = gzip.compress(data, compresslevel=3, mtime=0)
    stats = check(encoded, data)
    assert stats["accepted_segments"] > 0, stats
    print("dynamic", stats)
    data = rng.randbytes(1200000)
    stats = check(gzip.compress(data, compresslevel=0, mtime=0), data, threads=2)
    assert stats["accepted_segments"] > 0, stats

    # One enormous fixed block triggers bounded zlib verification fallback.
    raw = b"A" * (1 + 258 * 17000)
    big = wrap("110" + first[3:-7] + match*17000 + "0"*7, raw)
    stats = check(big, raw)
    assert stats["serial_restarts"] == 1, stats
    p = sp.run([exe, "-t", "4", "--stats", "--verify", "-"],
               input=blob, capture_output=True)
    assert p.returncode == 0 and b"threads=1 " in p.stderr and p.stdout == sp.check_output([exe, "-"], input=blob)
    for flags in (["-t"], ["-t", "0"], ["-t", "-1"], ["-t", "65"], ["-t", "2x"], ["--index"]):
        p = sp.run([exe, *flags, path], capture_output=True)
        assert p.returncode == 2 and not p.stdout, p
print("parallel checks passed")
