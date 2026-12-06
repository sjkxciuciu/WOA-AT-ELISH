import binascii
import hashlib
import pathlib
import struct

from pyfatfs.PyFatFS import PyFatFS

image = pathlib.Path("outputs/winpe-22621/ramdisk-winpe-22621-text-errors.img")
base = pathlib.Path("outputs/uefi-usb-binding/v37/ramdisk-winpe-v37-text-errors.img")
media = pathlib.Path("work/winpe-22621/arm64/Media")
wim = pathlib.Path("work/winpe-22621/arm64/en-us/winpe.wim")


def digest_stream(stream):
    h = hashlib.sha256()
    for block in iter(lambda: stream.read(4 * 1024 * 1024), b""):
        h.update(block)
    return h.hexdigest()


def digest_path(path):
    with path.open("rb") as stream:
        return digest_stream(stream)


with image.open("rb") as disk:
    disk.seek(512)
    primary = bytearray(disk.read(512))
    if primary[:8] != b"EFI PART":
        raise RuntimeError("primary GPT signature")
    header_size, stored_crc = struct.unpack_from("<II", primary, 12)
    primary_for_crc = primary[:header_size]
    struct.pack_into("<I", primary_for_crc, 16, 0)
    if binascii.crc32(primary_for_crc) & 0xFFFFFFFF != stored_crc:
        raise RuntimeError("primary GPT header CRC")
    entries_lba, entries_count, entry_size, entries_crc = struct.unpack_from("<QIII", primary, 72)
    disk.seek(entries_lba * 512)
    entries = disk.read(entries_count * entry_size)
    if binascii.crc32(entries) & 0xFFFFFFFF != entries_crc:
        raise RuntimeError("primary GPT entries CRC")
    backup_lba = struct.unpack_from("<Q", primary, 32)[0]
    disk.seek(backup_lba * 512)
    backup = bytearray(disk.read(512))
    backup_size, backup_crc = struct.unpack_from("<II", backup, 12)
    backup_for_crc = backup[:backup_size]
    struct.pack_into("<I", backup_for_crc, 16, 0)
    if binascii.crc32(backup_for_crc) & 0xFFFFFFFF != backup_crc:
        raise RuntimeError("backup GPT header CRC")

fs = PyFatFS(str(image), offset=1024 * 1024, read_only=True)
old = PyFatFS(str(base), offset=1024 * 1024, read_only=True)

expected = []
for source_root, target_root in ((media / "EFI", "/EFI"), (media / "Boot", "/Boot")):
    for source in source_root.rglob("*"):
        if source.is_file():
            target = target_root + "/" + source.relative_to(source_root).as_posix()
            if target.lower() != "/efi/microsoft/boot/bcd":
                expected.append((source, target))
expected.append((media / "bootmgr.efi", "/bootmgr.efi"))
expected.append((wim, "/SOURCES/BOOT.WIM"))

for source, target in expected:
    with fs.openbin(target, "r") as actual:
        actual_hash = digest_stream(actual)
    source_hash = digest_path(source)
    if actual_hash != source_hash:
        raise RuntimeError(f"content mismatch: {target}")

if fs.readbytes("/EFI/Microsoft/Boot/BCD") != old.readbytes("/EFI/Microsoft/Boot/BCD"):
    raise RuntimeError("diagnostic BCD mismatch")

fs.close()
old.close()
print(f"PASS: GPT CRCs, FAT reads, {len(expected)} source files, and diagnostic BCD")
print(f"IMAGE_SHA256={digest_path(image).upper()}")
