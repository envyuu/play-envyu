# Changelog

All notable changes to play-envyu. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), versions follow [Semantic Versioning](https://semver.org/):

- **Feature releases** (0.**x**.0) bring new features and get a video, a release post and the headline on the website.
- **Small updates** (0.x.**y**) fix bugs or polish things. They appear here, in a GitHub release and as one short line on the website.

The website always patches the latest version, and you can update over USB from the website.

## [0.3.0-beta] – 2026-12-21

Drum synth, LFOs, a new look for the knob pages, filter types, Fixed sample tracks, Granular, Norns Mode.

### Added
- **envyu DS drum synth.** Drums are synthesized live instead of played from a sample, in 8 models: Kick, Kick 2, Snare, Snare 2, Hat, Clap, Cowbell and Tom. Load a *DS* sound from the free kit like any sample. In *View* its page puts every sound parameter on the knobs. *Shift + lower left* mutates the sound, *Shift + Live Rec* undoes that, and *Shift + upper left* saves the result as a new sound: pick its folder (My Kick, My Snare, My HiHat, My Perc, My Free), keep the suggested name or turn *Shift + encoder* for another, then push the encoder. Your sounds go to their own pack, *Sample Packs/envyu DS User*, so *Load Sample Pack* brings them into any project, sorted by type. The free kit stays untouched in *DS Kick*, *DS Snare* and so on. *Save sound* can also update the sound you started from. Kick, snare and hat models are derived from Mutable Instruments Plaits (MIT).
- **DS sounds belong to your song.** Every change is saved with the project by itself. A glowing dot next to the name shows that the sound differs from its saved file. A moment after you stop turning, the waveform and the sample follow your change, so Sample Start and the picture match what you hear. The sample keeps its length: if you make a sound much longer, it ends at the old length unless Sample Start is at 0.
- **More sound parameters:** Kick *Sweep*, Snare and Snare 2 *Noise Decay*, Hat *Metal*, Clap *Pitch* and *Tail*, Tom *Noise*, Cowbell *Attack*. At 0 they sound as before, so older sounds don't change.
- **Samples menu:** *Load My DS Sounds* loads your own sounds that the project doesn't have yet, without duplicates. *Delete Unused DS Kit* removes kit sounds that no pattern uses and their empty folders, so Fill and Randomize pick from your own sounds. Sounds in use stay.
- **8 LFOs.** Shapes Sine, Triangle, Ramp Up, Ramp Down, Square, Sample & Hold and Drift. Rate is free (0.05 to 42 Hz) or synced to the tempo (8 bars to 1/32, with triplets). Each LFO restarts with Play or runs free, and is bipolar or unipolar.
- **Modulate any track by holding Shift and turning a knob.** The LFO is applied to that knob's parameter: Volume, Cutoff, Resonance, Overdrive, Bit Depth, Note or Microtune. Each track uses its own LFO. When several tracks are selected, *Multi LFO* in the *envyu* menu decides which LFO is used. Its value *Last LFO* always uses the LFO you picked last on the LFO page, also for a single track and on the DS and Grain pages, so all eight LFOs can move one sound.
- **LFO page** behind *Master FX* (<kbd>Shift</kbd> + <kbd>View</kbd>, then the lower left button). It shows the live curve and every depth as a moving bar. Copy sets up one LFO from another (*Copy*, *Shift + Copy* to paste, hold to paste to all). One LFO can also modulate another one's rate.
- **Fixed** engine for sample tracks: one sample per track. Change the sample on any step and every step follows. New steps get the track's sample. When a track holds several samples, the engine menu lists them with their counts, for example *Fixed Kick01 (12)*.
- **Granular** engine for sample tracks. In View a granular track shows its own page: one knob, one parameter, two tabs (CLOUD and SOUND, switch with the two left buttons), and the cloud itself, with every grain as a moving dot. *Density* is set in grains per second, *Jitter* loosens the timing, *Shape* sets the grain window, *Direction* moves the cloud (Fwd, Bwd, Bounce, Walk) and *Length* lets the scan run on across steps (1/16 to 4 bars). *Decay* lets the cloud ring out after the step ends. Steps on a granular track only set where and which note; filter, volume, drive and the rest apply to the whole track, so a filter you dial in stays. Hold a step and turn a sound knob to lock that value on the step; turn it back to unlock. Hold Shift and turn a field to modulate it with the track's LFO. The sample loops seamlessly from end to start.
- The LFO page also has a *DS* page for drum synth parameters you modulated with Shift + turn. A parameter stays listed when its depth is 0. To delete it, hold <kbd>Shift</kbd>, touch its knob (*Delete* appears) and turn right until the bar is full. This removes it from all LFOs on that track.
- **A new look for the pages of audio tracks.** Each knob pair shows both parameters at once, upper and lower, like the two buttons on the left, with a large value and a picture of what it does: the stereo position, the filter curve, the room for reverb, the echoes for delay, the waveform for sample start, end, attack and decay. Options such as Repeat, Chance, Action and the Randomize type are lists. Tempo, Master Volume, Track Length and Randomize use the same style. On slicer tracks the sample uses the full width of the screen, in View too.
- **Filter types per track.** On the filter page, turn the encoder to choose *Classic 12dB* (the original filter), *Steep 24dB*, *Ladder*, *Band / Notch*, *MS-20* or *Vowel*. The type is saved with the project.
- **Norns Mode:** the Play acts as a grid and knob controller for monome norns, in every script. The norns needs the mod [play-norns](https://github.com/envyuu/play-norns).
- **Main menu in tabs** like Master FX: *Menu*, *Engines*, *USB* and *envyu*, switched with the two left buttons.
- Settings are saved per project in `engines.cfg`.

### Fixed
- USB was not available after a cold start in some cases.
- Smoother display while turning knobs.
- Opening or saving a project could lose its samples and patterns when the memory was nearly full. The project kept playing, so nobody noticed until the next save. Loading and saving now check their result and fix what is missing. If something still cannot be loaded or saved, the Play says so and keeps the files in the project.
- More free memory: the waveform and Fixed data now sit in the large sample memory (32 KB less sample time, out of 323 s).
- *Shift + Live Rec* on the DS page now undoes your last step edit when there is no sound change to undo.

### Notes
- **The first start after installing takes longer.** The Play first starts like the original firmware, without the new menus. After about 20 seconds it installs the second part of the mod from the same `.ppf` on the card and restarts by itself. Leave it on for about a minute and a half, and keep the card with the `.ppf` in the device. If the power fails, it tries again at the next start.
- **Update the DS kit on your SD card:** on the website under *Install the DS kit*, over USB in one click (older kit files are removed, your own sounds stay), or by hand: delete *Sample Packs/0_envyu DS* and copy the new one. This matters only if you tried a kit before this release. *DS Free* is now a neutral starting point instead of a copy of *DS Zap Kick*. The kit's folders are now called *DS Kick*, *DS Snare*, *DS HiHat*, *DS Perc* and *DS Free*, so the kit loads next to other packs and next to your own sounds without a *Folder already exists* message.
- MIDI tracks keep the original pages.
- Saved DS sounds can't be renamed on the Play; the name is chosen before saving. A project holds up to 20 sample folders and 255 samples, as before.

## [0.2.1-beta] – 2026-11-18

Small update: USB audio on Windows.

### Changed
- **Audio Out is now Stereo by default.** This applies only if you never changed the setting; a saved setting is kept.
- Each Audio Out mode reports its own USB device version, so Windows sets the Play up fresh instead of reusing settings from an earlier firmware.

### Added
- New Audio Out mode **Stereo+Multi (Win)**: stereo and multitrack appear as two separate audio devices, so stereo keeps working even if Windows doesn't accept the multitrack part. **Stereo + Multi** stays a single audio device with all channels (recommended on Mac).
- [Troubleshooting](https://envyuu.github.io/play-envyu/#help) section on the website, with steps for Windows.

### Notes
- We can't test on Windows ourselves. If the Play still doesn't show up as an audio device, follow the [Windows steps](https://envyuu.github.io/play-envyu/#help-windows) and tell us in [issue #2](https://github.com/envyuu/play-envyu/issues/2).

## [0.2.0-beta] – 2026-11-17

Beat Slicer. See the [release notes](https://github.com/envyuu/play-envyu/releases/tag/v0.2.0-beta) and the [video](https://youtu.be/DHh3lllCfoM).

### Added
- Beat Slicer, sampling over USB (Stereo + In, Live Rec), tap tempo, new randomize types, Color Mode, Audio In sends, waveform view for sample tracks, safety net.

### Changed
- Perform keeps the track selection; engines sit in the main menu.

### Fixed
- USB audio was not detected as an audio device on Windows (missing interface association).

## [0.1.1-beta] – 2026-11-06

### Added
- First public release. Echo, Loop and CC Motion act only on the tracks selected in Perform. Website and video page.

## [0.1.0-beta] – 2026-11-05

First version (not published on its own; 0.1.1 was the first public release): MIDI effects with arpeggiator and echo, USB audio (stereo, multitrack, input), Note In Scale randomize, USB file transfer and firmware upload.

[0.3.0-beta]: https://github.com/envyuu/play-envyu/compare/v0.2.1-beta...v0.3.0-beta
[0.2.1-beta]: https://github.com/envyuu/play-envyu/compare/v0.2.0-beta...v0.2.1-beta
[0.2.0-beta]: https://github.com/envyuu/play-envyu/releases/tag/v0.2.0-beta
