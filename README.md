# Laser Presence Counter (ESP32 + VL53L1X)

A battery-minded people-counter for a doorway. An ESP32 reads a **VL53L1X** time-of-flight
laser mounted on **door A**, with the beam crossing a gap to face a second **door B**. It
counts people passing through the gap and, after a set number of passes within a rolling
window, makes **Alexa announce** via the [Voice Monkey](https://voicemonkey.io) API.

Built to run on a battery: Wi-Fi is off except to sync the clock and announce, and the
sensor + ESP32 shut down overnight.

## How it works

**Scene model.** On first boot it calibrates one **resting baseline** (`B-closed`, the
doorway at rest) and saves it to flash. A second baseline (`B-open`) is **learned
automatically** at runtime: whenever the scene moves *farther* and holds steady for ~30 s,
that becomes `B-open`. Together they define a valid "at rest" range.

**A pass** = the beam reads **closer** than the baseline (someone is between the sensor and
the door), then **returns** to a resting distance. The rules:

- **Closer only.** A reading *farther* than the baseline is never a person — it just feeds
  the adaptive `B-open`.
- **Must return.** If the beam breaks and never comes back (opening door A re-aims the
  laser), the pass is dropped — which is why no reed switch is needed.
- **Debounced.** A burst of crossings counts as **one** pass, finalized only after a few
  seconds of continuous clear; a re-crossing within that window restarts the timer.
- **Door filter.** A break that drags on too long is treated as a door being worked, not a
  person, and dropped.

After `TRIGGER_COUNT` passes within `COUNT_WINDOW`, it announces.

## Hardware

An ESP32 dev board (e.g. WROOM-32 DevKit) + a SparkFun/Pololu **VL53L1X** breakout.

| VL53L1X     | ESP32  | Purpose                    |
|-------------|--------|----------------------------|
| VIN         | 3V3    | power                      |
| GND         | GND    | ground                     |
| SDA         | GPIO21 | I²C data                   |
| SCL         | GPIO22 | I²C clock                  |
| GPIO1 / INT | GPIO33 | data-ready interrupt       |
| XSHUT       | GPIO25 | sensor power-down (night)  |

Pins are configurable in [`include/config.h`](include/config.h).

## Power

- **Wi-Fi off** except for a daily NTP sync and the announcement (brought up on demand).
- **CPU at 80 MHz.**
- **Night shutdown:** outside the active window the sensor powers off (`XSHUT`) and the ESP32
  deep-sleeps until morning. The active window and timezone are set in `config.h`.
- Per-measurement light sleep is intentionally **disabled** on the dev board — its ~0.8 mA
  gain is masked by the board's ~10 mA floor (LDO + USB-serial chip), and it corrupted the
  console UART. Re-enable it on a low-power board (TinyPICO / FireBeetle / bare WROOM).

## Build & flash

Uses [PlatformIO](https://platformio.org/).

1. **Secrets** — copy the template and fill in your values:
   ```sh
   cp include/secrets.h.example include/secrets.h
   ```
   Set `WIFI_SSID`, `WIFI_PASSWORD`, `VOICE_MONKEY_TOKEN`, `VOICE_MONKEY_DEVICE`, and
   `ANNOUNCE_TEXT`. `secrets.h` is gitignored.

2. **Timezone** — set `TZ_LOCAL` (POSIX TZ string) and the `DAY_START_HOUR` /
   `DAY_END_HOUR` window in [`include/config.h`](include/config.h).

3. **Build / upload / monitor:**
   ```sh
   pio run                       # compile
   pio run -t upload             # flash
   pio device monitor -b 115200  # serial logs
   ```

On first boot it calibrates the resting baseline (hold the doorway still). Send `r` within
3 s of a manual boot to re-calibrate.

## Serial log

Every line is tagged so the stream stays greppable: `[boot] [time] [cal] [adapt] [ready]
[pass] [event] [alexa] [night]`. Example:

```text
=== VL53L1X presence counter ===
[boot] cold / manual boot
[time] NTP sync (UTC-3)... ok
[cal] loaded B-closed = 1500 mm (flash)
[cal] range 1425-1575 mm; passes = closer only, B-open adapts to a sustained far scene
[ready] watching - announce after 4 passes / 10 min
[pass] beam broken @ 600 mm
[pass] back at B-closed @ 1500 mm - settling 4s
[event] #1/4 in window
```

## Configuration

All tunables are named constants in [`include/config.h`](include/config.h) — detection
tolerances, timing budget, debounce/return windows, trigger count, the rolling window, and
the day/night schedule.

## License

[MIT](LICENSE).
