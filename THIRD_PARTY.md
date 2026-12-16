# Dependencies and provenance

The scanner and portable CRC combination code were written for this project.
No upstream source files are vendored. Format references are
[RFC 1951](https://www.rfc-editor.org/rfc/rfc1951) and
[RFC 1952](https://www.rfc-editor.org/rfc/rfc1952).

The executable links to the installed [zlib](https://zlib.net/) for header
CRCs, CRC combination where a wide API is available, and full verification.
See the [zlib license](https://zlib.net/zlib_license.html) and
[API manual](https://zlib.net/manual.html). Retain the appropriate notices
for any copy of zlib included in a binary distribution. This source distribution
does not ship zlib.

CMake and a C++17 compiler build the program. Python 3.9+ and its standard
library run the tests. The optional Python pgzip and mgzip packages generate interoperability
fixtures when available. Command-line gzip encoders, GNU coreutils and GNU
time are optional test or benchmark programs invoked as separate processes. They are
not distributed with the project. All fixtures and timed inputs are generated.

## Static Linux archives

The official Linux binaries from 0.3.1 link musl, zlib, libstdc++ and
libgcc statically using Alpine Linux and GCC. Each archive includes
`LICENSE` for gzcrc32, `musl-COPYRIGHT` from musl 1.2.5
(`licenses/musl-COPYRIGHT` in the source tree), and `zlib-LICENSE` from
the installed zlib header. The GCC runtime libraries are distributed
under the [GPLv3](https://www.gnu.org/licenses/gpl-3.0.html) with the
[GCC Runtime Library Exception](https://www.gnu.org/licenses/gcc-exception-3.1.html).
The macOS archives use system libraries.

## Parallel decoding references

The scheduling and decoding code is original C++17. The design draws on
[rapidgzip 0.16.2](https://pypi.org/project/rapidgzip/0.16.2/) and its
[parallel gzip paper](https://arxiv.org/abs/2308.08955). The implementation
review covered the dynamic and stored block finders, GzipBlockFinder,
GzipChunkFetcher and the GZIDX layout in IndexFileFormat.hpp. The reviewed
source archive has SHA-256
`6b16c1db72f97b548b36eb61c95aa2c0099a318609d41c1abc2110393d2dc505`.
No rapidgzip source, generated lookup tables or binaries are distributed.
The optional interop test imports the installed Python package to export a
real index. See also the [BGZF format](https://samtools.github.io/hts-specs/SAMv1.pdf).
