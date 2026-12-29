# Nebula POV-POI Web UI

A comprehensive React-based web interface for controlling and configuring the Nebula POI wireless persistence-of-vision system.

## Features

- **Dashboard**: Fleet control interface for managing multiple POV devices, including live draw (`POST /api/live`)
- **Image Lab**: Upload images or generate procedural art, create sequences
- **Banks**: saved, editable bank playlists (standard banks with one interval, in-order/random, loop; show banks with per-entry durations), grouped quick-access solo tiles for every generated mode 0–19 (basic, fire, strobe, music-reactive, advanced, one-LED), and a bank editor page with rename and an add-from-storage picker (the same generated groups plus the 13 procedural starter images, mirrored from `scripts/generate_starter_bank.py`, including A13 Roaring Fire as an image entry). Banks persist on the ESP32 (`/api/banks*`); loading a bank starts playback on the ESP32 clock, cueing the Teensy per entry over UART `0x18`.
- **Advanced Settings**: LED count, WiFi, and refresh rate (10–1000 FPS)
- **Wiring Guide**: Visual reference for hardware connections

## Prerequisites

- Node.js 18+ and npm
- POV-POI hardware connected to `POV-POI-WiFi` network (192.168.4.1)

## Installation

```bash
cd esp32_firmware/webui
npm install
```

## Development

Run the development server with API proxy to ESP32:

```bash
npm run dev
```

The dev server will start on `http://localhost:3000` and proxy API requests to `http://192.168.4.1` by default.

### Configuring the API proxy target

The proxy destination is controlled by the `VITE_API_PROXY_TARGET` environment variable. Set it before starting the dev server when your device is on a different IP (e.g. when connected via STA mode instead of AP mode):

```bash
# Use the default AP-mode IP (no change needed):
npm run dev

# Target a device on your local network (STA mode):
export VITE_API_PROXY_TARGET=http://10.100.9.230
npm run dev

# Or inline:
VITE_API_PROXY_TARGET=http://10.100.9.230 npm run dev
```

You can also create a `.env` file in `esp32_firmware/webui/` to persist the setting:

```dotenv
VITE_API_PROXY_TARGET=http://10.100.9.230
```

> **When to change it:** Set `VITE_API_PROXY_TARGET` to the device's current IP whenever it is joined to your local network (STA mode) rather than acting as its own access point.

## Building for Production

Build the optimized production bundle (run `npm install` first if you haven't already):

```bash
npm run build
```

The output will be in the `dist/` directory, optimized for ESP32's SPIFFS filesystem and for the Capacitor WebView:
- One classic JavaScript file (IIFE, dynamic imports inlined)
- `<script defer src="./assets/...">` with no `type="module"`
- Relative asset URLs so the same `dist/` works at `http://192.168.4.1/` and at the Capacitor origin `http://localhost`
- Minified JavaScript and CSS

`npm run dev` is unchanged and still uses Vite's ES module dev server.

## Deployment to ESP32

### Option 1: Manual SPIFFS Upload (Recommended for Development)

1. Install dependencies (if not done already): `npm install`
2. Build the production bundle: `npm run build`
3. Install the ESP32 filesystem uploader plugin for Arduino IDE or PlatformIO
4. Copy contents of `dist/` to the ESP32's `data/` directory
5. Upload to SPIFFS/LittleFS using the uploader tool

**Arduino IDE:**
```bash
# Install ESP32 Sketch Data Upload plugin
# Tools > ESP32 Sketch Data Upload
```

**PlatformIO:**
```bash
cd ../esp32_firmware
pio run --target uploadfs
```

### Option 2: Automated Build Script (Coming Soon)

A deployment script will be added to automate the build and filesystem upload process.

## Native Mobile App Shell (Capacitor)

The Web UI now includes a native app shell for Android and iOS using Capacitor.
This keeps the same React UI while allowing mobile-native packaging and permissions.

### First-time setup

```bash
cd esp32_firmware/webui
npm install
```

Capacitor platforms are already added in this repository:
- `android/`
- `ios/`

### Build and sync native projects

```bash
# Android
npm run native:android

# iOS
npm run native:ios
```

### Open native IDE projects

```bash
npm run cap:open:android
npm run cap:open:ios
```

### Networking notes

- Join the phone to `POV-POI-WiFi`, then open the app. Display Config → Device address is where the app sends API calls. The default is `http://192.168.4.1`. Use Test connection (`GET /api/status`) after you change it. The address is stored with Capacitor Preferences.
- The page served by the poi, and `npm run dev`, keep using relative `/api` URLs. Vite still proxies those to `VITE_API_PROXY_TARGET` (default `http://192.168.4.1`).
- Android allows cleartext (`usesCleartextTraffic="true"`). `capacitor.config.ts` sets `server.androidScheme` to `http` so the WebView origin is `http://localhost` and calls to the poi are not mixed content. `CapacitorHttp` stays off so image uploads keep the WebView `fetch` implementation.
- iOS allows local HTTP, including `192.168.4.1` and `.local`, via `NSAllowsArbitraryLoads`, `NSAllowsLocalNetworking`, and `NSLocalNetworkUsageDescription` in `ios/App/App/Info.plist`.
- `npx cap sync ios` rewrites `ios/App/CapApp-SPM/Package.swift` so plugins point at `node_modules`. Do not commit that rewrite. The committed package stays the remote `capacitor-swift-pm` pin, because the default CodeQL Swift build has no `node_modules`. The device address is also stored in `localStorage`.
- ESP32 firmware enables CORS (`server.enableCORS(true)`), so the native shell can call REST endpoints directly.

## Configuration

### Tailwind CSS Setup

Currently using Tailwind CDN for development. For production deployment with custom builds:

1. Install Tailwind as a dev dependency:
```bash
npm install -D tailwindcss postcss autoprefixer
npx tailwindcss init -p
```

2. Configure `tailwind.config.js`:
```javascript
export default {
  content: [
    "./index.html",
    "./components/**/*.{js,ts,jsx,tsx}",
    "./App.tsx",
  ],
  theme: {
    extend: {},
  },
  plugins: [],
}
```

3. Create `src/styles.css`:
```css
@tailwind base;
@tailwind components;
@tailwind utilities;
```

4. Import in `index.html` instead of CDN link

## API Endpoints

The web UI communicates with the ESP32 firmware via REST API:

| Endpoint | Method | Purpose |
|----------|--------|---------|
| `/api/status` | GET | Get device status |
| `/api/mode` | POST | Set display mode (JSON: `{mode, index}`) |
| `/api/brightness` | POST | Set brightness (JSON: `{brightness}`) |
| `/api/framerate` | POST | Set frame rate (JSON: `{framerate}`) |
| `/api/image` | POST | Upload image (multipart) |
| `/api/sd/load` | POST | Load image from SD card |
| `/api/device/config` | GET/POST | Get/set hardware config |

See `docs/API.md` in the root directory for complete API documentation.

## Fleet Configuration

In a browser on the poi, or under Vite, API calls are relative and hit the host that served the page. The phone app uses the saved device address instead (`deviceAddress.ts`, default `192.168.4.1`). The dashboard still lists that one access-point device.

## Project Structure

```
esp32_firmware/webui/
├── components/          # React components
│   ├── Dashboard.tsx    # Fleet control interface
│   ├── LiveDraw.tsx     # Live mode strip painter (POST /api/live)
│   ├── ImageLab.tsx     # Image processing and sequences
│   ├── Banks.tsx        # Bank playlists, editor page, quick access
│   ├── AdvancedSettings.tsx  # Hardware configuration
│   └── WiringGuide.tsx  # Hardware connection guide
├── starterBank.ts      # Starter Bank A pattern formulas (mirror of the Python generator)
├── roaringFire.ts      # A13 Roaring Fire, same seed and orientation as the Python generator
├── types.ts            # TypeScript interfaces
├── App.tsx             # Main application
├── index.tsx           # Entry point
├── index.html          # HTML template
├── vite.config.ts      # Vite build configuration
└── package.json        # Dependencies

```

## Known Limitations

### OTA Firmware Updates
The web UI no longer includes an OTA upload screen. The ESP32 firmware has no `/api/ota/esp32` or `/api/ota/teensy` handler. Use USB and Arduino IDE or PlatformIO until those endpoints exist.

### Tailwind CDN
Currently using Tailwind via CDN, which is not optimal for production (large bundle, no tree-shaking). Follow the Tailwind CSS Setup section above to switch to a proper build configuration.

## Development Tips

### Testing Without Hardware
You can test the UI without connected hardware by:
1. Running `npm run dev` (dev server includes API proxy)
2. API calls will fail gracefully with timeout errors
3. UI components will still render and function

### Adding New Components
1. Create component in `components/`
2. Import in `App.tsx`
3. Add to navigation menu
4. Update `ViewMode` enum in `types.ts`

### Debugging API Calls
Use browser DevTools Network tab to inspect API requests/responses. The development server proxy logs all API calls to the console.

## Troubleshooting

### "Cannot connect to device"
- Ensure you're connected to `POV-POI-WiFi` network
- Verify ESP32 is powered and running firmware
- On a phone, open Display Config and confirm Device address. Test connection calls `http://<that host>/api/status`

### "Module not found" errors
- Run `npm install` to ensure all dependencies are installed
- Clear node_modules and reinstall: `rm -rf node_modules package-lock.json && npm install`

### Build fails
- Check Node.js version: `node --version` (should be 18+)
- Clear Vite cache: `rm -rf node_modules/.vite`
- Try a clean build: `rm -rf dist && npm run build`

### Tailwind styles not working
- If using CDN, ensure the CDN link in `index.html` is not blocked
- For production, follow the Tailwind CSS Setup instructions above

## Contributing

When making changes to the web UI:
1. Test locally with `npm run dev`
2. Build and verify production bundle: `npm run build && npm run preview`
3. Ensure changes are compatible with ESP32's limited resources
4. Update this README if adding new features or configuration

## License

Same as parent project (see root LICENSE file).
