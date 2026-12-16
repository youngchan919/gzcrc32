"""Optional real-world index interoperability checks (Python 3.9+)."""
import gzip
import importlib.util
from pathlib import Path
import random
import shutil
import subprocess as sp
import sys
import tempfile
import zlib

exe = Path(sys.argv[1]).resolve()


def verify(path, idx, data, counter):
    expected = f"{zlib.crc32(data)} {len(data)}\n".encode()
    for mode in ([], ["--verify"]):
        p = sp.run([exe, "-t", "4", "--stats", "--index", idx, *mode, path],
                   capture_output=True, timeout=120)
        assert p.returncode == 0 and p.stdout == expected, p
        stats = dict(s.split("=") for s in p.stderr.decode().split())
        assert int(stats[counter]) > 0, stats
        print(counter, p.stderr.decode().strip())


with tempfile.TemporaryDirectory() as tmp:
    folder = Path(tmp)
    raw = random.Random(71).randbytes(8 << 20).translate(bytes(i % 37 for i in range(256)))
    if importlib.util.find_spec("rapidgzip"):
        import rapidgzip
        source = folder / "data.gz"
        source.write_bytes(gzip.compress(raw, compresslevel=3, mtime=0))
        index = folder / "data.idx"
        with rapidgzip.open(str(source), parallelization=2) as src, index.open("wb") as out:
            src.seek(0, 2)
            src.export_index(out)
        verify(source, index, raw, "indexed_segments")
    else:
        print("skipped rapidgzip")
    if shutil.which("bgzip"):
        source = folder / "data.bgz"
        with source.open("wb") as out:
            sp.run(["bgzip", "-c", "-l", "1"], input=raw, stdout=out, check=True)
        sp.run(["bgzip", "-r", source], check=True)
        verify(source, str(source)+".gzi", raw, "independent_members")
    else:
        print("skipped bgzip")
