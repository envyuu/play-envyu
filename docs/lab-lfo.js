'use strict';
/* LFO demo: the LFO page with eight LFOs moving a chord sound. Shapes, rates and ranges follow fw/lfo.c. */
(() => {
  if (!$('lfoLab')) return;
  const COLR = ['#e69f00', '#56b4e9', '#d55e00', '#3fd0c9', '#e040d0', '#009e73', '#3a6fe0', '#bdbdbd'];
  const FORM = ['Sine', 'Triangle', 'Ramp Up', 'Ramp Dn', 'Square', 'S&H', 'Drift'];
  const RATE = [50, 62, 77, 96, 120, 150, 180, 230, 280, 350, 440, 550, 680, 840, 1000, 1300, 1600, 2000, 2500, 3100, 3900, 4800, 5900, 7400, 9200, 11000, 14000, 18000, 22000, 27000, 34000, 42000];
  const TICKS = [3072, 1536, 768, 384, 192, 96, 64, 48, 32, 24, 16, 12], SYNC = ['8 Bars', '4 Bars', '2 Bars', '1 Bar', '1/2', '1/4', '1/4T', '1/8', '1/8T', '1/16', '1/16T', '1/32'];
  const TG = ['Volume', 'Cutoff', 'Reso', 'Drive', 'Bits', 'Note', 'Fine'];
  const BASE = { Volume: 82, Cutoff: -52, Reso: 45, Drive: 0, Bits: 16, Note: 0, Fine: 0 };
  const LIM = { Volume: [0, 100], Cutoff: [-100, -1], Reso: [0, 100], Drive: [0, 100], Bits: [4, 16], Note: [-12, 12], Fine: [-1, 1] };
  const HALF = { Cutoff: 100 };                         /* the slot runs from -100 to 100 */
  const mk = o => ({ form: 0, rate: 14, sync: 0, clock: 0, restart: 1, pol: 0, to: 0, mod: 0, amt: Object.fromEntries(TG.map(t => [t, 0])), ph: 0, r0: 0, r1: 0, val: 0, ...o });
  let L, sel = 0;
  const rnd = () => Math.random() * 2 - 1;
  function preset(k) {
    L = Array.from({ length: 8 }, () => mk()); L.forEach(l => { l.r0 = rnd(); l.r1 = rnd(); }); sel = 0;
    if (k === 0) { L[0].form = 0; L[0].rate = 14; L[0].amt.Cutoff = 45; }
    if (k === 1) { L[0].form = 3; L[0].clock = 1; L[0].sync = 7; L[0].amt.Volume = 85; L[0].amt.Cutoff = 25; }
    if (k === 2) { L[0].form = 1; L[0].rate = 19; L[0].amt.Cutoff = 55; L[1].form = 0; L[1].clock = 1; L[1].sync = 2; L[1].to = 1; L[1].mod = 90; }
    if (k === 3) { L[0].form = 5; L[0].clock = 1; L[0].sync = 9; L[0].amt.Cutoff = 50; L[1].form = 6; L[1].rate = 12; L[1].amt.Fine = 40; }
  }
  preset(0);

  const shape = (f, p, r0, r1) => f === 0 ? Math.sin(p * 2 * Math.PI) : f === 1 ? (p < .5 ? -1 + 4 * p : 3 - 4 * p) : f === 2 ? 2 * p - 1 : f === 3 ? 1 - 2 * p : f === 4 ? (p < .5 ? 1 : -1) : f === 5 ? r1 : r0 + (r1 - r0) * p * p * (3 - 2 * p);
  const freq = l => l.clock ? 192 / TICKS[l.sync] : RATE[l.rate] / 1000;            /* 120 BPM: 96 ticks per beat, two beats per second */
  function advance(dt) {
    const e = L.map(() => 0); L.forEach((s, i) => { if (s.to && s.to - 1 !== i && s.mod) e[s.to - 1] += s.mod / 100 * s.val; });
    L.forEach((l, i) => { l.ph += freq(l) * 2 ** (2 * Math.max(-1, Math.min(1, e[i]))) * dt; if (l.ph >= 1) { l.ph %= 1; l.r0 = l.r1; l.r1 = rnd(); } l.val = shape(l.form, l.ph, l.r0, l.r1); });
  }
  const uni = l => l.pol ? (l.val + 1) / 2 : l.val;
  function value(t) { let m = 0; L.forEach(l => { m += l.amt[t] / 100 * uni(l); }); const [lo, hi] = LIM[t], h = HALF[t] || (hi - lo) / 2; return Math.max(lo, Math.min(hi, BASE[t] + m * h)); }

  /* ---------- sound ---------- */
  let ring = [], tEng = 0;
  const restart = () => L.forEach(l => { if (l.restart) l.ph = 0; });
  const snd = LAB.play($('lfoPlay'), (t0, nodes) => {
    let dead = false, end = () => {}, ch, fx; restart(); ring = [];
    LAB.dsp(2).then(n => {
      if (dead) { n.end(); return; }
      fx = n; t0 = ctx.currentTime + .06; tEng = t0; ch = LAB.chords(ctx, t0, fx); const g = ctx.createGain(); g.gain.value = 5; fx.connect(g); g.connect(master);
      const P = { Volume: fx.P.vol, Cutoff: fx.P.cut, Reso: fx.P.res, Drive: fx.P.drive, Bits: fx.P.bits };
      for (const k in P) P[k].setValueAtTime(value(k), t0); ch.bus.offset.setValueAtTime(0, t0);
      end = LAB.ahead(until => {
        ch.more(until + 1);
        while (tEng < until) {
          advance(.005); tEng += .005;
          for (const k in P) P[k].linearRampToValueAtTime(value(k), tEng);
          ch.bus.offset.linearRampToValueAtTime(value('Note') * 100 + value('Fine') * 100, tEng);
          ring.push([tEng, L.map(l => [l.ph, l.val, l.r0, l.r1])]);
        }
      });
    }).catch(e => { console.error(e); stopAll(); });
    return () => { dead = true; end(); if (ch) ch.stop(); if (fx) fx.end(); ring = []; };
  });

  /* ---------- knobs ---------- */
  const l = () => L[sel], pct = v => v ? (v > 0 ? '+' : '') + v : 'Off';
  const depth = (t, tip) => ({ name: t, max: 200, get: () => l().amt[t] + 100, set: v => { l().amt[t] = v - 100; }, reset: () => { l().amt[t] = 0; }, text: () => pct(l().amt[t]), tip, bi: () => l().amt[t] / 100, now: () => l().amt[t] ? `LFO ${sel + 1} moves ${t} by ${Math.abs(l().amt[t])} %${l().amt[t] < 0 ? ', upside down' : ''}` : 'Off. Turn right to connect it, left for the same movement upside down.' });
  const spec = [
    { name: 'LFO', max: 7, get: () => sel, set: v => { sel = v; }, text: () => String(sel + 1), tip: 'Eight LFOs, one per track by default. Each has its own color. Several can move the same parameter.', frac: () => (sel + 1) / 8 },
    { name: 'Form', max: 6, get: () => l().form, set: v => { l().form = v; }, text: () => FORM[l().form], tip: () => ['A smooth wave. The classic for slow filter movement.', 'Straight up, straight down. A bit more present than the sine.', 'Rises, then jumps back.', 'Starts at the top and falls. On Volume this gives the pumping sidechain sound.', 'Two values, on and off.', 'Sample & Hold: a new random value every period.', 'Glides from one random value to the next. Good for slightly unstable tuning.'][l().form] },
    { name: 'Rate', max: () => l().clock ? 11 : 31, get: () => l().clock ? l().sync : l().rate, set: v => { if (l().clock) l().sync = v; else l().rate = v; }, reset: () => { l().rate = 14; l().sync = 5; }, text: () => l().clock ? SYNC[l().sync] : `${(RATE[l().rate] / 1000).toFixed(2)} Hz`, tip: 'How fast it moves. Free from 0.05 to 42 Hz, or in note lengths when Clock is on Sync.', frac: () => l().clock ? l().sync / 11 : l().rate / 31 },
    { name: 'Clock', max: 1, get: () => l().clock, set: v => { l().clock = v; }, text: () => l().clock ? 'Sync' : 'Free', tip: 'Free runs in Hertz. Sync follows the tempo of the song.' },
    { name: 'Restart', max: 1, get: () => l().restart, set: v => { l().restart = v; }, text: () => l().restart ? 'Play' : 'Free', tip: 'Play: the LFO starts from the beginning when you press Play, so the pattern sounds the same every time. Free: it keeps running.' },
    depth('Volume', 'Moves the loudness: tremolo, pumping, or a gate with the Square form.'),
    depth('Cutoff', 'Moves the filter. The filter keeps its type: a low-pass stays a low-pass.'),
    depth('Reso', 'Moves the emphasis at the cutoff.'), depth('Drive', 'Adds overdrive in time with the LFO.'), depth('Bits', 'Lowers the bit depth for moments of digital grit.'),
    depth('Note', 'Moves the pitch, up to an octave each way. With S&H this plays random notes.'),
    depth('Fine', 'Small pitch changes: vibrato when fast, tape wobble when slow.'),
    { name: 'Polarity', max: 1, get: () => l().pol, set: v => { l().pol = v; }, text: () => l().pol ? 'Uni' : 'Bi', tip: 'Bi swings around your setting, in both directions. Uni only adds to it.' },
    { name: 'Mod To', max: 8, get: () => l().to, set: v => { l().to = v === sel + 1 ? 0 : v; }, text: () => l().to ? `LFO ${l().to}` : 'Off', tip: 'This LFO changes the speed of another LFO. Choose which one.' },
    { name: 'Rate Mod', max: 200, get: () => l().mod + 100, set: v => { l().mod = v - 100; }, reset: () => { l().mod = 0; }, text: () => pct(l().mod), tip: 'How strongly: at 100 the other LFO runs up to four times faster and four times slower. Needs a target in Mod To.', bi: () => l().mod / 100 },
  ];
  const B = LAB.bank($('lfoKnobs'), $('lfoTip'), spec, () => mark(-1)); B.show(6);
  const pb = [...document.querySelectorAll('[data-lfo]')];
  function mark(k) { pb.forEach((b, i) => b.setAttribute('aria-pressed', String(i === k))); }
  pb.forEach((b, i) => { b.onclick = () => { preset(i); mark(i); B.show([6, 5, 6, 1][i]); if (i === 2) $('lfoTip').scrollIntoView({ block: 'nearest' }); }; }); mark(0);

  /* ---------- display ---------- */
  const S = LAB.screen('lfoCanvas'), CX = 30, CW = 237, CY = 97, AMP = 23; let last = 0;
  LAB.loop(S.cv, t => {
    const dt = Math.min(.1, t - last); last = t; let st;
    if (snd.on && ring.length) { while (ring.length > 1 && ring[1][0] <= ctx.currentTime) ring.shift(); st = ring[0][1]; }
    else { if (!LAB.still() && !snd.on) for (let r = dt; r > 0; r -= .01) advance(Math.min(r, .01)); st = L.map(x => [x.ph, x.val, x.r0, x.r1]); }
    const c = COLR[sel], [ph, val, r0, r1] = st[sel], o = l(), live = o.pol ? (val + 1) / 2 : val, yo = p => CY - shape(o.form, p, r0, r1) * AMP;
    S.clear(); S.text('Sound', 160, 14, '#8f8f8f', 11.5, 'center'); S.tab('FX', 44, false); S.tab('LFO', 95, true, '#ffd400');
    spec.forEach((p, i) => {
      const row = Math.floor(i / 5), y = [35, 139, 185][row], f = i === B.focus, bi = p.bi ? p.bi() : null;
      S.field(i % 5, y, i === 2 && o.clock ? 'Sync' : p.name, p.text(), bi != null ? bi : p.frac ? p.frac() : null, { focus: f, col: c, hot: '#ffd400', bi: bi != null, live: bi ? live : null, dim: '#4a4a4a' });
    });
    S.dot(33, 46, 2.6, c);
    const px = CX + ph * CW, pts = []; for (let x = 0; x <= CW; x += 1.5) pts.push([CX + x, yo(Math.min(.9999, x / CW))]);
    for (let x = 0; x <= CW; x += 3) { const y = yo(Math.min(.9999, x / CW)), done = CX + x <= px; S.rect(CX + x, Math.min(CY, y), 1, Math.abs(y - CY), done ? c + '88' : '#3a3a3a'); }
    const k = pts.findIndex(p => p[0] > px), cut = k < 0 ? pts.length : k;
    if (cut < pts.length - 1) S.line(pts.slice(Math.max(0, cut - 1)), '#7a7a7a', 2.4); if (cut > 1) S.line(pts.slice(0, cut), c, 2.6);
    S.rect(px - .5, 70, 1, 54, c); const y = yo(ph); S.dot(px, y, 7, c + '66'); S.dot(px, y, 3.4, '#ffd400');
    st.forEach((s, i) => { const x = 277 + i * 5; S.rect(x - .4, 74, .9, 46, i === sel ? c : '#3a3a3a'); S.dot(x, CY - s[1] * 21, i === sel ? 2.6 : 1.6, COLR[i]); });
  });
})();
