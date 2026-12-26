# Desk lamp — Zigbee conversion research

Started 2026-11-29. Goal: make two cheap battery desk lamps controllable over Zigbee (Home Assistant, ZHA) while keeping battery operation and a "slap it to toggle" control.

This file is the project log. Each claim says whether it was tested, read from a photo, read from documentation, or inferred. It lives in `xiao_battery_lamp/` of the h2-zigbee repository, on branch `feature/xiao-battery-lamp` (checked out as the worktree `<project>/h2-zigbee-lamp`, branched from `feature/ha-panel` on 2026-12-22), next to the lamp's photos (`pics/`) and tools (`tools/`); firmware sources will go here too. Factory dumps are outside the repository in `<project>/dumps/lamp_*`. The project started in `/home/serg/build/desk-lamp`, which still holds the original photos; everything was copied here on 2026-12-22.

The Aqara H2 log referred to below is `../../RESEARCH.md` (`/home/serg/build/aqara-h2-replacement-face/RESEARCH.md`).

## Summary

- The lamp is a two-channel light (amber and cool white), not RGB. All logic was in one unmarked 8-pin chip on the LED board; the base is only a charger and a power switch.
- The unmarked chip is replaced by a Seeed XIAO MG24 Sense (Silicon Labs EFR32MG24B220, the same chip family as the Aqara H2 plates), mounted in the lamp head and driving the two existing transistors directly.
- Firmware will be a Zigbee **sleepy end device** built as a third project in this repository beside `h2_dimmer` and `h2_switch`, on the same SDK and tooling. A cleaner split into a shared core is planned for later.
- **2026-12-22:** flashing and debugging through the XIAO's onboard USB probe work with the H2 project's OpenOCD setup. A verified factory dump is saved and has been written back twice.
- **2026-12-22:** first Zigbee firmware (`0x00000001`): the lamp joined the bench ZHA network as a sleepy end device, Home Assistant created a colour-temperature light for it with no quirk, and on/off, brightness and colour temperature commands from Home Assistant reached it and were reported back. OTA, real sleep, battery reporting and a recovery path are not done yet.
- **2026-12-22:** the H2 bootloader built for this chip and a bring-up application (no radio) run on the board: console output and a fade sequence on the two gate pins, which the user saw on the LEDs.

How sure each part is:

| Claim | Basis |
|---|---|
| Two LED channels, amber and cool white | Photos of the lamp lit, and the `W`/`Y` silkscreen. |
| The 8-pin chip was a one-time-programmable microcontroller | Inferred from the blank package and the circuit. Not identified. |
| `R2`/`R3` are empty gate pull-down positions; the old chip drove the gates directly | Read from a backlit photo; the user traced the `R2` ground pad to `L-` by eye. Not measured with a meter as far as I know. |
| Base board has no low-voltage cutoff | Inferred from the parts visible in photos. The charger chip marking was not read. |
| XIAO pin functions | Seeed's wiki (fetched 2026-12-22), the board's silkscreen, and the board definition in Silicon Labs' Arduino core (read 2026-12-22). Where they disagree the Arduino core is used. |
| Chip is EFR32MG24B220, 1536 KiB flash, 256 KiB RAM, debug unlocked | Read from the chip over the debug port. |
| Probe, dump, flash and serial console work | Tested on the first XIAO. |
| Wiring as soldered | Reported by the user; I have not seen it. `D2` drives white (seen by the user), so `D3` drives amber. |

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
| PWM channel 1 | `D2` = PC02 | **white** LEDs (user watched a `D2`-only build, 2026-12-22) |
| PWM channel 2 | `D3` = PC03 | amber LEDs (by elimination, not watched separately) |
| Recovery | `D1` = PC01 | Seeed's sketches hold in a loop if this is low at reset; keep it free |
| Serial to the USB bridge | PA08 = MCU transmit (`D12`), PA09 = MCU receive (`D11`), USART0, 115200, no flow control | from the Arduino core; **transmit tested** with the bring-up firmware |
| Second serial | `D6` = PC06 TX, `D7` = PC07 RX | |
| Battery voltage | PD04 analogue input, PD03 enable (high = on) | schematic: a load switch feeds a 10 kΩ / 10 kΩ divider, so half the cell voltage and no drain when off. **Tested:** reads 4032 mV |
| Antenna switch | PB04 select, PB05 switch power | schematic: select low = onboard ceramic antenna, high = U.FL; the switch chip is powered from PB05, so that pin must be high for the radio to reach either antenna |
| Motion sensor | power PD05 (the sensor and its pull-ups run straight off this pin), I2C data PB02, clock PB03, address 0x6A | schematic and Arduino core; **tested**. **Its two interrupt outputs are not connected** |
| Microphone | PC08 supply enable (pulled low on the board), PC09 signal | schematic |
| External flash | chip select PA06 (pull-up), clock PA00, data in PB00, data out PB01 | schematic v1.1 and Arduino core (the wiki sketch names other pins). 4 MB P25Q32SH; **tested**: ID `85 60 16`, and silent after the deep power-down command |
| User LED | PA07, lit when low (yellow, 1.5 kΩ from 3.3 V) | held off by the firmware |
| Battery pads | underside, under `BAT`: `−` on the left, `+` on the right with the USB port at the top | |

Board settings taken from the Arduino core's Zigbee configuration for this board (`variants/xiao_mg24/zigbee/config`):

- DC-DC converter enabled (not bypassed), peak current setting 9.
- 39 MHz crystal, tuning value 95. 32.768 kHz crystal fitted, tuning value 44.
- Radio amplifier: highest 2.4 GHz mode, 10 dBm, 3.3 V supply.
- That Arduino Zigbee build links the router stack library only, which fits the forum report that sleepy devices cannot be built with it.

From the schematic (v1.1, read 2026-12-22, <https://files.seeedstudio.com/wiki/XIAO_MG24/Getting_Start/XIAO_MGM240S_KICAD_Prj.pdf>):

- **Power:** the MCU's own DC-DC converter is not wired (its switch pin is unconnected). An external buck converter (TPS628438) makes 3.3 V from the cell or from USB. The firmware therefore turns the internal converter off (`SL_DEVICE_INIT_DCDC_ENABLE 0`); the Arduino core leaves it enabled. The board runs with it off (tested).
- **Charger:** SGM40567, 4.2 V, charge current set to 200 mA. The red charge LED hangs off the charger and USB power only.
- **USB bridge:** the SAMD11 has its own regulator from USB power, so it is off on battery.
- **Motion sensor interrupts are not connected.** The sensor cannot wake the MCU. Slap detection has to work by polling: the sensor detects the tap by itself and latches a flag, and the MCU reads that flag over I2C a few times a second. That costs the sensor's running current plus a short MCU wake-up per poll, where an interrupt would have cost almost nothing. The capacitive plate with a TTP223 on `D0` remains the low-power alternative.
- **Microphone:** its regulator has an enable pin that the board pulls low, so it is off unless switched on.

Not known yet: the sensor's current in the tap-detection setting used, the cost of the polling, and what the wiki's "1.95 µA" low-power figure requires. Sensor page: <https://wiki.seeedstudio.com/xiao_mg24_sense_built_in_sensor/> (not read).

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

## Bring-up firmware (2026-12-22)

Project `xiao_battery_lamp/` in this repository: `xiao_battery_lamp.slcp`, `main.c`, `app.c`, `config/`, `build.sh`.

- **Build:** `./build.sh gen app` once, then `./build.sh app`. `./build.sh gen bootloader` generates the shared `../bootloader` project a second time for the B220 chip into `xiao_battery_lamp/bootloader/` (ignored by git) and builds it; its configuration files came out identical to the H2 ones. The tools are the same slt installation the H2 `build.sh` uses.
- **What it contains:** no radio. Device start-up, clocks, serial console, the bootloader interface (so the application sits at `0x08006000`), a 1 kHz PWM on TIMER0 routed to PC02 (`D2`) and PC03 (`D3`).
- **What it does:** drives both gate pins low first, then repeats: `D2` up 2 s, down 2 s, pause 2 s, `D3` up, down, pause. The first build capped brightness at 30 % of full duty; after the user saw both channels fade and remarked that they did not reach full brightness, the cap was raised to 100 % (`MAX_PERCENT` in `app.c`). The user LED toggles at each stage.
- **Tested:** bootloader 17 KiB plus application 19 KiB flashed and verified; the board starts; the console prints the banner with a 39 MHz timer clock (so the crystal runs) and the stage names at the expected 2 s pace (so the 32 kHz crystal and sleep timer run).
- **Seen by the user:** both channels fade (30 % build); `D2` alone is white and looked dimmer than the glow with floating pins (100 % fade, one channel, which touches full duty only for an instant); both channels held at full duty are "much brighter". So the dim impression came from one channel and the fade shape, not from the gate drive. **Not yet recorded:** whether the LEDs are fully off when driven low, and how full brightness compares with the stock lamp.
- Test switches in `app.c`: `TEST_CHANNELS` (1 = white, 2 = amber, 3 = both) and `TEST_STEADY` (hold at full, or fade in turn). The build on the board now is both channels, steady.
- The factory Arduino bootloader and sketch are gone from the board; `tools/flash.sh --full <project>/dumps/lamp_xiao1_factory/flash_a.bin` puts them back.

## Bring-up 2: the rest of the board (2026-12-22)

Same project, `app.c` rewritten; the pin map is now in `lamp_board.h`.

- **Battery:** read through the switched divider with the internal 1.21 V reference: 4032 to 4035 mV on the console. Whether that is the cell or the charger output is not known (the XIAO was on USB).
- **Motion sensor:** answers with ID `0x6A`; resting acceleration reads about 110, −690, −665 mg, which is 1 g in total. Tap detection is set up inside the sensor (416 Hz, ±2 g, threshold 500 mg, single tap, latched flag) and the firmware reads the flag every 50 ms. **A tap toggles the light** (both channels at 40 %, 0.3 s fade). Tried by the user with the lamp open: it works but not reliably. Tuning is postponed until the lamp is assembled (the XIAO is loose on its wires now) and will be done over Zigbee, so the tap settings have to be adjustable remotely and firmware updates have to work over the air before the lamp is closed.
- **External flash:** put into deep power-down at start; confirmed by the ID read going silent.
- **Antenna switch:** powered, onboard antenna selected. No radio yet, so nothing to observe.
- **User LED and microphone supply:** held off.
- Nothing sleeps yet; this build keeps the processor running.

## First Zigbee firmware (2026-12-22, version `0x00000001`)

**Sources:** `app.c` (Zigbee application), `lamp_hw.c`/`lamp_hw.h` (LED channels, battery, motion sensor, flash, antenna switch), `lamp_board.h` (pins), `xiao_battery_lamp.slcp`, `config/`.

**How it is put together**

- End-device stack library (`zigbee_pro_leaf_stack`) with `zigbee_end_device_support`, device type sleepy end device, polling every 1 s (settings taken from the H2 branch `experiment/sleepy-v3`).
- One endpoint, 1: Home Automation profile, device type colour temperature light (`0x010C`). Servers: Basic, Identify, Groups, Scenes, On/Off, Level Control, Colour Control. Client: OTA.
- The cluster configuration `config/zcl/zcl_config.zap` was derived by script from the SDK's `zigbee_z3_light` sample: its extended-colour-light endpoint kept, touchlink and Green Power removed, Colour Control cut down to colour temperature (capabilities `0x0010`, 153 to 555 mireds, default 370), hue/saturation/xy attributes and commands switched off, and the plugin's XY and HSV options set to 0.
- Basic cluster: manufacturer `h2-zigbee`, model `xiao_battery_lamp`, power source battery.
- OTA: client and storage as in the H2 firmware (slot 0 of the shared bootloader). Manufacturer `0x115F` as for the H2 images, image type `0x4C50`. The build makes `xiao_battery_lamp.gbl` and `.ota` with the shared `common/create_ota.cmake`, which is why the version define in `app.c` is called `H2_FIRMWARE_VERSION`.
- Light output (`apply_light` in `app.c`): brightness is the square of the Zigbee level; colour temperature maps to the two channels with both full in the middle of the range and one fading out towards each end (153 = white only, 555 = amber only).
- While any LED is lit the firmware holds the processor in the lighter sleep mode so the PWM timer keeps running; when the light is off the timer is stopped and the gate pins are plain low outputs.
- Tap: the sensor's flag is read every 50 ms and toggles On/Off through the On/Off plugin, so the change is reported like any other.
- Joining: network steering 1 s after start if not on a network, retried every 10 s.
- Console on the USB serial port with the SDK command line (`info`, `network leave`, `zcl ...`).

**Tested on the bench** (bench Home Assistant 2026.11.2 with ZHA, dongle on EmberZNet 8.0.3.0, channel 15):

- Joined when the network was opened; trust-centre link key updated; node type sleepy end device.
- ZHA: `h2-zigbee` / `xiao_battery_lamp`, EndDevice, no quirk, link quality 255 and −38 dBm with the lamp open on the desk next to the dongle.
- Entities created by ZHA: `light.h2_zigbee_xiao_battery_lamp` (colour temperature only, 1801 to 6535 K), on/off transition time, on level, power-on level, start-up colour temperature, power-on behaviour, identify, firmware update.
- `light.turn_on` with brightness and colour temperature (3000, 6500, 1800, 3300 K) and `turn_off` arrived as Level, Colour and On/Off commands, and Home Assistant showed the reported state (254, 3300 K). What the lamp looked like was not reported yet.
- Network steering prints "Beacons heard: 0" until a network is open for joining; it only counts joinable beacons, so that is not a radio fault.

**Not done yet**

- The processor does not really sleep: the console keeps it awake (`SL_IOSTREAM_USART_VCOM_RESTRICT_ENERGY_MODE_TO_ALLOW_RECEPTION 1`), and the 50 ms tap poll would wake it anyway. No current measured.
- OTA not tried. Battery voltage is only printed, not reported (no Power Configuration cluster yet).
- No way to leave a network or recover a bad firmware without USB; the watchdog is at the SDK default.
- While not on a network the lamp scans every 10 s for ever.
- Tap settings are compile-time constants.
- Groups and Scenes servers are present, but a sleepy device does not receive group-addressed commands.

**Bench state left behind:** the bench Home Assistant container is running (it was stopped before), and the lamp is a device on the bench network.

## OTA, first try (2026-12-22, `0x00000001` -> `0x00000002`, abandoned)

- Version 2 is version 1 plus a 250 ms short poll interval. Its `.ota` file went into the bench Home Assistant's `/config/zigpy_ota/`; after a restart of the bench Home Assistant the update entity offered `0x00000002`.
- `update.install` started the download. It runs at one 50-byte block per second, the poll interval of version 1, so about 64 minutes for the 181 kB image (11.7 % after 7.5 minutes). Version 2 and later ask four times as often while downloading.
- Abandoned at about 25 % on the user's suggestion: faster to flash over USB and time an update from a build with the short poll interval.
- Not yet looked at: the H2 firmware erases the OTA storage slot at every start "so stale OTA images don't get re-applied"; the lamp does not.

## Rule engine and safe mode (2026-12-22, version `0x00000003`)

The user asked for the H2 rule interpreter in the lamp so behaviour can be tuned without a firmware update. Agreed split: rules decide what the lamp does (what a tap does, presets, fades, timers, low-battery behaviour); firmware keeps tap detection, PWM and colour mixing, battery measurement and cutoff, Zigbee, OTA and safe mode.

**Shared code, changed** (both H2 variants still compile as release builds with these changes; not run on H2 hardware):

- `common/h2_rules.c`: the wall-module include and the WALL operation are now inside `H2_HAS_WALL_MODULE` (1 unless a variant's `h2_variant.h` says 0). New host call 20, `device(function, a, b, c)`, for functions only one kind of device has; it calls `h2_rules_host_device()`, which has a weak default that returns "no such function".
- `common/h2_rules.h`, `rules/h2_rules.h`: the declarations for that.
- New `common/h2_rules_zcl.c`/`.h`: the rules attributes over Zigbee by themselves (manufacturer-specific read and write on cluster `0xFCC0`), for a device with no other attributes there. `h2_opple.c` is untouched and still serves the same attributes for the H2 variants.
- New `rules/lib/lamp.h` (named wrappers for the lamp's functions) and `rules/examples/lamp_demo.c` (tap steps through off, night light, reading light; presets and tap threshold as public variables). The demo compiles to 816 bytes with `rules/h2rules.py` and the system clang 18.
- `zha/h2_zigbee.py`: an entry for `h2-zigbee` / `xiao_battery_lamp` that adds the manufacturer cluster. Not yet copied to the bench.

**Lamp side**

- `h2_variant.h` and `h2_led_config.h` in the lamp folder let `h2_rules.c`, `h2_bpf.c` and `h2_safe.c` compile unchanged: one "relay" (the light), no wall module, no LED endpoints; the safe-mode blink LED is the XIAO's user LED.
- For a rule program a tap is a single click of button 0; if the program does not take it, the lamp toggles. `relay_set`/`relay_get` switch and read the light, `level_set` sets the brightness, and a switch made from outside arrives as the relay-changed event.
- Lamp functions: 1 colour temperature, 2 read level / colour / battery, 3 tap threshold, 4 idle poll interval.
- Safe mode from `common/h2_safe.c` as on the switches: after repeated short boots the lamp runs only the Zigbee stack and the OTA client, with the light off; rule attributes and boot diagnostics stay reachable.
- Watchdog configuration copied from the dimmer (enabled).
- Settings store enlarged from 32 to 40 kB, the size `h2_rules.c` budgets for. Whether the lamp keeps its network across that change is not known.
- The manufacturer cluster `0xFCC0` is now in the endpoint's cluster list (all its H2 attributes switched off in the configuration).
- After any incoming message the lamp polls every 250 ms for 3 s, so commands that come in groups and program uploads do not wait a second each.

**Run so far:** this source built as version `0x00000002` was flashed over USB (the old version 2 could not be rebuilt exactly, so the update below delivers the same code as version 3). It starts in normal mode, joined the bench network again when it was opened, and ZHA applied the quirk (`h2_zigbee:(h2-zigbee / xiao_battery_lamp)`, cluster `0xfcc0` in the endpoint). The USB flash erases the whole chip, so nothing is learnt about keeping the network across the larger settings store.

**Not done:** uploading a program; the Home Assistant panel for the lamp; double tap; a fade engine for changes made by a program (they apply at once).

## OTA, second try (2026-12-22, `0x00000002` -> `0x00000003`)

- Started from the bench Home Assistant after the quirk and `xiao_battery_lamp_0x03.ota` were put on the bench (the bench quirk before this is saved in the session scratch folder only; the repository copy is the newer one anyway).
- Rate with the 250 ms short poll: 41 % after 6.5 minutes, so about 16 minutes for 190 kB, four times the first try.
- **Result: complete.** 981 s from the install call to the lamp reporting `0x00000003`. It restarted into the new version and was still on the network (same PAN and address). Nothing odd on later restarts so far, without erasing the OTA slot at start as the H2 firmware does.

## Joining, erasing and start-up behaviour (2026-12-22, version `0x00000004`; erase gesture and both blink patterns confirmed by the user on `0x00000005`)

Decided by the user:

- **Five short power cycles erase everything** (network, rule program, all settings). A power-up counts as short if the lamp is switched off again within 5 s. Works in safe mode too. Only on battery: the base switch does not cut power while the XIAO is on USB.
- **Blink patterns:** three quick amber blinks when the erase gesture is recognised; two slow white pulses when the lamp has joined a new network. **No pattern while searching.**
- **Off a network** the lamp looks for an open one for 3 minutes after power-up, or after it was removed from its network, silently, then stops. It stays usable as a plain lamp (tap) meanwhile and afterwards.
- **Light after power-up** follows the standard Zigbee settings (StartUpOnOff, StartUpCurrentLevel, StartUpColorTemperature, which ZHA shows as "power-on behavior" and so on), and **a rule program can take it over**: it gets `H2_EV_POWER` (value 1 if the light was on when power was lost) and returns 1 after setting the light itself.

**Tested by the user on battery (2026-12-22, version `0x00000005`):** after the lamp was removed from the bench ZHA, the five-power-cycle erase and the join were done by hand; "both animations worked" (the amber blinks and the white pulses). Not reported separately: the 3-minute search window ending, the start-up settings, the power-on event.

How it is built:

- The SDK's plugins apply the start-up settings at every start, not only after a power-up. The firmware therefore keeps its own copy of on/off, level and colour in the settings store (written 2 s after the last change) and, after a start that was not a power-up (update, crash, reset), puts the light back as it was.
- The LEDs stay dark until this is settled: 1 ms after start without a rule program, 100 ms with one (the program's start-up event now comes after 50 ms on the lamp; `BOOT_EVENT_DELAY_MS` can be set per device in `h2_variant.h`, 500 ms on the switches as before).
- Power-up means the reset cause is power-on or brown-out.
- The cycle counter is one byte in the settings store, cleared after 5 s of running. Erasing sends a network leave, waits 1.5 s, erases the whole store and restarts.
- New rule event `H2_RULES_EV_POWER` (18) in `common/h2_rules.h` and `rules/h2_rules.h`.
- Settings store keys used by the lamp: `0x0300` cycle counter, `0x0301` light state.


## Rule programs over Zigbee: first run (2026-12-22, versions `0x00000004` and `0x00000005`)

- **Manufacturer code.** The first upload failed: ZHA sent the manufacturer-specific requests with code `0x1002`, the SDK default the lamp announced in its node descriptor, and the lamp's handler only accepts `0x115F`. Fixed by setting the lamp's manufacturer code to `0x115F` in the cluster configuration, as the H2 firmware has it. The lamp had to be removed from ZHA and paired again for ZHA to read the new node descriptor.
- **Upload works** (`zha/rules_zha.py` from the bench container): `rules/examples/lamp_demo.c`, 816 bytes, in 4.9 s; state "running", no faults; settings store 2104 -> 2972 bytes.
- **Public variables work**: all six read back with the values the program set at start (0, 40, 555, 254, 300, 8).
- **Crash found and fixed.** Writing the "step" variable made the program switch the light on, and the lamp took a bus fault (null pointer) in the SDK's Level Control plugin: `sl_zigbee_af_on_off_cluster_set_value_cb()` ends in `moveToLevelHandler()`, which reads the endpoint of "the command being handled", and there is none when the switch comes from the firmware itself and no cluster command has arrived since start. The tap toggle used the same call, so a tap right after power-up would have crashed too; earlier taps worked only because a command had been handled before. From `0x00000005` the firmware writes the On/Off attribute directly and has its own short fade (the LED outputs move to their target at full scale per 250 ms), which also smooths changes a program makes.
- **After the fix** (written from Home Assistant, read back as light state): step 1 -> on at level 40; step 2 -> level 254; night level changed to 120, step 1 -> level 120; step 0 -> off. Colour temperature attribute read directly: 555 in step 1, 300 in step 2. No faults.
- **Home Assistant does not show colour changes the lamp makes itself; this is on the ZHA side, not in the firmware** (looked into on 2026-12-22). Level and on/off changes show at once. For colour:
  - The lamp's reporting table, as ZHA configured it at pairing: on/off 0 to 900 s, level 1 to 900 s, colour temperature **30** to 900 s minimum interval, all bound to the coordinator.
  - With `zigpy.zcl` debug logging on for one change: the lamp sent `Color:Report_Attributes(0x0007 = 300)` in the same second as the level report, and ZHA answered it with a default response.
  - The light entity kept its old colour for the 45 s watched. So ZHA receives and stores the report but its light entity does not act on unsolicited colour reports.
  - Nothing to fix in the firmware. If it matters, the place to look is ZHA's light entity (or a refresh of the entity from an automation). The 30 s minimum interval would additionally delay a second colour change made within 30 s of the first.
- **Tried by the user (2026-12-22):** taps with the demo program loaded (reported as tested, no problem mentioned). **Not tried:** the tap-threshold variable, the power-on event, the Home Assistant panel.
- **Safe mode did its job in passing:** the crash restarted the lamp once, it came back in normal mode on the network.

**New tool:** `tools/flash_app.sh <application.bin>` writes only the application pages over USB and leaves the bootloader and the settings store alone, so the lamp keeps its network and rule program. `tools/flash.sh` still erases everything.

## Independent review and fixes (2026-12-22, version `0x00000006`)

A separate reviewer read everything added since the first commit (lamp application, hardware module, configuration, shared rule-engine changes, the Zigbee transport, the tools) against the SDK sources, without building or running anything. The findings I checked against the SDK myself are marked "verified". Fixed in `0x00000006` unless it says otherwise.

| # | Finding | Status |
|---|---|---|
| 1 | After losing its parent the stack makes 4 rejoin attempts and then stops for good; nothing restarted it, so a lamp that was on while the hub was down stayed unreachable until power-cycled (verified: `SL_ZIGBEE_AF_REJOIN_ATTEMPTS_MAX 4`, `end-device-move.c`) | Fixed: every 5 minutes, if on a network without a parent, the move is started again. **Not tested** (needs the coordinator off for a while) |
| 2 | A brown-out reset counted as a power cycle, so a cell running down could complete the erase gesture and wipe the lamp | Fixed: only a power-on reset counts as "switched on"; the gesture is ignored while the battery reads low; low-battery cutoff added (below). Not tested with a weak cell |
| 3 | Safe-mode thresholds were those of a mains switch: 13 short sessions on the base switch, or four quick tool resets, put the lamp in safe mode (dark, tap dead) across power cycles | Fixed: thresholds can be set per device in `h2_variant.h`; on the lamp power-ups do not count and a start is healthy after 10 s. Crashes and software resets still count 4 each, so four tool resets or flashes within 10 s of each other would still do it |
| 4 | A program setting the level while the Level Control plugin runs a fade trips an SDK assert and resets the lamp (verified: `level-control.c` asserts on level versus target) | Fixed: the plugin's fade is cancelled before local level and on/off writes. **Tested:** program sets 254 two seconds into a 6 s fade up and a 6 s fade down: no reset, level 254 afterwards |
| 5 | The gates were first driven low late in start-up (after clocks, settings store, crypto and stack start), and float during a bootloader install | Partly fixed: `main()` drives them low as its first statements. During an OTA install the bootloader runs and they float; only pull-down resistors on `R2`/`R3` close that. Visible effect never measured |
| 6 | "On" from the hub always went to full brightness (OnLevel default `0xFE`), while a tap kept the old level; every hub fade wrote the level to flash step by step | Fixed: OnLevel `0xFF` (previous level), and attribute writes to the settings store are deferred by 2 s. **Tested:** 30 %, off, on from Home Assistant gives 76 of 254 |
| 7 | The erase gesture cleared its counter 3 s before erasing, so a sixth flick cancelled it after the blinks; power loss during the erase could leave a half-erased store | Fixed: an "erase pending" mark is written first and the erase is finished at the next start. Not re-tested by hand |
| 8 | `flash_app.sh` wrote the vector table first with no retry, so an interrupted run left a startable half-written application; it accepted any image, including an H2 one or an empty file | Fixed: first page erased first and written last; image must contain the lamp's model name; empty or tiny files refused. **Tested:** normal run, and an `h2_dimmer.bin` is refused |
| 9 | The tools let OpenOCD take the first CMSIS-DAP probe it found | Fixed: OpenOCD is pinned to the XIAO's USB serial number, also when the project's `flasher/flash.sh` is used (through a small wrapper put on the path). **Tested** with `probe.sh id` and `flash_app.sh`; `flash.sh` not re-run |
| 10 | The millisecond clock built from the sleep timer wrapped every 36 hours, which could leave the search window open for ever | Fixed: uses the SDK's 32-bit millisecond tick |
| 11 | `device()` calls were outside the per-event action limit, so a looping program could hold the processor until the watchdog reset | Fixed in `common/h2_rules.c` (call 20 counts as an action); setting the tap threshold to the value it already has does nothing |
| 12 | Tap threshold and poll interval set by a program stayed after the program was erased | Fixed: restored when the engine stops a program |
| 13 | A program could set the idle poll to 10 s, longer than a parent keeps messages | Limited to 3 s for now. The bench dongle's actual hold time is not known |
| 14 | No handling of a motion sensor that stops answering or loses its set-up | Fixed: shorter I2C wait with an abort, back-off to a 2 s check with a fresh set-up after 10 misses, and a set-up check once a minute. Not tested (needs a fault) |
| 15 | `h2_rules_zcl.c`: any node on the network can write the rule attributes (as on the H2 firmware, by design); an off-by-one in the length check for program read-back; replies always to endpoint 1; reachable before the engine is initialised on the erase path | Length check and the erase-path case fixed. Open by design: no authentication; fixed reply endpoint |
| 16 | After a restart that was not a power-up, the program's start-up event ran before the light state was put back | Fixed: the state is put back 1 ms after start; after a power-up the program is asked once it has had its start-up event |

The reviewer found no behaviour change for `h2_dimmer` and `h2_switch` from the shared-code changes. With the further shared changes of this round (`h2_safe.h` now includes `h2_variant.h` and has two overridable values; call 20 counted) both H2 variants were rebuilt as release builds and compile; they have not been run on H2 hardware.

**Low-battery cutoff (new):** below 3200 mV on three readings in a row (5 s apart) the light is kept off, the Zigbee state untouched; it returns above 3400 mV. Checked at start (one reading) and once a minute. One reading of 3246 mV was seen on a 4.03 V supply five seconds after the light came on at full, which is why one reading is not enough; where that sag comes from is not understood. Not tested with a low cell.

**An earlier puzzle explained, probably:** before `0x00000005` every local toggle crashed in the SDK (finding in "Rule programs over Zigbee"), after the attribute had been written. The lamp restarted and came up in the new state, which looked like a toggle that "works but not very reliably" when the user first tried taps.

**Left for the sleep work** (from the review): the configuration keeps an unjoined lamp awake; the console pins face an unpowered USB chip on battery (possible leakage, noise into the command line); the watchdog does not count in the deep sleep mode; the once-a-minute status print costs an ADC and an I2C read; the motion sensor runs at 416 Hz; the fast-poll flag is a single bit shared with the SDK.

**To check on the bench** (the reviewer could not tell from the sources): whether the LEDs are fully dark with the gates low and how bright the floating-gate glow at start and during an OTA install is; behaviour as the cell runs down; whether one press of the base switch can count as more than one power-up; whether the leave message goes out before the erase when the lamp is on a network; whether the network survives the larger settings store across an OTA.

## Sleep-capable build (2026-12-22, version `0x00000007`)

- **Accepted by the user:** the glow while the bootloader installs an update; `R2`/`R3` stay empty.
- **Two builds now**, as on the H2 firmware: `H2_BENCH=1 ./build.sh app` keeps the USB serial console (and the bench-only parts of `common/`); a plain `./build.sh app` is the battery build.
- **Battery build:** the console does not listen (so the processor may enter deep sleep), its two pins are switched off (on battery they face the unpowered USB bridge chip), an unjoined lamp is no longer kept awake, and the once-a-minute status print with its sensor read is gone (the battery check stays).
- **Unchanged for now:** tap check every 50 ms, sensor at 416 Hz, idle poll 1 s, 250 ms polling for 3 s after a message, debug access kept available in deep sleep (`SL_POWER_MANAGER_INIT_EMU_EM2_DEBUG_ENABLE 1`), watchdog not counting in deep sleep.
- **Tested on USB with the battery build:** flashed with `flash_app.sh` (network and program kept); Home Assistant on at 40 % and off answered in 0.5 and 0.7 s; the rule program is still reported running; `probe.sh id` reached the chip three times out of three while it idled; nothing arrives on the console.
- **First current readings (user, 2026-12-22, multimeter on its 200 mA range in series, battery build `0x00000007`):** **0.03 mA with the LEDs off**, about **128 mA with the LEDs on at 100 %**. Where the meter sat (`L+` to the head, or at the cell), whether the lamp was on the network, and which colour setting "100 %" was are not recorded.
  - The idle figure is at the bottom of that range's resolution (0.01 mA), so it means "well under 0.1 mA", not 30 µA exactly. It needs repeating on the µA range.
  - It is lower than expected: the motion sensor alone, at 416 Hz in its default high-performance mode, should draw about 150 µA (from memory of the datasheet, not checked). Either the sensor is in a lower-power state than assumed, or the reading is low. **Whether taps work on battery with this build has not been confirmed**; if they do not, the sensor is not running and this is a bug, not a saving.
  - If it holds: idle draw is no longer what limits battery life (1200 mAh at 30 µA is years; self-discharge and the base board dominate), and full brightness gives roughly 9 hours.

**Measuring plan (user, multimeter):** in series on `L+` between base and head for what the firmware controls; once at the cell for the base board's own draw. XIAO's USB unplugged. Start on the mA range; for µA, bridge the meter with a jumper while the lamp starts and joins, then remove it; keep the light off on the µA range.

## Current, second set of readings, and run-time tuning (2026-12-22, version `0x00000008`)

**Readings (user, multimeter in series, battery build `0x00000007`, lamp on the bench network, taps working):**

| State | Reading | Range |
|---|---|---|
| Just after switching on | about 8 mA, then falling | 20 mA |
| Idle, light off | **0.4 to 0.6 mA** | 20 mA |
| One tap with the demo program ("16 % warm", the night preset: level 40, amber only) | about 6 mA | 20 mA |
| LEDs on at 100 % | about 128 mA | 200 mA |
| Idle on the 200 mA range | 0.03 mA | too coarse: superseded by the 20 mA reading |
| Idle on the 2 mA range | over-range, unreadable | probably the meter's resistance on that range resetting the lamp at its 8 mA start-up current; not confirmed |

So idle is about half a milliamp, roughly 100 days of standby on 1200 mAh, in line with the estimate (motion sensor at 416 Hz, tap flag read 20 times a second, one poll a second). The night preset would run for over a week; full brightness about 9 hours. An hour a day at full brightness uses about ten times a day's standby, so standby is worth a few cheap steps, not a redesign. Where the meter sat (head wire or cell) is still not recorded.

**Version `0x00000008`: the cheap steps made adjustable at run time**, so settings can be tried with the meter attached:

- `lamp_hw_tap_start()` takes a sensor rate: 0 = 416 Hz high-performance (default), 1 = 208 Hz, 2 = 104 Hz, 3 = 52 Hz low-power, each with matching tap timing windows.
- New lamp functions for rule programs (`rules/lib/lamp.h`): `lamp_tap_rate()` and `lamp_tap_check_ms()` (20 to 1000 ms; the sensor latches a tap, so this is only reaction time). `lamp_poll_ms()` existed. All go back to the defaults when the program stops.
- `rules/examples/lamp_demo.c` has three more public variables: 6 tap sensor rate, 7 tap check interval, 8 idle poll (1008 bytes).
- `zha/h2_zigbee.py` now defines all 16 rule variables (it had 8); writing variable 8 failed in ZHA until then. This also changes the quirk for the H2 devices (more attributes defined, nothing else); the home server's copy is not touched.
- **Tested on USB:** bench build flashed, program uploaded (5.9 s), variables 6, 7 and 8 written and read back (2, 150, 2000) and returned to defaults, no faults; then the battery build flashed, program still running.
- **Not tested:** whether taps still register at the lower sensor rates, and what any of the settings does to the current. An over-the-air update to this version was started by mistake while the lamp was switched off and stopped by the user before the install call; nothing was sent.

## Current against settings (2026-12-22, battery build `0x00000008`, user's multimeter on the 20 mA range, light off, on the bench network)

Settings were applied from the bench through the rule program. The first attempts were lost to restarts (the user holds a meter lead by hand, and a tap to full brightness on the 20 mA range drops the supply), because the demo program sets its variables to defaults at every start; from the third row on, a test copy of the program with the settings as its defaults was uploaded, so they survive restarts. The boot record (`0xFFF4`) showed power-on as the latest cause.

| Sensor rate | Tap check | Idle poll | Reading (mA) | Taps |
|---|---|---|---|---|
| 416 Hz | 50 ms | 1 s | 0.4 to 0.6 | work |
| 416 Hz (unsure the setting held) | 150 ms | 1 s | 0.4 to 0.6, "maybe a bit less at the top" | work |
| 104 Hz (unsure the setting held) | 150 ms | 1 s | 0.3 to 0.5 | not reported |
| 52 Hz | 150 ms | 1 s | 0.3 to 0.5 | work |
| 52 Hz | 1 s (diagnostic only) | 1 s | 0.2 to 0.3 | not tried |
| 52 Hz | 1 s | 3 s | 0.2 to 0.3, "more to the 0.23 side" | not tried |

What this says:

- **The tap check is the largest adjustable cost, and it is the wake-up that costs, not the sensor**: going from about 7 checks a second to 1 saved roughly 0.15 mA, about 25 µC per check, the equivalent of the processor fully awake for some 5 ms. Reading one register needs far less; the rest is the whole main loop running after every wake-up.
- The sensor rate matters less than expected (416 to 52 Hz was worth about 0.1 mA together with the slower check), and taps still register at 52 Hz.
- The idle poll interval hardly matters (1 s to 3 s: a few hundredths of a mA at most).
- **About 0.2 mA remains with everything slowed down.** Not explained. Suspects: the antenna switch chip, powered permanently from PB05; the ADC or another peripheral keeping a clock running in sleep; the sensor at 52 Hz drawing more than assumed. None checked.

Plan from this: read the tap flag from a short timer interrupt that puts the processor straight back to sleep unless a tap happened (so a 50 to 100 ms check costs little), then look for the 0.2 mA floor with switches that turn one suspect off at a time.

The lamp was left running the last test program: 52 Hz, tap check 1 s, idle poll 3 s. Taps take up to a second to register in that state.

## Tap check in a timer interrupt, antenna switch powered by the radio (2026-12-22, version `0x00000009`)

**Tap check.** A periodic sleep timer (100 ms by default) reads the sensor's latched tap flag in its interrupt callback (`lamp_hw_tap_poll_isr()`, I2C now at 400 kHz). With nothing to report, `app_sleep_on_isr_exit()` tells the power manager to go back to sleep without running the main loop; the Zigbee stack's own hooks still force a wake-up when it has work due. A tap, or ten failed reads in a row, sets an interrupt-safe framework event that does the rest in the main loop. A flag keeps the interrupt from starting a transfer while the main code is talking to the sensor. The timer is started with the "no precise clock needed" flag so the power manager does not wake early for it. Default sensor rate is now 52 Hz.

**Antenna switch.** The switch chip's supply pin (PB05) is now driven by the radio in hardware: the radio's receiver-on and transmitter-on signals (`RACL_LNAEN`, `RACL_PAEN`) are combined on two PRS channels and routed to the pin, so the chip is powered only while the radio is on, also in sleep, with no code running. `lamp_hw_rf_switch(false)` puts the pin back to always high.

**Other:** the ADC is disabled between battery readings.

**New settings for rule programs** (`rules/lib/lamp.h`): sensor rate 4 = sensor off (diagnostic), `lamp_antenna_always()` (diagnostic). The demo program has a tenth public variable for the antenna switch; its defaults are now 52 Hz and 100 ms (1048 bytes).

**Tested on USB:**

- Bench build: program uploaded (7.4 s); 12 of 12 on/off commands from Home Assistant accepted (0.5 s when sent close together, 1.3 s after a pause, as expected with a 1 s poll); the lamp stayed on the network; no faults.
- Link quality as the coordinator sees the lamp, switching the antenna setting twice each way: always on −51/−50/−50/−50 dBm, gated −49/−50/−50/−50 dBm. No difference, so powering the switch from the radio costs nothing measurable on transmit. (It read −38 dBm in the morning with the lamp lying open somewhere else; not comparable.) Receive sensitivity was not measured separately; commands arrive.
- Battery build flashed: program running, settings read back 52 Hz / 100 ms / 1000 ms / gated, Home Assistant on and off accepted, debug probe reaches the chip three times out of three.

**Measured by the user on battery (same meter, 20 mA range, light off, on the bench network; the display swings because it averages short pulses):**

| Setting | Reading (mA) | Taps |
|---|---|---|
| Defaults of this version: 52 Hz, check every 100 ms in the interrupt, poll 1 s, antenna switch powered by the radio | 0.12 to 0.36 | work |
| Same, antenna switch always powered | 0.19 to 0.40 | not tried |
| Antenna switch powered by the radio, sensor off (no tap checks) | 0.06 to 0.17 | none, by design |

Reading the middles of those ranges:

- **Idle is now roughly 0.2 mA with an instant tap**, against 0.4 to 0.6 mA for the first battery build and 0.3 to 0.5 mA for the old 150 ms check. About 8 months of standby on 1200 mAh, before the cell's self-discharge and the base board.
- **Powering the antenna switch only while the radio is on saves about 0.05 to 0.07 mA.**
- **The sensor and its checks cost about 0.1 mA**; how that splits between the sensor's own draw and the 10 wake-ups a second is not known.
- **About 0.1 mA is left with the sensor off**: the lamp polling its parent once a second, plus whatever is constant. Not broken down further. A capacitive touch chip with an interrupt in place of the motion sensor would get the lamp to about this figure.

The sensor was switched back on (52 Hz) after the last reading. **Not tested:** the sensor-fault path; the lamp off a network; the meter at the cell for the base board's share.

## Battery level and a tap-sensor switch over Zigbee (2026-12-22, version `0x0000000A`)

**Battery level.** The endpoint now has a Power Configuration server (`0x0001`) with BatteryVoltage (100 mV steps) and BatteryPercentageRemaining (half percent). The percentage is estimated from the cell voltage with a fixed table (4.15 V = 100 %, 4.0 = 85, 3.9 = 70, 3.8 = 55, 3.7 = 40, 3.6 = 25, 3.5 = 15, 3.4 = 8, 3.3 = 3, 3.2 = 0, straight lines between). It is refreshed with the once-a-minute battery check, only while the LEDs are off (their current pulls the reading down), and only when it has moved by 2 % or more. The table is a generic lithium-ion curve, not measured on this cell; on USB the reading is the charger's output, not the cell at rest.

**Tap-sensor switch.** Whether the motion sensor runs is now a setting of the lamp: attribute `0xFFD0` on the rules cluster (`0xFCC0`, manufacturer-specific, 1 = on, the default), kept in the settings store (key `0x0303`). With it off the sensor is unpowered and no tap checks run, the state measured at 0.06 to 0.17 mA. A rule program can take the sensor over while it runs, as it can the start-up light: `lamp_tap_rate(0..3)` = on at that rate, `4` = off, `5` = hand it back to the setting; it goes back to the setting when the program stops.

**How:** `common/h2_rules_zcl.c` serves device attributes through two optional hooks (`h2_rules_zcl_device_attr_get/set`, weak defaults), so the transport stays generic. The quirk defines `tap_sensor` on the cluster and adds a switch entity for the lamp.

**Tested on USB (bench build):**

- The cluster list changed, so the lamp was removed from the bench ZHA and paired again. Endpoint clusters now `0x0000, 0x0001, 0x0003, 0x0004, 0x0005, 0x0006, 0x0008, 0x0300, 0xfcc0`.
- New entities: `sensor.h2_zigbee_xiao_battery_lamp_battery` = 88 % (4.03 V on USB) and `switch.h2_zigbee_xiao_battery_lamp_tap_sensor` = on.
- Switch off from Home Assistant: attribute reads 0; still 0 after a restart of the lamp; switch on: 1.
- **Not tested:** that taps really stop and return with the switch (nobody at the lamp); the program takeover; the battery figure on a resting cell and how it moves as the cell runs down; reporting of battery changes over time.
- Removing the lamp from ZHA made it leave the network but kept its settings: the demo program was still stored and running after the re-pairing.

## Second independent review (2026-12-22, of commit `9d139e7`, version `0x00000009`) and fixes in `0x0000000B`

A second reviewer read the whole lamp firmware as it stood at version 9, with special attention to the newest code. **Found sound:** the tap check in the timer interrupt (no way found for a tap, Zigbee event, poll, incoming message or timer to be lost or delayed by going back to sleep; the Zigbee hooks force a wake-up whenever an event is due or queued), the busy flag, the watchdog margin, the PRS routing for the antenna switch (the SDK's own front-end utility uses the same signal combination), reset-cause classification, and the rule engine's bounds. It noted that after deep sleep the interrupt runs before clocks are restored, on the 20 MHz RC oscillator, so the I2C bus then runs at about 205 kHz, not 400 kHz; nothing depends on a clock that is not there.

| # | Finding | Status in `0x0000000B` |
|---|---|---|
| 1 | "Sensor off" bookkeeping: a program stopped while the sensor was off left it powered with no checks running; a threshold change while off powered it again; the fault path ignored "off" | Already restructured in `0x0000000A` (one function, `tap_apply()`, owns sensor power, set-up and timer); the threshold and fault paths now respect "off" |
| 2 | After a brown-out reset the lamp put the light back on, which on a weak cell loops (reset, relight, reset) | Fixed: after a brown-out the light stays off, level and colour kept; a tap or command switches it on as usual. Not tested with a weak cell |
| 3 | A tap or program action inside the Level Control plugin's 0.3 s on/off fade left the brightness wherever the fade was, at worst 0 ("on" but dark) | Fixed three ways: OnOffTransitionTime default 0 (the firmware's own 250 ms fade remains), the plugin's minimum level 1, and switching on locally with level 0 restores the last saved level |
| 4 | Sensor fault recovery: the slow 2 s check stayed for ever once entered; a sensor that did not answer at start was never tried again; recovery did not cycle the sensor's supply | Fixed: the normal pace returns when the sensor answers again; a missing sensor is retried once a minute; recovery switches its supply off and on. Not tested (needs a fault) |
| 5 | The "last interrupt was an idle tap check" flag could go stale (harmless today, would swallow one wake-up of a future non-Zigbee interrupt source) | Fixed: cleared at the start of every tap interrupt and in the main-loop handler |
| 6 | The I2C wait inside the interrupt was bounded by a generous iteration count; sensor set-up ran with the tap timer active | Fixed: a short bound in the interrupt (1500 iterations), and the interrupt stays out for the whole set-up |
| 7 | Tools: the image check accepted `.gbl` and `.ota` files (they contain the model name); `flash.sh` did not check its bootloader argument | Fixed: images must start with a vector table in the right flash area (checked: `.bin` accepted, `.gbl` and `.ota` refused, bootloader recognised). `flash.sh` still goes through the project's flasher, which writes the vector page first; not changed |
| 8 | Bench and battery builds cannot be told apart from outside | Partly: the firmware writes "bench" or "battery" to the Basic cluster's software build id at start. **Reading it through ZHA returned an empty string; not working or not refreshed, not looked into.** File names are still the same for both builds |
| 9 | Debug printing still ran in the battery build (pins off, but every character clocked out) | Fixed: the print groups are compiled out unless `H2_BENCH` |

Also from the reviewer's notes: a tap latched by the sensor's own set-up is now read and discarded; the rejoin retry runs after 30 s, another 60 s, then every 5 minutes (it was a flat 5 minutes).

**Reviewer's open points, not acted on:** the lead time of the radio signals against the antenna switch's supply rise is unverified (equal signal strength at −50 dBm would not show clipped preambles; compare retry counters, and test at a weak link); the battery reading is not synchronised to the PWM and sags under LED load, so the cutoff could trip at full brightness on a half-full cell and cycle; below the cutoff the lamp only darkens the LEDs and keeps drawing its idle current from a cell with no known protection; a crash that recurs after more than 10 s never reaches safe mode; the erase-pending mark can be lost if power is cut inside the 65 ms erase (repeating the gesture recovers).

## Recordings of the motion sensor (2026-12-22, version `0x0000000B`)

For tuning tap detection with the lamp closed: record what the sensor sees, download it over Zigbee, tune offline. The user asked for both kinds, because snapshots around detected taps alone only show what the detector caught.

- **How it records:** the sensor's own sample buffer (FIFO, continuous mode, accelerometer only) fills at the sensor's rate; the lamp empties it every 100 ms. Checked first with a throwaway test: 16 samples for 300 ms at 52 Hz, all about 1 g.
- **On request:** the next 1 to 20 seconds, at the rate in use or at a chosen one (the sensor, and with it the tap detector, runs at that rate for the recording and returns to its own afterwards). The store holds 4,200 samples: 10 s at 416 Hz, longer at lower rates.
- **Snapshots** (off by default, lost at a restart): with them on, the buffer runs all the time; at every detected tap the lamp takes what led up to it (up to about 680 samples: 1.6 s at 416 Hz, 13 s at 52 Hz) plus half a second more. The newest ones that fit are kept.
- **Marks:** where the sensor's detector was seen to fire during a record, late by up to the tap check interval.
- **Store and read-out:** `lamp_capture.c`/`.h` (format in the header). Attributes on the rules cluster: control `0xFFD1`, data `0xFFD2` (read 48 bytes at a time), info `0xFFD3` (length and checksum), seconds since start `0xFFD4`. The transport (`common/h2_rules_zcl.c`) gained a hook for byte-string device attributes.
- **Host side:** `zha/tap_capture.py` (run inside the Home Assistant container, like `rules_zha.py`): `status`, `record <seconds> [rate]`, `download`, `snapshots on|off`, `clear`. It writes the store as read plus one CSV per record (time, x, y, z in mg, tap marks).

**Tested on the bench (USB, bench build, lamp lying still):**

| Recording | Result |
|---|---|
| 5 s at the rate in use (52 Hz) | 267 samples, 1,622 bytes downloaded in 9 s, checksum ok, magnitude 957 to 992 mg |
| 4 s at 416 Hz | 1,728 samples (4.2 s), 10,388 bytes in 54 s (about 190 bytes/s), checksum ok, magnitude 947 to 986 mg; the sensor rate was back at 52 Hz afterwards |

Snapshot mode switches on and off (status only). **Not tested:** a recording with actual taps in it, the marks, a snapshot, several snapshots filling the store, a full 10 s at 416 Hz (about 2 minutes to download), recording on battery, what the running buffer costs in current. The offline simulator of the tap detector and the remaining sensor parameters (timing windows, axis mask) are not written.

## First recordings with real taps (2026-12-22, bench, version `0x0000000B`)

A test of the mechanism only. The user's caveat, which stands: tap position, the sensor's mounting (the XIAO hangs on its wires now) and the USB cable will all be different in the closed lamp, so these recordings say nothing about the settings to use. Files in `recordings/`.

- **Test 1, 20 s at 52 Hz:** the user's taps began about 19 s after the start, so only two are in it (both on the head, both marked by the detector, jumps of 1.1 to 2.6 g between samples). The 20 s limit was an arbitrary cap; raised to 120 s (the store ends a recording when it is full: 80 s at 52 Hz).
- **Test 2, 80 s at 52 Hz:** 4,200 samples, 25,280 bytes downloaded in 132 s, checksum ok. The user tapped 10 times on the head, 10 on the desk and 10 on the base.
  - All the activity is between 2.9 s and 33.3 s, with no pause long enough to tell the three groups apart; after that only a few small disturbances (165 to 290 mg).
  - Counting jumps between consecutive samples: 22 knocks over 1 g, 33 over 0.5 g, 49 over 0.3 g. Most strong knocks are followed 0.3 to 0.5 s later by a smaller one of about 450 mg on the X axis, probably the loose board swinging back.
  - **The sensor's detector fired 15 times**, each time on a strong knock (0.76 to 2.7 g). **It did not fire on about as many knocks of the same size**, including some of the largest (2.6 g at 6.9 s, 2.5 g at 22.4 s) and all four strong ones in the first five seconds. So with the threshold at 0.5 g, the misses are not about the threshold.
  - Not explained. First suspect: the detector's timing windows. At 52 Hz the shock window is 77 ms and a knock that keeps the signal over the threshold longer is rejected; the head and the loose board ring. A tap is also only one or two samples wide at 52 Hz, so a recording at 416 Hz is needed to see its shape. This is what the offline simulator is for.
- **For the next recordings:** one recording per kind of knock (or clear pauses), named after what was done, and at 416 Hz when the shape matters.

## Head taps against table taps, with a clean boundary (2026-12-22, bench, version `0x0000000B`)

Same caveat as above: bench set-up, not the closed lamp. Two 30 s recordings at 52 Hz, each cued by a colour change of the light (warm: 10 taps on the head; cold: 10 taps on the table). Files in `recordings/`; `tools/knocks.py` lists the knocks in a recording.

| | Head | Table |
|---|---|---|
| Knocks found (about 0.9 s apart) | 10, from 1.2 s to 9.6 s | 10, from 1.5 s to 9.0 s |
| Largest jump between two samples | 0.8 to 3.0 g, median about 1.6 g | 0.9 to 2.9 g, median about 1.4 g |
| Time the signal stays over 0.5 g around the knock | about 170 to 270 ms (one of 57 ms) | about 40 to 100 ms (one of 173 ms) |
| Detected by the sensor (threshold 0.5 g) | 6 of 10 | 5 of 10 |

- **In this set-up a tap on the table is as strong at the sensor as a tap on the head**, so size alone would not tell them apart here. The lamp lay open on the table with the board loose, which is about the worst case for this.
- **What differs is how long the disturbance lasts**: the head rings for about a fifth of a second, a table knock is over in well under a tenth.
- **The detector caught about half of each**, again unrelated to size (it missed head taps of 1.8 and 2.6 g and table taps of 2.3 g). Still unexplained; the simulator and a recording at 416 Hz are the next steps for that.
- The head recording also has a 1.7 g disturbance at 19.4 s, ten seconds after the last tap, not detected; probably the lamp being handled.

## Head taps at 416 Hz: the sensor's tap detector is the unreliable part (2026-12-22, bench)

Two 10 s recordings at 416 Hz, ten taps on the head each, cued by the light (files in `recordings/`). At this rate the detector ran with a 38 ms shock window and a 9.6 ms quiet window, threshold 0.5 g.

| Recording | Firmware | Taps in the data | Detector marks |
|---|---|---|---|
| first | `0x0000000B` | 10, about 0.8 s apart, peak slope 0.7 to 1.4 g | 2 (the first two taps) |
| second | `0x0000000C` | 10, peak slope 0.7 to 1.5 g | 1 (the ninth tap) |

("Slope" here is half the difference between consecutive samples, the quantity the sensor's tap function is described as using; the earlier 52 Hz tables give the full difference.)

- **Tap shape:** a jolt followed by ringing in which the slope keeps crossing the 0.5 g threshold, sample by sample, for anything from 7 ms to 150 ms.
- **A wrong turn, recorded so it is not repeated:** between the two recordings I suspected my own code. A recording empties the sensor's buffer every 100 ms and the tap check runs every 100 ms, and the check is skipped while the main code uses the sensor, so I thought the tap flag was going unread. `0x0000000C` has the main loop redo a skipped check. **The second recording was no better (1 of 10), so that was not the cause.** The change is kept, since a skipped check should be redone anyway.
- **What the evidence now says:** the sensor's tap detector itself rejects most of these taps, more of them at 416 Hz (1 or 2 of 10) than at 52 Hz (5 or 6 of 10). That matches the user's very first report, at 416 Hz: taps "work, but not very reliably". Likely mechanism, not proven: the detector wants one clean jolt that falls back under the threshold within the shock window and stays there through the quiet window; a ringing head re-crosses the threshold and the event is discarded. Lower rates smooth the ringing, which would explain why 52 Hz does better.
- **Ideas, none tried:** a threshold above the ringing but under the main jolt; the sensor's simpler wake-up function (a plain slope threshold with a minimum duration, no shock or quiet rules), with the lamp telling head from table itself from the buffered samples around the event (the head rings for about 0.2 s, a table knock for well under 0.1 s); marks from both detectors in one recording, to compare them on the same taps.

## The sensor was not holding its flags; wake-up detector compared with the tap detector (2026-12-22, bench)

Bench set-up, same caveat as above. Four 30 s recordings at 52 Hz, about ten taps each (head, table), files in `recordings/`. From `0x0000000D` the sensor's wake-up detector runs next to its tap detector at the same threshold (0.5 g of slope, which is a 1 g jump between two samples) and recordings mark both (mark kind 1 = wake-up; `wake` column in the CSV).

**Finding: without an event routed to an interrupt pin, the sensor does not hold ("latch") the event flag until it is read**, although `TAP_CFG` asks for it (LIR bit). The lamp's check every 100 ms then only sees an event that is in progress at that instant. Evidence:

| | `0x0000000D`: nothing routed | `0x0000000E`: `MD1_CFG` = 0x60 (single tap and wake-up to INT1; the pin is not connected) |
|---|---|---|
| Knocks with a jump over 1 g (the wake-up detector must fire) | 14 | 13 |
| Wake-up seen | 7 | 11 |
| Delay from the knock to the mark | 19 ms in 5 of 7 | spread from 19 to 96 ms |
| Tap detector fired on those knocks | 7 | 7 |

- Before the change the tap detector fired on five knocks where no wake-up was seen, which cannot happen if both flags are held.
- The spread of delays after the change is what a held flag read every 100 ms looks like.
- The two knocks still missed by the wake-up detector were a single sample over the limit each (jumps of 1.06 g and 1.37 g); not explained, possibly the sensor's internal slope differing from the recorded samples.
- This also explains the 416 Hz results (1 or 2 taps of 10): an unheld event is eight times shorter there. **All detection counts before `0x0000000E` in this log are affected**, including the user's first impression that taps work "not very reliably", and every "taps work" on the battery measurements was with this fault present.
- ST documentation found on this is inconclusive (forum threads describe the symptom; none states the rule). Recorded as measured, not as documented.

**Tap detector against wake-up detector, flags held:** on the 13 strong knocks the wake-up detector saw 11, the tap detector 7 (head 3 of 7, table 4 of 6). So the tap detector does reject real taps on this ringing lamp, and it does not reject table knocks. The wake-up detector plus a decision in the lamp's own code remains the plan.

Also seen: this run's taps were lighter; about a third of them stayed under the 1 g jump and neither detector can see those at this threshold. The threshold is the first thing to tune on the assembled lamp.

## The lamp acts on the wake-up detector (2026-12-22, version `0x0000000F`)

- A tap is now any jolt over the threshold (the sensor's wake-up detector), followed by a hold-off of 500 ms in which further jolts are ignored, because the lamp rings. The sensor's tap detector still runs and can be selected instead.
- New device functions for rule programs: 8 = detector (1 wake-up, default; 0 the sensor's tap detector), 9 = hold-off in ms (100..3000, 0 = default). `rules/lib/lamp.h`: `lamp_tap_detector()`, `lamp_tap_holdoff_ms()`. Both go back to the defaults when the program is replaced.
- Recordings have a third kind of mark, 2 = the lamp acted on it as a tap (`acted` column in the CSV, and in `tools/knocks.py`). Snapshots are triggered by the detector in use.
- **Tested:** a still recording has no marks of any kind. **User on the bench:** "this works much better than it did before". No recording of taps was made with this version, so no counts.
- **Not done:** telling head taps from table knocks in the lamp's code. It needs the sensor's buffer running all the time (current not measured), and the bench recordings disagree on how well the length of the ringing separates the two. A strong table knock toggles the lamp, as before.
- Not tested: detector selection and hold-off setting from a program, snapshots with the new trigger.

## Current with the wake-up detector and with the sample buffer running (2026-12-22, battery build `0x0000000F`)

User's multimeter in series with the cell, 20 mA range, light off, lamp joined to the bench network, 52 Hz, check every 100 ms, antenna gated.

| State | Reading |
|---|---|
| Wake-up detector in use, events routed to INT1, buffer off | 0.12 to 0.3 mA (twice) |
| The same with the sensor's sample buffer (FIFO) running, i.e. snapshots on | 0.12 to 0.3 mA |

- No difference from `0x00000009` (0.12 to 0.36 mA): neither the detector change, nor the pin routing, nor the running buffer shows at this meter's resolution. The buffer state was read back before and after the reading (on both times, no restart in between).
- Not measured: the current while the lamp reads the buffer (after an event, or during a recording).
- **An invalid reading and an unplanned test:** on the first attempt the meter lead was held by hand and the lamp kept restarting (uptime 7 s, buffer setting lost, jumps to about 2 mA on the meter). Five of those restarts in a row were taken as the erase gesture: the lamp left the network and lost its rule program. With joining open on the bench it joined again at the next power-up, and the demo program was loaded again. So erase and rejoin work, and **a poor battery contact can erase the lamp**: the gesture counts any five power-ups that each last under 5 s, with no lower limit, so a contact that chatters for a fraction of a second completes it. Possible hardening, not decided: count a power-up only if it lasted at least a few hundred milliseconds.

## Version `0x00000010`: erase gesture needs 250 ms of on-time; a rule program can judge a jolt from raw samples; third review (2026-12-22)

**Erase gesture.** A power-up is counted only once the lamp has been on for 250 ms (`CYCLE_MIN_MS`, counted from the application's start, so a little more in real time). The fifth one marks the erase and restarts; the erase then runs from a clean start (the path of an interrupted erase). User's decision after a chattering meter lead erased the lamp. **Not tested yet.**

**Jolts judged by a rule program (user's decision: raw samples first, compress once the algorithm is known).**
- `lamp_jolt_window(ms)` (device function 10): after each jolt the lamp waits `ms` (20..2000), fetches the sensor's buffer and raises `H2_EV_JOLT` (19, source button 0) with the number of samples in the window: the latest samples, at most 128. `lamp_jolt_sample(i, axis)` (11) gives one in mg, `lamp_jolt_rate()` (12) the rate. Return 0 = a tap (`H2_EV_SINGLE` follows), 1 = ignored. While this is on the sensor's buffer runs all the time, and the lamp reacts `ms` later.
- Instruction budget per event on the lamp: 60,000 (`H2_RULES_BUDGET_INSTRUCTIONS` in `h2_variant.h`; the switches keep 4,000). The watchdog is fed at the start of each event when the budget is raised. Device functions that only read (2, 11, 12) do not count against the 16 actions per event (`h2_rules_host_device_reads_only`).
- Recordings: mark kind 3 = a program judged the jolt and ignored it (`taken` column).
- `rules/examples/lamp_tap_filter.c` (2,288 bytes): the demo's steps plus a filter that counts "busy" samples (jump over a level) in the part of the window that belongs to the jolt. Limits and the last jolt's measurements are public variables: 6 wait ms, 7 busy level mg, 8 and 9 busy samples at least / at most (0 = no limit; both 0 at start, so it only measures), 10 last peak, 11 last busy, 12 samples looked at, 13 tap or not, 14 jolts judged.

**Third independent review** (changes since `1a39a72`). No path found that leaves a closed lamp unrecoverable. Findings and what was done:

| Finding | Status |
|---|---|
| Sample reads counted as actions (16 per event): a program got about 5 samples, then -1 | Fixed (see above) |
| Window stale after the sensor was set up again (buffer not restarted), or when the read fails | Fixed: buffer restarted in the status path and at the end of a record; no new samples = empty window, buffer restarted; the example program lets a jolt pass if it gets fewer than 8 samples |
| Reading a full or overrun buffer never exercised; count may wrap, x/y/z may lose alignment | `lamp_hw_fifo_read` now uses the pattern registers to realign and takes "count 0 but not empty and full/overrun" as full. Tested once, see below |
| Several long events in one pass against the 8 s watchdog | Watchdog fed per event |
| A failed set-up in `tap_apply()` left taps dead | Retries at the back-off pace |
| Stale wake-up byte after a failed read | Cleared |
| Rate left wrong if a program is replaced during a recording at another rate | Not fixed (narrow; a restart clears it) |
| The gesture now needs the main loop alive at 250 ms: with a hang earlier than that, quick power cycles do not count; leave the lamp on for about 32 s (four watchdog resets) to reach safe mode, where the gesture works | Known, accepted |
| Erase with a weak cell: the blink can brown out and repeat | Not fixed (was there before) |
| Hold-off starts at the jolt, also for a jolt the program ignores (a real tap within 500 ms of a table knock is lost) | Known |

**Tested (bench build, user tapping the head, program measuring only):** five jolts read back from the public variables: peak 1253 to 3255 mg, 15 to 20 busy samples of 28 looked at, all counted as taps, no program faults. The first of them came after the buffer had run untouched for about 40 s (so it was full), and its values were as plausible as the rest. The lamp stepped as with the demo.
**Also checked:** `h2_dimmer` and `h2_switch` still build from this tree.
**Not tested:** the gesture; limits set (a jolt actually ignored); table knocks through the program; snapshots; the window at other rates; current while the program judges.

**Erase gesture with the 250 ms rule, battery build `0x00000010`, on the cell (user):** five deliberate power cycles: amber blinks, then the two white pulses of the join; the lamp was back on the bench network (joining was open) with the rule program gone and the settings store at 2160 bytes. **The user counted two amber blinks, the pattern has three**: not explained (the first may be lost to the restart, or miscounted). A power-up shorter than 250 ms was not tried. Afterwards `lamp_tap_filter` was loaded again, measuring only.

**State of lamp 1 for assembly:** battery build `0x00000010`, on the bench network, `lamp_tap_filter` running with no limits (every jolt is a tap, 300 ms after it), snapshots off.

## First recordings with the board glued in (2026-12-22, lamp 1, battery build `0x00000010`, top off)

Files `recordings/2026-12-22_glued_head_10taps_52hz.csv` and `..._glued_desk_11knocks_52hz.csv` (52 Hz, sensor threshold 500 mg, `lamp_tap_filter` measuring only).

| | 10 taps on the head | 11 knocks on the desk |
|---|---|---|
| Largest jump between two samples | 0.5 to 3.6 g, mostly on Z | 0.5 to 2.1 g, mostly on Z |
| Signal disturbed (jump over 200 mg) for | 365 to 712 ms | 39 to 77 ms, one of 404 ms |
| Busy samples as the program counts them (jump over 100 mg, 28 samples) | 16 to 24 | 3 to 7, one of 22 |
| Over the sensor threshold (1 g jump) | 6 | 7 |
| Lamp acted | 6 | 4 |

- **With the board glued, the length of the ringing separates head from desk clearly**; size does not. One desk knock of eleven looked like a head tap (not explained; it may have shaken the lamp).
- Four of the ten head taps were too light for the threshold. About 0.5 s after each head tap there is a rebound of 0.3 to 0.5 g.
- The wake-up detector saw 4 of the 7 strong desk knocks; the three it missed were a single sample over the limit (seen before with single-sample knocks; not explained).
- `lamp_tap_filter` got first limits from this (threshold 250 mg, busy level 100 mg, at least 10 busy samples, hold-off 700 ms). Replayed offline on the same recordings: 10 of 10 head taps pass, 8 of 9 desk knocks rejected. **Tried by the user on the lamp: "this clearly needs more tuning"** (no details or recording yet). So the limits are not right; the next step is a recording with the filter active, to see what it decided against what the user did.
- For now the lamp runs `rules/examples/lamp_toggle.c` at the user's request: a tap toggles between off and both colours at full (354 mireds, level 254), no filter, default threshold, hold-off 700 ms.

## Version `0x00000011`: hourly battery report, cell voltage in mV; lamp 1 closed; overnight log started (2026-12-22)

- **Why:** the bench Home Assistant had two battery values for the whole day, both from direct reads. The lamp only reports a change of 2 % or more with the LEDs off, and the reporting set-up the hub makes at pairing is lost with an erase. (The measurement itself was fine: 4.0 V, 84.5 %.)
- **Hourly report:** once an hour (the first two minutes after start) the lamp sends battery voltage and percentage to the hub as a plain attribute report, whether they changed or not. **Confirmed an hour later** with `zigpy.zcl` debug logging: at 20:48:30 UTC the hub received the lamp's own frame (`18 30 0a 20 00 20 28 21 00 20 aa`: 4.0 V, 85 %), about 61 minutes after the start. A minute earlier (20:47:30) it also received a report from the stack's reporting (frame control `08`, 82.5 %), so the reporting set-up redone by ZHA's reconfigure is in place too. **Those two values, 82.5 % and 85 % a minute apart, are reading noise** (about +-8 mV is +-1.2 % on this part of the curve) getting through the 2 % step: the percentage needs smoothing over several minutes.
- **Cell voltage in mV:** attribute 0xFFD5 on 0xFCC0 (`lamp_battery_mv` in the quirk), the mean of eight readings. Three reads in a row gave 3989, 3982, 3997 mV, so single reads scatter by about +-8 mV.
- **Delivered by Zigbee update** to the closed lamp (battery build; this code never ran over USB): 0x10 -> 0x11 in 15.5 minutes, lamp back on the network, `lamp_tap_filter` still running, no faults.
- **Lamp 1 is closed** (board hot-glued in the head, full case). Signal at the bench dongle about -61 dBm, link quality about 200, the same place as during the tests. While it was being moved around during assembly it read -94 to -96 dBm and rejoined once.
- **Overnight log:** `tools/battery_log.sh` writes `recordings/2026-12-22_overnight_battery_log.csv`, one line per 10 minutes (cell mV, standard battery attributes, uptime, light state, link). What it can show: at the measured idle current (0.12 to 0.3 mA) ten hours are 2 to 3 mAh of 1200, a millivolt or two, less than the scatter of one reading. So it cannot give a consumption figure; it shows whether something is badly wrong (a few mA would be several percent) and whether the lamp restarted (uptime).
- Two compiler warnings in the battery build (unused variables that only the bench build prints): harmless, not cleaned up.

**Result of the log (lamp 1 closed, light off the whole time, 2026-12-22 19:48 to 2026-12-23 17:05 UTC, 21.3 h, 128 lines, none missing):**
- Cell voltage (mean of 8 readings per line): 3971 to 4000 mV, scatter about 6 mV around the fitted line, **trend -0.13 +- 0.09 mV per hour**, about 3 mV in all.
- No restart (uptime unbroken), signal -61 to -63 dBm.
- With the firmware's generic curve (0.15 % per mV here) that is about 0.4 % of 1200 mAh, 5 mAh, an average of about 0.2 mA (0.1 to 0.4 with the uncertainty of the trend). Consistent with the meter readings (0.12 to 0.3 mA); a consistency check, not a measurement: the curve is not calibrated for this cell and the logger's reads add a little.
- **The standard battery percentage is noisy:** 118 of the 128 direct reads gave 84.5 or 85 %, the other ten 71.5 to 81.5 %. Those are single low voltage readings (the attribute is set from one reading a minute); they reached the hub as reports and showed as dips in the Home Assistant graph (the user saw 79 %).

**Light on for 48.6 minutes (2026-12-23 17:10:10 to 17:58:45 UTC, full brightness, warm = amber LEDs only; `recordings/2026-12-23_light_on_battery_log.csv`, a line every 2 minutes):**
- Under load the reading was 3785 mV at the start and about 3755 mV at the end: **the cell reads about 200 mV lower as soon as the light is on** (3988 mV five minutes before). That is a lot for this current; the wires through the neck and the switch are the suspects. It matters for the low-battery cutoff, which is measured under load.
- At rest again: 3954 mV after one minute, 3968 to 3977 mV from 3 to 20 minutes after (mean of the last five lines 3974 mV), against about 3990 mV before. **Drop about 16 mV.**
- With the generic curve that is about 2.5 % of 1200 mAh, 30 mAh, or roughly 37 mA for the amber channel at full. A rough figure: the curve is not this cell's, and the cell may still have been recovering. A meter reading at full warm would settle it (the 128 mA measured earlier was "100 %" with the colour not noted).
- The percentage reported to the hub stayed at 85 % while the light was on (no updates with the LEDs lit, as designed) and read 79.5 to 81.5 % afterwards.

**Decided with the user for the next update (after the overnight log), not built yet:**
- Detect the XIAO's own USB (the USB-to-serial chip is only powered from USB and should hold the console RX line, PA09, high; to be verified on the lamp). While it is plugged in: no battery reports (hold the last value), Basic PowerSource = mains, and a "USB power" flag readable over Zigbee, as a binary sensor in the quirk. The base charger is left alone: values during charging are skewed anyway (user).
- Smooth the battery percentage (see above).

## Version `0x00000012`: USB detection, mains while on USB, battery level from the highest readings (2026-12-23)

**Why the battery level jumped.** Reads of the cell voltage 50 minutes after the light test: 3957, 3976, 3975, 3937, 3979 mV, each already the mean of eight. Three agree within 4 mV, two are 20 and 40 mV low. Low readings are never matched by high ones. Likely cause (not proven): current through the lamp's wiring while the radio sends pulls the voltage at the board down, the same resistance that gives 200 mV of sag with the LEDs on; a read over Zigbee comes with radio activity. So the best estimate is the highest reading, not the mean.

**What the version does:**
- `lamp_hw_usb_present()`: the console receive line (PA09) is switched on with a pull-down for 200 us once a minute and read. The XIAO's USB-to-serial chip is only powered from USB and should hold the line high. **Not verified on hardware.** A bench build always reads "USB" (the console's pull-up), so this can only be tried with a battery build.
- While USB is in, and for 5 minutes after: no battery level updates and no hourly battery report; Basic PowerSource = mains (0x01), otherwise battery (0x03); attribute 0xFFD6 on 0xFCC0 (`lamp_usb_power`, a "USB power" binary sensor in the quirk) is reported on change and every hour. Only the XIAO's own socket: the base charger is not seen and left alone (user's decision).
- Battery: each minute's reading is the highest of four taken 5 ms apart; the level for the hub is the highest of the last five minutes with the light off and USB out (at least three). The hourly report waits for a level from the current stretch at rest, so nothing from before the light or USB was on goes out. 0xFFD5 returns the settled value. No repeated writes at 0 % or 100 %.
- The low-battery cutoff uses the highest-of-four reading too.

**Fourth review (this change only).** Nothing found that can hang, loop, block an update or drain the cell. Findings:

| Finding | Status |
|---|---|
| After USB (or the light) the old level was sent at once and the hourly timer reset, so the hub could be wrong for up to an hour | Fixed (`battery_level_fresh`) |
| The USB state was sent once on change and could be lost (not joined, message lost) | Fixed: sent again every hour and as soon as the lamp is on the network |
| At 0 % or 100 % the attributes were written every minute; with the stack's default reporting that is a report a minute (was there before) | Fixed |
| A false "USB present" cannot be ruled out without hardware; it would stop battery levels and show mains, nothing else; way out is another update | Open: to be checked on the lamp |
| Bench build always reads "USB" | Noted in the code |
| If the quirk with the new sensor is loaded while the lamp still runs 0x11, the read of 0xFFD6 fails and the entity may stay missing | Order: update the lamp first, then the quirk |
| Cutoff at partial brightness comes a little later than before (the highest of four leans to the unloaded value); never later than a true 3.2 V if readings are only ever low | Accepted |

**Not tested:** everything in this version; it has not run on hardware.

## The update to `0x00000012` over Zigbee failed and left the lamp in a restart loop (2026-12-23)

**What happened.** The download ran to 99.84 % (178,400 of 178,682 bytes, 19:16:38 UTC), then the lamp announced itself on the network again (19:16:49) and from then on restarted every 39.6 s. The hub's update entity went to "unknown".

**What the loop was** (from the SDK's `ota-client.c` and the messages on the air): the lamp still ran `0x11`. At each start its update client found "a fully downloaded file" of another version in storage, sent `upgrade_end` ten times 3.25 s apart, got no answer (the hub's update session had ended), and then installed anyway (`UPGRADE_AFTER_TIMEOUT`): `sl_util_af_slot_manager_boot_slot(0)`, restart into the bootloader, which did not install, back into `0x11`. Reset cause each time 0x0600. Answering `upgrade_end` by hand (`zha.issue_zigbee_cluster_command`, command 7) changed nothing, as expected: it only starts the same install sooner.

**Why the bootloader did not install: the stored image is incomplete.** Flash read out over USB (`dumps/lamp_stuck_0x11_with_0x12_in_slot/`, two reads identical). The slot holds the GBL from offset 0 and the OTA header in its last page. Compared with the built GBL (178,620 bytes): identical up to offset 0x2B8A2 (178,338), then two zero bytes and erased flash: **the last 282 bytes were never written.** That is exactly where the hub's progress log stops. The update file itself is fine (valid GBL, identical to the build).

**Not explained:**
- why the last 282 bytes did not arrive or were not written (a restart of the lamp at that moment? the reset history had been overwritten by the loop);
- why the client then took the file for complete. The earlier updates (v2 to v3, `0x10` to `0x11`) went through; whether each of them went into a freshly erased slot is not known.

**Way out taken:** USB (the user took the top off): `0x12` battery build flashed with `flash_app.sh`. The client now finds the stored file to be the running version, sent `QueryNextImage` with version 18, and the loop is over. Rule program and network kept.

**Consequences:**
- **Do not update lamps over Zigbee until this is understood**, or at least until the firmware checks the stored image itself before handing it to the bootloader (`bootloader_verifyImage`) and drops it if it is bad. Without USB the only ways out of this loop would have been the erase gesture (if the update state is in the settings store, not checked) or aborting the client from the hub with a Default Response to `upgrade_end` carrying an error status (seen in the SDK source, not tried; ZHA has no service for it).
- A crash or loop with more than 10 s between restarts never reaches safe mode (known from the first review); this was such a loop.
- While it lasted (about 30 minutes) the lamp was awake and on the radio most of the time.

**First results for `0x12` on USB:** the hub received "USB power 1" 5 s after the start; Basic PowerSource reads mains; the battery level in Home Assistant stays at the last value (82.5 %); `lamp_tap_filter` running, no faults. Still to check: unplugged (USB power off, battery level back after about 8 minutes).

**Unplugged (2026-12-23 19:50 UTC):** taking the USB out restarted the lamp (the XIAO had been fed from it). "USB power" went off at 19:50:15, PowerSource back to battery, and about three minutes after the start a level arrived (83 %, was 82.5 % before). So after a restart the wait is the three minutes of the window, not the five of the USB settle time, because the settle time is not kept across a restart.
**Defect found:** until the first level exists the battery attributes are 0, and a read in that time gives 0 %. The battery logger did exactly that 43 s after the restart and Home Assistant showed 0 % for three minutes (the user saw it). To fix: set the attributes to "unknown" (0xFF) at start. Needs a build flashed over USB.
**Second overnight log started** (`recordings/2026-12-23_overnight_battery_log_fw12.csv`, a line per 10 minutes), now with the settled voltage of `0x12`.

**Result after 10.9 hours (to 2026-12-24 06:54 UTC; 66 lines after the first, none missing; light off, USB out):**
- Settled voltage 3985 to 3990 mV, scatter 1.4 mV (the night before, with the mean of eight: 6.4 mV). Standard battery level 82.5 % in every line and one single state in Home Assistant's history for the whole night (the night before: 10 of 128 reads dipped by up to 13 %). **Taking the highest reading works.**
- No restart (uptime 11.1 h), signal -54 to -56 dBm.
- Trend +0.12 +- 0.05 mV per hour, about 1 mV in all: upward, so no consumption figure can be taken from it. Not explained; candidates are recovery after the 49-minute light test a few hours earlier, room temperature, or chance (two standard errors). The first night's trend was the same size the other way. Both nights only say: the idle drain is too small for this method. The meter readings (0.12 to 0.3 mA) stay the best figures.
- **The user disconnects the cell whenever the XIAO's USB is plugged in** (to avoid feeding back). So on USB the lamp never measures the cell: the 4035 mV read on USB was the XIAO's charger output without a battery, and nothing was charged. (An earlier note in the conversation assumed the cell had been charged a little; it had not.) This also explains the restart at unplugging.

## A day on the desk with `0x12` and `lamp_tap_filter` (2026-12-24)

- **False triggers.** At 10:18 UTC the lamp took at least four jolts as taps within 20 s (Home Assistant: on, off, on) and stayed on the night setting for ten hours, unnoticed in daylight. The user's guess: children jumping in the flat above. At about 20:20 the user sat down at the desk and the lamp stepped from night to reading: the program's record of that jolt was peak 614 mg, 20 busy samples of 28, well over its limit of 10. 11 jolts were judged in 24.5 h. So the ringing-length filter does not keep out a desk or floor that shakes the whole lamp.
- **Battery over that day** (log `recordings/2026-12-23_overnight_battery_log_fw12.csv`): at rest before, 3988 mV and 82.5 %. During the ten hours of night light the reading fell steadily from 3986 to 3964 mV. After a few minutes on the reading setting and switching off (20:26), it settled at 3953 mV within 15 minutes and the lamp reported 76.5 %. **About 6 % of the cell (some 70 mAh by the generic curve) for ten hours of night light plus about six minutes at full**, which agrees with the meter figures (about 6 mA and about 128 mA). No restart in 25 hours; the battery level in Home Assistant changed only that once.
- **Snapshots work** (first use; switched on at 20:23). Five records downloaded at 21:07 (`recordings/2026-12-24_snapshots/`, 10,866 bytes in 57 s): one at 20:26:03 (the user switching off by tap: peak 968 mg, acted) and four between 21:06:46 and 21:06:53 (light on and off again within 6 s; what happened there is not known yet). Each has the samples before the jolt (up to 13.8 s), the detector marks and whether the lamp acted. Mark kind 3 (ignored by the program) has not occurred yet.
- User's view: apart from tuning the tap detection, the lamp is where it should be. Still open before it is closed for good (all need a flash over USB): check a downloaded image before installing it; battery attributes "unknown" until the first level; safe mode for restart loops slower than 10 s.

## Second day on the desk (2026-12-24 21:10 to 2026-12-25 19:50 UTC, `0x12`, `lamp_tap_filter`, snapshots on)

From the battery log (`recordings/2026-12-23_overnight_battery_log_fw12.csv`, 286 lines in all, ended 19:46), Home Assistant's history and the program's counters:
- **No restart**: uptime 48 hours at the end.
- **Light** (the user used the lamp): on 13:57:41 with two more off/on changes within three seconds, off/on again at 14:22 and 14:23, off 14:42:00; on 17:02:41, off 19:20:49. Which of these were intended taps is not known.
- **Jolts judged by the program: 43 since the start, 32 of them in this second day.** The last one: peak 683 mg, 2 busy samples, ignored. So the filter does reject short knocks.
- **Battery level reported:** 76.5 % after the first evening, 78.5 % from 02:27 (the cell still recovering five hours after the light; at rest it went from 3946 to 3955 mV), 74.5 % from 14:44 after 45 minutes of light. At 19:50, half an hour after two more hours of light: 3927 mV, the level not yet updated.
- Signal at the hub -76 to -80 dBm in the last hours (-55 dBm two days before); whether the lamp was moved is not known.
- **The snapshots of this day were lost by my mistake**: I cleared the lamp's store before downloading it, when I misread "another long soak" as a request to start a new run. A collector script for long runs was written on that occasion (`tools/snapshot_fetch.sh`: downloads and clears every 10 minutes when there is something); it ran for a few minutes only and collected nothing.

## USB session of 2026-12-25/26: the update path made safe, start-up values, USB detection (versions `0x13` to `0x18`)

Lamp 1 open, on the XIAO's USB with the cell disconnected (the user's practice), console recorded where a bench build ran. Final state: **battery build `0x00000018`, delivered over Zigbee to the lamp running from its cell.**

**The update path. Three faults, all in how the SDK's update client treats what is in storage:**

| Fault | Seen | Now |
|---|---|---|
| The client does not check an image's contents (no signature in use) and installs whatever it holds | `0x11` to `0x12`: an image missing its last 282 bytes, refused by the bootloader at every start, restart every 39 s | `sl_zigbee_af_ota_client_bootload_cb` uses `sl_util_af_slot_manager_verify_and_bootload_slot(0)` (the bootloader's own parser); a bad image is erased and the client goes back to asking |
| It remembers how far a download got in a value that is not reset: the console showed "Last offset downloaded: 0x0002C03E" (180,286) for a file of 178,682 bytes, also during a fresh download. After a restart in mid-download the file counts as complete | the same incident; why that download stopped at 99.84 % is still not known | at the first "network up" after a start, anything stored that is not the running version is dropped (`update_drop_stale_image`: `sl_zigbee_af_ota_storage_clear_temp_data_cb` and `bootloader_eraseStorageSlot`). After that the console shows "Last offset downloaded: 0x00000000". A download cut short by a restart starts again from nothing |
| It installs any complete stored image whose version differs from the running one, also an older one, after ten unanswered `upgrade_end` | `0x15` flashed over USB was replaced 38 s after its start by the `0x14` left in storage | the same drop at start. (This is what the H2 firmware's erase of the slot at every start is for.) |

Tests:
- `0x13` (bench) started with the damaged `0x12` image still in storage: "Upgrading anyway", "Beginning image verification", "the downloaded image was not installed (0x1), erasing it", "Querying Next Image". One start, no restart.
- Update over Zigbee `0x13` (bench) to `0x14` (battery): 15.5 minutes, "Custom verification passed", countdown, verification, installed.
- `0x16` (bench) flashed with `0x14` in storage: "dropping the stored image 0x00000014 (complete)", "No image found in storage", stayed on `0x16`.
- **Update over Zigbee `0x17` to `0x18`, both battery builds, lamp on its cell: 15.3 minutes, installed, lamp back with its program, reset history clean.** A first attempt failed at once on the hub ("Update was not successful: FAILURE"): it was started 20 s after the bench Home Assistant was restarted, before the lamp had rejoined. Wait for the lamp before starting an update.

**Start-up values.** Attribute writes in `sl_zigbee_af_main_init_cb` do not stick (the stack sets the start values afterwards): that is why the build marker always read back empty. They are now made in the first status tick (`start_attributes`): the build marker reads "battery" or "bench", and the battery percentage is 0xFF ("unknown", shown as unknown by ZHA) until there is a level. The first level after a start is given at once from one best-of-four reading if the light is off; later ones need the three minutes at rest.

**Safe mode:** a start is healthy after 60 s (was 10 s). Not exercised.

**USB detection: the board gives no sign of USB being plugged in.**
- The console receive line (PA09) is driven high by the USB chip only while a computer has the serial port open (shown by opening and closing the port: 0, 1, 0). Otherwise it floats: low with a pull-down, high with a pull-up (measured through the debug probe with USB in, and `0x17` on the cell read high with a pull-up too). So plugged in with the port closed looks the same as unplugged. Whether the USB chip is powered when the lamp runs from its cell is not known.
- The supply voltage is no help: with the cell disconnected the XIAO's charger output wanders (4032, 4113, 4199 mV seen, and one reading taken as "88 %").
- `0x18` reads the line with a pull-down again: "USB power" means "a computer is using the console". Never on when on the cell (checked: off, PowerSource battery, level 73.5 % three minutes after the update). On USB with the port closed the battery values are wrong until the lamp is back on its cell.
- A true signal needs hardware: the XIAO's 5 V pin through a divider to a spare input. Offered to the user together with leaving it or dropping the feature; **no decision yet.**
- Versions in between that were wrong: `0x12` to `0x14` (pull-down, as now, but believed to mean "USB in"), `0x15`/`0x16` (plus the supply voltage), `0x17` (pull-up: "USB" always, so no battery level at all).

**State of lamp 1:** open, on its cell, battery build `0x18`, bench network, `lamp_tap_filter` running, snapshots off (lost with the restarts), battery 73.5 %.

## Next steps

(Rewritten 2026-12-26; the earlier list had been overtaken.)

**Before lamp 1 goes onto the home network** (production: nothing there is changed without the user's go-ahead, step by step):
1. User's decisions: which rule program the lamp carries at home (`lamp_tap_filter` as it is, or the plain `lamp_toggle` until the filter is tuned); what to do about USB detection (leave, hardware, drop).
2. Home quirk: the home copy of `zha/h2_zigbee.py` is older (8 rule variables, no lamp). The repository version has to go to the home `/config/custom_zha_quirks/` and ZHA be reloaded, before the lamp joins, or the tap sensor switch, the USB sensor and the rule tools will not work. Check first that the newer file changes nothing for the H2 switches that are already there.
3. Moving the lamp: remove it from the bench ZHA or use the erase gesture (which also removes the rule program), open joining at home, power the lamp up. Then load the rule program through the home Home Assistant (`rules_zha.py` with `HA_URL`/`HA_TOKEN`).
4. Updates at home: the lamp's image has to be in the home `zigpy_ota` folder for an update to be offered. Start one only when the lamp is on the network and settled.
5. Wall switches: the lamp is a sleepy end device and does not hear group or broadcast commands, so a switch's rule program has to address it directly. Which switch, and what it should do, is the user's to say; the program is not written.

**After that, over Zigbee:**
- Tune the tap filter from snapshots (switch them on again after every restart; `tools/snapshot_fetch.sh` collects them). Consider a double tap as the "on" gesture: desk and floor shocks pass the ringing filter.
- The offline simulator of the filter against the recordings, if tuning by snapshots is not enough.

**Open in the firmware, none blocking:**
- Why the download of `0x12` stopped at 99.84 % (the lamp now recovers from it).
- No shutdown below the low-battery cutoff (idle draw goes on from an unprotected cell); the cutoff is measured under load and the wiring drops about 200 mV at full brightness.
- The sensor rate can stay wrong if a program is replaced during a recording at another rate.
- Two compiler warnings in the battery build (variables only the bench build uses).
- The H2 dimmer and switch were last built from this tree before the last changes to `common/h2_rules.c` (`h2_rules_host_device_reads_only`, the watchdog feed under `H2_RULES_BUDGET_INSTRUCTIONS`); build them again before either is flashed from this branch.

**Second lamp:** same wiring; flash bootloader and application over USB before closing, then everything else over Zigbee.

**Repository:** nothing on `feature/xiao-battery-lamp` has been pushed. The photos show the user's hands and home; ask before pushing.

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

## First run-down and first charge (2026-12-26)

- **Run down in a day of bench work.** 3916 mV in the morning; after two over-the-air updates (about 16 minutes each) and a few hundred test commands the cell read 3353 mV at rest, 5.5 %. The light stayed dark while the lamp went on answering and reporting "on" (low-battery guard, as designed). To the user it looked like a dead switch: **the lamp reports "on" while the guard holds the light off. Open.**
- **The base does not charge from a USB-C port with a C-to-C cable.** Plugged into a computer that way, the cell fell from 3388 to 3328 mV in eight minutes. On the base board no resistor reads 5.1 kΩ (`R1`, `R2` "152", `R3`, `R4` "101"), so the socket's configuration pins are most likely unconnected and a USB-C source supplies nothing. Read from photos, not measured.
- **With an A-to-C cable from a USB-A port it charges, with the base switch on:** 3870, 3882, 3941 mV over two and a half minutes, lamp on the network. So the charger is on the cell side of the switch, or at least works with it closed.
- The reading under charge is the charger's terminal voltage, not the state of charge. The reported percentage was still 5.5 at that point.

