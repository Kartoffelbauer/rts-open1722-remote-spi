# RTS Open1722 Remote SPI

Control an SPI display and a BME68x sensor remotely using IEEE 1722 Generic Byte Bus (GBB) messages. One Nucleo board sends SPI transactions over Ethernet, a second Nucleo receives them and executes them on its own SPI pins.

**Demo:** the Requester periodically reads the remote BME68x and shows the values on the remote SHARP Memory Display; its button cycles through the display pages.

## Overview

```mermaid
flowchart LR
    A["A: <b>NUCLEO-F439ZI</b><br/><i>Requester</i><br/>Builds GBB requests"]
    B["B: <b>NUCLEO-F439ZI</b><br/><i>Responder</i><br/>GBB request → SPI transfer"]
    O["SHARP Memory Display<br/><i>Peripheral</i>"]
    S["BME68x<br/><i>Peripheral</i>"]

    A -- "GBB over UDP<br/>Ethernet cable" --> B
    B -. "GBB response" .-> A
    B -- "SPI wires" --> O
    B -- "SPI wires" --> S
```

- **Network link:** Requester ↔ Responder over Ethernet (static IPs, IEEE 1722 over UDP, Annex J)
- **SPI link:** Responder ↔ display / BME68x over plain wires (no network)

See [Architecture](docs/architecture.md) for details.

## Tech Stack

- [Zephyr RTOS](https://zephyrproject.org/) on both boards
- [Open1722](https://github.com/COVESA/Open1722) for GBB message handling
- 2× NUCLEO-F439ZI, Adafruit SHARP Memory Display 1.3" (LS013B7DH05), BME68x (BME680/BME688)

## Quick Start

Full instructions: [Getting Started](docs/getting-started.md).

### 1. On the host: start OpenOCD and leave it running

Windows (PowerShell):
```powershell
openocd -f board/st_nucleo_f4.cfg -c "bindto 0.0.0.0" -c "reset_config srst_only srst_nogate connect_assert_srst"
```

Linux: start the Docker daemon first, so the `docker0` bridge (`172.17.0.1`) exists:
```bash
sudo systemctl start docker    # or, to also start it at every boot: sudo systemctl enable --now docker
chcon -R -t container_file_t . # once, from the repo folder, only with SELinux (Fedora/RHEL); undo: restorecon -R -v .
openocd -f board/st_nucleo_f4.cfg -c "bindto 172.17.0.1" -c "reset_config srst_only srst_nogate connect_assert_srst"
```

### 2. In the dev container, from the workspace folder (e.g. /workspaces/RTS):
#### Get Open1722

```bash
git submodule update --init   # after cloning and after each pull that moves lib/open1722
```

#### Build and Flash
Requester
```bash
west build -p always -b nucleo_f439zi app -d build/requester -- -DROLE=requester
west flash -d build/requester
```

Responder
```bash
west build -p always -b nucleo_f439zi app -d build/responder -- -DROLE=responder
west flash -d build/responder
```

## Documentation

| Document | Description |
|---|---|
| [Getting Started](docs/getting-started.md) | From plugging in the board to flashing the app |
| [Architecture](docs/architecture.md) | System design, links and demo flow |
| [Hardware](docs/hardware.md) | Required hardware list |
| [Project Plan](docs/project-plan.md) | Tasks, dependencies and milestones |
| [Troubleshooting](docs/troubleshooting.md) | Toolchain checks and common errors |
| [Debugging](docs/debugging.md) | Serial logs and network traffic with one board and a PC |
| [Open1722 Notes](docs/open1722-notes.md) | GBB support, fixed bugs, spec field summary |
| [Design Review](docs/design-review.md) | Design decisions checked against spec, goal and hardware |
| [Decisions](docs/adr/) | Architecture decision records |
| [Project Report](docs/report/) | LaTeX source of the final project report and how to build it |
| [Glossary](GLOSSARY.md) | Project terminology |

## Project Status

See the [Project Plan](docs/project-plan.md).