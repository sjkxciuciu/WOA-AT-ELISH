import json
import pathlib
import shutil
import struct
import subprocess

old_root = pathlib.Path("work/winpe")
root = pathlib.Path("work/winpe-22621")
layout = root / "layout" / "Installers"
manifest = json.loads((old_root / "arm64-files.json").read_text(encoding="utf-8"))
out = root / "arm64"
expanded = root / "expanded"

# The republished 22621 add-on preserves the MSI file keys and CAB names used by
# the newer add-on.  Treat the old manifest only as a path/key map; derive sizes
# from the actual 22621 payloads and validate the resulting binaries below.
for cab_name in sorted({entry["cab"] for entry in manifest}):
    cab = layout / cab_name
    if not cab.is_file():
        raise FileNotFoundError(cab)
    dest = expanded / cab_name
    dest.mkdir(parents=True, exist_ok=True)
    proc = subprocess.run(
        ["expand.exe", "-F:*", str(cab), str(dest)],
        capture_output=True,
        text=True,
    )
    if proc.returncode:
        raise RuntimeError(proc.stdout + proc.stderr)

for entry in manifest:
    source = expanded / entry["cab"] / entry["key"]
    if not source.is_file():
        raise FileNotFoundError(source)
    target = out / entry["path"].split("/arm64/", 1)[1]
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, target)

efi = out / "Media/EFI/Boot/bootaa64.efi"
data = efi.read_bytes()
pe = struct.unpack_from("<I", data, 0x3C)[0]
if data[pe:pe + 4] != b"PE\0\0":
    raise ValueError("bootaa64.efi is not PE")
machine = struct.unpack_from("<H", data, pe + 4)[0]
if machine != 0xAA64:
    raise ValueError(f"wrong PE machine: {machine:#x}")

wim = out / "en-us/winpe.wim"
header = wim.read_bytes()[:208]
if header[:8] != b"MSWIM\0\0\0":
    raise ValueError("winpe.wim header is invalid")

print(f"Extracted {len(manifest)} ARM64 files")
print(f"bootaa64.efi machine={machine:#x} size={efi.stat().st_size}")
print(f"winpe.wim size={wim.stat().st_size}")
