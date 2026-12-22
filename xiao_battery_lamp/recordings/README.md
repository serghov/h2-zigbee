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
