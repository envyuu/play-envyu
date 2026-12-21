'use strict';
/* Drum synth demo: four tracks, 16 steps. The sounds are rendered by the mod's own synth code (ds.wasm) from the presets of the free kit. */
const DSLAB = (() => {
  const KIT = { 'DS Kick': ['DS Kick', 'DS Kick 2', 'DS Sub Boom', 'DS Zap Kick'], 'DS Snare': ['DS Snare', 'DS Snare 2', 'DS Clap', 'DS Noise Snare'], 'DS HiHat': ['DS Hat', 'DS Metal Tick'],
    'DS Perc': ['DS Tom', 'DS Cowbell', 'DS Ring Bell', 'DS Laser Tom'], 'DS Free': ['DS Free', 'DS Glitch'] };
  const FOLDER = {}; for (const f in KIT) KIT[f].forEach(n => { FOLDER[n] = f; });
  const MODEL = ['DS Kick', 'DS Kick 2', 'DS Snare', 'DS Snare 2', 'DS HiHat', 'DS Clap', 'DS Tom', 'DS Cowbell', 'DS Free'];
  const TIP = {
    Pitch: 'Tunes the drum in semitones. On the Play, each step can also play its own note.',
    Tone: 'From dull to bright.', Decay: 'How long the drum rings: a tight tick at the left, a long tail at the right.',
    Click: 'The knock at the very start. More click cuts through a busy mix.', Punch: 'How hard the pitch drops at the start. This gives a kick its body.',
    Accent: 'How hard the drum is hit. It changes the character, not only the level.', Sweep: 'The pitch falls into the note. A little adds weight, a lot sounds like a laser.',
    'Sweep T': 'How long the pitch takes to fall.', Dirt: 'Roughness from noise in the pitch.', 'FM Amt': 'How far the kick’s pitch is thrown up at the hit.', 'FM Decay': 'How quickly that pitch jump settles.',
    FM: 'Frequency modulation: from a round skin to a metallic ring.', Snappy: 'The snares under the drum: from a bare tom to pure noise.', 'N Decay': 'Length of the noise only, separate from the drum body.',
    Noise: 'Blends from metallic tones to noise.', Metal: 'The metallic character: how the partials are tuned and mixed.', Spread: 'Time between the single claps. Wider sounds like more people.', Bursts: 'How many claps come before the big one.', Tail: 'Length of the room after the clap.',
    Ratio: 'Interval between the two tones of the bell.', Attack: 'How sharply the sound starts.', Wave: 'The basic waveform of the oscillator.', Mod: 'What the second oscillator does to the first.', 'Mod Rate': 'Speed of the second oscillator.', Ring: 'Multiplies both oscillators: clangy, bell-like tones.',
    Filter: 'Type of the filter that shapes the noise.', Cutoff: 'Where that filter sits.', Reso: 'Emphasis at the cutoff.', Mix: 'Balance between oscillator and noise.',
  };
  /* preset of a kit file: the first 51 samples of the WAV */
  const heads = {};
  function head(name) {
    return heads[name] || (heads[name] = (async () => {
      const r = await fetch(encodeURI(`kit/0_envyu DS/${FOLDER[name]}/${name}.wav`), { headers: { Range: 'bytes=0-255' } });
      if (!r.ok) throw new Error(`${name}: ${r.status}`);
      return new Int16Array((await r.arrayBuffer()).slice(44, 44 + 102));
    })());
  }
  const mem = (w, p, n) => new Uint8Array(w.memory.buffer, p, n);
  const str = (w, p) => { const b = new Uint8Array(w.memory.buffer, p, 32); let s = ''; for (let i = 0; i < 32 && b[i]; i++) s += String.fromCharCode(b[i]); return s; };
  function render(w, seed = 4242) { const n = w.render(seed), o = new Int16Array(w.memory.buffer, w.out(), n); const f = new Float32Array(Math.max(1, n - 51)); for (let i = 51; i < n; i++) f[i - 51] = o[i] / 32768; return f; }
  /* preset → samples, for the other demos */
  async function sound(name) { const w = await LAB.ds(), h = await head(name), P = mem(w, w.par(), w.par_size()), keep = P.slice(); new Int16Array(w.memory.buffer, w.hdr(), 51).set(h); w.load(); const f = render(w); mem(w, w.par(), w.par_size()).set(keep); return f; }

  const host = $('dsLab'); if (!host) return { sound };
  const S = LAB.screen('dsCanvas'), wave = $('dsWave'), wg = wave.getContext('2d');
  const T = [
    { n: 'Kick', snd: 'DS Kick', on: [0, 6, 10] }, { n: 'Snare', snd: 'DS Snare', on: [4, 12] },
    { n: 'Hat', snd: 'DS Hat', on: [0, 2, 4, 6, 8, 10, 12, 14, 15] }, { n: 'Perc', snd: 'DS Ring Bell', on: [3, 11] },
  ].map(t => ({ ...t, on: new Set(t.on), par: null, f: null, buf: null, undo: null, dirty: false }));
  let W = null, cur = 0, shown = -1, B = null, spec = [], step = -1, lit = [], shiftUntil = 0;
  const tk = () => T[cur];

  const put = t => mem(W, W.par(), W.par_size()).set(t.par), grab = t => { t.par = mem(W, W.par(), W.par_size()).slice(); };
  function redo(t) { put(t); t.f = render(W); t.buf = null; if (t === tk()) drawWave(); else put(tk()); }
  function buffer(t) { if (!t.buf) { t.buf = ctx.createBuffer(1, t.f.length, 44100); t.buf.copyToChannel(t.f, 0); } return t.buf; }
  function hit(t, when, nodes) {
    if (!t.f) return;
    const c = audio(), s = c.createBufferSource(), g = c.createGain(); s.buffer = buffer(t); g.gain.value = t.n === 'Hat' ? .8 : 1.5;
    if (t.voice && when != null) { t.voice.g.gain.setTargetAtTime(0, when, .003); }
    s.connect(g); g.connect(master); s.start(when ?? c.currentTime + .005); t.voice = { s, g }; if (nodes) nodes.push(s);
  }
  let shotAt = 0, shot = 0;
  function preview() {                              /* like on the device: every turn is heard */
    if (seq.on || (navigator.userActivation && !navigator.userActivation.hasBeenActive)) return;
    clearTimeout(shot); const now = performance.now(), wait = Math.max(0, 110 - (now - shotAt));
    shot = setTimeout(() => { shotAt = performance.now(); if (tk().voice) try { tk().voice.s.stop(); } catch (_) {} hit(tk()); }, wait);
  }
  let queued = false;
  function changed() { if (queued) return; queued = true; requestAnimationFrame(() => { queued = false; redo(tk()); preview(); }); }

  async function load(t, name) {
    const h = await head(name); t.snd = name; new Int16Array(W.memory.buffer, W.hdr(), 51).set(h); W.load(); grab(t); t.undo = null; t.dirty = false; t.f = render(W); t.buf = null;
  }
  function select(i) {
    cur = i; put(tk()); shown = W.get_model();
    spec = [];
    for (let s = 0; s < 15; s++) {
      const k = W.slot(s); if (k < 0) { spec.push(null); continue; }
      const name = str(W, W.name(k));
      spec.push({ k, name, max: 100, get: () => Math.round(W.get(k) / 2.55), set: v => { W.set(k, Math.round(v * 2.55)); grab(tk()); tk().dirty = true; changed(); }, text: () => str(W, W.text(k)), tip: TIP[name] || '' });
    }
    B = LAB.bank($('dsKnobs'), $('dsTip'), spec); B.show(spec.findIndex(p => p && p.name === 'Decay'));
    $('dsSound').value = tk().snd; $('dsUndo').disabled = !tk().undo;
    document.querySelectorAll('#dsTracks button').forEach((b, k) => b.setAttribute('aria-pressed', String(k === cur)));
    drawWave();
  }
  function draw(t) {
    S.clear(); if (!W || shown < 0) { S.text('…', 160, 125, '#8f8f8f', 16, 'center'); return; }
    const sh = t < shiftUntil;
    if (sh) [['Save new', 27], ['Mutate', 125]].forEach(([w, y]) => { S.g.fillStyle = '#fff'; S.g.beginPath(); S.g.roundRect(1, y, 20, 90, 4); S.g.fill(); S.g.save(); S.g.translate(7, y + 45); S.g.rotate(Math.PI / 2); S.text(w, 0, 0, '#000', 13, 'center', 700); S.g.restore(); });
    spec.forEach((p, i) => { if (p) S.field(i % 5, 39 + 50 * Math.floor(i / 5), p.name, p.text(), W.get(p.k) / 255, { focus: i === B.focus && !sh, col: '#3d5a85', hot: '#ffd400' }); });
    if (tk().dirty && !sh) { S.dot(16, 209, 4.5, '#5c4c00'); S.dot(16, 209, 2.8, '#ffd400'); }
    S.text(`${MODEL[shown]} - ${tk().snd}`, 27, 214, '#5c5c5c', 13, 'left', 400, 175);
    if (!sh) S.text('SHIFT', 258, 214, '#5c5c5c', 13, 'right');
    S.text('VIEW', 312, 214, '#00cc66', 13, 'right');
  }
  function drawWave() {
    const f = tk().f; if (!f) return; const w = wave.width, h = wave.height, c = getComputedStyle(wave).color, n = Math.max(f.length, 11025); wg.clearRect(0, 0, w, h); wg.fillStyle = c;
    for (let x = 0; x < w; x++) { let lo = 0, hi = 0; for (let i = Math.floor(x / w * n), e = Math.min(f.length, Math.floor((x + 1) / w * n)); i < e; i++) { if (f[i] < lo) lo = f[i]; if (f[i] > hi) hi = f[i]; } wg.fillRect(x, h / 2 - hi * h / 2, 1, Math.max(1.5, (hi - lo) * h / 2)); }
    $('dsLen').textContent = `${(f.length / 44100).toFixed(2)} s`;
  }

  /* ---------- steps ---------- */
  const grid = $('dsSteps'), cells = [];
  T.forEach((t, r) => {
    const row = el('div', { className: 'dsrow' }); row.setAttribute('role', 'group'); row.setAttribute('aria-label', `${t.n} steps`); row.append(el('span', { textContent: t.n }));
    for (let i = 0; i < 16; i++) { const b = el('button', { type: 'button', className: 'dsstep' + (i % 4 ? '' : ' beat') }); b.onclick = () => { t.on.has(i) ? t.on.delete(i) : t.on.add(i); paint(); }; b.setAttribute('aria-label', `${t.n}, step ${i + 1}`); row.append(b); cells.push([b, r, i]); }
    grid.append(row);
    const tb = el('button', { type: 'button', textContent: t.n }); tb.onclick = () => { if (!W) return; select(r); preview(); }; $('dsTracks').append(tb);
  });
  function paint() { cells.forEach(([b, r, i]) => { const on = T[r].on.has(i); b.classList.toggle('on', on); b.setAttribute('aria-pressed', String(on)); b.classList.toggle('now', i === step); b.classList.toggle('lit', on && i === step); b.classList.toggle('mine', r === cur); }); }

  const S16 = .125, seq = LAB.play($('dsPlay'), (t0, nodes) => {
    let k = 0; lit = [];
    const end = LAB.ahead(until => { while (t0 + k * S16 < until) { const t = t0 + k * S16; T.forEach(x => { if (x.on.has(k % 16)) hit(x, t, nodes); }); lit.push([t, k % 16]); k++; } if (nodes.length > 200) nodes.splice(0, 120); });
    return () => { end(); step = -1; paint(); T.forEach(t => { t.voice = null; }); };
  });

  $('dsMutate').onclick = () => { if (!W) return; const t = tk(); t.undo = t.par.slice(); W.mutate(1 + Math.floor(Math.random() * 2 ** 31)); grab(t); t.dirty = true; $('dsUndo').disabled = false; shiftUntil = performance.now() / 1000 + .7; B.update(); redo(t); preview(); };
  $('dsUndo').onclick = () => { const t = tk(); if (!t.undo) return; t.par = t.undo; t.undo = null; $('dsUndo').disabled = true; redo(t); B.update(); preview(); };
  const sel = $('dsSound');
  for (const f in KIT) { const o = el('optgroup', { label: f }); KIT[f].forEach(n => o.append(el('option', { value: n, textContent: n }))); sel.append(o); }
  sel.onchange = async () => { try { const i = cur; await load(T[i], sel.value); select(i); preview(); } catch (e) { fail(e); } };
  function fail(e) { console.error(e); $('dsTip').textContent = 'This demo could not be loaded. Please reload the page.'; }

  LAB.near(host, async () => { try { W = await LAB.ds(); await Promise.all(T.map(t => head(t.snd))); for (const t of T) await load(t, t.snd); select(0); paint(); } catch (e) { fail(e); } });
  let was = -2;
  LAB.loop(S.cv, t => { if (seq.on) { while (lit.length && lit[0][0] <= ctx.currentTime) step = lit.shift()[1]; } if (step * 10 + cur !== was) { was = step * 10 + cur; paint(); } draw(t); });
  return { sound, KIT, names: Object.values(KIT).flat() };
})();
