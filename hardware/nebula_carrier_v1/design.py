"""Nebula POI carrier board: parts, placement and netlist (single source of truth).

Board coordinates: mm, origin at the board's top-left corner, +x right, +y down.
"""
LIB = "/usr/share/kicad/footprints/"
EXT = "/home/claude/ext/"

W, H = 50.0, 90.0

# Teensy 4.1 pad numbers (XenGi teensy.pretty / teensy_library):
#   1 GND, 2 pin0, 3 pin1, 4 pin2, ... 13 pin11, 14 pin12, 15 3V3, 16-24 pins 24-32
#   25-33 pins 33-41, 34 GND, 35 pin13, 36 pin14/A0, ... 40 pin18, 41 pin19, ... 45 pin23, 46 3V3, 47 GND, 48 VIN
# ESP32-S3-DevKitC-1 pad numbers (Espressif kicad-libraries):
#   J1 = pads 1-22 top to bottom: 1-2 3V3, 3 RST, 4 IO4 ... 9 IO16, 10 IO17, ... 21 5V, 22 GND
#   J3 = pads 44 (top) .. 23 (bottom): 44 GND, 43 TX, 42 RX, ... 24 GND, 23 GND
# SN74AHCT125 (SOIC-14): 1 1OE, 2 1A, 3 1Y, 4 2OE, 5 2A, 6 2Y, 7 GND, 8 3Y, 9 3A, 10 3OE, 11 4Y, 12 4A, 13 4OE, 14 VCC
# INA219 (SOT-23-8, DCN): 1 IN+, 2 IN-, 3 GND, 4 VS, 5 SCL, 6 SDA, 7 A0, 8 A1
# MMBT3904/3906 (SOT-23): 1 B, 2 E, 3 C
# GY-521 header as printed on the module: 1 VCC, 2 GND, 3 SCL, 4 SDA, 5 XDA, 6 XCL, 7 AD0, 8 INT

R0805 = (LIB + "Resistor_SMD.pretty", "R_0805_2012Metric_Pad1.20x1.40mm_HandSolder")
C0805 = (LIB + "Capacitor_SMD.pretty", "C_0805_2012Metric_Pad1.18x1.45mm_HandSolder")
C1206 = (LIB + "Capacitor_SMD.pretty", "C_1206_3216Metric_Pad1.33x1.80mm_HandSolder")
SOT23 = (LIB + "Package_TO_SOT_SMD.pretty", "SOT-23")
SOT23_8 = (LIB + "Package_TO_SOT_SMD.pretty", "SOT-23-8_Handsoldering")
SOIC14 = (LIB + "Package_SO.pretty", "SOIC-14_3.9x8.7mm_P1.27mm")
R2512 = (LIB + "Resistor_SMD.pretty", "R_2512_6332Metric_Pad1.40x3.35mm_HandSolder")
TEENSY = (EXT + "teensy.pretty", "Teensy41")
ESP32 = (EXT + "kicad-libraries/footprints/Espressif.pretty", "ESP32-S3-DevKitC")
HDR1x8 = (LIB + "Connector_PinHeader_2.54mm.pretty", "PinHeader_1x08_P2.54mm_Vertical")
HDR2x3 = (LIB + "Connector_PinHeader_2.54mm.pretty", "PinHeader_2x03_P2.54mm_Vertical")
HDR1x3 = (LIB + "Connector_PinHeader_2.54mm.pretty", "PinHeader_1x03_P2.54mm_Vertical")
WIRE2 = (LIB + "Connector_Wire.pretty", "SolderWire-1sqmm_1x02_P5.4mm_D1.4mm_OD2.7mm")
WIRE3 = (LIB + "Connector_Wire.pretty", "SolderWire-1sqmm_1x03_P5.4mm_D1.4mm_OD2.7mm")
WIRE1 = (LIB + "Connector_Wire.pretty", "SolderWire-0.5sqmm_1x01_D0.9mm_OD2.3mm")

# ref: (footprint, value, x, y, rotation, {pad: net})
PARTS = {
    "U1": (TEENSY, "Teensy 4.1 (socketed)", 11.12, 41.21, None, {
        "1": "GND", "34": "GND", "47": "GND", "48": "+5V", "46": "+3V3",
        "2": "RX1", "3": "TX1", "4": "BUCK_P2", "13": "LED_DAT", "35": "LED_CLK",
        "36": "MIC_A0", "40": "SDA", "41": "SCL"}),
    "U2": (ESP32, "ESP32-S3-DevKitC-1 N16R8 (socketed)", 24.2, 12.0, 0, {
        "9": "TX1", "10": "RX1", "21": "+5V", "22": "GND", "44": "GND", "24": "GND", "23": "GND"}),
    "U3": (SOIC14, "SN74AHCT125D", 11.12, 19.5, 0, {
        "1": "GND", "2": "LED_DAT", "3": "DA", "4": "GND", "5": "LED_CLK", "6": "CA", "7": "GND",
        "8": "DB", "9": "LED_DAT", "10": "GND", "11": "CB", "12": "LED_CLK", "13": "GND", "14": "+5V"}),
    "C1": (C0805, "100n", 14.4, 12.9, 0, {"1": "+5V", "2": "GND"}),
    "C2": (C1206, "10u 10V", 8.2, 12.9, 0, {"1": "+5V", "2": "GND"}),
    "J1": (HDR2x3, "LED: DAT/CLK/GND x2", 3.8, 5.8, 90, {
        "1": "GND", "2": "GND", "3": "CA", "4": "CB", "5": "DA", "6": "DB"}),
    # INA219 + shunt + I2C pull-ups
    "U4": (SOT23_8, "INA219AIDCNR", 15.0, 76.3, 90, {
        "1": "BATP", "2": "VIN_B", "3": "GND", "4": "+3V3", "5": "SCL", "6": "SDA", "7": "GND", "8": "GND"}),
    "C3": (C0805, "100n", 20.4, 76.8, 90, {"1": "+3V3", "2": "GND"}),
    "R6": (R0805, "4.7k", 8.2, 49.0, 90, {"1": "+3V3", "2": "SCL"}),
    "R7": (R0805, "4.7k", 14.0, 49.0, 90, {"1": "+3V3", "2": "SDA"}),
    "R8": (R2512, "0.1R 1W 1%", 15.0, 81.0, 0, {"1": "BATP", "2": "VIN_B"}),
    "C4": (C1206, "10u 10V", 7.4, 66.0, 90, {"1": "+5V", "2": "GND"}),
    # GY-521 soldered flat under the ESP32 (header row vertical)
    "J2": (HDR1x8, "GY-521 (MPU-6050)", 30.6, 22.0, 0, {
        "1": "+3V3", "2": "GND", "3": "SCL", "4": "SDA", "7": "GND"}),
    # EN latch (same circuit as latch board v1)
    "Q1": (SOT23, "MMBT3904", 41.0, 60.0, 180, {"1": "L_B1", "2": "GND", "3": "EN"}),
    "Q2": (SOT23, "MMBT3906", 31.0, 54.0, 0, {"1": "L_B2", "2": "VIN_B", "3": "L_Q2C"}),
    "R1": (R0805, "47k", 41.0, 49.0, 90, {"1": "BUCK_P2", "2": "L_B1"}),
    "R2": (R0805, "100k", 44.4, 56.0, 90, {"1": "L_B1", "2": "GND"}),
    "C5": (C0805, "10n 50V", 37.6, 56.0, 90, {"1": "L_B1", "2": "GND"}),
    "R3": (R0805, "100k", 35.6, 60.0, 0, {"1": "L_Q2C", "2": "L_B1"}),
    "R4": (R0805, "100k", 28.6, 49.0, 90, {"1": "VIN_B", "2": "L_B2"}),
    "C6": (C0805, "10n 50V", 31.2, 49.0, 90, {"1": "VIN_B", "2": "L_B2"}),
    "R5": (R0805, "470k", 34.6, 64.0, 0, {"1": "L_B2", "2": "EN"}),
    # wire pads
    "J3": (WIRE2, "BAT+ (after switch) / BAT-", 4.0, 85.5, 0, {"1": "BATP", "2": "GND"}),
    "J4": (WIRE3, "D24V50F5 VIN / GND / VOUT", 23.0, 85.5, 0, {"1": "VIN_B", "2": "GND", "3": "+5V"}),
    "J5": (WIRE1, "D24V50F5 EN", 37.9, 85.5, 0, {"1": "EN"}),
    "J6": (HDR1x3, "MAX9814: 3V3 / GND / OUT", 42.2, 85.5, 90, {"1": "+3V3", "2": "GND", "3": "MIC_A0"}),
}

# Track width per net (mm); unlisted nets use the default
WIDTH = {"BATP": 1.5, "VIN_B": 1.5, "+5V": 0.8, "+3V3": 0.4}
DEFAULT_W = 0.25
CLEAR = 0.2

# ESP32 PCB antenna overhang: no copper under it (board top-right)
KEEPOUT = [(21.5, 0.0, 50.0, 11.2)]
