#!/bin/bash
# Flash the lamp's XIAO MG24 through its onboard debug probe, using <project>/flasher/flash.sh
# (erase, program and verify page by page). ALL of main flash is replaced.
#   flash.sh <bootloader.bin> <application.bin>     bootloader at 0x08000000, application at 0x08006000
#   flash.sh --full <flash-image.bin>               a complete 1536 KiB image, e.g. a dump from probe.sh
set -u
. "$(dirname "$0")/common.sh"
require_xiao_probe
[ $# -ge 2 ] || { sed -n '2,6p' "$0"; exit 1; }
WORK="$H2_DIR/flasher/work-lamp"
export PATH="$OCD_SHIM:$PATH"
if [ "$1" = "--full" ]; then exec "$H2_DIR/flasher/flash.sh" --full "$2" "$WORK"; fi
is_bootloader_image "$1" || { echo "$1 does not look like a bootloader image (.bin)"; exit 1; }
is_lamp_image "$2" || { echo "$2 does not look like a xiao_battery_lamp application (.bin)"; exit 1; }
exec "$H2_DIR/flasher/flash.sh" "$1" "$2" "$WORK"
