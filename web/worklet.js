// AudioWorklet: voice -> MIDI engine plus a built-in test synth (sample-accurate).
import { VoiceEngine } from './engine.js';

const TWO_PI = 2 * Math.PI;
const midiHz = (n) => 440 * Math.pow(2, (n - 69) / 12);

class Voice {
  constructor() { this.active = false; }
  start(note, vel, ch) {
    this.active = true; this.released = false; this.note = note; this.ch = ch;
    this.amp = (vel / 127) ** 1.5; this.phase = 0; this.env = 0; this.lp = 0;
  }
}

// Demo singer: a scale with flat and sharp notes and vibrato. Replaces the microphone.
const DEMO_NOTES = [60, 62, 64, 65, 67, 69, 71, 72, 71, 67, 64, 60];
const DEMO_CENTS = [-28, 22, -12, 34, -20, 15, -35, 8, 30, -25, 18, -30];
class DemoSinger {
  constructor() { this.t = 0; this.ph = 0; this.vib = 0; }
  fill(buf, n) {
    for (let i = 0; i < n; i++) {
      const step = this.t / 0.6, idx = Math.floor(step) % DEMO_NOTES.length, local = (step % 1) * 0.6;
      this.t += 1 / sampleRate;
      if (local > 0.5) { buf[i] = 0; continue; }
      this.vib += TWO_PI * 5.5 / sampleRate;
      const m = DEMO_NOTES[idx] + (DEMO_CENTS[idx] + 25 * Math.sin(this.vib)) / 100;
      this.ph += midiHz(m) / sampleRate;
      const env = Math.min(1, local / 0.012) * Math.min(1, (0.5 - local) / 0.03);
      let x = 0;
      for (let h = 1; h <= 8; h++) x += Math.sin(TWO_PI * this.ph * h) / h;
      buf[i] = 0.18 * env * x;
    }
  }
}

class V2MProcessor extends AudioWorkletProcessor {
  constructor() {
    super();
    this.engine = new VoiceEngine();
    this.engine.prepare(sampleRate);
    this.mono = new Float32Array(128);
    this.voices = Array.from({ length: 16 }, () => new Voice());
    this.synth = { enabled: true, wave: 'saw', volume: 0.5, attack: 0.005, release: 0.15, cutoff: 3500, bendRange: 2 };
    this.passThrough = false;
    this.demo = null;
    this.running = true;
    this.bendSemis = 0;
    this.blocks = 0;
    this.lastLevel = 0;
    this.port.onmessage = (e) => this.onMessage(e.data);
  }

  onMessage(m) {
    if (m.type === 'params') this.engine.setParams(m.params);
    else if (m.type === 'synth') Object.assign(this.synth, m.synth);
    else if (m.type === 'pass') this.passThrough = !!m.value;
    else if (m.type === 'resetDrift') this.engine.requestDriftReset();
    else if (m.type === 'panic') this.panic();
    else if (m.type === 'demo') this.demo = m.value ? new DemoSinger() : null;
  }

  panic() {
    const ev = this.engine.allNotesOff(0);
    if (ev.length) this.port.postMessage({ type: 'midi', events: ev.map((x) => ({ ...x })) });
    this.engine.events.length = 0;
    for (const v of this.voices) if (v.active) v.released = true;
  }

  applyEvent(e) {
    if (e.type === 'on') {
      let v = this.voices.find((x) => !x.active);
      if (!v) v = this.voices.reduce((a, b) => (a.env < b.env ? a : b));
      v.start(e.note, e.velocity, e.channel);
    } else if (e.type === 'off') {
      for (const v of this.voices) if (v.active && !v.released && v.note === e.note) v.released = true;
    } else if (e.type === 'bend') {
      this.bendSemis = (e.bend - 8192) / 8191 * this.engine.params.bendRange;
    }
  }

  process(inputs, outputs) {
    const input = inputs[0], out = outputs[0];
    const n = out[0].length;
    const mono = this.mono;
    if (this.demo) this.demo.fill(mono, n);
    else if (input && input.length) {
      const a = input[0], b = input[1];
      for (let i = 0; i < n; i++) mono[i] = b ? 0.5 * (a[i] + b[i]) : a[i];
    } else mono.fill(0, 0, n);

    const events = this.engine.process(mono, n);
    if (events.length) this.port.postMessage({ type: 'midi', events: events.map((x) => ({ ...x })) });

    // Render the synth. Apply events at their sample offsets.
    const S = this.synth, L = out[0], R = out[1] || out[0];
    let ei = 0;
    const atk = 1 / Math.max(1, S.attack * sampleRate), rel = 1 / Math.max(1, S.release * sampleRate);
    const fc = 1 - Math.exp(-TWO_PI * Math.min(S.cutoff, 0.45 * sampleRate) / sampleRate);
    const bendFac = () => Math.pow(2, this.bendSemis / 12);
    for (let i = 0; i < n; i++) {
      while (ei < events.length && events[ei].offset <= i) this.applyEvent(events[ei++]);
      let s = 0;
      if (S.enabled) {
        const bf = bendFac();
        for (const v of this.voices) {
          if (!v.active) continue;
          if (v.released) { v.env -= rel; if (v.env <= 0) { v.active = false; continue; } }
          else if (v.env < 1) v.env = Math.min(1, v.env + atk);
          v.phase += midiHz(v.note) * bf / sampleRate;
          if (v.phase >= 1) v.phase -= Math.floor(v.phase);
          const p = v.phase;
          let w;
          switch (S.wave) {
            case 'sine': w = Math.sin(TWO_PI * p); break;
            case 'square': w = p < 0.5 ? 0.6 : -0.6; break;
            case 'triangle': w = 4 * Math.abs(p - 0.5) - 1; break;
            default: w = 2 * p - 1;
          }
          v.lp += fc * (w * v.env * v.amp - v.lp);
          s += v.lp;
        }
        s = Math.tanh(s * S.volume * 0.8);
      }
      if (this.passThrough) s += mono[i];
      L[i] = s; R[i] = s;
    }
    while (ei < events.length) this.applyEvent(events[ei++]);
    if (!S.enabled) for (const v of this.voices) v.active = false;

    if ((++this.blocks & 3) === 0) {
      const m = this.engine.meters;
      this.port.postMessage({ type: 'meters', sung: m.sungNote, held: m.heldNote, cents: m.centsOff, drift: m.driftCents,
        level: m.levelDb, conf: m.confidence, gate: this.engine.gateDb });
    }
    return true;
  }
}

registerProcessor('v2m-processor', V2MProcessor);
