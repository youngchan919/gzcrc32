"""Check the entire decoded byte sequence across encoders and partitions."""
import gzip
from pathlib import Path
import random
import shutil
import subprocess
import sys
import zlib

SEED = 0xC32DE
rng = random.Random(SEED)
exe = Path(sys.argv[1]).resolve()
checks = 0


def check(blob, raw):
    global checks
    expect = f"{zlib.crc32(raw)} {len(raw)}\n".encode()
    assert gzip.decompress(blob) == raw
    for flags in ([], ["--verify"]):
        p = subprocess.run([exe, *flags, "-"], capture_output=True, input=blob, timeout=90)
        assert (p.returncode, p.stdout, p.stderr) == (0, expect, b""), (SEED, checks, p)
    checks += 1


def encode(data, level, strategy):
    c = zlib.compressobj(level, zlib.DEFLATED, 31, 8, strategy)
    middle = len(data) // 2
    return (c.compress(data[:middle]) + c.flush(zlib.Z_SYNC_FLUSH)
            + c.compress(data[middle:]) + c.flush())


empty = gzip.compress(b"", mtime=0)
for size in [0, 1, 257, 16384, 65536, 144579]:
    noise = rng.randbytes(size)
    raw = noise + noise.translate(bytes(x % 7 for x in range(256))) + b"A" * size
    for level, strategy in [(0, 0), (1, 0), (6, 0), (9, 0), (6, zlib.Z_FIXED),
                            (6, zlib.Z_HUFFMAN_ONLY), (6, zlib.Z_RLE), (6, zlib.Z_FILTERED)]:
        check(encode(raw, level, strategy), raw)
        cuts = sorted([0, len(raw)] + [rng.randrange(len(raw)+1) for _ in range(7)])
        check(empty + b"".join(encode(raw[a:b], level, strategy) + empty*rng.randrange(3)
                              for a, b in zip(cuts, cuts[1:])) + empty, raw)

# A skewed distribution exercises long canonical codes.
for _ in range(16):
    data = bytes(rng.getrandbits(rng.randrange(9)) for _ in range(30000))
    check(encode(data, 6, zlib.Z_HUFFMAN_ONLY), data)
check((empty + gzip.compress(b"x", mtime=0))*5000, b"x"*5000)

# Exercise external encoders where installed.
for tool in ("gzip", "pigz", "bgzip", "igzip"):
    if shutil.which(tool):
        blob = subprocess.check_output([tool, "-c"], input=raw)
        check(blob + empty + blob, raw + raw)
        print("checked", tool)
    else:
        print("skipped", tool)
print(f"{checks} cases passed, seed {SEED:#x}")
