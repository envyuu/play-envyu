'use strict';
/* Filter types demo: the filter page, a riff and the mod's filter code (flt.wasm in play-dsp.js). The curve is drawn like on the device. */
(() => {
  if (!$('fltLab')) return;
  const N = ['Classic 12dB', 'Steep 24dB', 'Ladder', 'Band / Notch', 'MS-20', 'Vowel'];
  const SIDE = [['Low-Pass', 'High-Pass'], ['LP 24dB', 'HP 24dB'], ['Ladder LP', 'Ladder HP'], ['Band-Pass', 'Notch'], ['MS-20 LP', 'MS-20 HP'], ['Vowel', 'Vowel Hi']];
  const TXT = ['The original filter of the Play. Gentle: it takes away the highs without drawing attention.',
    'Twice as steep. What you cut is really gone, good for making room for a bass.',
    'Like the ladder filters of old synths: warm, with some saturation at the input. High resonance starts to sing.',
    'Turn left for a band-pass: only a band around the cutoff is left, like a small radio. Turn right for a notch: that band is taken out, like a phaser when it moves.',
    'Modeled on the filter of the Korg MS-20: raw, and it screams at high resonance.',
    'Three peaks like those of a human voice. Turning the cutoff speaks A, E, I, O, U. Turn right for a smaller, higher voice.'];
  const PRE = [[-45, 40], [-55, 45], [-52, 75], [-45, 70], [-50, 85], [-40, 80]];
  const VOWX = [[444, 503, 651], [333, 565, 633], [270, 602, 654], [352, 444, 647], [300, 423, 629]];
  let type = 2, cut = -52, res = 75, sweep = true, fx = null, an = null, phase = 0;

  const eff = () => { if (!sweep) return cut; const s = cut < 0 ? -1 : 1; return s * Math.max(2, Math.min(98, Math.abs(cut) + Math.sin(phase * 2 * Math.PI) * 34)); };
  const spec = [
    { name: 'Filter Cutoff', max: 200, get: () => cut + 100, set: v => { cut = v - 100; }, reset: () => { cut = 0; }, text: () => cut === 0 ? 'Off' : `${SIDE[type][cut < 0 ? 0 : 1]} ${Math.abs(cut)}`, tip: 'Left of the middle is one side of the filter, right the other. The further you turn, the more it takes away. The middle is off.' },
    { name: 'Resonance', max: 100, get: () => res, set: v => { res = v; }, reset: () => { res = 0; }, text: () => `${res}%`, tip: 'Emphasizes the sound right at the cutoff. Moving the cutoff with high resonance gives the typical sweep.' },
  ];
  const B = LAB.bank($('fltKnobs'), $('fltTip'), spec); B.show(0); $('fltKnobs').classList.add('two');
  const tabs = $('fltTabs'); N.forEach((n, i) => { const b = el('button', { type: 'button', textContent: n }); b.setAttribute('role', 'tab'); b.onclick = () => { type = i; [cut, res] = PRE[i]; pick(); }; tabs.append(b); });
  function pick() { [...tabs.children].forEach((b, i) => b.setAttribute('aria-selected', String(i === type))); $('fltName').textContent = N[type]; $('fltText').textContent = TXT[type]; if (fx) fx.port.postMessage({ type }); B.update(); }
  const sw = $('fltSweep'); sw.checked = sweep; sw.onchange = () => { sweep = sw.checked; };

  const snd = LAB.play($('fltPlay'), (t0, nodes) => {
    let dead = false, end = () => {}, ch;
    LAB.dsp(type).then(n => {
      if (dead) { n.end(); return; }
      fx = n; const t = ctx.currentTime + .06, g = ctx.createGain(); g.gain.value = 6; an = ctx.createAnalyser(); an.fftSize = 2048; an.smoothingTimeConstant = .75;
      ch = LAB.chords(ctx, t, fx, { pluck: true }); fx.connect(g); g.connect(an); an.connect(master); fx.P.cut.setValueAtTime(eff(), t);
      end = LAB.ahead(until => { ch.more(until + 1); const c = ctx.currentTime; fx.P.cut.setTargetAtTime(eff(), c, .015); fx.P.res.setTargetAtTime(res, c, .015); });
    }).catch(e => { console.error(e); stopAll(); });
    return () => { dead = true; end(); if (ch) ch.stop(); if (fx) fx.end(); fx = an = null; };
  });

  const S = LAB.screen('fltCanvas'), sp = $('fltSpec'), sg = sp.getContext('2d'), X0 = 208, X1 = 309, YF = 70, YB = 124; let last = 0, bins = null;
  function curve(c) {
    const w = X1 - X0, f = Math.abs(c) / 100, xk = c < 0 ? X1 - w * f : X0 + w * f, pk = (type === 4 ? 45 : 30) * res / 100, sl = type === 1 || type === 2 ? 6 : 3, pts = [];
    for (let x = X0; x <= X1; x++) {
      let y = YF; const d = x - xk, ad = Math.abs(d);
      if (type === 5) { let best = 0; const a = (c < 0 ? 1 - f : f) * 4, k = Math.min(3, Math.floor(a)), fr = Math.min(1, a - k); for (let i = 0; i < 3; i++) { const fx_ = X0 + (VOWX[k][i] + (VOWX[k + 1][i] - VOWX[k][i]) * fr + (c > 0 ? 36 : 0)) * w / 1000, dd = Math.abs(x - fx_), hh = [52, 40, 28][i] + pk / 2, wd = 10 - pk / 5; if (dd < wd) best = Math.max(best, hh * (wd - dd) / wd); } y = YB - 6 - best; }
      else if (type === 3 && c < 0) { const wd = 6 + (30 - pk) / 2; y += ad <= wd ? ad * ad / (2 * wd) : ad * 2 - wd * 1.5; }
      else if (type === 3 && c > 0) { const wd = 4 + (30 - pk) / 3; if (ad < wd) y += (wd - ad) * 54 / wd; }
      else { if (c < 0 && x > xk) y += (x - xk) * sl; if (c > 0 && x < xk) y += (xk - x) * sl; if (c && ad < 14) y -= pk * (14 - ad) / 14; }
      pts.push([x, Math.max(28, Math.min(YB, y))]);
    }
    return { pts, xk, yk: YF - pk };
  }
  LAB.loop(S.cv, t => {
    const dt = Math.min(.1, t - last); last = t; if (sweep && (snd.on || !LAB.still())) phase = (phase + dt / 4) % 1;
    const c = Math.round(eff()), foc = B.focus, k = curve(c), name = c === 0 ? 'Off' : `${SIDE[type][c < 0 ? 0 : 1]} ${Math.abs(c)}`, W = '#fff', D = '#8f8f8f';
    S.clear(); S.rect(3, foc ? 113 : 25, 3, 80, W);
    S.text('Filter Cutoff', 13, 43, foc ? D : W, 14, 'left', foc ? 400 : 700); S.text(name, 13, 82, foc ? D : W, 25, 'left', 400, 180);
    S.rect(13, 102, 187, 3, '#262626'); S.rect(106 + Math.min(0, c * .93), 102, Math.abs(c) * .93, 3, foc ? D : W); S.rect(106 + c * .93 - .7, 98, 1.6, 11, foc ? D : W);
    S.text('Resonance', 13, 131, foc ? W : D, 14, 'left', foc ? 700 : 400); S.text(`${res}%`, 13, 171, foc ? W : D, 25);
    S.rect(13, 190, 187, 3, '#262626'); S.rect(13, 190, 187 * res / 100, 3, foc ? W : D);
    S.rect(X0, YF, X1 - X0, 1, '#262626'); S.line(k.pts, foc ? '#bdbdbd' : W, 2.6); if (c && type !== 3 && type !== 5) S.dot(k.xk, k.yk, 3.6, foc ? W : D);
    const k0 = Math.min(2, Math.max(0, type - 1));
    for (let i = k0; i < k0 + 4; i++) { const y = 147 + 17 * (i - k0); if (i === type) S.rect(204, y - 11, 2.5, 15, W); S.text(N[i], 212, y, i === type ? W : '#5c5c5c', 13, 'left', 400, 95); }
    S.rect(316, 134, 1, 68, '#262626'); S.rect(316, 134 + 11 * k0, 1, 46, D);
    /* measured spectrum, 50 Hz to 20 kHz */
    const w = sp.width, h = sp.height, n = 72; sg.clearRect(0, 0, w, h); sg.fillStyle = getComputedStyle(sp).color;
    if (an) { bins = bins || new Uint8Array(an.frequencyBinCount); an.getByteFrequencyData(bins); }
    for (let i = 0; i < n; i++) { let v = 0; if (an) { const a = 50 * 400 ** (i / n), b = 50 * 400 ** ((i + 1) / n), q = ctx.sampleRate / 2048; for (let j = Math.floor(a / q); j <= Math.ceil(b / q) && j < bins.length; j++) v = Math.max(v, bins[j]); } const H = Math.max(2, v / 255 * h); sg.fillRect(i * w / n, h - H, w / n - 3, H); }
  });
  pick();
})();
