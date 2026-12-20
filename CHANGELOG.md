# Changelog

All notable changes to the Nebula Poi project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Fixed

- BLE `CC_SET_PATTERN` (`0x04`) now maps onto the Teensy 9-byte pattern body. An 8-byte type-first payload gets slot 0 inserted; a 9-byte slot-first payload is forwarded as-is.
- BLE `CC_SET_PATTERN_ALL` (`0x06`) starts Teensy pattern auto-cycle: mode 2, index `0xFF`, active slots every 4 seconds from the synced clock. UART `0x08` carries that clock and the Teensy latches it against its own `millis()`.
- `POST /api/framerate` and UART `0x07` clamp to 10–1000 FPS so the cached delay byte cannot overflow.
- PSRAM `MAX_IMAGES` is 128, matching the 0–127 slots the ESP32 and sequence items can select.
- `POST /api/sd/load` uses the next user slot (5–127) when `slot` is omitted, and rejects a slot outside 0–127.

### Added

- Sequences persist to `/poi_sequences/default.seq` and reload on boot. A later save writes a temp file and replaces `default.seq` only after that write is complete; boot accepts only an exact SEQ1 record.
- Starter Bank A: 12 procedural image patterns (180 columns × 32 LEDs, slots A1–A12) defined in `scripts/generate_starter_bank.py` (PNGs generated into `pattern_images/starter_bank/`, not checked in) and mirrored in the web UI Pattern Library (`firmware/esp32_firmware/webui/starterBank.ts`, `components/StarterBank.tsx`), with family tabs, a leash-geometry spin preview with simulated gyro/idle, upload via `POST /api/image`, and special slots for Fire (firmware pattern 4), Blackout, and Shuffle. Live Stream stays disabled in Pattern Library because that slot is not wired yet; live frames already exist via `POST /api/live`, Teensy mode 4, and Dashboard LiveDraw. The idle preview is a simulation only.

### Changed

- Documentation corrected against the current sketches: Teensy UART is ESP32 GPIO 16/17 (not 43/44), `docs/API.md` lists only routes registered in `esp32_firmware.ino`, image slots reachable from the ESP32 are 0–127, and the pairing and BLE pages describe what the code does, including the `CC_SET_PATTERN` off-by-one. The [1.0.0] specification block later in this file is that release, not the current sketch.

- Removed hardcoded STA fallback SSID/password defaults from `firmware/esp32_firmware/esp32_firmware.ino` and replaced them with empty defaults configured only via the web UI.
- Removed ESP32 firmware config split-brain by deleting `firmware/esp32_firmware/src/config.h` and moving BLE bridge defaults into `firmware/esp32_firmware/src/ble_bridge.h`.
- Renamed Teensy UART pin macros in `firmware/teensy_firmware/teensy_firmware.ino` to `TEENSY_UART_RX_PIN` / `TEENSY_UART_TX_PIN` while preserving pin values.
- Rewrote `docs/project_notes/key_facts.md` and `docs/project_notes/issues.md` to match the current repository layout and removed stale path references/BUG-007 notes.
- Replaced the root `README.md` to match current firmware locations and removed production-readiness claims.
- Added this changelog entry to document cleanup items 1–8.
- Removed the `obsolete/` directory from source control.
- Updated `.gitignore` for generated/tooling artifacts and untracked listed files/directories without deleting local copies.

## [1.0.0] - 2026-01-07

### Added

#### Core Firmware

- Teensy 4.1 firmware with APA102 LED control (32 LEDs)
- ESP32 firmware with WiFi Access Point and web server
- Serial communication protocol between Teensy and ESP32
- FastLED integration for high-performance LED control
- POV image display engine with column-based rendering
- Pattern system with 4 built-in patterns (rainbow, wave, gradient, sparkle)
- Live mode for real-time LED control
- Sequence support for chaining images and patterns
- Adjustable brightness (0-255) and frame rate (10-1000 FPS)

#### Web Interface

- Modern, responsive web portal design
- Display mode selection (Idle, Image, Pattern, Sequence, Live)
- System controls with real-time sliders
- Quick pattern buttons with visual feedback
- Color picker for custom pattern colors
- Image upload functionality
- Live drawing canvas with touch support
- Real-time status monitoring
- Mobile-friendly responsive design

#### REST API

- `/api/status` - Get system status
- `/api/mode` - Set display mode
- `/api/brightness` - Adjust brightness
- `/api/framerate` - Set frame rate
- `/api/pattern` - Upload pattern configuration
- `/api/image` - Upload images
- `/api/live` - Send live frame data
- Full JSON request/response format
- Error handling and validation

#### Documentation

- Comprehensive README with quick start guide
- Detailed setup and installation guide (docs/README.md)
- Complete wiring diagram and assembly guide (docs/WIRING.md)
- Full API documentation with examples (docs/API.md)
- Quick start guide (QUICKSTART.md)
- Troubleshooting guide (TROUBLESHOOTING.md)
- Contributing guidelines (CONTRIBUTING.md)
- MIT License

#### Examples and Tools

- Python image converter script
- Pattern configuration examples
- Image creation guidelines

#### Development Tools

- PlatformIO configuration
- Setup verification script
- .gitignore for clean repository
- Structured project organization

### Features

#### Hardware Support

- Teensy 4.1 @ 600 MHz
- ESP32 (any variant with Serial2)
- APA102 LED strips (32 LEDs)
- 5V power supply support
- Serial communication at 115200 baud

#### Display Modes

- **Idle Mode** - LEDs off, low power
- **Image Mode** - Display uploaded POV images
- **Pattern Mode** - Animated pattern display
- **Sequence Mode** - Playback multiple items
- **Live Mode** - Real-time control from web/app

#### Patterns

- **Rainbow** - Rotating rainbow effect across LEDs
- **Wave** - Animated color wave with configurable colors
- **Gradient** - Smooth color gradient between two colors
- **Sparkle** - Random sparkle effect
- Customizable colors and animation speed

#### Network Features

- WiFi Access Point mode (no router needed)
- Default SSID: POV-POI-WiFi
- Default password: povpoi123
- mDNS support (<http://povpoi.local>)
- Web server on port 80
- SPIFFS file system support

#### Performance

- Up to 120 FPS frame rate
- Sub-50ms command response time
- Support for 31x64 pixel images
- Real-time brightness adjustment
- Efficient serial protocol

### Technical Specifications

- Display Resolution: 31 × 64 pixels (max)
- LED Type: APA102 (BGR color order)
- Serial Protocol: Custom binary protocol
- WiFi: 2.4 GHz Access Point
- Power: 5V, 2-3A recommended
- Operating Temperature: 0-40°C
- WiFi Range: ~30 meters typical

### Known Limitations

- Image processing on ESP32 is simplified
- Maximum 10 images, 5 patterns, 5 sequences
- SPIFFS storage limited by ESP32 partition
- Serial baudrate limits data transfer speed
- No authentication on web interface
- Single client web server

### Dependencies

#### Teensy 4.1

- FastLED library 3.5.0+
- Arduino/Teensyduino

#### ESP32

- ESP32 Arduino Core
- WiFi library (included)
- WebServer library (included)
- ESPmDNS library (included)
- SPIFFS library (included)

### Development Environment

- Arduino IDE 1.8.x or 2.x
- Teensyduino addon
- ESP32 board support
- PlatformIO (optional)

## Future Roadmap

### Planned for v1.1.0

- Image processing improvements
- More pattern types
- Sequence editor in web interface
- Battery monitoring
- OTA firmware updates

### Planned for v1.2.0

- IMU/gyroscope integration
- Rotation-based triggering
- Music synchronization
- Multiple poi synchronization

### Planned for v2.0.0

- Bluetooth LE support
- Cloud storage integration
- Advanced pattern editor
- Video playback support

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) for guidelines on contributing to this project.

## License

This project is licensed under the MIT License - see [LICENSE](LICENSE) file for details.

## Acknowledgments

- PJRC for Teensy 4.1
- Espressif for ESP32
- Daniel Garcia for FastLED library
- Community contributors and testers

---

[1.0.0]: https://github.com/urztaiamandude/wireless-pov-poi/releases/tag/v1.0.0
