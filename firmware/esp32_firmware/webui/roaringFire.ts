/**
 * Roaring Fire for starter Bank A slot A13.
 *
 * Mirrors ``_periodic_fbm`` and ``_render_roaring_fire_rgb`` in
 * ``scripts/generate_starter_bank.py``. Seed 312 uses NumPy's
 * ``default_rng`` stream (SeedSequence + PCG64) so the Pattern Library
 * upload matches the generated PNG.
 *
 * NumPy random implementation: NumPy Developers, BSD-3-Clause.
 * https://github.com/numpy/numpy
 *
 * Orientation of the returned grid: index ``led`` is the LED index,
 * 0 = LED 0 (bottom / handle base), 31 = LED 31 (top / outer flame tip).
 */

export const ROARING_FIRE_COLUMNS = 180;
export const ROARING_FIRE_LEDS = 32;
export const ROARING_FIRE_SEED = 312;

type Rgb = [number, number, number];

const INIT_A = 0x43b0d7e5;
const MULT_A = 0x931e8875;
const INIT_B = 0x8b51f9dd;
const MULT_B = 0x58f38ded;
const MIX_MULT_L = 0xca01f9dd;
const MIX_MULT_R = 0x4973f715;
const MASK64 = (1n << 64n) - 1n;
const MASK128 = (1n << 128n) - 1n;
const PCG_MUL = (2549297995355413924n << 64n) + 4865540595714422341n;

function u32(value: number): number {
  return value >>> 0;
}

function mul32(a: number, b: number): number {
  return Math.imul(a, b) >>> 0;
}

function hashmix(value: number, hashConst: [number]): number {
  value = u32(value ^ hashConst[0]);
  hashConst[0] = mul32(hashConst[0], MULT_A);
  value = mul32(value, hashConst[0]);
  return u32(value ^ (value >>> 16));
}

function mix(x: number, y: number): number {
  const result = u32(mul32(MIX_MULT_L, x) - mul32(MIX_MULT_R, y));
  return u32(result ^ (result >>> 16));
}

function seedSequencePool(entropy: number): Uint32Array {
  const poolSize = 4;
  const entropyArray = [entropy >>> 0];
  const mixer = new Uint32Array(poolSize);
  const hashConst: [number] = [INIT_A];
  for (let i = 0; i < poolSize; i++) {
    mixer[i] = hashmix(i < entropyArray.length ? entropyArray[i] : 0, hashConst);
  }
  for (let iSrc = 0; iSrc < poolSize; iSrc++) {
    for (let iDst = 0; iDst < poolSize; iDst++) {
      if (iSrc !== iDst) {
        mixer[iDst] = mix(mixer[iDst], hashmix(mixer[iSrc], hashConst));
      }
    }
  }
  for (let iSrc = poolSize; iSrc < entropyArray.length; iSrc++) {
    for (let iDst = 0; iDst < poolSize; iDst++) {
      mixer[iDst] = mix(mixer[iDst], hashmix(entropyArray[iSrc], hashConst));
    }
  }
  return mixer;
}

function generateState64(pool: Uint32Array, nWords: number): bigint[] {
  let hashConst = INIT_B;
  const state32: number[] = [];
  for (let i = 0; i < nWords * 2; i++) {
    let dataVal = pool[i % pool.length];
    dataVal = u32(dataVal ^ hashConst);
    hashConst = mul32(hashConst, MULT_B);
    dataVal = mul32(dataVal, hashConst);
    dataVal = u32(dataVal ^ (dataVal >>> 16));
    state32.push(dataVal);
  }
  const out: bigint[] = [];
  for (let i = 0; i < nWords; i++) {
    out.push(BigInt(state32[2 * i]) | (BigInt(state32[2 * i + 1]) << 32n));
  }
  return out;
}

function rotr64(value: bigint, rot: number): bigint {
  rot &= 63;
  if (rot === 0) return value & MASK64;
  return ((value >> BigInt(rot)) | ((value << BigInt(64 - rot)) & MASK64)) & MASK64;
}

/** NumPy ``default_rng(seed)`` for the draws Roaring Fire uses. */
class NumpyGenerator {
  private state: bigint;
  private inc: bigint;
  private hasUint32 = false;
  private uinteger = 0;

  constructor(seed: number) {
    const words = generateState64(seedSequencePool(seed), 4);
    const initState = (words[0] << 64n) | words[1];
    const initSeq = (words[2] << 64n) | words[3];
    this.state = 0n;
    this.inc = ((initSeq << 1n) | 1n) & MASK128;
    this.step();
    this.state = (this.state + initState) & MASK128;
    this.step();
  }

  private step(): void {
    this.state = (this.state * PCG_MUL + this.inc) & MASK128;
  }

  private nextUint64(): bigint {
    this.step();
    const high = this.state >> 64n;
    const low = this.state & MASK64;
    const rot = Number(high >> 58n);
    return rotr64(high ^ low, rot);
  }

  private nextUint32(): number {
    if (this.hasUint32) {
      this.hasUint32 = false;
      return this.uinteger >>> 0;
    }
    const next = this.nextUint64();
    this.hasUint32 = true;
    this.uinteger = Number((next >> 32n) & 0xffffffffn) >>> 0;
    return Number(next & 0xffffffffn) >>> 0;
  }

  random(): number {
    return Number(this.nextUint64() >> 11n) * (1.0 / 9007199254740992.0);
  }

  uniform(low: number, high: number): number {
    return low + (high - low) * this.random();
  }

  /** ``integers(low, high)`` with the default int64 / Lemire uint32 path. */
  integers(low: number, high: number): number {
    const rng = high - 1 - low;
    if (rng === 0) return low;
    const rngExcl = rng + 1;
    let product = BigInt(this.nextUint32()) * BigInt(rngExcl);
    let leftover = Number(product & 0xffffffffn);
    if (leftover < rngExcl) {
      const threshold = (0xffffffff - rng) % rngExcl;
      while (leftover < threshold) {
        product = BigInt(this.nextUint32()) * BigInt(rngExcl);
        leftover = Number(product & 0xffffffffn);
      }
    }
    return low + Number(product >> 32n);
  }
}

function periodicFbm(
  gridX: Float64Array,
  gridY: Float64Array,
  rng: NumpyGenerator,
  baseFx: number,
  octaves: number,
  lacunarity: number,
  gain: number,
  shearRange: number,
  ridged: boolean,
): Float64Array {
  const count = gridX.length;
  const value = new Float64Array(count);
  let amp = 1;
  let ampSum = 0;
  let fx = baseFx;
  for (let octave = 0; octave < octaves; octave++) {
    const layer = new Float64Array(count);
    const jitter = Math.max(1, Math.floor(fx / 4));
    for (let component = 0; component < 4; component++) {
      const fOffset = rng.integers(-jitter, jitter + 1);
      const fActual = Math.max(1, fx + fOffset);
      const px = rng.uniform(0, 2 * Math.PI);
      const py = rng.uniform(0, 2 * Math.PI);
      const shear = rng.uniform(-shearRange, shearRange);
      const fy = 2.5 * lacunarity ** octave;
      for (let i = 0; i < count; i++) {
        layer[i] +=
          Math.sin(fActual * gridX[i] + shear * gridY[i] + px) *
          Math.cos(fy * gridY[i] + py);
      }
    }
    for (let i = 0; i < count; i++) {
      let sample = layer[i] / 4;
      if (ridged) {
        const ridge = 1 - Math.abs(sample);
        sample = ridge * ridge;
      } else {
        sample = (sample + 1) * 0.5;
      }
      value[i] += amp * sample;
    }
    ampSum += amp;
    amp *= gain;
    fx = Math.trunc(fx * lacunarity);
  }
  for (let i = 0; i < count; i++) {
    value[i] /= ampSum;
  }
  return value;
}

function linspace(start: number, stop: number, count: number, endpoint: boolean): Float64Array {
  const out = new Float64Array(count);
  if (count === 1) {
    out[0] = start;
    return out;
  }
  const step = endpoint ? (stop - start) / (count - 1) : (stop - start) / count;
  for (let i = 0; i < count; i++) {
    out[i] = start + i * step;
  }
  if (endpoint) out[count - 1] = stop;
  return out;
}

/**
 * Render Roaring Fire as ``[led][column]`` RGB.
 * LED 0 is the handle base; LED 31 is the outer flame tip.
 */
export function renderRoaringFire(): Rgb[][] {
  const width = ROARING_FIRE_COLUMNS;
  const height = ROARING_FIRE_LEDS;
  const xs = linspace(0, 2 * Math.PI, width, false);
  const ys = linspace(0, 1, height, true);
  const count = width * height;
  const gridX = new Float64Array(count);
  const gridY = new Float64Array(count);
  // Numpy meshgrid(..., indexing='xy'): row 0 is y=0, the outer tip.
  for (let row = 0; row < height; row++) {
    for (let col = 0; col < width; col++) {
      const i = row * width + col;
      gridX[i] = xs[col];
      gridY[i] = ys[row];
    }
  }

  const rng = new NumpyGenerator(ROARING_FIRE_SEED);
  const warp1Field = periodicFbm(gridX, gridY, rng, 6, 3, 2, 0.55, 2.5, false);
  const warp1 = new Float64Array(count);
  for (let i = 0; i < count; i++) {
    warp1[i] = (warp1Field[i] - 0.5) * 0.6 * (1 - gridY[i]);
  }
  const warpedOnce = new Float64Array(count);
  for (let i = 0; i < count; i++) {
    warpedOnce[i] = gridX[i] + warp1[i];
  }
  const warp2Field = periodicFbm(warpedOnce, gridY, rng, 12, 3, 2, 0.55, 4, false);
  const warpedX = new Float64Array(count);
  for (let i = 0; i < count; i++) {
    const warp2 = (warp2Field[i] - 0.5) * 0.3 * (1 - gridY[i]);
    warpedX[i] = gridX[i] + warp1[i] + warp2;
  }
  const nMain = periodicFbm(warpedX, gridY, rng, 11, 5, 2, 0.6, 4.5, true);

  const heat = new Float64Array(count);
  for (let i = 0; i < count; i++) {
    const y = gridY[i];
    let sample = nMain[i] * 1.35 - (1 - y) ** 0.95 * 0.95 + y ** 2.2 * 0.65;
    sample = Math.min(1, Math.max(0, sample));
    heat[i] = sample ** 1.15;
  }

  const sparkRng = new NumpyGenerator(ROARING_FIRE_SEED + 55);
  const sparkRows = Math.max(1, Math.floor(height / 3));
  for (let spark = 0; spark < 22; spark++) {
    const sparkX = sparkRng.integers(0, width);
    const sparkY = sparkRng.integers(0, sparkRows);
    const index = sparkY * width + sparkX;
    heat[index] = Math.max(heat[index], sparkRng.uniform(0.65, 1));
  }

  const gamma = 1.85;
  const byTipRow: Rgb[][] = [];
  for (let row = 0; row < height; row++) {
    const line: Rgb[] = [];
    for (let col = 0; col < width; col++) {
      const sample = heat[row * width + col];
      if (sample < 0.05) {
        line.push([0, 0, 0]);
        continue;
      }
      const red = Math.min(1, Math.max(0, (sample - 0.04) / 0.3));
      const green = Math.min(1, Math.max(0, (sample - 0.28) / 0.48));
      const blue = Math.min(1, Math.max(0, (sample - 0.72) / 0.28));
      line.push([
        Math.trunc(Math.min(255, Math.max(0, red ** (gamma * 0.85) * 255))),
        Math.trunc(Math.min(255, Math.max(0, green ** (gamma * 1.05) * 255))),
        Math.trunc(Math.min(255, Math.max(0, blue ** (gamma * 1.15) * 255))),
      ]);
    }
    byTipRow.push(line);
  }

  const byLed: Rgb[][] = [];
  for (let led = 0; led < height; led++) {
    byLed.push(byTipRow[height - 1 - led]);
  }
  return byLed;
}
