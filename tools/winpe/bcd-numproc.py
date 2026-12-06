"""Set numproc in an offline BCD store without admin rights.

    python bcd-numproc.py <BCD in> <BCD out> <processors>

Same method as bcd-testsigning.py: bootmgr's {default} (element 23000003)
names the OS loader object, which gets BcdOSLoaderInteger_NumberOfProcessors
(element 25000061, a 64-bit integer stored as REG_BINARY).  The result is
written to a new file; the input is not changed.
"""
import ctypes
import os
import struct
import sys
from ctypes import wintypes

BOOTMGR = "{9dea862c-5cdd-4e70-acc1-f32b344d4795}"
REG_BINARY = 3

off = ctypes.WinDLL(r"C:\Windows\System32\offreg.dll")
ORHKEY = ctypes.c_void_p


def check(status, what):
    if status != 0:
        raise OSError(status, what)


def open_key(parent, path):
    key = ORHKEY()
    check(off.OROpenKey(parent, ctypes.c_wchar_p(path), ctypes.byref(key)), "OROpenKey " + path)
    return key


def get_value(key, name):
    vtype = wintypes.DWORD()
    size = wintypes.DWORD(0)
    off.ORGetValue(key, None, ctypes.c_wchar_p(name), ctypes.byref(vtype), None, ctypes.byref(size))
    buf = ctypes.create_string_buffer(size.value)
    check(off.ORGetValue(key, None, ctypes.c_wchar_p(name), ctypes.byref(vtype), buf,
                         ctypes.byref(size)), "ORGetValue " + name)
    return vtype.value, buf.raw[: size.value]


src, dst, count = sys.argv[1], sys.argv[2], int(sys.argv[3])
if os.path.exists(dst):
    raise SystemExit(dst + " already exists")

hive = ORHKEY()
check(off.OROpenHive(ctypes.c_wchar_p(src), ctypes.byref(hive)), "OROpenHive")

element = open_key(hive, "Objects\\" + BOOTMGR + "\\Elements\\23000003")
_, raw = get_value(element, "Element")
default = raw.decode("utf-16-le").rstrip("\0")
off.ORCloseKey(element)
print("bootmgr {default} =", default)

elements = open_key(hive, "Objects\\" + default + "\\Elements")
created = ORHKEY()
disposition = wintypes.DWORD()
check(off.ORCreateKey(elements, ctypes.c_wchar_p("25000061"), None, 0, None,
                      ctypes.byref(created), ctypes.byref(disposition)), "ORCreateKey 25000061")
data = (ctypes.c_ubyte * 8)(*struct.pack("<Q", count))
check(off.ORSetValue(created, ctypes.c_wchar_p("Element"), REG_BINARY, data, 8), "ORSetValue")
_, check_raw = get_value(created, "Element")
print("25000061 Element =", check_raw.hex(), "(new key)" if disposition.value == 1 else "(existing key)")
off.ORCloseKey(created)
off.ORCloseKey(elements)

# BCD hives are saved as Windows 10 format.
check(off.ORSaveHive(hive, ctypes.c_wchar_p(dst), 10, 0), "ORSaveHive")
off.ORCloseHive(hive)
print("saved", dst, os.path.getsize(dst), "bytes")
