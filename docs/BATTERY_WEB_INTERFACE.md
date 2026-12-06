# Battery web interface

There is no separate `web/battery_dashboard.html`. Pack voltage is part of the two UIs that already share the ESP32 REST API.

- Embedded page in `esp32_firmware.ino` (served when SPIFFS has no `/index.html`): a Battery chip on the dashboard, filled from `GET /api/battery`.
- React app in `firmware/esp32_firmware/webui/` (SPIFFS `/index.html`, and the Capacitor phone app): a Pack card on the dashboard. Same route.

`GET /api/battery` is documented in [API.md](API.md). The bytes on the UART are command `0x11` in [PROTOCOLS.md](PROTOCOLS.md).

The page shows "No sensor" when the INA219 does not answer, and "No pack" when the bus voltage is under 6 V. A low or critical pack is red or amber text. "Shutoff" means the cutoff debounce is running. "Cutoff" means the Teensy has latched the buck off. The Pack limits card (embedded page and the React app) edits warn, critical, cutoff, cutoff enable, and capacity through `GET` and `POST /api/battery/config`. There is no BMS.

An older version of this document described an ASCII exchange (`BATTERY:voltage,percentage,runtime` and a `0xB0` query). The Teensy parser does not implement that.
