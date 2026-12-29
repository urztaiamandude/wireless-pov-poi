import React, { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import {
  ArrowLeft, ChevronDown, ChevronUp, Flame, Pause, Play, Plus,
  SkipBack, SkipForward, Square, Trash2, X,
} from 'lucide-react';
import { getDeviceBase } from '../deviceAddress';

/**
 * Banks: saved, editable playlists of SD image ids and generated patterns.
 *
 * Images live on the Teensy SD card. Banks persist next to them in
 * /poi_banks/banks.json so reflashing ESP32 SPIFFS cannot wipe them.
 * Loading a bank starts playback: the ESP32 clock steps entry by entry
 * and cues the Teensy with UART 0x18. Each bank has a default duration.
 * An entry may override that duration; an entry with no override follows
 * the default, including after the default is changed. In-order playback
 * loops back to the beginning. A random switch, saved with the bank,
 * picks the next entry from the same bank after each duration.
 *
 * When no bank is selected, the Teensy plays every SD image for 30 s
 * and picks the next one at random. An empty or missing card falls
 * back to a whole-strip color fade.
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
 * Fire is generated pattern type 4 (gyro + music reactive). VU Meter,
 * Audio Rainbow, and Audio Sparkle are types 11, 13, and 15. Color
 * fade is type 19. Image entries name a stable file stem.
 */

type EntryKind = 'image' | 'generated' | 'blackout';

interface BankEntry {
  kind: EntryKind;
  ref: number;
  id?: string;
  name: string;
  durationMs?: number;
}

interface Bank {
  id: string;
  name: string;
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

const GENERATED: BankEntry[] = [
  { kind: 'generated', ref: 4, name: 'Fire · gyro + music reactive' },
  { kind: 'generated', ref: 11, name: 'VU Meter · music reactive' },
  { kind: 'generated', ref: 13, name: 'Audio Rainbow · music reactive' },
  { kind: 'generated', ref: 15, name: 'Audio Sparkle · music reactive' },
  { kind: 'generated', ref: 19, name: 'Color fade · whole strip' },
  { kind: 'blackout', ref: 0, name: 'Blackout' },
];

const QUICK_ACCESS: { label: string; entry: BankEntry }[] = [
  { label: 'Fire mode', entry: { kind: 'generated', ref: 4, name: 'Fire' } },
  { label: 'VU Meter', entry: { kind: 'generated', ref: 11, name: 'VU Meter' } },
  { label: 'Audio Rainbow', entry: { kind: 'generated', ref: 13, name: 'Audio Rainbow' } },
  { label: 'Audio Sparkle', entry: { kind: 'generated', ref: 15, name: 'Audio Sparkle' } },
  { label: 'Color fade', entry: { kind: 'generated', ref: 19, name: 'Color fade' } },
  { label: 'Blackout', entry: { kind: 'blackout', ref: 0, name: 'Blackout' } },
];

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

function imageStem(name: string): string {
  return name.replace(/\.pov$/i, '');
}

function entryHoldMs(entry: BankEntry, intervalMs: number): number {
  return entry.durationMs ?? intervalMs;
}

function DurationField({
  id,
  label,
  seconds,
  onCommit,
}: {
  id?: string;
  label: string;
  seconds: number;
  onCommit: (seconds: number) => void;
}) {
  const [draft, setDraft] = useState(String(seconds));
  useEffect(() => {
    setDraft(String(seconds));
  }, [seconds]);

  const commit = () => {
    const trimmed = draft.trim();
    const value = Number(trimmed);
    if (trimmed === '' || !Number.isFinite(value) || value <= 0) {
      setDraft(String(seconds));
      return;
    }
    const ms = Math.max(250, Math.round(value * 1000));
    onCommit(ms / 1000);
    setDraft(String(ms / 1000));
  };

  return (
    <input
      id={id}
      type="number"
      min={0.25}
      step={0.5}
      value={draft}
      aria-label={label}
      onChange={(e) => setDraft(e.target.value)}
      onBlur={commit}
      onKeyDown={(e) => {
        if (e.key === 'Enter') {
          e.preventDefault();
          commit();
        }
      }}
      className="w-24 rounded bg-slate-950 border border-slate-700 px-2 py-1 text-white"
    />
  );
}

const Banks: React.FC = () => {
  const [banks, setBanks] = useState<Bank[]>([]);
  const [playback, setPlayback] = useState<Playback | null>(null);
  const [sdFiles, setSdFiles] = useState<string[]>([]);
  const [editingId, setEditingId] = useState<string | null>(null);
  const [focusRename, setFocusRename] = useState(false);
  const [busy, setBusy] = useState<string | null>(null);
  const [error, setError] = useState<string | null>(null);
  const [notice, setNotice] = useState<string | null>(null);
  const editorFlush = useRef<(() => Promise<void>) | null>(null);

  const refresh = useCallback(async () => {
    const json = await api('/api/banks');
    setBanks(json.banks ?? []);
    setPlayback(json.playback ?? null);
  }, []);

  const refreshSd = useCallback(async () => {
    const json = await api('/api/sd/list');
    const files = Array.isArray(json.files) ? json.files.map((name: string) => imageStem(name)) : [];
    setSdFiles(files);
  }, []);

  useEffect(() => {
    refresh().catch((e) => setError(`Could not load banks: ${e.message}`));
    refreshSd().catch(() => undefined);
    const timer = setInterval(() => {
      api('/api/banks')
        .then((json) => setPlayback(json.playback ?? null))
        .catch(() => undefined);
    }, 1000);
    return () => clearInterval(timer);
  }, [refresh, refreshSd]);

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

  const loadBank = (bank: Bank) => {
    if (bank.entries.length === 0) {
      setEditingId(bank.id);
      setNotice('That bank is empty — add images or generated patterns first.');
      return;
    }
    void run(`load-${bank.id}`, async () => {
      if (editorFlush.current) await editorFlush.current();
      const json = await api('/api/banks/play', { id: bank.id });
      setBanks(json.banks ?? banks);
      setPlayback(json.playback ?? null);
      setNotice(`Playing ${bank.name}.`);
    });
  };

  const createBank = () => {
    void run('create-bank', async () => {
      const json = await api('/api/banks/create', {});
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

  const showImage = (id: string) => {
    void run(`show-${id}`, async () => {
      await api('/api/sd/load', { filename: `${id}.pov` });
      const json = await api('/api/banks');
      setPlayback(json.playback ?? null);
      setNotice(`Showing ${id}.`);
    });
  };

  const editing = banks.find((b) => b.id === editingId) ?? null;

  if (editing) {
    return (
      <BankEditor
        bank={editing}
        playback={playback}
        sdFiles={sdFiles}
        focusRename={focusRename}
        busy={busy}
        error={error}
        flushRef={editorFlush}
        onBack={() => {
          void run('leave-editor', async () => {
            if (editorFlush.current) await editorFlush.current();
            setEditingId(null);
            setFocusRename(false);
            await refresh();
          });
        }}
        onChange={(next) =>
          setBanks((prev) => prev.map((b) => (b.id === next.id ? next : b)))}
        onSaved={(saved) =>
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
        onShowImage={showImage}
        setError={setError}
      />
    );
  }

  return (
    <div className="space-y-6">
      <header>
        <h2 className="text-2xl font-bold text-white">Banks</h2>
        <p className="text-sm text-slate-400 mt-1">
          With no bank selected, the poi shuffles every image on the SD card
          for 30 seconds each. Load a bank to play that playlist instead.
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

      <section aria-label="SD images" className="bg-slate-900 border border-slate-800 rounded-xl p-4">
        <div className="flex flex-wrap items-center justify-between gap-2 mb-3">
          <h3 className="text-sm font-semibold uppercase tracking-widest text-slate-400">
            Images on the SD card
          </h3>
          <div className="flex gap-2">
            <button
              type="button"
              disabled={busy !== null}
              onClick={() => void run('refresh-sd', refreshSd)}
              className="px-3 py-2 rounded-lg text-sm bg-slate-800 text-slate-100 hover:bg-slate-700 disabled:opacity-50"
            >
              Refresh list
            </button>
            <button
              type="button"
              disabled={busy !== null}
              onClick={() =>
                void run('install-starters', async () => {
                  await api('/api/sd/starters', {});
                  await refreshSd();
                  setNotice('Optional starter images are on the card.');
                })}
              className="px-3 py-2 rounded-lg text-sm bg-slate-800 text-slate-100 hover:bg-slate-700 disabled:opacity-50"
            >
              Install starter images
            </button>
          </div>
        </div>
        {sdFiles.length === 0 ? (
          <p className="text-sm text-slate-500">
            No SD images yet. Upload from Image Lab, copy .pov files into
            /poi_images, or install the optional starter set.
          </p>
        ) : (
          <div className="grid grid-cols-2 sm:grid-cols-3 lg:grid-cols-4 gap-2">
            {sdFiles.map((id) => (
              <button
                key={id}
                type="button"
                disabled={busy !== null}
                onClick={() => showImage(id)}
                className="rounded-xl border border-slate-800 bg-slate-950 px-3 py-3 text-left hover:border-cyan-600 disabled:opacity-50"
              >
                <span className="block text-sm font-medium text-white truncate">{id}</span>
                <span className="block text-[11px] text-cyan-300 mt-1">Show</span>
              </button>
            ))}
          </div>
        )}
      </section>

      <section aria-label="Quick access" className="bg-slate-900 border border-orange-900 rounded-xl p-4">
        <h3 className="text-sm font-semibold uppercase tracking-widest text-orange-300 mb-3">
          Quick access — fire, music-reactive, and color fade
        </h3>
        <div className="grid grid-cols-2 sm:grid-cols-3 lg:grid-cols-6 gap-2">
          {QUICK_ACCESS.map(({ label, entry }) => (
            <button
              key={label}
              type="button"
              disabled={busy !== null}
              onClick={() =>
                void run(`solo-${label}`, async () => {
                  const json = await api('/api/banks/solo', { entry });
                  setPlayback(json.playback ?? null);
                  setNotice(`${label} playing solo. Load a bank or stop to end it.`);
                })}
              className="rounded-xl bg-orange-950 border border-orange-900 px-3 py-3 text-left text-orange-200 hover:bg-orange-900/60 disabled:opacity-50"
            >
              <Flame size={18} aria-hidden />
              <span className="block font-semibold mt-1">{label}</span>
            </button>
          ))}
        </div>
      </section>

      <section aria-label="Create a new bank" className="bg-slate-900 border border-cyan-900 rounded-xl p-4">
        <h3 className="text-lg font-semibold text-white">Create a new bank</h3>
        <p className="text-sm text-slate-400 mt-1 mb-3">
          Start an empty saved bank here. The editor opens immediately, with
          the rename field ready. Each bank has a default duration; any entry
          can override it.
        </p>
        <button
          type="button"
          disabled={busy !== null}
          onClick={() => createBank()}
          className="rounded-xl border border-cyan-700 bg-cyan-950 px-4 py-3 text-left text-cyan-100 hover:bg-cyan-900/60 disabled:opacity-50"
        >
          <span className="flex items-center gap-2 font-semibold"><Plus size={18} /> New bank</span>
          <span className="block text-xs text-cyan-300/70 mt-1">
            Default duration, optional per-entry times, in order or random
          </span>
        </button>
      </section>

      <section aria-label="Saved banks" className="space-y-2">
        <h3 className="text-sm font-semibold uppercase tracking-widest text-slate-400">
          Saved banks
        </h3>
        {banks.map((bank) => {
          const playing = playback?.active && !playback.solo && playback.bankId === bank.id;
          const totalMs = bank.entries.reduce(
            (sum, e) => sum + entryHoldMs(e, bank.intervalMs),
            0,
          );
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
                    {bank.entries.length} entries · default {bank.intervalMs / 1000}s ·{' '}
                    {(totalMs / 1000).toFixed(0)}s total · {bank.mode} ·{' '}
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
          <p className="text-sm text-slate-500">No banks yet — create one above. The default show still plays SD images.</p>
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
  sdFiles: string[];
  focusRename: boolean;
  busy: string | null;
  error: string | null;
  flushRef: React.MutableRefObject<(() => Promise<void>) | null>;
  onBack: () => void;
  onChange: (bank: Bank) => void;
  onSaved: (bank: Bank) => void;
  onDelete: () => void;
  onReload: () => void;
  onShowImage: (id: string) => void;
  setError: (error: string | null) => void;
}

const BankEditor: React.FC<BankEditorProps> = ({
  bank, playback, sdFiles, focusRename, busy, error, flushRef,
  onBack, onChange, onSaved, onDelete, onReload, onShowImage, setError,
}) => {
  const [saveState, setSaveState] = useState<'saved' | 'saving' | 'dirty'>('saved');
  const renameRef = useRef<HTMLInputElement>(null);
  const saveTimer = useRef<number | undefined>(undefined);
  const latestBank = useRef(bank);
  const playingThis = playback?.active && !playback.solo && playback.bankId === bank.id;
  latestBank.current = bank;

  useEffect(() => {
    if (focusRename && renameRef.current) {
      renameRef.current.focus();
      renameRef.current.select();
    }
  }, [focusRename]);

  const saveNow = useCallback(async (next: Bank) => {
    window.clearTimeout(saveTimer.current);
    setSaveState('saving');
    const json = await api('/api/banks/save', { bank: next });
    onSaved(json.bank);
    setSaveState('saved');
    const sync = await fetch(`${getDeviceBase()}/api/storage/sync`).then((r) => r.json()).catch(() => null);
    if (sync && (sync.sync === 'failed' || sync.sync === 'offline' || sync.sync === 'conflict')) {
      setError(`Saved on this poi, but the paired card is ${sync.sync}.`);
    }
  }, [onSaved]);

  useEffect(() => {
    flushRef.current = async () => {
      if (saveState === 'saved') return;
      await saveNow(latestBank.current);
    };
    return () => {
      flushRef.current = null;
    };
  }, [flushRef, saveNow, saveState]);

  const update = useCallback((next: Bank) => {
    onChange(next);
    latestBank.current = next;
    setSaveState('dirty');
    window.clearTimeout(saveTimer.current);
    saveTimer.current = window.setTimeout(() => {
      void saveNow(next).catch((e) => {
        setSaveState('dirty');
        setError(`Saving bank failed: ${e instanceof Error ? e.message : 'Request failed'}`);
      });
    }, 600);
  }, [onChange, saveNow, setError]);

  const totalMs = useMemo(
    () => bank.entries.reduce(
      (sum, e) => sum + entryHoldMs(e, bank.intervalMs),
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
    update({ ...bank, entries: [...bank.entries, entry] });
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
            {saveState === 'saved' ? 'Saved' : saveState === 'saving' ? 'Saving…' : 'Unsaved changes'}
          </p>
        </div>

        <div className="grid sm:grid-cols-3 gap-4">
          <div>
            <label htmlFor="bank-interval" className="block text-sm text-slate-300 mb-1">
              Default duration: <span className="font-semibold text-white">{bank.intervalMs / 1000}s</span>
            </label>
            <DurationField
              id="bank-interval"
              label="Default duration in seconds"
              seconds={bank.intervalMs / 1000}
              onCommit={(seconds) =>
                update({
                  ...bank,
                  intervalMs: Math.max(250, Math.round(seconds * 1000)),
                })}
            />
            <span className="text-sm text-slate-400 ml-2">seconds</span>
            <p className="text-xs text-slate-500 mt-1">
              Entries without their own duration follow this, including after it changes.
            </p>
          </div>
          <label className="text-sm text-slate-300 self-start pt-6">
            <input
              type="checkbox"
              checked={bank.mode === 'random'}
              onChange={(e) => update({ ...bank, mode: e.target.checked ? 'random' : 'in-order' })}
              className="mr-2 accent-cyan-500"
            />
            Random
          </label>
          <label className="text-sm text-slate-300 self-start pt-6">
            <input
              type="checkbox"
              checked={bank.loop}
              onChange={(e) => update({ ...bank, loop: e.target.checked })}
              className="mr-2 accent-cyan-500"
            />
            Loop back to the beginning
          </label>
        </div>
        <p className="text-sm text-slate-300">
          Total runtime: <span className="font-semibold text-white">{(totalMs / 1000).toFixed(1)}s</span>
        </p>
        {bank.entries.length > 0 && totalMs > 0 && (
          <div className="flex h-4 rounded overflow-hidden" aria-hidden>
            {bank.entries.map((entry, i) => {
              const hold = entryHoldMs(entry, bank.intervalMs);
              return (
                <div
                  key={i}
                  title={`${entry.name}: ${hold / 1000}s`}
                  className={i % 2 ? 'bg-purple-500' : 'bg-cyan-500'}
                  style={{ width: `${(hold / totalMs) * 100}%` }}
                />
              );
            })}
          </div>
        )}
      </section>

      <section aria-label="Bank entries" className="space-y-2">
        <h3 className="text-sm font-semibold uppercase tracking-widest text-slate-400">
          Entries ({bank.entries.length})
        </h3>
        {bank.entries.length === 0 && (
          <p className="text-sm text-slate-500 border border-dashed border-slate-800 rounded-xl p-4">
            Empty bank. Add SD images or generated patterns below, then Load &amp; play it
            from the main page.
          </p>
        )}
        {bank.entries.map((entry, index) => (
          <div
            key={`${index}-${entry.kind}-${entry.id ?? entry.ref}-${entry.name}`}
            className="flex items-center gap-3 rounded-xl border border-slate-800 bg-slate-900 p-3"
          >
            <span className="text-slate-500 font-mono text-sm w-6">{index + 1}</span>
            <div className="flex-1 min-w-0">
              <p className="font-medium text-white truncate">{entry.name}</p>
              <p className="text-xs text-slate-500">
                {entry.kind === 'image'
                  ? `SD image ${entry.id ?? entry.name}`
                  : entry.kind === 'generated'
                    ? `generated type ${entry.ref}`
                    : 'blackout'}
              </p>
            </div>
            {entry.kind === 'image' && entry.id && (
              <button
                type="button"
                onClick={() => onShowImage(entry.id as string)}
                className="px-3 py-1 rounded-lg text-xs font-semibold bg-cyan-900 text-cyan-100 hover:bg-cyan-800"
              >
                Show
              </button>
            )}
            <label className="text-sm text-slate-300">
              <DurationField
                label={`Duration for ${entry.name} in seconds`}
                seconds={entryHoldMs(entry, bank.intervalMs) / 1000}
                onCommit={(seconds) => {
                  const entries = [...bank.entries];
                  entries[index] = {
                    ...entry,
                    durationMs: Math.max(250, Math.round(seconds * 1000)),
                  };
                  update({ ...bank, entries });
                }}
              />{' '}
              s
            </label>
            {entry.durationMs !== undefined ? (
              <button
                type="button"
                onClick={() => {
                  const entries = [...bank.entries];
                  const cleared = { ...entry };
                  delete cleared.durationMs;
                  entries[index] = cleared;
                  update({ ...bank, entries });
                }}
                className="px-2 py-1 rounded-lg text-xs font-semibold bg-slate-800 text-slate-100 hover:bg-slate-700"
              >
                Use default
              </button>
            ) : (
              <span className="text-xs text-slate-500">default</span>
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
        <div>
          <h4 className="text-xs font-bold uppercase tracking-wide text-orange-300 mb-2">
            Generated / Reactive
          </h4>
          <div className="flex flex-wrap gap-2">
            {GENERATED.map((entry) => (
              <button
                key={entry.name}
                type="button"
                onClick={() => addEntry({ ...entry })}
                className="px-3 py-2 rounded-lg text-sm bg-orange-950 border border-orange-900 text-orange-200 hover:bg-orange-900/60"
              >
                + {entry.name}
              </button>
            ))}
          </div>
        </div>
        <div>
          <h4 className="text-xs font-bold uppercase tracking-wide text-cyan-300 mb-2">
            Images on the SD card
          </h4>
          {sdFiles.length === 0 ? (
            <p className="text-sm text-slate-500">No SD images yet.</p>
          ) : (
            <div className="grid grid-cols-2 sm:grid-cols-3 lg:grid-cols-4 gap-2">
              {sdFiles.map((id) => (
                <div
                  key={id}
                  className="rounded-xl border border-slate-800 bg-slate-950 p-2"
                >
                  <span className="block text-sm font-medium text-white truncate">{id}</span>
                  <div className="flex gap-2 mt-2">
                    <button
                      type="button"
                      onClick={() => addEntry({ kind: 'image', ref: 0, id, name: id })}
                      className="px-2 py-1 rounded text-xs bg-slate-800 text-slate-100 hover:bg-slate-700"
                    >
                      + Add
                    </button>
                    <button
                      type="button"
                      onClick={() => onShowImage(id)}
                      className="px-2 py-1 rounded text-xs bg-cyan-900 text-cyan-100 hover:bg-cyan-800"
                    >
                      Show
                    </button>
                  </div>
                </div>
              ))}
            </div>
          )}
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

export default Banks;
