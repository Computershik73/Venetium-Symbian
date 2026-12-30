# nokia.py ls PATH | get PHONE_FOLDER NAME PC_FOLDER | put PC_FOLDER NAME PHONE_FOLDER | free | install PC_FOLDER NAME
# The phone by Nokia's own library (PC Connectivity Solution).
import sys; sys.stdout.reconfigure(encoding="utf-8")
import ctypes as c, sys, datetime
from ctypes import wintypes as w
D = r'C:\Program Files (x86)\PC Connectivity Solution'
import os; os.add_dll_directory(D)
api = c.WinDLL(D + r'\ConnAPI64.dll')
class DEV(c.Structure): _fields_ = [('serial', w.LPWSTR), ('name', w.LPWSTR), ('model', w.LPWSTR), ('maker', w.LPWSTR), ('n', w.DWORD), ('items', c.c_void_p)]
class FOLDER(c.Structure): _fields_ = [('name', w.LPWSTR), ('attr', w.DWORD), ('time', w.FILETIME), ('label', w.LPWSTR), ('memory', w.LPWSTR)]
class FILE(c.Structure): _fields_ = [('name', w.LPWSTR), ('attr', w.DWORD), ('time', w.FILETIME), ('size', w.DWORD), ('mime', w.LPWSTR)]
class SIS(c.Structure): _fields_ = [('file', w.LPWSTR)]
def ck(what, r, ok=(0,)):
    r &= 0xffffffff
    if r not in ok: print('%s: %08x' % (what, r)); sys.exit(1)
    return r
for v in (32, 31, 30):
    r = api.DMAPI_Initialize(v, None) & 0xffffffff
    if r == 0: break
ck('DMAPI_Initialize', r)
for v in (32, 31, 30):
    r = api.FSAPI_Initialize(v, None) & 0xffffffff
    if r == 0: break
ck('FSAPI_Initialize', r)
dm = c.c_void_p(); ck('open', api.CONAOpenDM(c.byref(dm)))
n = w.DWORD(); ck('count', api.CONAGetDeviceCount(dm, c.byref(n)))
if not n.value: print('no phone'); sys.exit(1)
devs = (DEV * n.value)()

ck('devices', api.CONAGetDevices(dm, c.byref(n), devs))
def fs():
    media = w.DWORD(1); h = c.c_void_p(); did = w.DWORD()
    ck('open files', api.CONAOpenFS(c.c_wchar_p(devs[0].serial), c.byref(media), c.byref(h), c.byref(did))); return h
def when(t):
    v = (t.dwHighDateTime << 32 | t.dwLowDateTime) // 10
    return (datetime.datetime(1601, 1, 1) + datetime.timedelta(microseconds=v)).strftime('%Y-%m-%d %H:%M') if v else ''
cmd = sys.argv[1] if len(sys.argv) > 1 else 'devices'
if cmd == 'devices':
    for d in devs: print(d.name, '|', d.model, '|', d.maker)
elif cmd == 'ls':
    h = fs(); f = c.c_void_p(); ck('find', api.CONAFindBegin(h, 0, c.byref(f), c.c_wchar_p(sys.argv[2])))
    while True:
        i = FOLDER()
        if api.CONAFindNextFolder(f, c.byref(i)) & 0xffffffff: break
        print('  <%s> %s %s %s' % (i.name, when(i.time), i.label or '', i.memory or ''))
    while True:
        i = FILE()
        if api.CONAFindNextFile(f, c.byref(i)) & 0xffffffff: break
        print('  %10d %s %s' % (i.size, when(i.time), i.name))
    api.CONAFindEnd(f); api.CONACloseFS(h)
elif cmd == 'free':
    h = fs(); api.CONARefreshDeviceMemoryValues(h)
    for m in sys.argv[2:] or ['DEV', 'DEV2']:
        a, b, u = c.c_int64(), c.c_int64(), c.c_int64()
        r = api.CONAGetMemoryValues(h, c.c_wchar_p(m), c.byref(a), c.byref(b), c.byref(u)) & 0xffffffff
        print(m, '%08x' % r, 'free %.1f MB of %.1f MB' % (a.value / 1e6, b.value / 1e6))
    api.CONACloseFS(h)
elif cmd in ('get', 'put'):
    h = fs(); a = sys.argv
    src, name, dst = (a[2], a[3], a[4])
    r = ck('copy', api.CONACopyFile(h, (2 if cmd == 'get' else 4) | 0x10, c.c_wchar_p(name), c.c_wchar_p(src), c.c_wchar_p(dst))); print('copied', name); api.CONACloseFS(h)
elif cmd == 'raw-apps':
    h = fs(); n2 = w.DWORD(); p = c.c_void_p()
    print('%08x' % (api.CONAListApplications(h, 0, c.byref(n2), c.byref(p)) & 0xffffffff), n2.value)
    if p.value: print(bytes((c.c_char * 256).from_address(p.value)).hex(' ', 8))
    api.CONACloseFS(h)
elif cmd == 'install':
    h = fs(); s = SIS(sys.argv[3])
    r = api.CONAInstallApplication(h, 1, c.byref(s), 0x10000 | 0x40000, c.c_wchar_p(sys.argv[2]), None) & 0xffffffff
    print('install: %08x' % r); api.CONACloseFS(h)
api.CONACloseDM(dm)
