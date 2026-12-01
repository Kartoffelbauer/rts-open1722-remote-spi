#!/usr/bin/env python3
"""
Stands in for one board on the PC, so the other board can be tested alone
(see docs/debugging.md).

  python3 tools/gbb_pc.py requester   PC = Requester (192.168.1.10): sends test
                                      requests to the Responder board, checks the responses
  python3 tools/gbb_pc.py responder   PC = Responder (192.168.1.11): answers every
                                      request from the Requester board

The GBB framing is written out by hand (IEEE 1722-2025 Annex J, 9.2, 9.4.14),
the same layout as the golden datagrams in app/tests/common/src/test_data.c.
"""
import argparse
import os
import socket
import struct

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


def run_responder():
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("0.0.0.0", PORT))
    # Annex J.4: responses come from an ephemeral port, like on the Responder board
    rsp_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    seq = 0
    print(f"Listening on UDP {PORT}, answering reads with 0x61 bytes. Ctrl-C to stop.")
    while True:
        data, src = sock.recvfrom(2048)
        m = parse(data)
        if m is None or m["rsp"]:
            print(f"dropped {len(data)} bytes from {src}")
            continue
        print(f"{src[0]}:{src[1]}  {describe(m)}")
        payload = b"\x61" * m["size"] if m["op"] == 0 else b""
        rsp_sock.sendto(build(m["tn"], m["bus"], m["op"], rsp=1, payload=payload, seq=seq), src)
        seq += 1


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("role", choices=["requester", "responder"], help="the board the PC stands in for")
    parser.add_argument("--ip", default="192.168.1.11", help="Responder board address (requester role)")
    args = parser.parse_args()
    if os.path.exists("/.dockerenv"):
        print("WARNING: running inside a container, which can't reach the board.\n"
              "         Run this on the host instead.\n")
    run_requester(args.ip) if args.role == "requester" else run_responder()
