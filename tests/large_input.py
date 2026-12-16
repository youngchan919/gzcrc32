"""Generate >4 GiB of stored blocks with bounded memory and check offsets."""
import pathlib
import subprocess
import sys
import tempfile
import zlib

exe = pathlib.Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as tmp:
    path = pathlib.Path(tmp) / "large.gz"
    enc = zlib.compressobj(0, zlib.DEFLATED, 31)
    chunk = bytes(range(256)) * 4096
    crc = 0
    with path.open("wb") as out:
        for _ in range(4097):
            out.write(enc.compress(chunk))
            crc = zlib.crc32(chunk, crc)
        out.write(enc.flush())
    size = path.stat().st_size
    assert size > 2**32
    expected = f"{crc} {4097 * len(chunk)}\n".encode()
    for mode in ([], ["--verify"], ["-t", "4"], ["-t", "4", "--verify"]):
        assert subprocess.check_output([exe, *mode, path]) == expected
    with path.open("ab") as out:
        out.write(b"bad tail")
    p = subprocess.run([exe, path], capture_output=True)
    assert p.returncode == 1 and not p.stdout and f"member 2, offset {size}".encode() in p.stderr, p
    print(f"passed ({size} compressed bytes)", expected.decode().strip())
