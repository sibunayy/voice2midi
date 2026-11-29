// Voice2Midi DSP engine. Pure JavaScript port of src/dsp (C++).
// Runs inside an AudioWorklet and in Node (tests). No browser APIs.

const lround = (x) => (x < 0 ? -Math.round(-x) : Math.round(x));
const clamp = (x, lo, hi) => (x < lo ? lo : x > hi ? hi : x);

// ---------- Scales ----------
export const SCALE_NAMES = [
  'Chromatic', 'Major', 'Natural Minor', 'Harmonic Minor', 'Melodic Minor',
  'Dorian', 'Phrygian', 'Lydian', 'Mixolydian', 'Locrian',
  'Major Pentatonic', 'Minor Pentatonic', 'Blues', 'Custom',
];
export const KEY_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
export const CHORD_NAMES = ['Off (single note)', 'Power (1-5)', 'Triad', 'Seventh', 'Octave', 'Sus2', 'Sus4'];

const SCALE_INTERVALS = [
  null, [0, 2, 4, 5, 7, 9, 11], [0, 2, 3, 5, 7, 8, 10], [0, 2, 3, 5, 7, 8, 11],
  [0, 2, 3, 5, 7, 9, 11], [0, 2, 3, 5, 7, 9, 10], [0, 1, 3, 5, 7, 8, 10],
  [0, 2, 4, 6, 7, 9, 11], [0, 2, 4, 5, 7, 9, 10], [0, 1, 3, 5, 6, 8, 10],
  [0, 2, 4, 7, 9], [0, 3, 5, 7, 10], [0, 3, 5, 6, 7, 10], null,
];

const pitchClass = (n) => ((n % 12) + 12) % 12;

export class ScaleLock {
  constructor() { this.pcMask = 0x0fff; }
  set(key, scale, customMask) {
    const iv = SCALE_INTERVALS[scale];
    if (scale === 13) {
      this.pcMask = customMask & 0x0fff;
    } else if (!iv) {
      this.pcMask = 0x0fff;
    } else {
      let rel = 0;
      for (const i of iv) rel |= 1 << i;
      const k = pitchClass(key);
      this.pcMask = ((rel << k) | (rel >> (12 - k))) & 0x0fff;
    }
    if (this.pcMask === 0) this.pcMask = 0x0fff;
  }
  allows(note) { return ((this.pcMask >> pitchClass(note)) & 1) !== 0; }
  isChromatic() { return this.pcMask === 0x0fff; }
  nearestAllowed(m) {
    const lo = Math.floor(m) - 7, hi = Math.ceil(m) + 7;
    let best = lround(m), bestDist = 1e9;
    for (let n = lo; n <= hi; n++) {
      if (!this.allows(n)) continue;
      const d = Math.abs(m - n);
      if (d < bestDist) { bestDist = d; best = n; }
    }
    return best;
  }
}

// ---------- Chords ----------
function scaleStep(root, steps, scale) {
  let note = root;
  for (let s = 0; s < steps; s++) {
    do { note++; } while (!scale.allows(note) && note < root + 24);
  }
  return note;
}

export function buildChord(root, mode, scale, inversion, openVoicing) {
  const tones = [root];
  const diatonic = !scale.isChromatic() && scale.allows(root);
  const deg = (steps, fallback) => (diatonic ? scaleStep(root, steps, scale) : root + fallback);
  switch (mode) {
    case 1: tones.push(root + 7); break;
    case 4: tones.push(root + 12); break;
    case 2: tones.push(deg(2, 4), deg(4, 7)); break;
    case 3: tones.push(deg(2, 4), deg(4, 7), deg(6, 10)); break;
    case 5: tones.push(deg(1, 2), deg(4, 7)); break;
    case 6: tones.push(deg(3, 5), deg(4, 7)); break;
    default: break;
  }
  const n = tones.length;
  if (n > 1) {
    if (openVoicing && n >= 3) tones[1] += 12;
    tones.sort((a, b) => a - b);
    const inv = clamp(inversion, 0, n - 1);
    for (let i = 0; i < inv; i++) tones[i] += 12;
    tones.sort((a, b) => a - b);
  }
  return tones.filter((x) => x >= 0 && x <= 127).slice(0, 4);
}

// ---------- Biquad ----------
class Biquad {
  constructor() { this.b0 = 1; this.b1 = 0; this.b2 = 0; this.a1 = 0; this.a2 = 0; this.z1 = 0; this.z2 = 0; }
  design(fs, fc, q, lowpass) {
    const w0 = 2 * Math.PI * fc / fs, c = Math.cos(w0), s = Math.sin(w0);
    const alpha = s / (2 * q), a0 = 1 + alpha;
    if (lowpass) { this.b0 = (1 - c) / 2 / a0; this.b1 = (1 - c) / a0; this.b2 = this.b0; }
    else { this.b0 = (1 + c) / 2 / a0; this.b1 = -(1 + c) / a0; this.b2 = this.b0; }
    this.a1 = -2 * c / a0;
    this.a2 = (1 - alpha) / a0;
  }
  reset() { this.z1 = 0; this.z2 = 0; }
  process(x) {
    const y = this.b0 * x + this.z1;
    this.z1 = this.b1 * x - this.a1 * y + this.z2;
    this.z2 = this.b2 * x - this.a2 * y;
    return y;
  }
}

// ---------- YIN pitch detector ----------
const RING = 4096, RING_MASK = RING - 1;
const YIN_THRESHOLD = 0.2, OVERLAP = 0.75;

const NO_PITCH = { frequency: 0, confidence: 0 };

class PitchDetector {
  constructor() {
    this.hp = new Biquad(); this.lp1 = new Biquad(); this.lp2 = new Biquad();
    this.ring = new Float32Array(RING); this.frame = new Float32Array(RING);
    this.cmnd = new Float32Array(RING / 2 + 2);
    this.lowestHz = 80; this.highestHz = 1500;
    this.writePos = 0; this.filled = 0; this.decimCounter = 0;
    this.lastTau = 0; this.badFrames = 0;
    this.tauMin = 10; this.tauMax = 200;
    this.res = { frequency: 0, confidence: 0 };
  }
  prepare(fs) {
    this.fs = fs > 0 ? fs : 48000;
    this.decimation = Math.max(1, lround(this.fs / 16000));
    this.fsd = this.fs / this.decimation;
    this.hp.design(this.fs, 50, 0.707, false);
    const lpHz = Math.min(3000, 0.4 * this.fsd);
    this.lp1.design(this.fs, lpHz, 0.541, true);
    this.lp2.design(this.fs, lpHz, 1.307, true);
    this.setRange(this.lowestHz, this.highestHz);
    this.reset();
  }
  reset() {
    this.hp.reset(); this.lp1.reset(); this.lp2.reset();
    this.ring.fill(0);
    this.writePos = 0; this.filled = 0; this.decimCounter = 0;
    this.forgetPitch();
  }
  setRange(lo, hi) {
    this.lowestHz = clamp(lo, 30, 1000);
    this.highestHz = clamp(hi, this.lowestHz * 2, 4000);
    this.tauMax = Math.min(Math.ceil(this.fsd / this.lowestHz), RING / 2 - 2);
    this.tauMin = Math.max(2, Math.floor(this.fsd / this.highestHz));
  }
  forgetPitch() { this.lastTau = 0; this.badFrames = 0; }
  pushInput(x) {
    let y = this.hp.process(x);
    y = this.lp1.process(y);
    y = this.lp2.process(y);
    if (++this.decimCounter >= this.decimation) {
      this.decimCounter = 0;
      this.ring[this.writePos] = y;
      this.writePos = (this.writePos + 1) & RING_MASK;
      if (this.filled < RING) this.filled++;
    }
  }
  analyze(newestOnly) {
    const r = this.res; r.frequency = 0; r.confidence = 0;
    const { tauMax, tauMin, fsd } = this;
    let N = 2 * tauMax + 1;
    if (this.lastTau > 0) {
      const lim = Math.min(tauMax, Math.ceil(2 * this.lastTau));
      const byPeriod = Math.ceil((1 + OVERLAP) * lim) + 1;
      const byTime = Math.ceil(2 * this.lastTau + 0.003 * fsd) + 4;
      N = Math.min(N, Math.max(byPeriod, byTime));
    }
    if (newestOnly > 0) N = Math.min(N, newestOnly);
    N = Math.min(N, this.filled);
    const tauLimit = Math.min(tauMax, Math.floor(N / (1 + OVERLAP)));
    if (tauLimit < tauMin + 3) return r;
    const W = N - tauLimit;
    const attack = N < 2 * tauMax + 1;
    const shortFrame = newestOnly > 0 || this.lastTau > 0;

    const f = this.frame, ring = this.ring, cmnd = this.cmnd;
    const start = (this.writePos - N) & RING_MASK;
    let energy = 0;
    for (let i = 0; i < N; i++) { const v = ring[(start + i) & RING_MASK]; f[i] = v; energy += v * v; }
    if (energy < 1e-10) return r;

    cmnd[0] = 1;
    let running = 0;
    for (let tau = 1; tau <= tauLimit; tau++) {
      const len = attack ? N - tau : W;
      let d = 0;
      for (let j = 0; j < len; j++) { const diff = f[j] - f[j + tau]; d += diff * diff; }
      if (attack) d *= W / len;
      running += d;
      cmnd[tau] = running > 0 ? d * tau / running : 1;
    }

    let tau = -1;
    for (let t = tauMin; t < tauLimit; t++) {
      if (cmnd[t] < YIN_THRESHOLD) {
        while (t + 1 < tauLimit && cmnd[t + 1] < cmnd[t]) t++;
        tau = t;
        break;
      }
    }
    if (tau < 0) {
      // No clear dip (breathy or vibrato voice). Take the first local minimum that is
      // almost as deep as the deepest one. This avoids octave-down errors.
      let best = 1e9;
      for (let t = tauMin; t < tauLimit; t++) best = Math.min(best, cmnd[t]);
      if (best > 0.55) {
        if (shortFrame && ++this.badFrames >= 3) this.forgetPitch();
        return r;
      }
      for (let t = tauMin + 1; t < tauLimit - 1; t++) {
        if (cmnd[t] <= best + 0.10 && cmnd[t] <= cmnd[t - 1] && cmnd[t] < cmnd[t + 1]) { tau = t; break; }
      }
      if (tau < 0) return r;
    }
    if (shortFrame && tau >= tauLimit - 1) { if (++this.badFrames >= 3) this.forgetPitch(); return r; }
    if (shortFrame && (N - tau) < Math.max(OVERLAP * tau, 0.003 * fsd)) return r;

    let betterTau = tau;
    if (tau > 1 && tau < tauLimit) {
      const s0 = cmnd[tau - 1], s1 = cmnd[tau], s2 = cmnd[tau + 1];
      const den = s0 + s2 - 2 * s1;
      if (Math.abs(den) > 1e-12) betterTau = tau + 0.5 * (s0 - s2) / den;
    }
    r.frequency = fsd / betterTau;
    r.confidence = clamp(1 - cmnd[tau], 0, 1);
    if (r.frequency < this.lowestHz * 0.97 || r.frequency > this.highestHz * 1.03) r.confidence = 0;
    if (r.confidence >= 0.7) { this.lastTau = betterTau; this.badFrames = 0; }
    else if (++this.badFrames >= 3) this.forgetPitch();
    return r;
  }
}

// ---------- Onset gate ----------
class OnsetGate {
  constructor() { this.levels = new Float32Array(16); this.reset(); }
  reset() { this.levels.fill(-120); this.pos = 0; this.levelDb = -120; this.open = false; this.armed = true; }
  // peak opens and closes the gate. Attacks are found on the short-term power,
  // because the peak of a voiced sound changes with the phase of its harmonics.
  update(peak, power, gateDb, onsetDb) {
    this.levelDb = 20 * Math.log10(Math.max(peak, 1e-6));
    this.open = this.open ? this.levelDb > gateDb - 4 : this.levelDb > gateDb;
    const powerDb = 10 * Math.log10(Math.max(power, 1e-12));
    let minPast = 1e9;
    for (let k = 4; k <= 12; k++) minPast = Math.min(minPast, this.levels[(this.pos - k) & 15]);
    this.levels[this.pos] = powerDb;
    this.pos = (this.pos + 1) & 15;
    const rise = powerDb - minPast;
    if (this.armed && this.open && rise > onsetDb) { this.armed = false; return true; }
    if (!this.armed && rise < 0.5 * onsetDb) this.armed = true;
    return false;
  }
}

// ---------- Voice engine ----------
export const HOP = 64;
const LONG_MASK = 127; // pitch history for the drift guard (128 hops)

export const DEFAULT_PARAMS = {
  inputGainDb: 0, sensitivity: 0.5, advanced: false, gateDb: -50, confidence: 0.80,
  lowestHz: 90, highestHz: 1400,
  key: 0, scale: 0, customMask: 0x0fff, snapStrength: 1, hysteresisCents: 25,
  stableHops: 4, changeMs: 15, minNoteMs: 60, releaseMs: 30, retrigger: true,
  glideSpeed: 35, moveSt: 0.8, moveWindowMs: 60, farSt: 1.2,
  attackSettleMs: 20, settleCents: 25, slideRate: 4, onsetDb: 14,
  tuningCents: 0, driftCompensation: false, driftSeconds: 6, driftMaxSpeed: 8,
  bendEnabled: false, bendRange: 2, bendAmount: 1, bendSmoothMs: 15,
  channel: 1, octave: 0, transpose: 0, dynamicVelocity: true, fixedVelocity: 100,
  chord: 0, inversion: 0, openVoicing: false, legato: false,
};

export class VoiceEngine {
  constructor() {
    this.params = { ...DEFAULT_PARAMS };
    this.scaleLock = new ScaleLock();
    this.detector = new PitchDetector();
    this.gate = new OnsetGate();
    this.meters = { sungNote: -1, heldNote: -1, centsOff: 0, driftCents: 0, levelDb: -120, confidence: 0 };
    this.median = [0, 0, 0]; this.history = new Float64Array(8);
    this.longHist = new Float64Array(LONG_MASK + 1);
    this.drift = 0;
    this.events = [];
    this.driftResetRequested = false;
    this.power = 0; this.powerCoef = 0.003;
  }
  prepare(sampleRate) {
    this.fs = sampleRate > 0 ? sampleRate : 48000;
    this.hopSeconds = HOP / this.fs;
    this.envRelease = Math.exp(-1 / (0.030 * this.fs));
    this.powerCoef = 1 - Math.exp(-1 / (0.008 * this.fs));
    this.detector.prepare(this.fs);
    this.setParams(this.params);
    this.reset();
  }
  reset() {
    this.detector.reset(); this.gate.reset();
    this.envelope = 0; this.power = 0; this.hopCounter = 0; this.hopsSinceGateOpen = 0;
    this.held = -1; this.activeOut = []; this.activeChannel = 1;
    this.candidate = -1; this.candidateCount = 0; this.changeTime = 0;
    this.prevVoiced = false; this.confSmoothed = 0; this.onsetPending = 0;
    this.heldTime = 0; this.unvoicedTime = 0; this.timeSinceOnset = 1;
    this.medianCount = 0; this.medianPos = 0;
    this.historyCount = 0; this.historyPos = 0; this.voicedTime = 0;
    this.longCount = 0; this.longPos = 0; this.timeSinceArticulation = 1;
    this.bendSmoothed = 0; this.lastBendSent = 8192; this.hopsSinceBend = 0;
    this.meters.heldNote = -1; this.meters.sungNote = -1;
  }
  setParams(p) {
    const q = this.params = { ...this.params, ...p };
    q.stableHops = clamp(q.stableHops | 0, 1, 16);
    q.changeMs = clamp(q.changeMs, 0, 200);
    q.channel = clamp(q.channel | 0, 1, 16);
    q.fixedVelocity = clamp(q.fixedVelocity | 0, 1, 127);
    q.bendRange = clamp(q.bendRange, 1, 48);
    this.gain = Math.pow(10, q.inputGainDb / 20);
    if (q.advanced) { this.gateDb = q.gateDb; this.confThreshold = q.confidence; }
    else {
      const s = clamp(q.sensitivity, 0, 1);
      this.gateDb = -30 - 40 * s;
      this.confThreshold = 0.95 - 0.30 * s;
    }
    this.detector.setRange(q.lowestHz, q.highestHz);
    this.scaleLock.set(q.key, q.scale, q.customMask);
  }
  requestDriftReset() { this.driftResetRequested = true; }
  estimatedLatencySamples() {
    return lround(this.fs / Math.max(30, this.params.lowestHz)) + this.params.stableHops * HOP;
  }

  // Processes a mono block. Returns the array of MIDI events (reused each call).
  process(mono, numSamples) {
    const ev = this.events; ev.length = 0;
    if (this.driftResetRequested) { this.drift = 0; this.driftResetRequested = false; }
    const gain = this.gain, det = this.detector;
    for (let i = 0; i < numSamples; i++) {
      const x = mono[i] * gain;
      det.pushInput(x);
      const ax = Math.abs(x);
      this.envelope = ax > this.envelope ? ax : this.envelope * this.envRelease;
      this.power += (x * x - this.power) * this.powerCoef;
      if (++this.hopCounter >= HOP) { this.hop(i); this.hopCounter = 0; }
    }
    this.meters.driftCents = this.drift;
    return ev;
  }

  allNotesOff(offset = 0) {
    if (this.held >= 0) this.stopNotes(offset);
    this.medianCount = 0;
    return this.events;
  }

  snap(m) {
    const chromatic = lround(m);
    if (this.scaleLock.allows(chromatic)) return chromatic;
    const tolerance = (1 - clamp(this.params.snapStrength, 0, 1)) * 0.5;
    if (Math.abs(m - chromatic) < tolerance) return chromatic;
    return this.scaleLock.nearestAllowed(m);
  }

  hop(offset) {
    const P = this.params, gate = this.gate, det = this.detector;
    const wasOpen = gate.open;
    const onset = gate.update(this.envelope, this.power, this.gateDb, P.onsetDb);
    // An attack can arrive before the pitch of the new syllable is known. Remember it
    // for a short time, so a repeated syllable on the same pitch still retriggers.
    if (onset) this.onsetPending = 0.08;
    else this.onsetPending = Math.max(0, this.onsetPending - this.hopSeconds);
    // A level rise inside a sound that is already tracked must not reset the tracker.
    if (!gate.open) { this.hopsSinceGateOpen = 0; det.forgetPitch(); }
    else if (!wasOpen || (onset && !this.prevVoiced)) { this.hopsSinceGateOpen = 1; det.forgetPitch(); }
    else this.hopsSinceGateOpen++;
    const newest = gate.open
      ? Math.max(1, Math.trunc(((2 * this.hopsSinceGateOpen - 1) * HOP / 2) / det.decimation)) : 0;
    // Under the gate the signal is noise. Do not analyse it: the result is random.
    const pr = gate.open ? det.analyze(newest) : NO_PITCH;
    this.meters.levelDb = gate.levelDb;
    {
      const target = gate.open ? pr.confidence : 0;
      this.confSmoothed += (target - this.confSmoothed) * (target > this.confSmoothed ? 0.35 : 0.06);
      if (!gate.open && this.confSmoothed < 0.01) this.confSmoothed = 0;
      this.meters.confidence = this.confSmoothed;
    }

    this.heldTime += this.hopSeconds;
    this.timeSinceOnset += this.hopSeconds;
    this.timeSinceArticulation = onset ? 0 : this.timeSinceArticulation + this.hopSeconds;
    if (this.held >= 0 && this.activeChannel !== P.channel) this.stopNotes(offset);

    // Starting a note needs the full confidence. A sounding note keeps tracking with a
    // lower confidence while the pitch stays near the held note.
    let confident = pr.confidence >= this.confThreshold;
    if (!confident && this.held >= 0 && pr.frequency > 0 && pr.confidence >= Math.max(0.35, this.confThreshold - 0.2)) {
      const mm = 69 + 12 * Math.log2(pr.frequency / 440) - (this.drift + P.tuningCents) / 100;
      confident = Math.abs(mm - this.held) < 1;
    }
    const voiced = gate.open && pr.frequency > 0 && confident;
    this.prevVoiced = voiced;
    if (!voiced) {
      this.meters.sungNote = -1;
      this.candidate = -1; this.candidateCount = 0; this.changeTime = 0;
      this.historyCount = 0; this.voicedTime = 0;
      if (this.held >= 0) {
        this.unvoicedTime += this.hopSeconds;
        // While the gate is open, a short loss of pitch must not end the note.
        const holdMs = gate.open ? Math.max(P.releaseMs, 50) : P.releaseMs;
        if (this.unvoicedTime * 1000 >= holdMs || (!gate.open && gate.levelDb < this.gateDb - 20))
          this.stopNotes(offset);
      }
      this.medianCount = 0; // do not mix pitches from before and after a gap
      this.longCount = 0;
      this.timeSinceArticulation = 0;
      return;
    }
    this.unvoicedTime = 0;

    const raw = 69 + 12 * Math.log2(pr.frequency / 440) - (this.drift + P.tuningCents) / 100;
    this.median[this.medianPos] = raw;
    this.medianPos = (this.medianPos + 1) % 3;
    this.medianCount = Math.min(this.medianCount + 1, 3);
    let m = raw;
    const md = this.median;
    if (this.medianCount === 3) {
      const a = md[0], b = md[1], c = md[2];
      m = Math.max(Math.min(a, b), Math.min(Math.max(a, b), c));
    } else if (this.medianCount === 2) m = 0.5 * (md[0] + md[1]);
    this.meters.sungNote = m;
    this.longHist[this.longPos] = m;
    this.longPos = (this.longPos + 1) & LONG_MASK;
    this.longCount = Math.min(this.longCount + 1, LONG_MASK + 1);
    this.voicedTime += this.hopSeconds;
    this.history[this.historyPos] = m;
    this.historyPos = (this.historyPos + 1) & 7;
    this.historyCount = Math.min(this.historyCount + 1, 8);

    const c = this.snap(m);

    if (this.held < 0) {
      if (c === this.candidate) this.candidateCount++; else { this.candidate = c; this.candidateCount = 1; }
      let sliding = false;
      if (P.attackSettleMs > 0 && this.voicedTime * 1000 < P.attackSettleMs) {
        const centred = Math.abs(m - c) * 100 <= P.settleCents;
        let moving = this.historyCount < 3;
        if (!moving) {
          let sx = 0, sy = 0, sxx = 0, sxy = 0, lo = 1e9, hi = -1e9;
          const hc = this.historyCount;
          for (let k = 0; k < hc; k++) {
            const x = k * this.hopSeconds;
            const y = this.history[(this.historyPos - hc + k) & 7];
            sx += x; sy += y; sxx += x * x; sxy += x * y;
            lo = Math.min(lo, y); hi = Math.max(hi, y);
          }
          const den = hc * sxx - sx * sx;
          const slope = den > 0 ? (hc * sxy - sx * sy) / den : 0;
          moving = Math.abs(slope) > P.slideRate && (hi - lo) > 0.08;
        }
        sliding = !centred || moving;
      }
      if (this.candidateCount >= P.stableHops && !sliding) {
        this.startNotes(c, this.velocityFromLevel(), offset);
        this.timeSinceOnset = 0;
        this.updateBend(raw, offset, true);
      }
      return;
    }

    let changed = false;
    if (c !== this.held) {
      const heldStillAllowed = this.scaleLock.allows(this.held) || P.snapStrength < 1;
      const margin = Math.abs(m - this.held) - Math.abs(m - c);
      let clearlyNew = !heldStillAllowed || margin > 2 * P.hysteresisCents / 100;
      // Slow drift inside a held note is intonation, not a new note. A real change is a
      // fast pitch move or a new attack. Far deviations always count.
      if (clearlyNew && heldStillAllowed && P.moveSt > 0 && Math.abs(m - this.held) < P.farSt
          && this.timeSinceArticulation * 1000 > P.moveWindowMs) {
        const back = Math.min(this.longCount - 1, Math.round(P.moveWindowMs / 1000 / this.hopSeconds));
        let lo = m, hi = m;
        for (let k = 1; k <= back; k++) {
          const v = this.longHist[(this.longPos - 1 - k) & LONG_MASK];
          lo = Math.min(lo, v); hi = Math.max(hi, v);
        }
        if (hi - lo < P.moveSt) clearlyNew = false;
      }
      if (clearlyNew) {
        // The new pitch must hold for the change time and must not move fast.
        // A glide between two notes passes other notes. They never hold long enough.
        if (c === this.candidate) this.changeTime += this.hopSeconds; else { this.candidate = c; this.changeTime = this.hopSeconds; }
        if (this.pitchSpeed() > P.glideSpeed) this.changeTime = 0;
        const jump = Math.abs(c - this.held);
        const needMs = P.changeMs * (jump >= 11 && jump <= 13 ? 1.6 : 1);
        if (this.changeTime * 1000 >= needMs && this.heldTime * 1000 >= P.minNoteMs) {
          this.changeNotes(c, this.velocityFromLevel(), offset);
          changed = true;
        }
      } else { this.candidate = this.held; this.changeTime = 0; }
    } else { this.candidate = this.held; this.changeTime = 0; }

    // Retrigger only on the held pitch. A pending note change replaces the held note.
    if (changed) this.onsetPending = 0;
    if (!changed && this.onsetPending > 0 && c === this.held && P.retrigger && this.timeSinceOnset > 0.08 && this.heldTime * 1000 >= P.minNoteMs) {
      this.onsetPending = 0;
      const n = this.held;
      this.stopNotes(offset);
      this.startNotes(n, this.velocityFromLevel(), offset);
      changed = true;
    }
    if (onset || this.onsetPending > 0) this.timeSinceOnset = 0;

    // Drift compensation: only steady pitch teaches the tuning (not glides or scoops).
    if (P.driftCompensation && !changed && this.heldTime > 0.08 && this.pitchSpeed() < P.driftMaxSpeed) {
      const err = m - Math.round(m);
      if (Math.abs(err) < 0.35) {
        const alpha = this.hopSeconds / Math.max(0.5, P.driftSeconds);
        this.drift = clamp(this.drift + err * 100 * alpha, -100, 100);
      }
    }
    this.meters.centsOff = (m - this.held) * 100;
    this.updateBend(raw, offset, changed);
  }

  // Pitch speed in semitones per second over the last 8 voiced hops.
  pitchSpeed() {
    if (this.historyCount < 8) return 0;
    const newest = this.history[(this.historyPos - 1) & 7];
    const oldest = this.history[this.historyPos & 7];
    return Math.abs(newest - oldest) / (7 * this.hopSeconds);
  }

  updateBend(sung, offset, force) {
    const P = this.params;
    if (!P.bendEnabled || this.held < 0) return;
    const target = clamp((sung - this.held) * P.bendAmount, -P.bendRange, P.bendRange);
    const a = 1 - Math.exp(-this.hopSeconds / Math.max(0.001, P.bendSmoothMs / 1000));
    this.bendSmoothed = force ? target : this.bendSmoothed + a * (target - this.bendSmoothed);
    const value = clamp(lround(8192 + this.bendSmoothed / P.bendRange * 8191), 0, 16383);
    this.hopsSinceBend++;
    if (force || (Math.abs(value - this.lastBendSent) >= 24 && this.hopsSinceBend >= 2)) {
      this.events.push({ type: 'bend', offset, channel: this.activeChannel, bend: value });
      this.lastBendSent = value;
      this.hopsSinceBend = 0;
    }
  }

  outputChordFor(note) {
    const P = this.params;
    const base = buildChord(note, P.chord, this.scaleLock, P.inversion, P.openVoicing);
    const shift = P.octave * 12 + P.transpose;
    return base.map((n) => n + shift).filter((n) => n >= 0 && n <= 127);
  }

  velocityFromLevel() {
    if (!this.params.dynamicVelocity) return this.params.fixedVelocity;
    const t = clamp((this.gate.levelDb - this.gateDb) / (-6 - this.gateDb), 0, 1);
    return clamp(lround(30 + t * 97), 1, 127);
  }

  startNotes(note, velocity, offset) {
    this.activeChannel = this.params.channel;
    if (this.params.bendEnabled) {
      this.events.push({ type: 'bend', offset, channel: this.activeChannel, bend: 8192 });
      this.lastBendSent = 8192; this.bendSmoothed = 0;
    }
    this.activeOut = this.outputChordFor(note);
    for (const n of this.activeOut)
      this.events.push({ type: 'on', offset, channel: this.activeChannel, note: n, velocity });
    this.held = note; this.heldTime = 0;
    this.candidate = note; this.candidateCount = 0; this.changeTime = 0;
    this.meters.heldNote = note;
  }

  changeNotes(note, velocity, offset) {
    if (!this.params.legato) { this.stopNotes(offset); this.startNotes(note, velocity, offset); return; }
    const old = this.activeOut, next = this.outputChordFor(note);
    for (const n of next) if (!old.includes(n))
      this.events.push({ type: 'on', offset, channel: this.activeChannel, note: n, velocity });
    for (const n of old) if (!next.includes(n))
      this.events.push({ type: 'off', offset, channel: this.activeChannel, note: n });
    this.activeOut = next;
    this.held = note; this.heldTime = 0;
    this.candidate = note; this.candidateCount = 0; this.changeTime = 0;
    this.meters.heldNote = note;
  }

  stopNotes(offset) {
    for (const n of this.activeOut)
      this.events.push({ type: 'off', offset, channel: this.activeChannel, note: n });
    this.activeOut = [];
    this.held = -1;
    this.candidate = -1; this.candidateCount = 0; this.changeTime = 0;
    this.unvoicedTime = 0;
    this.meters.heldNote = -1;
  }
}
