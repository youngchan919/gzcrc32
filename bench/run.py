"""Generate synthetic data and measure validated commands on Linux."""
import argparse
import hashlib
import json
from pathlib import Path
import random
import shutil
from statistics import median
import subprocess as sp
import sys
import tempfile
import time
import zlib

MIB = 1 << 20
SEED = 3479


def generate(folder, mib, example=False):
    rng = random.Random(SEED)
    # Fixed-width records give exactly one MiB per batch.
    def records():
        return b"".join(
            (f"event={i:06x} service=cache-{i % 13:02} status=200 "
             f"route=/api/item/{i % 997:03} latency={i % 59:02}ms").encode().ljust(127) + b"\n"
            for i in range(8192)
        )

    block = records()
    assert len(block) == MIB
    alphabet = bytes(32 + i % 95 for i in range(256))
    def reads():
        # 4096 synthetic FASTQ records, exactly 256 bytes each. Keep a
        # separate seed so other workloads do not change with this one.
        bases = seq.randbytes(4096 * 120).translate(b"ACGT" * 64)
        quality = seq.randbytes(4096 * 120).translate(b"IIIIIHGF" * 32)
        return b"".join(
            b"@%010d\n" % (i // 120) + bases[i:i+120] + b"\n+\n" +
            quality[i:i+120] + b"\n"
            for i in range(0, len(bases), 120)
        )

    seq = random.Random(SEED + 1)
    sources = {
        "logs": lambda: block,
        "small": lambda: block,
        "fastq": reads,
        "ascii": lambda: rng.randbytes(MIB).translate(alphabet),
        "binary": lambda: rng.randbytes(MIB),
    }
    if example:
        sources = {"fastq": reads}
    for name, source in sources.items():
        path = folder / (name + ".gz")
        crc = count = 0
        digest = hashlib.sha256()
        with path.open("wb") as f:
            enc = None
            for batch in range(mib):
                if example and batch and batch % 256 == 0:
                    print(f"Generated {batch}/{mib} MiB", file=sys.stderr, flush=True)
                data = source()
                assert len(data) == MIB
                crc = zlib.crc32(data, crc)
                step = 16384 if name == "small" else MIB
                for off in range(0, MIB, step):
                    if enc is None:
                        enc = zlib.compressobj(6, zlib.DEFLATED, 31)
                        count += 1
                    f.write(enc.compress(data[off:off + step]))
                    if name == "small":
                        f.write(enc.flush())
                        enc = None
            if enc is not None:
                f.write(enc.flush())
        with path.open("rb") as f:
            while buf := f.read(MIB):
                digest.update(buf)
        yield dict(name=name, raw=mib * MIB, compressed=path.stat().st_size,
                   members=count, sha256=digest.hexdigest(), crc=crc)


def measure(commands, expected, directory, memory=False):
    reports = [directory / f"rss{i}" for i in range(len(commands))]
    if memory:
        commands = [[shutil.which("time"), "-o", report, "-f", "%M", *cmd]
                    for cmd, report in zip(commands, reports)]
    procs = []
    src = None
    start = time.perf_counter_ns()
    for cmd in commands:
        proc = sp.Popen(cmd, stdin=src, stdout=sp.PIPE)
        if src:
            src.close()
        src = proc.stdout
        procs.append(proc)
    output = src.read()
    codes = [proc.wait() for proc in procs]
    elapsed = (time.perf_counter_ns() - start) / 1e9
    src.close()
    if any(codes) or output != expected:
        raise RuntimeError((commands, codes, output, expected))
    if memory:
        return [int(f.read_text().strip()) for f in reports]
    return elapsed


def benchmark(exe, folder, data, runs, example=False):
    path = folder / (data["name"] + ".gz")
    tools = {"quick": [[exe, path]], "verify": [[exe, "--verify", path]]}
    if example:
        tools = {"quick": tools["quick"], "four": [[exe, "-t", "4", path]],
                 "verify": tools["verify"],
                 "gzip": [["gzip", "-dc", "--", path], ["cksum", "-a", "crc32b"]]}
    elif shutil.which("cksum") and sp.run(["cksum", "-a", "crc32b"], input=b"",
                                        capture_output=True).returncode == 0:
        for tool in ("gzip", "igzip"):
            if shutil.which(tool):
                tools[tool] = [[tool, *(["-T", "1"] if tool == "igzip" else []), "-dc", path], ["cksum", "-a", "crc32b"]]
    expected = f"{data['crc']} {data['raw']}\n".encode()
    result = {}
    with tempfile.TemporaryDirectory() as tmp:
        for name, cmd in tools.items():
            # Correctness gate, then one untimed warm-up.
            measure(cmd, expected, Path(tmp))
            measure(cmd, expected, Path(tmp))
            result[name] = {"seconds": []}
            if example:
                print(f"{name} checked and warmed up", file=sys.stderr, flush=True)
        names = list(tools)
        for n in range(runs):
            for name in names[n % len(names):] + names[:n % len(names)]:
                result[name]["seconds"].append(measure(tools[name], expected, Path(tmp)))
            if example:
                print(f"Completed round {n+1}/{runs}", file=sys.stderr, flush=True)
        for name, cmd in tools.items():
            row = result[name]
            row["peak_KiB"] = measure(cmd, expected, Path(tmp), memory=True)
            vals = row["seconds"]
            mid = median(vals)
            print(f"{data['name']:7} {name:7} {mid:.4f} [{min(vals):.4f}, {max(vals):.4f}] "
                  f"{data['compressed']/mid/1e6:.1f} {data['raw']/mid/1e6:.1f} "
                  f"{row['peak_KiB']} {sum(vals):.4f}", flush=True)
    return result


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("exe", type=Path)
    p.add_argument("folder", type=Path, help="dedicated directory for generated data")
    p.add_argument("--mib", type=int, help="raw MiB per case (1024 for --example, otherwise 64)")
    p.add_argument("--runs", type=int, default=7)
    p.add_argument("--reuse", action="store_true")
    p.add_argument("--example", action="store_true", help="run only the README comparison")
    args = p.parse_args()
    if args.mib is None:
        args.mib = 1024 if args.example else 64
    if args.runs < 5 or args.mib < 1 or not shutil.which("time"):
        p.error("need positive MiB, at least five runs and GNU time on PATH")
    args.folder.mkdir(exist_ok=True, parents=True)
    manifest = args.folder / "inputs.json"
    if not args.reuse:
        manifest.write_text(json.dumps(list(generate(args.folder, args.mib, args.example)), indent=2))
    cases = json.loads(manifest.read_text())
    if args.example:
        cases = [case for case in cases if case["name"] == "fastq"]
        if not cases:
            p.error("no FASTQ case in the input manifest")
    print("case method median [min, max] input_MB/s raw_MB/s peak_KiB total_s")
    for item in cases:
        item["results"] = benchmark(args.exe.resolve(), args.folder, item, args.runs, args.example)
    (args.folder / "results.json").write_text(json.dumps(cases, indent=2) + "\n")
