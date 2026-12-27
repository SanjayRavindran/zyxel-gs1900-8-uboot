#!/usr/bin/env python3
"""Finite-timeout SPI-NOR health check for MX25L12835F on a CH341A programmer.

Checks pin contact and write/erase responsiveness before running `flashrom -w`
(loose CH341A contacts can cause RDSR to return 0xFF and hang flashrom forever).

Requires: pyusb (pip install pyusb) and read/write access to USB 1a86:5512.

Usage:
    sudo python3 scripts/ch341a_spi_health_check.py [--write-test]
"""
import argparse
import sys
import time

try:
    import usb.core
    import usb.util
except ImportError:
    print("ERROR: pyusb not installed. Install with: pip install pyusb", file=sys.stderr)
    sys.exit(2)

CH341_VID = 0x1A86
CH341_PID = 0x5512
EP_OUT = 0x02
EP_IN = 0x82

CMD_UIO_STREAM = 0xAB
CMD_SPI_STREAM = 0xA8
CMD_UIO_STM_OUT = 0x80
CMD_UIO_STM_DIR = 0x40
CMD_UIO_STM_END = 0x20


def bit_rev(b: int) -> int:
    return int(f"{b:08b}"[::-1], 2)


class CH341SPI:
    def __init__(self, timeout_ms: int = 1000):
        self.dev = usb.core.find(idVendor=CH341_VID, idProduct=CH341_PID)
        if self.dev is None:
            raise RuntimeError("CH341A (1a86:5512) not found")
        if self.dev.is_kernel_driver_active(0):
            self.dev.detach_kernel_driver(0)
        self.dev.set_configuration()
        self.timeout_ms = timeout_ms
        # Configure D0(CS0)=out, D3(CLK)=out, D5(MOSI)=out; CS high (idle)
        self.dev.write(EP_OUT, bytes([CMD_UIO_STREAM, CMD_UIO_STM_DIR | 0x29, CMD_UIO_STM_OUT | 0x01, CMD_UIO_STM_END]), self.timeout_ms)

    def _cs(self, low: bool) -> None:
        val = 0x00 if low else 0x01
        self.dev.write(EP_OUT, bytes([CMD_UIO_STREAM, CMD_UIO_STM_OUT | val, CMD_UIO_STM_END]), self.timeout_ms)

    def xfer(self, tx: bytes) -> bytes:
        self._cs(True)
        out = bytearray()
        try:
            for off in range(0, len(tx), 31):
                chunk = bytes(bit_rev(b) for b in tx[off:off + 31])
                self.dev.write(EP_OUT, bytes([CMD_SPI_STREAM]) + chunk, self.timeout_ms)
                rx = self.dev.read(EP_IN, len(chunk), self.timeout_ms)
                out.extend(bit_rev(b) for b in rx)
        finally:
            self._cs(False)
        return bytes(out)

    def rdid(self) -> bytes:
        return self.xfer(b"\x9f\x00\x00\x00")[1:]

    def rdsr(self) -> int:
        return self.xfer(b"\x05\x00")[1]

    def wren(self) -> None:
        self.xfer(b"\x06")

    def wait_wip(self, max_ms: int = 500) -> float:
        t0 = time.monotonic()
        while (time.monotonic() - t0) * 1000 < max_ms:
            sr = self.rdsr()
            if sr == 0xFF:
                raise RuntimeError("RDSR returned 0xFF — loose pin contact or floating MISO!")
            if (sr & 0x01) == 0:
                return (time.monotonic() - t0) * 1000
            time.sleep(0.002)
        raise TimeoutError(f"WIP stuck high after {max_ms} ms (SR=0x{self.rdsr():02x})")

    def read(self, addr: int, length: int) -> bytes:
        cmd = bytes([0x03, (addr >> 16) & 0xFF, (addr >> 8) & 0xFF, addr & 0xFF])
        return self.xfer(cmd + b"\x00" * length)[4:]

    def sector_erase_4k(self, addr: int) -> float:
        self.wren()
        self.xfer(bytes([0x20, (addr >> 16) & 0xFF, (addr >> 8) & 0xFF, addr & 0xFF]))
        return self.wait_wip(max_ms=1000)

    def page_program(self, addr: int, data: bytes) -> float:
        assert 1 <= len(data) <= 256
        self.wren()
        cmd = bytes([0x02, (addr >> 16) & 0xFF, (addr >> 8) & 0xFF, addr & 0xFF]) + data
        self.xfer(cmd)
        return self.wait_wip(max_ms=50)


def main() -> None:
    parser = argparse.ArgumentParser(description="Finite-timeout MX25L12835F CH341A health check")
    parser.add_argument("--write-test", action="store_true",
                        help="Destructively test 4 KiB erase + page program at 0xFF0000 (end of flash)")
    args = parser.parse_args()

    spi = CH341SPI()
    jedec = spi.rdid()
    print(f"RDID: {jedec.hex(' ')}")
    if jedec != b"\xc2\x20\x18":
        print("WARN: Expected Macronix MX25L12835F (c2 20 18). Check clip/pin seating!", file=sys.stderr)
        if jedec in (b"\x00\x00\x00", b"\xff\xff\xff"):
            sys.exit(1)

    sr = spi.rdsr()
    print(f"RDSR: 0x{sr:02x}")
    if sr == 0xFF:
        print("FAIL: RDSR=0xFF (loose pin contact)", file=sys.stderr)
        sys.exit(1)

    spi.wren()
    sr_wren = spi.rdsr()
    print(f"WREN -> RDSR: 0x{sr_wren:02x} (WEL={bool(sr_wren & 0x02)})")
    if not (sr_wren & 0x02):
        print("FAIL: WEL bit did not latch — check WP# / pin contact", file=sys.stderr)
        sys.exit(1)

    if args.write_test:
        test_addr = 0xFF0000
        pattern = bytes((i * 37 + 0xA5) & 0xFF for i in range(16))
        t_se = spi.sector_erase_4k(test_addr)
        erased = spi.read(test_addr, 16)
        all_ff = erased == b"\xff" * 16
        print(f"SE @0x{test_addr:06x}: {t_se:.1f} ms all_ff={all_ff}")
        if not all_ff:
            sys.exit(1)
        t_pp = spi.page_program(test_addr, pattern)
        got = spi.read(test_addr, 16)
        print(f"PP @0x{test_addr:06x}: {t_pp:.1f} ms match={got == pattern}")
        if got != pattern:
            sys.exit(1)
        spi.sector_erase_4k(test_addr)
        print("CLEANUP SE: OK")

    print("HEALTH CHECK: PASS — safe to run flashrom -p ch341a_spi -w gs1900-8_a1_full_16m_v3_recovery.bin")


if __name__ == "__main__":
    main()
