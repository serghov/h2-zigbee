# Shared by the tools in this folder. Sourced, not run.
# Layout assumed: <project>/<h2-zigbee checkout>/xiao_battery_lamp/tools (this folder), <project>/flasher, <project>/dumps.
LAMP_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
REPO_DIR="$(cd "$LAMP_DIR/.." && pwd)"
H2_DIR="${H2_DIR:-$(cd "$REPO_DIR/.." && pwd)}"
OCD_CFG="$REPO_DIR/swd_flasher/openocd_efr32mg24.cfg"
DUMP_DIR="$H2_DIR/dumps"
XIAO_USB_ID="2886:0062"      # Seeed XIAO MG24 (Sense) onboard CMSIS-DAP
PICO_USB_ID="2e8a:000c"      # Raspberry Pi debugprobe, used for the H2 plates

# Refuse to run unless the only debug probe on this machine is a XIAO MG24. The flasher erases
# all of flash on whatever chip the probe reaches, so the wrong probe would wipe an H2 plate.
require_xiao_probe() {
    [ -f "$OCD_CFG" ] || { echo "OpenOCD config not found at $OCD_CFG"; exit 2; }
    local n; n=$(lsusb -d "$XIAO_USB_ID" | wc -l)
    [ "$n" -eq 1 ] || { echo "need exactly one XIAO MG24 on USB, found $n"; exit 2; }
    if lsusb -d "$PICO_USB_ID" >/dev/null 2>&1; then
        echo "a Pico debug probe is also plugged in; unplug it first"; exit 2
    fi
    # Pin OpenOCD to this XIAO by its USB serial number, so no other CMSIS-DAP probe on the
    # machine can be picked instead.
    local port; port=$(ls /dev/serial/by-id/*XIAO_MG24*CMSIS-DAP_* 2>/dev/null | head -1)
    XIAO_SERIAL=$(basename "${port:-}" | sed -n 's/.*CMSIS-DAP_\([0-9A-Fa-f]*\)-if.*/\1/p')
    [ -n "$XIAO_SERIAL" ] || { echo "could not read the XIAO's USB serial number"; exit 2; }
    # The project's flasher calls plain "openocd"; give it one that adds the serial number.
    OCD_SHIM="$H2_DIR/flasher/work-lamp-shim"; mkdir -p "$OCD_SHIM"
    printf '#!/bin/bash\nexec %q -c "adapter serial %s" "$@"\n' "$(command -v openocd)" "$XIAO_SERIAL" > "$OCD_SHIM/openocd"
    chmod +x "$OCD_SHIM/openocd"
}
ocd() { openocd -c "adapter serial $XIAO_SERIAL" -f interface/cmsis-dap.cfg -f "$OCD_CFG" "$@"; }
# Checks the start of an image file: a vector table with the stack pointer in RAM and the reset
# address between the two given flash addresses.
vectors_in() {
    python3 -I -c 'import struct, sys
sp, pc = struct.unpack("<II", open(sys.argv[1], "rb").read(8))
sys.exit(0 if 0x20000000 <= sp <= 0x20040000 and int(sys.argv[2], 16) <= pc < int(sys.argv[3], 16) else 1)' "$1" "$2" "$3"
}
# True if the file is a raw application image of this firmware: the model name is in it and it
# starts with a vector table in the application area. The .gbl and .ota files of a build
# contain the name too, but are not what goes into flash.
is_lamp_image() { [ -s "$1" ] && grep -q -a "xiao_battery_lamp" "$1" && vectors_in "$1" 0x08006000 0x080C0000; }
# True if the file starts like a bootloader for this chip.
is_bootloader_image() { [ -s "$1" ] && vectors_in "$1" 0x08000000 0x08006000; }
