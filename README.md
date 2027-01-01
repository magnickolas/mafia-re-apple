# Mafia on macOS & iOS

A native port of *Mafia: The City of Lost Heaven* (Illusion Softworks, 2002) to Macs, iPhone and iPad. It is built
from the decompiled source of [Marvisak/mafia-re](https://github.com/Marvisak/mafia-re), compiled as a native 64-bit
program (arm64, and x86_64 for Intel Macs) that draws with Metal. There is no emulation, Wine or Windows DirectX
runtime involved.

![Touch controls on foot](docs/touch-on-foot.jpg)
![Touch controls in a car](docs/touch-in-car.jpg)

The port was written with AI assistance: most of its code, fixes and documentation were produced with an AI coding
assistant, directed, reviewed and play-tested by the maintainer.

> **This repository contains no game files.** You need your own copy of Mafia with the 1.2 patch. Current GOG copies
> already have it, even where they are labelled 1.3. The port reads the game's data from that installation.

For the decompilation itself and the byte-exact Windows build, see the
[original project](https://github.com/Marvisak/mafia-re).

## What it adds

- **Native Mac app.** Fullscreen or windowed at any resolution up to 4096×4096, with 2× or 4× multisampling.
- **iPhone and iPad build.** An unsigned `.ipa` for sideloading, with AirPlay or a cabled display as the game's screen
  and its own page in the Settings app.
- **Touch controls.** On-screen controls for walking and driving, with a layout editor; on AirPlay the phone becomes
  the controller.
- **Controllers.** Xbox, PlayStation and MFi controllers, alongside the keyboard and mouse, with the console versions'
  separate layouts for walking and driving.
- **Room reverb.** The game's EAX environmental audio, each place's own echo, played through
  [OpenAL Soft](https://github.com/kcat/openal-soft).
- **Widescreen.** The picture fills wide screens: the original's vertical field of view is kept and the sides show
  more. The HUD, menus, map and radar keep their proportions, and the 4:3 startup movies are centred.
- **Mods.** Replacement models, textures, sounds and other game files load from a [Mods folder](#mods).
- **Options**, each of which can be turned off:
  - moving eyes in close-ups, as [Mafia FusionFix](https://github.com/ThirteenAG/WidescreenFixesPack) restores them;
  - visible car scratches;
  - headlights that stay in front of the car;
  - smooth headlights, without the streaks of the original's;
  - a farther view of the city;
  - a frame limit other than the original 60;
  - immortal Tommy, Paulie and Sam;
  - room reverb;
  - vibration, from the game's own force feedback, on controllers and the iPhone itself.

The driving physics and the rest of the game's behaviour are kept as the original has them.

## Download

[Releases](https://github.com/magnickolas/mafia-re-apple/releases) have Mac apps for macOS 11 or later, one for Apple Silicon
(`Mafia-macOS.zip`) and one for Intel Macs (`Mafia-macOS-x86_64.zip`), and an unsigned `.ipa` for iPhone and
iPad (iOS 15 or later). None contains game data.

The Mac app isn't signed by Apple, so macOS blocks it the first time. After unzipping, either run

```sh
xattr -dr com.apple.quarantine Mafia.app
```

or open it once, then choose **Open Anyway** in System Settings → Privacy & Security. Sideload the `.ipa` with your own
signing tool, then copy the game in as described under [Install](#install).

## Mac

### Requirements

- An Apple Silicon or Intel Mac. Older Intel graphics are slow at full resolution: try `--msaa 1` and a lower
  `--resolution`.
- Xcode's command line tools and [Homebrew](https://brew.sh):
  `brew install cmake ninja sdl3 ffmpeg libvorbis openal-soft pkgconf`
- The game installed somewhere. The folder must contain `a1.dta`.

### Build

```sh
git clone https://github.com/magnickolas/mafia-re-apple.git
cd mafia-re-apple
git submodule update --init 3rdparty/dx81sdk     # only the DirectX 8.1 SDK's type definitions are used
cmake -S . -B build/macos -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/macos --parallel
cmake --build build/macos --target app           # optional: build/macos/Mafia.app for Finder
```

`Mafia.app` carries its own copies of the Homebrew libraries it needs and is ad-hoc signed. It contains no game data.

That app only runs on your macOS version or newer, and Homebrew's FFmpeg makes it GPL. To build one to give to others,
for macOS 11 and later, with its own LGPL FFmpeg that has only the decoders the game needs:

```sh
SDK=macosx macos/ios/deps.sh                     # once: libraries into build/macos-deps
cmake -S . -B build/macos-dist -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 \
  -DMAFIA_DEPS_PREFIX=$PWD/build/macos-deps/prefix
cmake --build build/macos-dist --target app      # build/macos-dist/Mafia.app
```

For an Intel Mac, build the libraries with `SDK=macosx ARCH=x86_64 macos/ios/deps.sh` (into `prefix-x86_64`) and add
`-DCMAKE_OSX_ARCHITECTURES=x86_64` with that prefix, in a separate build folder.

It keeps FFmpeg and OpenAL Soft as separate libraries and their licences in `Contents/Resources/Licenses`.

### Run

```sh
./build/macos/Mafia --assets /path/to/Mafia --resolution 1920x1080 --fullscreen
```

Or double-click `Mafia.app`. Both look for the game in this order:

1. `--assets DIR`
2. the `MAFIA_ASSETS` environment variable
3. the folder remembered from an earlier launch
4. a `Mafia` or `assets/Mafia` folder next to the app
5. `./assets/Mafia`

Failing all of those, they ask once with a folder picker and remember the answer. Saves, settings and the log go to
`~/Library/Application Support/mafia-re`; the game folder is never written to.

Command–Return toggles fullscreen.

The options below can also be kept in `options.txt`, in the same folder as the saves. The game makes it at its first
start, with every line commented out; **Mafia → Open Options File** opens it. It takes the same names without the dashes,
one on a line, and `off` to turn something off:

```
far-view 800
sun-rays
fps 120
movies off
```

Changes take effect at the next start. The command line wins over the file: `--no-NAME`, such as `--no-water`, turns off
for one run what the file turns on. Lines the game can't use are noted in `log.txt`.

| Option | Effect |
| --- | --- |
| `--assets DIR` | The game folder. |
| `--profile DIR` | Where saves and settings go, instead of Application Support. |
| `--resolution WxH` | Window or screen size, 640×480 to 4096×4096. Without it, fullscreen uses the screen's own resolution (halved past 4096, as on a 5K display). |
| `--fullscreen`, `--windowed` | The app starts fullscreen, the command-line program windowed. |
| `--msaa 1\|2\|4` | Multisampling; 4 is the default, 1 turns it off. |
| `--fps N\|off` | Frame limit, 20 or more, or off. The default is the original's 60. |
| `--no-movies` | Skip the startup movies. |
| `--tutorial` | Start straight in the training mission. |
| `--no-sound` | Run without audio. |
| `--static-eyes` | Keep the patched models' fixed eyes. |
| `--no-scratches` | Keep car scratches invisible, as the original. |
| `--no-steady-headlights` | Light the road with your headlights as the original: a glow comes and goes beside and behind the car. |
| `--no-mods` | Ignore the game folder's `Mods` folder. |
| `--soft-headlights` | Smooth the streaks in the headlights' light. |
| `--far-view [METRES]` | Show the city up to 600 m away, or as far as given (300 or more), whatever the draw distance. Needs a faster processor. |
| `--far-traffic [METRES]` | Cars appear as far away as you can see, up to 450 m or the distance given (200 or more), instead of about 150, and there are more of them to fill the distance. Goes well with `--far-view`. Needs a faster processor. |
| `--far-people [METRES]` | Pedestrians appear up to 200 m away, or as far as given (100 or more), instead of 50 to 90, and there are more of them, so that the streets nearby stay as busy. Goes well with `--far-traffic`. Needs a faster processor. |
| `--shadows N` | How many of the nearest cars, and as many people, have a shadow, whatever the menu's setting. The menu's highest is 15, or 40 with `--far-traffic` for cars and `--far-people` for people. |
| `--water` | Rivers, the harbour and other open water ripple, take the sky's colour at low angles and glint under the sun or the moon. |
| `--car-reflections` | Cars' paint and chrome reflect the map's own sky, more at low angles, and shine under the sun and in your headlights. Under a roof they reflect the original's picture instead. Driving into or out of a tunnel changes a car's light gradually. |
| `--sun-rays` | By day, beams of sunlight past roofs and through leaves when the sun is in view, and shadows from buildings, trees and posts. Those of people and cars are as light, and only a trace in the shade, rooms and tunnels. Dark clouds, night and rooms have neither. |
| `--modern-camera-foot` | On foot, the mouse moves the camera around Tommy while no crosshair is shown. |
| `--modern-camera-car` | In a car, the mouse moves the camera around the car. |
| `--gps-radar` | In a car, a round map of the streets replaces the radar and shows the way to the destination, when there is one. |
| `--no-reverb` | Play without room reverb. |
| `--no-vibration` | Play without controller vibration. |
| `--immortal` | Tommy, Paulie and Sam take no damage from shots, fists or cars. |

Testing options: `--headless`, `--frames N`, `--step-ms N`, `--replay FILE`, `--capture FILE.png`, `--stats`,
`--trace`. They run the game offscreen with recorded input; see `macos/main.cpp`.

## iPhone and iPad

### Build

You need a Mac with Xcode, plus CMake, Ninja and Python 3. The first step downloads and builds SDL3, Ogg, Vorbis,
OpenAL Soft and a trimmed FFmpeg for the device.

```sh
./macos/ios/deps.sh
cmake -S . -B build/ios -G Ninja -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 -DCMAKE_BUILD_TYPE=Release
cmake --build build/ios --target ipa
```

The result is `build/ios/Mafia.ipa`: about 4 MB, unsigned, with no game data. It needs iOS 15 or newer.

### Install

1. Sideload the `.ipa` with a tool that signs it with your own Apple ID.
2. Connect the device to a Mac, open it in Finder, go to **Files**, and copy the whole game folder onto **Mafia**, so that
   the app's Documents holds `Mafia/a1.dta` and the rest.
3. Start the game. Saves and settings go into a **Saves** folder next to the game folder. Copy it with Finder or the
   Files app to back it up or to move your progress to another device, or to and from the Mac version (`Saves` holds
   the same files as its `~/Library/Application Support/mafia-re`). Reinstalling the app usually keeps both folders.

### Settings

The options live in the iOS Settings app, under **Apps → Mafia**, and take effect the next time the game starts.

For finer tuning there is also `options.txt` in the **Saves** folder, the same file as [the Mac's](#run). It is made at the
first start with every line commented out. Its lines win over the Settings app. Far traffic and
pedestrians don't raise the number of shadows here: `shadows 40` does.

| Setting | Choices |
| --- | --- |
| Resolution | Screen (default), Half screen, 1080p TV, 720p TV |
| Antialiasing | Off, 2×, 4× (default) |
| Frame limit | 30, 40, 60 (original, default), 120, Off |
| Movies, Moving eyes, Car scratches, Steady headlights, Mods, Room reverb, Vibration | on by default |
| Soft headlights, Far view, Far traffic, Far pedestrians, Water effects, Car reflections, Sun rays, GPS radar, Immortal Tommy, Paulie and Sam | off by default |
| Game on AirPlay display | on: the external display becomes the game's screen; off: it mirrors the device |
| MIDI mouse adapter | on by default |
| Touch controls | Automatic (default: hidden while a controller, keyboard, mouse or MIDI mouse is in use), On, Off |

On AirPlay the picture takes the display's shape, with about as many pixels as the chosen size.

### Input

Play with the on-screen touch controls, a controller, a hardware keyboard, or a USB mouse through the
[MIDI mouse adapter](https://github.com/magnickolas/midi-mouse). Taps click in the menus and skip movies.

- **On foot:** the left half is a stick that appears under the thumb; drag on the right half to look and
  aim. Buttons for fire, aim, reload, jump, use, roll, crouch, holster (hold to drop) and weapons.
- **In a car:** a steering slider on the left; gas and brake pedals press harder the higher the thumb.
- **Layout editor:** hold Pause for a second. Drag a control to move it, pinch to resize it, then Done.
  The layout is saved.
- **On AirPlay:** the phone becomes a full-screen controller, and a touchpad for the cursor in menus
  (drag, tap to click, two-finger tap to go back).

## Mods

Put a mod into a `Mods` folder inside the game folder, on the Mac or the device, either way:

```
Mafia/Mods/models/tommy.4ds
Mafia/Mods/Any name/models/tommy.4ds
```

Its files are used instead of the ones in the game's archives, which stay as they are; take the mod out of the folder to
undo it. The game's own folders count: `anims`, `diff`, `maps`, `missions`, `models`, `patch`, `records`, `sounds`,
`system` and `tables`. When two mods have the same file, the one whose folder comes last by name wins.

`mods.txt`, next to the saves, lists the mods found and each of their files the game has opened.

Mods that are programs, such as `.asi` plugins, DLLs or a changed `Game.exe`, only work on Windows. Mods that change
missions may not work with existing saves.

The Countryside Map mod is one of those, but the port shows its picture without the plugin: with `maps/fullmap.bmp` from
it in the `Mods` folder, the map key shows the city and the countryside on one map, in the countryside too.

## Controllers

On both platforms the first connected controller works alongside the keyboard and mouse bindings.

| Control | On foot | In a car |
| --- | --- | --- |
| Left stick | move | steer |
| Right stick | look, aim | look around |
| RT / LT | fire / sniper mode | accelerate / brake and reverse |
| B | reload | speed limiter |
| X | jump | handbrake |
| Y | use, get in a car | get out |
| LB / RB | inventory / crouch | look left / right |
| L3 / R3 | walk or run / objectives | horn / camera |
| D-pad | next and previous weapon, holster, drop | gear up and down, manual gears, clutch |
| Back / Start | city map / pause menu | city map / pause menu |

In the menus the D-pad and left stick move between items, A confirms, and B or Start goes back.

## How it works

The game and engine are compiled from the decompilation's sources. `macos/` supplies everything Windows and DirectX
provided:

| Files | Role |
| --- | --- |
| `compat/` | Small stand-ins for `windows.h`, `d3d8.h`, `dsound.h` and others, so the game compiles mostly unchanged. |
| `main.cpp`, `host.cpp` | Startup, options, the SDL3 window, input, controllers and frame pacing. |
| `files.cpp` | Win32 file calls over POSIX, with case-insensitive lookup and profile writes kept out of the game folder. |
| `device.cpp`, `metal.mm`, `fixed.metal` | The subset of Direct3D 8 the engine uses, on Metal, with a shader that reproduces the fixed-function pipeline. |
| `sound.cpp` | DirectSound and its 3D sound on OpenAL Soft, with EAX 3.0's room settings on its EAX reverb. |
| `show.cpp` | Bink and AVI movies through FFmpeg, music through Vorbis. |
| `collision.cpp` | Rebuilds the level's packed collision records for 64-bit. |
| `vibration.cpp` | The game's force feedback as controller or iPhone vibration. |
| `ios/` | The iPhone's settings, AirPlay, MIDI mouse, icon and `.ipa` packaging. |

Changes to the game itself are made in place. This repository no longer builds the Windows game; the
[decompilation](https://github.com/Marvisak/mafia-re) does, and keeps the original's code where the port's differs.

## Status

- Every story mission loads. A full playthrough has not been finished yet.
- Touch controls have had little testing on a device yet.

## Credits and legal

- The decompilation: [Marvisak/mafia-re](https://github.com/Marvisak/mafia-re) and its contributors.
- [Mafia FusionFix](https://github.com/ThirteenAG/WidescreenFixesPack), the reference for the moving eyes
  and the decals' depth bias.
- [OpenAL Soft](https://github.com/kcat/openal-soft) (LGPL), which plays the sound; the iPhone build links it
  statically.
- *Mafia* and its assets belong to their owners. This project is not affiliated with or endorsed by them, and it is
  meant for people who own the game.
