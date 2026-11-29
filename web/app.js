import { DEFAULT_PARAMS, SCALE_NAMES, KEY_NAMES, CHORD_NAMES } from './engine.js';

const $ = (id) => document.getElementById(id);
const NOTE_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
const noteName = (n) => NOTE_NAMES[((n % 12) + 12) % 12] + (Math.floor(n / 12) - 1);

// ---------- settings ----------
const SYNTH_DEFAULT = { enabled: true, wave: 'saw', volume: 0.5, attack: 0.005, release: 0.15, cutoff: 3500 };
let params = { ...DEFAULT_PARAMS };
let synth = { ...SYNTH_DEFAULT };
let passThrough = false;
let midiOutId = '';
// Settings version. Raise it when the engine defaults change, so saved engine settings
// from an older version do not hide the new defaults. Sound and MIDI choices stay.
const SETTINGS_VERSION = 2;
try {
  const saved = JSON.parse(localStorage.getItem('v2m-web') || '{}');
  if (saved.version === SETTINGS_VERSION) Object.assign(params, saved.params || {});
  Object.assign(synth, saved.synth || {});
  passThrough = !!saved.pass; midiOutId = saved.midiOut || '';
} catch { /* ignore */ }
const save = () => {
  try { localStorage.setItem('v2m-web', JSON.stringify({ version: SETTINGS_VERSION, params, synth, pass: passThrough, midiOut: midiOutId })); } catch { /* ignore */ }
};

// ---------- control schema ----------
// kind: range | select | check
const GROUPS = [
  { name: 'Input', items: [
    { k: 'sensitivity', kind: 'range', label: 'Sensitivity', min: 0, max: 1, step: 0.01, fmt: (v) => Math.round(v * 100) + '%' },
    { k: 'inputGainDb', kind: 'range', label: 'Input gain', min: -12, max: 30, step: 0.5, fmt: (v) => v + ' dB' },
    { k: 'lowestHz', kind: 'range', label: 'Lowest pitch', min: 50, max: 400, step: 1, fmt: (v) => v + ' Hz' },
    { k: 'highestHz', kind: 'range', label: 'Highest pitch', min: 300, max: 2000, step: 10, fmt: (v) => v + ' Hz' },
    { k: 'advanced', kind: 'check', label: 'Advanced gate' },
    { k: 'gateDb', kind: 'range', label: 'Gate', min: -80, max: -20, step: 1, fmt: (v) => v + ' dB', when: 'advanced' },
    { k: 'confidence', kind: 'range', label: 'Confidence', min: 0.4, max: 0.95, step: 0.01, fmt: (v) => Math.round(v * 100) + '%', when: 'advanced' },
    { k: 'minNoteMs', kind: 'range', label: 'Min length', min: 0, max: 300, step: 5, fmt: (v) => v + ' ms' },
    { k: 'releaseMs', kind: 'range', label: 'Release hold', min: 0, max: 200, step: 5, fmt: (v) => v + ' ms' },
  ] },
  { name: 'Notes & Scale', items: [
    { k: 'key', kind: 'select', label: 'Key', options: KEY_NAMES },
    { k: 'scale', kind: 'select', label: 'Scale', options: SCALE_NAMES },
    { kind: 'custom' },
    { k: 'snapStrength', kind: 'range', label: 'Snap strength', min: 0, max: 1, step: 0.01, fmt: (v) => Math.round(v * 100) + '%' },
    { k: 'hysteresisCents', kind: 'range', label: 'Note hold', min: 0, max: 50, step: 1, fmt: (v) => v + ' c' },
    { k: 'attackSettleMs', kind: 'range', label: 'Attack settle', min: 0, max: 150, step: 5, fmt: (v) => v + ' ms' },
    { k: 'changeMs', kind: 'range', label: 'Note change time', min: 0, max: 120, step: 1, fmt: (v) => v + ' ms' },
    { k: 'stableHops', kind: 'range', label: 'Start stability', min: 1, max: 8, step: 1, fmt: (v) => v + ' hops' },
  ] },
  { name: 'Drift & Pitch Bend', items: [
    { k: 'driftCompensation', kind: 'check', label: 'Drift compensation' },
    { k: 'driftSeconds', kind: 'range', label: 'Drift speed', min: 2, max: 20, step: 0.5, fmt: (v) => v + ' s' },
    { kind: 'button', label: 'Reset drift', action: () => send({ type: 'resetDrift' }) },
    { k: 'bendEnabled', kind: 'check', label: 'Pitch bend output' },
    { k: 'bendRange', kind: 'range', label: 'Bend range', min: 1, max: 12, step: 1, fmt: (v) => '±' + v + ' st' },
    { k: 'bendAmount', kind: 'range', label: 'Bend amount', min: 0, max: 1, step: 0.01, fmt: (v) => Math.round(v * 100) + '%' },
    { k: 'bendSmoothMs', kind: 'range', label: 'Smoothing', min: 1, max: 100, step: 1, fmt: (v) => v + ' ms' },
  ] },
  { name: 'Output', items: [
    { k: 'chord', kind: 'select', label: 'Chord', options: CHORD_NAMES },
    { k: 'inversion', kind: 'range', label: 'Inversion', min: 0, max: 3, step: 1, fmt: (v) => v },
    { k: 'openVoicing', kind: 'check', label: 'Open voicing' },
    { k: 'octave', kind: 'range', label: 'Octave', min: -3, max: 3, step: 1, fmt: (v) => (v > 0 ? '+' : '') + v },
    { k: 'transpose', kind: 'range', label: 'Transpose', min: -12, max: 12, step: 1, fmt: (v) => (v > 0 ? '+' : '') + v },
    { k: 'channel', kind: 'range', label: 'MIDI channel', min: 1, max: 16, step: 1, fmt: (v) => v },
    { k: 'dynamicVelocity', kind: 'check', label: 'Dynamic velocity' },
    { k: 'fixedVelocity', kind: 'range', label: 'Fixed velocity', min: 1, max: 127, step: 1, fmt: (v) => v, when: '!dynamicVelocity' },
    { k: 'legato', kind: 'check', label: 'Legato' },
    { k: 'retrigger', kind: 'check', label: 'Retrigger on attack' },
  ] },
  { name: 'Test synth & MIDI out', items: [
    { s: 'enabled', kind: 'check', label: 'Built-in synth' },
    { s: 'wave', kind: 'select', label: 'Waveform', options: ['saw', 'square', 'triangle', 'sine'], values: true },
    { s: 'volume', kind: 'range', label: 'Volume', min: 0, max: 1, step: 0.01, fmt: (v) => Math.round(v * 100) + '%' },
    { s: 'release', kind: 'range', label: 'Release', min: 0.02, max: 1.5, step: 0.01, fmt: (v) => v + ' s' },
    { s: 'cutoff', kind: 'range', label: 'Brightness', min: 300, max: 12000, step: 50, fmt: (v) => v + ' Hz' },
    { kind: 'pass', label: 'Pass voice to output' },
    { kind: 'midiout' },
  ] },
];

// ---------- audio / worklet ----------
let ctx = null, node = null, stream = null, demoOn = false;
const send = (m) => { if (node) node.port.postMessage(m); };
const sendParams = () => send({ type: 'params', params });
const sendSynth = () => send({ type: 'synth', synth: { ...synth, bendRange: params.bendRange } });

// ---------- build controls ----------
const panel = $('panel');
const refreshers = [];
function refreshVisibility() { for (const f of refreshers) f(); }

function addRow(parent, label, control, outEl, cls = '') {
  const row = document.createElement('div');
  row.className = 'row ' + cls;
  const lab = document.createElement('label'); lab.textContent = label;
  row.append(lab, control);
  if (outEl) row.append(outEl);
  parent.append(row);
  return row;
}

for (const g of GROUPS) {
  const fs = document.createElement('fieldset');
  const lg = document.createElement('legend'); lg.textContent = g.name; fs.append(lg);
  for (const it of g.items) {
    const store = it.s ? synth : params;
    const key = it.s || it.k;
    const onChange = () => { save(); if (it.s) sendSynth(); else sendParams(); refreshVisibility(); };
    if (it.kind === 'range') {
      const inp = document.createElement('input'); inp.type = 'range';
      inp.min = it.min; inp.max = it.max; inp.step = it.step; inp.value = store[key];
      const out = document.createElement('output'); out.textContent = it.fmt(+inp.value);
      inp.addEventListener('input', () => { store[key] = +inp.value; out.textContent = it.fmt(+inp.value); onChange(); });
      const row = addRow(fs, it.label, inp, out);
      if (it.when) refreshers.push(() => { row.hidden = it.when.startsWith('!') ? !!params[it.when.slice(1)] : !params[it.when]; });
    } else if (it.kind === 'select') {
      const sel = document.createElement('select');
      it.options.forEach((o, i) => { const op = document.createElement('option'); op.value = it.values ? o : i; op.textContent = o; sel.append(op); });
      sel.value = store[key];
      sel.addEventListener('change', () => { store[key] = it.values ? sel.value : +sel.value; onChange(); });
      addRow(fs, it.label, sel, null, 'wide');
    } else if (it.kind === 'check') {
      const cb = document.createElement('input'); cb.type = 'checkbox'; cb.checked = !!store[key];
      cb.addEventListener('change', () => { store[key] = cb.checked; onChange(); });
      const row = addRow(fs, it.label, cb, null, 'toggle');
      row.firstChild.style.order = 0;
    } else if (it.kind === 'button') {
      const b = document.createElement('button'); b.textContent = it.label; b.addEventListener('click', it.action); fs.append(b);
    } else if (it.kind === 'custom') {
      const wrap = document.createElement('div'); wrap.className = 'notes';
      const btns = NOTE_NAMES.map((n, i) => {
        const b = document.createElement('button'); b.textContent = n;
        b.addEventListener('click', () => {
          params.customMask ^= (1 << i);
          if ((params.customMask & 0xfff) === 0) params.customMask = 1 << i;
          paintCustom(); onChange();
        });
        wrap.append(b); return b;
      });
      const paintCustom = () => btns.forEach((b, i) => b.classList.toggle('on', !!(params.customMask & (1 << i))));
      paintCustom();
      refreshers.push(() => { wrap.hidden = params.scale !== 13; });
      fs.append(wrap);
    } else if (it.kind === 'pass') {
      const cb = document.createElement('input'); cb.type = 'checkbox'; cb.checked = passThrough;
      cb.addEventListener('change', () => { passThrough = cb.checked; save(); send({ type: 'pass', value: passThrough }); });
      addRow(fs, it.label, cb, null, 'toggle');
    } else if (it.kind === 'midiout') {
      const sel = document.createElement('select'); sel.id = 'midiSel';
      sel.innerHTML = '<option value="">MIDI out: none (click to enable)</option>';
      sel.addEventListener('focus', () => initMidi());
      sel.addEventListener('mousedown', () => initMidi());
      sel.addEventListener('change', () => { midiOutId = sel.value; save(); });
      addRow(fs, 'MIDI out', sel, null, 'wide');
    }
  }
  panel.append(fs);
}
refreshVisibility();

// ---------- Web MIDI ----------
let midiAccess = null;
async function initMidi(quiet = false) {
  if (midiAccess || !navigator.requestMIDIAccess) {
    if (!navigator.requestMIDIAccess && !quiet) notify('This browser has no Web MIDI. Use Chrome or Edge on a computer for MIDI output. The built-in synth still works.');
    return;
  }
  try {
    midiAccess = await navigator.requestMIDIAccess({ sysex: false });
    midiAccess.onstatechange = fillMidiList;
    fillMidiList();
  } catch (e) { if (!quiet) notify('MIDI access was refused: ' + e.message, true); }
}
function fillMidiList() {
  const sel = $('midiSel'); if (!sel || !midiAccess) return;
  const outs = [...midiAccess.outputs.values()];
  sel.innerHTML = '<option value="">MIDI out: none</option>' + outs.map((o) => `<option value="${o.id}">${o.name}</option>`).join('');
  if (outs.some((o) => o.id === midiOutId)) sel.value = midiOutId; else midiOutId = '';
}
function sendMidi(bytes) {
  if (!midiAccess || !midiOutId) return;
  const out = midiAccess.outputs.get(midiOutId);
  if (out) out.send(bytes);
}

// ---------- message handling ----------
const roll = { notes: [], trace: [] }; // held note blocks and sung trace
const meters = { sung: -1, held: -1, cents: 0, drift: 0, level: -120, conf: 0, gate: -50 };
const logLines = [];
const now = () => performance.now() / 1000;

function onMidi(events) {
  const t = now();
  for (const e of events) {
    const ch = (e.channel - 1) & 15;
    if (e.type === 'on') {
      sendMidi([0x90 | ch, e.note, e.velocity]);
      roll.notes.push({ note: e.note, t0: t, t1: null, ch: e.channel });
      logLines.push(`on ${noteName(e.note)} v${e.velocity}`);
    } else if (e.type === 'off') {
      sendMidi([0x80 | ch, e.note, 0]);
      for (const n of roll.notes) if (n.t1 === null && n.note === e.note) n.t1 = t;
      logLines.push(`off ${noteName(e.note)}`);
    } else if (e.type === 'bend') {
      sendMidi([0xe0 | ch, e.bend & 127, (e.bend >> 7) & 127]);
    }
  }
  while (logLines.length > 4) logLines.shift();
  $('midiLog').textContent = logLines.join(' | ');
}

function onMessage(ev) {
  const m = ev.data;
  if (m.type === 'midi') onMidi(m.events);
  else if (m.type === 'meters') {
    Object.assign(meters, m);
    if (m.sung >= 0) roll.trace.push({ t: now(), v: m.sung });
  }
}

// ---------- start / stop ----------
function notify(text, isError = false) {
  const n = $('notice'); n.hidden = !text; n.textContent = text || '';
  n.classList.toggle('error', isError);
}

async function ensureAudio() {
  if (ctx) { if (ctx.state === 'suspended') await ctx.resume(); return; }
  ctx = new AudioContext({ latencyHint: 0 });
  await ctx.audioWorklet.addModule('worklet.js');
  node = new AudioWorkletNode(ctx, 'v2m-processor', { numberOfInputs: 1, numberOfOutputs: 1, outputChannelCount: [2] });
  node.port.onmessage = onMessage;
  node.connect(ctx.destination);
  sendParams(); sendSynth(); send({ type: 'pass', value: passThrough });
  const lat = (ctx.baseLatency || 0) + (ctx.outputLatency || 0);
  $('latencyText').textContent = `audio latency (output): ${(lat * 1000).toFixed(1)} ms | sample rate ${ctx.sampleRate} Hz`;
  initMidi(true).catch(() => {});
}

let micSource = null;
async function startMic() {
  try {
    await ensureAudio();
    if (!stream) {
      stream = await navigator.mediaDevices.getUserMedia({
        audio: { echoCancellation: false, noiseSuppression: false, autoGainControl: false, channelCount: 1, latency: 0 },
      });
      micSource = ctx.createMediaStreamSource(stream);
      micSource.connect(node);
      const s = stream.getAudioTracks()[0].getSettings();
      const inLat = s.latency != null ? ` | input latency ${(s.latency * 1000).toFixed(1)} ms` : '';
      $('latencyText').textContent += inLat;
    }
    $('start').textContent = 'Microphone on';
    $('start').classList.remove('primary');
    notify('');
  } catch (e) {
    notify(`Cannot use the microphone: ${e.message}. Allow microphone access for this page. The page must use https.`, true);
  }
}

$('start').addEventListener('click', startMic);
$('demo').addEventListener('click', async () => {
  await ensureAudio();
  demoOn = !demoOn;
  send({ type: 'demo', value: demoOn });
  $('demo').classList.toggle('on', demoOn);
  $('demo').textContent = demoOn ? 'Stop demo' : 'Demo voice';
  if (!demoOn) send({ type: 'panic' });
});
$('panic').addEventListener('click', () => {
  send({ type: 'panic' });
  if (midiAccess && midiOutId) for (let c = 0; c < 16; c++) sendMidi([0xb0 | c, 123, 0]);
});

// ---------- drawing ----------
const cents = $('centsBar').getContext('2d');
const level = $('levelBar').getContext('2d');
const rollC = $('roll'), rctx = rollC.getContext('2d');
const css = (n) => getComputedStyle(document.documentElement).getPropertyValue(n).trim();

function fitCanvas(c) {
  const r = c.getBoundingClientRect(), d = window.devicePixelRatio || 1;
  const w = Math.max(1, Math.round(r.width * d)), h = Math.max(1, Math.round(r.height * d));
  if (c.width !== w || c.height !== h) { c.width = w; c.height = h; }
  return d;
}

function drawCents() {
  const c = $('centsBar'); fitCanvas(c);
  const W = c.width, H = c.height, ctx2 = cents;
  ctx2.clearRect(0, 0, W, H);
  ctx2.fillStyle = '#0f1117'; ctx2.fillRect(0, 0, W, H);
  ctx2.strokeStyle = '#2f3442'; ctx2.lineWidth = 1;
  for (let i = -50; i <= 50; i += 10) {
    const x = W / 2 + (i / 50) * (W / 2 - 6);
    ctx2.beginPath(); ctx2.moveTo(x, i % 50 === 0 || i === 0 ? 4 : H * 0.3); ctx2.lineTo(x, H - 4); ctx2.stroke();
  }
  if (meters.held >= 0 && meters.sung >= 0) {
    const cc = Math.max(-50, Math.min(50, meters.cents));
    const x = W / 2 + (cc / 50) * (W / 2 - 6);
    ctx2.fillStyle = Math.abs(cc) < 10 ? css('--accent') : Math.abs(cc) < 30 ? css('--accent2') : css('--bad');
    ctx2.fillRect(x - 3, 2, 6, H - 4);
  } else if (meters.sung >= 0) {
    const f = meters.sung - Math.round(meters.sung);
    const x = W / 2 + (f * 100 / 50) * (W / 2 - 6);
    ctx2.fillStyle = '#6a7186'; ctx2.fillRect(x - 3, 2, 6, H - 4);
  }
}

function drawLevel() {
  const c = $('levelBar'); fitCanvas(c);
  const W = c.width, H = c.height;
  level.fillStyle = '#0f1117'; level.fillRect(0, 0, W, H);
  const y = (db) => H - Math.max(0, Math.min(1, (db + 80) / 80)) * H;
  const yl = y(meters.level);
  level.fillStyle = meters.level > meters.gate ? css('--accent') : '#4a5064';
  level.fillRect(0, yl, W, H - yl);
  level.fillStyle = css('--accent2'); level.fillRect(0, y(meters.gate) - 1, W, 2);
}

let rollLo = 48, rollHi = 76;
function drawRoll() {
  const d = fitCanvas(rollC), W = rollC.width, H = rollC.height, T = 6; // seconds shown
  const t = now();
  // prune
  while (roll.trace.length && roll.trace[0].t < t - T) roll.trace.shift();
  while (roll.notes.length && (roll.notes[0].t1 !== null ? roll.notes[0].t1 : t) < t - T) roll.notes.shift();
  // auto range
  let lo = 1e9, hi = -1e9;
  for (const n of roll.notes) { lo = Math.min(lo, n.note); hi = Math.max(hi, n.note); }
  for (const p of roll.trace) { lo = Math.min(lo, p.v); hi = Math.max(hi, p.v); }
  if (lo < 1e9) { const tl = Math.floor(lo) - 3, th = Math.ceil(hi) + 3; rollLo += (Math.min(tl, th - 24) - rollLo) * 0.1; rollHi += (Math.max(th, tl + 24) - rollHi) * 0.1; }
  const span = rollHi - rollLo, ny = (v) => H - ((v - rollLo) / span) * H, nx = (tt) => W - ((t - tt) / T) * W;
  rctx.fillStyle = '#0f1117'; rctx.fillRect(0, 0, W, H);
  const rowH = H / span;
  for (let n = Math.floor(rollLo); n <= Math.ceil(rollHi); n++) {
    const pc = ((n % 12) + 12) % 12;
    const black = [1, 3, 6, 8, 10].includes(pc);
    const yy = ny(n + 0.5);
    rctx.fillStyle = black ? '#141720' : '#171a23'; rctx.fillRect(0, yy, W, rowH);
    if (pc === 0) { rctx.fillStyle = '#6a7186'; rctx.font = `${11 * d}px system-ui`; rctx.fillText('C' + (Math.floor(n / 12) - 1), 4 * d, yy + rowH - 3 * d); }
    if (params.scale !== 0) {
      const mask = scaleMaskAbs();
      if (mask & (1 << pc)) { rctx.fillStyle = 'rgba(79,209,165,0.07)'; rctx.fillRect(0, yy, W, rowH); }
    }
  }
  // notes: show the held note before octave/transpose shift
  const shift = params.octave * 12 + params.transpose;
  for (const n of roll.notes) {
    const x0 = nx(n.t0), x1 = nx(n.t1 === null ? t : n.t1);
    const v = n.note - shift;
    rctx.fillStyle = css('--accent'); rctx.globalAlpha = 0.85;
    rctx.fillRect(x0, ny(v + 0.5) + 1, Math.max(2, x1 - x0), Math.max(2, rowH - 2));
    rctx.globalAlpha = 1;
  }
  rctx.fillStyle = css('--accent2');
  for (const p of roll.trace) rctx.fillRect(nx(p.t) - d, ny(p.v + 0.5) + rowH / 2 - d, 2 * d, 2 * d);
}

// absolute pitch-class mask for the roll highlight (mirrors the engine)
function scaleMaskAbs() {
  const IV = [null, [0, 2, 4, 5, 7, 9, 11], [0, 2, 3, 5, 7, 8, 10], [0, 2, 3, 5, 7, 8, 11], [0, 2, 3, 5, 7, 9, 11], [0, 2, 3, 5, 7, 9, 10],
    [0, 1, 3, 5, 7, 8, 10], [0, 2, 4, 6, 7, 9, 11], [0, 2, 4, 5, 7, 9, 10], [0, 1, 3, 5, 6, 8, 10], [0, 2, 4, 7, 9], [0, 3, 5, 7, 10], [0, 3, 5, 6, 7, 10]];
  if (params.scale === 13) return params.customMask & 0xfff;
  const iv = IV[params.scale]; if (!iv) return 0xfff;
  let m = 0; for (const i of iv) m |= 1 << ((i + params.key) % 12);
  return m;
}

function frame() {
  const nn = $('noteName');
  if (meters.held >= 0) nn.textContent = noteName(meters.held + params.octave * 12 + params.transpose);
  else if (meters.sung >= 0) nn.textContent = noteName(Math.round(meters.sung));
  else nn.textContent = '--';
  nn.style.opacity = meters.held >= 0 ? 1 : 0.45;
  $('centsText').textContent = meters.held >= 0 ? `${meters.cents >= 0 ? '+' : ''}${meters.cents.toFixed(0)} cents` : '';
  $('driftText').textContent = `drift ${meters.drift.toFixed(0)} c`;
  $('confText').textContent = `conf ${Math.round(meters.conf * 100)}%`;
  drawCents(); drawLevel(); drawRoll();
  requestAnimationFrame(frame);
}
requestAnimationFrame(frame);

if (!window.isSecureContext) notify('This page needs https (or localhost) for microphone access.', true);
else if (!window.AudioWorklet) notify('This browser has no AudioWorklet. Use a current Chrome, Edge, Firefox or Safari.', true);
