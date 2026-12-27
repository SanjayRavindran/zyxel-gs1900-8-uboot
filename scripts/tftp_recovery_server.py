#!/usr/bin/env python3
"""Read-only RFC 1350 + RFC 2347/2348/2349 (blksize/tsize) TFTP server for GS1900-8 recovery.

Usage:
    sudo python3 scripts/tftp_recovery_server.py /path/to/recovery_dir [--bind 0.0.0.0] [--port 69]

Recommended filenames/symlinks inside recovery_dir:
    gs1900-8-recovery.bin   -> openwrt-25.12.7-realtek-rtl838x-zyxel_gs1900-8-a1-initramfs-kernel.bin
    gs1900-8-sysupgrade.bin -> openwrt-25.12.7-realtek-rtl838x-zyxel_gs1900-8-a1-squashfs-sysupgrade.bin
    gs1900-8-uboot.bin      -> u-boot-gs1900-8-v3-rom.bin
"""
import argparse
import os
import socket
import struct
import threading
import time

OP_RRQ = 1
OP_DATA = 3
OP_ACK = 4
OP_ERROR = 5
OP_OACK = 6


def log(msg: str) -> None:
    print(f"[{time.strftime('%H:%M:%S')}] {msg}", flush=True)


def send_err(sock: socket.socket, addr, code: int, msg: str) -> None:
    pkt = struct.pack("!HH", OP_ERROR, code) + msg.encode("ascii", "replace") + b"\x00"
    sock.sendto(pkt, addr)


def recv_ack(sock: socket.socket, expected_blk: int, timeout: float = 2.0) -> bool:
    sock.settimeout(timeout)
    while True:
        pkt, _ = sock.recvfrom(2048)
        if len(pkt) >= 4:
            op, blk = struct.unpack("!HH", pkt[:4])
            if op == OP_ACK and blk == expected_blk:
                return True
            if op == OP_ERROR:
                return False


def handle_rrq(root: str, client_addr, filename: str, opts: dict) -> None:
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("0.0.0.0", 0))
    try:
        rel = filename.lstrip("/")
        root_real = os.path.realpath(root)
        path = os.path.realpath(os.path.join(root_real, rel))
        if not path.startswith(root_real + os.sep) or not os.path.isfile(path):
            log(f"RRQ 404 {client_addr} -> {filename}")
            send_err(sock, client_addr, 1, "File not found")
            return

        file_size = os.path.getsize(path)
        blksize = 512
        oack = {}
        if "blksize" in opts:
            try:
                blksize = max(8, min(1468, int(opts["blksize"])))
                oack["blksize"] = str(blksize)
            except ValueError:
                pass
        if "tsize" in opts:
            oack["tsize"] = str(file_size)

        log(f"START {client_addr} file={rel} size={file_size} blksize={blksize}")

        if oack:
            payload = struct.pack("!H", OP_OACK)
            for k, v in oack.items():
                payload += k.encode("ascii") + b"\x00" + v.encode("ascii") + b"\x00"
            acked = False
            for _ in range(5):
                sock.sendto(payload, client_addr)
                try:
                    if recv_ack(sock, 0):
                        acked = True
                        break
                    return
                except socket.timeout:
                    continue
            if not acked:
                log(f"OACK TIMEOUT {client_addr} file={rel}")
                return

        t0 = time.monotonic()
        sent = 0
        blk = 1
        with open(path, "rb") as f:
            while True:
                data = f.read(blksize)
                pkt = struct.pack("!HH", OP_DATA, blk & 0xFFFF) + data
                acked = False
                for _ in range(6):
                    sock.sendto(pkt, client_addr)
                    try:
                        if recv_ack(sock, blk & 0xFFFF):
                            acked = True
                            break
                        return
                    except socket.timeout:
                        continue
                if not acked:
                    log(f"TIMEOUT {client_addr} file={rel} blk={blk} sent={sent}")
                    return
                sent += len(data)
                blk += 1
                if len(data) < blksize:
                    break

        dt = max(time.monotonic() - t0, 1e-3)
        log(f"DONE {client_addr} file={rel} {sent}B {dt:.3f}s {sent / dt / 1024:.1f}KiB/s")
    except Exception as exc:
        log(f"ERROR {client_addr} {filename}: {exc}")
    finally:
        sock.close()


def main() -> None:
    parser = argparse.ArgumentParser(description="Read-only TFTP recovery server for GS1900-8")
    parser.add_argument("root", help="Directory containing recovery images")
    parser.add_argument("--bind", default="0.0.0.0", help="Bind IP (default: 0.0.0.0)")
    parser.add_argument("--port", type=int, default=69, help="UDP port (default: 69)")
    args = parser.parse_args()

    srv = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    srv.bind((args.bind, args.port))
    log(f"Listening read-only on {args.bind}:{args.port} root={os.path.realpath(args.root)}")
    while True:
        pkt, addr = srv.recvfrom(2048)
        if len(pkt) < 4:
            continue
        op = struct.unpack("!H", pkt[:2])[0]
        if op != OP_RRQ:
            send_err(srv, addr, 2, "Read-only server")
            continue
        parts = pkt[2:].split(b"\x00")
        if len(parts) < 2:
            continue
        filename = parts[0].decode("ascii", "replace")
        mode = parts[1].decode("ascii", "replace").lower()
        if mode != "octet":
            send_err(srv, addr, 4, "Only octet mode supported")
            continue
        opts = {}
        i = 2
        while i + 1 < len(parts) and parts[i]:
            opts[parts[i].decode("ascii", "replace").lower()] = parts[i + 1].decode("ascii", "replace")
            i += 2
        threading.Thread(target=handle_rrq, args=(args.root, addr, filename, opts), daemon=True).start()


if __name__ == "__main__":
    main()
