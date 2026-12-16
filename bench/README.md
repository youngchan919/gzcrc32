# How much work does scanning save?

## README example

From a Release build, run the following with Python 3.9+, GNU gzip,
GNU cksum supporting crc32b and GNU time on PATH.

```sh
python3 bench/run.py build/gzcrc32 bench-data/example --example
```

The example generates **1 GiB of uncompressed synthetic FASTQ** in 1 MiB
batches using seed 3480. Only the compressed file is saved. It contains
one gzip member (328,852,005 bytes) at zlib level 6. No index is used.
The harness computes the reference `4138245488 1073741824` over the original
bytes and checks every command's exit status and output on every run.

| Command | Median (s) | Min–max (s) |
|---|---:|---:|
| `gzcrc32` | 4.19 | 3.67–6.43 |
| `gzcrc32 -t 4` | 2.40 | 1.97–2.88 |
| `gzcrc32 --verify` | 5.47 | 4.45–7.28 |
| `gzip -dc` piped to `cksum -a crc32b` | 17.20 | 12.82–27.00 |

These wall times include startup and I/O. Each command ran twice before
timing for a correctness check and warm-up, followed by seven timed rounds
in rotating order. Both quick queries trust the stored CRC. Full verification
uses one thread. The GNU pipeline runs two processes and hashes the expanded
data again. [Individual timings and input SHA-256](fastq-1gib.json)

The run used gzcrc32 0.3.0 (GCC 14.2.0 Release), zlib 1.3.1, GNU gzip 1.13,
coreutils 9.7 and Python 3.12.14 with zlib 1.3.2 on a shared Linux VM
(Xeon Platinum 8370C, four-CPU quota). Results depend on the input,
hardware and system load. The earlier measurements below used smaller files.

## Historical baseline

These measurements are for **0.1.0** and ordinary gzip only. They predate
automatic metadata selection and the updated verification path in 0.2.0.

The main comparison is **quick versus --verify**, two single-threaded
paths in the same release executable. On synthetic FASTQ, quick saved
54 ms per 64 MiB at the median. On the same log bytes encoded as one
member or 4,096 members, the advantage fell from 2.19× to 1.13×.
Member boundaries also change compression and block layout, so this pair
does not isolate CRC combination cost.

| Input | Compressed bytes | Members | Verify / quick | Quick wins in 7 rounds | Saved vs verify (ms) | Saved vs gzip pipe (ms) |
|---|---:|---:|---:|---:|---:|---:|
| Logs | 4,485,140 | 1 | 2.19× | 6 | 79.6 | 556.6 |
| Same logs, small members | 5,681,152 | 4,096 | 1.13× | 5 | 17.1 | 843.4 |
| Synthetic FASTQ | 20,555,413 | 1 | 1.14× | 6 | 54.1 | 748.6 |
| Printable ASCII | 55,570,760 | 1 | 1.38× | 5 | 140.4 | 576.4 |
| Random bytes | 67,129,357 | 1 | 2.67× | 7 | 43.6 | 827.3 |

Every input represents 67,108,864 uncompressed bytes. Savings are
differences of medians. Range overlap is substantial on this shared VM.
The modest FASTQ and small-member gains may disappear on another machine.
A full check is worth retaining when corruption is a concern.

Random bytes mainly become stored blocks. Quick reads these bytes without
copying them into an output window or computing a payload CRC. Literal-heavy
Huffman data still requires per-symbol decoding. An early per-literal window
reload lost to zlib on ASCII. The final scanner decodes several literals
from one 64-bit load while preserving the same validation. Repeated dynamic
table construction and decoding remain costs worth profiling on real data.

## Reproduce on Linux

Build as in the [README](../README.md). Install GNU time, GNU gzip, GNU
coreutils with crc32b and optionally ISA-L igzip. Run in the source root.

```sh
python3 bench/run.py build/gzcrc32 bench-data --mib 64 --runs 7
```

The script creates or overwrites generated files in the dedicated directory.
Pass `--reuse` for another measurement on the existing files. The
[raw results](results.json) include compressed SHA-256 hashes, expected CRCs,
individual times and per-process peak RSS. Encoder versions can change
compressed bytes. Compare the hashes before comparing machines.

Data is synthetic, compressed by Python zlib at level 6. Each log batch
contains 8,192 padded event records and repeats every MiB. Small members
split those bytes every 16 KiB. FASTQ uses random 120-base reads and
quality characters biased toward I, without a biological model. Read labels
repeat across batches. ASCII maps random bytes into the printable range.
The last input uses uniform random bytes. Python RNG seeds are 3479
(ASCII and binary) and 3480 (FASTQ).

| Label | Command | Processes | Threads per process |
|---|---|---:|---|
| quick | `gzcrc32 FILE` | 1 | 1 |
| verify | `gzcrc32 --verify FILE` | 1 | 1 |
| gzip | `gzip -dc FILE \| cksum -a crc32b` | 2 | 1 each |
| igzip | `igzip -T 1 -dc FILE \| cksum -a crc32b` | 2 | 1 each |

The pipelines include transfer of the expanded data and a second CRC pass.
Both exit statuses and the exact result line must match the reference in
every run. The harness computes that reference over raw bytes during
generation. A correctness run and a warm-up precede seven timed rounds with
rotating command order. Timings include process startup, input, computation
and output. Data is in the warm filesystem cache, with no cache flush,
CPU pinning or isolation. Python uses a monotonic wall clock. Time spent
generating data, warming up and collecting memory statistics is excluded.

## Environment

Debian 13 x86-64, Linux 6.18.64, KVM, Intel Xeon Platinum 8370C @ 2.80 GHz,
5 visible vCPUs, 4 CPU quota, 16 GiB memory limit. GCC 14.2.0, CMake 3.31.6,
Release `-O3 -DNDEBUG`, gzcrc32 0.1.0 with 128 KiB input chunks,
system zlib 1.3.1 and crc32_combine64. Python 3.12.14 with zlib 1.3.2,
GNU gzip 1.13, coreutils 9.7, igzip 2.31.1 and Debian GNU time 1.9-0.2.

## Measurements

All times are seconds. Rates are decimal MB/s computed from the median.
The last column sums seven timed runs. Peak resident memory in KiB comes
from a separate GNU time `%M` run for each process. For pipelines, the
decoder and cksum peaks are shown separately in that order. These are
independent maxima and exclude kernel pipe buffers and the Python driver.

| Input | Method | Median | Min–max | Input MB/s | Raw MB/s | Peak KiB | Total s |
|---|---|---:|---:|---:|---:|---:|---:|
| logs | quick | 0.0669 | 0.0587–0.1368 | 67.1 | 1003.3 | 1792 | 0.6221 |
| logs | verify | 0.1465 | 0.0748–0.1996 | 30.6 | 458.1 | 1920 | 0.9672 |
| logs | gzip | 0.6235 | 0.3666–0.9666 | 7.2 | 107.6 | 896 / 2432 | 4.1336 |
| logs | igzip | 0.2448 | 0.1384–0.3525 | 18.3 | 274.1 | 2980 / 2432 | 1.7532 |
| small | quick | 0.1330 | 0.0776–0.2006 | 42.7 | 504.6 | 1792 | 0.9399 |
| small | verify | 0.1501 | 0.1373–0.2211 | 37.9 | 447.2 | 1920 | 1.1367 |
| small | gzip | 0.9764 | 0.8029–1.0301 | 5.8 | 68.7 | 896 / 2432 | 6.4637 |
| small | igzip | 0.3487 | 0.2796–0.4554 | 16.3 | 192.4 | 1940 / 2432 | 2.5215 |
| fastq | quick | 0.3781 | 0.3227–0.5762 | 54.4 | 177.5 | 1792 | 2.8771 |
| fastq | verify | 0.4322 | 0.3322–0.5929 | 47.6 | 155.3 | 1920 | 3.0111 |
| fastq | gzip | 1.1267 | 0.8941–1.5357 | 18.2 | 59.6 | 896 / 2432 | 8.0427 |
| fastq | igzip | 0.4051 | 0.2049–0.7218 | 50.7 | 165.7 | 2964 / 2432 | 3.2040 |
| ascii | quick | 0.3730 | 0.2776–0.5554 | 149.0 | 179.9 | 1792 | 2.8067 |
| ascii | verify | 0.5134 | 0.3783–0.7146 | 108.2 | 130.7 | 1920 | 3.6399 |
| ascii | gzip | 0.9494 | 0.8392–1.3505 | 58.5 | 70.7 | 896 / 2432 | 7.0172 |
| ascii | igzip | 0.5467 | 0.4758–0.8482 | 101.6 | 122.8 | 2944 / 2432 | 4.1081 |
| binary | quick | 0.0260 | 0.0138–0.0487 | 2578.5 | 2577.7 | 1792 | 0.2074 |
| binary | verify | 0.0696 | 0.0432–0.1574 | 964.2 | 963.9 | 1920 | 0.5598 |
| binary | gzip | 0.8534 | 0.6172–1.4800 | 78.7 | 78.6 | 896 / 2432 | 6.2563 |
| binary | igzip | 0.1514 | 0.1037–0.5635 | 443.3 | 443.2 | 3004 / 2432 | 1.7361 |
