"""Recordings of the battery lamp's motion sensor, through ZHA (runs inside the Home Assistant
container, like rules_zha.py). Needs the h2-zigbee quirk (attributes tap_capture_*).

usage: tap_capture.py <ieee> status
       tap_capture.py <ieee> record <seconds> [rate] [-o name]   rate: 416, 208, 104 or 52 (Hz); default: the rate in use
       tap_capture.py <ieee> download [-o name]                  fetch what is in the lamp's store (snapshots, or the last recording)
       tap_capture.py <ieee> snapshots on|off                    a snapshot at every detected tap
       tap_capture.py <ieee> clear

Writes <name>.bin (the store as read), and per record <name>_<n>.csv (t_s, x_mg, y_mg, z_mg, tap)
and prints a summary. Format of the store: xiao_battery_lamp/lamp_capture.h."""
import asyncio, aiohttp, json, os, struct, sys, time

CL, MFG = 0xFCC0, 0x115F
CONTROL, DATA, INFO, UPTIME = 0xFFD1, 0xFFD2, 0xFFD3, 0xFFD4
OP_RECORD, OP_STOP, OP_READ, OP_SNAPSHOTS, OP_CLEAR = 1, 2, 3, 4, 5
RATES = {416: 0, 208: 1, 104: 2, 52: 3}
STATES = {0: 'idle', 1: 'recording', 2: 'finishing a snapshot'}


def crc16(data):
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def parse(store):
    """Split the store into records: dicts with rate, uptime, samples [(x, y, z) in mg], marks."""
    records, pos = [], 0
    while pos + 20 <= len(store):
        magic, version, kind, rate, n, n_marks, threshold, check, flags, uptime, length, _ = struct.unpack_from('<2sBBHHBBBBIHH', store, pos)
        if magic != b'TP' or version != 1 or length < 20 or pos + length > len(store):
            raise ValueError('bad record at offset %d' % pos)
        raw = struct.unpack_from('<%dh' % (3 * n), store, pos + 20)
        samples = [tuple(round(v * 0.061, 1) for v in raw[3 * i:3 * i + 3]) for i in range(n)]
        marks = [struct.unpack_from('<HBB', store, pos + 20 + 6 * n + 4 * i) for i in range(n_marks)]
        records.append(dict(kind='snapshot' if kind else 'requested', rate=rate, threshold_mg=threshold * 62.5,
                            check_ms=check * 10, cut_short=bool(flags & 1), uptime_s=uptime, samples=samples, marks=marks))
        pos += length
    return records


async def main():
    args = sys.argv[1:]
    out = 'tap_capture'
    if '-o' in args:
        i = args.index('-o'); out = args[i + 1]; del args[i:i + 2]
    if len(args) < 2:
        sys.exit(__doc__)
    ieee, mode = args[0], args[1]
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

        async def read(attr, tries=3):
            for _ in range(tries):
                r = await call({'type': 'zha/devices/clusters/attributes/value', 'attribute': attr, **base})
                if r.get('success') and r['result'] not in (None, 'None'):
                    return r['result']
            return None

        async def read_int(attr):
            v = await read(attr)
            if v is None:
                sys.exit('the lamp did not answer (attribute 0x%04X)' % attr)
            return int(v)

        async def control(op, arg=0):
            r = await call({'type': 'call_service', 'domain': 'zha', 'service': 'set_zigbee_cluster_attribute',
                            'service_data': {'attribute': CONTROL, 'value': (op << 24) | arg, **base}})
            return r.get('success', False)

        async def status():
            c = await read_int(CONTROL)
            print('state: %s, snapshots %s, %d bytes in the store' % (STATES.get(c >> 24, '?'), 'on' if (c >> 16) & 1 else 'off', c & 0xFFFF))
            return c

        async def download():
            info = await read_int(INFO)
            length, want_crc = info & 0xFFFF, info >> 16
            uptime = await read_int(UPTIME)
            fetched = time.time()
            if length == 0:
                print('the store is empty'); return
            if not await control(OP_READ, 0):
                sys.exit('could not start reading')
            store, t0 = b'', time.time()
            while len(store) < length:
                v = await read(DATA)
                if v is None:
                    sys.exit('read failed at %d of %d bytes' % (len(store), length))
                chunk = bytes.fromhex(v)
                off = chunk[0] | (chunk[1] << 8)
                if off != len(store):                      # a repeated or lost read: set the position again
                    if not await control(OP_READ, len(store)):
                        sys.exit('could not continue reading at %d' % len(store))
                    continue
                if len(chunk) == 2:
                    break
                store += chunk[2:]
            ok = len(store) == length and crc16(store) == want_crc
            print('%d bytes in %.0f s, checksum %s' % (len(store), time.time() - t0, 'ok' if ok else 'MISMATCH'))
            open(out + '.bin', 'wb').write(store)
            if not ok:
                sys.exit('the data does not match its checksum; not written as CSV')
            for i, rec in enumerate(parse(store)):
                taps = {idx: src for idx, src, kind in rec['marks'] if kind == 0}
                wakes = {idx: src for idx, src, kind in rec['marks'] if kind == 1}
                acted = {idx: src for idx, src, kind in rec['marks'] if kind == 2}
                taken = {idx: src for idx, src, kind in rec['marks'] if kind == 3}
                when = time.strftime('%Y-%m-%d %H:%M:%S', time.localtime(fetched - (uptime - rec['uptime_s'])))
                name = '%s_%d.csv' % (out, i)
                with open(name, 'w') as f:
                    f.write('# %s record, taken about %s, %d Hz, tap threshold %.0f mg, tap check every %d ms%s\n'
                            % (rec['kind'], when, rec['rate'], rec['threshold_mg'], rec['check_ms'], ', CUT SHORT' if rec['cut_short'] else ''))
                    f.write('# tap and wake columns: the sensor\'s source byte where its tap detector, or its wake-up detector, was seen to have fired (late by up to the check interval)\n')
                    f.write('# acted column: where the lamp treated it as a tap; taken column: where a rule program judged the jolt and ignored it\n')
                    f.write('t_s,x_mg,y_mg,z_mg,tap,wake,acted,taken\n')
                    for k, (x, y, z) in enumerate(rec['samples']):
                        f.write('%.4f,%.1f,%.1f,%.1f,%s,%s,%s,%s\n' % (k / rec['rate'], x, y, z, ('0x%02X' % taps[k]) if k in taps else '', ('0x%02X' % wakes[k]) if k in wakes else '', ('0x%02X' % acted[k]) if k in acted else '', ('0x%02X' % taken[k]) if k in taken else ''))
                    for idx, src, kind in rec['marks']:
                        if idx >= len(rec['samples']):
                            f.write('# %s 0x%02X seen after the last sample\n' % (('tap', 'wake', 'acted', 'taken')[kind] if kind < 4 else 'mark', src))
                dur = len(rec['samples']) / rec['rate'] if rec['rate'] else 0
                print('  %s: %s, %s, %d samples = %.1f s at %d Hz, %d tap mark(s), %d wake mark(s), acted on %d, ignored by the program %d' % (name, rec['kind'], when, len(rec['samples']), dur, rec['rate'], len(taps), len(wakes), len(acted), len(taken)))

        if mode == 'status':
            await status()
        elif mode == 'record':
            seconds = int(args[2])
            rate = RATES[int(args[3])] + 1 if len(args) > 3 else 0
            if not await control(OP_RECORD, seconds | (rate << 8)):
                sys.exit('the lamp refused (is the tap sensor on, and nothing else being recorded?)')
            print('recording for %d s: tap, knock, bump now' % seconds, flush=True)
            await asyncio.sleep(seconds + 1)
            for _ in range(10):
                if (await read_int(CONTROL)) >> 24 == 0:
                    break
                await asyncio.sleep(1)
            await download()
        elif mode == 'download':
            await download()
        elif mode == 'snapshots':
            print('ok' if await control(OP_SNAPSHOTS, 1 if args[2] == 'on' else 0) else 'refused')
            await status()
        elif mode == 'clear':
            print('ok' if await control(OP_CLEAR) else 'refused')
        else:
            sys.exit(__doc__)

asyncio.run(main())
