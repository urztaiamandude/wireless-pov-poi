# Battery wiring

One poi. The pair is two of these. No BMS.

```
Spin-axis pod                         Handle
┌──────────────────┐                  ┌──────────────────────────────────────┐
│ 3S 1300 mAh LiPo │                  │                                      │
│   no BMS         │                  │  XT60 ---- 10 A switch ---- INA219   │
│                  │     XT60         │                         |            │
│                  ├──────────────────┤                         v            │
│                  │                  │                  Pololu D24V50F5     │
└──────────────────┘                  │                    |     |           │
                                      │                   5 V   GND          │
                                      │                    |                 │
                                      │     Teensy VIN, ESP32 5 V, APA102 5 V│
                                      │     1000 µF at the buck and the strip│
                                      └──────────────────────────────────────┘
```

| Connection | Notes |
|---|---|
| XT60 | Quick-swap. Pack side lives in the pod. INA219 and the switch stay in the handle. |
| Switch | 10 A, battery positive. Opens the pack from the buck. |
| INA219 | High-side shunt between the switch and the buck input. Assume the module shunt is 0.1 Ω (R100). VCC from **3.3 V** (the GY-521 shares SDA pin 18 and SCL pin 19; a 5 V pull-up on this bus is not safe). Address 0x40. The sketch reads it. |
| GY-521 | MPU-6050 on the same I2C pins. VCC 3.3 V, AD0 to GND, address 0x68. Not in the pack current path. |
| D24V50F5 EN | Teensy pin 2, and nothing else. The module's 100 kΩ pull-up to VIN holds the regulator on while pin 2 is high-Z. The sketch drives the pin low to latch the regulator off. Do not add a pull-down, and do not drive the pin high. This is the default breadboard mode; the carrier v1 build (`teensy41_carrier`) drives pin 2 low at boot and high at cutoff into the carrier's EN latch. |
| D24V50F5 | VIN from the pack side, VOUT 5 V. Not a D24V25F5S. |
| Ground | Pack negative, buck GND, INA219 GND, GY-521 GND, Teensy GND, ESP32 GND, and LED GND are one net. |

Bring-up: disconnect the pack and feed the 5 V rail from a 5 V 4 A bench supply instead of the buck output.

Charge the LiPo on a balance charger, off the poi.
