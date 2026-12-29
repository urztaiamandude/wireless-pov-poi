
import React, { useState, useRef, useEffect, useCallback } from 'react';
import {
  Square, Sun, Smartphone, Save,
  Wifi, Upload, Terminal, Dices, Sparkles, Monitor, Activity,
  Crown, Users, Zap, Battery, BatteryLow, Shuffle,
  Music, Layers, SkipBack, SkipForward, Gauge, Image,
  HardDrive, Trash2, FolderOpen, RefreshCw, Download, Palette
} from 'lucide-react';
import { Device, PowerMode } from '../types';
import { useDebounce } from '../hooks';
import { hapticImpact, isNativePlatform } from '../nativeFeatures';
import { getDeviceBase, getDeviceHost, subscribeDeviceHost } from '../deviceAddress';
import { clampBrightness, clampFrameRate, clampPatternSpeed, FRAME_RATE_MAX_FPS, FRAME_RATE_MIN_FPS, MAX_BRIGHTNESS, RETRO_STROBE_PATTERN_ID, RETRO_STROBE_SPEED_MAX, PATTERN_SPEED_MAX, PATTERN_SPEED_MIN } from '../displayLimits';
import LiveDraw from './LiveDraw';
import { imageFileToRawRgb } from '../povImage';

// 144 LEDs/m. Must match kSpinLedPitchMm in SpinGeometry.h.
const kLedPitchMm = 1000 / 144;

/** Convert a hex color string like "#ff0000" to {r, g, b} for the firmware API */
const hexToRgb = (hex: string) => {
  let h = hex.replace('#', '').toLowerCase();
  if (h.length === 3) {
    h = h[0] + h[0] + h[1] + h[1] + h[2] + h[2];
  }
  h = h.padEnd(6, '0').substring(0, 6);
  return {
    r: parseInt(h.substring(0, 2), 16) || 0,
    g: parseInt(h.substring(2, 4), 16) || 0,
    b: parseInt(h.substring(4, 6), 16) || 0,
  };
};

interface DashboardProps {
  previewUrl: string | null;
}

const DEFAULT_DEVICES: Device[] = [
  { id: 'A1B2C3', name: 'POV_LEADER', ip: '192.168.4.1', status: 'Connected', type: 'success', isPlaying: false, brightness: 128 },
];

const DISPLAY_MODES = [
  { id: 0, label: 'Idle', icon: Square },
  { id: 1, label: 'Image', icon: Image },
  { id: 2, label: 'Pattern', icon: Sparkles },
  { id: 3, label: 'Sequence', icon: Layers },
  { id: 4, label: 'Live', icon: Activity },
];

const PATTERNS = [
  { id: 0,  label: 'Rainbow',       group: 'basic' },
  { id: 1,  label: 'Wave',          group: 'basic' },
  { id: 2,  label: 'Gradient',      group: 'basic' },
  { id: 3,  label: 'Sparkle',       group: 'basic' },
  { id: 4,  label: 'Fire',          group: 'basic' },
  { id: 5,  label: 'Comet',         group: 'basic' },
  { id: 6,  label: 'Breathing',     group: 'basic' },
  { id: 7,  label: 'Strobe',        group: 'basic' },
  { id: 8,  label: 'Meteor',        group: 'basic' },
  { id: 9,  label: 'Wipe',          group: 'basic' },
  { id: 10, label: 'Plasma',        group: 'basic' },
  { id: 11, label: 'VU Meter',      group: 'audio' },
  { id: 12, label: 'Pulse',         group: 'audio' },
  { id: 13, label: 'Audio Rainbow', group: 'audio' },
  { id: 14, label: 'Center Burst',  group: 'audio' },
  { id: 15, label: 'Audio Sparkle', group: 'audio' },
  { id: 16, label: 'Split Spin',    group: 'advanced' },
  { id: 17, label: 'Theater Chase', group: 'advanced' },
  { id: 18, label: 'Retro Strobe',  group: 'advanced' },
  { id: 19, label: 'Color Fade',    group: 'advanced' },
];

const SD_API_TIMEOUT_MS = 3000;

const POWER_MODES: { id: PowerMode; label: string; sub: string; icon: React.ElementType; color: string }[] = [
  { id: 'performance', label: 'Performance', sub: '240 MHz', icon: Zap,       color: 'bg-yellow-600 hover:bg-yellow-500' },
  { id: 'balanced',    label: 'Balanced',    sub: '160 MHz', icon: Gauge,     color: 'bg-blue-600   hover:bg-blue-500'   },
  { id: 'powersave',   label: 'Power Save',  sub: '80 MHz',  icon: Battery,   color: 'bg-green-700  hover:bg-green-600'  },
  { id: 'ultrasave',   label: 'Ultra Save',  sub: '80 MHz*', icon: BatteryLow,color: 'bg-slate-700  hover:bg-slate-600'  },
];

const Dashboard: React.FC<DashboardProps> = ({ previewUrl }) => {
  const [devices, setDevices] = useState<Device[]>(DEFAULT_DEVICES);
  const [deviceHost, setDeviceHost] = useState(getDeviceHost);
  useEffect(() => subscribeDeviceHost(setDeviceHost), []);
  const [selectedDeviceId, setSelectedDeviceId] = useState<string | null>(devices[0].id);
  const [isSyncMode, setIsSyncMode] = useState(true);
  const [filename, setFilename] = useState('pattern.bmp');
  const [isUploading, setIsUploading] = useState(false);
  const [isOnline, setIsOnline] = useState(false);
  const [logs, setLogs] = useState<{time: string, msg: string, color: string}[]>([]);
  const [localBrightness, setLocalBrightness] = useState<number>(128);

  // New control state
  const [currentMode, setCurrentMode] = useState<number>(0);
  const [contentIndex, setContentIndex] = useState<number>(0);
  const [currentPattern, setCurrentPattern] = useState<number>(0);
  const [localFrameRate, setLocalFrameRate] = useState<number>(60);
  const [powerMode, setPowerModeState] = useState<PowerMode>('balanced');
  const [maxContentIndex, setMaxContentIndex] = useState<number>(49);

  // Pattern configuration state
  const [patternSpeed, setPatternSpeed] = useState<number>(50);
  const [patternColor1, setPatternColor1] = useState<string>('#ff0000');
  const [patternColor2, setPatternColor2] = useState<string>('#0000ff');
  const [sequenceSlot, setSequenceSlot] = useState<number>(1);

  // SD Card state
  const [sdFiles, setSdFiles] = useState<string[]>([]);
  const [sdPresent, setSdPresent] = useState(false);
  const [sdTotalSpace, setSdTotalSpace] = useState<number>(0);
  const [sdFreeSpace, setSdFreeSpace] = useState<number>(0);
  const [sdLoading, setSdLoading] = useState(false);
  const [sdPatternPresets, setSdPatternPresets] = useState<string[]>([]);
  const [presetName, setPresetName] = useState<string>('');
  const [battery, setBattery] = useState<{
    present: boolean;
    pack: boolean;
    voltage: number;
    current: number;
    percent: number;
    runtimeMinutes: number;
    low: boolean;
    critical: boolean;
    cutoffPending: boolean;
    cutoffLatched: boolean;
  } | null>(null);
  const [packWarn, setPackWarn] = useState('10.50');
  const [packCritical, setPackCritical] = useState('9.60');
  const [packCutoff, setPackCutoff] = useState('9.00');
  const [packMah, setPackMah] = useState('1300');
  const [packCutoffEnabled, setPackCutoffEnabled] = useState(true);
  const [packConfigMessage, setPackConfigMessage] = useState('');
  const [packConfigError, setPackConfigError] = useState(false);
  const [selfTestLines, setSelfTestLines] = useState<string[]>([]);
  const [selfTestPass, setSelfTestPass] = useState<boolean | null>(null);
  const [selfTestBusy, setSelfTestBusy] = useState(false);
  const [spin, setSpin] = useState<{
    present: boolean;
    sample: boolean;
    syncEnabled: boolean;
    tracking: boolean;
    axis: string;
    degPerSec: number;
    rpm: number;
    revPerSec: number;
    fullScaleDps: number;
  } | null>(null);
  const [spinEnabled, setSpinEnabled] = useState(true);
  const [spinAuto, setSpinAuto] = useState(true);
  const [spinRadius, setSpinRadius] = useState('60');
  const [spinDegrees, setSpinDegrees] = useState('0.66');
  const [spinMinRate, setSpinMinRate] = useState('180');
  const [spinPitchMm, setSpinPitchMm] = useState('6.94');
  const [spinAxisLabel, setSpinAxisLabel] = useState('Z');
  const [spinFullScale, setSpinFullScale] = useState(2000);
  const [spinConfigMessage, setSpinConfigMessage] = useState('');
  const [spinConfigError, setSpinConfigError] = useState(false);

  const fileInputRef = useRef<HTMLInputElement>(null);
  const lastBrightnessInteraction = useRef<number>(0);
  const lastFrameRateInteraction = useRef<number>(0);
  const lastModeInteraction = useRef<number>(0);

  const activeDevice = devices.find(d => d.id === selectedDeviceId) || devices[0];

  const isSyncModeRef = useRef(isSyncMode);
  const devicesRef = useRef(devices);
  const activeDeviceRef = useRef(activeDevice);

  useEffect(() => {
    isSyncModeRef.current = isSyncMode;
  }, [isSyncMode]);

  useEffect(() => {
    devicesRef.current = devices;
  }, [devices]);

  useEffect(() => {
    activeDeviceRef.current = activeDevice;
  }, [activeDevice]);

  useEffect(() => {
    setLocalBrightness(activeDevice.brightness);
  }, [activeDevice.brightness]);

  useEffect(() => {
    const checkConnection = async () => {
      try {
        const base = getDeviceBase();
        const res = await fetch(`${base}/api/status`, { signal: AbortSignal.timeout(1500) });
        if (res.ok) {
          const data = await res.json();
          setIsOnline(true);
          const now = Date.now();
          if (typeof data.mode === 'number' && now - lastModeInteraction.current > 1000) setCurrentMode(data.mode);
          if (typeof data.brightness === 'number' && now - lastBrightnessInteraction.current > 1000) setLocalBrightness(data.brightness);
          if (typeof data.framerate === 'number' && now - lastFrameRateInteraction.current > 1000) setLocalFrameRate(clampFrameRate(data.framerate));
          if (typeof data.count === 'number' && data.count > 0) setMaxContentIndex(data.count - 1);
          if (typeof data.sdCardPresent === 'boolean') setSdPresent(data.sdCardPresent);
          if (typeof data.index === 'number' && now - lastModeInteraction.current > 1000) setContentIndex(data.index);

          // Sync power mode from device status (supports numeric enum or string id)
          if (typeof data.powerMode === 'number') {
            const mapped = (['performance', 'balanced', 'powersave', 'ultrasave'][data.powerMode] ?? 'balanced') as PowerMode;
            setPowerModeState(mapped);
          } else if (typeof data.powerMode === 'string') {
            const candidate = data.powerMode as PowerMode;
            if (POWER_MODES.some(p => p.id === candidate)) setPowerModeState(candidate);
          }
        } else {
          setIsOnline(false);
        }
      } catch {
        setIsOnline(false);
      }
    };
    checkConnection();
    const interval = setInterval(checkConnection, 5000);
    return () => clearInterval(interval);
  }, [deviceHost]);

  useEffect(() => {
    const loadBattery = async () => {
      try {
        const res = await fetch(`${getDeviceBase()}/api/battery`, { signal: AbortSignal.timeout(2000) });
        if (!res.ok) {
          setBattery(null);
          return;
        }
        const data = await res.json();
        setBattery({
          present: !!data.present,
          pack: !!data.pack,
          voltage: typeof data.voltage === 'number' ? data.voltage : 0,
          current: typeof data.current === 'number' ? data.current : 0,
          percent: typeof data.percent === 'number' ? data.percent : 0,
          runtimeMinutes: typeof data.runtimeMinutes === 'number' ? data.runtimeMinutes : -1,
          low: !!data.low,
          critical: !!data.critical,
          cutoffPending: !!data.cutoffPending,
          cutoffLatched: !!data.cutoffLatched,
        });
      } catch {
        setBattery(null);
      }
    };
    loadBattery();
    const interval = setInterval(loadBattery, 2000);
    return () => clearInterval(interval);
  }, [deviceHost]);

  useEffect(() => {
    const loadSpin = async () => {
      try {
        const res = await fetch(`${getDeviceBase()}/api/spin`, { signal: AbortSignal.timeout(2000) });
        if (!res.ok) {
          setSpin(null);
          return;
        }
        const data = await res.json();
        setSpin({
          present: !!data.present,
          sample: !!data.sample,
          syncEnabled: !!data.syncEnabled,
          tracking: !!data.tracking,
          axis: typeof data.axis === 'string' ? data.axis : 'Z',
          degPerSec: typeof data.degPerSec === 'number' ? data.degPerSec : 0,
          rpm: typeof data.rpm === 'number' ? data.rpm : 0,
          revPerSec: typeof data.revPerSec === 'number' ? data.revPerSec : 0,
          fullScaleDps: typeof data.fullScaleDps === 'number' ? data.fullScaleDps : 2000,
        });
      } catch {
        setSpin(null);
      }
    };
    loadSpin();
    const interval = setInterval(loadSpin, 2000);
    return () => clearInterval(interval);
  }, [deviceHost]);

  useEffect(() => {
    const loadConfig = async () => {
      try {
        const res = await fetch(`${getDeviceBase()}/api/battery/config`, { signal: AbortSignal.timeout(2000) });
        if (!res.ok) return;
        const data = await res.json();
        if (typeof data.warnVoltage === 'number') setPackWarn(data.warnVoltage.toFixed(2));
        if (typeof data.criticalVoltage === 'number') setPackCritical(data.criticalVoltage.toFixed(2));
        if (typeof data.cutoffVoltage === 'number') setPackCutoff(data.cutoffVoltage.toFixed(2));
        if (typeof data.capacityMah === 'number') setPackMah(String(data.capacityMah));
        if (typeof data.cutoffEnabled === 'boolean') setPackCutoffEnabled(data.cutoffEnabled);
      } catch {
        // The voltage poll still works if the config route is missing.
      }
    };
    loadConfig();
  }, [deviceHost]);

  useEffect(() => {
    const loadSpinConfig = async () => {
      try {
        const res = await fetch(`${getDeviceBase()}/api/spin/config`, { signal: AbortSignal.timeout(2000) });
        if (!res.ok) return;
        const data = await res.json();
        if (typeof data.syncEnabled === 'boolean') setSpinEnabled(data.syncEnabled);
        if (typeof data.autoPitch === 'boolean') setSpinAuto(data.autoPitch);
        if (typeof data.radiusCm === 'number') setSpinRadius(String(data.radiusCm));
        if (typeof data.degreesPerColumn === 'number') setSpinDegrees(data.degreesPerColumn.toFixed(2));
        if (typeof data.minRateDegPerSec === 'number') setSpinMinRate(String(data.minRateDegPerSec));
        if (typeof data.ledPitchMm === 'number') setSpinPitchMm(data.ledPitchMm.toFixed(2));
        if (typeof data.axis === 'string') setSpinAxisLabel(data.axis);
        if (typeof data.fullScaleDps === 'number') setSpinFullScale(data.fullScaleDps);
      } catch {
        // The live rate still updates if the config route is missing.
      }
    };
    loadSpinConfig();
  }, [deviceHost]);

  const savePackConfig = async () => {
    const warn = Number(packWarn);
    const critical = Number(packCritical);
    const cutoff = Number(packCutoff);
    const capacity = Number(packMah);
    if (!(warn > 6 && warn <= 12.6 && critical > 6 && critical <= 12.6 && cutoff > 6 && cutoff <= 12.6)) {
      setPackConfigError(true);
      setPackConfigMessage('Each voltage must be above 6 V and at most 12.6 V.');
      return;
    }
    if (!(cutoff < critical && critical < warn)) {
      setPackConfigError(true);
      setPackConfigMessage('Cutoff must be below critical, and critical below the warning.');
      return;
    }
    if (!(capacity >= 100 && capacity <= 20000)) {
      setPackConfigError(true);
      setPackConfigMessage('Capacity must be from 100 to 20000 mAh.');
      return;
    }
    try {
      const res = await fetch(`${getDeviceBase()}/api/battery/config`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          warnVoltage: warn,
          criticalVoltage: critical,
          cutoffVoltage: cutoff,
          cutoffEnabled: packCutoffEnabled,
          capacityMah: capacity,
        }),
        signal: AbortSignal.timeout(3000),
      });
      const body = await res.json().catch(() => ({}));
      setPackConfigError(!res.ok);
      setPackConfigMessage(res.ok ? 'Saved on the Teensy.' : (body.error || 'Rejected'));
    } catch {
      setPackConfigError(true);
      setPackConfigMessage('No reply from the poi.');
    }
  };

  const columnDegreesForRadius = (cm: number) => {
    const deg = (kLedPitchMm / (cm * 10)) * (180 / Math.PI);
    return Math.round(deg * 100) / 100;
  };

  const onSpinRadius = (value: string) => {
    setSpinRadius(value);
    if (!spinAuto) return;
    const cm = Number(value);
    if (cm >= 10 && cm <= 150) setSpinDegrees(columnDegreesForRadius(cm).toFixed(2));
  };

  const onSpinAuto = (on: boolean) => {
    setSpinAuto(on);
    if (!on) return;
    const cm = Number(spinRadius);
    if (cm >= 10 && cm <= 150) setSpinDegrees(columnDegreesForRadius(cm).toFixed(2));
  };

  const saveSpinConfig = async () => {
    const radius = Math.round(Number(spinRadius));
    const centi = Math.round(Number(spinDegrees) * 100);
    const minRate = Math.round(Number(spinMinRate));
    if (!(radius >= 10 && radius <= 150)) {
      setSpinConfigError(true);
      setSpinConfigMessage('Spin radius must be from 10 to 150 cm.');
      return;
    }
    if (!(centi >= 20 && centi <= 1000)) {
      setSpinConfigError(true);
      setSpinConfigMessage('Degrees per column must be from 0.2 to 10.');
      return;
    }
    if (!(minRate >= 30 && minRate <= 1500)) {
      setSpinConfigError(true);
      setSpinConfigMessage('Minimum rate must be from 30 to 1500 deg/s.');
      return;
    }
    try {
      const res = await fetch(`${getDeviceBase()}/api/spin/config`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          syncEnabled: spinEnabled,
          autoPitch: spinAuto,
          radiusCm: radius,
          degreesPerColumn: centi / 100,
          minRateDegPerSec: minRate,
        }),
        signal: AbortSignal.timeout(3000),
      });
      const body = await res.json().catch(() => ({}));
      setSpinConfigError(!res.ok);
      setSpinConfigMessage(res.ok ? 'Saved on the Teensy.' : (body.error || 'Rejected'));
      if (res.ok && typeof body.degreesPerColumn === 'number') {
        setSpinDegrees(body.degreesPerColumn.toFixed(2));
      }
    } catch {
      setSpinConfigError(true);
      setSpinConfigMessage('No reply from the poi.');
    }
  };

  const runSelfTest = async () => {
    setSelfTestBusy(true);
    try {
      const res = await fetch(`${getDeviceBase()}/api/selftest`, {
        method: 'POST',
        signal: AbortSignal.timeout(12000),
      });
      const body = await res.json().catch(() => ({}));
      const lines = Array.isArray(body.lines)
        ? body.lines.filter((line: unknown): line is string => typeof line === 'string')
        : [];
      if (lines.length === 0 && typeof body.error === 'string') lines.push(body.error);
      setSelfTestLines(lines);
      setSelfTestPass(typeof body.pass === 'boolean' ? body.pass : false);
    } catch {
      setSelfTestLines(['No reply from the poi.']);
      setSelfTestPass(false);
    }
    setSelfTestBusy(false);
  };

  useEffect(() => {
    let cancelled = false;
    (async () => {
      try {
        const res = await fetch(`${getDeviceBase()}/api/selftest`, { signal: AbortSignal.timeout(2000) });
        const body = await res.json();
        if (cancelled || !body || !Array.isArray(body.lines) || body.lines.length === 0) return;
        setSelfTestLines(body.lines.filter((line: unknown): line is string => typeof line === 'string'));
        setSelfTestPass(typeof body.pass === 'boolean' ? body.pass : null);
      } catch {
        // The card stays on "Not run" when the poi is offline.
      }
    })();
    return () => {
      cancelled = true;
    };
  }, []);

  // SD Card polling
  const refreshSdFiles = useCallback(async () => {
    const base = getDeviceBase();
    setSdLoading(true);
    try {
      const [listResult, infoResult, patternResult] = await Promise.allSettled([
        fetch(`${base}/api/sd/list`, { signal: AbortSignal.timeout(SD_API_TIMEOUT_MS) }),
        fetch(`${base}/api/sd/info`, { signal: AbortSignal.timeout(SD_API_TIMEOUT_MS) }),
        fetch(`${base}/api/sd/pattern/list`, { signal: AbortSignal.timeout(SD_API_TIMEOUT_MS) }),
      ]);
      if (listResult.status === 'fulfilled' && listResult.value.ok) {
        const listData = await listResult.value.json();
        setSdFiles(Array.isArray(listData.files) ? listData.files : []);
      }
      if (infoResult.status === 'fulfilled' && infoResult.value.ok) {
        const infoData = await infoResult.value.json();
        setSdPresent(!!infoData.present);
        if (typeof infoData.totalSpace === 'number') setSdTotalSpace(infoData.totalSpace);
        if (typeof infoData.freeSpace === 'number') setSdFreeSpace(infoData.freeSpace);
      }
      if (patternResult.status === 'fulfilled' && patternResult.value.ok) {
        const patternData = await patternResult.value.json();
        setSdPatternPresets(Array.isArray(patternData.presets) ? patternData.presets : []);
      }
    } catch { /* offline */ }
    setSdLoading(false);
  }, [deviceHost]);

  useEffect(() => {
    if (!isOnline) return;
    refreshSdFiles();
    const interval = setInterval(refreshSdFiles, 15000);
    return () => clearInterval(interval);
  }, [isOnline, refreshSdFiles]);

  const handleSdLoad = async (file: string) => {
    const base = getDeviceBase();
    try {
      const res = await fetch(`${base}/api/sd/load`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ filename: file }),
      });
      if (res.ok) {
        const body = await res.json() as { slot?: number };
        const slot = typeof body.slot === 'number' ? body.slot : undefined;
        addLog(`[SD] Loaded "${file}" from SD card${slot !== undefined ? ` into slot ${slot}` : ''}`, 'text-green-400');
        setCurrentMode(1);
        if (slot !== undefined) setContentIndex(slot);
      } else {
        addLog(`[SD] Failed to load "${file}": ${res.status}`, 'text-red-400');
      }
    } catch {
      addLog(`[SD] Network error loading "${file}"`, 'text-red-400');
    }
  };

  const handleSdRename = async (file: string) => {
    const stem = file.replace(/\.pov$/i, '');
    const next = window.prompt(`Rename ${stem} to`, stem);
    if (!next || next === stem) return;
    const base = getDeviceBase();
    try {
      const res = await fetch(`${base}/api/sd/rename`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ from: stem, to: next }),
      });
      const body = await res.json().catch(() => ({} as { sync?: string; error?: string }));
      if (!res.ok) {
        addLog(`[SD] Rename failed: ${body.error || res.status}`, 'text-red-400');
        return;
      }
      addLog(
        body.sync === 'failed' || body.sync === 'offline' || body.sync === 'conflict'
          ? `[SD] Renamed "${stem}" here; paired storage is ${body.sync}`
          : `[SD] Renamed "${stem}" to "${next}"`,
        body.sync === 'failed' || body.sync === 'conflict' ? 'text-red-400' : 'text-yellow-400',
      );
      refreshSdFiles();
    } catch {
      addLog(`[SD] Network error renaming "${file}"`, 'text-red-400');
    }
  };

  const handleSdDelete = async (file: string) => {
    const base = getDeviceBase();
    try {
      const res = await fetch(`${base}/api/sd/delete`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ filename: file }),
      });
      const body = await res.json().catch(() => ({} as { sync?: string }));
      if (res.ok && body.sync !== 'failed' && body.sync !== 'conflict') {
        addLog(
          body.sync === 'offline' || body.sync === 'queued'
            ? `[SD] Deleted "${file}" here; paired storage is ${body.sync}`
            : `[SD] Deleted "${file}" from SD card`,
          body.sync === 'offline' || body.sync === 'queued' ? 'text-amber-400' : 'text-yellow-400',
        );
        setSdFiles(prev => prev.filter(f => f !== file));
      } else if (res.ok) {
        addLog(`[SD] Deleted "${file}" here, but paired storage ${body.sync}`, 'text-red-400');
        setSdFiles(prev => prev.filter(f => f !== file));
      } else {
        addLog(`[SD] Failed to delete "${file}": ${res.status}`, 'text-red-400');
      }
    } catch {
      addLog(`[SD] Network error deleting "${file}"`, 'text-red-400');
    }
  };

  const handleSdPatternLoad = async (name: string) => {
    const base = getDeviceBase();
    try {
      const res = await fetch(`${base}/api/sd/pattern/load`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ name }),
      });
      if (res.ok) {
        addLog(`[SD] Pattern preset "${name}" loaded`, 'text-green-400');
      } else {
        addLog(`[SD] Failed to load preset "${name}": ${res.status}`, 'text-red-400');
      }
    } catch {
      addLog(`[SD] Network error loading preset "${name}"`, 'text-red-400');
    }
  };

  const handleSdPatternSave = async (name: string) => {
    const base = getDeviceBase();
    try {
      const res = await fetch(`${base}/api/sd/pattern/save`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ name }),
      });
      if (res.ok) {
        addLog(`[SD] Pattern preset "${name}" saved`, 'text-green-400');
        await refreshSdFiles();
      } else {
        addLog(`[SD] Failed to save preset "${name}": ${res.status}`, 'text-red-400');
      }
    } catch {
      addLog(`[SD] Network error saving preset "${name}"`, 'text-red-400');
    }
  };

  const addLog = (msg: string, color: string = 'text-slate-400') => {
    const now = new Date();
    const time = `${String(now.getHours()).padStart(2, '0')}:${String(now.getMinutes()).padStart(2, '0')}:${String(now.getSeconds()).padStart(2, '0')}`;
    setLogs(prev => [{ time, msg, color }, ...prev].slice(0, 50));
  };

  const updateDevice = (id: string, updates: Partial<Device>) => {
    setDevices(prev => prev.map(d => d.id === id ? { ...d, ...updates } : d));
  };

  const debouncedBrightnessUpdate = useDebounce(
    useCallback(async (brightness: number) => {
      const targets = isSyncModeRef.current ? [devicesRef.current[0]] : [activeDeviceRef.current];
      for (const dev of targets) {
        try {
          const base = getDeviceBase();
          const res = await fetch(`${base}/api/brightness`, {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ brightness }),
          });
          if (res.ok) {
            addLog(`[OK] Brightness set to ${brightness} on ${dev.name}`, 'text-green-400');
          } else {
            const errText = await res.text();
            addLog(`[Error] Brightness set failed on ${dev.name}: ${res.status} ${errText}`, 'text-red-400');
          }
        } catch {
          addLog(`[Error] Failed to set brightness on ${dev.name}`, 'text-red-400');
        }
      }
    }, []),
    200
  );

  const debouncedFrameRateUpdate = useDebounce(
    useCallback(async (fps: number) => {
      const targets = isSyncModeRef.current ? [devicesRef.current[0]] : [activeDeviceRef.current];
      for (const dev of targets) {
        try {
          const base = getDeviceBase();
          const res = await fetch(`${base}/api/framerate`, {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ framerate: fps }),
          });
          if (res.ok) {
            addLog(`[OK] Frame rate set to ${fps} FPS on ${dev.name}`, 'text-green-400');
          } else {
            const errText = await res.text();
            addLog(`[Error] Frame rate set failed on ${dev.name}: ${res.status} ${errText}`, 'text-red-400');
          }
        } catch {
          addLog(`[Error] Failed to set frame rate on ${dev.name}`, 'text-red-400');
        }
      }
    }, []),
    300
  );

  const handleBrightnessChange = (value: number) => {
    lastBrightnessInteraction.current = Date.now();
    setLocalBrightness(value);
    updateDevice(activeDevice.id, { brightness: value });
    debouncedBrightnessUpdate(value);
  };

  const handleFrameRateChange = (value: number) => {
    const fps = clampFrameRate(value);
    lastFrameRateInteraction.current = Date.now();
    setLocalFrameRate(fps);
    debouncedFrameRateUpdate(fps);
  };

  // Send updated pattern config (speed/colors) without changing the pattern type
  const sendPatternConfig = useCallback(async (speed: number, color1: string, color2: string) => {
    const targets = isSyncModeRef.current ? [devicesRef.current[0]] : [activeDeviceRef.current];
    for (const dev of targets) {
      try {
        const base = getDeviceBase();
        await fetch(`${base}/api/pattern`, {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({
            index: currentPattern,
            type: currentPattern,
            speed: clampPatternSpeed(currentPattern, speed),
            color1: hexToRgb(color1),
            color2: hexToRgb(color2),
          }),
        });
      } catch { /* offline */ }
    }
  }, [currentPattern]);

  const debouncedPatternConfig = useDebounce(sendPatternConfig, 300);

  const handlePatternSpeedChange = (value: number) => {
    setPatternSpeed(value);
    debouncedPatternConfig(value, patternColor1, patternColor2);
  };

  const handlePatternColor1Change = (value: string) => {
    setPatternColor1(value);
    debouncedPatternConfig(patternSpeed, value, patternColor2);
  };

  const handlePatternColor2Change = (value: string) => {
    setPatternColor2(value);
    debouncedPatternConfig(patternSpeed, patternColor1, value);
  };

  const handleModeSelect = async (mode: number) => {
    lastModeInteraction.current = Date.now();
    setCurrentMode(mode);
    hapticImpact('medium');
    const targets = isSyncMode ? [devices[0]] : [activeDevice];
    for (const dev of targets) {
      try {
        const base = getDeviceBase();
        const res = await fetch(`${base}/api/mode`, {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ mode, index: mode === 2 ? currentPattern : mode === 3 ? sequenceSlot : contentIndex }),
        });
        if (res.ok) {
          addLog(`[OK] Mode → ${DISPLAY_MODES[mode]?.label} on ${dev.name}`, 'text-cyan-400');
        } else {
          const errText = await res.text();
          addLog(`[Error] Mode change failed on ${dev.name}: ${res.status} ${errText}`, 'text-red-400');
        }
      } catch {
        addLog(`[Error] Mode change failed on ${dev.name}`, 'text-red-400');
      }
    }
  };

  const handlePatternSelect = async (patternId: number) => {
    setCurrentPattern(patternId);
    setCurrentMode(2);
    hapticImpact('light');
    const targets = isSyncMode ? [devices[0]] : [activeDevice];
    for (const dev of targets) {
      try {
        const base = getDeviceBase();
        const speed = clampPatternSpeed(patternId, patternSpeed);
        if (speed !== patternSpeed) setPatternSpeed(speed);
        const resPattern = await fetch(`${base}/api/pattern`, {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ index: patternId, type: patternId, speed, color1: hexToRgb(patternColor1), color2: hexToRgb(patternColor2) }),
        });
        if (!resPattern.ok) {
          const errText = await resPattern.text();
          throw new Error(`HTTP ${resPattern.status} ${errText}`);
        }
        const resMode = await fetch(`${base}/api/mode`, {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ mode: 2, index: patternId }),
        });
        if (!resMode.ok) {
          const errText = await resMode.text();
          throw new Error(`HTTP ${resMode.status} ${errText}`);
        }
        addLog(`[OK] Pattern → ${PATTERNS[patternId]?.label} on ${dev.name}`, 'text-purple-400');
      } catch (err) {
        addLog(`[Error] Pattern change failed on ${dev.name}${err instanceof Error ? ': ' + err.message : ''}`, 'text-red-400');
      }
    }
  };

  const handleContentNav = async (delta: number) => {
    const next = Math.max(0, Math.min(maxContentIndex, contentIndex + delta));
    setContentIndex(next);
    const targets = isSyncMode ? [devices[0]] : [activeDevice];
    for (const dev of targets) {
      try {
        const base = getDeviceBase();
        const res = await fetch(`${base}/api/mode`, {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ mode: currentMode, index: next }),
        });
        if (res.ok) {
          addLog(`[OK] Content index → ${next} on ${dev.name}`, 'text-cyan-400');
        } else {
          const errText = await res.text();
          addLog(`[Error] Content nav failed on ${dev.name}: ${res.status} ${errText}`, 'text-red-400');
        }
      } catch {
        addLog(`[Error] Content nav failed on ${dev.name}`, 'text-red-400');
      }
    }
  };

  const handleSequenceSlotChange = async (slot: number) => {
    setSequenceSlot(slot);
    if (currentMode !== 3) return;
    lastModeInteraction.current = Date.now();
    const targets = isSyncMode ? [devices[0]] : [activeDevice];
    for (const dev of targets) {
      try {
        const base = getDeviceBase();
        const res = await fetch(`${base}/api/mode`, {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ mode: 3, index: slot }),
        });
        if (res.ok) {
          addLog(`[OK] Sequence slot → ${slot === 0 ? 'Demo' : `User ${slot}`} on ${dev.name}`, 'text-cyan-400');
        } else {
          const errText = await res.text();
          addLog(`[Error] Sequence slot change failed on ${dev.name}: ${res.status} ${errText}`, 'text-red-400');
        }
      } catch {
        addLog(`[Error] Sequence slot change failed on ${dev.name}`, 'text-red-400');
      }
    }
  };

  const handlePowerMode = async (mode: PowerMode) => {
    setPowerModeState(mode);
    const targets = isSyncMode ? [devices[0]] : [activeDevice];
    for (const dev of targets) {
      try {
        const base = getDeviceBase();
        const res = await fetch(`${base}/api/power/mode`, {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ mode }),
        });
        if (res.ok) {
          addLog(`[OK] Power → ${mode} on ${dev.name}`, 'text-yellow-400');
        } else {
          const errText = await res.text();
          addLog(`[Error] Power mode failed on ${dev.name}: ${res.status} ${errText}`, 'text-red-400');
        }
      } catch {
        addLog(`[Error] Power mode failed on ${dev.name}`, 'text-red-400');
      }
    }
  };

  const handleFileUpload = async (e: React.ChangeEvent<HTMLInputElement>) => {
    const file = e.target.files?.[0];
    e.target.value = '';
    if (!file) return;

    setIsUploading(true);
    let raw: { blob: Blob; filename: string };
    try {
      raw = await imageFileToRawRgb(file);
    } catch {
      addLog(`[Error] Could not convert ${file.name} to raw RGB`, 'text-red-500');
      setIsUploading(false);
      return;
    }

    const targets = isSyncMode ? devices : [activeDevice];
    for (const target of targets) {
      addLog(`[Sync] Pushing ${raw.filename} to ${target.name}...`, 'text-amber-400');
      const formData = new FormData();
      formData.append('file', raw.blob, raw.filename);

      try {
        const base = getDeviceBase();
        const res = await fetch(`${base}/api/image`, { method: 'POST', body: formData });
        const body = await res.json().catch(() => ({} as { sync?: string }));
        if (res.ok && body.sync !== 'failed' && body.sync !== 'conflict') {
          const paired = body.sync === 'offline' || body.sync === 'queued';
          updateDevice(target.id, {
            status: paired ? `Saved locally, pair ${body.sync}` : `Stored: ${raw.filename}`,
            type: paired ? 'info' : 'success',
          });
          addLog(
            paired
              ? `[SD] ${raw.filename} saved here; paired storage is ${body.sync}`
              : `[OK] ${target.name} stored ${raw.filename}`,
            paired ? 'text-amber-400' : 'text-green-400',
          );
        } else if (res.ok) {
          addLog(`[SD] ${raw.filename} saved here, but paired storage ${body.sync}`, 'text-red-400');
          updateDevice(target.id, { status: `Pair sync ${body.sync}`, type: 'error' });
        } else {
          throw new Error(`HTTP ${res.status}`);
        }
      } catch {
        addLog(`[Error] Failed to sync to ${target.name}`, 'text-red-500');
        updateDevice(target.id, { status: 'Upload failed', type: 'error' });
      }
    }

    setIsUploading(false);
    setFilename(raw.filename);
    addLog(`[Fleet] Upload sequence complete.`, 'text-green-400');
  };

  const handleGlobalAction = async (action: 'play' | 'stop' | 'brightness' | 'load' | 'random', value?: string | number) => {
    const targets = isSyncMode ? [devices[0]] : [activeDevice];

    for (const dev of targets) {
      addLog(`[CMD] ${action.toUpperCase()} -> ${dev.name}`, 'text-cyan-400');
      try {
        let method = 'POST';

        if (action === 'play' || action === 'stop' || action === 'random') {
          let mode = 0;
          let index = 0;

          if (action === 'stop') {
            mode = 0;
            index = 0;
          } else if (action === 'play') {
            mode = 3;
            index = 0;
          } else if (action === 'random') {
            mode = 2;
            index = Math.floor(Math.random() * PATTERNS.length);
          }

          setCurrentMode(mode);
          if (action === 'random') setCurrentPattern(index);
          const base = getDeviceBase();
          if (action === 'random') {
            const speed = clampPatternSpeed(index, patternSpeed);
            if (index === RETRO_STROBE_PATTERN_ID) setPatternSpeed(speed);
            const patternRes = await fetch(`${base}/api/pattern`, {
              method: 'POST',
              headers: { 'Content-Type': 'application/json' },
              body: JSON.stringify({
                index,
                type: index,
                speed,
                color1: hexToRgb(patternColor1),
                color2: hexToRgb(patternColor2),
              }),
            });
            if (!patternRes.ok) {
              const errText = await patternRes.text();
              throw new Error(`HTTP ${patternRes.status} ${errText}`);
            }
          }
          const res = await fetch(`${base}/api/mode`, {
            method,
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ mode, index }),
          });
          if (!res.ok) {
            const errText = await res.text();
            throw new Error(`HTTP ${res.status} ${errText}`);
          }
        } else if (action === 'brightness') {
          const base = getDeviceBase();
          const res = await fetch(`${base}/api/brightness`, {
            method,
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ brightness: clampBrightness(Number(value)) })
          });
          if (!res.ok) {
            const errText = await res.text();
            throw new Error(`HTTP ${res.status} ${errText}`);
          }
        } else if (action === 'load') {
          if (!value) throw new Error('Filename is required for load action');
          const base = getDeviceBase();
          const res = await fetch(`${base}/api/sd/load`, {
            method,
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ filename: value })
          });
          if (!res.ok) {
            const errText = await res.text();
            throw new Error(`HTTP ${res.status} ${errText}`);
          }
        }

        if (isSyncMode) {
          devices.forEach(d => {
            if (action === 'play') updateDevice(d.id, { isPlaying: true, status: 'Synced Play' });
            else if (action === 'stop') updateDevice(d.id, { isPlaying: false, status: 'Synced Stop' });
            else if (action === 'brightness') updateDevice(d.id, { brightness: value as number });
          });
        } else {
          if (action === 'play') updateDevice(dev.id, { isPlaying: true, status: 'Solo Running' });
          else if (action === 'stop') updateDevice(dev.id, { isPlaying: false, status: 'Solo Stopped' });
        }

        addLog(`[OK] ${dev.name} acknowledged.`, 'text-green-400');
      } catch {
        addLog(`[Network] ${dev.name} connection failed.`, 'text-red-400');
        updateDevice(dev.id, { status: 'Unreachable', type: 'error' });
      }
    }
  };

  const activePowerMode = POWER_MODES.find(p => p.id === powerMode);

  return (
    <div className="space-y-6 pb-20 lg:pb-0">
      <header className="flex flex-col md:flex-row md:items-center justify-between gap-4">
        <div>
          <div className="flex items-center gap-2 mb-1">
            <h2 className="text-2xl lg:text-3xl font-bold text-white leading-none">Fleet Control</h2>
            <div className={`px-2 py-0.5 rounded-full text-[8px] font-black uppercase tracking-widest flex items-center gap-1 ${isOnline ? 'bg-green-500/10 text-green-500' : 'bg-red-500/10 text-red-500'}`}>
              <Activity size={10} className={isOnline ? 'animate-pulse' : ''} />
              {isOnline ? 'Active' : 'Offline'}
            </div>
          </div>
          <p className="text-slate-500 text-xs font-medium">Managing {devices.length} POV Units • SSID: POV-POI-WiFi</p>
        </div>
        <div className="flex bg-slate-900 border border-slate-800 rounded-xl p-1 shadow-inner">
          <button
            onClick={() => setIsSyncMode(true)}
            className={`px-4 py-2 rounded-lg text-[10px] font-black uppercase tracking-widest transition-all flex items-center gap-2 ${isSyncMode ? 'bg-purple-600 text-white shadow-lg' : 'text-slate-500'}`}
          >
            <Users size={14} /> Synchronized
          </button>
          <button
            onClick={() => setIsSyncMode(false)}
            className={`px-4 py-2 rounded-lg text-[10px] font-black uppercase tracking-widest transition-all flex items-center gap-2 ${!isSyncMode ? 'bg-slate-700 text-white shadow-lg' : 'text-slate-500'}`}
          >
            <Smartphone size={14} /> Independent
          </button>
        </div>
      </header>

      <div className="grid grid-cols-1 lg:grid-cols-12 gap-6">
        <div className="lg:col-span-4 space-y-4">
          <div className="bg-slate-900 border border-slate-800 rounded-2xl p-2 space-y-1">
            {devices.map((device, idx) => (
              <button
                key={device.id}
                onClick={() => setSelectedDeviceId(device.id)}
                className={`w-full text-left p-4 rounded-xl transition-all border ${
                  selectedDeviceId === device.id
                    ? 'bg-slate-800 border-cyan-500/30'
                    : 'bg-transparent border-transparent opacity-60 grayscale'
                }`}
              >
                <div className="flex items-center justify-between">
                  <div className="flex items-center gap-3">
                    {idx === 0 ? <Crown size={14} className="text-yellow-500" /> : <Smartphone size={14} className="text-slate-500" />}
                    <span className="text-sm font-bold text-slate-200">{device.name}</span>
                  </div>
                  <div className={`w-2 h-2 rounded-full ${device.isPlaying ? 'bg-green-500 animate-pulse' : 'bg-slate-600'}`} />
                </div>
                <div className="text-[10px] mt-1 text-slate-500 font-mono">{isNativePlatform() ? deviceHost : device.ip} • {device.status}</div>
              </button>
            ))}
          </div>

          <div className="bg-black border border-slate-800 rounded-2xl overflow-hidden shadow-2xl">
            <div className="p-3 bg-slate-900/80 border-b border-slate-800 flex items-center justify-between">
              <span className="text-[8px] font-black text-slate-500 uppercase tracking-widest flex items-center gap-2">
                <Monitor size={12} className="text-pink-500" /> Mirror Output
              </span>
              {isSyncMode && <div className="px-1.5 py-0.5 bg-purple-500/10 text-purple-400 text-[7px] font-black rounded border border-purple-500/20 uppercase tracking-widest">Dual-Link</div>}
            </div>
            <div className="aspect-[4/1] bg-black relative">
              {previewUrl && <img src={previewUrl} alt="Preview" className="w-full h-full object-cover opacity-90 blur-[1px]" />}
              <div className="absolute inset-0 bg-gradient-to-t from-black via-transparent to-transparent opacity-60" />
            </div>
          </div>

          <div className="bg-slate-900/60 border border-slate-800 rounded-2xl p-4 space-y-2">
            <div className="text-[9px] font-black text-slate-500 uppercase tracking-widest flex items-center gap-2">
              {(battery?.cutoffLatched || battery?.cutoffPending || battery?.critical || battery?.low) ? <BatteryLow size={12} className="text-red-400" /> : <Battery size={12} className="text-green-400" />}
              Pack
            </div>
            {!battery || !battery.present ? (
              <div className="text-xs text-slate-400">No INA219 reading. Bench supply, or nothing answered at 0x40.</div>
            ) : !battery.pack ? (
              <div className="text-xs text-slate-400">Sensor is up. No 3S pack on the shunt ({battery.voltage.toFixed(2)} V). Under 6 V does not arm the cutoff.</div>
            ) : (
              <>
                <div className={`text-lg font-bold font-mono ${battery.cutoffLatched || battery.critical ? 'text-red-400' : battery.cutoffPending || battery.low ? 'text-amber-400' : 'text-green-400'}`}>
                  {battery.voltage.toFixed(2)} V · {Math.round(battery.percent)}%
                </div>
                <div className="text-[10px] text-slate-400 font-mono">
                  {battery.current.toFixed(2)} A
                  {battery.runtimeMinutes >= 0 ? ` · ~${battery.runtimeMinutes} min` : ''}
                </div>
                <div className={`text-[10px] ${battery.cutoffLatched || battery.cutoffPending || battery.low ? 'text-amber-300' : 'text-slate-500'}`}>
                  {battery.cutoffLatched
                    ? 'Cutoff latched. The buck stays off until a power cycle.'
                    : battery.cutoffPending
                      ? 'Under the cutoff. The buck turns off if this holds for about 3 seconds.'
                      : battery.critical
                        ? 'Critical. Brightness is capped and the strip blinks.'
                        : battery.low
                          ? 'Low pack. LED brightness is capped.'
                          : 'Warning caps brightness. Cutoff holds the buck off until a power cycle.'}
                </div>
              </>
            )}
            <div className="grid grid-cols-2 gap-2 pt-2">
              <label className="text-[10px] font-bold text-slate-500 uppercase tracking-widest">
                Warn V
                <input value={packWarn} onChange={e => setPackWarn(e.target.value)} type="number" min={6.01} max={12.6} step={0.01} className="mt-1 w-full bg-slate-950 border border-slate-700 rounded-lg px-2 py-2 text-sm text-white font-mono normal-case tracking-normal" />
              </label>
              <label className="text-[10px] font-bold text-slate-500 uppercase tracking-widest">
                Critical V
                <input value={packCritical} onChange={e => setPackCritical(e.target.value)} type="number" min={6.01} max={12.6} step={0.01} className="mt-1 w-full bg-slate-950 border border-slate-700 rounded-lg px-2 py-2 text-sm text-white font-mono normal-case tracking-normal" />
              </label>
              <label className="text-[10px] font-bold text-slate-500 uppercase tracking-widest">
                Cutoff V
                <input value={packCutoff} onChange={e => setPackCutoff(e.target.value)} type="number" min={6.01} max={12.6} step={0.01} className="mt-1 w-full bg-slate-950 border border-slate-700 rounded-lg px-2 py-2 text-sm text-white font-mono normal-case tracking-normal" />
              </label>
              <label className="text-[10px] font-bold text-slate-500 uppercase tracking-widest">
                mAh
                <input value={packMah} onChange={e => setPackMah(e.target.value)} type="number" min={100} max={20000} step={1} className="mt-1 w-full bg-slate-950 border border-slate-700 rounded-lg px-2 py-2 text-sm text-white font-mono normal-case tracking-normal" />
              </label>
            </div>
            <label className="flex items-center gap-2 text-xs text-slate-300">
              <input type="checkbox" checked={packCutoffEnabled} onChange={e => setPackCutoffEnabled(e.target.checked)} className="accent-emerald-400" />
              Cutoff enabled. Teensy pin 2 drives the buck EN pin low and stays there.
            </label>
            <button type="button" onClick={savePackConfig} className="w-full py-2 rounded-lg bg-slate-800 hover:bg-slate-700 text-xs font-bold text-white">
              Save pack limits
            </button>
            {packConfigMessage && (
              <p className={`text-xs ${packConfigError ? 'text-rose-300' : 'text-emerald-300'}`}>{packConfigMessage}</p>
            )}
          </div>

          <div className="bg-slate-900/60 border border-slate-800 rounded-2xl p-4 space-y-2">
            <div className="text-[9px] font-black text-slate-500 uppercase tracking-widest flex items-center gap-2">
              <Gauge size={12} className="text-sky-400" />
              Spin
            </div>
            {!spin || !spin.present ? (
              <div className="text-xs text-slate-400">No GY-521 reading. Column timing stays on the frame rate.</div>
            ) : (
              <>
                <div className={`text-lg font-bold font-mono ${spin.tracking ? 'text-sky-300' : 'text-slate-200'}`}>
                  {Math.abs(spin.revPerSec).toFixed(2)} rev/s · {Math.abs(spin.rpm).toFixed(0)} RPM
                </div>
                <div className="text-[10px] text-slate-400 font-mono">
                  {spin.degPerSec.toFixed(0)} deg/s
                  {spin.tracking ? ' · columns tracking spin' : ' · fixed column timing'}
                </div>
              </>
            )}
            <div className="grid grid-cols-2 gap-2 pt-2">
              <label className="text-[10px] font-bold text-slate-500 uppercase tracking-widest">
                Radius cm
                <input value={spinRadius} onChange={e => onSpinRadius(e.target.value)} type="number" min={10} max={150} step={1} className="mt-1 w-full bg-slate-950 border border-slate-700 rounded-lg px-2 py-2 text-sm text-white font-mono normal-case tracking-normal" />
              </label>
              <label className="text-[10px] font-bold text-slate-500 uppercase tracking-widest">
                Deg / column
                <input value={spinDegrees} onChange={e => setSpinDegrees(e.target.value)} type="number" min={0.2} max={10} step={0.01} disabled={spinAuto} className="mt-1 w-full bg-slate-950 border border-slate-700 rounded-lg px-2 py-2 text-sm text-white font-mono normal-case tracking-normal disabled:opacity-60" />
              </label>
              <label className="text-[10px] font-bold text-slate-500 uppercase tracking-widest">
                Min deg/s
                <input value={spinMinRate} onChange={e => setSpinMinRate(e.target.value)} type="number" min={30} max={1500} step={1} className="mt-1 w-full bg-slate-950 border border-slate-700 rounded-lg px-2 py-2 text-sm text-white font-mono normal-case tracking-normal" />
              </label>
            </div>
            <label className="flex items-center gap-2 text-xs text-slate-300">
              <input type="checkbox" checked={spinAuto} onChange={e => onSpinAuto(e.target.checked)} className="accent-sky-400" />
              Auto: one column equals the LED pitch at this radius
            </label>
            <label className="flex items-center gap-2 text-xs text-slate-300">
              <input type="checkbox" checked={spinEnabled} onChange={e => setSpinEnabled(e.target.checked)} className="accent-sky-400" />
              Match column timing to spin speed
            </label>
            <p className="text-[10px] text-slate-500">
              Axis {spin?.axis || spinAxisLabel}, full scale ±{spin?.fullScaleDps || spinFullScale} deg/s. LED pitch {spinPitchMm} mm. The image tiles around the circle at this angle per column. It is not stretched to fill one turn. The board sits parallel to the spin plane, so axis Z is the axle.
            </p>
            <button type="button" onClick={saveSpinConfig} className="w-full py-2 rounded-lg bg-slate-800 hover:bg-slate-700 text-xs font-bold text-white">
              Save spin settings
            </button>
            {spinConfigMessage && (
              <p className={`text-xs ${spinConfigError ? 'text-rose-300' : 'text-emerald-300'}`}>{spinConfigMessage}</p>
            )}
          </div>

          <div className="bg-slate-900/60 border border-slate-800 rounded-2xl p-4 space-y-2">
            <div className="text-[9px] font-black text-slate-500 uppercase tracking-widest flex items-center gap-2">
              <Activity size={12} className="text-amber-400" />
              Bring-up self-test
            </div>
            <p className="text-[10px] text-slate-500">
              Checks the I2C chips, the shunt, the gyro, a dim LED walk, the UART, and the SD card. It does not drive pin 2, and the walk stays at brightness 16.
            </p>
            <button
              type="button"
              onClick={runSelfTest}
              disabled={selfTestBusy}
              className="w-full py-2 rounded-lg bg-slate-800 hover:bg-slate-700 text-xs font-bold text-white disabled:opacity-60"
            >
              {selfTestBusy ? 'Running self-test' : 'Run self-test'}
            </button>
            <pre className={`text-[11px] font-mono whitespace-pre-wrap ${selfTestPass === true ? 'text-emerald-300' : selfTestPass === false ? 'text-rose-300' : 'text-slate-300'}`}>
              {selfTestLines.length ? selfTestLines.join('\n') : 'Not run.'}
            </pre>
          </div>

          {/* Power Mode Card */}
          <div className="bg-slate-900/60 border border-slate-800 rounded-2xl p-4 space-y-3">
            <div className="text-[9px] font-black text-slate-500 uppercase tracking-widest flex items-center gap-2">
              {activePowerMode && <activePowerMode.icon size={12} className="text-yellow-400" />}
              Power Mode
            </div>
            <div className="grid grid-cols-2 gap-2">
              {POWER_MODES.map(pm => (
                <button
                  key={pm.id}
                  onClick={() => handlePowerMode(pm.id)}
                  className={`p-2.5 rounded-xl text-white text-[10px] font-bold flex flex-col items-center gap-1 transition-all active:scale-95 border ${
                    powerMode === pm.id
                      ? `${pm.color} border-white/20 shadow-lg`
                      : 'bg-slate-800 border-slate-700 opacity-60'
                  }`}
                >
                  <pm.icon size={14} />
                  <span>{pm.label}</span>
                  <span className="text-[8px] opacity-70 font-mono">{pm.sub}</span>
                </button>
              ))}
            </div>
          </div>
        </div>

        <div className="lg:col-span-8 space-y-4">
          {/* Mode Selector */}
          <div className="bg-slate-900/60 border border-slate-800 rounded-2xl p-4">
            <div className="text-[9px] font-black text-slate-500 uppercase tracking-widest mb-3">Display Mode</div>
            <div className="flex gap-2 flex-wrap">
              {DISPLAY_MODES.map(m => (
                <button
                  key={m.id}
                  onClick={() => handleModeSelect(m.id)}
                  className={`flex-1 min-w-[80px] py-3 px-2 rounded-xl text-[11px] font-bold flex flex-col items-center gap-1.5 transition-all active:scale-95 border ${
                    currentMode === m.id
                      ? 'bg-cyan-600 border-cyan-400/30 text-white shadow-lg shadow-cyan-900/20'
                      : 'bg-slate-800 border-slate-700 text-slate-400 hover:bg-slate-700'
                  }`}
                >
                  <m.icon size={16} />
                  {m.label}
                </button>
              ))}
            </div>
          </div>

          {/* Content Navigation (Image mode) */}
          {currentMode === 1 && (
            <div className="bg-slate-900/60 border border-slate-800 rounded-2xl p-4">
              <div className="text-[9px] font-black text-slate-500 uppercase tracking-widest mb-3">
                Image Navigation
              </div>
              <div className="flex items-center gap-3">
                <button
                  onClick={() => handleContentNav(-1)}
                  disabled={contentIndex === 0}
                  className="p-3 bg-slate-800 hover:bg-slate-700 disabled:opacity-30 text-white rounded-xl transition-all active:scale-95 border border-slate-700"
                >
                  <SkipBack size={18} />
                </button>
                <div className="flex-1 text-center">
                  <span className="text-slate-500 text-[9px] uppercase tracking-widest block">Index</span>
                  <span className="text-white font-mono text-xl font-bold">{contentIndex}</span>
                </div>
                <button
                  onClick={() => handleContentNav(1)}
                  disabled={contentIndex >= maxContentIndex}
                  className="p-3 bg-slate-800 hover:bg-slate-700 disabled:opacity-30 text-white rounded-xl transition-all active:scale-95 border border-slate-700"
                >
                  <SkipForward size={18} />
                </button>
              </div>
            </div>
          )}

          {currentMode === 4 && (
            <LiveDraw />
          )}

          {/* Sequence Slot Selector (Sequence mode) */}
          {currentMode === 3 && (
            <div className="bg-slate-900/60 border border-slate-800 rounded-2xl p-4">
              <div className="text-[9px] font-black text-slate-500 uppercase tracking-widest mb-3">
                Sequence Slot
              </div>
              <div className="grid grid-cols-5 gap-1.5">
                {[0, 1, 2, 3, 4].map(slot => (
                  <button
                    key={slot}
                    onClick={() => handleSequenceSlotChange(slot)}
                    className={`py-2.5 px-1 rounded-xl text-[10px] font-bold transition-all active:scale-95 border ${
                      sequenceSlot === slot
                        ? 'bg-cyan-600 border-cyan-400/30 text-white shadow-lg'
                        : 'bg-slate-800 border-slate-700 text-slate-400 hover:bg-slate-700'
                    }`}
                  >
                    {slot === 0 ? 'Demo' : `User ${slot}`}
                  </button>
                ))}
              </div>
            </div>
          )}

          {/* SD Card File Manager */}
          {sdPresent && (
            <div className="bg-slate-900/60 border border-slate-800 rounded-2xl p-4">
              <div className="flex items-center justify-between mb-3">
                <div className="text-[9px] font-black text-slate-500 uppercase tracking-widest flex items-center gap-1.5">
                  <HardDrive size={12} className="text-emerald-400" /> SD Card
                </div>
                <div className="flex items-center gap-2">
                  <span className="text-[9px] text-slate-500 font-mono">
                    {sdTotalSpace > 0 ? `${((sdTotalSpace - sdFreeSpace) / 1048576).toFixed(0)} / ${(sdTotalSpace / 1048576).toFixed(0)} MB` : '—'}
                  </span>
                  <button
                    onClick={refreshSdFiles}
                    disabled={sdLoading}
                    className="p-1.5 bg-slate-800 hover:bg-slate-700 disabled:opacity-30 text-slate-400 rounded-lg transition-all border border-slate-700"
                  >
                    <RefreshCw size={12} className={sdLoading ? 'animate-spin' : ''} />
                  </button>
                </div>
              </div>

              {/* Images */}
              <div className="text-[8px] text-slate-600 uppercase tracking-widest mb-1.5">Images</div>
              {sdFiles.length === 0 ? (
                <div className="text-[10px] text-slate-600 text-center py-2 mb-2">
                  {sdLoading ? 'Scanning SD card…' : 'No .pov files found on SD card'}
                </div>
              ) : (
                <div className="space-y-1 max-h-40 overflow-y-auto mb-3">
                  {sdFiles.map(file => (
                    <div key={file} className="flex items-center gap-2 bg-slate-800/50 rounded-lg px-3 py-2 border border-slate-700/50 group">
                      <FolderOpen size={12} className="text-slate-500 shrink-0" />
                      <span className="flex-1 text-[10px] text-slate-300 font-mono truncate">{file}</span>
                      <button
                        onClick={() => handleSdLoad(file)}
                        className="p-1.5 bg-cyan-600/80 hover:bg-cyan-500 text-white rounded-lg transition-all opacity-70 group-hover:opacity-100"
                        title="Load image into the next user PSRAM slot"
                      >
                        <Download size={11} />
                      </button>
                      <button
                        onClick={() => handleSdRename(file)}
                        className="p-1.5 bg-slate-600/80 hover:bg-slate-500 text-white rounded-lg transition-all opacity-70 group-hover:opacity-100"
                        title="Rename image"
                      >
                        Aa
                      </button>
                      <button
                        onClick={() => handleSdDelete(file)}
                        className="p-1.5 bg-red-600/80 hover:bg-red-500 text-white rounded-lg transition-all opacity-70 group-hover:opacity-100"
                        title="Delete file"
                      >
                        <Trash2 size={11} />
                      </button>
                    </div>
                  ))}
                </div>
              )}

              {/* Pattern Presets */}
              <div className="text-[8px] text-slate-600 uppercase tracking-widest mb-1.5">Pattern Presets</div>
              <div className="flex items-center gap-1.5 mb-2">
                <input
                  type="text"
                  value={presetName}
                  onChange={e => setPresetName(e.target.value.replace(/[^a-zA-Z0-9_-]/g, '').slice(0, 20))}
                  placeholder="preset name"
                  className="flex-1 bg-slate-950 border border-slate-700 rounded-lg px-2 py-1.5 text-[10px] text-white font-mono outline-none focus:ring-1 focus:ring-cyan-500/50"
                />
                <button
                  onClick={() => { const name = presetName.trim() || 'default'; handleSdPatternSave(name); }}
                  className="px-3 py-1.5 bg-cyan-600/80 hover:bg-cyan-500 text-white rounded-lg text-[9px] font-bold transition-all active:scale-95 flex items-center gap-1"
                >
                  <Save size={10} /> Save
                </button>
              </div>
              {sdPatternPresets.length === 0 ? (
                <div className="text-[10px] text-slate-600 text-center py-2">
                  {sdLoading ? 'Scanning…' : 'No pattern presets on SD card'}
                </div>
              ) : (
                <div className="space-y-1 max-h-32 overflow-y-auto">
                  {sdPatternPresets.map(preset => (
                    <div key={preset} className="flex items-center gap-2 bg-slate-800/50 rounded-lg px-3 py-2 border border-slate-700/50 group">
                      <Sparkles size={12} className="text-slate-500 shrink-0" />
                      <span className="flex-1 text-[10px] text-slate-300 font-mono truncate">{preset}</span>
                      <button
                        onClick={() => handleSdPatternLoad(preset)}
                        className="p-1.5 bg-cyan-600/80 hover:bg-cyan-500 text-white rounded-lg transition-all opacity-70 group-hover:opacity-100"
                        title="Load pattern preset"
                      >
                        <Download size={11} />
                      </button>
                    </div>
                  ))}
                </div>
              )}
            </div>
          )}

          {/* Pattern Panel (Pattern mode) */}
          {currentMode === 2 && (
            <div className="bg-slate-900/60 border border-slate-800 rounded-2xl p-4">
              <div className="flex items-center justify-between mb-3">
                <div className="text-[9px] font-black text-slate-500 uppercase tracking-widest">Patterns</div>
                <div className="text-[9px] text-cyan-400 font-mono">{PATTERNS.find(p => p.id === currentPattern)?.label ?? '—'}</div>
              </div>

              <div className="space-y-3">
                <div>
                  <div className="text-[8px] text-slate-600 uppercase tracking-widest mb-1.5">Basic</div>
                  <div className="grid grid-cols-4 gap-1.5">
                    {PATTERNS.filter(p => p.group === 'basic').map(p => (
                      <button
                        key={p.id}
                        onClick={() => handlePatternSelect(p.id)}
                        className={`py-2 px-1 rounded-lg text-[9px] font-bold transition-all active:scale-95 border ${
                          currentPattern === p.id
                            ? 'bg-indigo-600 border-indigo-400/30 text-white'
                            : 'bg-slate-800 border-slate-700 text-slate-400 hover:bg-slate-700'
                        }`}
                      >
                        {p.label}
                      </button>
                    ))}
                  </div>
                </div>

                <div>
                  <div className="text-[8px] text-slate-600 uppercase tracking-widest mb-1.5 flex items-center gap-1">
                    <Music size={9} /> Audio Reactive
                  </div>
                  <div className="grid grid-cols-3 gap-1.5">
                    {PATTERNS.filter(p => p.group === 'audio').map(p => (
                      <button
                        key={p.id}
                        onClick={() => handlePatternSelect(p.id)}
                        className={`py-2 px-1 rounded-lg text-[9px] font-bold transition-all active:scale-95 border ${
                          currentPattern === p.id
                            ? 'bg-pink-600 border-pink-400/30 text-white'
                            : 'bg-slate-800 border-slate-700 text-slate-400 hover:bg-slate-700'
                        }`}
                      >
                        {p.label}
                      </button>
                    ))}
                  </div>
                </div>

                <div>
                  <div className="text-[8px] text-slate-600 uppercase tracking-widest mb-1.5">Advanced</div>
                  <div className="grid grid-cols-3 gap-1.5">
                    {PATTERNS.filter(p => p.group === 'advanced').map(p => (
                      <button
                        key={p.id}
                        onClick={() => handlePatternSelect(p.id)}
                        className={`py-2 px-1 rounded-lg text-[9px] font-bold transition-all active:scale-95 border ${
                          currentPattern === p.id
                            ? 'bg-violet-600 border-violet-400/30 text-white'
                            : 'bg-slate-800 border-slate-700 text-slate-400 hover:bg-slate-700'
                        }`}
                      >
                        {p.label}
                      </button>
                    ))}
                  </div>
                </div>

                {/* Pattern Speed */}
                <div className="bg-slate-950/50 p-3 rounded-xl border border-slate-800">
                  <div className="flex justify-between items-center mb-2">
                    <label className="text-[9px] font-black text-slate-500 uppercase tracking-widest flex items-center gap-1.5">
                      <Gauge size={11} className="text-orange-400" /> Speed
                    </label>
                    <span className="text-orange-400 font-mono text-[10px]">{clampPatternSpeed(currentPattern, patternSpeed)}</span>
                  </div>
                  <input
                    type="range"
                    min={PATTERN_SPEED_MIN}
                    max={currentPattern === RETRO_STROBE_PATTERN_ID ? RETRO_STROBE_SPEED_MAX : PATTERN_SPEED_MAX}
                    value={clampPatternSpeed(currentPattern, patternSpeed)}
                    onChange={e => { const v = parseInt(e.target.value); if (!isNaN(v)) handlePatternSpeedChange(clampPatternSpeed(currentPattern, v)); }}
                    className="w-full h-1.5 bg-slate-800 rounded-lg appearance-none cursor-pointer accent-orange-500"
                  />
                  <div className="flex justify-between text-[8px] text-slate-600 font-mono mt-1">
                    <span>{PATTERN_SPEED_MIN}</span>
                    <span>{currentPattern === RETRO_STROBE_PATTERN_ID ? `${RETRO_STROBE_SPEED_MAX} (RGB flag uses bit 7)` : PATTERN_SPEED_MAX}</span>
                  </div>
                </div>

                {/* Pattern Colors */}
                <div className="grid grid-cols-2 gap-2">
                  <div className="bg-slate-950/50 p-3 rounded-xl border border-slate-800">
                    <label className="text-[9px] font-black text-slate-500 uppercase tracking-widest flex items-center gap-1.5 mb-2">
                      <Palette size={11} className="text-pink-400" /> Color 1
                    </label>
                    <input
                      type="color" value={patternColor1}
                      onChange={e => handlePatternColor1Change(e.target.value)}
                      className="w-full h-8 rounded-lg cursor-pointer border border-slate-700 bg-transparent"
                    />
                  </div>
                  <div className="bg-slate-950/50 p-3 rounded-xl border border-slate-800">
                    <label className="text-[9px] font-black text-slate-500 uppercase tracking-widest flex items-center gap-1.5 mb-2">
                      <Palette size={11} className="text-cyan-400" /> Color 2
                    </label>
                    <input
                      type="color" value={patternColor2}
                      onChange={e => handlePatternColor2Change(e.target.value)}
                      className="w-full h-8 rounded-lg cursor-pointer border border-slate-700 bg-transparent"
                    />
                  </div>
                </div>
              </div>
            </div>
          )}

          <div className="bg-slate-900/60 border border-slate-800 rounded-3xl p-6 lg:p-8 backdrop-blur-xl">
            <div className="grid grid-cols-1 md:grid-cols-2 gap-6">
              <div className="space-y-4">
                <div className="flex gap-3">
                  <button
                    onClick={() => handleGlobalAction('play')}
                    className="flex-1 py-8 bg-green-600 hover:bg-green-500 text-white rounded-2xl font-black text-xl shadow-xl shadow-green-900/20 active:scale-95 transition-all"
                  >
                    PLAY
                  </button>
                  <button
                    onClick={() => handleGlobalAction('stop')}
                    className="flex-1 py-8 bg-red-600 hover:bg-red-500 text-white rounded-2xl font-black text-xl shadow-xl shadow-red-900/20 active:scale-95 transition-all"
                  >
                    STOP
                  </button>
                </div>
                <button
                  onClick={() => handleGlobalAction('random')}
                  className="w-full py-5 bg-slate-800 hover:bg-slate-700 text-slate-200 border border-slate-700 rounded-2xl font-bold flex items-center justify-center gap-3 active:scale-95 transition-all"
                >
                  <Shuffle size={20} className="text-indigo-400" /> RANDOM PATTERN
                </button>
              </div>

              <div className="space-y-4">
                {/* Brightness */}
                <div className="bg-slate-950/50 p-5 rounded-2xl border border-slate-800">
                  <div className="flex justify-between items-center mb-3">
                    <label className="text-[10px] font-black text-slate-500 uppercase tracking-widest flex items-center gap-2">
                      <Sun size={14} className="text-yellow-500" /> Brightness
                    </label>
                    <span className="text-cyan-400 font-mono text-sm">{Math.round((localBrightness / MAX_BRIGHTNESS) * 100)}%</span>
                  </div>
                  <input
                    type="range" min="0" max={MAX_BRIGHTNESS} value={localBrightness}
                    onChange={(e) => { const v = parseInt(e.target.value); if (!isNaN(v)) handleBrightnessChange(clampBrightness(v)); }}
                    className="w-full h-2 bg-slate-800 rounded-lg appearance-none cursor-pointer accent-cyan-500"
                  />
                </div>

                {/* Frame Rate */}
                <div className="bg-slate-950/50 p-5 rounded-2xl border border-slate-800">
                  <div className="flex justify-between items-center mb-3">
                    <label className="text-[10px] font-black text-slate-500 uppercase tracking-widest flex items-center gap-2">
                      <Gauge size={14} className="text-blue-400" /> Frame Rate
                    </label>
                    <span className="text-cyan-400 font-mono text-sm">{localFrameRate} FPS</span>
                  </div>
                  <input
                    type="range"
                    min={FRAME_RATE_MIN_FPS}
                    max={FRAME_RATE_MAX_FPS}
                    value={clampFrameRate(localFrameRate)}
                    onChange={(e) => { const v = parseInt(e.target.value); if (!isNaN(v)) handleFrameRateChange(v); }}
                    className="w-full h-2 bg-slate-800 rounded-lg appearance-none cursor-pointer accent-blue-500"
                  />
                  <div className="flex justify-between text-[8px] text-slate-600 font-mono mt-1">
                    <span>{FRAME_RATE_MIN_FPS} FPS</span>
                    <span>{FRAME_RATE_MAX_FPS} FPS</span>
                  </div>
                </div>

                {/* Upload */}
                <div className="bg-slate-950/50 p-4 rounded-2xl border border-slate-800 flex items-center gap-4">
                  <div className="flex-1">
                    <div className="text-[8px] font-black text-slate-600 uppercase mb-1">Active Asset</div>
                    <div className="text-xs text-slate-300 font-mono truncate max-w-[120px]">{filename}</div>
                  </div>
                  <button
                    onClick={() => fileInputRef.current?.click()}
                    disabled={isUploading}
                    className="w-12 h-12 bg-purple-600 hover:bg-purple-500 disabled:opacity-50 text-white rounded-xl flex items-center justify-center shadow-lg shadow-purple-900/20"
                  >
                    {isUploading ? <Wifi size={18} className="animate-pulse" /> : <Upload size={20} />}
                  </button>
                  <input type="file" ref={fileInputRef} onChange={handleFileUpload} className="hidden" accept="image/*" />
                </div>
              </div>
            </div>
          </div>

          <div className="bg-black/80 rounded-2xl p-4 font-mono text-[10px] h-32 flex flex-col border border-slate-800">
            <div className="flex items-center justify-between mb-2 text-slate-600 border-b border-slate-900 pb-2">
              <span className="flex items-center gap-1"><Terminal size={10} /> FLEET_SYNC_MONITOR</span>
              <span>{isSyncMode ? 'MULTICAST_ON • ESP-NOW mirror' : 'P2P_ONLY'}</span>
            </div>
            <div className="overflow-y-auto flex-1 custom-scrollbar space-y-1">
              {logs.length === 0 && (
                <div className="text-slate-700">Connect to POV-POI-WiFi and start issuing commands...</div>
              )}
              {logs.map((log, i) => (
                <div key={i} className={`${log.color} flex gap-2`}>
                  <span className="text-slate-700 shrink-0">{log.time}</span>
                  <span>{log.msg}</span>
                </div>
              ))}
            </div>
          </div>
        </div>
      </div>
    </div>
  );
};

export default Dashboard;
