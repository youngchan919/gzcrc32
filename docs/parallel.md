# Parallel gzip processing

Use the same options for a single gzip member and a concatenated stream.

```sh
gzcrc32 -t 4 --stats reads.gz
gzcrc32 -t 4 --verify reads.gz
gzcrc32 -t 4 --index reads.idx reads.gz
gzcrc32 -t 4 --verify --index sample.bgz.gzi sample.bgz
```

The thread limit includes the caller. The default is one thread, or two
with an explicit index. Use `-t N` or `--threads N` to select 1 through 64.
The original streaming path remains the default. Stdin, named pipes and
files too large for 64-bit bit offsets use it even with `-t`. An explicit
index requires a nonempty regular file with representable bit offsets.
Keep the input and index stable during the query.

## Ordinary gzip without an index

Workers look for DEFLATE block starts near 512 KiB compressed intervals.
They test dynamic trees at bit offsets using the code counts, the Kraft
sum for the code-length alphabet and the actual decoder. They also try
byte-aligned stored blocks with matching LEN and NLEN. The search examines
at most 96 KiB and tries at most 256 decodes per interval. A worker stops
at a block boundary, retaining the precise bit offset before any final
padding. Fixed trees can be decoded from a connected boundary or an index.

**A candidate is never evidence of a boundary by itself.** The coordinator
starts at the real gzip header. It consumes blocks in order and accepts a
worker result only when the current bit offset equals that result's start.
It decodes gaps, discards candidates behind the cursor and reads the trailer
only after the final block. A missed candidate costs work. An error in the
connected parse fails the query. No header search can skip a member.

For a distance D after S bytes of local output, a worker needs at least
max(0, D − S) bytes from earlier blocks. It records the maximum such value.
The coordinator compares that maximum with the byte count already produced
**within the current member**. This check handles overlapping copies without
retaining payload bytes in quick mode. All segments of one member share
one trailer CRC, used exactly once.

## Full verification

The default single-threaded verifier and independent member jobs use zlib.
For parallel segments inside an ordinary member, the DEFLATE decoder emits
16-bit symbols. A symbol represents a literal byte or a reference into the
preceding 32 KiB. Forward copies propagate these references, including
overlap. A segment without external dependencies can compute its own CRC.
For a dependent segment the coordinator resolves references from the actual
preceding output, computes the CRC with zlib and updates the dictionary.
It combines segment CRCs in order and checks the whole member against
its trailer. Index dictionaries are never used to reconstruct bytes.

At most 16 speculative verification segments are queued. Each segment has
a 4 MiB expanded output limit (8 MiB of symbols plus temporary allocation
during growth). It normally stops at a block boundary after 2 MiB of output.
If a connected decode reaches the cap inside a block, the program restarts
that member with the streaming zlib verifier. Quick mode has no symbol
buffers or expansion cap. Memory scales with the chosen parallelism.

Small files, long fixed blocks, high expansion ratios and extensive history
dependencies can leave little parallel work. Extra reads, thread startup
and ordered resolution can outweigh the savings. Use `-t 1` without an
index for the original low-memory path.

## Independent members and existing indexes

* BGZF, pgzip and mgzip headers identify the next member directly. With
  multiple threads their jobs can run independently. A bounded queue
  collects results in input order. Quick mode retains the
  [metadata trust rules](validation.md). Verification checks the real span.
* `--index` accepts [indexed_gzip](https://github.com/pauldmccarthy/indexed_gzip)
  GZIDX v0/v1 with a 32 KiB window, including rapidgzip exports. Offsets
  are byte position × 8 minus the bit count. The reader checks structure,
  file size, ordering and bounds, then uses compressed positions as hints.
  It bridges sparse checkpoints with additional speculative probes.
  Stale positions that do not connect are discarded. A successful query
  does not certify that the index is current.
* A [bgzip .gzi](https://www.htslib.org/doc/bgzip.html) lists member
  boundaries as byte offsets. Every scheduled range must consume exactly
  one complete member. A mismatch fails the query. Both index readers
  stream fixed-size records, ignoring the raw sizes for the calculation.
  Index creation is optional and external. No sidecar is opened implicitly.

To create a compatible index with Python rapidgzip 0.16.2, use a fresh
destination path. Building the index incurs an initial pass over the file.

```python
import rapidgzip
with rapidgzip.open("reads.gz", parallelization=4) as src, open("reads.idx", "xb") as dst:
    src.seek(0, 2)
    src.export_index(dst)
```

For BGZF, `bgzip -r sample.bgz` builds a .gzi file. BGZF processing also
works without that file.

## Observing actual work

`--stats` writes counters to stderr. Standard output remains one checksum line.

| Field | Meaning |
|---|---|
| threads | Configured thread limit on the selected path, including the caller |
| segment_workers, member_workers | Distinct background threads contributing accepted segments or independent members, excluding the caller |
| accepted_segments | Connected speculative or indexed results, including jobs executed by the caller |
| indexed_segments | Accepted starts supplied directly by GZIDX |
| independent_members | Ordered member jobs from header metadata or a .gzi index |
| discarded | Failed or disconnected speculative jobs encountered during the scan |
| serial_restarts | Members restarted in zlib due to the verification cap |
| linked_bytes | Expanded bytes in verification segments requiring a previous dictionary |

Counters describe work performed, including work before a restart. They are
not timings or a guaranteed speedup. The build needs C++17 threads and zlib.
The [implementation references](../THIRD_PARTY.md) and optional Python
interop tests do not add a runtime dependency on rapidgzip.
