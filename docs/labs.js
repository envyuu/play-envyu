'use strict';
/* Shared parts of the 0.3 demos: display canvas in the layout of the new pages, knob bank (5 columns like the device),
   animation loop, chord source and the two WebAssembly modules. Uses app.js (audio, master, stopAll) and display.js (PD.knob). */
const LAB = (() => {
  const COL = [53, 113, 171, 230, 289];             /* centers of the five knob columns on the 320x240 display */
  const still = matchMedia('(prefers-reduced-motion: reduce)');

  /* ---------- display ---------- */
  function screen(id) {
    const cv = $(id), g = cv.getContext('2d');
    g.scale(cv.width / 320, cv.height / 240);
    const S = {
      cv, g,
      clear() { g.fillStyle = '#000'; g.fillRect(0, 0, 320, 240); },
      text(t, x, y, col = '#fff', size = 13, align = 'left', w = 400, max) { g.font = `${w} ${size}px system-ui, -apple-system, "Segoe UI", sans-serif`; g.fillStyle = col; g.textAlign = align; if (max) g.fillText(t, x, y, max); else g.fillText(t, x, y); },
      rect(x, y, w, h, col) { g.fillStyle = col; g.fillRect(x, y, w, h); },
      dot(x, y, r, col) { g.fillStyle = col; g.beginPath(); g.arc(x, y, r, 0, 7); g.fill(); },
      line(pts, col, w = 2) { g.strokeStyle = col; g.lineWidth = w; g.lineJoin = g.lineCap = 'round'; g.beginPath(); pts.forEach((p, i) => i ? g.lineTo(p[0], p[1]) : g.moveTo(p[0], p[1])); g.stroke(); },
      /* one parameter: label, value, bar. y = baseline of the label */
      field(c, y, label, value, frac, o = {}) {
        const x = COL[c];
        S.text(label, x, y, o.focus ? '#fff' : '#8f8f8f', 11.5, 'center', 400, 57);
        S.text(value, x, y + 15.5, '#fff', 14, 'center', 400, 58);
        if (frac == null) return;
        const col = o.focus ? o.hot : o.col, by = y + 21, w = 47, x0 = x - w / 2;
        S.rect(x0, by, w, 2.5, '#262626');
        if (o.bi) {
          S.rect(x - .5, by - 2, 1, 6, '#8f8f8f');
          const s = (v, c2) => S.rect(Math.min(x, x + v * w / 2), by, Math.abs(v * w / 2), 2.5, c2);
          s(frac, o.live != null ? o.dim : col);
          if (o.live != null) s(frac * o.live, col);
        } else S.rect(x0, by, w * Math.max(0, Math.min(1, frac)), 2.5, col);
      },
      /* tab beside the left buttons: letters stacked, brackets when active */
      tab(word, y0, active, col) {
        [...word].forEach((c, i) => S.text(c, 13, y0 + 11 + i * 12.5, active ? '#fff' : '#5c5c5c', active ? 13 : 11, 'center'));
        if (active) S.bracket(3, y0 - 2, 20, word.length * 12.5 + 5, col, 5);
      },
      bracket(x, y, w, h, col, l = 6) {
        g.strokeStyle = col; g.lineWidth = 1.6; g.lineCap = 'butt'; g.beginPath();
        [[x, y, 1, 1], [x + w, y, -1, 1], [x, y + h, 1, -1], [x + w, y + h, -1, -1]].forEach(([a, b, sx, sy]) => { g.moveTo(a + sx * l, b); g.lineTo(a, b); g.lineTo(a, b + sy * l); });
        g.stroke();
      },
    };
    return S;
  }

  /* ---------- knob bank ----------
     spec: up to 15 entries (null = empty place) { name, max, get, set, text, tip, now?, reset? }; onTouch(i) after focus or turn */
  function bank(host, tipHost, spec, onTouch = () => {}) {
    host.replaceChildren(); host.classList.add('kbank');
    const cells = spec.map((p, i) => {
      if (!p) return host.appendChild(el('div', { className: 'kcell empty' })) && null;
      const c = el('div', { className: 'kcell' }), nm = el('span', { className: 'kname', textContent: p.name }), val = el('span', { className: 'kval' });
      const lim = typeof p.max === 'function' ? p.max() : p.max;
      const k = PD.knob(c, { name: p.name, max: p.max, get: p.get, set: v => { p.set(v); touch(i); }, text: p.text, px: Math.max(1.8, Math.min(18, 190 / lim)), onDouble: p.reset ? () => { p.reset(); touch(i); } : undefined });
      c.append(nm, val); host.append(c);
      c.addEventListener('pointerdown', () => touch(i)); c.addEventListener('focusin', () => { if (B.focus !== i) touch(i); });
      return { c, k, val, p };
    });
    const h = el('h3'), t = el('p'), n = el('p', { className: 'know' });
    tipHost.replaceChildren(h, t, n); tipHost.classList.add('ktip');
    const B = {
      focus: -1,
      update() { cells.forEach((x, i) => { if (!x) return; x.k.update(); x.val.textContent = x.p.text(); x.c.classList.toggle('on', i === B.focus); }); tip(); },
      show(i) { B.focus = i; B.update(); },
    };
    function tip() {
      const p = spec[B.focus]; if (!p) return;
      const s = (e, v) => { if (e.textContent !== v) e.textContent = v; };
      s(h, p.name); s(t, typeof p.tip === 'function' ? p.tip() : p.tip); s(n, p.now ? p.now() : p.text());
    }
    function touch(i) { B.focus = i; B.update(); onTouch(i); }
    return B;
  }

  /* ---------- run fn(t) per frame, only while the element is on screen ---------- */
  function loop(node, fn) {
    let on = false, raf = 0;
    const step = () => { if (!on) return; fn(performance.now() / 1000); raf = requestAnimationFrame(step); };
    new IntersectionObserver(es => { const v = es[es.length - 1].isIntersecting; if (v === on) return; on = v; cancelAnimationFrame(raf); if (on) step(); }, { rootMargin: '80px' }).observe(node);
  }
  /* first time the element comes near the view */
  function near(node, fn) { const o = new IntersectionObserver(es => { if (es.some(e => e.isIntersecting)) { o.disconnect(); fn(); } }, { rootMargin: '700px' }); o.observe(node); }

  /* ---------- play button that runs until it is stopped. start(t0, nodes) returns a cleanup ---------- */
  function play(btn, start) { const st = { on: false }; playButton(btn, (t0, nodes) => { st.on = true; const end = start(t0, nodes); return () => { st.on = false; if (end) end(); }; }, () => 600); return st; }
  document.addEventListener('visibilitychange', () => { if (document.hidden) stopAll(); });

  /* ---------- modules ---------- */
  const once = f => { let p; return () => p || (p = f()); };
  const bytes = async u => { const r = await fetch(u); if (!r.ok) throw new Error(`${u}: ${r.status}`); return r.arrayBuffer(); };
  const ds = once(async () => (await WebAssembly.instantiate(await bytes('ds.wasm?v=1'), {})).instance.exports);
  const fltBytes = once(() => bytes('flt.wasm?v=1'));
  const worklet = once(() => audio().audioWorklet.addModule('play-dsp.js?v=1'));
  /* new effect node; end() lets the browser free it */
  async function dsp(type = 0) {
    const [wasm] = await Promise.all([fltBytes(), worklet()]);
    const n = new AudioWorkletNode(ctx, 'play-dsp', { numberOfInputs: 1, numberOfOutputs: 1, outputChannelCount: [1], channelCount: 1, channelCountMode: 'explicit', processorOptions: { wasm } });
    n.port.postMessage({ type });
    n.P = Object.fromEntries(['cut', 'res', 'vol', 'drive', 'bits'].map(k => [k, n.parameters.get(k)]));
    n.end = () => { n.port.postMessage({ end: 1 }); n.disconnect(); };
    return n;
  }

  /* ---------- saw chords (A minor, F, C, G), one chord per two seconds ---------- */
  const CH = [[45, 57, 60, 64, 67], [41, 57, 60, 65, 69], [48, 55, 60, 64, 67], [43, 55, 59, 62, 67]];
  function chords(c, t0, out, o = {}) {
    const gate = c.createGain(), bus = c.createConstantSource(), os = [], len = o.len || 0;
    bus.offset.value = 0; bus.start(t0); gate.connect(out);
    for (let i = 0; i < 5; i++) [.997, 1.004].forEach(d => {
      const q = c.createOscillator(), v = c.createGain(); q.type = 'sawtooth'; v.gain.value = i ? .05 : .075; q.connect(v); v.connect(gate); bus.connect(q.detune); q.start(t0); os.push([q, i, d]);
    });
    let bar = 0;
    const more = until => {                        /* schedule up to this time; one bar = 2 s */
      while (t0 + bar * 2 < until && !(len && bar * 2 >= len)) {
        const t = t0 + bar * 2; os.forEach(([q, i, d]) => q.frequency.setValueAtTime(hz(CH[bar % 4][i]) * d, t));
        if (o.pluck) [1, 0, .75, .9, 0, .8, 1, .7].forEach((a, k) => { if (!a) return; const s = t + k * .25; gate.gain.setValueAtTime(0.0001, s); gate.gain.linearRampToValueAtTime(a, s + .004); gate.gain.setTargetAtTime(.0001, s + .01, .13); });
        bar++;
      }
    };
    if (o.pluck) gate.gain.setValueAtTime(0, t0); else { gate.gain.setValueAtTime(0, t0); gate.gain.linearRampToValueAtTime(1, t0 + .05); }
    more(t0 + 1);
    return { bus, more, stop(t) { [bus, ...os.map(x => x[0])].forEach(n => { try { n.stop(t); } catch (_) {} }); if (t == null) gate.disconnect(); } };
  }
  /* call fn(until) every 30 ms with some lookahead */
  function ahead(fn, sec = .14) { fn(ctx.currentTime + sec); const id = setInterval(() => fn(ctx.currentTime + sec), 30); return () => clearInterval(id); }

  return { COL, screen, bank, loop, near, play, ds, dsp, chords, ahead, bytes, still: () => still.matches };
})();
