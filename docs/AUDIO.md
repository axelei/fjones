# Music and sound

(Part of the technical documentation of Frankie Jones 3D: [README](../README.md) has the player's side.)

## Music

Each level has its own song, plus the title, the intermission between
levels and the ending: 90's rock, from the title's Duke-style blast to
slow doom riffs, about two hours in all (a song for each of the 32 levels:
the first 15 and the last written by hand, 16-31 built from a style per wing). They are General MIDI files in
`data/music/`, written by `tools/compose_music.py` (a small riff and drum
notation in Python; run it to regenerate them). Each file carries its title (a
level's song has the level's name), the game's name, the composer and the
copyright, which MIDI players show.

The song is played by whatever the machine has. Options > Sound setup picks one;
AUTO takes the first one found, in this order:

| System | Devices |
|---|---|
| Windows | Windows MIDI (the system synth, normally the Microsoft GS Wavetable Synth), SoundFont, OPL3, OPL2 |
| Linux, macOS, BSD, Android | SoundFont, OPL3, OPL2 |
| Web | SoundFont, OPL3, OPL2 |
| PS Vita | SoundFont, OPL3, OPL2 |
| PSP, 3DS | the sound chip (SAS, DSP), OPL2, OPL3 |
| PS2 | the sound chip (SPU2), OPL2, OPL3 |
| Switch, PS3, PS4 | SoundFont, OPL3, OPL2 |
| Wii | the sound chip (DSP), SoundFont, OPL3, OPL2 |
| GameCube, Dreamcast | the sound chip (DSP, AICA), OPL3, OPL2 (no room for the SoundFont) |
| DOS | AWE32/AWE64, Gravis Ultrasound, OPL3, OPL2; MPU-401, MT-32, OPL2LPT and OPL3LPT only when picked |

- **SoundFont**: [TinySoundFont](https://github.com/schellingb/TinySoundFont)
  plays `TIMGM6MB.SF2` (TimGM6mb, an AWE32-like 6 MB General MIDI bank),
  which must be next to the program.
- **AWE32/AWE64**: the game uploads its own bank, `music/awe32.bnk`, into
  the card's sample RAM and drives the EMU8000 directly. The bank holds only
  the instruments and drums the songs use, cut from TimGM6mb by
  `tools/build_awe_bank.py` (run it after changing the songs' instruments).
  Uploading takes about a second on a 486. It needs about 500 KB of RAM on
  the card. **A card with less, or none** (some Sound Blaster 32s), plays the
  same songs with the General MIDI instruments in its ROM, as Creative's
  `SYNTHGM.SBK` sets them up: the game looks for that file beside itself,
  then in `%SOUND%\SFBANK` (where Creative's installer puts it) and
  `C:\SB16\SFBANK`. The file is Creative's and isn't included. Without it
  such a card gets FM music.
- **Gravis Ultrasound** (DOS): the AWE32's bank, turned into 8-bit samples
  on the way into the card (about 250 KB; every other sample on a 256 KB
  card), played on 16 of its voices. The card is found through `ULTRASND`,
  which its installer sets; no IRQ or DMA channel is used.
- **The console's sound chip** (PSP SasCore, PS2 SPU2, Dreamcast AICA,
  GameCube and Wii DSP, 3DS DSP): the AWE32's bank in the console's sound
  memory, played on 23 or 24 of its voices (15 on the GameCube and Wii), so the
  processor only moves the song on. `src/wave_synth.c` picks the samples and
  runs the envelopes; `src/platform/wave_*.c` drives each chip. The PS2's
  takes ADPCM, so the samples are encoded as the game starts (`platform/vag.h`),
  and it is reached through a small module of ours on the I/O processor
  (`platform/ps2iop/`). The volumes are quieter than the SoundFont's. Tested in
  emulators only.
- **OPL3 / OPL2** (AdLib, Sound Blaster, ...): FM with the DMXOPL instrument
  bank (`music/genmidi.op2`), 18 or 9 voices. The player (`src/opl_synth.c`)
  only writes the chip's registers, so on DOS it drives the sound card, and
  everywhere else emulated chips: [emu8950](https://github.com/digital-sound-antiques/emu8950),
  one for OPL2 and two (with the OPL3's left/right panning) for OPL3; the
  bank only uses what the OPL2 has, so nothing is lost, and emu8950 is far
  lighter than an exact OPL3 emulation. They need no sample bank (a few KB of instruments instead of the 6 MB
  SoundFont) and little processor, which makes them the music for
  handhelds; the sound is the AdLib one. On the older 3DS
  models the emulated chips calculate only every other sample (half rate, a local
  change to emu8950): the same pitch and timing for much less work.
- **MPU-401**: MIDI to an external or daughterboard synth (Sound Canvas,
  Wave Blaster, ...) in UART mode.
- **MT-32** (DOS): a Roland MT-32 or CM-32L behind the MPU-401. It isn't
  General MIDI and can't be told apart from other synths, so pick it by hand.
  The game loads its patch memory with the MT-32 instruments closest to the
  songs' and mirrors the pan, which runs the other way there; the unit is
  reset when the music is closed.
- **OPL2LPT / OPL3LPT** (DOS): the FM music on an adapter that plugs into the
  printer port. They can't be detected, so say which port it is on before
  starting the game (`set OPLLPT=1` for LPT1); they are then offered in
  Sound setup. Don't set it with a printer on that port.

On DOS the ports come from the `BLASTER` variable (`E620` for the EMU8000,
`P330` for the MPU-401), and the song is timed by the real-time clock's
interrupt at 256 Hz, which leaves the PC timer alone. To try the AWE32 in
DOSBox-X, set `sbtype = awe32`; DOSBox-X only turns the EMU8000 on when it
finds a ROM dump (`rompath` in `[emu8k]`), but since the game uses only
its own samples, any 1 MB file does for testing.

## Sound effects

Guns, the knife, doors, lifts, switches, buttons and moving floors, pickups, the barrels, the player's grunts,
the zombie's, the cop's, the zombie dog's, the gazer's, the cyborg's and the beast's voices (sighting, growling or radio chatter
while hunting, attacking, pain, death), the beast's claws and spitting, the energy ball's, the plasma bolt's and the acid's bursts,
treasure, the teleporters, smashed scenery, the critters, thunder, achievements and chat messages, plus the menu and more:
126 files in `data/sounds/` (Frankie's lines in English among them), generated with ElevenLabs' sound-effects model and trimmed
to game length. Any 8- or 16-bit WAV dropped there is packed, converted to
22 kHz mono. `tools/make_sounds.py` still synthesises stand-ins for all but
the critters and thunder (oscillators, noise and filters; the voices from a small vocal-tract
model) into `build/synth_sounds/`, or over the real ones with `--install`.

The game mixes them itself, the same way on every system: up to 32 at
once, at 11, 22 or 44 kHz, in stereo (default) or mono. How many and at what
rate by default depends on the machine, from 4 at 11 kHz on a 486 to 16 at
44 kHz on a PC (the table under [Resolutions](../README.md#resolutions)). Stereo comes from where a sound is: things to the left
sound on the left, and farther things are quieter. The mix goes to SDL on
Windows, Linux and macOS (the consoles with a layer of their own mix it for their own
sound output), and to the Sound Blaster on DOS, found through
`BLASTER` (`A220 I7 D1 H5`). Where it doesn't give the IRQ or the DMA
channel, an SB16 is asked for them and older cards are tried one channel at a
time. Options > Sound setup only offers what the card can do:

| Card (DSP version) | Mixing |
|---|---|
| Sound Blaster 1.0/1.5 (1.xx) | 8-bit mono, 11 or 22 kHz |
| Sound Blaster 2.0 (2.00 / 2.01+) | 8-bit mono, up to 22 / 44 kHz |
| Sound Blaster Pro (3.xx) | 8-bit, mono up to 44 kHz, stereo up to 22 kHz |
| Sound Blaster 16, AWE32/64 (4.xx) | 16-bit, mono or stereo up to 44 kHz |
| ESS AudioDrive (ES688, ES1688, ES18xx) | 16-bit, mono or stereo up to 44 kHz, in its own mode |
| Windows Sound System (AD1848, CS4231 codecs) | 16-bit, mono or stereo up to 44 kHz |
| Pro Audio Spectrum 16 (16, 16D) | 8-bit mono or stereo up to 44 kHz; 16-bit if its DMA channel is 5 to 7 |

A **Windows Sound System** card, or one with such a mode beside its Sound
Blaster one, is looked for at 530h, 604h, E80h and F40h and preferred to the
Sound Blaster mode, which is only 8-bit on most of them. Its IRQ and DMA
channel are found by trying. It has not been tried on a card yet.

A **Pro Audio Spectrum 16** is looked for at 388h, 384h, 38Ch and 288h, and preferred
to the Sound Blaster mode it imitates. Its DOS driver (`MVSOUND.SYS`) has to have set the
card up: the IRQ and DMA channel are read back from the card's registers, not found by
trying, and a card that has not been set up is passed over. The volumes are whatever the
driver or the PAS mixer program left. It has **not been tried** on a card or in an
emulator, and is written from the Linux driver's register list: if it is silent or
the game stops, choose the Sound Blaster entry (OPTIONS, SOUND) and report it.
An ESS AudioDrive's own 16-bit mode is the one above (`snd_sb.c`).

A **Gravis Ultrasound** (found through `ULTRASND`, and preferred to a Sound
Blaster) mixes the sounds itself, on 8 voices. A card with 1 MB holds them all
beside the music, which frees about 700 KB of RAM; a smaller one is given them
as they are wanted. Options > Sound steps through off and each card found.

With no sound card, DOS plays short tunes on the **PC speaker** for the sounds
that matter: weapons, explosions, your pain and death, monsters seeing you or
attacking, keys, weapons, secrets, locked doors, doors and switches. It plays
one at a time, the more important one winning, and runs beside FM or MIDI
music; Options > Sound can also pick it over a card. The tunes are written in
`data/sounds/pcspeaker.txt`, one line a sound.

On a 486, 11 kHz and a few channels leave the most time for drawing.
