import React, { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import { Flame, Power, Radio, Shuffle, Upload } from 'lucide-react';
import { getDeviceBase } from '../deviceAddress';
import { createRawRGB } from '../povImage';
import {
  STARTER_BANK,
  STARTER_COLUMNS,
  STARTER_LEDS,
  drawPatternStrip,
  patternPixel,
} from '../starterBank';

/**
 * Pattern Library: starter Bank A (13 image patterns, 180x32) plus the
 * special slots, using only the existing REST API.
 *
 * Design inspiration only; no source from these projects is copied:
 * - WLED (Christian Schwinne / Aircoookie and individual WLED
 *   contributors, EUPL-1.2) for the web-app shell around a pattern
 *   picker. https://github.com/wled/WLED
 * - Open Pixel Poi (Mitch Lustig, GPL-3.0) for treating patterns as
 *   images the performer picks and uploads.
 *   https://github.com/Mitchlol/Open-Pixel-Poi
 * - SmartPoi (Tom Hastings / GitHub tomjuggler; no license published)
 *   for grouping patterns into families and putting Fire, Blackout,
 *   Shuffle, and Live Stream in special slots.
 *   https://github.com/tomjuggler/SmartPoi_ESP32
 *   https://github.com/tomjuggler/SmartPoiOffline
 *
 * Uploads go through POST /api/image (the handler shows the image and
 * reports the assigned slot). Fire is firmware pattern 4 via
 * POST /api/pattern + POST /api/mode. Blackout is mode 0. Live frames
 * already exist: Dashboard LiveDraw posts POST /api/live, and the
 * Teensy shows liveBuffer in mode 4. This Pattern Library Live Stream
 * slot stays disabled because it is not wired to that flow. There is
 * no firmware idle-animation support yet, so the idle/fire preview
 * below is a simulation of how the strip would look, not a claim
 * about firmware behavior.
 *
 * Preview geometry is leash poi geometry: the hand is the rotation
 * center, the strip sits out at the spin radius (60 cm to mid-strip by
 * default) and sweeps an arc, and the 180-column image tiles at the
 * fixed angular pitch (LED pitch / radius) instead of stretching
 * across 360 degrees. LED 0 is the bottom of the image along the
 * strip, never the center of rotation.
 */

type Family = 'generated' | 'images' | 'sequences' | 'special';
type PreviewMode = 'pattern' | 'fire';

const FAMILIES: { id: Family; label: string; hint: string }[] = [
  { id: 'generated', label: 'Generated', hint: 'procedural Bank A' },
  { id: 'images', label: 'Images', hint: 'graphic Bank A' },
  { id: 'sequences', label: 'Sequences', hint: 'Bank A in order' },
  { id: 'special', label: 'Special', hint: 'fire · blackout · shuffle' },
];

const IDLE_RPM = 20;
const SPIN_RADIUS_MM = 600;
const LED_PITCH_MM = 1000 / 144;
// Angular pitch of one image column, so the arc at the spin radius
// equals one LED pitch. At 60 cm this is about 0.66 degrees.
const RADIANS_PER_COLUMN = LED_PITCH_MM / SPIN_RADIUS_MM;
const COLUMNS_PER_REV = Math.round((2 * Math.PI) / RADIANS_PER_COLUMN);

interface Status {
  kind: 'ok' | 'error' | 'info';
  text: string;
}

const StarterBank: React.FC = () => {
  // A1 Nebula Spiral is index 0 and belongs to generated, so the
  // opening tab matches the selected thumbnail.
  const [family, setFamily] = useState<Family>('generated');
  const [selected, setSelected] = useState(0);
  const [rpm, setRpm] = useState(95);
  const [previewMode, setPreviewMode] = useState<PreviewMode>('pattern');
  const [busy, setBusy] = useState<string | null>(null);
  const [status, setStatus] = useState<Status | null>(null);

  const selectedPattern = STARTER_BANK[selected];
  const idle = rpm < IDLE_RPM;

  const visible = useMemo(() => {
    if (family === 'generated' || family === 'images') {
      return STARTER_BANK.map((p, i) => ({ pattern: p, index: i }))
        .filter(({ pattern }) => pattern.family === family);
    }
    return STARTER_BANK.map((pattern, index) => ({ pattern, index }));
  }, [family]);

  const handleFamily = (next: Family) => {
    setPreviewMode('pattern');
    if (next === family) {
      // Tapping the active family steps to the next pattern in it.
      const pos = visible.findIndex(({ index }) => index === selected);
      const step = visible[(pos + 1) % visible.length];
      if (step) setSelected(step.index);
      return;
    }
    setFamily(next);
    if (next === 'generated' || next === 'images') {
      const first = STARTER_BANK.findIndex((p) => p.family === next);
      if (STARTER_BANK[selected].family !== next && first >= 0) {
        setSelected(first);
      }
    }
  };

  const postJson = async (path: string, body: unknown): Promise<void> => {
    const res = await fetch(`${getDeviceBase()}${path}`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(body),
    });
    if (!res.ok) {
      const text = await res.text().catch(() => '');
      throw new Error(`HTTP ${res.status}${text ? ` ${text}` : ''}`);
    }
  };

  const uploadPattern = useCallback(async (index: number): Promise<void> => {
    const pattern = STARTER_BANK[index];
    setPreviewMode('pattern');
    setBusy(`upload-${index}`);
    setStatus(null);
    try {
      const canvas = document.createElement('canvas');
      drawPatternStrip(canvas, pattern.name);
      const { blob, filename } = createRawRGB(canvas);
      const formData = new FormData();
      formData.append('file', blob, filename);
      const res = await fetch(`${getDeviceBase()}/api/image`, {
        method: 'POST',
        body: formData,
      });
      if (!res.ok) {
        const text = await res.text().catch(() => '');
        throw new Error(`HTTP ${res.status}${text ? ` ${text}` : ''}`);
      }
      const json = (await res.json().catch(() => ({}))) as {
        slot?: number;
        width?: number;
        height?: number;
      };
      const slot = typeof json.slot === 'number' ? `slot ${json.slot}` : 'an image slot';
      setStatus({
        kind: 'ok',
        text: `${pattern.slot} ${pattern.name} uploaded to ${slot} and showing on the poi.`,
      });
    } catch (err) {
      setStatus({
        kind: 'error',
        text: `Upload of ${pattern.name} failed: ${
          err instanceof Error ? err.message : 'check the poi connection'
        }`,
      });
    } finally {
      setBusy(null);
    }
  }, []);

  const handleShuffle = async () => {
    let next = selected;
    while (next === selected) {
      next = Math.floor(Math.random() * STARTER_BANK.length);
    }
    setSelected(next);
    setFamily(STARTER_BANK[next].family);
    setPreviewMode('pattern');
    await uploadPattern(next);
  };

  const handleFire = async () => {
    setBusy('fire');
    setStatus(null);
    setPreviewMode('fire');
    try {
      // Firmware pattern 4 is Fire; /api/pattern only configures it,
      // /api/mode switches the display to it.
      await postJson('/api/pattern', {
        index: 4,
        type: 4,
        speed: 50,
        color1: { r: 255, g: 90, b: 0 },
        color2: { r: 255, g: 200, b: 40 },
      });
      await postJson('/api/mode', { mode: 2, index: 4 });
      setStatus({ kind: 'ok', text: 'Fire (firmware pattern 4) is showing on the poi.' });
    } catch (err) {
      setStatus({
        kind: 'error',
        text: `Fire failed: ${err instanceof Error ? err.message : 'check the poi connection'}`,
      });
    } finally {
      setBusy(null);
    }
  };

  const handleBlackout = async () => {
    setBusy('blackout');
    setStatus(null);
    setPreviewMode('pattern');
    try {
      await postJson('/api/mode', { mode: 0, index: 0 });
      setStatus({ kind: 'ok', text: 'Blackout sent: LEDs off (mode 0).' });
    } catch (err) {
      setStatus({
        kind: 'error',
        text: `Blackout failed: ${
          err instanceof Error ? err.message : 'check the poi connection'
        }`,
      });
    } finally {
      setBusy(null);
    }
  };

  return (
    <div className="space-y-6">
      <header>
        <h2 className="text-2xl font-bold text-white">Pattern Library</h2>
        <p className="text-sm text-slate-400 mt-1">
          Starter Bank A: 13 image patterns, {STARTER_COLUMNS} columns × {STARTER_LEDS} LEDs.
          Pick one, preview the spin, then upload it to the poi. Patterns are rendered
          procedurally here and by <code className="text-slate-300">scripts/generate_starter_bank.py</code>.
        </p>
      </header>

      <section
        aria-label="Spin preview"
        className="bg-slate-900 border border-slate-800 rounded-xl p-4"
      >
        <div className="flex flex-col md:flex-row gap-4">
          <SpinPreview
            patternName={selectedPattern.name}
            previewMode={previewMode}
            rpm={rpm}
            idle={idle}
          />
          <div className="flex-1 space-y-4">
            <div>
              <p className="text-[11px] uppercase tracking-widest text-slate-500">
                {previewMode === 'fire' ? 'Special slot' : `Bank A · ${selectedPattern.slot}`}
              </p>
              <h3 className="text-xl font-semibold text-white">
                {previewMode === 'fire' ? 'Fire' : selectedPattern.name}
              </h3>
              <p className="text-sm text-slate-400">
                {idle
                  ? `Idle simulation below ${IDLE_RPM} RPM: dim and slow. This is a preview only; the firmware has no idle animation yet (mode 0 is LEDs off).`
                  : previewMode === 'fire'
                    ? 'Fire preview simulation. On the poi this is firmware pattern 4.'
                    : `${selectedPattern.blurb}. The image tiles around the circle at fixed angular pitch; it is not stretched to 360°.`}
              </p>
            </div>

            <div>
              <label htmlFor="starter-rpm" className="text-sm text-slate-300">
                Gyro (simulated): <span className="font-semibold text-white">{rpm} RPM</span>
                {idle && <span className="ml-2 text-amber-300">idle</span>}
              </label>
              <input
                id="starter-rpm"
                type="range"
                min={0}
                max={180}
                step={1}
                value={rpm}
                onChange={(e) => setRpm(Number(e.target.value))}
                className="w-full accent-cyan-400"
              />
              <div className="flex justify-between text-[11px] text-slate-500">
                <span>0</span>
                <span>{IDLE_RPM} idle threshold</span>
                <span>180</span>
              </div>
            </div>

            <div className="flex flex-wrap gap-2">
              <button
                type="button"
                aria-pressed={previewMode === 'pattern'}
                onClick={() => setPreviewMode('pattern')}
                className={`px-3 py-2 rounded-lg text-sm font-medium ${
                  previewMode === 'pattern'
                    ? 'bg-cyan-600 text-white'
                    : 'bg-slate-800 text-slate-300 hover:bg-slate-700'
                }`}
              >
                Preview pattern
              </button>
              <button
                type="button"
                aria-pressed={previewMode === 'fire'}
                onClick={() => setPreviewMode('fire')}
                className={`px-3 py-2 rounded-lg text-sm font-medium ${
                  previewMode === 'fire'
                    ? 'bg-orange-600 text-white'
                    : 'bg-slate-800 text-slate-300 hover:bg-slate-700'
                }`}
              >
                Preview fire
              </button>
              <button
                type="button"
                disabled={busy !== null}
                onClick={() => uploadPattern(selected)}
                className="inline-flex items-center gap-2 px-4 py-2 rounded-lg text-sm font-semibold bg-purple-600 text-white hover:bg-purple-500 disabled:opacity-50 disabled:cursor-not-allowed"
              >
                <Upload size={16} aria-hidden />
                {busy === `upload-${selected}`
                  ? 'Uploading…'
                  : `Upload ${selectedPattern.slot} to poi`}
              </button>
            </div>

            {status && (
              <p
                role="status"
                aria-live="polite"
                className={`text-sm rounded-lg px-3 py-2 ${
                  status.kind === 'error'
                    ? 'bg-red-950 text-red-300 border border-red-900'
                    : 'bg-emerald-950 text-emerald-300 border border-emerald-900'
                }`}
              >
                {status.text}
              </p>
            )}
          </div>
        </div>
        <p className="text-[11px] text-slate-500 mt-3">
          Preview: hand at the center, strip out at the 60 cm spin radius sweeping an arc.
          LED 0 is the bottom of the image along the strip.
        </p>
      </section>

      <section aria-label="Pattern families">
        <div className="grid grid-cols-2 md:grid-cols-4 gap-2" role="group" aria-label="Families">
          {FAMILIES.map((f) => (
            <button
              key={f.id}
              type="button"
              aria-pressed={family === f.id}
              title={family === f.id ? 'Tap again to step to the next pattern' : undefined}
              onClick={() => handleFamily(f.id)}
              className={`rounded-xl border px-3 py-3 text-left transition-colors ${
                family === f.id
                  ? 'bg-slate-800 border-cyan-500 text-white'
                  : 'bg-slate-900 border-slate-800 text-slate-300 hover:bg-slate-800/60'
              }`}
            >
              <span className="block font-semibold">{f.label}</span>
              <span className="block text-[11px] text-slate-500">{f.hint}</span>
            </button>
          ))}
        </div>
        <p className="text-[11px] text-slate-500 mt-2">
          Tap the active family again to step through its patterns.
          {family === 'sequences' &&
            ' Sequences play Bank A in slot order; build and deploy a sequence in Image Lab.'}
          {family === 'special' && ' Special slots are below the bank.'}
        </p>
      </section>

      <section aria-label="Bank A patterns">
        <h3 className="text-sm font-semibold uppercase tracking-widest text-slate-400 mb-2">
          Bank A — image patterns
        </h3>
        <div className="grid grid-cols-2 sm:grid-cols-3 lg:grid-cols-4 gap-2">
          {visible.map(({ pattern, index }) => (
            <button
              key={pattern.slot}
              type="button"
              aria-pressed={index === selected}
              aria-label={`${pattern.slot} ${pattern.name}`}
              onClick={() => {
                setSelected(index);
                setPreviewMode('pattern');
              }}
              className={`rounded-xl border p-2 text-left bg-slate-900 transition-colors ${
                index === selected
                  ? 'border-cyan-400 ring-1 ring-cyan-400'
                  : 'border-slate-800 hover:bg-slate-800/60'
              }`}
            >
              <PatternThumb name={pattern.name} />
              <span className="block mt-2 text-sm font-medium text-white">{pattern.name}</span>
              <span className="block text-[11px] text-slate-500">
                {pattern.slot} · {pattern.blurb}
              </span>
            </button>
          ))}
        </div>
      </section>

      <section
        aria-label="Special slots"
        className={`rounded-xl border p-4 bg-slate-900 ${
          family === 'special' ? 'border-orange-500' : 'border-slate-800'
        }`}
      >
        <h3 className="text-sm font-semibold uppercase tracking-widest text-slate-400 mb-3">
          Special slots
        </h3>
        <div className="grid grid-cols-2 lg:grid-cols-4 gap-2">
          <button
            type="button"
            disabled={busy !== null}
            onClick={handleFire}
            className="rounded-xl bg-orange-950 border border-orange-900 px-3 py-3 text-left text-orange-200 hover:bg-orange-900/60 disabled:opacity-50"
          >
            <Flame size={18} aria-hidden />
            <span className="block font-semibold mt-1">Fire</span>
            <span className="block text-[11px] text-orange-300/70">
              {busy === 'fire' ? 'Sending…' : 'firmware pattern 4'}
            </span>
          </button>
          <button
            type="button"
            disabled={busy !== null}
            onClick={handleBlackout}
            className="rounded-xl bg-black border border-slate-800 px-3 py-3 text-left text-slate-200 hover:bg-slate-900 disabled:opacity-50"
          >
            <Power size={18} aria-hidden />
            <span className="block font-semibold mt-1">Blackout</span>
            <span className="block text-[11px] text-slate-500">
              {busy === 'blackout' ? 'Sending…' : 'LEDs off, mode 0'}
            </span>
          </button>
          <button
            type="button"
            disabled
            aria-disabled="true"
            title="Live frames already work on the Dashboard (POST /api/live, Teensy mode 4). This Pattern Library slot is not wired to that flow yet."
            className="rounded-xl bg-slate-900 border border-slate-800 px-3 py-3 text-left text-slate-500 cursor-not-allowed"
          >
            <Radio size={18} aria-hidden />
            <span className="block font-semibold mt-1">Live Stream</span>
            <span className="block text-[11px]">on Dashboard LiveDraw; not wired here</span>
          </button>
          <button
            type="button"
            disabled={busy !== null}
            onClick={handleShuffle}
            className="rounded-xl bg-slate-800 border border-slate-700 px-3 py-3 text-left text-slate-100 hover:bg-slate-700 disabled:opacity-50"
          >
            <Shuffle size={18} aria-hidden />
            <span className="block font-semibold mt-1">Shuffle ∞</span>
            <span className="block text-[11px] text-slate-400">
              {busy?.startsWith('upload-') ? 'Uploading…' : 'random Bank A pattern'}
            </span>
          </button>
        </div>
      </section>
    </div>
  );
};

/** Strip thumbnail: the 180x32 image itself, top row = LED 31. */
const PatternThumb: React.FC<{ name: string }> = React.memo(({ name }) => {
  const ref = useRef<HTMLCanvasElement>(null);
  useEffect(() => {
    if (ref.current) drawPatternStrip(ref.current, name);
  }, [name]);
  return (
    <canvas
      ref={ref}
      width={STARTER_COLUMNS}
      height={STARTER_LEDS}
      aria-hidden
      className="w-full h-9 rounded bg-black [image-rendering:pixelated]"
    />
  );
});
PatternThumb.displayName = 'PatternThumb';

interface SpinPreviewProps {
  patternName: string;
  previewMode: PreviewMode;
  rpm: number;
  idle: boolean;
}

/**
 * Persistence-trail preview. Each frame fades the canvas a little and
 * draws the strip columns swept since the last frame at their true
 * angular pitch, offset from the hand at the center. The trail, and
 * the tiling of the 180-column image around the circle, emerge from
 * that; nothing is polar-mapped from LED 0.
 */
const SpinPreview: React.FC<SpinPreviewProps> = ({ patternName, previewMode, rpm, idle }) => {
  const canvasRef = useRef<HTMLCanvasElement>(null);
  const rpmRef = useRef(rpm);
  rpmRef.current = rpm;
  const [layoutSize, setLayoutSize] = useState(0);

  useEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas) return;
    const measure = () => {
      const next = Math.round(Math.min(canvas.clientWidth, canvas.clientHeight));
      setLayoutSize((prev) => (prev === next ? prev : next));
    };
    measure();
    const observer = new ResizeObserver(measure);
    observer.observe(canvas);
    window.addEventListener('resize', measure);
    window.addEventListener('orientationchange', measure);
    return () => {
      observer.disconnect();
      window.removeEventListener('resize', measure);
      window.removeEventListener('orientationchange', measure);
    };
  }, []);

  useEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas) return;
    const ctx = canvas.getContext('2d');
    if (!ctx) return;

    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const size = layoutSize || Math.min(canvas.clientWidth, canvas.clientHeight) || 280;
    if (size <= 0) return;
    canvas.width = Math.round(size * dpr);
    canvas.height = Math.round(size * dpr);
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);

    const center = size / 2;
    const rMid = size * 0.36;
    // Strip is 32 LEDs at 144/m = 222 mm long, centered on the radius.
    const halfStrip = rMid * (111 / SPIN_RADIUS_MM);
    const rInner = rMid - halfStrip;
    const rOuter = rMid + halfStrip;
    const dot = Math.max(1.4, size * 0.007);
    const brightness = idle ? 0.35 : 1;

    const columnColors = (columnFloat: number, timeMs: number): [number, number, number][] => {
      const colors: [number, number, number][] = [];
      for (let led = 0; led < STARTER_LEDS; led++) {
        if (previewMode === 'fire') {
          const flicker = 0.75 + 0.25 * Math.sin(timeMs / 90 + led * 0.7 + columnFloat * 0.3);
          const [r, g, b] = patternPixel('Fire Ring', Math.floor(columnFloat + timeMs / 40), led);
          colors.push([r * flicker * brightness, g * flicker * brightness, b * brightness]);
        } else {
          const [r, g, b] = patternPixel(patternName, Math.floor(columnFloat), led);
          colors.push([r * brightness, g * brightness, b * brightness]);
        }
      }
      return colors;
    };

    const drawColumn = (angle: number, columnFloat: number, alpha: number, timeMs: number) => {
      const colors = columnColors(columnFloat, timeMs);
      const cos = Math.cos(angle);
      const sin = Math.sin(angle);
      ctx.globalAlpha = alpha;
      for (let led = 0; led < STARTER_LEDS; led++) {
        const [r, g, b] = colors[led];
        if (r + g + b < 8) continue;
        const radius = rInner + (led / (STARTER_LEDS - 1)) * (rOuter - rInner);
        ctx.fillStyle = `rgb(${r | 0},${g | 0},${b | 0})`;
        ctx.beginPath();
        ctx.arc(center + cos * radius, center + sin * radius, dot, 0, 2 * Math.PI);
        ctx.fill();
      }
      ctx.globalAlpha = 1;
    };

    // Pre-fill one revolution of trail so the preview reads immediately.
    ctx.fillStyle = '#020617';
    ctx.fillRect(0, 0, size, size);
    ctx.globalCompositeOperation = 'lighter';
    const now = performance.now();
    for (let step = -COLUMNS_PER_REV; step <= 0; step += 2) {
      const fade = 1 + step / COLUMNS_PER_REV;
      drawColumn(step * RADIANS_PER_COLUMN, step, 0.15 + 0.85 * fade, now);
    }

    let angle = 0;
    let columnFloat = 0;
    let last = performance.now();
    let raf = 0;
    const frame = (timeMs: number) => {
      const dt = Math.min(0.1, (timeMs - last) / 1000);
      last = timeMs;
      const effectiveRpm = idle ? Math.min(rpmRef.current, 8) : rpmRef.current;
      const columnsPerSecond = (effectiveRpm / 60) * COLUMNS_PER_REV;
      const swept = columnsPerSecond * dt;

      ctx.globalCompositeOperation = 'source-over';
      // Persistence fade, time-based so trail length is frame-rate proof.
      ctx.fillStyle = `rgba(2,6,23,${1 - Math.exp(-dt / 0.4)})`;
      ctx.fillRect(0, 0, size, size);
      // Static guides: inner/outer strip radii and the hand at center.
      ctx.strokeStyle = 'rgba(100,116,139,0.25)';
      for (const radius of [rInner, rOuter]) {
        ctx.beginPath();
        ctx.arc(center, center, radius, 0, 2 * Math.PI);
        ctx.stroke();
      }
      ctx.fillStyle = '#e2e8f0';
      ctx.beginPath();
      ctx.arc(center, center, 3, 0, 2 * Math.PI);
      ctx.fill();

      ctx.globalCompositeOperation = 'lighter';
      const steps = Math.max(1, Math.min(64, Math.ceil(swept)));
      for (let i = 1; i <= steps; i++) {
        const frac = i / steps;
        drawColumn(
          angle + swept * frac * RADIANS_PER_COLUMN,
          columnFloat + swept * frac,
          1,
          timeMs,
        );
      }
      angle += swept * RADIANS_PER_COLUMN;
      columnFloat += swept;
      raf = requestAnimationFrame(frame);
    };
    raf = requestAnimationFrame(frame);
    return () => cancelAnimationFrame(raf);
  }, [patternName, previewMode, idle, layoutSize]);

  return (
    <canvas
      ref={canvasRef}
      role="img"
      aria-label={`Spin preview of ${previewMode === 'fire' ? 'Fire' : patternName} at ${rpm} RPM${idle ? ', idle simulation' : ''}`}
      className="w-[280px] max-w-full aspect-square h-auto rounded-xl bg-slate-950 shrink-0 mx-auto md:mx-0"
    />
  );
};

export default StarterBank;
