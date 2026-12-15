# Project Plan

| # | Task | Status |
|---|---|---|
| 1 | **Setup:** set up repo, Zephyr on both boards, read GBB spec (§9.4.14, Annex O, Annex J) | ✅ |
| 1a | **Build structure:** add Open1722 as submodule, split app into `common/` + `requester/` + `responder/` with role `.conf` files and overlays, replace the old I2C overlay with SPI1 | ✅ |
| 2 | **Local test on Board B:** read the BME68x, then show text on the SHARP display, all without network | ✅ |
| 3 | **Network test:** Ethernet + static IPs, UDP echo A ↔ B | ✅ |
| 4a | **Core tests:** ztest suite on `native_sim` for the GBB framing and parsing API in `common/gbb.h` (Write/Read Request build, Response parse, `transaction_num` matching, malformed datagrams) | ✅ |
| 4 | **GBB message:** implement `common/gbb.c` against the 4a tests, Board A sends a GBB Write Request built with it, Board B parses it and logs the bytes | ✅ |
| 5 | **Responder:** Byte Bus table (`byte_bus_id` → `spi_config` incl. CS polarity and bit order), run the SPI transfer, send GBB Response from an ephemeral port, `err`=1 on failure | ✅ |
| 6 | **Milestone 1:** GBB SPI Controller on Board A, Zephyr's `bme680` driver reads the BME68x chip ID (`0x61`) remotely | ✅ |
| 7 | **Milestone 2:** Board A polls the BME68x every second through Zephyr's sensor API and shows it on the remote display (`ls0xx` and the character framebuffer, blocks of at most 71 lines), button cycles Display Pages, status LEDs, Link Stats page | 🟡 |
| 8 | **Finalisation:** docs, demo, cleanup | ⬜ |
| 9 | **Upstream PR:** fix `Avtp_Gbb_GetPayloadLength()` in Open1722 (see [Open1722 Notes](open1722-notes.md)) | ✅ |

✅ done · 🟡 in progress · ⬜ not started

## Dependencies

- Tasks 2 and 3 need only setup (1) and the build structure (1a), so they can run in parallel.
- The core tests (4a) run on `native_sim` and need no hardware, so they only need the build structure (1a).
- Task 4 needs the network (3) and the core tests (4a).
- Task 5 needs both the local SPI test (2) and the GBB message (4).
- Tasks 6 to 8 each build on the step before.
- The upstream PR (9) doesn't depend on anything else and can be done whenever there's time.

```mermaid
flowchart LR
    T1["1 Setup"] --> T1a["1a Build structure"]
    T1a --> T2["2 Local SPI test"]
    T1a --> T3["3 Network test"]
    T1a --> T4a["4a Core tests"]
    T3 --> T4["4 GBB message"]
    T4a --> T4
    T2 --> T5["5 Responder"]
    T4 --> T5
    T5 --> T6["6 Milestone 1"]
    T6 --> T7["7 Milestone 2"]
    T7 --> T8["8 Finalisation"]
    T9["9 Upstream PR"]
```

## Progress Notes

- **Hardware change:** the project now uses an Adafruit SHARP Memory Display 1.3" (LS013B7DH05) and a BME68x instead of the SSD1306 OLED and the BME280.
- **Task 2:** standalone examples in [`examples/`](../examples) cover SPI on Board B without network: [`hello_world`](../examples/hello_world) (text on the display), [`air_quality`](../examples/air_quality) (sensor values on the display, two CS lines on SPI1) and [`cookie_clicker`](../examples/cookie_clicker) (demo). They use Zephyr's `ls0xx` and `bme680` drivers.
- **Task 3:** the Requester pings the Responder once per second over UDP and logs the round-trip time; the Responder echoes. LEDs show link OK / error. Testing with one board and a PC is in [Debugging](debugging.md).
- **Task 4:** tested with one board and a PC in both roles, see [Debugging](debugging.md).
- **Task 5:** the Responder runs each request on its Byte Bus and answers it. The Requester reads the BME68x chip ID once per second as a test, matches the response and drives the LEDs. [`tools/gbb_pc.py`](../tools/gbb_pc.py) stands in for either board on a PC.
- **Tasks 6 and 7:** the Requester reads the BME68x every second through Zephyr's `bme680` driver and shows temperature, humidity, pressure and gas resistance on the remote display. Tested on `native_sim` against the simulated Peripherals in [`tools/gbb_pc.py`](../tools/gbb_pc.py), not on the boards yet. Still open: Display Pages with the button, and the Link Stats page.
- **Task 9:** PR to COVESA/Open1722 is merged.

## Related

- [Architecture](architecture.md)
- [Hardware](hardware.md)
- [Open1722 Notes](open1722-notes.md)
