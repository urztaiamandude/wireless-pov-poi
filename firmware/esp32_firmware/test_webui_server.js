/**
 * Mock API server for testing ESP32 web UI without hardware.
 * Run: node test_webui_server.js
 * Open: http://localhost:8765
 */
const http = require('http');
const fs = require('fs');
const path = require('path');

const PORT = 8765;
let state = {
  connected: false,
  mode: 2,
  index: 0,
  brightness: 128,
  framerate: 50,
  sdCardPresent: false
};

let selfTest = {
  ran: false,
  running: false,
  pass: null,
  buckDriven: false,
  lines: []
};

let batteryConfig = {
  warnVoltage: 10.5,
  criticalVoltage: 9.6,
  cutoffVoltage: 9.0,
  cutoffEnabled: true,
  capacityMah: 1300,
  shuntOhms: 0.1,
  cutoffDebounceMs: 3000,
  buckEnPin: 2,
  fromTeensy: true
};

const kLedPitchMm = 1000 / 144;

function columnCentidegForRadius(radiusCm) {
  const degrees = (kLedPitchMm / (radiusCm * 10)) * (180 / Math.PI);
  let centi = Math.round(degrees * 100);
  if (centi < 20) centi = 20;
  if (centi > 1000) centi = 1000;
  return centi;
}

let spinConfig = {
  syncEnabled: true,
  autoPitch: true,
  radiusCm: 60,
  degreesPerColumn: columnCentidegForRadius(60) / 100,
  minRateDegPerSec: 180,
  ledPitchMm: Math.round(kLedPitchMm * 100) / 100,
  axis: 'Z',
  axisIndex: 2,
  fullScaleDps: 2000,
  columnMinUs: 500,
  columnMaxUs: 50000,
  fromTeensy: true
};

function spinLimitsOk(radius, centi, minRate) {
  if (radius < 10 || radius > 150) return false;
  if (centi < 20 || centi > 1000) return false;
  if (minRate < 30 || minRate > 1500) return false;
  return true;
}

function batteryLimitsOk(warn, critical, cutoff, capacity) {
  const warnCenti = Math.round(warn * 100);
  const criticalCenti = Math.round(critical * 100);
  const cutoffCenti = Math.round(cutoff * 100);
  if (warnCenti < 601 || warnCenti > 1260) return false;
  if (criticalCenti < 601 || criticalCenti > 1260) return false;
  if (cutoffCenti < 601 || cutoffCenti > 1260) return false;
  if (!(cutoffCenti < criticalCenti && criticalCenti < warnCenti)) return false;
  if (capacity < 100 || capacity > 20000) return false;
  return true;
}

function parseJsonBody(body) {
  try {
    return JSON.parse(body);
  } catch (_) {
    return {};
  }
}

function jsonResponse(res, code, obj) {
  res.writeHead(code, { 'Content-Type': 'application/json' });
  res.end(JSON.stringify(obj));
}


// In-memory bank playlists for the mock API (mirrors /api/banks*).
const mockBanks = [{
  id: 'starter-bank-a', name: 'Starter Bank A', kind: 'standard',
  intervalMs: 10000, mode: 'in-order', loop: true, version: 1,
  entries: ['Nebula Spiral','Aurora Curtain','Checker Orbit','Fire Ring','Split Spin','Starfield','Waveform','Rainbow Strobe','Mandala','Ocean Swell','Sunset Bands','NEBULA Text','Roaring Fire']
    .map((name, i) => ({ kind: 'image', ref: 5 + i, name, starter: name })),
}];
// Mirrors bankEntryRefValid() in BankPlaylist.h: generated refs 0-19.
function mockEntryRefOk(entry) {
  if (!entry) return false;
  if (entry.kind === 'blackout') return entry.ref === 0;
  if (entry.kind === 'image') return entry.ref >= 0 && entry.ref <= 127;
  if (entry.kind === 'generated') return entry.ref >= 0 && entry.ref <= 19;
  return false;
}
let mockPlayback = { active: false, paused: false, solo: false, bankId: '', bankName: '', index: 0, count: 0, entryDurationMs: 0, remainingMs: 0, mode: 'in-order', loop: true, intervalMs: 10000 };

const routes = {
  'GET /api/battery': (req, res) => {
    jsonResponse(res, 200, {
      present: true,
      pack: true,
      voltage: 11.82,
      current: 0.46,
      power: 5.44,
      percent: 42,
      runtimeMinutes: 71,
      low: false,
      critical: false,
      cutoffPending: false,
      cutoffLatched: false,
      shuntOhms: 0.1,
      buckEnPin: 2
    });
  },
  'GET /api/battery/config': (req, res) => {
    jsonResponse(res, 200, batteryConfig);
  },
  'POST /api/battery/config': (req, res, body) => {
    const d = parseJsonBody(body);
    const warn = Number(d.warnVoltage);
    const critical = Number(d.criticalVoltage);
    const cutoff = Number(d.cutoffVoltage);
    const capacity = Number(d.capacityMah);
    if (!batteryLimitsOk(warn, critical, cutoff, capacity) || typeof d.cutoffEnabled !== 'boolean') {
      jsonResponse(res, 400, { error: 'Voltages must be above 6 V and at most 12.6 V, with cutoff below critical below warn. Capacity is 100 to 20000 mAh.' });
      return;
    }
    batteryConfig = {
      ...batteryConfig,
      warnVoltage: Math.round(warn * 100) / 100,
      criticalVoltage: Math.round(critical * 100) / 100,
      cutoffVoltage: Math.round(cutoff * 100) / 100,
      cutoffEnabled: d.cutoffEnabled,
      capacityMah: Math.round(capacity),
      fromTeensy: true
    };
    jsonResponse(res, 200, batteryConfig);
  },
  'GET /api/selftest': (req, res) => {
    jsonResponse(res, 200, selfTest);
  },
  'POST /api/selftest': (req, res) => {
    selfTest = {
      ran: true,
      running: false,
      pass: true,
      token: 42,
      buckDriven: false,
      cutoffVolts: 9.0,
      cutoffEnabled: true,
      cutoffLatched: false,
      brightness: 16,
      whoAmI: 104,
      busVolts: 11.82,
      currentMa: 460,
      shuntMv: 46,
      gyroZDps: 1.2,
      lines: [
        'SELFTEST i2c PASS 0x40 found, 0x68 found',
        'SELFTEST ina PASS 11.82 V, 460 mA, shunt 46 mV',
        'SELFTEST gyro PASS WHO_AM_I 0x68, Z 1.2 deg/s',
        'SELFTEST led PASS walk 32 then RGB at brightness 16',
        'SELFTEST uart PASS echoed token 42',
        'SELFTEST sd PASS directory read',
        'SELFTEST buck PASS self-test did not drive pin 2, cutoff 9.00 V, cutoff enabled, not latched',
        'SELFTEST DONE PASS'
      ]
    };
    jsonResponse(res, 200, selfTest);
  },
  'GET /api/spin': (req, res) => {
    jsonResponse(res, 200, {
      present: true,
      sample: true,
      syncEnabled: spinConfig.syncEnabled,
      tracking: spinConfig.syncEnabled,
      axis: spinConfig.axis,
      axisIndex: spinConfig.axisIndex,
      degPerSec: 720,
      rpm: 120,
      revPerSec: 2,
      fullScaleDps: spinConfig.fullScaleDps
    });
  },
  'GET /api/spin/config': (req, res) => {
    jsonResponse(res, 200, spinConfig);
  },
  'POST /api/spin/config': (req, res, body) => {
    const d = parseJsonBody(body);
    const radius = Math.round(Number(d.radiusCm));
    const centi = Math.round(Number(d.degreesPerColumn) * 100);
    const minRate = Math.round(Number(d.minRateDegPerSec));
    if (!spinLimitsOk(radius, centi, minRate) || typeof d.syncEnabled !== 'boolean' || typeof d.autoPitch !== 'boolean') {
      jsonResponse(res, 400, { error: 'Radius must be from 10 to 150 cm. Degrees per column must be from 0.2 to 10. Minimum rate must be from 30 to 1500 deg/s.' });
      return;
    }
    const effective = d.autoPitch ? columnCentidegForRadius(radius) : centi;
    spinConfig = {
      ...spinConfig,
      syncEnabled: d.syncEnabled,
      autoPitch: d.autoPitch,
      radiusCm: radius,
      degreesPerColumn: effective / 100,
      minRateDegPerSec: minRate,
      fromTeensy: true
    };
    jsonResponse(res, 200, spinConfig);
  },
  'GET /api/status': (req, res) => {
    jsonResponse(res, 200, {
      connected: state.connected,
      mode: state.mode,
      index: state.index,
      brightness: state.brightness,
      framerate: state.framerate,
      sdCardPresent: state.sdCardPresent
    });
  },
  'POST /api/mode': (req, res, body) => {
    const d = parseJsonBody(body);
    if (d.mode !== undefined) state.mode = Math.min(4, Math.max(0, d.mode));
    if (d.index !== undefined) state.index = Math.min(17, Math.max(0, d.index));
    jsonResponse(res, 200, { status: 'ok' });
  },
  'POST /api/brightness': (req, res, body) => {
    const d = parseJsonBody(body);
    // Matches MAX_BRIGHTNESS in LedPower.h.
    if (d.brightness !== undefined) state.brightness = Math.min(199, Math.max(0, d.brightness));
    jsonResponse(res, 200, { status: 'ok' });
  },
  'POST /api/framerate': (req, res, body) => {
    const d = parseJsonBody(body);
    if (d.framerate !== undefined) state.framerate = Math.min(120, Math.max(10, d.framerate));
    jsonResponse(res, 200, { status: 'ok' });
  },
  'GET /api/banks': (req, res) => jsonResponse(res, 200, { banks: mockBanks, playback: mockPlayback }),
  'POST /api/banks/create': (req, res, body) => {
    const d = parseJsonBody(body);
    const bank = { id: 'bank-' + Date.now().toString(16), name: d.kind === 'show' ? 'New show bank' : 'New standard bank', kind: d.kind === 'show' ? 'show' : 'standard', intervalMs: 10000, mode: 'in-order', loop: true, version: 1, entries: [] };
    mockBanks.push(bank);
    jsonResponse(res, 200, { status: 'ok', bank });
  },
  'POST /api/banks/save': (req, res, body) => {
    const d = parseJsonBody(body);
    const i = mockBanks.findIndex((b) => b.id === (d.bank && d.bank.id));
    if (i < 0) return jsonResponse(res, 404, { error: 'bank not found' });
    if (d.bank && Array.isArray(d.bank.entries) && !d.bank.entries.every(mockEntryRefOk)) return jsonResponse(res, 400, { error: 'entry ref out of range' });
    mockBanks[i] = { ...d.bank, version: (mockBanks[i].version || 1) + 1 };
    jsonResponse(res, 200, { status: 'ok', bank: mockBanks[i], playback: mockPlayback });
  },
  'POST /api/banks/delete': (req, res, body) => {
    const d = parseJsonBody(body);
    const i = mockBanks.findIndex((b) => b.id === d.id);
    if (i >= 0) mockBanks.splice(i, 1);
    jsonResponse(res, 200, { banks: mockBanks, playback: mockPlayback });
  },
  'POST /api/banks/play': (req, res, body) => {
    const d = parseJsonBody(body);
    const bank = mockBanks.find((b) => b.id === d.id);
    if (!bank) return jsonResponse(res, 404, { error: 'bank not found' });
    if (!bank.entries.length) return jsonResponse(res, 400, { error: 'bank is empty' });
    mockPlayback = { active: true, paused: false, solo: false, bankId: bank.id, bankName: bank.name, index: 0, count: bank.entries.length, entryName: bank.entries[0].name, entryDurationMs: bank.intervalMs, remainingMs: bank.intervalMs, mode: bank.mode, loop: bank.loop, intervalMs: bank.intervalMs };
    jsonResponse(res, 200, { banks: mockBanks, playback: mockPlayback });
  },
  'POST /api/banks/control': (req, res, body) => {
    const d = parseJsonBody(body);
    if (d.action === 'stop') mockPlayback.active = false;
    if (d.action === 'pause') mockPlayback.paused = true;
    if (d.action === 'resume') mockPlayback.paused = false;
    if (d.mode) mockPlayback.mode = d.mode;
    if (typeof d.loop === 'boolean') mockPlayback.loop = d.loop;
    jsonResponse(res, 200, { banks: mockBanks, playback: mockPlayback });
  },
  'POST /api/banks/solo': (req, res, body) => {
    const d = parseJsonBody(body);
    if (!mockEntryRefOk(d.entry)) return jsonResponse(res, 400, { error: 'entry ref out of range' });
    mockPlayback = { ...mockPlayback, active: true, paused: false, solo: true, bankId: '', bankName: (d.entry && d.entry.name) || 'Quick access', index: 0, count: 1, entryName: d.entry && d.entry.name };
    jsonResponse(res, 200, { banks: mockBanks, playback: mockPlayback });
  },
  'POST /api/pattern': (req, res) => jsonResponse(res, 200, { status: 'ok' }),
  'POST /api/image': (req, res) => jsonResponse(res, 200, { status: 'ok' }),
  'POST /api/live': (req, res) => jsonResponse(res, 200, { status: 'ok' }),
  'GET /api/sd/list': (req, res) => jsonResponse(res, 200, { files: ['demo1.pov', 'demo2.pov'] }),
  'GET /api/sd/info': (req, res) => jsonResponse(res, 200, {
    present: state.sdCardPresent,
    totalSpace: 4 * 1024 * 1024 * 1024,
    freeSpace: 2 * 1024 * 1024 * 1024
  }),
  'POST /api/sd/delete': (req, res) => jsonResponse(res, 200, { status: 'ok' }),
  'POST /api/sd/load': (req, res) => jsonResponse(res, 200, { status: 'ok' }),
  'GET /manifest.json': (req, res) => {
    res.writeHead(200, { 'Content-Type': 'application/json' });
    res.end(JSON.stringify({ name: 'Nebula Poi Control', short_name: 'Nebula Poi' }));
  },
  'GET /sw.js': (req, res) => {
    res.writeHead(200, { 'Content-Type': 'application/javascript' });
    res.end('self.addEventListener("install",()=>{});');
  }
};

function extractHtmlFromIno() {
  const inoPath = path.join(__dirname, 'esp32_firmware.ino');
  if (!fs.existsSync(inoPath)) return null;
  const content = fs.readFileSync(inoPath, 'utf8');
  const marker = 'String html = R"rawliteral(';
  const start = content.indexOf(marker);
  if (start === -1) return null;
  const htmlStart = start + marker.length;
  const end = content.indexOf(')rawliteral";', htmlStart);
  if (end === -1) return null;
  return content.substring(htmlStart, end);
}

const server = http.createServer((req, res) => {
  const method = req.method;
  const url = req.url.split('?')[0];
  const key = `${method} ${url}`;

  if (key === 'GET /' || key === 'GET /index.html') {
    let html = null;
    try {
      html = extractHtmlFromIno();
    } catch (_) {}
    if (!html) {
      const previewPath = path.join(__dirname, '..', 'esp32_firmware', 'web_preview.html');
      if (fs.existsSync(path.join(__dirname, 'web_preview.html'))) {
        html = fs.readFileSync(path.join(__dirname, 'web_preview.html'), 'utf8');
      } else if (fs.existsSync(previewPath)) {
        html = fs.readFileSync(previewPath, 'utf8');
      }
    }
    if (html) {
      res.writeHead(200, { 'Content-Type': 'text/html' });
      res.end(html.replace('PREVIEW MODE', 'MOCK SERVER TEST'));
    } else {
      res.writeHead(404);
      res.end('Not found');
    }
    return;
  }

  for (const [routeKey, routeHandler] of Object.entries(routes)) {
    if (routeKey === key && typeof routeHandler === 'function') {
      let body = '';
      req.on('data', chunk => body += chunk);
      req.on('end', () => routeHandler(req, res, body));
      return;
    }
  }

  res.writeHead(404);
  res.end();
});

server.listen(PORT, () => {
  console.log(`Mock web UI server: http://localhost:${PORT}`);
  console.log('Connect to test the ESP32 web interface.');
});
