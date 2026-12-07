# Battery power

Current plan for each poi. This replaces earlier notes that required a 3S BMS and a Pololu **D24V25F5S**. That regulator part number is not a Pololu product. Do not buy it. The buck is a Pololu **D24V50F5** (5 V, 5 A).

## Pack

- 3S 1300 mAh drone LiPo, XT60.
- Sits in a quick-swap pod on the spin axis.
- **No BMS** on the poi and no BMS in the pod.
- Charge only on a balance charger, unplugged from the poi. Do not charge through the buck.

A 3S pack is about 9.0 V empty to 12.6 V full. The D24V50F5 accepts that range. There is no BMS. The firmware treats 3.5 V per cell (10.5 V pack) as the warning floor and 3.2 V per cell (9.6 V) as critical. If the pack stays under 3.0 V per cell (9.0 V) for about 3 seconds, the Teensy blanks the LEDs and pulls the buck EN pin low. That latches until a power cycle. Check the UI against a meter the first time you spin a pack.

## Wiring

Handle side of the XT60, in order:

1. XT60 mate (the pack unplugs here).
2. 10 A switch in the battery positive.
3. INA219 high-side current shunt, still in the handle, so the sensor stays with the poi.
4. Pololu D24V50F5 input.
5. 5 V output to Teensy VIN, ESP32-S3 5 V, and the APA102 5 V, with 1000 µF at the regulator and at the strip.

Diagram and pin notes: [BATTERY_WIRING_QUICK_REFERENCE.md](BATTERY_WIRING_QUICK_REFERENCE.md). Parts count for a pair: [HARDWARE_BOM.md](HARDWARE_BOM.md).

Bench work does not use the pack. Use a 5 V 4 A supply on the same 5 V rail.

## Firmware status

`teensy_firmware.ino` includes `BatteryMonitor.h` and polls the INA219 on I2C0 (SDA pin 18, SCL pin 19, address 0x40). One register is read per pass of `loop()`, about once a second, so the LED refresh is not stalled for a full conversion. The GY-521 gyro is on that same bus at address 0x68 and takes its own single transaction on a later pass, never in the middle of the INA219's two-register sample. If nothing answers at 0x40, monitoring stays off and the LEDs are not dimmed. A bus voltage under 6 V is reported as no pack (bench 5 V rail, or an open XT60). Power both modules from 3.3 V.

The ESP32 forwards the latest sample on `GET /api/battery` (UART command `0x11`, reply marker `0xBE`). The embedded page and the React app both show it. The phone app is that same React app.

Defaults: 1300 mAh, warning 10.5 V with brightness capped at 80, critical 9.6 V with brightness capped at 32 and a 120 ms dark blink every 2 s, cutoff 9.0 V enabled. Percent is a voltage estimate. Current assumes a 0.1 Ω shunt, calibration 4096, 100 µA per bit, full scale about 3.2 A. Uncapped full white is about 3.84 A. The brightness cap holds that case to 2996 mA, under this full scale. The shunt stays a compile-time constant. Warn, critical, cutoff, cutoff enable, and capacity are runtime settings (`setLimits` on `BatteryMonitor`, `GET` and `POST /api/battery/config`) stored in Teensy EEPROM. The cutoff does not open the 10 A switch. It drives Teensy pin 2 low into the D24V50F5 EN pin after about 3 seconds under the cutoff, and it stays low until power is cycled. A bus voltage under 6 V does not start that timer.
