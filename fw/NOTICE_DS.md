# NOTICE – envyu DS (Drum-Synth)

Teile dieses Codes sind abgeleitet von:

**Mutable Instruments Plaits** – `plaits/dsp/drums/analog_bass_drum.h`, `synthetic_bass_drum.h`,
`analog_snare_drum.h`, `synthetic_snare_drum.h`, `hi_hat.h` sowie `stmlib/dsp/filter.h` (SVF, tan-Näherungen)
Copyright 2016 Emilie Gillet (emilie.o.gillet@gmail.com)

> Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
> documentation files (the "Software"), to deal in the Software without restriction, including without limitation
> the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to
> permit persons to whom the Software is furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all copies or substantial portions of
> the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO
> THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
> AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
> TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
> SOFTWARE.

Gelesen, aber nicht übernommen: DaisySP (Electrosmith, MIT) – dessen Drum-Port derselben Plaits-Modelle.

Eigene Teile (Clap, Cowbell, Tom-Abbildung, Drive, Ende-Erkennung, Signatur-Erkennung, Anbindung): envyu, MIT.
Kein Code aus der Firmware von Polyend Play+/Play RT.

**055_lfo/filter.c (Filtertypen je Spur, 11.12.2026):** TPT-SVF in derselben Form wie oben (stmlib, MIT); Ladder (Zero-Delay-Feedback,
Moden-Mischung) und Butterworth-Kaskade nach V. Zavalishin, „The Art of VA Filter Design“ (Formeln, kein Code übernommen). envyu, MIT.
