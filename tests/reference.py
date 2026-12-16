"""Independent streaming reference for valid gzip files."""
import gzip
import sys
import zlib

crc = size = 0
with gzip.open(sys.argv[1], "rb") as src:
    while chunk := src.read(1024 * 1024):
        crc = zlib.crc32(chunk, crc)
        size += len(chunk)
print(crc & 0xffffffff, size)
