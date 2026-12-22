# xiao_battery_lamp

Zigbee firmware for a battery desk lamp converted to a Seeed XIAO MG24 Sense (EFR32MG24B220).
Hardware notes and the project log are in `RESEARCH.md`; photos in `pics/`.

Zigbee colour-temperature light, sleepy end device; a tap toggles it. Joins any network that is open for joining.
`./build.sh app` makes the battery build (no console, can sleep); `H2_BENCH=1 ./build.sh app` makes the bench build with the USB serial console. Build with `./build.sh gen bootloader app` (first time) or `./build.sh app`, flash with `tools/flash.sh bootloader/cmake_gcc/build/base/bootloader.bin cmake_gcc/build/base/xiao_battery_lamp.bin`.

## Tools

All of them work through the XIAO's own USB port. They use `../swd_flasher/openocd_efr32mg24.cfg`
and the flasher in the project folder above this repository (`<project>/flasher/flash.sh`).

    tools/probe.sh id                 # debug-port ID and lock state
    tools/probe.sh dump <name>        # verified flash dump into <project>/dumps/lamp_<name>/
    tools/probe.sh console            # serial output at 115200
    tools/probe.sh reset
    tools/flash.sh <bootloader.bin> <application.bin>
    tools/flash.sh --full <image.bin>
    tools/flash_app.sh <application.bin>   # application only; keeps network and rule program

The tools refuse to run unless exactly one XIAO MG24 is connected and no Pico debug probe is
plugged in.
