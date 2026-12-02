# -*- coding: utf-8 -*-
"""
实验四 上位机：串口 -> 网页  (只用 Python 标准库，无需安装任何第三方包)

    python app.py                # 默认 COM7, 网页端口 8765
    python app.py --port COM5    # 指定串口
    python app.py --http 8080    # 指定网页端口

打开 http://127.0.0.1:8765 ；手机连同一网络后访问 http://电脑IP:8765

协议（USART1 115200 8N1）
    上行 ENV 2025-12-01 00:00:05 T=20.1C H=60.0%
         ERR DHT11 TIMEOUT
         ACK TIME OK 2026-11-29 12:53:19
         BOOT ...
    下行 7 字节无帧头 [年-2000, 月, 日, 时, 分, 秒, xor(前 6 字节)]
         发送前用 0xFF 做边界填充
"""
from __future__ import annotations

import argparse
import ctypes
import ctypes.wintypes as wt
import json
import os
import re
import socket
import threading
import time
from collections import deque
from datetime import datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
WEB_DIR = os.path.join(HERE, "web")

BAUD = 115200
HISTORY_MAX = 180          # 历史最多 180 条，不持久化
STALE_SEC = 7.0            # 超过 7 秒没有有效样本 = 过期

# ---------------------------------------------------------------------------
# 串口：直接调 Win32 API，避免依赖 pyserial
# ---------------------------------------------------------------------------
GENERIC_READ = 0x80000000
GENERIC_WRITE = 0x40000000
OPEN_EXISTING = 3
INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value
SETDTR, SETRTS = 5, 3

kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
kernel32.CreateFileW.restype = wt.HANDLE
kernel32.CreateFileW.argtypes = [wt.LPCWSTR, wt.DWORD, wt.DWORD, ctypes.c_void_p,
                                 wt.DWORD, wt.DWORD, wt.HANDLE]
kernel32.ReadFile.argtypes = [wt.HANDLE, ctypes.c_char_p, wt.DWORD,
                              ctypes.POINTER(wt.DWORD), ctypes.c_void_p]
kernel32.WriteFile.argtypes = [wt.HANDLE, ctypes.c_char_p, wt.DWORD,
                               ctypes.POINTER(wt.DWORD), ctypes.c_void_p]
kernel32.CloseHandle.argtypes = [wt.HANDLE]
kernel32.EscapeCommFunction.argtypes = [wt.HANDLE, wt.DWORD]
kernel32.GetCommState.argtypes = [wt.HANDLE, ctypes.c_void_p]
kernel32.SetCommState.argtypes = [wt.HANDLE, ctypes.c_void_p]
kernel32.SetCommTimeouts.argtypes = [wt.HANDLE, ctypes.c_void_p]


class COMMTIMEOUTS(ctypes.Structure):
    _fields_ = [("ReadIntervalTimeout", wt.DWORD),
                ("ReadTotalTimeoutMultiplier", wt.DWORD),
                ("ReadTotalTimeoutConstant", wt.DWORD),
                ("WriteTotalTimeoutMultiplier", wt.DWORD),
                ("WriteTotalTimeoutConstant", wt.DWORD)]


class DCB(ctypes.Structure):
    """Win32 DCB：串口参数直接在里面设，不依赖 mode 命令。"""
    _fields_ = [
        ("DCBlength", wt.DWORD),
        ("BaudRate", wt.DWORD),
        ("fBinary", wt.DWORD, 1),
        ("fParity", wt.DWORD, 1),
        ("fOutxCtsFlow", wt.DWORD, 1),
        ("fOutxDsrFlow", wt.DWORD, 1),
        ("fDtrControl", wt.DWORD, 2),
        ("fDsrSensitivity", wt.DWORD, 1),
        ("fTXContinueOnXoff", wt.DWORD, 1),
        ("fOutX", wt.DWORD, 1),
        ("fInX", wt.DWORD, 1),
        ("fErrorChar", wt.DWORD, 1),
        ("fNull", wt.DWORD, 1),
        ("fRtsControl", wt.DWORD, 2),
        ("fAbortOnError", wt.DWORD, 1),
        ("fDummy2", wt.DWORD, 17),
        ("wReserved", wt.WORD),
        ("XonLim", wt.WORD),
        ("XoffLim", wt.WORD),
        ("ByteSize", wt.BYTE),
        ("Parity", wt.BYTE),
        ("StopBits", wt.BYTE),
        ("XonChar", ctypes.c_char),
        ("XoffChar", ctypes.c_char),
        ("ErrorChar", ctypes.c_char),
        ("EofChar", ctypes.c_char),
        ("EvtChar", ctypes.c_char),
        ("wReserved1", wt.WORD),
    ]


class WinSerial:
    """最小可用的 Windows 串口封装（读线程 + 写短帧）。"""

    def __init__(self, port: str, baud: int = BAUD):
        self.port = port
        self.h = kernel32.CreateFileW(f"\\\\.\\{port}",
                                      GENERIC_READ | GENERIC_WRITE, 0, None,
                                      OPEN_EXISTING, 0, None)
        if not self.h or self.h == INVALID_HANDLE_VALUE:
            raise OSError(f"无法打开 {port} (WinError {ctypes.get_last_error()})")

        dcb = DCB()
        dcb.DCBlength = ctypes.sizeof(DCB)
        if not kernel32.GetCommState(self.h, ctypes.byref(dcb)):
            raise OSError(f"{port} 读取配置失败 (WinError {ctypes.get_last_error()})")
        dcb.BaudRate = baud
        dcb.ByteSize = 8
        dcb.Parity = 0          # NOPARITY
        dcb.StopBits = 0        # ONESTOPBIT
        dcb.fBinary = 1
        dcb.fParity = 0
        dcb.fOutxCtsFlow = 0
        dcb.fOutxDsrFlow = 0
        dcb.fDtrControl = 1     # DTR_CONTROL_ENABLE
        dcb.fRtsControl = 1     # RTS_CONTROL_ENABLE
        dcb.fOutX = 0
        dcb.fInX = 0
        if not kernel32.SetCommState(self.h, ctypes.byref(dcb)):
            raise OSError(f"{port} 设置 {baud} 8N1 失败 (WinError {ctypes.get_last_error()})")

        # 读超时：缓冲区有数据就立刻返回，没有就等 100 ms
        to = COMMTIMEOUTS(0xFFFFFFFF, 0, 100, 0, 500)
        kernel32.SetCommTimeouts(self.h, ctypes.byref(to))
        kernel32.EscapeCommFunction(self.h, SETDTR)
        kernel32.EscapeCommFunction(self.h, SETRTS)

    def read(self, size: int = 512) -> bytes:
        buf = ctypes.create_string_buffer(size)
        n = wt.DWORD(0)
        if not kernel32.ReadFile(self.h, buf, size, ctypes.byref(n), None):
            raise OSError(f"串口读失败 (WinError {ctypes.get_last_error()})")
        return buf.raw[:n.value]

    def write(self, data: bytes) -> None:
        n = wt.DWORD(0)
        if not kernel32.WriteFile(self.h, data, len(data), ctypes.byref(n), None):
            raise OSError(f"串口写失败 (WinError {ctypes.get_last_error()})")

    def close(self) -> None:
        if self.h:
            kernel32.CloseHandle(self.h)
            self.h = None


# ---------------------------------------------------------------------------
# 共享状态：网页每次只读这里的缓存，不重新打开串口、不重复采样
# ---------------------------------------------------------------------------
LOCK = threading.Lock()
STATE = {
    "_ser": None,
    "serial_ok": False,
    "port": "",
    "serial_error": "尚未连接",
    "sensor_ok": False,
    "sensor_msg": "等待数据",
    "seq": 0,                      # 采集序号（有效样本计数）
    "board_date": "--",
    "board_time": "--",
    "pc_recv_at": None,            # 最近一次收到有效样本的电脑时间
    "latest": None,
    "history": deque(maxlen=HISTORY_MAX),
    "ack_state": "idle",           # idle / pending / ok / ng
    "ack_msg": "",
    "ack_time": "",
    "ack_at": None,
    "last_boot": "",
    "lines": deque(maxlen=40),
}

RE_ENV = re.compile(r"^ENV (\d{4}-\d\d-\d\d) (\d\d:\d\d:\d\d) "
                    r"T=(-?\d+(?:\.\d+)?)C? H=(\d+(?:\.\d+)?)%?")
RE_ERR = re.compile(r"^ERR\s+(.+)$")
RE_ACK = re.compile(r"^ACK TIME (OK|NG)\s*(.*)$")
RE_BOOT = re.compile(r"^BOOT\s+(.*)$")


def _iso(ts) -> str:
    return datetime.fromtimestamp(ts).strftime("%Y-%m-%d %H:%M:%S") if ts else "--"


def handle_line(line: str) -> None:
    line = line.strip()
    if not line:
        return
    now = time.time()
    with LOCK:
        STATE["lines"].append(f"{datetime.fromtimestamp(now):%H:%M:%S} {line}")

    m = RE_ENV.match(line)
    if m:
        date_s, time_s, t_s, h_s = m.groups()
        sample = {"ts": now, "t": float(t_s), "h": float(h_s),
                  "dev_date": date_s, "dev_time": time_s}
        with LOCK:
            STATE["sensor_ok"] = True
            STATE["sensor_msg"] = "采集正常"
            STATE["seq"] += 1
            STATE["board_date"] = date_s
            STATE["board_time"] = time_s
            STATE["pc_recv_at"] = now
            STATE["latest"] = dict(sample, seq=STATE["seq"])
            STATE["history"].append(sample)
        return

    m = RE_ERR.match(line)
    if m:
        with LOCK:
            STATE["sensor_ok"] = False
            STATE["sensor_msg"] = m.group(1).strip()
        return

    m = RE_ACK.match(line)
    if m:
        ok, rest = m.group(1), m.group(2).strip()
        with LOCK:
            STATE["ack_state"] = "ok" if ok == "OK" else "ng"
            STATE["ack_msg"] = rest
            STATE["ack_time"] = rest if ok == "OK" else ""
            STATE["ack_at"] = now
        return

    m = RE_BOOT.match(line)
    if m:
        with LOCK:
            STATE["last_boot"] = m.group(1).strip()


def serial_worker(port: str) -> None:
    """独立线程：打开串口 -> 逐行解析；掉线后每 2 秒自动重连。"""
    ser = None
    buf = b""
    t_sync = 0.0
    while True:
        if ser is None:
            try:
                ser = WinSerial(port)
                with LOCK:
                    STATE["_ser"] = ser
                    STATE["serial_ok"] = True
                    STATE["serial_error"] = ""
                    STATE["port"] = port
                    STATE["sensor_msg"] = "等待数据"
                print(f"[串口] {port} 已打开 @ {BAUD}")
                t_sync = 0.0          # 一打开就校时
            except OSError as exc:
                with LOCK:
                    STATE["_ser"] = None
                    STATE["serial_ok"] = False
                    STATE["port"] = port
                    STATE["serial_error"] = str(exc)
                print(f"[串口] {exc}，2 秒后重试")
                time.sleep(2)
                continue

        # 让开发板时钟一直跟着电脑走：连接后立即下发，之后每 20 秒一次
        nowt = time.time()
        if nowt - t_sync >= 20.0:
            try:
                ser.write(b"\xff\xff\xff" + build_time_frame(datetime.now()))
                t_sync = nowt
            except OSError:
                pass

        try:
            chunk = ser.read(512)
        except OSError as exc:
            with LOCK:
                STATE["_ser"] = None
                STATE["serial_ok"] = False
                STATE["serial_error"] = str(exc)
            print(f"[串口] 断开：{exc}")
            try:
                ser.close()
            except Exception:
                pass
            ser = None
            buf = b""
            time.sleep(2)
            continue

        if not chunk:
            continue
        buf += chunk
        while b"\n" in buf:
            raw, buf = buf.split(b"\n", 1)
            handle_line(raw.decode("utf-8", "replace").rstrip("\r"))


def build_time_frame(now: datetime) -> bytes:
    """电脑本地时间 -> 7 字节无帧头数据，末字节是前 6 字节异或。"""
    body = [(now.year - 2000) & 0xFF, now.month, now.day,
            now.hour, now.minute, now.second]
    chk = 0
    for b in body:
        chk ^= b
    return bytes(body + [chk])


def snapshot() -> dict:
    with LOCK:
        now = time.time()
        latest = STATE["latest"]
        age = (now - STATE["pc_recv_at"]) if STATE["pc_recv_at"] else None
        hist = list(STATE["history"])
        t_vals = [s["t"] for s in hist]
        h_vals = [s["h"] for s in hist]
        return {
            "serial": {"ok": STATE["serial_ok"], "port": STATE["port"],
                       "error": STATE["serial_error"], "boot": STATE["last_boot"]},
            "sensor": {"ok": STATE["sensor_ok"], "msg": STATE["sensor_msg"]},
            "seq": STATE["seq"],
            "board": {"date": STATE["board_date"], "time": STATE["board_time"]},
            "pc_recv_at": _iso(STATE["pc_recv_at"]),
            "age": round(age, 1) if age is not None else None,
            "stale": (age is None) or (age > STALE_SEC),
            "samples": len(hist),
            "history": [{"ts": s["ts"], "t": s["t"], "h": s["h"],
                         "time": s["dev_time"]} for s in hist],
            "latest": latest,
            "range": {"t": [min(t_vals), max(t_vals)] if t_vals else None,
                      "h": [min(h_vals), max(h_vals)] if h_vals else None},
            "ack": {"state": STATE["ack_state"], "msg": STATE["ack_msg"],
                    "time": STATE["ack_time"]},
            "now": _iso(now),
        }


# ---------------------------------------------------------------------------
# HTTP 服务
# ---------------------------------------------------------------------------
class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        pass

    def _send(self, code: int, body: bytes, ctype: str) -> None:
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        try:
            self.wfile.write(body)
        except (ConnectionResetError, BrokenPipeError):
            pass

    def do_GET(self):
        path = self.path.split("?")[0]
        if path in ("/", "/index.html"):
            try:
                with open(os.path.join(WEB_DIR, "index.html"), "rb") as fh:
                    self._send(200, fh.read(), "text/html; charset=utf-8")
            except OSError:
                self._send(500, b"index.html missing", "text/plain")
            return
        if path == "/api/state":
            self._send(200, json.dumps(snapshot(), ensure_ascii=False).encode(),
                       "application/json; charset=utf-8")
            return
        self._send(404, b"not found", "text/plain")

    def do_POST(self):
        if self.path.split("?")[0] != "/api/calibrate":
            self._send(404, b"not found", "text/plain")
            return

        now = datetime.now()
        frame = build_time_frame(now)
        with LOCK:
            ser = STATE["_ser"]
            connected = STATE["serial_ok"]
            STATE["ack_state"] = "pending"
            STATE["ack_msg"] = "已排队，等待开发板确认"
            STATE["ack_time"] = ""

        if not connected or ser is None:
            with LOCK:
                STATE["ack_state"] = "ng"
                STATE["ack_msg"] = "串口未连接"
            self._send(503, json.dumps({"queued": False, "error": "串口未连接"},
                                       ensure_ascii=False).encode(),
                       "application/json; charset=utf-8")
            return

        try:
            ser.write(b"\xff\xff\xff" + frame)   # 0xFF 填充，帮助开发板重同步
        except OSError as exc:
            with LOCK:
                STATE["ack_state"] = "ng"
                STATE["ack_msg"] = f"写入失败：{exc}"
            self._send(500, json.dumps({"queued": False, "error": str(exc)},
                                       ensure_ascii=False).encode(),
                       "application/json; charset=utf-8")
            return

        # 202 = 已提交，真正的结果等开发板回 ACK
        self._send(202, json.dumps({"queued": True, "frame": list(frame),
                                    "sent": now.strftime("%Y-%m-%d %H:%M:%S")},
                                   ensure_ascii=False).encode(),
                   "application/json; charset=utf-8")


def local_ips():
    ips = []
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("8.8.8.8", 80))
        ips.append(s.getsockname()[0])
        s.close()
    except OSError:
        pass
    return ips or ["<本机IP>"]


def main() -> None:
    ap = argparse.ArgumentParser(description="实验四 上位机：串口 -> 网页")
    ap.add_argument("--port", default="COM7", help="串口号，例如 COM7")
    ap.add_argument("--http", type=int, default=8765, help="网页端口，默认 8765")
    args = ap.parse_args()

    threading.Thread(target=serial_worker, args=(args.port,), daemon=True).start()
    server = ThreadingHTTPServer(("0.0.0.0", args.http), Handler)
    server.daemon_threads = True

    print("=" * 64)
    print(f"  串口 {args.port} @ {BAUD}  ->  网页 http://127.0.0.1:{args.http}")
    for ip in local_ips():
        print(f"  手机访问： http://{ip}:{args.http}")
    print("  关闭本窗口即停止服务 (Ctrl+C)")
    print("=" * 64)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\n已停止")


if __name__ == "__main__":
    main()
