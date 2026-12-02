# NanoBoy: Game Boy Advance and Game Boy Color for iPhone OS 3 on iPod nano

<p>
<img src="docs/home.png" width="200" alt="The NanoBoy icon on the iPhone OS 3 home screen">
<img src="docs/library.png" width="200" alt="NanoBoy's library: games grouped by system">
<img src="docs/gba-game.png" width="200" alt="A Game Boy Advance game (CASCADE7) with L, R, D-pad, A, B, Select, Start and Menu">
</p>

<sub>Screenshots from NanoEmu (iPhone OS 3.1.3). Photos and a video on the real iPod are coming.</sub>

NanoBoy is a game player for the iPod nano 7th generation running iPhone OS 3.1.3. It has a
library of the games bundled into the app, touch controls with pressed-state feedback, and a
settings screen, all built from iPhone OS 3's own UIKit parts so it looks and behaves like
the system's apps. Two [libretro](https://www.libretro.com) cores are linked in:

- [gpSP](https://github.com/libretro/gpsp) for the Game Boy Advance, with its ARM dynarec
- [Gambatte](https://github.com/libretro/gambatte-libretro) for the Game Boy and Game Boy Color

Like [Doom](../doom), it is plain C on top of the Objective-C runtime, built with the Command
Line Tools' clang and the port's ld64, **without Xcode or an iOS SDK**.

**No games are included.** Bundle games you own, or free homebrew. The screenshots show two
open-source homebrew games: [CASCADE7](https://github.com/mick-schroeder/gba-cascade7) by Mick
Schroeder (Game Boy Advance, MIT) and [µCity](https://github.com/AntonioND/ucity) by Antonio
Niño Díaz (Game Boy Color, GPL-3.0 code and CC BY-SA 4.0 art).

> **Status:** plays Game Boy Advance and Game Boy Color games smoothly on a real 2012 iPod
> nano 7th generation (iPhone OS 3.1.3, CPU at its default 342 MHz). That iPod runs
> iOSOniPodNano with a locally modified, read-only kernel that also reports two fingers at
> once. Stock iOSOniPodNano reports one finger at a time on iPhone OS 3, so there you can't
> hold the D-pad and a button together. Tested in NanoEmu as well. No sound yet.

## A game booting

µCity, from tapping it in the library to its title screen, its menu and a new city:

<p>
<img src="docs/gbc-1-title.png" width="200" alt="µCity's title screen in NanoBoy">
<img src="docs/gbc-2-menu.png" width="200" alt="µCity's main menu">
<img src="docs/gbc-3-city.png" width="200" alt="A new city in µCity">
</p>

The Menu button pauses the game; Settings opens over it and the game resumes where it was:

<p>
<img src="docs/menu.png" width="200" alt="The in-game menu: Quit Game, Settings, Resume">
<img src="docs/settings.png" width="200" alt="Settings: Frame Rate, Show Stats, Calibrate Touch, About">
<img src="docs/frame-rate.png" width="200" alt="Frame Rate: Automatic, 60, 30 or 20 fps">
</p>

## Features

- **Library:** games grouped by system, with clean titles ("The Legend of Zelda: The Minish
  Cap" from its file name).
- **Controls:** a D-pad that reads diagonals, A and B (plus a spot between them that presses
  both), L and R for the Game Boy Advance, Select, Start and Menu. Every target is at least
  44 px. Buttons stay held as long as your finger is down, and you can slide from one to the
  next.
- **Menu:** Resume, Settings or Quit Game, as an iPhone OS 3 action sheet.
- **Settings:** Frame Rate (Automatic, 60, 30 or 20 fps drawn; the game itself always runs
  at full speed), Show Stats, Calibrate Touch (five targets, for screens that register a
  little away from your finger) and About.
- **Saves:** in-game saves (and the real-time clock of games that have one) go to
  `/var/mobile/Library/NanoBoy`. On a read-only setup they last until the iPod restarts.

## Running it in NanoEmu

Set up iOSOniPodNano next to this repository as described in the [main README](../README.md),
then:

```sh
./nanoboy/build.sh game1.gbc game2.gba   # fetches the cores (pinned), builds build/nanoboy/NanoBoy.app
./nanoboy/install_emu.sh                 # adds it to iOSOniPodNano/build/ios3.img (backs up the image first)
./nanoboy/run_emu.sh                     # runs ./start emu 3 in iOSOniPodNano
```

`build.sh` takes `.gba`, `.gbc` and `.gb` files and copies them into the app. NanoBoy goes in
the first free slot on the home screen. `install_emu.sh` only edits an image file on the
Mac's own disk (`NANOBOY_IMG=/path/to/image.img` picks another one) and refuses any image on
another volume, so it cannot write to an iPod. To undo the install,
`mv build/ios3.img.before-nanoboy build/ios3.img` in iOSOniPodNano.

Options: `ARCH=armv6` builds for the plain iPhone OS 3 baseline instead of armv7 tuned for
the nano's Cortex-A5, and `DYNAREC=0` uses gpSP's interpreter.

## How it's built

- `src/host.c`: the libretro host. Loads a game into memory, runs the frame loop on an
  `NSTimer` at the Game Boy's 59.73 Hz (catching up after a slow frame, and drawing fewer
  frames in Automatic mode when the iPod falls behind), and keeps save memory.
- `src/controls.c`: the game screen. The controls panel is drawn once into a single image,
  with a pre-drawn "pressed" image per button shown and hidden on touch, because SpringBoard
  composites in software on this port and per-button layers cost frames. Game Boy Color
  pictures are scaled 1.5x in C for the same reason. Input is sampled once per emulated frame,
  so a quick tap is never missed and a lift followed by a new press is always two presses.
- `src/ui.c`: the library, settings, frame rate, calibration and about screens.
- `src/jit_ios3.c`: gpSP's translation cache (read, write and execute), and a working
  `__clear_cache` (see below).
- `src/cxx_shim.cpp`: the few C++ runtime pieces Gambatte needs. iPhone OS 3 has GNU
  libstdc++ while the SDK headers are libc++, so the cores are built without exceptions or
  RTTI and with libc++'s templates instantiated locally.
- `build.sh`: each core is compiled with its libretro functions renamed (`gba_retro_run`,
  `gbc_retro_run`, ...) and pre-linked into one object that exports only those, so the two
  cores' private copies of libretro-common cannot collide. The app links with the shared
  [`tools/link_ios3.sh`](../tools/link_ios3.sh) (armv7).

## Things we learned (iPhone OS 3)

- **`__clear_cache` does nothing on 3.1.3.** In both `libgcc_s` and libSystem it is a bare
  `bx lr`, so a JIT runs stale instructions and crashes on hardware (NanoEmu doesn't model
  the caches, so it works there). NanoBoy defines its own `__clear_cache` that calls
  `sys_icache_invalidate`.
- **No `MAP_JIT`.** gpSP's Apple code asks for it; iPhone OS 3's kernel doesn't know the flag,
  and a plain read-write-execute `mmap` works instead.
- **Add views to the window, not as modal view controllers, for full-screen content.** A
  modal view controller leaves a 20 px offset for the status bar even when it is hidden.

## Licenses

The files in this folder are GPL-2.0 (see [COPYING](COPYING)), because they are built into
one program with gpSP and Gambatte, which are GPL-2.0. `build.sh` downloads gpSP, Gambatte
and [libretro-common](https://github.com/libretro/libretro-common) (MIT-style) at pinned
commits, so none of them is committed here; their license files and a `SOURCE.txt`
pointing to the exact sources are copied into `NanoBoy.app`.

The screenshots in `docs/` show µCity, whose art is CC BY-SA 4.0 (© Antonio Niño Díaz), and
CASCADE7 (MIT, © Mick Schroeder, LLC; "CASCADE7" is its author's trademark).

Game Boy, Game Boy Color and Game Boy Advance are trademarks of Nintendo. NanoBoy is not
affiliated with Nintendo and includes no games or Nintendo software; gpSP uses its own
open-source BIOS replacement.
