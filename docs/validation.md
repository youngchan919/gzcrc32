# Implementation and validation

## How the fast path works

A single reader holds the gzip header, compressed blocks and trailer in
sequence. It never seeks and never searches for gzip magic. A refill moves
at most seven bytes. Checked 64-bit accounting of fetched bytes reserves the
range for all subsequent offsets in the buffer. Offsets identify the cursor
when an error is detected, which can precede EOF on a failed lookahead.

The bit reader peeks at eight bytes without advancing. At any bit alignment
this supplies at least 57 usable bits. A complete DEFLATE length/distance
pair uses at most 48. A valid final block is followed by eight trailer bytes,
so a failed peek always means truncation. Only consumed bits advance the
cursor. Alignment discards at most the remainder of the current byte.

Canonical code lengths are checked against the available prefix space at
each depth. A short lookup table resolves common symbols. A second table
handles long codes up to 15 bits. Incomplete trees are rejected except
for a one-bit singleton in a data alphabet or a missing distance alphabet.
A missing distance alphabet fails as soon as a match needs it. The output
count resets per member. Distances can reach 32,768 and must fit already
produced history. Overlap and references across blocks in one member are legal.

For each member, the trailer length must match the computed count modulo
2³². Combining CRCs requires the full appended length. CMake compiles and
links probes for wide zlib interfaces. A reflected GF(2) polynomial
implementation handles narrow APIs and lengths beyond signed 64-bit range.
The program checks counters before addition and prints only after EOF.

In verification mode zlib processes the gzip envelope and body, validates
the trailer and provides its computed CRC in the stream checksum field.
Summing output buffer usage avoids platform-specific width limits in
zlib counters. This mode reuses the validated member CRC to avoid hashing
the data twice. The Python reference and GNU pipeline independently hash
the whole expanded byte sequence.

## Local test record

Linux x86-64 and the [benchmark toolchain](../bench/README.md) were used.
The release build, a one-byte input build with the portable CRC path and
an instrumented build all passed the four CTest targets. The external
encoder checks ran with gzip 1.13, pigz 2.8, bgzip 1.21 and igzip 2.31.1.
Windows x64, macOS, 32-bit systems and big-endian targets have no local
test result. The CI configuration has not run on a remote service.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
(cd build && ctest --output-on-failure)
python3 tests/smoke.py build/gzcrc32 --large
python3 tests/large_input.py build/gzcrc32

cmake -S . -B build-tiny -DCMAKE_BUILD_TYPE=Release -DREAD_CHUNK=1 -DPORTABLE_COMBINE=ON
cmake --build build-tiny --parallel
(cd build-tiny && ctest --output-on-failure)
python3 tests/smoke.py build-tiny/gzcrc32 --large

cmake -S . -B build-checked -DREAD_CHUNK=17 -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie -no-pie -fno-sanitize-recover=all"
cmake --build build-checked --parallel
(cd build-checked && ctest --output-on-failure)
```

| Test | Observed result |
|---|---|
| counters | Checked addition rejected wraparound. Portable CRC combination agreed with split zlib reference values through UINT64_MAX. |
| smoke | File and binary stdin matched decimal vectors, including empty members, LF and CRLF. A tampered CRC was reported by quick and rejected by verify. |
| format | Valid optional headers including FHCRC, embedded magic, singleton and empty alphabets, 15-bit codes, overlap and maximum distance passed. Malformed cases failed as expected. |
| differential | 117 cases, seed `0xc32de`, both modes matched Python over raw bytes. Includes 10,000 members, external encoders, varied strategies and partitions. |
| smoke --large | Both builds returned `1550353479 4294967299` for A, 4,294,967,297 copies of B, then C. The middle ISIZE was 1. |
| large_input | Both modes returned `3037520761 4296015872`. A following bad member was reported at compressed offset 4,296,364,140. Allow 5 GiB of temporary disk. |
| Public cross-checks | All five generated benchmark files agreed with Python's streaming reference and both GNU and ISA-L pipelines. |

The negative fixtures include every truncation of a short stream, partial
second members, zero padding, bad header CRCs, reserved flags, invalid
LEN/NLEN, missing end symbols, overfull and incomplete trees, repeat
overruns, reserved codes, references into a previous member, wrong ISIZE,
and a nonzero CRC for an empty member. They require failure with no
summary. Linux tests also check output failure on `/dev/full`.

The trust boundary has a direct regression test. Replacing the stored
byte A with Z while preserving its length and trailer leaves the quick
answer unchanged. Full verification rejects that file. Matching results for
valid data do not imply detection of arbitrary damage in quick mode.
