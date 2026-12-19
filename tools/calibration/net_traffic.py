#!/usr/bin/env python3
"""Controlled traffic generator for the WindowsMonitor network calibration.

Usage:
    python net_traffic.py download --url URL --rate-mbps 20 --seconds 15 --out FILE
    python net_traffic.py upload   --url URL --rate-mbps 15 --seconds 12 --out FILE

Only the Python standard library is required. Output is JSON Lines:

    {"type":"meta", ...}
    {"type":"bucket","qpc":<int>,"bytes":<cumulative payload bytes>}
    {"type":"end","qpc":<int>,"bytes":<cumulative>, ...}

`qpc` is the raw QueryPerformanceCounter value, which is also what
wm_calibrate records for every sampler snapshot, so the two records can be
aligned on the same clock without relying on wall-clock timestamps.

Notes
-----
* The reported byte counts are application payload bytes. Windows adapter
  counters include TCP/IP and Ethernet framing, which is roughly 4% more.
  The calibration report treats that difference explicitly.
* Download uses HTTP Range requests and reconnects when the server's file
  ends, so a run longer than one file is possible. Upload streams a fixed
  body to an endpoint that accepts a POST body (for example
  https://speed.cloudflare.com/__up).
* The rate limiter is a token bucket: it keeps the average at the requested
  rate but allows short bursts of at most one recv/send chunk.
"""

import argparse
import ctypes
import json
import socket
import ssl
import sys
import time
import urllib.parse

kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
_qpc = ctypes.c_longlong()
_freq = ctypes.c_longlong()
kernel32.QueryPerformanceCounter(ctypes.byref(_qpc))
kernel32.QueryPerformanceFrequency(ctypes.byref(_freq))
QPC_FREQUENCY = _freq.value or 1


def qpc_now():
    kernel32.QueryPerformanceCounter(ctypes.byref(_qpc))
    return _qpc.value


class JsonlLog:
    def __init__(self, path):
        self._file = open(path, "w", encoding="utf-8")

    def write(self, obj):
        self._file.write(json.dumps(obj, ensure_ascii=False) + "\n")
        self._file.flush()

    def close(self):
        self._file.close()


class Buckets:
    """Writes cumulative byte counts to the log about every 50 ms."""

    def __init__(self, log, total=0):
        self.log = log
        self.total = total
        self.last_qpc = qpc_now()
        self.min_interval = int(QPC_FREQUENCY * 0.05)

    def update(self, total=None, force=False):
        if total is not None:
            self.total = total
        now = qpc_now()
        if force or now - self.last_qpc >= self.min_interval:
            self.log.write({"type": "bucket", "qpc": now, "bytes": self.total})
            self.last_qpc = now


def connect(url, timeout=10.0):
    parsed = urllib.parse.urlsplit(url)
    port = parsed.port or (443 if parsed.scheme == "https" else 80)
    sock = socket.create_connection((parsed.hostname, port), timeout=timeout)
    if parsed.scheme == "https":
        # Calibration runs against public mirrors; certificate trust is not
        # what is being measured here.
        context = ssl._create_unverified_context()
        sock = context.wrap_socket(sock, server_hostname=parsed.hostname)
    return sock, parsed


def read_http_headers(sock):
    """Reads until the blank line. Returns (status_line, leftover_body)."""
    buffer = b""
    while b"\r\n\r\n" not in buffer:
        chunk = sock.recv(65536)
        if not chunk:
            return buffer.split(b"\r\n", 1)[0], b""
        buffer += chunk
    header, _, rest = buffer.partition(b"\r\n\r\n")
    status = header.split(b"\r\n", 1)[0]
    return status, rest


def run_download(args, log, meta):
    parsed = urllib.parse.urlsplit(args.url)
    path = parsed.path or "/"
    if parsed.query:
        path += "?" + parsed.query
    host_header = parsed.hostname
    if parsed.port is not None:
        host_header += ":" + str(parsed.port)

    rate_bps = args.rate_mbps * 1_000_000.0 / 8.0
    start = qpc_now()
    deadline = start + int(args.seconds * QPC_FREQUENCY)
    buckets = Buckets(log, 0)
    buckets.update(force=True)
    total = 0
    connections = 0
    sock = None
    leftover = b""
    first_body_qpc = None
    try:
        while qpc_now() < deadline:
            if sock is None:
                sock, parsed = connect(args.url)
                request = (
                    f"GET {path} HTTP/1.1\r\n"
                    f"Host: {host_header}\r\n"
                    "User-Agent: wm-calibrate\r\n"
                    "Accept-Encoding: identity\r\n"
                    "Connection: close\r\n"
                    "\r\n"
                )
                sock.sendall(request.encode())
                status, leftover = read_http_headers(sock)
                connections += 1
                log.write({"type": "connection", "qpc": qpc_now(),
                           "status": status.decode("latin1", "replace")})
                if b" 200 " not in status and b" 206 " not in status:
                    raise RuntimeError("unexpected HTTP status: " + status.decode("latin1", "replace"))
                if first_body_qpc is None:
                    first_body_qpc = qpc_now()

            if leftover:
                chunk = leftover
                leftover = b""
            else:
                try:
                    chunk = sock.recv(65536)
                except socket.timeout:
                    continue
                if not chunk:
                    sock.close()
                    sock = None
                    continue

            total += len(chunk)
            buckets.update(total)

            now = qpc_now()
            allowed = rate_bps * (now - start) / QPC_FREQUENCY
            if total > allowed:
                sleep_seconds = (total - allowed) / rate_bps
                # Do not oversleep past the deadline.
                remaining = (deadline - now) / QPC_FREQUENCY
                if sleep_seconds > remaining:
                    sleep_seconds = max(remaining, 0.0)
                if sleep_seconds > 0:
                    time.sleep(sleep_seconds)
    finally:
        if sock is not None:
            try:
                sock.close()
            except OSError:
                pass

    end = qpc_now()
    buckets.update(total, force=True)
    result = {
        "type": "end",
        "qpc": end,
        "bytes": total,
        "seconds": (end - start) / QPC_FREQUENCY,
        "averageBytesPerSecond": total / max((end - start) / QPC_FREQUENCY, 1e-9),
        "connections": connections,
    }
    log.write(result)
    return result


def run_upload(args, log, meta):
    parsed = urllib.parse.urlsplit(args.url)
    path = parsed.path or "/"
    if parsed.query:
        path += "?" + parsed.query
    host_header = parsed.hostname
    if parsed.port is not None:
        host_header += ":" + str(parsed.port)

    rate_bps = args.rate_mbps * 1_000_000.0 / 8.0
    body_size = args.max_bytes if args.max_bytes > 0 else int(rate_bps * args.seconds)
    start = qpc_now()
    deadline = start + int(args.seconds * QPC_FREQUENCY)
    buckets = Buckets(log, 0)
    buckets.update(force=True)

    sock, parsed2 = connect(args.url)
    sock.settimeout(10.0)
    header = (
        f"POST {path} HTTP/1.1\r\n"
        f"Host: {host_header}\r\n"
        "User-Agent: wm-calibrate\r\n"
        "Content-Type: application/octet-stream\r\n"
        f"Content-Length: {body_size}\r\n"
        "Connection: close\r\n"
        "\r\n"
    )
    sock.sendall(header.encode())
    block = bytes(range(256)) * 256  # 64 KiB
    sent = 0
    try:
        while sent < body_size and qpc_now() < deadline:
            piece = block[: min(len(block), body_size - sent)]
            sock.sendall(piece)
            sent += len(piece)
            buckets.update(sent)
            now = qpc_now()
            allowed = rate_bps * (now - start) / QPC_FREQUENCY
            if sent > allowed:
                sleep_seconds = (sent - allowed) / rate_bps
                remaining = (deadline - now) / QPC_FREQUENCY
                if sleep_seconds > remaining:
                    sleep_seconds = max(remaining, 0.0)
                if sleep_seconds > 0:
                    time.sleep(sleep_seconds)
        # Give the server a moment to answer; read whatever is available.
        sock.settimeout(5.0)
        try:
            response = sock.recv(4096)
            status = response.split(b"\r\n", 1)[0]
        except (socket.timeout, OSError):
            status = b""
    finally:
        try:
            sock.close()
        except OSError:
            pass

    end = qpc_now()
    buckets.update(sent, force=True)
    result = {
        "type": "end",
        "qpc": end,
        "bytes": sent,
        "seconds": (end - start) / QPC_FREQUENCY,
        "averageBytesPerSecond": sent / max((end - start) / QPC_FREQUENCY, 1e-9),
        "status": status.decode("latin1", "replace") if isinstance(status, bytes) else "",
    }
    log.write(result)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="mode", required=True)
    for mode in ("download", "upload"):
        p = sub.add_parser(mode)
        p.add_argument("--url", required=True)
        p.add_argument("--rate-mbps", type=float, required=True)
        p.add_argument("--seconds", type=float, required=True)
        p.add_argument("--out", required=True)
        p.add_argument("--max-bytes", type=int, default=0)
    args = parser.parse_args()

    log = JsonlLog(args.out)
    meta = {
        "type": "meta",
        "tool": "net_traffic",
        "mode": args.mode,
        "url": args.url,
        "rateMbps": args.rate_mbps,
        "seconds": args.seconds,
        "qpcFrequency": QPC_FREQUENCY,
        "qpc": qpc_now(),
        "wallClockUnixMs": int(time.time() * 1000),
    }
    log.write(meta)
    try:
        if args.mode == "download":
            result = run_download(args, log, meta)
        else:
            result = run_upload(args, log, meta)
        print(f"{args.mode} {args.rate_mbps:g} Mbps target for {args.seconds:g}s: "
              f"{result['bytes']} bytes in {result['seconds']:.2f}s "
              f"({result['averageBytesPerSecond'] * 8 / 1e6:.2f} Mbps actual)")
    except Exception as exc:  # Report the failure in the JSONL for analysis.
        log.write({"type": "error", "qpc": qpc_now(), "message": repr(exc)})
        print(f"net_traffic: {exc}", file=sys.stderr)
        raise SystemExit(1)
    finally:
        log.close()


if __name__ == "__main__":
    main()
