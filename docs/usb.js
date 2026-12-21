'use strict';
/* Update over USB with WebSerial: the same commands as tools/play_upload.py (PING, PUT, CRC, FLASH).
   Only works when the mod is already installed (the stock firmware has no USB file commands). */
(function () {
  const go = document.getElementById('usbGo'), bar = document.getElementById('usbBar'), fill = bar.firstElementChild;
  const log = document.getElementById('usbLog'), note = document.getElementById('usbNote');
  const VID = 0x16D0, PID = 0x0EA0, BAUD = 115200;   /* never 134 baud: that switches the Teensy core to programming mode */
  let file = null, stage = 'idle', link = null;

  const count = (n, t) => { if (window.envyuCount) window.envyuCount(n, t); };
  const say = (t, kind) => { const li = document.createElement('li'); li.textContent = t; if (kind) li.className = kind; log.append(li); };
  const setBar = f => { bar.hidden = f == null; if (f != null) fill.style.width = Math.round(f * 100) + '%'; };
  const button = (text, enabled = true) => { go.textContent = text; go.disabled = !enabled; };

  const CRC = (() => { const t = new Uint32Array(256); for (let n = 0; n < 256; n++) { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1; t[n] = c >>> 0; } return t; })();
  const crc32 = d => { let c = 0xFFFFFFFF; for (let i = 0; i < d.length; i++) c = CRC[(c ^ d[i]) & 255] ^ (c >>> 8); return ((c ^ 0xFFFFFFFF) >>> 0).toString(16).padStart(8, '0'); };

  async function connect() {
    const port = await navigator.serial.requestPort({ filters: [{ usbVendorId: VID, usbProductId: PID }] });
    await port.open({ baudRate: BAUD });
    const reader = port.readable.getReader(), writer = port.writable.getWriter(), dec = new TextDecoder();
    let buf = '', wake = null, closed = false;
    (async () => {
      try { for (;;) { const { value, done } = await reader.read(); if (done) break; buf += dec.decode(value, { stream: true }); if (wake) wake(); } }
      catch (_) { /* the Play restarts after FLASH */ }
      closed = true; if (wake) wake();
    })();
    async function line(sec) {
      const end = performance.now() + sec * 1000;
      while (!buf.includes('\n')) {
        if (closed) throw new Error('The Play disconnected.');
        const left = end - performance.now();
        if (left <= 0) throw new Error('timeout');
        await new Promise(r => { wake = r; setTimeout(r, Math.min(left, 250)); });
        wake = null;
      }
      const i = buf.indexOf('\n'), l = buf.slice(0, i).trim(); buf = buf.slice(i + 1); return l;
    }
    const send = t => writer.write(new TextEncoder().encode(t + '\n'));
    const cmd = async (t, sec = 3) => { await send(t); return line(sec); };
    async function close() { try { await reader.cancel(); } catch (_) {} try { reader.releaseLock(); writer.releaseLock(); } catch (_) {} try { await port.close(); } catch (_) {} }
    return { cmd, line, writer, close };
  }

  async function upload() {
    log.replaceChildren(); setBar(null);
    button('Connecting…', false);
    try { link = await connect(); }
    catch (e) { button('Connect the Play and update'); if (e.name !== 'NotFoundError') { say('Could not open the Play: ' + e.message, 'err'); count('usb-open-fail', e.message); } return; }
    try {
      let r;
      try { r = await link.cmd('PING', 1.5); } catch (_) { r = ''; }
      if (!/^OK USBUP [123]$/.test(r)) throw new Error('The Play does not answer. Is the mod already installed? For the first install, use the SD card.');
      say('Play connected, mod is running');
      const path = '/Firmware/' + file.name, crc = crc32(file.data);
      r = await link.cmd(`PUT "${path}" ${file.data.length} ${crc}`, 5);
      if (r !== 'OK READY') throw new Error('The Play refused the file: ' + r);
      button('Uploading…', false); setBar(0);
      const step = 16384;
      for (let o = 0; o < file.data.length; o += step) { await link.writer.write(file.data.subarray(o, o + step)); setBar(Math.min(1, (o + step) / file.data.length)); }
      button('Checking on the card…', false);
      r = await link.line(60 + file.data.length / 200000);
      if (r !== 'OK ' + crc) throw new Error('Upload check failed (' + r + '). Nothing was installed. Please try again.');
      r = await link.cmd(`CRC "${path}"`, 60);
      if (r !== `OK ${file.data.length} ${crc}`) throw new Error('The file on the card does not match (' + r + '). Nothing was installed.');
      say(`Uploaded and verified on the card: ${file.name}`);
      count('usb-upload-ok', 'USB upload verified');
      stage = 'ready'; button('Install now on the Play');
      note.textContent = 'The Play restarts and installs the update, then restarts once more (about 2 minutes in total). Do not switch it off.';
    } catch (e) { say(e.message, 'err'); count('usb-upload-fail', e.message); await link.close(); link = null; stage = 'idle'; setBar(null); button('Try again'); }
  }

  async function install() {
    button('Starting…', false);
    try {
      const r = await link.cmd('FLASH ' + file.name, 5);
      if (r !== 'OK FLASHING') throw new Error('The Play did not start the update: ' + r);
      say('Installing. The Play restarts by itself – do not switch it off.', 'done');
      say('At first it looks like the original firmware. Leave it on for about a minute and a half: it installs the second part from the card and restarts again.', 'done');
      say('When the envyu tab is in the main menu, switch it off and on once.', 'done');
      button('Done', false); stage = 'done';
      count('usb-flash-start', 'USB install started');
    } catch (e) { count('usb-flash-fail', e.message); say(e.message + ' The file stays on the card: you can install it from the update menu.', 'err'); button('Try again'); stage = 'idle'; }
    if (link) { await link.close(); link = null; }
    setBar(null);
  }

  /* ---- DS kit: copy the sound pack from this site to the card (needs 0.3: MKDIR). Own sounds (envyu DS User) are never touched. */
  const kGo = document.getElementById('kitGo'), kBar = document.getElementById('kitBar'), kLog = document.getElementById('kitLog'), kNote = document.getElementById('kitNote');
  const ROOT = '/Sample Packs/';
  const kSay = (t, kind) => { const li = document.createElement('li'); li.textContent = t; if (kind) li.className = kind; kLog.append(li); };
  const kBarSet = f => { kBar.hidden = f == null; if (f != null) kBar.firstElementChild.style.width = Math.round(f * 100) + '%'; };
  async function ls(l, dir) {
    const out = []; let r = await l.cmd(`LS "${dir}"`, 5);
    while (!r.startsWith('OK') && !r.startsWith('ERR')) { out.push(r.trim()); r = await l.line(5); }
    return r.startsWith('OK') ? out : null;
  }
  async function kit() {
    if (link) return;
    kLog.replaceChildren(); kBarSet(null); kGo.disabled = true; kGo.textContent = 'Loading the kit…';
    let l = null;
    try {
      const man = await (await fetch('kit/kit.json', { cache: 'no-cache' })).json();
      const files = [];
      for (const f of man.files) {
        const d = new Uint8Array(await (await fetch('kit/' + f.path.split('/').map(encodeURIComponent).join('/'), { cache: 'no-cache' })).arrayBuffer());
        if (d.length !== f.size || crc32(d) !== f.crc) throw new Error('Download of ' + f.path + ' was damaged. Please reload the page.');
        files.push({ ...f, data: d });
      }
      kGo.textContent = 'Connecting…';
      try { l = await connect(); } catch (e) { if (e.name !== 'NotFoundError') kSay('Could not open the Play: ' + e.message, 'err'); throw null; }
      let r; try { r = await l.cmd('PING', 1.5); } catch (_) { r = ''; }
      if (r !== 'OK USBUP 3') throw new Error(/^OK USBUP/.test(r) ? 'Please update the Play to 0.3 first (above), then copy the kit.' : 'The Play does not answer. Is the mod installed and the Play switched on?');
      kSay('Play connected');
      const dirs = [...new Set(files.map(f => f.path.split('/').slice(0, -1).join('/')))];
      for (const d of ['0_envyu DS', ...dirs]) { r = await l.cmd(`MKDIR "${ROOT}${d}"`, 5); if (r !== 'OK MKDIR') throw new Error('Could not create a folder on the card: ' + r); }
      const total = files.reduce((a, f) => a + f.size, 0); let done = 0, copied = 0; kBarSet(0); kGo.textContent = 'Copying…';
      for (const f of files) {
        const path = ROOT + f.path;
        r = await l.cmd(`CRC "${path}"`, 30);
        if (r !== `OK ${f.size} ${f.crc}`) {
          r = await l.cmd(`PUT "${path}" ${f.size} ${f.crc}`, 5);
          if (r !== 'OK READY') throw new Error('The Play refused ' + f.path + ': ' + r);
          await l.writer.write(f.data);
          r = await l.line(30);
          if (r !== 'OK ' + f.crc) throw new Error('Copy check failed for ' + f.path + ' (' + r + '). Please try again.');
          copied++;
        }
        done += f.size; kBarSet(done / total);
      }
      kSay(copied ? `${copied} of ${files.length} sounds copied and verified` : `All ${files.length} sounds were already on the card`);
      let gone = 0;                                       /* first beta kit: folders without "DS " – remove only its own files */
      for (const [d, names] of Object.entries(man.old_layout || {})) {
        const dir = ROOT + '0_envyu DS/' + d, items = await ls(l, dir);
        if (!items) continue;
        for (const it of items) { const n = it.replace(/^F\s+\d+\s+/, ''); if (it.startsWith('F') && names.includes(n) && await l.cmd(`DEL "${dir}/${n}"`, 5) === 'OK') gone++; }
        if (!((await ls(l, dir)) || [1]).length) await l.cmd(`DEL "${dir}"`, 5);
      }
      if (gone) kSay(`Removed ${gone} files of the older beta kit`);
      kSay('Done. On the Play: Samples > Load Sample Pack > 0_envyu DS.', 'done');
      count('kit-ok', 'DS kit copied'); kGo.textContent = 'Copy again';
    } catch (e) { if (e) { kSay(e.message, 'err'); count('kit-fail', e.message); } kGo.textContent = 'Try again'; }
    if (l) await l.close();
    kBarSet(null); kGo.disabled = false;
  }
  if (kGo) {
    kGo.onclick = kit;
    if (!('serial' in navigator)) { kGo.disabled = true; kGo.textContent = 'Not available in this browser'; kNote.textContent = 'Copying over USB needs Chrome, Edge or Opera on a computer. Use the download instead.'; }
  }

  go.onclick = () => { if (stage === 'ready') install(); else if (file) upload(); };
  window.addEventListener('envyu-patched', e => { file = e.detail; stage = 'idle'; log.replaceChildren(); setBar(null); if ('serial' in navigator) button('Connect the Play and update'); });
  window.addEventListener('envyu-reset', () => { file = null; stage = 'idle'; log.replaceChildren(); setBar(null); });
  if (!('serial' in navigator)) {
    button('Not available in this browser', false);
    window.addEventListener('envyu-patched', () => count('usb-unsupported-browser', 'Patched in a browser without WebSerial'), { once: true });
    note.textContent = 'Updating over USB needs Chrome, Edge or Opera on a computer. The SD card way works everywhere.';
  }
})();
