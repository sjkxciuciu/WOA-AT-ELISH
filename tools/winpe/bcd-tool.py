"""Copy /EFI/Microsoft/Boot/BCD out of, or back into, a WinPE ramdisk image.

    python bcd-tool.py get <ramdisk.img> <bcd file>
    python bcd-tool.py put <ramdisk.img> <bcd file>

The image is the one built by build-ramdisk.py (FAT at a 1 MiB offset).
Run with work/pyfat-venv, which has pyfatfs.
"""
import sys

from pyfatfs.PyFatFS import PyFatFS

BCD = "/EFI/Microsoft/Boot/BCD"

mode, image, local = sys.argv[1:4]
fs = PyFatFS(image, offset=1024 * 1024, preserve_case=True, read_only=(mode == "get"))
if mode == "get":
    with open(local, "wb") as out:
        out.write(fs.readbytes(BCD))
elif mode == "put":
    data = open(local, "rb").read()
    fs.remove(BCD)
    with fs.openbin(BCD, "w") as dst:
        dst.write(data)
else:
    raise SystemExit(__doc__)
fs.close()
print(mode, BCD, "ok")
