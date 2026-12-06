"""Split pro.esd into N equal byte pieces for the staged WinPE install.

    python split-esd.py <pro.esd> <out dir> <N>

Writes pro.esd.part1..N and chunks.txt ("name sha256" per piece, then
"pro.esd sha256"), the list install.cmd checks against.
"""
import hashlib
import os
import sys

src, out, n = sys.argv[1], sys.argv[2], int(sys.argv[3])
size = os.path.getsize(src)
step = -(-size // n)
os.makedirs(out, exist_ok=True)
lines = []
whole = hashlib.sha256()
with open(src, "rb") as f:
    for i in range(1, n + 1):
        name = "pro.esd.part%d" % i
        path = os.path.join(out, name)
        if os.path.exists(path):
            raise SystemExit(path + " already exists")
        h = hashlib.sha256()
        left = min(step, size - (i - 1) * step)
        with open(path, "wb") as o:
            while left:
                buf = f.read(min(left, 8 << 20))
                o.write(buf)
                h.update(buf)
                whole.update(buf)
                left -= len(buf)
        lines.append("%s %s" % (name, h.hexdigest()))
        print(name, os.path.getsize(path), h.hexdigest())
lines.append("pro.esd %s" % whole.hexdigest())
with open(os.path.join(out, "chunks.txt"), "w", newline="\r\n") as f:
    f.write("\n".join(lines) + "\n")
print("pro.esd", size, whole.hexdigest())
