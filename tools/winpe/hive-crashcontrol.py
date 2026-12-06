"""Make Windows stop codes show their four parameters (offline, no admin).

    python hive-crashcontrol.py <SYSTEM in> <SYSTEM out>

In the current control set's Control\\CrashControl: DisplayParameters = 1
(the stop screen prints the bugcheck arguments) and AutoReboot = 0 (the
screen stays up to be photographed).  Uses offreg.dll like
hive-add-service.py; the output is a new file.
"""
import ctypes
import os
import struct
import sys
from ctypes import wintypes

REG_DWORD = 4
off = ctypes.WinDLL(r"C:\Windows\System32\offreg.dll")
ORHKEY = ctypes.c_void_p


def check(status, what):
    if status != 0:
        raise OSError(status, what)


def open_key(parent, path):
    key = ORHKEY()
    check(off.OROpenKey(parent, ctypes.c_wchar_p(path), ctypes.byref(key)), "OROpenKey " + path)
    return key


def create_key(parent, path):
    key, disposition = ORHKEY(), wintypes.DWORD()
    check(off.ORCreateKey(parent, ctypes.c_wchar_p(path), None, 0, None,
                          ctypes.byref(key), ctypes.byref(disposition)), "ORCreateKey " + path)
    return key


def set_dword(key, name, value):
    data = ctypes.create_string_buffer(struct.pack("<I", value), 4)
    check(off.ORSetValue(key, ctypes.c_wchar_p(name), REG_DWORD, data, 4), "ORSetValue " + name)


def get_dword(key, name):
    vtype, size, value = wintypes.DWORD(), wintypes.DWORD(4), wintypes.DWORD()
    check(off.ORGetValue(key, None, ctypes.c_wchar_p(name), ctypes.byref(vtype),
                         ctypes.byref(value), ctypes.byref(size)), "ORGetValue " + name)
    return value.value


src, dst = sys.argv[1], sys.argv[2]
if os.path.exists(dst):
    raise SystemExit(dst + " already exists")

hive = ORHKEY()
check(off.OROpenHive(ctypes.c_wchar_p(src), ctypes.byref(hive)), "OROpenHive")
select = open_key(hive, "Select")
current = get_dword(select, "Current")
off.ORCloseKey(select)

crash = create_key(hive, "ControlSet%03d\\Control\\CrashControl" % current)
set_dword(crash, "DisplayParameters", 1)
set_dword(crash, "AutoReboot", 0)
print("ControlSet%03d\\Control\\CrashControl" % current,
      "DisplayParameters", get_dword(crash, "DisplayParameters"),
      "AutoReboot", get_dword(crash, "AutoReboot"))
off.ORCloseKey(crash)

check(off.ORSaveHive(hive, ctypes.c_wchar_p(dst), 10, 0), "ORSaveHive")
off.ORCloseHive(hive)
print("saved", dst, os.path.getsize(dst), "bytes")
