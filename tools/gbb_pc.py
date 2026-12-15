#!/usr/bin/env python3
"""
Stands in for one board on the PC, so the other board can be tested alone
(see docs/debugging.md).

  python3 tools/gbb_pc.py requester   PC = Requester (192.168.1.10): sends test
                                      requests to the Responder board, checks the responses
  python3 tools/gbb_pc.py responder   PC = Responder (192.168.1.11): answers the
                                      Requester board with a simulated BME68x and
                                      draws the simulated display in the terminal

The GBB framing is written out by hand (IEEE 1722-2025 Annex J, 9.2, 9.4.14),
the same layout as the golden datagrams in app/tests/common/src/test_data.c.
"""
import argparse
import os
import socket
import struct
import time

PORT = 17221
STREAM_ID = 0x0000000000000001  # The PC has no fixed MAC, any stream_id will do


def build(tn, bus, op, rsp=0, err=0, ms=0, size=0, payload=b"", seq=0):
    """One datagram: Annex J (4) | NTSCF v0 (12) | GBB (16) | payload | pad."""
    pad = -len(payload) % 4
    gbb_len = 16 + len(payload) + pad
    return (
        struct.pack(">I", seq)
        + struct.pack(">BBBBQ", 0x82, gbb_len >> 8, gbb_len & 0xFF, seq & 0xFF, STREAM_ID)
        + struct.pack(">HH", 0x0D << 9 | gbb_len // 4, pad << 14 | bus)
        + bytes(8)  # message_timestamp (mtv=0)
        + struct.pack(">BBH", 0, tn, op << 15 | rsp << 14 | err << 13 | ms << 12 | size)
        + payload
        + bytes(pad)
    )


def parse(d):
    """Returns the GBB fields as a dict, or None if d isn't one GBB message."""
    if len(d) < 32 or d[4] != 0x82 or (d[5] & 0x07) << 8 | d[6] != len(d) - 16:
        return None
    word0, word1 = struct.unpack(">HH", d[16:20])
    _, tn, word3 = struct.unpack(">BBH", d[28:32])
    pad = word1 >> 14
    return {
        "tn": tn,
        "bus": word1 & 0x7FF,
        "op": word3 >> 15,
        "rsp": word3 >> 14 & 1,
        "err": word3 >> 13 & 1,
        "ms": word3 >> 12 & 1,
        "size": word3 & 0xFFF,
        "payload": d[32 : len(d) - pad],
    }


def describe(m):
    kind = ("Write" if m["op"] else "Read") + (" Response" if m["rsp"] else " Request")
    return (f"{kind} {m['tn']}: Byte Bus {m['bus']}, err={m['err']}, size/segment {m['size']}, "
            f"payload [{m['payload'].hex(' ')}]")


# (name, datagram, expected: "ok" = response with err=0, "err" = err=1, "none" = no response,
#  payload the response must carry, or None to skip the check)
# SPI has no acknowledge: with nothing on the bus the read still succeeds (err=0) and
# returns whatever MISO floats to, so only the payload shows the Peripheral answered.
CASES = [
    ("BME68x chip ID read (expect 61)", build(1, 1, 0, size=1, payload=b"\xd0"), "ok", b"\x61"),
    ("Display clear (screen goes white)", build(2, 2, 1, payload=b"\x04\x00"), "ok", b""),
    ("Unknown Byte Bus 5", build(3, 5, 1, payload=b"\x00"), "err", None),
    ("Read Request with read_size 0", build(4, 1, 0, size=0, payload=b"\xd0"), "err", None),
    ("Read Request over 1440 bytes", build(5, 1, 0, size=1441, payload=b"\xd0"), "err", None),
    ("Empty Write Request", build(6, 2, 1), "err", None),
    ("Segmented request (ms=1)", build(7, 2, 1, ms=1, payload=b"\x00"), "err", None),
    ("GBB Response (dropped)", build(8, 1, 0, rsp=1, payload=b"\x61"), "none", None),
    ("Not GBB at all (dropped)", b"\xde\xad\xbe\xef", "none", None),
]


def run_requester(ip):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(0.5)
    passed = 0
    for name, datagram, expected, want_payload in CASES:
        sock.sendto(datagram, (ip, PORT))
        try:
            data, src = sock.recvfrom(2048)
            m = parse(data)
            got = "bad" if m is None else ("err" if m["err"] else "ok")
            detail = f"from port {src[1]}: " + (describe(m) if m else data.hex(" "))
        except socket.timeout:
            m, got, detail = None, "none", "no response"
        ok = got == expected
        if ok and want_payload is not None and m["payload"] != want_payload:
            ok = False
            got += f" with payload [{m['payload'].hex(' ')}] instead of [{want_payload.hex(' ')}]"
        passed += ok
        print(f"{'PASS' if ok else 'FAIL'}  {name}: expected {expected}, got {got}\n      {detail}")
    print(f"\n{passed}/{len(CASES)} passed")


class Bme68x:
    """The registers Zephyr's bme680 driver uses, with made-up but plausible values."""

    MEASURE_S = 0.2

    def __init__(self):
        # Power-on state: memory page 0, no measurement. One array for both pages:
        # page 0 reaches 0x80-0xFF, page 1 reaches 0x00-0x7F.
        self.regs = bytearray(256)
        self.data_ready_at = None
        self.regs[0xD0] = 0x61  # chip ID
        # Calibration data, as in the driver's bme680_read_compensation()
        self.regs[0x8A:0xA1] = struct.pack(
            "<hbxHhbxhhbbxxhhB", 26469, 3, 36381, -10371, 88, 6979, -57, 39, 30, -2037, -2433, 30)
        self.regs[0xE1:0xEF] = bytes([1026 >> 4, (1026 & 0xF) << 4 | 754 & 0xF, 754 >> 4]) + \
            struct.pack("<bbbBbHhbb", 0, 45, 20, 120, -100, 26041, -10610, -30, 18)
        self.regs[0x00:0x05] = bytes([44, 0, 0x10, 0, 0])
        # Raw measurement: pressure and temperature (20 bits), humidity, gas (10 bits, range 5)
        self.regs[0x1F:0x22] = (365000 << 4).to_bytes(3, "big")
        self.regs[0x22:0x25] = (487960 << 4).to_bytes(3, "big")
        self.regs[0x25:0x27] = (21200).to_bytes(2, "big")
        self.regs[0x2A:0x2C] = (500 << 6 | 0x30 | 5).to_bytes(2, "big")

    def address(self, reg):
        """Full address of a 7-bit SPI register. The status register (page bit) is on both pages."""
        return reg if reg == 0x73 or self.regs[0x73] & 0x10 else reg | 0x80

    def transfer(self, tx, read_len):
        if read_len:
            start = self.address(tx[0] & 0x7F)
            ready = self.data_ready_at is not None and time.monotonic() >= self.data_ready_at
            self.regs[0x1D] = 0x80 if ready else 0
            return bytes(self.regs[start : start + read_len])
        for reg, value in zip(tx[0::2], tx[1::2]):
            address = self.address(reg)
            self.regs[address] = value
            if address == 0x74 and value & 0x03 == 1:  # forced mode starts a measurement
                self.data_ready_at = time.monotonic() + self.MEASURE_S
        return b""


class SharpDisplay:
    """LS013B7DH05: keeps the pixels and draws a changed frame with braille characters."""

    WIDTH, HEIGHT = 144, 168

    def __init__(self):
        self.lines = [bytes(self.WIDTH // 8)] * self.HEIGHT
        self.shown = None

    def transfer(self, tx, read_len):
        line_len = self.WIDTH // 8 + 2  # line number, pixels, dummy byte
        if tx[0] & 0x04:
            self.lines = [b"\xff" * (self.WIDTH // 8)] * self.HEIGHT
        elif tx[0] & 0x01:
            for i in range(1, len(tx) - 1, line_len):
                self.lines[tx[i] - 1] = tx[i + 1 : i + line_len - 1]
                if tx[i] == self.HEIGHT and self.lines != self.shown:
                    self.shown = list(self.lines)
                    self.draw()
        return bytes(read_len)

    def draw(self):
        # Dot numbers of a braille character: 2 columns, 4 rows
        dots = [(0, 0), (0, 1), (0, 2), (1, 0), (1, 1), (1, 2), (0, 3), (1, 3)]
        for y in range(0, self.HEIGHT, 4):
            print("".join(
                chr(0x2800 + sum(
                    (self.lines[y + dy][(x + dx) // 8] >> (x + dx) % 8 & 1) << n
                    for n, (dx, dy) in enumerate(dots)))
                for x in range(0, self.WIDTH, 2)))


def run_responder(verbose):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("0.0.0.0", PORT))
    # Annex J.4: responses come from an ephemeral port, like on the Responder board
    rsp_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    peripherals = {1: Bme68x(), 2: SharpDisplay()}
    seq = 0
    print(f"Listening on UDP {PORT} with a simulated BME68x and display. Ctrl-C to stop.")
    while True:
        data, src = sock.recvfrom(2048)
        m = parse(data)
        if m is None or m["rsp"]:
            print(f"dropped {len(data)} bytes from {src}")
            continue
        if verbose:
            print(f"{src[0]}:{src[1]}  {describe(m)}")
        peripheral = peripherals.get(m["bus"])
        payload = b""
        if peripheral and m["payload"]:
            payload = peripheral.transfer(m["payload"], 0 if m["op"] else m["size"])
        err = 0 if peripheral and m["payload"] else 1
        rsp_sock.sendto(
            build(m["tn"], m["bus"], m["op"], rsp=1, err=err, payload=payload, seq=seq), src)
        seq += 1


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("role", choices=["requester", "responder"], help="the board the PC stands in for")
    parser.add_argument("--ip", default="192.168.1.11", help="Responder board address (requester role)")
    parser.add_argument("-v", "--verbose", action="store_true", help="print each request (responder role)")
    args = parser.parse_args()
    if os.path.exists("/.dockerenv"):
        print("WARNING: running inside a container, which can't reach the board.\n"
              "         Run this on the host instead.\n")
    run_requester(args.ip) if args.role == "requester" else run_responder(args.verbose)
