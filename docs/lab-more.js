'use strict';
/* Gallery of the knob pages and the Fixed sample track demo. */
(() => {
  if (!$('fixLab')) return;
  const NAMES = DSLAB.names, START = NAMES.indexOf('DS Tom'), on = [0, 3, 6, 8, 10, 13, 14], row = $('fixSteps');
  let smp = {}, held = 6, fixed = true;
  const init = () => { smp = {}; on.forEach(i => { smp[i] = START; }); }; init();
  const cells = Array.from({ length: 16 }, (_, i) => { const b = el('button', { type: 'button', className: 'fixstep' }); b.disabled = !on.includes(i); b.onclick = () => { held = i; paint(); K.update(); }; row.append(b); return b; });
  function paint(moved) {
    cells.forEach((b, i) => { const s = smp[i]; b.textContent = s == null ? '' : NAMES[s].replace('DS ', ''); b.classList.toggle('held', i === held); b.setAttribute('aria-pressed', String(i === held)); b.setAttribute('aria-label', s == null ? `Step ${i + 1}, empty` : `Step ${i + 1}, ${NAMES[s]}`); if (moved && s != null && (fixed || i === held)) { b.classList.remove('pop'); void b.offsetWidth; b.classList.add('pop'); } });
    $('fixVal').textContent = NAMES[smp[held]];
    $('fixText').textContent = fixed ? 'Fixed: turn the knob for one step and every step follows. New steps get the sample too.' : 'Normal sample track: only the held step changes. To swap the drum you have to go through all steps.';
  }
  const K = PD.knob($('fixKnob'), { name: 'Sample', max: NAMES.length - 1, px: 14, get: () => smp[held], set: v => { if (fixed) on.forEach(i => { smp[i] = v; }); else smp[held] = v; K.update(); paint(true); }, text: () => NAMES[smp[held]] });
  document.querySelectorAll('[data-fix]').forEach(b => { b.onclick = () => { fixed = b.dataset.fix === '1'; document.querySelectorAll('[data-fix]').forEach(x => x.setAttribute('aria-pressed', String(x === b))); if (fixed) on.forEach(i => { smp[i] = smp[held]; }); paint(); }; });
  K.update(); paint();
})();

(() => {
  const strip = $('uiStrip'), big = $('uiBig'); if (!strip) return;
  const shots = [...strip.children]; let k = 0;
  const calm = () => LAB.still() ? 'auto' : 'smooth', move = d => strip.scrollBy({ left: d * strip.clientWidth * .8, behavior: calm() });
  $('uiPrev').onclick = () => move(-1); $('uiNext').onclick = () => move(1);
  function show(i) { k = (i + shots.length) % shots.length; const [im, b, s] = shots[k].children; big.querySelector('img').src = im.src; big.querySelector('b').textContent = b.textContent; big.querySelector('div span span').textContent = s.textContent; }
  shots.forEach((b, i) => { b.onclick = () => { show(i); big.showModal(); }; });
  big.querySelectorAll('button').forEach(b => { b.onclick = () => { const d = +b.dataset.d; if (d) show(k + d); else big.close(); }; });
  big.addEventListener('click', e => { if (e.target === big) big.close(); });
  big.addEventListener('keydown', e => { if (e.key === 'ArrowRight') show(k + 1); else if (e.key === 'ArrowLeft') show(k - 1); });
})();
