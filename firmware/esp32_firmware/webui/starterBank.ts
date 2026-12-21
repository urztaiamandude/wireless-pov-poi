import { renderRoaringFire } from './roaringFire';

/**
 * Starter Bank A: 13 patterns, 180 columns x 32 LEDs.
 *
 * Treating each pattern as an image the performer picks and uploads is
 * inspired by Open Pixel Poi (Mitch Lustig, GPL-3.0). No Open Pixel Poi
 * source is copied. https://github.com/Mitchlol/Open-Pixel-Poi
 *
 * These formulas mirror scripts/generate_starter_bank.py exactly, so the
 * Pattern Library renders (and uploads) the same picture the generated
 * PNGs contain. Change one, change the other. Roaring Fire lives in
 * roaringFire.ts and follows the same generator.
 *
 * Orientation: patternPixel(name, column, led) takes the LED index,
 * 0 = LED 0 (bottom of the image along the strip), 31 = LED 31 (top).
 * drawPatternStrip writes canvas row 0 as LED 31 (top row first), which
 * is what POST /api/image and povImage.createRawRGB expect.
 *
 * Columns wrap at 180: the image tiles around the spin circle at the
 * fixed angular pitch instead of stretching across 360 degrees.
 */

export const STARTER_COLUMNS = 180;
export const STARTER_LEDS = 32;

export type StarterFamily = 'generated' | 'images';

export interface StarterPattern {
  /** Bank slot label, A1-A13. */
  slot: string;
  name: string;
  family: StarterFamily;
  blurb: string;
}

export const STARTER_BANK: StarterPattern[] = [
  { slot: 'A1', name: 'Nebula Spiral', family: 'generated', blurb: 'spin-sync spiral' },
  { slot: 'A2', name: 'Aurora Curtain', family: 'generated', blurb: 'green-blue curtain' },
  { slot: 'A3', name: 'Checker Orbit', family: 'images', blurb: 'amber checkerboard' },
  { slot: 'A4', name: 'Fire Ring', family: 'generated', blurb: 'ember ring' },
  { slot: 'A5', name: 'Split Spin', family: 'images', blurb: 'two-tone split' },
  { slot: 'A6', name: 'Starfield', family: 'images', blurb: 'sparse stars' },
  { slot: 'A7', name: 'Waveform', family: 'generated', blurb: 'sine trace' },
  { slot: 'A8', name: 'Rainbow Strobe', family: 'images', blurb: 'strobed rainbow' },
  { slot: 'A9', name: 'Mandala', family: 'generated', blurb: 'ring mandala' },
  { slot: 'A10', name: 'Ocean Swell', family: 'generated', blurb: 'blue swell' },
  { slot: 'A11', name: 'Sunset Bands', family: 'images', blurb: 'four bands' },
  { slot: 'A12', name: 'NEBULA Text', family: 'images', blurb: 'block letters' },
  { slot: 'A13', name: 'Roaring Fire', family: 'generated', blurb: 'seamless roaring fire' },
];

type Rgb = [number, number, number];

let roaringFireCache: Rgb[][] | null = null;

function roaringFirePixel(column: number, led: number): Rgb {
  if (!roaringFireCache) roaringFireCache = renderRoaringFire();
  return roaringFireCache[led][column];
}

function hsv(h: number, s = 1, v = 1): Rgb {
  h = ((h % 1) + 1) % 1;
  const i = Math.floor(h * 6);
  const f = h * 6 - i;
  const p = v * (1 - s);
  const q = v * (1 - f * s);
  const t = v * (1 - (1 - f) * s);
  const table: Rgb[] = [
    [v, t, p], [q, v, p], [p, v, t], [p, q, v], [t, p, v], [v, p, q],
  ];
  const [r, g, b] = table[i % 6];
  return [Math.trunc(r * 255), Math.trunc(g * 255), Math.trunc(b * 255)];
}

function scale(color: Rgb, k: number): Rgb {
  const clamped = Math.max(0, Math.min(1, k));
  return [
    Math.trunc(color[0] * clamped),
    Math.trunc(color[1] * clamped),
    Math.trunc(color[2] * clamped),
  ];
}

function mix(a: Rgb, b: Rgb, k: number): Rgb {
  return [
    Math.trunc(a[0] + (b[0] - a[0]) * k),
    Math.trunc(a[1] + (b[1] - a[1]) * k),
    Math.trunc(a[2] + (b[2] - a[2]) * k),
  ];
}

/** Deterministic starfield hash, identical to the Python generator. */
function starBrightness(column: number, row: number): number {
  let h = (column * STARTER_LEDS + row + 7) >>> 0;
  h = Math.imul(h ^ (h >>> 16), 0x45d9f3b) >>> 0;
  h = Math.imul(h ^ (h >>> 16), 0x45d9f3b) >>> 0;
  h = (h ^ (h >>> 16)) >>> 0;
  if (h % 1000 >= 45) return 0;
  return 0.35 + (0.65 * (Math.floor(h / 1000) % 1000)) / 999;
}

const FONT: Record<string, string[]> = {
  N: ['10001', '11001', '10101', '10011', '10001', '10001', '10001'],
  E: ['11111', '10000', '11110', '10000', '11110', '10000', '11111'],
  B: ['11110', '10001', '11110', '10001', '10001', '10001', '11110'],
  U: ['10001', '10001', '10001', '10001', '10001', '10001', '01110'],
  L: ['10000', '10000', '10000', '10000', '10000', '10000', '11111'],
  A: ['01110', '10001', '10001', '11111', '10001', '10001', '10001'],
  ' ': ['00000', '00000', '00000', '00000', '00000', '00000', '00000'],
};

/**
 * RGB for one pixel. `led` is the LED index (0 bottom, 31 top) and
 * `column` wraps at STARTER_COLUMNS.
 */
export function patternPixel(name: string, column: number, led: number): Rgb {
  const c = ((column % STARTER_COLUMNS) + STARTER_COLUMNS) % STARTER_COLUMNS;
  const r = led;
  const t = c / STARTER_COLUMNS;
  const u = r / (STARTER_LEDS - 1);

  switch (name) {
    case 'Nebula Spiral': {
      const v = (Math.sin((t * 3 - u * 2.2) * 2 * Math.PI) + 1) / 2;
      return mix([20, 0, 60], hsv(0.75 - 0.25 * v), Math.pow(v, 1.5));
    }
    case 'Aurora Curtain': {
      const v = (Math.sin((t * 5 + Math.sin(u * 3) * 0.3) * 2 * Math.PI) + 1) / 2;
      return scale(mix([0, 255, 170], [0, 80, 255], u), 0.25 + 0.75 * v * (1 - u * 0.4));
    }
    case 'Checker Orbit':
      return (Math.floor(c / 10) + Math.floor(r / 4)) % 2 ? [255, 180, 0] : [30, 0, 80];
    case 'Fire Ring': {
      const v =
        (Math.sin(t * 2 * Math.PI * 7 + u * 9) +
          Math.sin(t * 2 * Math.PI * 13 - u * 5)) / 4 + 0.5;
      return mix([120, 10, 0], [255, 200, 40],
        Math.max(0, Math.min(1, v * (1.2 - u * 0.5))));
    }
    case 'Split Spin':
      return u < 0.5 ? hsv(t * 2) : hsv(t * 2 + 0.5);
    case 'Starfield': {
      const s = starBrightness(c, r);
      return s ? scale([200, 220, 255], s) : [5, 5, 25];
    }
    case 'Waveform': {
      const center = 0.5 + 0.32 * Math.sin(t * 2 * Math.PI * 3);
      return scale([0, 255, 220], Math.max(0, 1 - Math.abs(u - center) * 7));
    }
    case 'Rainbow Strobe':
      return Math.floor(c / 6) % 2 === 0 ? hsv(u * 0.85) : [0, 0, 0];
    case 'Mandala': {
      const v = Math.abs(Math.sin(t * 2 * Math.PI * 6 + u * Math.PI * 2));
      const ring = Math.floor(u * 8) % 2 === 0 ? 1 : 0.35;
      return scale(hsv(0.08 + u * 0.25), v * ring);
    }
    case 'Ocean Swell': {
      const v = (Math.sin((t * 4 + u * 1.5) * 2 * Math.PI) + 1) / 2;
      return mix([0, 20, 90], [0, 220, 255], v);
    }
    case 'Sunset Bands': {
      const bands: Rgb[] = [[255, 90, 40], [255, 160, 60], [200, 40, 120], [70, 20, 140]];
      return bands[Math.min(3, Math.floor(u * 4))];
    }
    case 'NEBULA Text': {
      const word = 'NEBULA ';
      const cc = Math.floor(c / 2) % 42;
      const ch = word[Math.floor(cc / 6)];
      const cx = cc % 6;
      if (r >= 6 && r <= 25 && cx < 5) {
        const fontRow = Math.floor(((25 - r) / 20) * 7);
        if (FONT[ch][fontRow][cx] === '1') return hsv(t + 0.55);
      }
      return [8, 0, 20];
    }
    case 'Roaring Fire':
      return roaringFirePixel(c, r);
    default:
      return [0, 0, 0];
  }
}

/**
 * Draw a pattern as a 180x32 strip image on `canvas` (resized to fit).
 * Canvas row 0 is LED 31 (top), row 31 is LED 0, matching the upload
 * convention, so the same canvas can go straight to createRawRGB.
 */
export function drawPatternStrip(canvas: HTMLCanvasElement, name: string): void {
  canvas.width = STARTER_COLUMNS;
  canvas.height = STARTER_LEDS;
  const ctx = canvas.getContext('2d');
  if (!ctx) return;
  const img = ctx.createImageData(STARTER_COLUMNS, STARTER_LEDS);
  for (let c = 0; c < STARTER_COLUMNS; c++) {
    for (let led = 0; led < STARTER_LEDS; led++) {
      const [r, g, b] = patternPixel(name, c, led);
      const row = STARTER_LEDS - 1 - led;
      const i = (row * STARTER_COLUMNS + c) * 4;
      img.data[i] = r;
      img.data[i + 1] = g;
      img.data[i + 2] = b;
      img.data[i + 3] = 255;
    }
  }
  ctx.putImageData(img, 0, 0);
}
