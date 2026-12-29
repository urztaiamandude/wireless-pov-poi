import React, { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import {
  ArrowLeft, ChevronDown, ChevronUp, Flame, Pause, Play, Plus,
  SkipBack, SkipForward, Square, Trash2, X,
} from 'lucide-react';
import { getDeviceBase } from '../deviceAddress';
import { createRawRGB } from '../povImage';
import { STARTER_BANK, STARTER_COLUMNS, STARTER_LEDS, drawPatternStrip } from '../starterBank';

/**
 * Banks: saved, editable playlists of pattern references.
 *
 * A bank is filled from storage ahead of time and saved on the ESP32
 * (SPIFFS /banks.json). Loading a bank starts playback: the ESP32
 * clock steps entry by entry and cues the Teensy with UART 0x18.
 * Standard banks have one interval for every entry, play in order and
 * loop by default, or pick a random entry from the same bank each
 * interval. Show banks give every entry its own duration.
 *
 * Design inspiration only; no source from these projects is copied:
 * - WLED (Christian Schwinne / Aircoookie and contributors, EUPL-1.2)
 *   for the preset/playlist-style web UI shell.
 *   https://github.com/wled/WLED
 * - Open Pixel Poi (Mitch Lustig, GPL-3.0) for patterns-are-images and
 *   banks of patterns. https://github.com/Mitchlol/Open-Pixel-Poi
 * - SmartPoi (Tom Hastings / GitHub tomjuggler; no license published)
 *   for pattern families and special Fire/Blackout slots, here
 *   re-expressed as generated entries and quick-access solo play.
 *
 * Every generated mode (types 0-19) is in quick access and in the
 * add-from-storage picker, grouped basic / fire / strobe /
 * music-reactive (11-15) / advanced / one-LED. Fire is type 4 (gyro +
 * music reactive); One LED is type 19 (single-point nostalgia). Roaring
 * Fire is a stored starter image (A13), not reactive. Starter images
 * are rendered in this UI and uploaded to image slots 5-17 before a
 * bank that references them plays.
 */

type EntryKind = 'image' | 'generated' | 'blackout';
type BankKind = 'standard' | 'show';

interface BankEntry {
  kind: EntryKind;
  ref: number;
  name: string;
  starter?: string;
  durationMs?: number;
}

interface Bank {
  id: string;
  name: string;
  kind: BankKind;
  intervalMs: number;
  mode: 'in-order' | 'random';
  loop: boolean;
  entries: BankEntry[];
  version: number;
}

interface Playback {
  active: boolean;
  paused: boolean;
  solo: boolean;
  bankId: string;
  bankName: string;
  index: number;
  count: number;
  entryName?: string;
  entryDurationMs: number;
  remainingMs: number;
  mode: 'in-order' | 'random';
  loop: boolean;
  intervalMs: number;
}

interface GeneratedGroup {
  label: string;
  entries: BankEntry[];
}

function generated(ref: number, name: string): BankEntry {
  return { kind: 'generated', ref, name };
}

// All generated modes 0-19, grouped the way Jordan asked to reach
// them: basic, fire, strobe, music-reactive, advanced, one-LED.
const GENERATED_GROUPS: GeneratedGroup[] = [
  {
    label: 'Basic',
    entries: [
      generated(0, 'Rainbow'),
      generated(1, 'Wave'),
      generated(2, 'Gradient'),
      generated(3, 'Sparkle'),
      generated(5, 'Comet'),
      generated(6, 'Breathing'),
      generated(8, 'Meteor'),
      generated(9, 'Wipe'),
      generated(10, 'Plasma'),
    ],
  },
  {
    label: 'Fire',
    entries: [generated(4, 'Fire · gyro + music reactive')],
  },
  {
    label: 'Strobe',
    entries: [
      generated(7, 'Strobe'),
      generated(18, 'Retro Strobe'),
    ],
  },
  {
    label: 'Music-reactive',
    entries: [
      generated(11, 'VU Meter · music reactive'),
      generated(12, 'Pulse · music reactive'),
      generated(13, 'Audio Rainbow · music reactive'),
      generated(14, 'Center Burst · music reactive'),
      generated(15, 'Audio Sparkle · music reactive'),
    ],
  },
  {
    label: 'Advanced',
    entries: [
      generated(16, 'Split Spin'),
      generated(17, 'Theater Chase'),
    ],
  },
  {
    label: 'One LED',
    entries: [generated(19, 'One LED · nostalgia')],
  },
];

const BLACKOUT_ENTRY: BankEntry = { kind: 'blackout', ref: 0, name: 'Blackout' };

const STARTER_FIRST_SLOT = 5;

function starterEntry(index: number): BankEntry {
  const pattern = STARTER_BANK[index];
  return {
    kind: 'image',
    ref: STARTER_FIRST_SLOT + index,
    name: pattern.name,
    starter: pattern.name,
  };
}

async function api(path: string, body?: unknown): Promise<any> {
  const res = await fetch(`${getDeviceBase()}${path}`, body === undefined
    ? undefined
    : {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify(body),
      });
  const json = await res.json().catch(() => ({}));
  if (!res.ok) throw new Error(json.error || `HTTP ${res.status}`);
  return json;
}

const Banks: React.FC = () => {
  const [banks, setBanks] = useState<Bank[]>([]);
  const [playback, setPlayback] = useState<Playback | null>(null);
  const [editingId, setEditingId] = useState<string | null>(null);
  const [focusRename, setFocusRename] = useState(false);
  const [busy, setBusy] = useState<string | null>(null);
  const [error, setError] = useState<string | null>(null);
  const [notice, setNotice] = useState<string | null>(null);

  const refresh = useCallback(async () => {
    const json = await api('/api/banks');
    setBanks(json.banks ?? []);
    setPlayback(json.playback ?? null);
  }, []);

  useEffect(() => {
    refresh().catch((e) => setError(`Could not load banks: ${e.message}`));
    const timer = setInterval(() => {
      // Poll playback only; never clobber an editor mid-typing.
      api('/api/banks')
        .then((json) => setPlayback(json.playback ?? null))
        .catch(() => undefined);
    }, 1000);
    return () => clearInterval(timer);
  }, [refresh]);

  const run = async (label: string, fn: () => Promise<void>) => {
    setBusy(label);
    setError(null);
    try {
      await fn();
    } catch (e) {
      setError(e instanceof Error ? e.message : 'Request failed');
    } finally {
      setBusy(null);
    }
  };

  // Starter pictures are rendered here, so upload any the bank
  // references into their reserved slots before playback starts.
  const preloadStarters = async (bank: Bank) => {
    const needed = new Map<string, BankEntry>();
    for (const entry of bank.entries) {
      if (entry.starter) needed.set(entry.starter, entry);
    }
    for (const entry of needed.values()) {
      const canvas = document.createElement('canvas');
      drawPatternStrip(canvas, entry.starter as string);
      const { blob, filename } = createRawRGB(canvas);
      const form = new FormData();
      form.append('file', blob, filename);
      form.append('slot', String(entry.ref));
      form.append('show', '0');
      const res = await fetch(`${getDeviceBase()}/api/image`, {
        method: 'POST',
        body: form,
      });
      if (!res.ok) throw new Error(`Uploading ${entry.name} failed (HTTP ${res.status})`);
    }
  };

  const loadBank = (bank: Bank) => {
    if (bank.entries.length === 0) {
      setEditingId(bank.id);
      setNotice('That bank is empty — add patterns from storage first.');
      return;
    }
    void run(`load-${bank.id}`, async () => {
      await preloadStarters(bank);
      const json = await api('/api/banks/play', { id: bank.id });
      setBanks(json.banks ?? banks);
      setPlayback(json.playback ?? null);
      setNotice(`Playing ${bank.name}.`);
    });
  };

  const createBank = (kind: BankKind) => {
    void run(`create-${kind}`, async () => {
      const json = await api('/api/banks/create', { kind });
      setBanks((prev) => [...prev, json.bank]);
      setEditingId(json.bank.id);
      setFocusRename(true);
    });
  };

  const control = (action: string, extra: Record<string, unknown> = {}) => {
    void run(`control-${action}`, async () => {
      const json = await api('/api/banks/control', { action, ...extra });
      setPlayback(json.playback ?? null);
    });
  };

  const editing = banks.find((b) => b.id === editingId) ?? null;

  if (editing) {
    return (
      <BankEditor
        bank={editing}
        playback={playback}
        focusRename={focusRename}
        busy={busy}
        error={error}
        onBack={() => {
          setEditingId(null);
          setFocusRename(false);
          void refresh().catch(() => undefined);
        }}
        onChange={(next) =>
          setBanks((prev) => prev.map((b) => (b.id === next.id ? next : b)))}
        onSaved={(saved) =>
          // Merge only the version so a save response cannot clobber
          // keystrokes typed while the request was in flight.
          setBanks((prev) =>
            prev.map((b) => (b.id === saved.id ? { ...b, version: saved.version } : b)))}
        onDelete={() =>
          void run('delete', async () => {
            const json = await api('/api/banks/delete', { id: editing.id });
            setBanks(json.banks ?? []);
            setPlayback(json.playback ?? null);
            setEditingId(null);
          })}
        onReload={() => loadBank(editing)}
        setError={setError}
      />
    );
  }

  return (
    <div className="space-y-6">
      <header>
        <h2 className="text-2xl font-bold text-white">Banks</h2>
        <p className="text-sm text-slate-400 mt-1">
          Saved playlists of patterns. Load a bank and it plays entry by entry;
          edit banks anytime without disturbing what is playing.
        </p>
      </header>

      {error && <StatusBox kind="error" text={error} />}
      {notice && <StatusBox kind="ok" text={notice} />}

      {playback?.active && (
        <NowPlaying
          playback={playback}
          busy={busy}
          onControl={control}
        />
      )}

      <section aria-label="Quick access" className="bg-slate-900 border border-orange-900 rounded-xl p-4">
        <h3 className="text-sm font-semibold uppercase tracking-widest text-orange-300 mb-3">
          🔥 Quick access — all generated modes
        </h3>
        <div className="max-h-80 overflow-y-auto pr-1 space-y-3">
          {GENERATED_GROUPS.map((group) => (
            <div key={group.label}>
              <h4 className="text-xs font-bold uppercase tracking-wide text-orange-300/80 mb-1">
                {group.label}
              </h4>
              <div className="grid grid-cols-2 sm:grid-cols-3 lg:grid-cols-5 gap-2">
                {group.entries.map((entry) => (
                  <button
                    key={entry.ref}
                    type="button"
                    disabled={busy !== null}
                    onClick={() =>
                      void run(`solo-${entry.name}`, async () => {
                        const json = await api('/api/banks/solo', { entry });
                        setPlayback(json.playback ?? null);
                        setNotice(`${entry.name} playing solo. Load a bank or stop to end it.`);
                      })}
                    className="rounded-xl bg-orange-950 border border-orange-900 px-3 py-3 text-left text-orange-200 hover:bg-orange-900/60 disabled:opacity-50"
                  >
                    <Flame size={18} aria-hidden />
                    <span className="block font-semibold mt-1">{entry.name}</span>
                  </button>
                ))}
              </div>
            </div>
          ))}
          <button
            type="button"
            disabled={busy !== null}
            onClick={() =>
              void run('solo-Blackout', async () => {
                const json = await api('/api/banks/solo', { entry: BLACKOUT_ENTRY });
                setPlayback(json.playback ?? null);
                setNotice('Blackout playing solo. Load a bank or stop to end it.');
              })}
            className="rounded-xl bg-slate-950 border border-slate-700 px-3 py-3 text-left text-slate-200 hover:bg-slate-800 disabled:opacity-50"
          >
            <span className="block font-semibold">Blackout</span>
          </button>
        </div>
      </section>

      <section aria-label="Create a new bank" className="bg-slate-900 border border-cyan-900 rounded-xl p-4">
        <h3 className="text-lg font-semibold text-white">Create a new bank</h3>
        <p className="text-sm text-slate-400 mt-1 mb-3">
          Start an empty saved bank here. Either choice opens its editor page
          immediately, with the rename field ready.
        </p>
        <div className="grid sm:grid-cols-2 gap-2">
          <button
            type="button"
            disabled={busy !== null}
            onClick={() => createBank('standard')}
            className="rounded-xl border border-cyan-700 bg-cyan-950 px-4 py-3 text-left text-cyan-100 hover:bg-cyan-900/60 disabled:opacity-50"
          >
            <span className="flex items-center gap-2 font-semibold"><Plus size={18} /> New standard bank</span>
            <span className="block text-xs text-cyan-300/70 mt-1">
              One interval for every pattern · in order or random · loops by default
            </span>
          </button>
          <button
            type="button"
            disabled={busy !== null}
            onClick={() => createBank('show')}
            className="rounded-xl border border-purple-700 bg-purple-950 px-4 py-3 text-left text-purple-100 hover:bg-purple-900/60 disabled:opacity-50"
          >
            <span className="flex items-center gap-2 font-semibold"><Plus size={18} /> New show bank</span>
            <span className="block text-xs text-purple-300/70 mt-1">
              Custom duration for each pattern · built for a timed show
            </span>
          </button>
        </div>
      </section>

      <section aria-label="Saved banks" className="space-y-2">
        <h3 className="text-sm font-semibold uppercase tracking-widest text-slate-400">
          Saved banks
        </h3>
        {banks.map((bank) => {
          const playing = playback?.active && !playback.solo && playback.bankId === bank.id;
          const totalMs = bank.kind === 'show'
            ? bank.entries.reduce((sum, e) => sum + (e.durationMs ?? 10000), 0)
            : bank.intervalMs * bank.entries.length;
          return (
            <article
              key={bank.id}
              className={`rounded-xl border bg-slate-900 p-4 ${
                playing ? 'border-emerald-500' : 'border-slate-800'
              }`}
            >
              <div className="flex flex-wrap items-start justify-between gap-3">
                <div>
                  <h4 className="text-lg font-semibold text-white">
                    {bank.name}
                    {playing && (
                      <span className="ml-2 text-xs font-bold uppercase tracking-wide text-emerald-300">
                        {playback?.paused ? 'Paused' : 'Now playing'} · entry{' '}
                        {(playback?.index ?? 0) + 1} of {playback?.count}
                      </span>
                    )}
                  </h4>
                  <p className="text-sm text-slate-400">
                    {bank.kind === 'show' ? 'Show bank' : 'Standard bank'} ·{' '}
                    {bank.entries.length} entries · {(totalMs / 1000).toFixed(0)}s{' '}
                    {bank.kind === 'show' ? 'total' : `at ${bank.intervalMs / 1000}s each`} ·{' '}
                    {bank.kind === 'standard' ? `${bank.mode} · ` : ''}
                    {bank.loop ? 'loops' : 'plays once'}
                  </p>
                  <p className="text-xs text-slate-500 mt-1">
                    {bank.entries.slice(0, 6).map((e) => e.name).join(' → ')}
                    {bank.entries.length > 6 ? ' → …' : ''}
                  </p>
                </div>
                <div className="flex gap-2">
                  <button
                    type="button"
                    disabled={busy !== null}
                    onClick={() => loadBank(bank)}
                    className="inline-flex items-center gap-2 px-4 py-2 rounded-lg text-sm font-semibold bg-emerald-600 text-white hover:bg-emerald-500 disabled:opacity-50"
                  >
                    <Play size={16} aria-hidden />
                    {busy === `load-${bank.id}` ? 'Loading…' : 'Load & play'}
                  </button>
                  <button
                    type="button"
                    onClick={() => setEditingId(bank.id)}
                    className="px-4 py-2 rounded-lg text-sm font-semibold bg-slate-800 text-slate-100 hover:bg-slate-700"
                  >
                    Edit
                  </button>
                </div>
              </div>
            </article>
          );
        })}
        {banks.length === 0 && (
          <p className="text-sm text-slate-500">No banks yet — create one above.</p>
        )}
      </section>
    </div>
  );
};

const StatusBox: React.FC<{ kind: 'ok' | 'error'; text: string }> = ({ kind, text }) => (
  <p
    role="status"
    aria-live="polite"
    className={`text-sm rounded-lg px-3 py-2 border ${
      kind === 'error'
        ? 'bg-red-950 text-red-300 border-red-900'
        : 'bg-emerald-950 text-emerald-300 border-emerald-900'
    }`}
  >
    {text}
  </p>
);

interface NowPlayingProps {
  playback: Playback;
  busy: string | null;
  onControl: (action: string, extra?: Record<string, unknown>) => void;
}

const NowPlaying: React.FC<NowPlayingProps> = ({ playback, busy, onControl }) => {
  const progress = playback.entryDurationMs > 0
    ? Math.min(1, Math.max(0, 1 - playback.remainingMs / playback.entryDurationMs))
    : 0;
  return (
    <section aria-label="Now playing" className="bg-slate-900 border border-emerald-900 rounded-xl p-4">
      <p className="text-[11px] uppercase tracking-widest text-emerald-400">
        {playback.solo ? 'Now playing · Quick access — not a bank' : `Now playing · ${playback.bankName}`}
      </p>
      <h3 className="text-xl font-semibold text-white mt-1">
        {playback.entryName || 'Pattern'}
        {!playback.solo && (
          <span className="text-sm text-slate-400 ml-2">
            entry {playback.index + 1} of {playback.count}
            {playback.paused ? ' · paused' : ''}
          </span>
        )}
      </h3>
      {!playback.solo && (
        <div className="h-2 rounded bg-slate-800 mt-3 overflow-hidden" aria-hidden>
          <div
            className="h-full bg-emerald-500 transition-all duration-500"
            style={{ width: `${progress * 100}%` }}
          />
        </div>
      )}
      <div className="flex flex-wrap items-center gap-2 mt-3">
        {!playback.solo && (
          <>
            <TransportButton label="Previous" disabled={busy !== null} onClick={() => onControl('prev')}>
              <SkipBack size={16} />
            </TransportButton>
            {playback.paused ? (
              <TransportButton label="Resume" disabled={busy !== null} onClick={() => onControl('resume')}>
                <Play size={16} />
              </TransportButton>
            ) : (
              <TransportButton label="Pause" disabled={busy !== null} onClick={() => onControl('pause')}>
                <Pause size={16} />
              </TransportButton>
            )}
            <TransportButton label="Next" disabled={busy !== null} onClick={() => onControl('next')}>
              <SkipForward size={16} />
            </TransportButton>
            <label className="text-sm text-slate-300 ml-2">
              <input
                type="checkbox"
                checked={playback.mode === 'random'}
                onChange={(e) =>
                  onControl('settings', { mode: e.target.checked ? 'random' : 'in-order' })}
                className="mr-1 accent-emerald-500"
              />
              Random
            </label>
            <label className="text-sm text-slate-300">
              <input
                type="checkbox"
                checked={playback.loop}
                onChange={(e) => onControl('settings', { loop: e.target.checked })}
                className="mr-1 accent-emerald-500"
              />
              Loop
            </label>
          </>
        )}
        <TransportButton label="Stop" disabled={busy !== null} onClick={() => onControl('stop')}>
          <Square size={16} />
        </TransportButton>
      </div>
    </section>
  );
};

const TransportButton: React.FC<{
  label: string;
  disabled: boolean;
  onClick: () => void;
  children: React.ReactNode;
}> = ({ label, disabled, onClick, children }) => (
  <button
    type="button"
    disabled={disabled}
    onClick={onClick}
    className="inline-flex items-center gap-2 px-3 py-2 rounded-lg text-sm font-medium bg-slate-800 text-slate-100 hover:bg-slate-700 disabled:opacity-50"
  >
    {children}
    {label}
  </button>
);

interface BankEditorProps {
  bank: Bank;
  playback: Playback | null;
  focusRename: boolean;
  busy: string | null;
  error: string | null;
  onBack: () => void;
  onChange: (bank: Bank) => void;
  onSaved: (bank: Bank) => void;
  onDelete: () => void;
  onReload: () => void;
  setError: (error: string | null) => void;
}

const BankEditor: React.FC<BankEditorProps> = ({
  bank, playback, focusRename, busy, error,
  onBack, onChange, onSaved, onDelete, onReload, setError,
}) => {
  const [saveState, setSaveState] = useState<'saved' | 'saving' | 'dirty'>('saved');
  const [customSlot, setCustomSlot] = useState(18);
  const renameRef = useRef<HTMLInputElement>(null);
  const saveTimer = useRef<number | undefined>(undefined);
  const playingThis = playback?.active && !playback.solo && playback.bankId === bank.id;

  useEffect(() => {
    if (focusRename && renameRef.current) {
      renameRef.current.focus();
      renameRef.current.select();
    }
  }, [focusRename]);

  const update = useCallback((next: Bank) => {
    onChange(next);
    setSaveState('dirty');
    window.clearTimeout(saveTimer.current);
    saveTimer.current = window.setTimeout(() => {
      setSaveState('saving');
      api('/api/banks/save', { bank: next })
        .then((json) => {
          onSaved(json.bank);
          setSaveState('saved');
        })
        .catch((e) => {
          setSaveState('dirty');
          setError(`Saving bank failed: ${e.message}`);
        });
    }, 600);
  }, [onChange, onSaved, setError]);

  const totalMs = useMemo(
    () => bank.entries.reduce(
      (sum, e) => sum + (bank.kind === 'show' ? (e.durationMs ?? 10000) : bank.intervalMs),
      0,
    ),
    [bank],
  );

  const move = (index: number, delta: number) => {
    const entries = [...bank.entries];
    const target = index + delta;
    if (target < 0 || target >= entries.length) return;
    [entries[index], entries[target]] = [entries[target], entries[index]];
    update({ ...bank, entries });
  };

  const addEntry = (entry: BankEntry) => {
    if (bank.entries.length >= 32) {
      setError('A bank holds at most 32 entries.');
      return;
    }
    const next = bank.kind === 'show' && entry.durationMs === undefined
      ? { ...entry, durationMs: 10000 }
      : entry;
    update({ ...bank, entries: [...bank.entries, next] });
  };

  return (
    <div className="space-y-6">
      <button
        type="button"
        onClick={onBack}
        className="inline-flex items-center gap-2 text-sm font-medium text-cyan-300 hover:text-cyan-200"
      >
        <ArrowLeft size={16} /> Back to banks
      </button>

      {error && <StatusBox kind="error" text={error} />}
      {playingThis && (
        <div className="text-sm rounded-lg px-3 py-2 border bg-amber-950 text-amber-200 border-amber-900 flex flex-wrap items-center gap-3">
          <span>This bank is playing. Edits save now and apply on next load.</span>
          <button
            type="button"
            onClick={onReload}
            className="px-3 py-1 rounded bg-amber-800 text-white font-semibold hover:bg-amber-700"
          >
            Reload bank
          </button>
        </div>
      )}

      <section className="bg-slate-900 border border-slate-800 rounded-xl p-4 space-y-4">
        <div>
          <label htmlFor="bank-name" className="block text-[11px] uppercase tracking-widest text-slate-500 mb-1">
            Bank name
          </label>
          <input
            id="bank-name"
            ref={renameRef}
            value={bank.name}
            maxLength={48}
            onChange={(e) => update({ ...bank, name: e.target.value })}
            className="w-full rounded-lg bg-slate-950 border border-slate-700 px-3 py-2 text-xl font-semibold text-white outline-none focus:border-cyan-500"
          />
          <p className="text-xs text-slate-500 mt-1">
            {bank.kind === 'show' ? 'Show bank' : 'Standard bank'} ·{' '}
            {saveState === 'saved' ? 'Saved' : saveState === 'saving' ? 'Saving…' : 'Unsaved changes'}
          </p>
        </div>

        {bank.kind === 'standard' ? (
          <div className="grid sm:grid-cols-3 gap-4">
            <div>
              <label htmlFor="bank-interval" className="block text-sm text-slate-300 mb-1">
                Interval: <span className="font-semibold text-white">{bank.intervalMs / 1000}s</span> per pattern
              </label>
              <input
                id="bank-interval"
                type="range"
                min={1}
                max={60}
                step={1}
                value={Math.round(bank.intervalMs / 1000)}
                onChange={(e) =>
                  update({ ...bank, intervalMs: Number(e.target.value) * 1000 })}
                className="w-full accent-cyan-400"
              />
            </div>
            <div>
              <span className="block text-sm text-slate-300 mb-1">Order</span>
              <div className="flex gap-2" role="group" aria-label="Playback order">
                {(['in-order', 'random'] as const).map((mode) => (
                  <button
                    key={mode}
                    type="button"
                    aria-pressed={bank.mode === mode}
                    onClick={() => update({ ...bank, mode })}
                    className={`px-3 py-2 rounded-lg text-sm font-medium ${
                      bank.mode === mode
                        ? 'bg-cyan-600 text-white'
                        : 'bg-slate-800 text-slate-300 hover:bg-slate-700'
                    }`}
                  >
                    {mode === 'in-order' ? 'In order' : 'Random'}
                  </button>
                ))}
              </div>
            </div>
            <label className="text-sm text-slate-300 self-end pb-2">
              <input
                type="checkbox"
                checked={bank.loop}
                onChange={(e) => update({ ...bank, loop: e.target.checked })}
                className="mr-2 accent-cyan-500"
              />
              Loop back to the beginning
            </label>
          </div>
        ) : (
          <div>
            <p className="text-sm text-slate-300">
              Total show runtime: <span className="font-semibold text-white">{(totalMs / 1000).toFixed(1)}s</span>
            </p>
            {bank.entries.length > 0 && (
              <div className="flex h-4 rounded overflow-hidden mt-2" aria-hidden>
                {bank.entries.map((entry, i) => (
                  <div
                    key={i}
                    title={`${entry.name}: ${(entry.durationMs ?? 10000) / 1000}s`}
                    className={i % 2 ? 'bg-purple-500' : 'bg-cyan-500'}
                    style={{ width: `${((entry.durationMs ?? 10000) / totalMs) * 100}%` }}
                  />
                ))}
              </div>
            )}
            <label className="text-sm text-slate-300 block mt-3">
              <input
                type="checkbox"
                checked={bank.loop}
                onChange={(e) => update({ ...bank, loop: e.target.checked })}
                className="mr-2 accent-purple-500"
              />
              Loop the show
            </label>
          </div>
        )}
      </section>

      <section aria-label="Bank entries" className="space-y-2">
        <h3 className="text-sm font-semibold uppercase tracking-widest text-slate-400">
          Entries ({bank.entries.length})
        </h3>
        {bank.entries.length === 0 && (
          <p className="text-sm text-slate-500 border border-dashed border-slate-800 rounded-xl p-4">
            Empty bank. Add patterns from storage below, then Load &amp; play it
            from the main page.
          </p>
        )}
        {bank.entries.map((entry, index) => (
          <div
            key={`${index}-${entry.kind}-${entry.ref}-${entry.name}`}
            className="flex items-center gap-3 rounded-xl border border-slate-800 bg-slate-900 p-3"
          >
            <span className="text-slate-500 font-mono text-sm w-6">{index + 1}</span>
            {entry.starter && <StarterThumb name={entry.starter} />}
            <div className="flex-1 min-w-0">
              <p className="font-medium text-white truncate">{entry.name}</p>
              <p className="text-xs text-slate-500">
                {entry.kind === 'image'
                  ? `image slot ${entry.ref}${entry.starter ? ' · starter image' : ''}`
                  : entry.kind === 'generated'
                    ? `generated type ${entry.ref}`
                    : 'blackout'}
              </p>
            </div>
            {bank.kind === 'show' && (
              <label className="text-sm text-slate-300">
                <input
                  type="number"
                  min={0.25}
                  step={0.5}
                  value={(entry.durationMs ?? 10000) / 1000}
                  aria-label={`Duration for ${entry.name} in seconds`}
                  onChange={(e) => {
                    const entries = [...bank.entries];
                    entries[index] = {
                      ...entry,
                      durationMs: Math.max(250, Math.round(Number(e.target.value) * 1000)),
                    };
                    update({ ...bank, entries });
                  }}
                  className="w-20 rounded bg-slate-950 border border-slate-700 px-2 py-1 text-white"
                />{' '}
                s
              </label>
            )}
            <div className="flex gap-1">
              <IconButton label={`Move ${entry.name} up`} onClick={() => move(index, -1)}>
                <ChevronUp size={16} />
              </IconButton>
              <IconButton label={`Move ${entry.name} down`} onClick={() => move(index, 1)}>
                <ChevronDown size={16} />
              </IconButton>
              <IconButton
                label={`Remove ${entry.name}`}
                onClick={() =>
                  update({ ...bank, entries: bank.entries.filter((_, i) => i !== index) })}
              >
                <X size={16} />
              </IconButton>
            </div>
          </div>
        ))}
      </section>

      <section aria-label="Add from storage" className="bg-slate-900 border border-slate-800 rounded-xl p-4 space-y-4">
        <h3 className="text-sm font-semibold uppercase tracking-widest text-slate-400">
          Add from storage
        </h3>
        {GENERATED_GROUPS.map((group) => (
          <div key={group.label}>
            <h4 className="text-xs font-bold uppercase tracking-wide text-orange-300 mb-2">
              Generated · {group.label}
            </h4>
            <div className="flex flex-wrap gap-2">
              {group.entries.map((entry) => (
                <button
                  key={entry.ref}
                  type="button"
                  onClick={() => addEntry({ ...entry })}
                  className="px-3 py-2 rounded-lg text-sm bg-orange-950 border border-orange-900 text-orange-200 hover:bg-orange-900/60"
                >
                  + {entry.name}
                </button>
              ))}
            </div>
          </div>
        ))}
        <div>
          <button
            type="button"
            onClick={() => addEntry({ ...BLACKOUT_ENTRY })}
            className="px-3 py-2 rounded-lg text-sm bg-slate-950 border border-slate-700 text-slate-200 hover:bg-slate-800"
          >
            + Blackout
          </button>
        </div>
        <div>
          <h4 className="text-xs font-bold uppercase tracking-wide text-cyan-300 mb-2">
            Images in storage
          </h4>
          <div className="grid grid-cols-2 sm:grid-cols-3 lg:grid-cols-4 gap-2">
            {STARTER_BANK.map((pattern, index) => (
              <button
                key={pattern.slot}
                type="button"
                onClick={() => addEntry(starterEntry(index))}
                className="rounded-xl border border-slate-800 bg-slate-950 p-2 text-left hover:border-cyan-600"
              >
                <StarterThumb name={pattern.name} wide />
                <span className="block mt-2 text-sm font-medium text-white">
                  + {pattern.name}
                </span>
                <span className="block text-[11px] text-slate-500">
                  image · {pattern.slot}
                  {pattern.name === 'Roaring Fire' ? ' · not reactive' : ''}
                </span>
              </button>
            ))}
          </div>
          <div className="flex flex-wrap items-center gap-2 mt-3">
            <label className="text-sm text-slate-300" htmlFor="custom-slot">
              Uploaded image slot
            </label>
            <input
              id="custom-slot"
              type="number"
              min={0}
              max={127}
              value={customSlot}
              onChange={(e) => setCustomSlot(Number(e.target.value))}
              className="w-20 rounded bg-slate-950 border border-slate-700 px-2 py-1 text-white"
            />
            <button
              type="button"
              onClick={() =>
                addEntry({
                  kind: 'image',
                  ref: Math.max(0, Math.min(127, customSlot)),
                  name: `Image slot ${customSlot}`,
                })}
              className="px-3 py-2 rounded-lg text-sm bg-slate-800 text-slate-100 hover:bg-slate-700"
            >
              + Add image slot
            </button>
          </div>
        </div>
      </section>

      <button
        type="button"
        disabled={busy !== null}
        onClick={() => {
          if (window.confirm(`Delete bank "${bank.name}"?`)) onDelete();
        }}
        className="inline-flex items-center gap-2 px-4 py-2 rounded-lg text-sm font-semibold bg-red-950 border border-red-900 text-red-200 hover:bg-red-900/60 disabled:opacity-50"
      >
        <Trash2 size={16} /> Delete bank
      </button>
    </div>
  );
};

const IconButton: React.FC<{
  label: string;
  onClick: () => void;
  children: React.ReactNode;
}> = ({ label, onClick, children }) => (
  <button
    type="button"
    aria-label={label}
    title={label}
    onClick={onClick}
    className="p-2 rounded-lg bg-slate-800 text-slate-200 hover:bg-slate-700"
  >
    {children}
  </button>
);

const StarterThumb: React.FC<{ name: string; wide?: boolean }> = React.memo(
  ({ name, wide }) => {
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
        className={`${wide ? 'w-full h-9' : 'w-20 h-8'} rounded bg-black [image-rendering:pixelated] shrink-0`}
      />
    );
  },
);
StarterThumb.displayName = 'StarterThumb';

export default Banks;
