import gzip, pathlib, subprocess, sys, tempfile, zlib

exe = str(pathlib.Path(sys.argv[1]).resolve())

def gz(data):
    return gzip.compress(data, mtime=0)

def check(blob, expected=None):
    with tempfile.TemporaryDirectory() as td:
        path = pathlib.Path(td) / "sample with spaces.gz"
        path.write_bytes(blob)
        for name in (str(path), "-"):
            p = subprocess.run([exe, name], capture_output=True,
                               input=blob if name == "-" else None,
                               timeout=180)
            if expected is None:
                assert p.returncode == 1 and not p.stdout and p.stderr, p
            else:
                assert p.returncode == 0 and p.stdout == expected, p

data = b"123456789"
answer = b"3421780262 9\n"
check(gz(b""), b"0 0\n")
check(gz(data), answer)
check(gz(b"12") + gz(b"") + gz(b"3456") + gz(b"789"), answer)
check(gz(data + b"\n"), b"3759241047 10\n")
check(gz(data + b"\r\n"), b"2289649012 11\n")
check(b"")
check(gz(data)[:-1])
check(gz(data) + gz(data)[:-3])
check(gz(data) + b"garbage")
bad_size = bytearray(gz(data))
bad_size[-4] ^= 1
check(bytes(bad_size))

# The stored CRC has changed, while the payload and size are intact.
# Quick mode reports the declared CRC. A full integrity test rejects it.
bad_crc = bytearray(gz(data))
bad_crc[-8] ^= 1
check(bytes(bad_crc), b"3421780263 9\n")
verify = subprocess.run([exe, "--verify", "-"], input=bad_crc, capture_output=True)
assert verify.returncode == 1 and not verify.stdout and verify.stderr, verify
try:
    gzip.decompress(bad_crc)
except gzip.BadGzipFile:
    pass
else:
    raise AssertionError("full verification should reject the wrong CRC")

if "--large" in sys.argv:
    enc = zlib.compressobj(1, zlib.DEFLATED, 31)
    chunk = b"B" * (1 << 20)
    middle = bytearray()
    for _ in range(4096):
        middle.extend(enc.compress(chunk))
    middle.extend(enc.compress(b"B"))
    middle.extend(enc.flush())
    assert int.from_bytes(middle[-4:], "little") == 1
    large_stream = gz(b"A") + middle + gz(b"C")
    check(large_stream, b"1550353479 4294967299\n")
    # MZ gives the compressed payload size, but the expanded size can
    # still wrap. The quick path must scan this member, even with a hint.
    hint = b"\x08\0MZ\x04\0" + (len(middle) - 18).to_bytes(4, "little")
    indexed = middle[:3] + b"\x04" + middle[4:10] + hint + middle[10:]
    check(gz(b"A") + indexed + gz(b"C"), b"1550353479 4294967299\n")
    assert subprocess.check_output([exe, "--verify", "-"], input=large_stream,
                                   timeout=180) == b"1550353479 4294967299\n"
    if "--parallel" in sys.argv:
        with tempfile.TemporaryDirectory() as temp:
            large_path = pathlib.Path(temp) / "large.gz"
            large_path.write_bytes(large_stream)
            for mode in ([], ["--verify"]):
                assert subprocess.check_output([exe, "-t", "4", *mode, large_path],
                                               timeout=300) == b"1550353479 4294967299\n"
print("passed")
