# iOS apps for iPod nano

Homebrew apps for [iOS on iPod nano](https://github.com/nfzerox/iOSOniPodNano), the port of
iPhone OS to the iPod nano 7th generation. They are plain C on top of the Objective-C runtime,
built with the Command Line Tools' clang and the port's own linker, without Xcode or an iOS
SDK, and they target iPhone OS 3.1.3, with iPhone OS 3-style icons.

| App | What it is | Status |
|---|---|---|
| [NanoBoy](nanoboy) | A Game Boy Advance and Game Boy Color player (gpSP and Gambatte) with a game library, touch controls and settings. No games included | Plays smoothly on a real iPod nano 7th generation; tested in NanoEmu |
| [Doom](doom) | [doomgeneric](https://github.com/ozkl/doomgeneric) with the free [Freedoom](https://freedoom.github.io) game data and touch controls | Tested in NanoEmu; an earlier version ran on a real iPod ([video](https://computationalsubstrate.com/posts/doom-running-on-ipod-nano-7th-gen-running-ios-3/index.html)) |

<p>
<img src="nanoboy/docs/home.png" width="180" alt="The NanoBoy icon on the iPhone OS 3 home screen">
<img src="nanoboy/docs/library.png" width="180" alt="NanoBoy's game library">
<img src="nanoboy/docs/gbc-3-city.png" width="180" alt="NanoBoy playing µCity, a Game Boy Color homebrew game">
</p>

[![Doom running on a real iPod nano 7th generation](doom/docs/hardware.jpg)](https://computationalsubstrate.com/posts/doom-running-on-ipod-nano-7th-gen-running-ios-3/index.html)

▶️ **[Watch Doom running on a real iPod nano](https://computationalsubstrate.com/posts/doom-running-on-ipod-nano-7th-gen-running-ios-3/index.html)**

This is an independent project, not part of iOSOniPodNano and not affiliated with Apple.

## Setup

Clone [iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano) next to this repository (or
point `NANO_REPO` at your checkout) and build its toolchain, emulator and iPhone OS 3 image:

```sh
git clone https://github.com/nfzerox/iOSOniPodNano.git
git clone https://github.com/HectorZarate/ipod-nano-ios-apps.git
cd iOSOniPodNano
./start deps && ./start build && ./start build-emu && ./start rootfs 3
```

Then follow each app's README. Every app has `build.sh`, `install_emu.sh` and `run_emu.sh`.
The install scripts only edit emulator images on the Mac's own disk; they never write to an
iPod. Build output goes to this repository's git-ignored `build/` folder.

`tools/` holds what the apps share: the iPhone OS 3 link step, a check of every imported
symbol against the target image's own libraries, and helpers for icons and SpringBoard's
app list.

## Licenses

The code here is MIT ([LICENSE](LICENSE)), except NanoBoy, which is GPL-2.0 like the
emulator cores it is built with ([nanoboy/COPYING](nanoboy/COPYING)). Third-party code and game data are downloaded at
build time, never committed; each app's README lists them and their licenses.
