/* Audio worklet for the 0.3 demos: drive, bit depth, volume and the mod's filter types (flt.wasm, same code as on the device). */
class PlayDsp extends AudioWorkletProcessor {
  static get parameterDescriptors() {
    const p = (name, defaultValue, minValue, maxValue) => ({ name, defaultValue, minValue, maxValue, automationRate: 'k-rate' });
    return [p('cut', 0, -100, 100), p('res', 0, 0, 100), p('vol', 100, 0, 100), p('drive', 0, 0, 100), p('bits', 16, 2, 16)];
  }
  constructor(o) {
    super();
    this.type = 0; this.v = 1; this.on = true;
    WebAssembly.instantiate(o.processorOptions.wasm, {}).then(r => { const w = (r.instance || r).exports; this.w = w; this.buf = new Int16Array(w.memory.buffer, w.buf(), 256); });
    this.port.onmessage = e => { if ('type' in e.data) this.type = e.data.type; if (e.data.end) this.on = false; };
  }
  process(inp, outp, P) {
    const x = inp[0][0], y = outp[0][0], n = y.length;
    if (!x || !this.w) return this.on;
    const cut = P.cut[0], a = Math.abs(cut) / 100, mode = Math.abs(cut) < .5 ? 0 : cut < 0 ? 1 : 2;
    const fc = Math.min(cut < 0 ? 20000 * 400 ** -a : 50 * 400 ** a, sampleRate * .45), g = Math.min(6, Math.tan(Math.PI * fc / sampleRate));
    const dr = P.drive[0] / 100, k = 1 + dr * 14, m = 1 / Math.tanh(k * .5) * .5, q = 2 ** (P.bits[0] - 1), b = this.buf;
    for (let i = 0; i < n; i++) {
      let v = x[i];
      if (dr > .005) v = v + (Math.tanh(v * k) * m - v) * Math.min(1, dr * 4);
      if (q < 32000) v = Math.round(v * q) / q;
      b[i] = Math.max(-32767, Math.min(32767, v * 32767));
    }
    this.w.proc(this.type, mode, g, P.res[0] / 100, n);
    const v1 = (P.vol[0] / 100) ** 2, dv = (v1 - this.v) / n;
    for (let i = 0; i < n; i++) { this.v += dv; y[i] = b[i] / 32768 * this.v; }
    return this.on;
  }
}
registerProcessor('play-dsp', PlayDsp);
