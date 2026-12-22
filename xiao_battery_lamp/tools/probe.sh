#!/bin/bash
# Read-only access to the lamp's XIAO MG24 through its onboard debug probe. Never writes flash.
#   probe.sh id              debug-port ID and debug-lock state
#   probe.sh dump <name>     main flash read twice and compared, plus user data and device info,
#                            into <project>/dumps/lamp_<name>/ (outside the git repository)
#   probe.sh console         print what the firmware sends on its serial port (115200), Ctrl-C to stop
#   probe.sh reset           restart the firmware
set -u
. "$(dirname "$0")/common.sh"
require_xiao_probe
case "${1:-id}" in
id)
    ocd -c init -c 'echo "DP IDCODE: [efr32mg24.dap dpreg 0]"' -c efr32_check_debug_lock -c shutdown 2>&1 \
        | grep -E 'IDCODE|LOCK_STATUS|Error|error' ;;
dump)
    OUT="$DUMP_DIR/lamp_${2:?name for the dump folder}"; mkdir -p "$OUT"
    ocd -c init -c "reset halt" \
        -c "dump_image $OUT/flash_a.bin 0x08000000 0x180000" \
        -c "dump_image $OUT/flash_b.bin 0x08000000 0x180000" \
        -c "catch {dump_image $OUT/userdata.bin 0x0FE00000 0x400}" \
        -c "catch {dump_image $OUT/devinfo.bin 0x0FE08000 0x400}" \
        -c resume -c shutdown >/dev/null 2>&1 || { echo "dump failed"; exit 1; }
    cmp -s "$OUT/flash_a.bin" "$OUT/flash_b.bin" && echo "OK: two reads match" || { echo "the two reads differ"; exit 1; }
    sha256sum "$OUT"/*.bin ;;
console)
    PORT=$(ls /dev/serial/by-id/*XIAO_MG24*CMSIS-DAP* 2>/dev/null | head -1)
    [ -n "$PORT" ] || { echo "serial port of the XIAO not found"; exit 1; }
    stty -F "$PORT" 115200 raw -echo && exec cat "$PORT" ;;
reset)
    ocd -c init -c "reset run" -c shutdown >/dev/null 2>&1 && echo "reset sent" ;;
*)  sed -n '2,8p' "$0"; exit 1 ;;
esac
