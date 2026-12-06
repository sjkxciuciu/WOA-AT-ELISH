"""Register a kernel driver service in an offline SYSTEM hive (no admin rights).

    python hive-add-service.py <SYSTEM in> <SYSTEM out> <name> <image path> <start>

Uses the Offline Registry Library (C:\\Windows\\System32\\offreg.dll), the
same way bcd-testsigning.py edits BCD.  The control set comes from
Select\\Current.  ErrorControl is 0 (ignore), so a load failure never stops
WinPE from booting.  Start 1 = system start (loaded by the kernel at boot).
The output is a new file; the input is not changed.
"""
import ctypes
import os
import struct
import sys
from ctypes import wintypes

REG_SZ, REG_EXPAND_SZ, REG_DWORD = 1, 2, 4
off = ctypes.WinDLL(r"C:\Windows\System32\offreg.dll")
ORHKEY = ctypes.c_void_p


def check(status, what):
    if status != 0:
        raise OSError(status, what)


def open_key(parent, path):
    key = ORHKEY()
    check(off.OROpenKey(parent, ctypes.c_wchar_p(path), ctypes.byref(key)), "OROpenKey " + path)
    return key


def get_dword(key, name):
    vtype, size, value = wintypes.DWORD(), wintypes.DWORD(4), wintypes.DWORD()
    check(off.ORGetValue(key, None, ctypes.c_wchar_p(name), ctypes.byref(vtype),
                         ctypes.byref(value), ctypes.byref(size)), "ORGetValue " + name)
    return value.value


def set_value(key, name, vtype, data):
    buf = ctypes.create_string_buffer(data, len(data))
    check(off.ORSetValue(key, ctypes.c_wchar_p(name), vtype, buf, len(data)), "ORSetValue " + name)


src, dst, name, image, start = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4], int(sys.argv[5])
if os.path.exists(dst):
    raise SystemExit(dst + " already exists")

hive = ORHKEY()
check(off.OROpenHive(ctypes.c_wchar_p(src), ctypes.byref(hive)), "OROpenHive")
select = open_key(hive, "Select")
current = get_dword(select, "Current")
off.ORCloseKey(select)
services = open_key(hive, "ControlSet%03d\\Services" % current)

service = ORHKEY()
disposition = wintypes.DWORD()
check(off.ORCreateKey(services, ctypes.c_wchar_p(name), None, 0, None,
                      ctypes.byref(service), ctypes.byref(disposition)), "ORCreateKey " + name)
set_value(service, "Type", REG_DWORD, struct.pack("<I", 1))
set_value(service, "Start", REG_DWORD, struct.pack("<I", start))
set_value(service, "ErrorControl", REG_DWORD, struct.pack("<I", 0))
set_value(service, "ImagePath", REG_EXPAND_SZ, (image + "\0").encode("utf-16-le"))
set_value(service, "DisplayName", REG_SZ, (name + "\0").encode("utf-16-le"))
off.ORCloseKey(service)
off.ORCloseKey(services)
print("ControlSet%03d\\Services\\%s" % (current, name),
      "created" if disposition.value == 1 else "updated", "start", start, "image", image)

check(off.ORSaveHive(hive, ctypes.c_wchar_p(dst), 10, 0), "ORSaveHive")
off.ORCloseHive(hive)
print("saved", dst, os.path.getsize(dst), "bytes")
