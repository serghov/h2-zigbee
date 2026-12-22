#!/bin/bash
# Replace only the application on the lamp's XIAO MG24, through its onboard debug probe.
# The bootloader and the settings store (network, rule program, light state) are left alone,
# so the lamp stays on its network. For a blank or unknown chip use flash.sh instead.
#   flash_app.sh <application.bin>
set -u
. "$(dirname "$0")/common.sh"
require_xiao_probe
[ $# -ge 1 ] || { sed -n '2,5p' "$0"; exit 1; }
APP="$1"; WORK="$H2_DIR/flasher/work-lamp-app"; rm -rf "$WORK"; mkdir -p "$WORK"
python3 -I - "$APP" "$WORK" "$H2_DIR/flasher/stub.bin" <<'PY'
import sys
app, w, stub = sys.argv[1:4]
PAGE = 0x2000; APPBASE = 0x08006000; SLOT = 0x080C0000     # the update storage starts here
d = open(app, 'rb').read()
assert APPBASE + len(d) <= SLOT, "application too big"
with open(w + '/run.tcl', 'w') as f:
    f.write('fl_begin %s\n' % stub)
    for off in range(0, len(d), PAGE):
        a = APPBASE + off
        open('%s/p%08X.bin' % (w, a), 'wb').write(d[off:off+PAGE].ljust(PAGE, b'\xff'))
        f.write('fl_page 0x%08X %s/p%08X.bin\n' % (a, w, a))
print('pages to program: %d' % ((len(d) + PAGE - 1) // PAGE))
PY
out=$(timeout 300 openocd -f interface/cmsis-dap.cfg -f "$OCD_CFG" -f "$H2_DIR/flasher/flash.tcl" -c init -c "source $WORK/run.tcl" -c "reset run" -c shutdown 2>&1)
ok=$(echo "$out" | grep -c '^PAGE_OK'); want=$(grep -c '^fl_page' "$WORK/run.tcl")
echo "$out" | grep -E 'STUB_ERROR|STUB_TIMEOUT|MSC: Error|checksum mismatch|^Error' | head -5
if [ "$ok" -eq "$want" ]; then echo "application written and verified ($ok pages), device reset"; else echo "FAILED: $ok of $want pages"; exit 1; fi
