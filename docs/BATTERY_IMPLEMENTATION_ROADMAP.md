# Battery implementation status

An older roadmap specified a 3S BMS, a Pololu D24V25F5S (not a real Pololu part), and these files, which are not in the repository:

- `web/battery_dashboard.html`
- `tools/poi_preflight_checklist.html`

Do not create those paths. Preflight text that does exist is [PREFLIGHT_CHECKLIST.txt](PREFLIGHT_CHECKLIST.txt) and [FIRST_PAIR_FIELD_CHECKLIST.md](FIRST_PAIR_FIELD_CHECKLIST.md).

## Now

| Piece | State |
|---|---|
| 3S 1300 mAh, XT60, no BMS, D24V50F5, INA219 in the handle, 10 A switch | The hardware plan. See [HARDWARE_BOM.md](HARDWARE_BOM.md). |
| `BatteryMonitor.h` | Included by `teensy_firmware.ino`. 1300 mAh default. 0.1 Ω shunt, calibration 4096. |
| UART `0x11` / reply `0xBE` | Teensy report. See [PROTOCOLS.md](PROTOCOLS.md). |
| ESP32 `GET /api/battery` | Forwards that report as JSON. See [API.md](API.md). |
| Web readout | Embedded page stat chip, and the React app pack card (phone app uses the same app). |
| Warning | Brightness cap at 10.5 V (80). Cap 32 and a short blink at 9.6 V. |
| Cutoff | 9.0 V for about 3 seconds, then Teensy pin 2 holds the D24V50F5 EN pin low until a power cycle (default breadboard mode; the carrier v1 build drives pin 2 high into the carrier's EN latch instead). Readings under 6 V do not trip it. |

## Not done

Confirm the shunt marking and the reading against a meter on a real pack. A hardware cutoff (buck enable, default-on) is still a proposal, not firmware.
