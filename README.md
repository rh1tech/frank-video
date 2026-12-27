<a href="https://frank2350.com/"><img src="https://raw.githubusercontent.com/rh1tech/frank/master/.github/frank-banner.svg" alt="FRANK: small boards that run old computers and consoles. frank2350.com, rh1.tech, by Mikhail Matveev" width="100%"></a>

<p align="center"><a href="https://frank2350.com/"><b>frank2350.com</b></a> · <a href="https://frank2350.com/firmware">All firmware</a> · <a href="https://rh1.tech/">rh1.tech</a></p>

# FRANK VIDEO

FRANK Video is a film player for the Raspberry Pi Pico 2 (RP2350), for the FRANK boards: MPEG-1 video with stereo sound from the SD card to HDMI, at up to 640x360 in 24-bit colour, or to a television (composite). The board's side is [frank-sdk](https://github.com/rh1tech/frank-sdk).

<p align="center">
  <img src="screenshots/welcome.png" width="45%" alt="FRANK Video's welcome screen" />
  <img src="screenshots/browser.png" width="45%" alt="The file browser" />
</p>
<p align="center">
  <img src="screenshots/film.png" width="45%" alt="A film" />
  <img src="screenshots/settings.png" width="45%" alt="The settings" />
</p>

## Boards

An HDMI image a board, `<board>_frank-video_hdmi_A_BB.uf2`. **8 MB of PSRAM is required.** The processor runs at 504 MHz.

| Board | Image | Films at full size |
|-------|-------|-------|
| FRANK M2 / Murmulator 2.0 | `m2_frank-video_hdmi` | to 640x360 |
| NA, NB, FZ, FN, OP, AF, OL, PB | `<board>_frank-video_hdmi` | to 640x360 |
| FRANK M1 / Murmulator 1.x, Z0 | `m1_frank-video_hdmi`, `z0_frank-video_hdmi` | to 384 pixels wide |

Two boards have a television's picture too, in images of their own (NTSC colour):

| Board | Image | Picture |
|-------|-------|-------|
| FRANK PGA rev B (PB) | `pb_frank-video_cvbs` | composite from one pin, 240 lines, at 501 MHz |
| FRANK PGA rev A (M2) | `m2_frank-video_composite` | composite from the video pins, 480 lines interlaced |

Their sound is the board's own; the Video CD modes are HDMI's only.

M1 and Z0 make their HDMI with the PIO, which leaves less memory and time: 15-bit colour, and larger films at half their size. HDMI has been run on the M2, the PB and the Z0, and composite on both of its boards; the other images build, but nobody has tried them yet.

## Features

- Its own MPEG-1 decoder for the Cortex-M33: I, P and B pictures, the work shared by both cores
- 24-bit colour, without dithering, on the boards with HSTX; small films are shown at twice their size with smooth pixels between
- Video CD films in their own modes: 720x576 at 50 Hz, 720x480 at 60 Hz
- Sound from the board's DAC, codec, PWM or HAT, or over HDMI
- The browser shows a picture of each film, its length, size and rates
- Jumping back and forth, going on where the last film was left, the next film after one ends
- F12: the settings, over a running film too
- Keyboards, PS/2 and USB; gamepads

Measured on the M2:

| Film | Shown |
|---|---|
| 320x240, 30 pictures a second | all of them, with some 7% of each core |
| 352x288 at 25, 352x240 at 29.97 (Video CD) | all of them |
| 640x360 at 25 | all of them |
| 640x360 at 29.97, 3 Mb/s, from a hand-held camera | 26 a second |
| 640x480 at 30 | at half size, some 20 a second |
| 720x576 at 25 | at half size, some 12 a second |

## Films

The player takes MPEG-1 video with layer 2 sound (`.mpg`, `.mpeg`), or MPEG-1 video alone (`.m1v`). Make them with ffmpeg through

```
tools/convert_video.sh film.mkv film.mpg
SMALL=1 tools/convert_video.sh film.mkv film.mpg                 # 320 pixels wide: for M1 and Z0
START=60 LENGTH=30 tools/convert_video.sh film.mkv part.mpg      # a part, in seconds
```

It makes the picture as large as the player shows in full: 640x360 for 16:9, 640x272 for cinema, 560x416 for 4:3. A film of 24 or 25 pictures a second plays best at that size.

Put them on the SD card (FAT32 or exFAT), in `/video` or anywhere else.

## Effects

In the settings (F12), on the boards with HSTX (all but M1 and Z0) and on composite:

- **Scanlines**, and **scanlines + grille**: the dark lines and the coloured columns of an old television, as dark as you like
- **VHS tape**: smeared and faded colours, noise, lines that wobble, tracking errors, dropouts, each from 0 to 10

## Controls

| | Keyboard | Gamepad |
|---|---|---|
| Choose, open | arrows, Enter | D-pad, A |
| Find by name | type its first letters | |
| Pause | Space, Enter | A, Start |
| 10 seconds back, on | Left, Right | Left, Right |
| A minute back, on | PgUp, PgDn | L1, R1 |
| Volume | Up, Down | Up, Down |
| Stop; a folder up | Esc | B |
| Settings | F12 | Back or Home |

The settings are kept in `/frank-video.ini`. DEL held at power-on brings back the default sound output and clocks.

## Installing

Hold BOOTSEL, plug the board in, and copy its UF2 to the RP2350 drive (or `picotool load -f FILE.uf2`).

## Building

```
git submodule update --init
./build.sh M2              # build/m2/m2_frank-video_hdmi.uf2
./build.sh PB cvbs         # composite: the one-pin output of FRANK PGA rev B
./build.sh M2 composite    # composite: FRANK PGA rev A
./build.sh M2 usb          # a development build: the USB port is a console
./flash.sh                 # flashes the development build, through the console
./release.sh 2.00          # every board's image, into release/
```

On the development build's console `~C help~` lists the commands (`play FILE`, `flat FILE`, `st`, `seek S`, `k NAME`) and `~BOOT~` goes to BOOTSEL.

- `host/`: the decoder, the sound decoder, the demultiplexer and the colour conversion on a PC, to check against ffmpeg
- `tools/host_render.sh`: the menus drawn on the desktop
- `tools/install-hooks.sh`: the git hooks of this repository

The build changes frank-sdk's files on the way, as copies in the build folder: the linker script (a smaller stack, the unused line builder out of the SRAM), the HSTX driver (32-bit pixels) and, for composite, its two drivers (the player makes their samples itself: `src/fw/tv.c`).

## License

GPL-3.0-or-later, see [LICENSE](LICENSE). The sound decoder (`src/mpeg/mpa.c`) is made from [pl_mpeg](https://github.com/phoboslab/pl_mpeg) by Dominic Szablewski (MIT). Fonts: Inter, SIL Open Font License (`fonts/OFL.txt`). frank-sdk carries its own licences.

Mikhail Matveev, [rh1.tech](https://rh1.tech)
