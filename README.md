# Bus Simulator

A MIL-STD-1553 & ARINC 429 avionics data bus simulator with fault injection and a real-time SFML-based bus monitor. All nodes communicate over a shared UDP broadcast channel, simulating a physical bus in software.

## Overview

The simulator consists of four independent processes:

| Process | Role |
|---|---|
| `rt_app` | **Remote Terminal (RT)** — responds to BC commands, injects configurable faults, announces itself on the bus |
| `bc_app` | **Bus Controller (BC)** — auto-discovers RTs from their announcements and polls them in a round-robin |
| `a429_tx_app` | **ARINC 429 Transmitter** — periodically broadcasts labeled data words |
| `monitor_app` | **Bus Monitor** — a passive SFML window that displays live bus traffic and logs errors |

None of these processes know about each other's existence in advance (except a minimal RT→BC discovery handshake described below) — they all just send and receive UDP broadcast packets on the same port, tagged with a `"protocol"`/`"type"` field so each listener knows how to interpret them.

## Protocol layers

- **`DataLinkLayer.h`** — encodes/decodes MIL-STD-1553 COMMAND/STATUS/DATA words, including the real 16-bit bit layout (RT address, T/R bit, subaddress, word count, busy/error bits).
- **`Arinc429Layer.h`** — encodes/decodes a genuine 32-bit ARINC 429 word: 8-bit Label (with the real label bit-reversal quirk), 2-bit SDI, 19-bit two's-complement Data, 2-bit SSM, and a real odd-parity bit computed (and independently re-verified on receive) from the raw word — not a "trust me" flag.

## Key features

- **Configurable fault injection** on the RT side: dropped responses, corrupted payloads (with parity-error flagging), corrupted packet framing that genuinely breaks JSON parsing, and a status-word error bit — each an independent probability per transfer, and the BC itself surfaces a DATA parity error rather than silently trusting corrupted data.
- **Configurable fault injection** on the ARINC 429 side: SSM faults (`NO_COMPUTED_DATA` / `FUNCTIONAL_TEST` / `FAILURE_WARNING`) and genuine bit-level parity corruption.
- **Multi-word transfers**: an RT can offer 1–32 words per subaddress; the actual count is chosen randomly per announcement within a configured range, and the BC requests exactly what was last announced.
- **Live RT discovery**: RTs broadcast a periodic `RT_ANNOUNCE` message (address, subaddress, word count); the BC builds its polling list from these announcements — no static target list or config file needed on the BC side.
- **BC-side timeout detection**: the BC tracks per-RT response times itself and only warns about a target that has *previously* responded and then gone silent (so it never spams warnings for addresses that never existed).
- **Bus Monitor**: shows a live LED + STATUS line (READY / BUSY / ERROR) per RT and per ARINC 429 Tx. An error latches the LED red for a few seconds instead of being instantly overwritten by the next clean packet, so transient faults are actually visible.
- **Persistent error log**: `monitor_app` writes every error condition (parity mismatch, SSM fault, status error bit, RT/A429 timeout, malformed packet) with a timestamp to `bus_errors.log`, in addition to the live color-coded on-screen log.

## Scope — what this is not

This is a **message/behavior-level protocol simulator over UDP+JSON**, not a physical-layer emulator. Deliberately not modeled:

- Real electrical signaling (Manchester II for 1553, bipolar RZ for ARINC 429), differential voltage levels, or actual bus speeds (1 Mbps / 12.5–100 kbps).
- Bit-level transmission timing: sync patterns, inter-word gaps, microsecond-scale response times.
- Bus A/B redundancy, transformer coupling, or any other physical-layer fault mode.
- MIL-STD-1553 transfer types beyond BC→RT (no RT→RT, no Mode Codes, no Broadcast on RT address 31).
- ARINC 429 per-label engineering scaling (BNR/BCD resolution, units) — data is just a plain integer within a configured range.
- A transaction/sequence ID correlating a specific command to its response (the BC matches purely on "did *any* response arrive from this RT after I sent," which is adequate for this project's simple sequential polling but wouldn't hold up in a system with concurrent/overlapping transfers).

These are known, intentional simplifications for an educational simulation — not oversights, unless noted otherwise in code comments.

## Building

Requires Windows, Visual Studio (MSVC toolset), and CMake ≥ 3.14. SFML and nlohmann-json are fetched automatically via CMake `FetchContent` — no manual dependency setup needed.

```
cmake -B build
cmake --build build --config Debug
```

The four executables are produced under `build/Debug/`.

> If your machine has `vcpkg integrate install` active globally, see `Directory.Build.props` — it explicitly disables vcpkg for this project so `monitor_app` always links its own static, self-contained FreeType instead of accidentally picking up a system DLL.

## Running

Run all four executables from `build/Debug/` (or copy the `*.json` config files there). Any start order works — for example:

```
monitor_app.exe
bc_app.exe
rt_app.exe rt_config.json
rt_app.exe rt_config12.json
a429_tx_app.exe a429_altitude.json
a429_tx_app.exe a429_temperature.json
```

`monitor_app` opens a window showing live LEDs per RT/Tx and a scrolling color-coded log (green = normal, yellow = SSM fault/busy, red = error/timeout/parity mismatch). Press Ctrl+C in any console app for a graceful shutdown.

> `bc_app` and `monitor_app` bind to a fixed `127.0.0.1:8080` (single-machine operation only, no config file). `rt_app` and `a429_tx_app` read `bus_ip`/`bus_port` from their config file, but in practice this is also kept at `127.0.0.1` — binding any of these to `0.0.0.0` for multi-machine setups is not currently supported reliably (a Windows routing quirk can send broadcasts out the wrong network interface; see `git log` for the investigation).

## Configuration reference

**RT config** (`rt_config*.json`):

| Field | Meaning |
|---|---|
| `device_info.rt_address` | This RT's 1553 address |
| `network_config.bus_ip` / `bus_port` | Local interface / UDP port to bind |
| `simulation_parameters.response_delay_ms` | Delay before responding to a command |
| `simulation_parameters.drop_rate_percent` | % chance of not responding at all |
| `simulation_parameters.payload_error_rate_percent` | % chance a data word gets bit-flipped |
| `simulation_parameters.format_error_rate_percent` | % chance a packet's JSON gets corrupted (unparseable) |
| `simulation_parameters.status_error_rate_percent` | % chance the status word's error bit is set |
| `simulation_parameters.word_count_min` / `word_count_max` | Range for the random per-transfer word count (1–32) |
| `simulation_parameters.active_subaddresses` | Subaddresses this RT responds to |

**ARINC 429 Tx config** (`a429_*.json`):

| Field | Meaning |
|---|---|
| `device_info.tx_id` | Simulation-level transmitter identifier (not part of the real 32-bit word) |
| `device_info.sdi` | 2-bit Source/Destination Identifier |
| `network_config.transmit_interval_ms` | Broadcast interval |
| `simulation_parameters.ssm_fault_rate_percent` | % chance of a non-normal SSM |
| `simulation_parameters.parity_error_rate_percent` | % chance of a corrupted parity bit |
| `arinc429_words[].label_octal` | Label, written the way it's conventionally documented (octal digits) |
| `arinc429_words[].min_value` / `max_value` | Range for the randomly generated data value |

## Requirements

See [`REQUIREMENTS.md`](REQUIREMENTS.md) for the full specification — numbered, individually testable requirements (`RT-*`, `BC-*`, `A429TX-*`, `MON-*`, `TRANSPORT-*`, `CFG-*`, `NFR-*`) with a traceability table back to source files.

## Project layout

```
include/UdpBus.h, src/UdpBus.cpp   UDP broadcast transport (shared by all four apps)
src/DataLinkLayer.h                MIL-STD-1553 word encode/decode
src/Arinc429Layer.h                ARINC 429 word encode/decode
src/a429_tx_app.cpp                ARINC 429 transmitter
src/rt_main.cpp                    Remote Terminal
src/bc_main.cpp                    Bus Controller
src/monitor_main.cpp               SFML bus monitor / error logger
```
