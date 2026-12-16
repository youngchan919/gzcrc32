# Release notes

## 0.1.0 — unreleased

**Quick mode trusts stored trailer CRCs.** It can return the previous result
for damaged data. Use `--verify` to check the payload. A matching CRC and
length cannot establish byte identity.

- Scan stored, fixed and dynamic DEFLATE blocks without expanding the data.
- Report one CRC-32 and the full byte count for all members, including
  members larger than 4 GiB. Accept a file path or standard input.
- Reject malformed structures, length mismatches and trailing bytes.
- Offer streaming zlib verification and [reproducible benchmarks](bench/README.md).

Linux x86-64 has been tested locally. Windows x64 and macOS builds await
CI results. No binary distributions are included.
