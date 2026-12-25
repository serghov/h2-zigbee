#!/bin/bash
# Collect the lamp's snapshots during a long run: every PERIOD seconds ask how much is in its
# store, and if there is something, download it into <outdir> under a time-stamped name and
# clear the store. The lamp keeps snapshots in memory only and drops the oldest when the
# store is full, so without this a busy day overwrites itself.
# usage: snapshot_fetch.sh <outdir> [period_s, default 600] [ieee]
OUT="$1"; PERIOD="${2:-600}"; IEEE="${3:-e4:0a:75:ff:fe:12:d8:6b}"
HA=/home/serg/build/aqara-h2-replacement-face/zigbee-test/ha
mkdir -p "$OUT"; cd "$HA" || exit 1
C="docker compose exec -T -w /config/tools homeassistant python /config/tools/tap_capture.py $IEEE"
while :; do
  st=$(timeout 60 $C status 2>/dev/null | tail -1)
  bytes=$(echo "$st" | sed -n 's/.*, \([0-9]*\) bytes in the store.*/\1/p')
  case "$st" in *"state: idle"*) idle=1;; *) idle=0;; esac
  if [ -n "$bytes" ] && [ "$bytes" -gt 0 ] && [ $idle = 1 ]; then
    name="snap_$(date -u +%Y%m%dT%H%M%S)"
    if timeout 400 $C download -o "$name" >> "$OUT/fetch.log" 2>&1 && [ -s "config/tools/$name.bin" ]; then
      mv config/tools/${name}* "$OUT"/ 2>/dev/null
      timeout 60 $C clear >> "$OUT/fetch.log" 2>&1
      echo "$(date -u +%FT%T) fetched $bytes bytes as $name" >> "$OUT/fetch.log"
    else
      echo "$(date -u +%FT%T) download of $bytes bytes failed" >> "$OUT/fetch.log"
    fi
  fi
  case "$st" in *"snapshots off"*) echo "$(date -u +%FT%T) snapshots are off (lamp restarted?)" >> "$OUT/fetch.log";; esac
  sleep "$PERIOD"
done
