r"""CODA client for Sup on Symbian phones: TCF over the phone's USB serial port.

The transport Qt Creator 2.4 uses (src/shared/symbianutils/codadevice.cpp):
  frame  = 0x01 0x92 lenHi lenLo payload; payloads of 1 KiB - 2 and more go as
           chunks 0xfe <n-1> data, 0x00 <n-2> data, ... 0x00 0x00 data
  ping   = 0xfc 0x1f; pong = 0xfc 0xf1 <version>, answered by the Locator hello
  msg    = 'C' \0 token \0 service \0 command \0 args (JSON, \0-separated)
  reply  = 'R' \0 token \0 values...; event = 'E' \0 service \0 name \0 values...
Windows only (the port is opened through kernel32). See README.md.
"""
import ctypes
import json
import sys
import time
from ctypes import wintypes

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
k32.CreateFileW.restype = wintypes.HANDLE
k32.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.LPVOID,
                            wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
k32.ReadFile.argtypes = [wintypes.HANDLE, wintypes.LPVOID, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD), wintypes.LPVOID]
k32.WriteFile.argtypes = [wintypes.HANDLE, wintypes.LPCVOID, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD), wintypes.LPVOID]
k32.SetCommTimeouts.argtypes = [wintypes.HANDLE, ctypes.c_void_p]
for f in ("GetCommState", "SetCommState"):
    getattr(k32, f).argtypes = [wintypes.HANDLE, ctypes.c_void_p]
k32.BuildCommDCBW.argtypes = [wintypes.LPCWSTR, ctypes.c_void_p]
k32.EscapeCommFunction.argtypes = [wintypes.HANDLE, wintypes.DWORD]
k32.PurgeComm.argtypes = [wintypes.HANDLE, wintypes.DWORD]
TRACE = "--trace" in sys.argv
GENERIC_RW = 0xC0000000
OPEN_EXISTING = 3


class COMMTIMEOUTS(ctypes.Structure):
    _fields_ = [(n, wintypes.DWORD) for n in (
        "ReadIntervalTimeout", "ReadTotalTimeoutMultiplier", "ReadTotalTimeoutConstant",
        "WriteTotalTimeoutMultiplier", "WriteTotalTimeoutConstant")]


class Port:
    def __init__(self, name):
        self.h = k32.CreateFileW("\\\\.\\" + name, GENERIC_RW, 0, None, OPEN_EXISTING, 0, None)
        if self.h in (None, 0, wintypes.HANDLE(-1).value, 0xFFFFFFFFFFFFFFFF):
            raise OSError(ctypes.get_last_error(), "cannot open " + name)
        # 115200 8N1 with DTR/RTS raised: USB CDC ports stay silent until the host does.
        dcb = ctypes.create_string_buffer(80)
        ctypes.cast(dcb, ctypes.POINTER(wintypes.DWORD))[0] = 28   # DCBlength
        k32.GetCommState(self.h, dcb)
        k32.BuildCommDCBW("baud=115200 parity=N data=8 stop=1 dtr=on rts=on", dcb)
        if not k32.SetCommState(self.h, dcb) and TRACE:
            print("SetCommState failed", ctypes.get_last_error())
        k32.EscapeCommFunction(self.h, 5)   # SETDTR
        k32.EscapeCommFunction(self.h, 3)   # SETRTS
        k32.PurgeComm(self.h, 0x000F)
        t = COMMTIMEOUTS(0xFFFFFFFF, 0, 0, 0, 2000)   # reads return at once with what is there
        k32.SetCommTimeouts(self.h, ctypes.byref(t))

    def write(self, data):
        n = wintypes.DWORD()
        ok = k32.WriteFile(self.h, data, len(data), ctypes.byref(n), None)
        if TRACE:
            print("TX", ok, n.value, data[:64].hex(), flush=True)

    def read(self):
        buf = ctypes.create_string_buffer(65536)
        n = wintypes.DWORD()
        ok = k32.ReadFile(self.h, buf, len(buf), ctypes.byref(n), None)
        if TRACE and (n.value or not ok):
            print("RX", ok, ctypes.get_last_error() if not ok else "", buf.raw[:n.value][:80].hex(), flush=True)
        return buf.raw[:n.value]


def frame(payload):
    return bytes([0x01, 0x92, len(payload) >> 8, len(payload) & 0xFF]) + payload


class Coda:
    def __init__(self, port):
        self.p = Port(port)
        self.buf = b""
        self.long = b""     # a chunked message being reassembled
        self.token = 0
        self.stop = False   # pump() returns early once set
        self.pong = False

    def send_raw(self, payload):
        # Messages over 1 KiB - 2 go as chunks (Qt Creator's encodeUsbSerialMessage):
        # 0xfe <n-1> data, then 0x00 <n-2> data ... 0x00 0x00 data.
        size = 0x400 - 2
        if len(payload) < size:
            self.p.write(frame(payload))
            return
        count = (len(payload) + size - 1) // size
        out = b""
        for i in range(count):
            head = bytes([0xFE if i == 0 else 0x00, count - 1 - i])
            out += frame(head + payload[i * size:(i + 1) * size])
        self.p.write(out)

    def cmd(self, service, command, args=b""):
        self.token += 1
        msg = b"C\0" + str(self.token).encode() + b"\0" + service.encode() + b"\0" + command.encode() + b"\0" + args
        if not msg.endswith(b"\0"):
            msg += b"\0"
        self.send_raw(msg)
        return str(self.token)

    def pump(self, seconds, on_msg):
        end = time.time() + seconds
        while time.time() < end:
            data = self.p.read()
            if not data:
                time.sleep(0.02)
                continue
            self.buf += data
            while len(self.buf) >= 4:
                if self.buf[0] != 0x01:
                    i = self.buf.find(b"\x01", 1)
                    self.buf = self.buf[i:] if i > 0 else b""
                    continue
                ln = (self.buf[2] << 8) | self.buf[3]
                if len(self.buf) < 4 + ln:
                    break
                proto, payload = self.buf[1], self.buf[4:4 + ln]
                self.buf = self.buf[4 + ln:]
                if proto == 0x92 and len(payload) > 2 and payload[0] in (0xFE, 0x00):
                    # chunked long message: 0xfe <n-1> ... 0x00 0x00 <last>
                    self.long = payload[2:] if payload[0] == 0xFE else self.long + payload[2:]
                    if payload[1] != 0:
                        continue
                    payload, self.long = self.long, b""
                if proto != 0x92:
                    on_msg(("raw%02x" % proto, payload))
                elif payload.startswith(b"\xfc\xf1"):
                    on_msg(("pong", payload[2:]))
                else:
                    on_msg(("msg", payload))
            if self.stop:
                return


def hello(c, on_msg, tries=6):
    """Open the conversation: CODA notices the port opening (DTR) a moment
    late, so listen first, then ping until it answers. on_msg must answer a
    ("pong", ...) with the Locator hello and set c.pong."""
    c.pong = False
    c.pump(3, on_msg)
    for _ in range(tries):
        c.send_raw(b"\xfc\x1f")
        c.pump(3, on_msg)
        if c.pong:
            c.pump(1, on_msg)
            return True
    return False


def js(*args):
    """TCF arguments: JSON values separated by NUL bytes."""
    return b"\0".join(json.dumps(a, separators=(",", ":")).encode() for a in args)


class Rpc:
    """Synchronous calls for the small tools: call() waits for the reply."""

    def __init__(self, port):
        self.c = Coda(port)
        self.reply = None
        if not hello(self.c, self._on_msg):
            sys.exit("no answer from CODA on %s (close Nokia Suite / PC Suite, restart CODA)" % port)

    def _on_msg(self, m):
        kind, payload = m
        if kind == "pong":
            self.c.pong = True
            self.c.send_raw(b'E\0Locator\0Hello\0["Locator"]\0')
            return
        parts = payload.split(b"\0")
        if parts[0] == b"R":
            self.reply = [json.loads(p) for p in parts[2:] if p]

    def call(self, service, command, *args, timeout=20):
        self.reply = None
        self.c.cmd(service, command, js(*args))
        end = time.time() + timeout
        while self.reply is None and time.time() < end:
            self.c.pump(0.05, self._on_msg)
        return self.reply
