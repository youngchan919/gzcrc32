# gzcrc32

Get one decimal CRC-32 and the full uncompressed byte count of a gzip stream,
even when it contains multiple members or a member exceeds 4 GiB.

**Quick mode trusts trailer CRCs. It also trusts sizes for eligible BGZF,
pgzip and mgzip members.** Damage can go unnoticed and incorrect metadata
can give an incorrect summary. Use `--verify` to recompute CRCs and lengths.
Equal CRCs and lengths can collide. They do not prove byte identity or
authenticity.

```console
$ printf 123456789 | gzip -c | gzcrc32 -
3421780262 9
```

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
`-C Release` for CTest. Only Linux x86-64 has been exercised locally.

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

The default never reconstructs the original bytes. Skipped bodies receive
no DEFLATE validation. Even a plausible but incorrect ISIZE can be accepted.
For untrusted or changed files, `--verify` always inflates every member,
computes its CRC and length, and checks recognized compressed sizes.
Both modes combine CRCs in order using the **full length of the member
being appended**. The last trailer alone describes only one member.

Both modes require at least one member. Empty members are fine. Truncation,
bad header checksums, nonzero CRCs for empty members and any trailing bytes
(including zero padding) are errors. This is stricter than some gzip readers.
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

- [0.1.0 baseline, commands and raw timings](bench/README.md)
- [Validation and large-file regressions](docs/validation.md)
- [Draft release notes](CHANGELOG.md)
- [MIT license](LICENSE) and [third-party dependencies](THIRD_PARTY.md)
