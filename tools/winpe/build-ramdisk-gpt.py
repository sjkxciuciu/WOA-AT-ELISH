"""Build a WinPE RAM disk image from scratch, for WIMs too large for the
352 MiB v37 template that build-ramdisk.py copies.

    python build-ramdisk-gpt.py <media dir> <wim> <out image> <size MiB> [BCD]

The optional BCD replaces the media's own BCD (same path, original case).

Layout matches the v37 image: GPT (protective MBR), one EFI system partition
"WINPE" from LBA 2048 to the last usable LBA, FAT32 (pyfatfs mkfs).  Copies
<media>/EFI, <media>/Boot, <media>/bootmgr.efi and the media's own BCD
(EFI/Microsoft/Boot/BCD), and the WIM as /SOURCES/BOOT.WIM.
Run with work/pyfat-venv.
"""
import hashlib
import json
import os
import pathlib
import shutil
import struct
import sys
import uuid
import zlib

from pyfatfs.PyFat import PyFat
from pyfatfs.PyFatFS import PyFatFS

SECTOR = 512
PART_START = 2048
ESP_TYPE = uuid.UUID("c12a7328-f81f-11d2-ba4b-00a0c93ec93b")

media = pathlib.Path(sys.argv[1])
wim = pathlib.Path(sys.argv[2])
out = pathlib.Path(sys.argv[3])
total = int(sys.argv[4]) * 1024 * 1024 // SECTOR
bcd_override = pathlib.Path(sys.argv[5]) if len(sys.argv) > 5 else None
last_usable = total - 34
part_sectors = last_usable - PART_START + 1

# 1. FAT32 partition contents, formatted in a separate file.
part = out.with_suffix(".part")
with open(part, "wb") as f:
    f.truncate(part_sectors * SECTOR)
PyFat().mkfs(str(part), PyFat.FAT_TYPE_FAT32, size=part_sectors * SECTOR, label="WINPE")

# 2. GPT around it.
entry = bytearray(128)
entry[0:16] = ESP_TYPE.bytes_le
entry[16:32] = uuid.uuid4().bytes_le
struct.pack_into("<QQQ", entry, 32, PART_START, last_usable, 0)
entry[56:56 + 10] = "WINPE".encode("utf-16-le")
entries = bytes(entry) + bytes(127 * 128)
entries_crc = zlib.crc32(entries) & 0xFFFFFFFF
disk_guid = uuid.uuid4().bytes_le


def header(my_lba, alt_lba, entries_lba):
    h = bytearray(92)
    h[0:8] = b"EFI PART"
    struct.pack_into("<IIIIQQQQ", h, 8, 0x00010000, 92, 0, 0, my_lba, alt_lba, 34, last_usable)
    h[56:72] = disk_guid
    struct.pack_into("<QIII", h, 72, entries_lba, 128, 128, entries_crc)
    struct.pack_into("<I", h, 16, zlib.crc32(bytes(h)) & 0xFFFFFFFF)
    return bytes(h) + bytes(SECTOR - 92)


mbr = bytearray(SECTOR)
struct.pack_into("<B3sB3sII", mbr, 446, 0, b"\x00\x02\x00", 0xEE, b"\xff\xff\xff",
                 1, min(total - 1, 0xFFFFFFFF))
mbr[510:512] = b"\x55\xaa"

with open(out, "wb") as img:
    img.truncate(total * SECTOR)
    img.write(mbr)
    img.write(header(1, total - 1, 2))
    img.write(entries)
    img.seek(PART_START * SECTOR)
    with open(part, "rb") as src:
        shutil.copyfileobj(src, img, length=4 * 1024 * 1024)
    img.seek((total - 33) * SECTOR)
    img.write(entries)
    img.write(header(total - 1, 1, total - 33))
os.remove(part)

# 3. Files.
fs = PyFatFS(str(out), offset=PART_START * SECTOR, preserve_case=True)


def copy_file(source: pathlib.Path, target: str):
    parent = target.rsplit("/", 1)[0] or "/"
    fs.makedirs(parent, recreate=True)
    with source.open("rb") as src, fs.openbin(target, "w") as dst:
        shutil.copyfileobj(src, dst, length=4 * 1024 * 1024)


for name in ("EFI", "Boot"):
    for item in (media / name).rglob("*"):
        dst = "/" + name + "/" + item.relative_to(media / name).as_posix()
        if item.is_dir():
            fs.makedirs(dst, recreate=True)
        else:
            copy_file(item, dst)
copy_file(media / "bootmgr.efi", "/bootmgr.efi")
copy_file(wim, "/SOURCES/BOOT.WIM")
if bcd_override is not None:
    bcd_path = next("/EFI/" + p.relative_to(media / "EFI").as_posix()
                    for p in (media / "EFI").rglob("*")
                    if p.is_file() and p.name.lower() == "bcd"
                    and p.parent.name.lower() == "boot"
                    and p.parent.parent.name.lower() == "microsoft")
    fs.remove(bcd_path)
    copy_file(bcd_override, bcd_path)
fs.close()

check = PyFatFS(str(out), offset=PART_START * SECTOR, read_only=True)


def ci(path):
    # pyfatfs matches names case-sensitively; UEFI does not, and the 26100
    # ISO uses lower case (efi\boot, efi\microsoft\boot\bcd).
    real = ""
    for part_name in path.strip("/").split("/"):
        names = check.listdir(real or "/")
        real += "/" + next(n for n in names if n.lower() == part_name.lower())
    return real


efi = check.readbytes(ci("/EFI/Boot/bootaa64.efi"))
pe = struct.unpack_from("<I", efi, 0x3C)[0]
result = {
    "image": str(out.resolve()),
    "bytes": out.stat().st_size,
    "sha256": hashlib.sha256(out.read_bytes()).hexdigest().upper(),
    "bootaa64_machine": "0x%04X" % struct.unpack_from("<H", efi, pe + 4)[0],
    "boot_wim_bytes": check.getinfo("/SOURCES/BOOT.WIM", namespaces=["details"]).size,
    "bcd_bytes": check.getinfo(ci("/EFI/Microsoft/Boot/BCD"), namespaces=["details"]).size,
    "bcd_sha256": hashlib.sha256(check.readbytes(ci("/EFI/Microsoft/Boot/BCD"))).hexdigest().upper(),
    "bcd_override": str(bcd_override) if bcd_override else None,
    "media": str(media),
    "wim": str(wim),
}
check.close()
out.with_suffix(".verification.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
print(json.dumps(result, indent=2))
