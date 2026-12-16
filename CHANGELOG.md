# Release notes

## [0.3.1](https://github.com/youngchan919/gzcrc32/releases/tag/v0.3.1)

- Ship fully static Linux x86-64 and ARM64 executables built with musl.
  They no longer require glibc 2.34 or any shared runtime libraries.
- Check the ELF headers, run the test suite on each target and test
  the extracted Linux binaries in Ubuntu 18.04 containers.
- Keep the CLI, checksum behavior and macOS linking unchanged.

## [0.3.0](https://github.com/youngchan919/gzcrc32/releases/tag/v0.3.0)

First public release. Includes the features from the earlier development
versions below and prebuilt Linux and macOS archives for x86-64 and ARM64.

- Add `-t N` for a parallel DEFLATE scan or full verification on regular
  files, including a single gzip member. Keep stdin sequential.
- Schedule members with known compressed sizes independently. Accept
  existing GZIDX and bgzip .gzi files with `--index PATH`.
- Add `--stats` for accepted jobs, contributing workers and restarts.
- **Quick mode still trusts trailer CRCs and eligible member metadata.**
  Use `--verify` to compute and check the payload CRC and length.
  See [parallel processing](docs/parallel.md) for memory and fallback rules.

## 0.2.0 — development version

- Automatically detect BGZF and eligible Python pgzip and mgzip members
  in the default command, including mixed streams and pipes.
- **Quick mode trusts stored CRCs and now also trusts recognized size
  metadata when skipping DEFLATE.** It can miss malformed bodies and
  return an incorrect result if metadata is wrong. Use `--verify` to
  decompress every member and check its CRC, actual length and declared span.
- Keep the DEFLATE scanner for ordinary gzip and any indexed member where
  the original length might wrap. No new command-line flag is needed.

## 0.1.0 — development version

**Quick mode trusts stored trailer CRCs.** It can return the previous result
for damaged data. Use `--verify` to check the payload. A matching CRC and
length cannot establish byte identity.

- Scan stored, fixed and dynamic DEFLATE blocks without expanding the data.
- Report one CRC-32 and the full byte count for all members, including
  members larger than 4 GiB. Accept a file path or standard input.
- Reject malformed structures, length mismatches and trailing bytes.
- Offer streaming zlib verification and [reproducible benchmarks](bench/README.md).
