# Desk lamp — Zigbee conversion research

Started 2026-11-29. Goal: make two cheap battery desk lamps controllable over Zigbee (Home Assistant, ZHA) while keeping battery operation and a "slap it to toggle" control.

This file is the project log. Each claim says whether it was tested, read from a photo, read from documentation, or inferred. It lives in `xiao_battery_lamp/` of the h2-zigbee repository, on branch `feature/xiao-battery-lamp` (checked out as the worktree `<project>/h2-zigbee-lamp`, branched from `feature/ha-panel` on 2026-12-22), next to the lamp's photos (`pics/`) and tools (`tools/`); firmware sources will go here too. Factory dumps are outside the repository in `<project>/dumps/lamp_*`. The project started in `/home/serg/build/desk-lamp`, which still holds the original photos; everything was copied here on 2026-12-22.

The Aqara H2 log referred to below is `../../RESEARCH.md` (`/home/serg/build/aqara-h2-replacement-face/RESEARCH.md`).

## Summary

- The lamp is a two-channel light (amber and cool white), not RGB. All logic was in one unmarked 8-pin chip on the LED board; the base is only a charger and a power switch.
- The unmarked chip is replaced by a Seeed XIAO MG24 Sense (Silicon Labs EFR32MG24B220, the same chip family as the Aqara H2 plates), mounted in the lamp head and driving the two existing transistors directly.
- Firmware will be a Zigbee **sleepy end device** built as a third project in this repository beside `h2_dimmer` and `h2_switch`, on the same SDK and tooling. A cleaner split into a shared core is planned for later.
- **2026-12-22:** flashing and debugging through the XIAO's onboard USB probe work with the H2 project's OpenOCD setup. A verified factory dump is saved and has been written back twice.

How sure each part is:

| Claim | Basis |
|---|---|
| Two LED channels, amber and cool white | Photos of the lamp lit, and the `W`/`Y` silkscreen. |
| The 8-pin chip was a one-time-programmable microcontroller | Inferred from the blank package and the circuit. Not identified. |
| `R2`/`R3` are empty gate pull-down positions; the old chip drove the gates directly | Read from a backlit photo; the user traced the `R2` ground pad to `L-` by eye. Not measured with a meter as far as I know. |
| Base board has no low-voltage cutoff | Inferred from the parts visible in photos. The charger chip marking was not read. |
| XIAO pin functions | Seeed's wiki (fetched 2026-12-22) and the board's silkscreen. |
| Chip is EFR32MG24B220, 1536 KiB flash, 256 KiB RAM, debug unlocked | Read from the chip over the debug port. |
| Probe, dump, flash and serial console work | Tested on the first XIAO. |
| Wiring as soldered | Reported by the user; I have not seen it. Which of `D2`/`D3` drives which colour is not recorded yet. |

## The lamp

Two boards joined by two wires through the stem.

**LED board (head), marked `SH-8013YW`**

- 16 LEDs in a ring: 8 cool white (`W`) and 8 amber (`Y`), alternating. Mixed, they give a warm white.
- One unmarked SOP-8 chip did touch sensing, on/off, dimming and colour mixing.
- Two SOT-23 transistors, marked something like "2300" (likely SI2300-type N-channel MOSFETs), one per channel, switching the low side.
- `R4` and `R6` limit the LED current. The marking reads as 6.8 Ω or 3.9 Ω; not settled. `R5` and `R7` are empty.
- `R2` and `R3` are empty footprints between each gate and ground. There are no series gate resistors.
- `R1` is 1 kΩ in the old chip's supply; the regulator position `VR1` is empty; `R0` is fitted (value not read).
- `T` pad: a wire to copper foil on the metal top plate, the capacitive touch electrode. Not connected to anything now.
- `L+` and `L-`: the two wires from the base, with bare copper test pads next to them.
- Empty footprints: `A`, `B`, a 2-pin connector and a 3-pin part.

**Base board, marked `BW-DY0808-V1.0` / `HT-12874`**

- USB-C, one SOP-8 charger chip (`U1`, marking not read), red and green charge LEDs.
- `KN-17` latching push switch between the cell and the `L+`/`L-` output.
- No inductor, so `L+` should be raw cell voltage (about 3.0 to 4.2 V). **Not measured.**
- No separate protection chip is visible. Whether the cell has protection under its wrap is unknown.

**Cell:** `HL IMR 18650-1200mAh 3.7V 4.44Wh`, dated 2025-09-28, soldered leads.

**Stock behaviour:** not recorded. Photos show at least an amber-only state and a mixed state.

## The new controller: Seeed XIAO MG24 Sense

- Module FCC ID `Z4T-XIAOMG24`. USB ID `2886:0062`, product string "Seeed Studio XIAO MG24 (Sense) CMSIS-DAP", probe serial `9A41C3BB` (first board).
- MCU read over the debug port: EFR32MG24 **B220**, 1536 KiB flash, 256 KiB RAM, EUI-64 `e4:0a:75:ff:fe:12:d8:6b`. The H2 plates use the A410 variant of the same chip.
- A SAMD11 on the board is the USB interface: a CMSIS-DAP debug probe plus a serial port bridged to the MG24.
- About 21 × 17.5 mm. Ceramic antenna on board and a U.FL connector, selected by an RF switch. **The onboard antenna will be used.**
- The Sense variant adds a 6-axis motion sensor and an analogue microphone.

Pins that matter (from Seeed's wiki; underside silkscreen confirms the pad positions):

| Function | Pin | Note |
|---|---|---|
| PWM channel 1 | `D2` = PC02 | to one transistor gate |
| PWM channel 2 | `D3` = PC03 | to the other gate |
| Recovery | `D1` = PC01 | Seeed's sketches hold in a loop if this is low at reset; keep it free |
| Serial to the USB bridge | `D11` = PA09, `D12` = PA08 | the wiki names both "SAMD11_TX/RX"; which is which is not settled. The factory sketch prints on this port at 115200 |
| Second serial | `D6` = PC06 TX, `D7` = PC07 RX | |
| Battery voltage | PD04 analogue input, PD03 enable | wiki example implies a 2:1 divider |
| Antenna switch | PB04 select, PB05 switch power | which level selects the onboard antenna is not documented on the wiki |
| Motion sensor power | PB01 | from a comment in a wiki sketch |
| Microphone power | PB00 | from a comment in a wiki sketch |
| External flash | chip select PA06, clock PA03, MOSI PA05, MISO PA04 | shares pins with `D8`–`D10` |
| User LED | PA07 | |
| Battery pads | underside, under `BAT`: `−` on the left, `+` on the right with the USB port at the top | |

Not known yet: the motion sensor's bus pins and whether its interrupt line reaches an MCU pin (needs the schematic), the charge current of the onboard charger, and what the wiki's "1.95 µA" low-power figure requires.

Schematic: <https://files.seeedstudio.com/wiki/XIAO_MG24/Getting_Start/XIAO_MGM240S_KICAD_Prj.pdf> (not read yet). Sensor page: <https://wiki.seeedstudio.com/xiao_mg24_sense_built_in_sensor/> (not read yet).

## Wiring plan (soldered by the user on 2026-12-22)

- Old SOP-8 chip removed.
- `D2` and `D3` each to the gate-side pad of `R2` / `R3` (the pad that does not connect to `L-`).
- `BAT +` to `L+`, `BAT −` to `L-`, so the XIAO runs from the lamp's cell behind the base switch.
- XIAO mounted in the head on short wires.
- No gate pull-down resistors, by the user's choice. Consequence: the gates float whenever the MCU pins are not driven (reset, flashing, a hung or erased chip), and the LEDs can glow then. LED current is still limited by `R4`/`R6`. The firmware must drive both pins low whenever the light is off. `R2`/`R3` remain available for pull-downs.
- The user reported the lamp "lights up" when powered from the XIAO's USB port with the factory firmware. Whether that is floating gates or something else was not looked into.

Rules for handling:

- Do not have the XIAO's USB and the base's USB plugged in together: two chargers on one cell.
- With the base switch off, the XIAO is unpowered (unless on its own USB).

## Design decisions

| Decision | Choice | Why |
|---|---|---|
| Radio | Zigbee | Home runs ZHA; battery operation rules out Wi-Fi. |
| Role | Sleepy end device | Battery standby of months. The wall switches run custom rule firmware and can be reprogrammed to address the lamp directly, so losing group broadcasts is accepted (user, 2026-12-22). |
| Device type | Standard colour-temperature light with standard battery reporting | ZHA discovers it without a quirk. |
| Local control | Slap detection with the onboard motion sensor first; the capacitive plate (`T` wire, TTP223 on `D0`) as a fallback | No extra parts. |
| Low-battery cutoff | In firmware, from the battery voltage input | The base appears to have none. |
| Sleep | Deep enough to stop the radio between polls while off; awake enough to keep PWM running while on; never the mode that releases the pins | LED current dominates while on. |
| Code | A third project in the h2-zigbee repository for now (user, 2026-12-22); a proper shared core later | Same chip family and SDK; the user wants to work on an open radio stack later, which a shared core makes easier. |
| Considered and dropped | ESP32-H2, XIAO ESP32-S3 (no Zigbee), reusing Xiaomi LYWSD03MMC thermometer boards (Telink; voltage, size and firmware effort), reusing the old chip for touch, XIAO in the base replacing the charger, external sticker antenna, the Arduino core as a first stage | See the conversation of 2026-11-29 and 2026-12-22. |

Facts from the H2 project that apply here (details in its `RESEARCH.md`, "Sleepy end-device experiments" and "Serial loader and fast SWD flasher"):

- A sleepy end device must be built with the end-device stack library (`zigbee_pro_leaf_stack`). The router library as an end device loses replies and breaks OTA.
- With the end-device library and 1 s polling, commands arrived in 0.3 to 0.5 s and OTA completed, about four times slower than as a router.
- The role is stored with the network; it changes only by leaving and rejoining.
- The bench network there: Sonoff ZBDongle-E on this machine (EmberZNet 8.0.3.0), Zigbee2MQTT compose file in `zigbee-test/`, and a test Home Assistant with ZHA (container `h2-zha-test-homeassistant-1`, stopped on 2026-12-22). No bulb on the bench.
- The home network is production: read-only unless the user asks.

## Flashing and debug tooling (2026-12-22, tested)

Everything goes through the XIAO's own USB port. No external probe is needed.

- **OpenOCD:** the system OpenOCD 0.12.0 with the H2 project's config `h2-zigbee/swd_flasher/openocd_efr32mg24.cfg` connects through the onboard CMSIS-DAP probe (reported as CMSIS-DAP v2, firmware 2.0.0): debug-port ID `0x6ba02477`, Cortex-M33, **debug lock off**.
- **Factory dump:** `<project>/dumps/lamp_xiao1_factory/`, main flash read twice with identical results (SHA-256 `152cc691…e21fbf`), plus device info and user data (user data is blank). A full read takes about 30 s.
- **Factory flash layout:** bootloader at `0x08000000` (16 KiB used), application at `0x08006000` (256 KiB, an Arduino core 2.2.0 sketch that prints "Hello from Seeed Studio XIAO MG24 Sense"), stored settings at `0x08174000`–`0x0817E000`. The application address is the same one the H2 bootloader uses.
- **Writing:** the H2 project's resumable flasher (`flasher/flash.sh`) erased, programmed and verified all 192 pages in 14 s, twice, restoring the factory dump. The board booted the factory sketch afterwards.
- **Serial console:** the bridge's port (`/dev/serial/by-id/usb-Seeed_Studio_Seeed_Studio_XIAO_MG24__Sense__CMSIS-DAP_9A41C3BB-if02`) carries the firmware's output at 115200. The factory sketch prints once at start.
- **Debugger:** OpenOCD opens a GDB server on port 3333, and the toolchain has `arm-none-eabi-gdb`. Not exercised yet.

Wrappers in `xiao_battery_lamp/tools/`:

| Script | Does |
|---|---|
| `probe.sh id` | debug-port ID and lock state |
| `probe.sh dump <name>` | verified dump into `<project>/dumps/lamp_<name>/` |
| `probe.sh console` | print the serial output |
| `probe.sh reset` | restart the firmware |
| `flash.sh <bootloader.bin> <application.bin>` | full erase, program, verify |
| `flash.sh --full <image.bin>` | write a complete flash image, for example the factory dump |

The wrappers refuse to run unless exactly one XIAO MG24 is on USB and no Pico debug probe is plugged in, because the flasher erases whatever chip the probe reaches.

Not tested:

- Connecting to the chip while it is in deep sleep. Seeed's wiki warns that a sketch which sleeps at once can lock the board out and offers erase scripts; whether our OpenOCD path (including the erase-through-the-Secure-Engine procedure used on locked H2 plates) gets in then is unknown. Until it is, firmware should stay awake for a few seconds after reset or honour the `D1` recovery pin.
- Flashing with the lamp's cell connected and the base switch on.
- The second XIAO.

## Next steps

1. Create the `xiao_battery_lamp` project here (project file, pin setup, build script entry) and decide what it takes from `common/`.
2. Build the H2 bootloader for the B220 part and a minimal bring-up application: both gates low at start, fade each channel, print on the console. Record which pin is amber and which is white.
3. Read the XIAO schematic for the motion sensor wiring, the antenna switch levels and the charger.
4. Add Zigbee (end-device library, colour-temperature light, OTA), join the bench ZHA network, test control and OTA while sleepy.
5. Sleep, slap control, battery reporting and cutoff; measure standby current.
6. One lamp onto the home network, with the user's go-ahead.

## Open questions

- Voltage on `L+`/`L-`, and whether the base or the cell has any low-voltage protection.
- LED current per channel at full brightness (sets the usable battery life and confirms the `R4`/`R6` value).
- Radio link quality from inside the closed head, next to the metal top plate.
- Whether the motion sensor's interrupt reaches the MCU, and its current in a wake-on-motion mode.
- Charge current of the lamp's base charger, and whether the lamp can stay on while charging without the cell draining.
- What the stock touch control did (tap, hold, colour cycling), if the new firmware should imitate it.

## Sources

- Seeed wiki, Getting started with XIAO MG24: <https://wiki.seeedstudio.com/xiao_mg24_getting_started/>
- Seeed blog, Arduino core 5.0 with Zigbee for XIAO MG24: <https://www.seeedstudio.com/blog/2026/09/20/xiao-mg24-sense-expanded-matter-and-zigbee-supports-with-silicon-labs-arduino-core-5-0/>
- Zephyr board page for XIAO MG24: <https://docs.zephyrproject.org/latest/boards/seeed/xiao_mg24/doc/index.html>
- Aqara H2 project log: `../../RESEARCH.md`
