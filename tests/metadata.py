"""Exercise automatic per-member selection on regular files and pipes."""
import gzip
import importlib.util
from pathlib import Path
import random
import shutil
import struct
import subprocess as sp
import sys
import tempfile
import zlib

exe = Path(sys.argv[1]).resolve()
rng = random.Random(4121)


def field(tag, data):
    return tag + struct.pack("<H", len(data)) + data


def member(raw, tag=b"BC", *, prefix=b"", suffix=b"", options=False, level=6):
    if level == 0 and len(raw) <= 65535:
        body = b"\x01" + struct.pack("<HH", len(raw), 65535-len(raw)) + raw
    else:
        enc = zlib.compressobj(level, zlib.DEFLATED, -15)
        body = enc.compress(raw) + enc.flush()
    strings = b"file.gz\0sample\0" if options else b""
    flags = 30 if options else 4
    head = struct.pack("<BBBBIBB", 31, 139, 8, flags, 0, 0, 255)
    xlen = len(prefix + suffix) + (6 if tag == b"BC" else 8)
    total = 12 + xlen + len(strings) + (2 if options else 0) + len(body) + 8
    value = (struct.pack("<H", total - 1) if tag == b"BC" else
             struct.pack("<I", len(body) if tag == b"MZ" else total))
    head += struct.pack("<H", xlen) + prefix + field(tag, value) + suffix + strings
    if options:
        head += struct.pack("<H", zlib.crc32(head) & 65535)
    return head + body + struct.pack("<II", zlib.crc32(raw), len(raw))


def check(blob, raw=None, *, quick_only=False):
    if raw is not None and not quick_only:
        assert gzip.decompress(blob) == raw
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "no suffix"
        path.write_bytes(blob)
        for flags in ([], ["--verify"]):
            for source in (path, "-"):
                p = sp.run([exe, *flags, source], capture_output=True, timeout=90,
                           input=blob if source == "-" else None)
                if raw is None or (flags and quick_only):
                    assert p.returncode == 1 and not p.stdout and b"offset" in p.stderr, p
                else:
                    answer = f"{zlib.crc32(raw)} {len(raw)}\n".encode()
                    assert (p.returncode, p.stdout, p.stderr) == (0, answer, b""), p


def main():
    raw = rng.randbytes(64000)
    ordinary = gzip.compress(b"before", mtime=0)
    empty = member(b"")
    check(empty, b"")
    check(member(b"x" * 65536), b"x" * 65536)
    check(member(b"x" * 65537))
    # A single level-0 block, exactly 65,536 bytes including wrapper.
    data = raw + bytes(65505 - len(raw))
    at_limit = member(data, level=0)
    assert len(at_limit) == 65536
    check(at_limit, data)
    stream = b""
    for tag in (b"BC", b"IG", b"MZ"):
        blob = member(raw, tag)
        stream += blob
        check(blob + empty + blob, raw * 2)
        check(member(raw, tag, options=True), raw)
        check(blob[:-1])
        check(blob[:100])  # a successful file seek cannot establish EOF
        check(blob + b"\0")
        for delta in (-1, 1):
            bad = bytearray(blob)
            bad[16] += delta
            check(bad)
        # Leave a plausible but incorrect ISIZE. Quick must take the
        # metadata path. A scanner or full verifier would reject this.
        plausible = blob[:-4] + struct.pack("<I", len(raw) - 1)
        p = sp.run([exe, "-"], input=plausible, capture_output=True)
        assert p.returncode == 0 and p.stdout == f"{zlib.crc32(raw)} 63999\n".encode()
        p = sp.run([exe, "--verify", "-"], input=plausible, capture_output=True)
        assert p.returncode == 1 and not p.stdout
        # An invalid stored-block complement is inside the skipped body.
        corrupt = bytearray(member(b"abcdef", tag, level=0))
        corrupt[21 if tag == b"BC" else 23] ^= 1
        check(corrupt, b"abcdef", quick_only=True)
    check(stream + empty + ordinary + stream, raw * 3 + b"before" + raw * 3)
    check(ordinary + stream + empty, b"before" + raw * 3)
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "mixed.gz"
        path.write_bytes(stream + empty + ordinary + stream)
        expected = raw * 3 + b"before" + raw * 3
        for mode in ([], ["--verify"]):
            p = sp.run([exe, "-t", "4", "--stats", *mode, path], capture_output=True)
            assert p.returncode == 0 and b"independent_members=7 " in p.stderr, p
            assert p.stdout == f"{zlib.crc32(expected)} {len(expected)}\n".encode(), p
        path.write_bytes(stream + empty + ordinary + stream[:-1])
        p = sp.run([exe, "-t", "4", "--verify", path], capture_output=True)
        assert p.returncode == 1 and not p.stdout, p
    check(stream + ordinary[:-1])
    check(empty[:-8] + b"\1" + bytes(7))
    check(empty[:16] + b"\x10\0" + empty[18:])
    check(empty[:-4] + struct.pack("<I", 6000))
    check(member(b"abc", prefix=field(b"BC", b"\0\0")))
    extra = field(b"XY", b"BC\x02\x00\xff\xff")
    named = member(raw, prefix=extra, suffix=field(b"ZZ", b"abc"), options=True)
    check(named, raw)
    bad = bytearray(named)
    bad[17] ^= 1
    check(bad)  # FHCRC must cover all subfields

    # Unknown or malformed extra fields, and nested BC bytes, must
    # leave the ordinary DEFLATE checks enabled.
    for x in (extra, b"BC\x03\0abc", b"BC\x02\0\0\0XY\x01\0", b"\x01"):
        block = ordinary[:3] + b"\x04" + ordinary[4:10] + struct.pack("<H", len(x)) + x + ordinary[10:]
        check(block, b"before")
        check(block[:-4] + struct.pack("<I", 4))

    # When the raw length might wrap, IG/MZ must not bypass the scanner.
    large = rng.randbytes(4200000)
    for tag in (b"IG", b"MZ"):
        blob = member(large, tag, level=0)
        check(blob, large)
        check(blob[:-4] + struct.pack("<I", 23))

    if shutil.which("bgzip"):
        sample = raw * 6
        for args in (["-l", "0"], ["-l", "6", "-@", "2"], ["--binary", "-l", "9"]):
            check(sp.check_output(["bgzip", "-c", *args], input=sample), sample)
        print("checked bgzip")
    for name in ("pgzip", "mgzip"):
        if importlib.util.find_spec(name):
            encoder = __import__(name)
            check(encoder.compress(raw * 6, thread=2, blocksize=70000), raw * 6)
            print("checked", name)
    print("automatic metadata selection passed")


if __name__ == "__main__":
    main()
