'use strict';
/* Granular demo. The grain rules (size, density limit, jitter, shape, spray, scan) follow fw/granular.c; every grain is one Web Audio source. */
(() => {
  if (!$('grLab')) return;
  const SR = 44100, DUR = 4, NOTES = [0, 0, 3, 0, -2, 0, 5, 3], LEN = [['1/16', .125], ['1/8', .25], ['1/4', .5], ['1/2', 1], ['Hold', Infinity]], EVERY = 1;
  const DIR = ['Fwd', 'Bwd', 'Bounce', 'Walk'], SMP = ['Bells', 'Chords', 'Beat'];
  const DEF = { jitter: 0, speed: 100, smp: 0, pspr: 0, dens: 60, len: 4, n: 4, pos: 14, size: 38, shape: 50, dir: 0, scan: 0, att: 12, dec: 20, spray: 20 };
  const PRE = [
    { ...DEF, n: 8, spray: 60, pspr: 5, pos: 42, size: 50, dens: 72, shape: 100, jitter: 40, scan: 8 }, DEF,
    { ...DEF, n: 2, dens: 30, jitter: 90, size: 22, shape: 90, pspr: 12, spray: 70, pos: 45 },
    { ...DEF, smp: 2, n: 1, size: 28, shape: 6, dens: 100, spray: 0, scan: 50, speed: 100, pos: 0, len: 4 }];
  let p = { ...PRE[0] }; const buf = [], rev = [], peaks = [];

  const ms = () => 5 + 995 * (p.size / 100) ** 2, glen = () => ms() / 1000, fade = () => Math.max(.0015, Math.min(glen() / 2, glen() * p.shape / 200));
  const dens = () => .5 * 400 ** (p.dens / 100), spray = () => .5 * (p.spray / 100) ** 2;
  const gap = () => { const dmin = p.n > 1 ? (glen() - fade()) / (p.n - 1) : glen(); let d = Math.max(1 / dens(), dmin); if (p.jitter && d > dmin / 2) d = Math.max(dmin, d * (1 - p.jitter / 100) + d * p.jitter / 100 * Math.min(4.7, -Math.log(1 - Math.random()))); return Math.max(d, .004); };
  const real = () => 1 / Math.max(1 / dens(), p.n > 1 ? (glen() - fade()) / (p.n - 1) : glen());

  /* ---------- samples, all made in the browser ---------- */
  async function samples() {
    const n = DUR * SR, add = (k, f) => { let m = 0; for (const v of f) m = Math.max(m, Math.abs(v)); for (let i = 0; i < n; i++) f[i] *= .8 / (m || 1); buf[k] = f; const pk = []; for (let x = 0; x < 288; x++) { let a = 0; for (let i = Math.floor(x / 288 * n), e = Math.floor((x + 1) / 288 * n); i < e; i += 3) a = Math.max(a, Math.abs(f[i])); pk.push(a); } peaks[k] = pk; };
    const f = new Float32Array(n);
    [57, 64, 69, 72, 76, 71, 67, 60].forEach((q, i) => { const w = hz(q) / SR * 2 * Math.PI, o = i * n / 8; for (let j = 0; j < SR * 1.1; j++) { const t = j / SR; let v = 0; [[1, 1], [2, .5], [3, .28], [4.02, .16], [6.05, .1]].forEach(([h, a]) => { v += Math.sin(w * h * j + h) * a * Math.exp(-t * (1.6 + h * .8)); }); f[(o + j) % n] += v * Math.min(1, t / .012) * (i % 2 ? .7 : 1); } });
    add(0, f);
    const oc = new OfflineAudioContext(1, n, SR), ch = LAB.chords(oc, 0, oc.destination, { pluck: true, len: DUR }); ch.more(DUR); add(1, (await oc.startRendering()).getChannelData(0).slice());
    try {
      const b = new Float32Array(n), mix = (x, at, g) => { const o = Math.round(at * SR); for (let i = 0; i < x.length && o + i < n; i++) b[o + i] += x[i] * g; };
      const [k, s, h, r] = [await DSLAB.sound('DS Kick'), await DSLAB.sound('DS Snare'), await DSLAB.sound('DS Hat'), await DSLAB.sound('DS Cowbell')];
      for (let q = 0; q < 32; q++) { const i = q % 16, t = q * .125; if ([0, 6, 10].includes(i)) mix(k, t, 1); if (i === 4 || i === 12) mix(s, t, .9); if (i % 2 === 0) mix(h, t, .4); if (i === 7 || q === 29) mix(r, t, .35); }
      add(2, b);
    } catch (e) { console.error(e); }
    draw();
  }
  function abuf(back) { const a = back ? rev : fwd, k = `${p.smp}`; if (!a[k]) { const b = ctx.createBuffer(1, DUR * SR, SR), s = buf[p.smp]; b.copyToChannel(back ? Float32Array.from(s).reverse() : s, 0); a[k] = b; } return a[k]; }
  const fwd = [];

  /* ---------- cloud ---------- */
  let grains = [], next = 0, scan = 0, sdir = 1, note = null, noteNo = 0, noteAt = 0, tcur = 0;
  function moveScan(dt) {
    if (!p.scan) { scan = 0; return; }
    const st = p.scan / 100 / DUR * dt;                 /* 100 % = original speed */
    if (p.dir === 0) scan = (scan + st) % 1; else if (p.dir === 1) scan = (scan - st + 1) % 1;
    else if (p.dir === 2) { const m = (5 + p.scan * .3) / 100; scan += st * sdir; if (scan > m) { scan = m; sdir = -1; } if (scan < -m) { scan = -m; sdir = 1; } }
    else scan += (Math.random() - .5) * st * 6;
  }
  const center = () => ((p.pos / 100 + scan) % 1 + 1) % 1;
  function spawn(t, out, nodes) {
    const semi = (p.pspr ? Math.floor(Math.random() * (2 * p.pspr + 1)) - p.pspr : 0), rate = p.speed / 100 * 2 ** ((semi + (note ? note.n : 0)) / 12), g = glen(), f = fade();
    let x = center() + (Math.random() * 2 - 1) * spray() / DUR; x = ((x % 1) + 1) % 1;
    grains.push({ t, d: g, f, x, rate, semi });
    if (!out || !buf[p.smp]) return;
    const s = ctx.createBufferSource(), v = ctx.createGain(), a = 1.1 / Math.sqrt(Math.max(1, p.n / 2)); s.buffer = abuf(false); s.loop = true; s.playbackRate.value = rate;
    v.gain.setValueAtTime(0, t); v.gain.linearRampToValueAtTime(a, t + f); v.gain.setValueAtTime(a, Math.max(t + f, t + g - f)); v.gain.linearRampToValueAtTime(0, t + g);
    s.connect(v); v.connect(out); s.start(t, x * DUR); s.stop(t + g + .02); nodes.push(s); if (nodes.length > 260) nodes.splice(0, 120);
  }
  const attS = () => 2 * (p.att / 100) ** 2 + .003, decS = () => 3 * (p.dec / 100) ** 2 + .01;
  function startNote(t, bus) {
    if (note && note.g) { note.g.gain.cancelScheduledValues(t); note.g.gain.setTargetAtTime(0, t, .008); }
    const hold = LEN[p.len][1] === Infinity, n = hold ? 0 : NOTES[noteNo++ % NOTES.length]; note = { n, t, hold, end: hold ? Infinity : t + LEN[p.len][1], g: null };
    if (bus) { const g = note.g = ctx.createGain(); g.gain.setValueAtTime(0, t); g.connect(bus); const pk = Math.min(1, LEN[p.len][1] / attS()); g.gain.linearRampToValueAtTime(pk, t + Math.min(attS(), LEN[p.len][1])); if (!hold) { g.gain.setValueAtTime(pk, note.end); g.gain.linearRampToValueAtTime(0, note.end + decS()); } }
    next = t; if (p.scan) scan = hold ? scan : 0;
  }
  /* run the cloud up to a time; with bus: also schedule the sound */
  function run(until, bus, nodes) {
    while (tcur < until) {
      const dt = Math.min(.005, until - tcur), hold = LEN[p.len][1] === Infinity;
      if (!note || note.hold !== hold || (!hold && tcur >= noteAt)) { startNote(tcur, bus); noteAt = tcur + EVERY; }
      moveScan(dt);
      while (next < tcur + dt) { if (next < note.end + (note.hold ? 0 : decS())) spawn(Math.max(next, tcur), note.g, nodes); next += gap(); }
      tcur += dt;
    }
  }
  function reset(t) { grains = []; note = null; noteNo = 0; tcur = next = noteAt = t; scan = 0; }
  const snd = LAB.play($('grPlay'), (t0, nodes) => {
    const bus = ctx.createGain(), comp = ctx.createDynamicsCompressor(); bus.gain.value = 1.3; bus.connect(comp); comp.connect(master); reset(t0);
    const end = LAB.ahead(u => { if (buf[p.smp]) run(u, bus, nodes); else { tcur = next = noteAt = u; } }, .09);
    return () => { end(); bus.gain.setTargetAtTime(0, ctx.currentTime, .01); setTimeout(() => bus.disconnect(), 80); reset(performance.now() / 1000); };
  });

  /* ---------- knobs ---------- */
  const knob = (name, key, max, text, tip, now, o = {}) => ({ name, key, max, get: () => p[key], set: v => { p[key] = v; }, reset: () => { p[key] = DEF[key]; }, text, tip, now, frac: () => p[key] / max, ...o });
  const pc = k => () => `${p[k]}%`;
  const spec = [
    knob('Jitter', 'jitter', 100, pc('jitter'), 'Loosens the timing between the grains. At 0 they come like clockwork, at 100 like rain.'),
    knob('Speed', 'speed', 200, () => `${p.speed}%`, 'How fast each grain plays its piece of the sample. Slower is also lower, faster is higher.', null, { set: v => { p.speed = Math.max(5, v); } }),
    knob('Sample', 'smp', 2, () => SMP[p.smp], 'The sound the cloud is made of. On the Play: any sample of the project.', null, { frac: null }),
    knob('Pitch Spray', 'pspr', 24, () => `${p.pspr} st`, 'Each grain gets a random note within this range. On the display, higher grains float higher.', () => p.pspr ? `Up to ${p.pspr} semitones up or down` : 'Off: all grains have the same pitch'),
    knob('Density', 'dens', 100, () => { const d = dens(); return `${d < 10 ? d.toFixed(1) : Math.round(d)}/s`; }, 'How many grains per second: from single drops to a solid tone. Grains and Size set the upper limit.', () => { const r = real(); return `${r < 10 ? r.toFixed(1) : Math.round(r)} grains per second right now${r < dens() * .97 ? ' (limited by Grains and Size)' : ''}`; }),
    knob('Length', 'len', 4, () => LEN[p.len][0], 'How long each note lasts. Hold keeps one endless note, shorter values play a little melody.', null, { frac: () => (p.len + 1) / 5 }),
    knob('Grains', 'n', 8, () => String(p.n), 'How many grains may sound at the same time. More grains make a thicker cloud.', null, { set: v => { p.n = Math.max(1, v); } }),
    knob('Position', 'pos', 100, pc('pos'), 'Where in the sample the grains are cut out. Or drag right on the waveform.', () => `${(p.pos / 100 * DUR).toFixed(2)} s into the sample`),
    knob('Size', 'size', 100, pc('size'), 'Length of one grain. Tiny grains buzz, long ones let you recognize the sample.', () => `${Math.round(ms())} ms per grain`),
    knob('Shape', 'shape', 100, pc('shape'), 'How softly each grain fades in and out. Low values are edgy and click, high values are smooth.', () => `${Math.max(1, Math.round(fade() * 1000))} ms fade at each end`),
    knob('Direction', 'dir', 3, () => DIR[p.dir], () => ['The cloud moves forward through the sample. Needs some Scan.', 'The cloud moves backward through the sample. Needs some Scan.', 'The cloud swings back and forth around Position. Needs some Scan.', 'The cloud wanders around at random. Needs some Scan.'][p.dir], null, { frac: null }),
    knob('Scan', 'scan', 100, () => p.scan ? `${p.scan}%` : 'Freeze', 'The cloud travels through the sample by itself. Freeze stays in one place: time stands still.', () => p.scan ? `${p.scan} % of the original speed` : 'Freeze: stays at Position'),
    knob('Attack', 'att', 100, pc('att'), 'How slowly the whole cloud fades in at each note.', () => `${Math.round(attS() * 1000)} ms`),
    knob('Decay', 'dec', 100, pc('dec'), 'How long the cloud fades out after the note ends. You hear it with a Length shorter than Hold.', () => `${Math.round(decS() * 1000)} ms`),
    knob('Spray', 'spray', 100, pc('spray'), 'Scatters the start points around Position. At 0 every grain is the same piece, higher values blur the moment.', () => `Up to ${Math.round(spray() * 1000)} ms before or after`),
  ];
  const B = LAB.bank($('grKnobs'), $('grTip'), spec, () => mark(-1)); B.show(14);
  const pb = [...document.querySelectorAll('[data-gr]')]; function mark(k) { pb.forEach((b, i) => b.setAttribute('aria-pressed', String(i === k))); }
  pb.forEach((b, i) => { b.onclick = () => { p = { ...PRE[i] }; if (note) noteAt = Math.min(noteAt, tcur); mark(i); B.show([14, 7, 3, 11][i]); }; }); mark(0);

  /* ---------- display ---------- */
  const S = LAB.screen('grCanvas'), X = 28, W = 288, YB = 123, YT = 66, HOT = '#38b4ff', COL = '#0f4fa8';
  const setPos = e => { const r = S.cv.getBoundingClientRect(), x = (e.clientX - r.left) / r.width * 320, y = (e.clientY - r.top) / r.height * 240; if (e.type === 'pointerdown' && (y < 58 || y > 130)) return false; p.pos = Math.round(Math.max(0, Math.min(1, (x - X) / W)) * 100); B.show(7); mark(-1); return true; };
  S.cv.addEventListener('pointerdown', e => { if (e.button > 0 || !setPos(e)) return; S.cv.setPointerCapture(e.pointerId); S.cv.onpointermove = setPos; });
  ['pointerup', 'pointercancel'].forEach(k => S.cv.addEventListener(k, () => { S.cv.onpointermove = null; }));
  function draw(now = 0) {
    S.clear(); S.tab('CLOUD', 50, true, '#2268d8'); S.tab('SOUND', 134, false);
    const pk = peaks[p.smp];
    if (pk) for (let x = 0; x < W; x++) S.rect(X + x, YB - Math.max(1, pk[x] * 50), 1, Math.max(1, pk[x] * 50), '#3a3a3a');
    const c = center(), sp = spray() / DUR, a = X + (c - sp) * W, w = Math.max(5, (sp * 2 + glen() * p.speed / 100 / DUR) * W), x0 = Math.max(X, a - 2), x1 = Math.min(X + W, a + w + 2);
    S.bracket(x0, YT - 2, Math.max(8, x1 - x0), YB - YT + 3, HOT, 5);
    grains = grains.filter(g => g.t + g.d > now);
    grains.forEach(g => { if (g.t > now) return; const q = now - g.t, e = Math.min(1, q / g.f, (g.d - q) / g.f), x = ((g.x + q * g.rate / DUR) % 1) * W + X, y = 95 - Math.max(-26, Math.min(26, g.semi * 2)); S.g.globalAlpha = .25 + .75 * Math.max(0, e); S.rect(x - 1.8, y - 1.8, 3.6, 3.6, '#fff'); S.g.globalAlpha = 1; });
    spec.forEach((q, i) => S.field(i % 5, [32, 135, 173][Math.floor(i / 5)], q.name === 'Pitch Spray' ? 'Pitch Spr' : q.name, q.text(), q.frac ? q.frac() : null, { focus: i === B.focus, col: COL, hot: HOT }));
  }
  let last = 0;
  LAB.loop(S.cv, t => {
    if (snd.on) { draw(ctx.currentTime); return; }
    if (t - last > .5) reset(t); last = t;
    if (!LAB.still()) run(t, null, null);
    draw(t);
  });
  LAB.near($('grLab'), samples);
})();
