# Debugging

To debug each individual board and test data transfer over LAN using your PC.

## Serial console

All logs (printk and more) of the Requester or the Responder come over the ST-LINK USB port at **115200** baud, 8 data bits, 1 stop bit, no parity, no flow control. Open the port on the host, not in the dev container (the container has no USB devices).

- **Windows:** PuTTY with *Connection Type* Serial, the board's COM port and the settings above.
- **Linux:** `minicom -D /dev/ttyACM0 -b 115200`, or VS Code's Serial Monitor. Your user needs to be in the `dialout` group (`sudo usermod -aG dialout $USER`, then log out and back in).

Press the black RESET button to see the boot messages again.

## Testing one board with the PC

The PC stands in for the other board. Connect the board and the PC with an Ethernet cable and give the PC's Ethernet port a static IP with netmask `255.255.255.0`:

- To test the **Requester**, the PC is the Responder: `192.168.1.11`
- To test the **Responder**, the PC is the Requester: `192.168.1.10`

On Linux with NetworkManager, a separate connection keeps this apart from your normal setup:

```bash
nmcli con add type ethernet ifname <iface> con-name gbb-test ipv4.method manual ipv4.addresses 192.168.1.10/24 connection.zone trusted
nmcli con up gbb-test
# switch roles:
nmcli con mod gbb-test ipv4.addresses 192.168.1.11/24 && nmcli con up gbb-test
# done:
nmcli con down gbb-test
```

`connection.zone trusted` lets the board's packets through firewalld. That matters for the Responder test: the board answers from an ephemeral port (Annex J.4), not from 17221, so the firewall doesn't see the answer as a reply and would drop it. On Windows, allow Python through the firewall for private networks.

[`tools/gbb_pc.py`](../tools/gbb_pc.py) plays the other board (needs only Python 3). Run it on the host.

### Responder

```bash
python3 tools/gbb_pc.py requester
```

It sends one request per test case and checks the answer: the BME68x chip ID read, a display clear, and requests the Responder has to refuse with `err`=1 (unknown Byte Bus, `read_size` 0 or over 1440, empty Write Request, `ms`=1) or drop (a GBB Response, a non-GBB datagram). Each line shows PASS or FAIL with the response, and the board logs each request and its response. The chip ID case also checks that the payload is `61`. SPI has no acknowledge, so without the BME68x the Responder still answers `err`=0 with whatever MISO floats to, usually `00` or `ff`, and only the payload check catches it: that case FAILs with the byte it got.

### Requester

```bash
python3 tools/gbb_pc.py responder
```

It simulates the BME68x and the display. The Requester logs the measurement once per second (always the same made-up values: `T: 22.50 C, H: 47.47 %, P: 97.91 kPa, G: 250528 Ohm`) and the green LED flickers with each response. The script draws the display in the terminal whenever its content changes; `-v` also prints each request.

Stop the script with Ctrl-C to see the timeout: the Requester logs `no response to request N within 100 ms` and `BME68x not readable, trying again`, and the red LED turns on. Start the script again and the Requester recovers by itself. The simulated sensor starts in its power-on state, so this also tests the recovery after a power loss.

## Wireshark

To see the datagrams themselves, capture on the PC's Ethernet port with the filter `udp && ip.addr == 192.168.1.0/24`. Filtering on `udp.port == 17221` alone misses the responses, which come from an ephemeral port (Zephyr picks one from 32768 up) and go to the Requester's ephemeral port. If nothing shows up at all, remove the filter and look for ARP requests ("Who has 192.168.1.11?") without replies: then the PC's IP isn't set on that port.
