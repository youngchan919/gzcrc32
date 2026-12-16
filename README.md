# gzcrc32

Get one decimal CRC-32 and the full uncompressed byte count of a gzip stream,
even when it contains multiple members or a member exceeds 4 GiB.

**Quick mode trusts the CRC-32 stored in every member trailer.** When it
skips a compressed body, it also trusts the declared sizes. A successful
query can therefore return an incorrect result. Use `--verify` to check
the contents of the members present in the input.

```console
$ printf 123456789 | gzip -c | gzcrc32 -
3421780262 9
```

[Download Linux and macOS binaries](https://github.com/youngchan919/gzcrc32/releases/latest) · [Installation](#install-a-binary) · [Build from source](#build-and-test)

## How long does a query take?

![Median of seven warm runs on 1 GiB of synthetic FASTQ. gzcrc32 4.19 s (4.10×), gzcrc32 -t 4 2.40 s (7.16×), gzcrc32 --verify 5.47 s (3.14×), GNU pipeline 17.20 s (1.00×). Speedups are relative to gzip piped to cksum.](bench/fastq.svg)

All four commands returned `4138245488 1073741824` for the same 313.6 MiB
gzip file (1 GiB of synthetic FASTQ, one member, no index). The quick
queries reuse the stored CRC. The other two commands recompute it.
These are warm-cache timings on a shared Linux VM with a four-CPU quota.
[Reproduce this example](bench/README.md#readme-example).

## What a successful result means

Use quick mode to summarize previously checked data. Use `--verify` when
the file may have changed or you need to check it for accidental corruption.
Both modes report one CRC-32 and byte count for the members in input order.

| Mode | What it checks | What can go unnoticed |
|---|---|---|
| Default, ordinary gzip | Scans DEFLATE instructions, counts expanded bytes and checks the low 32 bits against trailer `ISIZE`. | A changed payload that still parses to the same length can return the old CRC. A damaged trailer CRC can also change the reported result. |
| Default, eligible BGZF, Python pgzip or mgzip | Uses the header's `BC`, `IG` or `MZ` field to locate the trailer and trusts `ISIZE` for the expanded length. | The skipped body receives no DEFLATE validation. Plausible but wrong sizes can misplace a boundary or give a wrong byte count. |
| `--verify`, all formats | Fully decompresses each member, recomputes its CRC-32 and length, compares both with the trailer and checks recognized compressed sizes. | A valid stream can still differ from the intended original. Someone who changes the data can also recompute the CRC. |

### Limits shared by both modes

- **Completeness and order.** A gzip stream can contain several independent
  members. If a file containing A followed by B is cut exactly after A,
  both modes can succeed on A alone. Whole members can also be removed,
  duplicated or reordered. The summary may change, but the stream alone
  cannot tell you which members were expected or in what order.
- **Identity and authenticity.** Different byte sequences can have the same
  length and CRC-32. CRC-32 is non-cryptographic. Even a successful
  `--verify` cannot prove byte-for-byte equality or rule out deliberate
  tampering. Compare the decompressed bytes directly for exact equality,
  or check a cryptographic digest of the original bytes from a trusted source.
- **Stable inputs.** Keep the file and any index unchanged throughout the
  query. Concurrent writes can cause failure or an inconsistent result.
- **Implementation limits.** Bugs in parsing, parallel processing or CRC
  combination could affect either mode. For critical decisions, use an
  [independent cross-check](#cross-check-the-result). A matching summary
  alone is insufficient grounds to delete an original.

## Install a binary

Choose a [release archive](https://github.com/youngchan919/gzcrc32/releases/latest)
using `uname -sm`. **Linux release binaries from v0.3.1 are fully static.**
Copy the extracted executable to a machine of the same architecture.
It includes musl, zlib and the C++ runtime, so the host needs no glibc,
libstdc++ or zlib installation. The release tests include Ubuntu 18.04
containers. These share the runner's kernel and do not test old kernels.

macOS builds target macOS 11 or later and use system libraries.
They are not signed with an Apple Developer ID or notarized.

| System | Archive suffix |
|---|---|
| Linux x86_64 | `linux-x86_64.tar.gz` |
| Linux aarch64 | `linux-arm64.tar.gz` |
| Darwin arm64 (Apple silicon) | `macos-arm64.tar.gz` |
| Darwin x86_64 (Intel) | `macos-x86_64.tar.gz` |

Download the archive and `SHA256SUMS` to the same directory. For example,
on Linux x86_64, run the following after checking the version.

```sh
pkg=gzcrc32-0.3.1-linux-x86_64
grep -F "  $pkg.tar.gz" SHA256SUMS | shasum -a 256 -c - &&
  tar -xzf "$pkg.tar.gz" &&
  "./$pkg/gzcrc32" --version
```

On Linux, `sha256sum -c -` also works. To install for your user, run
`mkdir -p "$HOME/.local/bin"` and
`install -m 755 "$pkg/gzcrc32" "$HOME/.local/bin/gzcrc32"`.
Include that directory in your `PATH`.

## Build and test

Use CMake 3.16+, a C++17 compiler and zlib development files. Tests also
require Python 3.9+. On Debian the packages are `cmake g++ zlib1g-dev python3`.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build --parallel
(cd build && ctest --output-on-failure)
```

Run `./build/gzcrc32 --help` or install with
`cmake --install build --prefix "$HOME/.local"`. Set `-DBUILD_TESTING=OFF`
to build without Python. On Windows x64 with Visual Studio and vcpkg, see
the [CI configuration](.github/workflows/ci.yml) for the toolchain command.
Multi-configuration generators need `--config Release` for the build and
`-C Release` for CTest.

### Rebuild the static Linux executable

The normal CMake build uses the system toolchain. To reproduce the Linux
release build with Docker, run this from the source directory on x86-64 or
ARM64. Use an empty build directory. The executable is `build-static/gzcrc32`.

```sh
mkdir build-static
docker run --rm -v "$PWD:/src:ro" -v "$PWD/build-static:/build" alpine:3.22 \
  sh -ec 'apk add --no-cache build-base cmake python3 zlib-dev zlib-static
          sh /src/scripts/linux-static.sh'
```

The script sets a 1 MiB thread stack for musl to accommodate the DEFLATE
tables, checks the ELF for dynamic dependencies and runs CTest.
When redistributing the executable, include the licenses listed in
[THIRD_PARTY.md](THIRD_PARTY.md).

## Use

```sh
gzcrc32 original.gz
gzcrc32 -t 4 --stats reads.gz
gzcrc32 -t 4 --verify reads.gz
gzcrc32 -t 4 --index reads.idx reads.gz
gzcrc32 sample.bgz
gzcrc32 --verify restored.gz
cat part1.gz part2.gz | gzcrc32 -
gzcrc32 -- -leading-dash.gz
gzcrc32 --version
```

Both modes read one file or binary standard input through EOF. Success
prints `CRC32 BYTES` followed by one LF. Exit 0 means the selected query
succeeded, 1 indicates data, I/O or range failure, and 2 indicates incorrect
usage. The program delays output until the entire input succeeds. Diagnostics
on stderr identify the one-based member and zero-based compressed offset
near detection when available.

### Multiple threads

Use `-t 4` on a regular file to parallelize scanning or verification,
including inside a single ordinary gzip member. No index is required.
Workers look for possible DEFLATE block boundaries. A result is accepted
only when the preceding parse reaches the exact same bit position.
Members with known boundaries can run independently.

The default is one thread. An optional `--index PATH` accepts rapidgzip or
indexed_gzip GZIDX indexes and bgzip .gzi files and defaults to two threads.
Stdin and pipes stay sequential. Small files and streams without useful
block boundaries may see no gain. `--stats` reports actual work on stderr.
See [parallel processing](docs/parallel.md) for limits, memory, example
index creation and fallback conditions.

### Automatic selection

Run the same command for every file. Quick mode checks the header of
**each member** independently, including on stdin. File extensions and
embedded gzip magic bytes do not determine the path. Mixed streams work.

| Member | Default behavior |
|---|---|
| BGZF (bgzip) | Read the `BC` subfield, skip the payload, read CRC and ISIZE. Enforce the 64 KiB block limits. |
| Python pgzip or mgzip | Use `IG` or `MZ` sizes when the compressed span rules out ISIZE wraparound. Otherwise scan DEFLATE. |
| Ordinary gzip, pigz, igzip and unknown extras | Scan DEFLATE, check distances, count expanded bytes and compare the low 32 bits with ISIZE. |

The default never reconstructs the original bytes. For the risks of
skipping a body, see [what a successful result means](#what-a-successful-result-means).
Both modes combine CRCs in order using the **full length of the member
being appended**. The last trailer alone describes only one member.

Both modes require at least one member. Empty members are fine. An
incomplete member, a bad header checksum, a nonzero CRC for an empty
member or trailing bytes (including zero padding) cause an error.
This is stricter than some gzip readers.
The scanner follows standard zlib's limit of 30 declared dynamic distance
symbols. RFC 1951 provides space for 32 but reserves symbols 30 and 31.
See [implementation and validation](docs/validation.md) for edge cases.

Memory usage is bounded independently of member count and output size.
For eligible members, quick mode seeks over larger bodies on regular files
and consumes buffered data or pipe input without decoding it. Full verification
reads the whole stream and processes every expanded byte. Counters are unsigned 64-bit and reject overflow.

## Cross-check the result

With Bash and GNU coreutils supporting `crc32b`, check the pipeline status
before relying on its output. Default `cksum` uses a different CRC convention.

```bash
set -eo pipefail
gzip -dc -- input.gz | cksum -a crc32b
```

For valid files, a portable streaming alternative is
`python3 tests/reference.py input.gz`. Neither reference defines the strict
trailing-data policy of this tool.

## Further reading

- [Benchmark results, commands and raw timings](bench/README.md)
- [Validation and large-file regressions](docs/validation.md)
- [Release notes](CHANGELOG.md)
- [MIT license](LICENSE) and [third-party dependencies](THIRD_PARTY.md)
