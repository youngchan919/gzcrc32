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
