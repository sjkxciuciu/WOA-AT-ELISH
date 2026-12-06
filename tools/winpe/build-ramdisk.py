import hashlib
import json
import pathlib
import shutil
import struct
import sys

from pyfatfs.PyFatFS import PyFatFS

# Optional: build-ramdisk.py <wim> <output name>.  Without arguments this
# rebuilds the original ramdisk-winpe-22621-text-errors.img from winpe.wim.
root = pathlib.Path("work/winpe-22621")
media = root / "arm64" / "Media"
wim = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else root / "arm64" / "en-us" / "winpe.wim"
base = pathlib.Path("outputs/uefi-usb-binding/v37/ramdisk-winpe-v37-text-errors.img")
out_dir = pathlib.Path("outputs/winpe-22621")
out_dir.mkdir(parents=True, exist_ok=True)
out = out_dir / (sys.argv[2] if len(sys.argv) > 2 else "ramdisk-winpe-22621-text-errors.img")

shutil.copyfile(base, out)

fs = PyFatFS(str(out), offset=1024 * 1024, preserve_case=True)
diagnostic_bcd = fs.readbytes("/EFI/Microsoft/Boot/BCD")

for path in ("/EFI", "/Boot", "/SOURCES"):
    if fs.exists(path):
        fs.removetree(path)
for name in fs.listdir("/"):
    if name.lower() == "bootmgr.efi":
        fs.remove("/" + name)


def copy_file(source: pathlib.Path, target: str):
    parent = target.rsplit("/", 1)[0] or "/"
    fs.makedirs(parent, recreate=True)
    with source.open("rb") as src, fs.openbin(target, "w") as dst:
        shutil.copyfileobj(src, dst, length=4 * 1024 * 1024)


def copy_tree(source: pathlib.Path, target: str):
    for item in source.rglob("*"):
        rel = item.relative_to(source).as_posix()
        dst = target.rstrip("/") + "/" + rel
        if item.is_dir():
            fs.makedirs(dst, recreate=True)
        else:
            copy_file(item, dst)


copy_tree(media / "EFI", "/EFI")
copy_tree(media / "Boot", "/Boot")
copy_file(media / "bootmgr.efi", "/bootmgr.efi")
copy_file(wim, "/SOURCES/BOOT.WIM")

# Keep the already proven v37 diagnostic BCD settings (legacy/text errors and
# disabled automatic recovery) while replacing every executable with 22621.
fs.remove("/EFI/Microsoft/Boot/BCD")
with fs.openbin("/EFI/Microsoft/Boot/BCD", "w") as bcd:
    bcd.write(diagnostic_bcd)
fs.close()


def sha256(path: pathlib.Path):
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(4 * 1024 * 1024), b""):
            h.update(block)
    return h.hexdigest().upper()


check = PyFatFS(str(out), offset=1024 * 1024, read_only=True)
efi_data = check.readbytes("/EFI/Boot/bootaa64.efi")
pe = struct.unpack_from("<I", efi_data, 0x3C)[0]
machine = struct.unpack_from("<H", efi_data, pe + 4)[0]
wim_header = check.readbytes("/SOURCES/BOOT.WIM")[:208]
result = {
    "image": str(out.resolve()),
    "bytes": out.stat().st_size,
    "sha256": sha256(out),
    "filesystem_offset": 1048576,
    "bootaa64_machine": f"0x{machine:04X}",
    "bootaa64_bytes": len(efi_data),
    "boot_wim_bytes": check.getinfo("/SOURCES/BOOT.WIM", namespaces=["details"]).size,
    "boot_wim_signature": wim_header[:8].hex(),
    "bcd_bytes": check.getinfo("/EFI/Microsoft/Boot/BCD", namespaces=["details"]).size,
    "source": "Microsoft Windows PE add-on 10.1.22621.5337",
    "wim": "Windows PE ARM64 build 22621.1",
    "wim_path": str(wim),
}
check.close()

if machine != 0xAA64 or wim_header[:8] != b"MSWIM\0\0\0":
    raise RuntimeError(result)

(out_dir / (out.stem + ".verification.json" if len(sys.argv) > 2 else "verification.json")).write_text(
    json.dumps(result, ensure_ascii=False, indent=2), encoding="utf-8"
)
print(json.dumps(result, ensure_ascii=False, indent=2))
