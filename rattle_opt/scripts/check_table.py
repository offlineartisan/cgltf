"""Regenerate the Base64 lookup table and check a candidate cgltf.h."""
import pathlib
import re
import sys

alphabet = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
values = [alphabet.find(bytes([i])) for i in range(256)]
if len(sys.argv) == 1:
    for i in range(0, 256, 16):
        print(", ".join(f"{n:2}" for n in values[i:i + 16]) + ",")
else:
    header = pathlib.Path(sys.argv[1]).read_text()
    body = header.split("static const signed char decode[256] = {", 1)[1].split("}", 1)[0]
    if [int(v) for v in re.findall(r"-?\d+", body)] != values:
        sys.exit("Base64 lookup table mismatch")
