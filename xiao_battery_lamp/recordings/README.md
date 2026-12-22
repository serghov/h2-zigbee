# Sensor recordings

Made with `zha/tap_capture.py` (format: `../lamp_capture.h`). CSV columns: time in seconds, x, y, z
in mg, and the sensor's tap source byte where its own detector was seen to have fired.

These first ones are tests of the mechanism only: lamp open on the bench, XIAO hanging on its
wires, on USB. Mounting, tap position and supply will all be different in the closed lamp, so
they say nothing about the settings to use.

| File | What |
|---|---|
| `2026-12-22_bench_test1_52hz.csv` | 20 s at 52 Hz. The user's taps started about 19 s in; two taps on the head are in it, both detected. |
| `2026-12-22_bench_test2_52hz.csv` (+ `.bin`, the store as read) | 80 s at 52 Hz, sensor threshold 500 mg, tap check every 100 ms. The user tapped 10 times on the head, 10 on the desk, 10 on the base, without pauses between the groups; all of it falls between about 3 s and 33 s. 15 detector marks. |
| `2026-12-22_bench_head_10taps_52hz.csv` | 30 s at 52 Hz, cued by the light going warm: 10 taps on the head (1.2 s to 9.6 s), then quiet apart from one disturbance at 19.4 s. 6 detector marks. |
| `2026-12-22_bench_table_10taps_52hz.csv` | 30 s at 52 Hz, cued by the light going cold: 10 taps on the table (1.5 s to 9.0 s). 5 detector marks. |

`../tools/knocks.py <file.csv> ...` lists the knocks in a recording.

| File | What |
|---|---|
| `2026-12-22_bench_head_10taps_416hz.csv` | 10 s at 416 Hz, firmware `0x0000000B`: 10 taps on the head, 2 detector marks (the first two taps). |
| `2026-12-22_bench_head_10taps_416hz_b.csv` | The same again with firmware `0x0000000C` (a skipped tap check is redone by the main loop): 10 taps, 1 detector mark. |
| `2026-12-22_bench_head_both_detectors_52hz.csv`, `..._table_both_detectors_52hz.csv` | Firmware `0x0000000D`: 30 s at 52 Hz each, about 10 taps on the head / on the table, with marks from the tap detector and the wake-up detector (extra `wake` column). Flags not held by the sensor. |
| `2026-12-22_bench_head_both_detectors_held_52hz.csv`, `..._table_both_detectors_held_52hz.csv` | The same with firmware `0x0000000E`, which routes both events to the sensor's INT1 pin so that it holds the flags until read. |
