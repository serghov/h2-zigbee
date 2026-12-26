"""Upload a compiled rule program through ZHA (runs inside the Home Assistant container).
usage: rules_zha.py <ieee> info | erase | load <file.bpf> | download <file.bpf> | bindings | unbind <first> <last> <address tail> | wall 0|1   (wall: both relays in one message, a trial)
Needs the h2-zigbee quirk (attributes rules_control/rules_data/rules_info/rules_fault)."""
import asyncio, aiohttp, json, os, sys, time
# HA_URL / HA_TOKEN in the environment select another Home Assistant than the local one.
CL, MFG = 0xFCC0, 0x115F
CONTROL, DATA, INFO, FAULT = 0xFFC0, 0xFFC1, 0xFFC2, 0xFFC3
RESULTS = {0: 'ok', 1: 'nothing to commit', 2: 'incomplete', 3: 'refused by the verifier', 4: 'storage error: stored copy lost, old program runs until restart', 5: 'checksum mismatch',
           6: 'no room in the settings store, old program kept (value = bytes it would hold)'}

def crc16(data):
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc

async def main():
    ieee, mode = sys.argv[1], sys.argv[2]
    tok = os.environ.get('HA_TOKEN') or open('/config/tools/token').read().strip()
    url = os.environ.get('HA_URL', 'http://127.0.0.1:8123')
    async with aiohttp.ClientSession() as s, s.ws_connect(url + '/api/websocket') as ws:
        await ws.receive_json(); await ws.send_json({'type': 'auth', 'access_token': tok}); await ws.receive_json()
        n = 0
        async def call(msg):
            nonlocal n
            n += 1; msg['id'] = n
            await ws.send_json(msg)
            while True:
                r = await ws.receive_json()
                if r.get('id') == n and r.get('type') == 'result':
                    return r
        base = {'ieee': ieee, 'endpoint_id': 1, 'cluster_id': CL, 'cluster_type': 'in', 'manufacturer': MFG}
        async def read(attr):
            r = await call({'type': 'zha/devices/clusters/attributes/value', 'attribute': attr, **base})
            return int(r['result']) if r.get('success') and r['result'] not in (None, 'None') else None
        async def write(attr, value):
            r = await call({'type': 'call_service', 'domain': 'zha', 'service': 'set_zigbee_cluster_attribute',
                            'service_data': {'attribute': attr, 'value': value, **base}})
            return r.get('success', False)
        async def show():
            c, i, f = await read(CONTROL), await read(INFO), await read(FAULT)
            if None in (c, i, f):
                sys.exit('could not read the rule attributes')
            flags = c >> 24
            print('program: %s' % ('%d bytes, checksum %04x' % (i & 0xFFFF, i >> 16) if i else 'none'))
            print('state:   %s%s%s' % ('running' if flags & 1 else 'not running',
                                       ', upload in progress' if flags & 2 else '', ', safe mode' if flags & 4 else ''))
            print('last upload: %s (value %d)' % (RESULTS.get((c >> 16) & 0xFF, '?'), c & 0xFFFF))
            print('faults: %d, last code %d at instruction %d' % ((f >> 16) & 0xFF, f >> 24, f & 0xFFFF))
            d, l = await read(0xFFC4), await read(0xFFC8)
            rec = await read(0xFFCA)
            if d is not None:
                print('dropped: %d; settings store in use: %s' % (d & 0xFFFF, '%d bytes' % (d >> 16) if d >> 16 else 'not reported (firmware before 0x87)'))
            b = await read(0xFFC5)
            if b is not None:
                print('bindings: %d of %d entries: %d to the hub, %d to other devices, %d to groups'
                      % (((b >> 16) & 0xFF) + ((b >> 8) & 0xFF) + (b & 0xFF), b >> 24, (b >> 16) & 0xFF, (b >> 8) & 0xFF, b & 0xFF))
            if l is not None:
                fl = (l >> 8) & 0xFF
                print('relay link: answered %d, unanswered %d, last %s after %d tries, status %d%s' % ((l >> 16) & 0xFF, l >> 24,
                      'answered' if fl & 1 else 'NOT answered', (l >> 4) & 0xF, l & 0xF, ', both relays in one message' if fl & 8 else ''))
            if rec is not None:
                print('wall module: last heard %s ago; link recoveries %d, of which %d worked' % ('never' if (rec & 0xFFFF) == 0xFFFF else '%d s' % (rec & 0xFFFF), rec >> 24, (rec >> 16) & 0xFF))
            return c, i
        if mode == 'info':
            await show()
        elif mode == 'download':        # the installed program, read back from the device (firmware 0x8B+)
            i = await read(INFO)
            if not i:
                sys.exit('no program installed' if i == 0 else 'could not read the rule attributes')
            want, crc, blob = i & 0xFFFF, i >> 16, b''
            if not await write(CONTROL, 5 << 24):
                sys.exit('the firmware does not support reading the program back')
            while len(blob) < want:
                r = await call({'type': 'zha/devices/clusters/attributes/value', 'attribute': DATA, **base})
                try:
                    part = bytes.fromhex(str(r.get('result')))
                except ValueError:
                    part = b''
                if len(part) < 2 or (part[0] | (part[1] << 8)) != len(blob) or len(part) == 2:
                    if not await write(CONTROL, (5 << 24) | len(blob)):     # out of step: seek and ask again
                        sys.exit('read failed at offset %d' % len(blob))
                    continue
                blob += part[2:]
            if crc16(blob) != crc:
                sys.exit('checksum mismatch: read %04x, device says %04x' % (crc16(blob), crc))
            open(sys.argv[3], 'wb').write(blob)
            print('%d bytes read back, checksum %04x matches' % (len(blob), crc))
        elif mode == 'bindings':
            b = await read(0xFFC5)
            if b is None:
                sys.exit('this firmware does not show its binding table')
            print('%d entries in the table; %d to the hub, %d to other devices, %d to groups'
                  % (b >> 24, (b >> 16) & 0xFF, (b >> 8) & 0xFF, b & 0xFF))
            for i in range(b >> 24):
                if not await write(0xFFC5, i):
                    sys.exit('could not select entry %d' % i)
                x, y = await read(0xFFC6), await read(0xFFC7)
                if x is None or y is None or y == 0xFFFFFFFF or (y >> 24) == 0:
                    continue
                kind = {1: 'device', 3: 'group'}.get(y >> 24, 'type %d' % (y >> 24))
                to = ('group 0x%04x' % (y & 0xFFFF)) if (y >> 24) == 3 else \
                     ('..:%02x:%02x:%02x endpoint %d' % ((y >> 16) & 0xFF, (y >> 8) & 0xFF, y & 0xFF, (x >> 16) & 0xFF))
                print('%2d  from endpoint %3d  cluster 0x%04x  to %s %s' % (i, x >> 24, x & 0xFFFF, kind, to))
        elif mode == 'unbind':
            # Remove the entries first..last that point at the device whose long address ends in
            # <tail> (six hex digits, as "bindings" prints them). Never one to this network's hub.
            b = await read(0xFFC5)
            if b is None:
                sys.exit('this firmware does not show its binding table')
            first, last, tail = int(sys.argv[3]), int(sys.argv[4]), int(sys.argv[5].replace(':', ''), 16)
            if not 0 <= first <= last < (b >> 24):
                sys.exit('the table has entries 0..%d' % ((b >> 24) - 1))
            devs = (await call({'type': 'zha/devices'}))['result']
            hub = [d['ieee'] for d in devs if d.get('nwk') == 0][0]
            hub_tail = int(''.join(hub.split(':')[-3:]), 16)
            for i in range(first, last + 1):
                if not await write(0xFFC5, i):
                    sys.exit('could not select entry %d' % i)
                x, y = await read(0xFFC6), await read(0xFFC7)
                if x is None or y is None or y == 0xFFFFFFFF or (y >> 24) == 0:
                    print('%2d  empty, skipped' % i); continue
                if (y >> 24) == 1 and (y & 0xFFFFFF) == hub_tail:
                    print('%2d  points at the hub of this network: NOT removed' % i); continue
                if (y >> 24) != 1 or (y & 0xFFFFFF) != tail:
                    print('%2d  is not an entry to ..%06x: left alone' % (i, tail)); continue
                await write(0xFFC5, 0xDE000000 | i)
                await write(0xFFC5, i)                    # look again: is it gone?
                after = await read(0xFFC7)
                ok = after is not None and after != 0xFFFFFFFF and (after >> 24) == 0
                print('%2d  from endpoint %3d cluster 0x%04x to ..%06x: %s' % (i, x >> 24, x & 0xFFFF, y & 0xFFFFFF, 'removed' if ok else 'REFUSED'))
        elif mode == 'wall':
            print('wall:', 'ok' if await write(CONTROL, (4 << 24) | int(sys.argv[3])) else 'FAILED'); await show()
        elif mode == 'erase':
            print('erase:', 'ok' if await write(CONTROL, 3 << 24) else 'FAILED'); await show()
        else:
            blob = open(sys.argv[3], 'rb').read(); t0 = time.time()
            if not await write(CONTROL, (1 << 24) | len(blob)):
                sys.exit('begin refused')
            for off in range(0, len(blob), 48):
                if not await write(DATA, (bytes([off & 0xFF, off >> 8]) + blob[off:off + 48]).hex()):
                    sys.exit('data write failed at offset %d' % off)
            c = await read(CONTROL)
            if c is None or (c & 0xFFFF) != len(blob):
                sys.exit('device has %s of %d bytes' % (c and c & 0xFFFF, len(blob)))
            ok = await write(CONTROL, (2 << 24) | crc16(blob))
            print('%d bytes in %.1f s through ZHA: %s' % (len(blob), time.time() - t0, 'commit sent' if ok else 'commit FAILED'))
            c, i = await show()
            sys.exit(0 if i == ((crc16(blob) << 16) | len(blob)) and ((c >> 16) & 0xFF) == 0 else 1)
asyncio.run(main())
