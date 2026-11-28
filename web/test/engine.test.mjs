// Node tests for the JS engine. Run: node web/test/engine.test.mjs
import { VoiceEngine, buildChord, ScaleLock } from '../engine.js';

let fails = 0, checks = 0;
const ok = (c, msg) => { checks++; if (!c) { fails++; console.log('FAIL:', msg); } };

const FS = 48000;
const midiHz = (m) => 440 * Math.pow(2, (m - 69) / 12);

// Voice-like signal: harmonic series with 1/n rolloff, optional cents offset and vibrato.
function voice(seconds, noteFn, { lead = 0.1, amp = 0.3, fs = FS } = {}) {
  const n = Math.round((seconds + lead) * fs);
  const out = new Float32Array(n);
  let ph = 0;
  for (let i = 0; i < n; i++) {
    const t = i / fs - lead;
    if (t < 0) continue;
    const m = noteFn(t);
    if (m == null) continue;
    ph += midiHz(m) / fs;
    const env = Math.min(1, t / 0.01);
    let s = 0;
    for (let h = 1; h <= 8; h++) s += Math.sin(2 * Math.PI * ph * h) / h;
    out[i] = amp * env * s * 0.6;
  }
  return out;
}

function run(sig, params = {}, fs = FS) {
  const e = new VoiceEngine();
  e.setParams(params); e.prepare(fs);
  const events = [];
  for (let i = 0; i < sig.length; i += 128) {
    const blk = sig.subarray(i, Math.min(i + 128, sig.length));
    for (const ev of e.process(blk, blk.length)) events.push({ ...ev, t: (i + ev.offset) / fs });
  }
  return { events, engine: e };
}
const ons = (ev) => ev.filter((e) => e.type === 'on');

// 1. Accuracy and latency E2..C6
for (let m = 40; m <= 84; m += 4) {
  const { events } = run(voice(0.5, () => m), { lowestHz: 70 });
  const on = ons(events);
  ok(on.length >= 1 && on[0].note === m, `note ${m}: got ${on[0] && on[0].note}`);
  if (on.length) {
    const lat = (on[0].t - 0.1) * 1000;
    const target = Math.max(1.75 * 1000 / midiHz(m) + 6, 8.5) + 3;
    ok(lat <= target, `latency note ${m}: ${lat.toFixed(1)} ms > ${target.toFixed(1)}`);
    if (m % 12 === 0) console.log(`  note ${m} latency ${lat.toFixed(1)} ms`);
  }
}

// 2. Flat and sharp singing snap to the intended note (C major, note 60 sung 35 cents flat / sharp)
for (const cents of [-35, 35, -20, 20]) {
  const { events } = run(voice(0.6, () => 60 + cents / 100), { scale: 1, key: 0 });
  const on = ons(events);
  ok(on.length === 1 && on[0].note === 60, `snap ${cents}c: ${JSON.stringify(on.map((e) => e.note))}`);
}

// 3. Scale lock: C# sung in C major moves to a scale note
{
  const { events } = run(voice(0.6, () => 61), { scale: 1, key: 0 });
  const n = ons(events)[0];
  ok(n && [60, 62].includes(n.note), 'scale lock C#');
}

// 4. Vibrato: no retrigger or extra notes
{
  const { events } = run(voice(1.0, (t) => 64 + 0.5 * Math.sin(2 * Math.PI * 5.5 * t)), { scale: 0 });
  const on = ons(events);
  ok(on.length === 1, `vibrato notes: ${on.length}`);
}

// 5. Drift compensation: slow slide of -30 cents over 10 s keeps notes right
{
  const { events, engine } = run(voice(10, (t) => 67 - 0.3 * (t / 10)), { scale: 1, key: 0, driftCompensation: true, driftSeconds: 3 });
  const bad = ons(events).filter((e) => e.note !== 67);
  ok(bad.length === 0, `drift: wrong notes ${bad.map((e) => e.note)}`);
  ok(engine.meters.driftCents < -5, `drift learned ${engine.meters.driftCents.toFixed(1)}`);
}

// 6. Silence and noise produce no events
{
  const sil = new Float32Array(FS);
  ok(run(sil).events.length === 0, 'silence');
  const noise = new Float32Array(FS);
  let s = 12345;
  for (let i = 0; i < noise.length; i++) { s = (s * 1664525 + 1013904223) >>> 0; noise[i] = ((s / 4294967296) - 0.5) * 0.02; }
  ok(ons(run(noise).events).length === 0, 'noise');
}

// 7. Note on/off balance for a melody
{
  const mel = [60, 62, 64, 65, 67];
  const sig = voice(2.5, (t) => (t % 0.5 < 0.4 ? mel[Math.floor(t / 0.5) % 5] : null));
  const { events } = run(sig, { scale: 1, key: 0 });
  const on = ons(events);
  const off = events.filter((e) => e.type === 'off');
  ok(on.length === 5, `melody notes ${on.map((e) => e.note)}`);
  ok(on.every((e, i) => e.note === mel[i]), 'melody order');
  ok(off.length === on.length, `balance on=${on.length} off=${off.length}`);
}

// 8. Chords stay in scale
{
  const s = new ScaleLock(); s.set(0, 1, 0);
  for (const mode of [1, 2, 3, 5, 6]) {
    for (const root of [60, 62, 64, 65, 67, 69, 71]) {
      const c = buildChord(root, mode, s, 0, false);
      if (mode !== 1) ok(c.every((n) => s.allows(n)), `chord mode ${mode} root ${root}: ${c}`);
    }
  }
  const t = buildChord(60, 2, s, 0, false);
  ok(JSON.stringify(t) === '[60,64,67]', `C triad ${t}`);
  const t2 = buildChord(62, 2, s, 0, false);
  ok(JSON.stringify(t2) === '[62,65,69]', `D triad ${t2}`);
}

// 9. Pitch bend follows a glide
{
  const { events } = run(voice(0.8, (t) => 60 + 0.4 * Math.min(1, t / 0.5)), { bendEnabled: true, scale: 0, bendRange: 2 });
  const bends = events.filter((e) => e.type === 'bend');
  ok(bends.length > 2 && Math.max(...bends.map((b) => b.bend)) > 8192 + 1500, 'bend follows glide');
}

// 10. Other sample rates
for (const fs of [44100, 96000]) {
  const { events } = run(voice(0.4, () => 64, { fs }), {}, fs);
  const on = ons(events);
  ok(on.length === 1 && on[0].note === 64, `rate ${fs}`);
}

console.log(`${checks} checks, ${fails} failed`);
process.exit(fails ? 1 : 0);
