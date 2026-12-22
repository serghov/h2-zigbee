#!/bin/bash
# Log the lamp's cell voltage through the bench Home Assistant, one line every PERIOD seconds.
# usage: battery_log.sh <output.csv> [period_s, default 600] [ieee]
# Columns: UTC time, cell mV (mean of 8 readings on the lamp, attribute 0xFFD5), standard
# battery attributes (voltage in 100 mV, percent in half percent), lamp uptime in s, light
# state in Home Assistant, link quality and signal strength at the hub.
# Each line costs the lamp a few seconds of faster polling; at one line per 10 minutes that
# is small against its idle current, but it is not nothing.
OUT="$1"; PERIOD="${2:-600}"; IEEE="${3:-e4:0a:75:ff:fe:12:d8:6b}"
HA=/home/serg/build/aqara-h2-replacement-face/zigbee-test/ha
cd "$HA" || exit 1
rd() {  # cluster attribute [manufacturer json]
  timeout 30 ./ws.sh "{\"type\":\"zha/devices/clusters/attributes/value\",\"ieee\":\"$IEEE\",\"endpoint_id\":1,\"cluster_id\":$1,\"cluster_type\":\"in\",\"attribute\":$2$3}" 2>/dev/null | tail -1 | tr -d '"'
}
[ -s "$OUT" ] || echo "utc,cell_mv,volts_x10,half_percent,uptime_s,light,lqi,rssi" > "$OUT"
while :; do
  mv=$(rd 64704 65493 ',"manufacturer":4447')
  v=$(rd 1 32); p=$(rd 1 33)
  up=$(rd 64704 65492 ',"manufacturer":4447')
  light=$(timeout 15 ./ws.sh '{"type":"get_states"}' 2>/dev/null | tail -1 | python3 -I -c "
import sys,json
try:
    d=json.loads(sys.stdin.read())
    if isinstance(d,dict): d=d.get('result',d)
    print(next(s['state'] for s in d if s['entity_id']=='light.h2_zigbee_xiao_battery_lamp'))
except Exception: print('')" 2>/dev/null)
  link=$(timeout 15 ./ws.sh "{\"type\":\"zha/device\",\"ieee\":\"$IEEE\"}" 2>/dev/null | tail -1 | python3 -I -c "
import sys,json
try:
    d=json.loads(sys.stdin.read()); d=d.get('result',d); print('%s,%s'%(d.get('lqi'),d.get('rssi')))
except Exception: print(',')" 2>/dev/null)
  case "$mv" in *error*|*rror*) mv="";; esac
  case "$up" in *rror*) up="";; esac
  echo "$(date -u +%FT%T),$mv,$v,$p,$up,$light,$link" >> "$OUT"
  sleep "$PERIOD"
done
