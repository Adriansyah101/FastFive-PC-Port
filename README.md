# Fast Five · PC Port

<p align="center">
  <a href="https://github.com/Adriansyah101/FastFive-PC-Port/releases/latest"><img src="https://img.shields.io/github/v/release/Adriansyah101/FastFive-PC-Port" alt="Latest release"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/Adriansyah101/FastFive-PC-Port" alt="License: MIT"></a>
  <img src="https://img.shields.io/badge/platform-Windows%20%7C%20Linux-blue" alt="Platforms: Windows, Linux">
  <img src="https://img.shields.io/badge/CPU-x86%20(Intel%20%2F%20AMD)-blue" alt="CPU: x86 (Intel or AMD)">
  <a href="https://github.com/Adriansyah101/FastFive-PC-Port/releases"><img src="https://img.shields.io/github/downloads/Adriansyah101/FastFive-PC-Port/total" alt="Downloads"></a>
</p>

<p align="center">
  <a href="#features">Features</a> •
  <a href="#screenshots">Screenshots</a> •
  <a href="#system-requirements">Requirements</a> •
  <a href="#setup-instructions-for-players">How to install</a> •
  <a href="#controls">Controls</a> •
  <a href="#settings">Settings</a> •
  <a href="#multiplayer">Multiplayer</a> •
  <a href="#troubleshooting">Troubleshooting</a> •
  <a href="#known-issues">Known Issues</a> •
  <a href="PATCHNOTES.md">Patch Notes</a> •
  <a href="#privacy">Privacy</a> •
  <a href="#build-instructions-for-developers">How to compile</a> •
  <a href="#contributing">Contributing</a> •
  <a href="#credits">Credits</a> •
  <a href="#license">License</a>
</p>

Fast Five the Movie: Official Game is a 2011 racing game by Gameloft, with a career, quick races, drag races,
drifts, eliminations and takedowns.

This repository holds a Windows and Linux loader for **version 1.0.0 of the Mac game** (macOS i386). The executable is
`FastFive.app/Contents/MacOS/FastFive`, 12,180,528 bytes, SHA-1 `bfe44cf1f724ff1db7c9dc8f438b14b3bab7fb67`.

The game is x86 code, so there is no CPU emulation. A Mach-O loader maps the official executable at its own addresses.
Host shims over SDL3 replace the macOS libraries it imports (libSystem, the C++ runtime, Objective-C, Foundation,
AppKit, CoreGraphics, OpenGL, CoreAudio).

The game runs at 60 frames a second by default; the Mac game runs at 30. Physics, timers and effects keep the speed they
have at 30. `ORIGINAL_MAC_EXPERIENCE=1` turns off every change to how the game plays, looks and sounds, and keeps the
fixes and speed-ups. These docs call it the Mac preset.

## Features

| Feature | Key | Default | Mac preset |
|---|---|---|---|
| No 30 fps limit. Physics, timers, camera, sound, particles, drift score and AI keep their 30 fps speed | `HIGH_FPS_PHYSICS` | on | off |
| Frame rate, 30 to 240 (0 = the monitor's) | `FRAME_RATE` | 60 | 30 |
| Anti-aliasing of the 3D scene | `MSAA` | auto: 4, or 2 on integrated graphics | 0 |
| Anisotropic and trilinear texture filtering | `ANISOTROPIC_FILTERING` | auto: 16, or 4 on integrated graphics | 0 |
| Integrated or discrete GPU, detected at each start for the two `auto` values | `GPU_PROFILE` | auto | as set |
| No scripted gear-change sound and jolt in top gear | `NO_FAKE_SHIFT` | on | off |
| More games! and Gameloft LIVE! hidden in the main menu (their servers are gone) | `HIDE_ONLINE_MENUS` | on | off |
| Speed (km/h or mph) and gear at the bottom-right of the screen in a race | `SPEEDOMETER` | km/h | off |
| Gamepad in every menu, and a racing layout for driving | `MODERN_PAD_CONTROLS` | on | off |
| Real screen pixels at any Windows display scale | `DPI_AWARE` | on | as set |
| Multithreaded PVRTC decoder: 13.1 s -> 0.92 s of decoding to a race | `FAST_PVRTC` | on | on |
| No 60 Hz wait on load screens: race load 3.95 s -> 2.70 s | `FAST_LOAD` | on | on |
| Vertex data in GPU buffers: an uncapped race goes from 219-220 to 267-280 fps | `STATIC_VBO` `STREAM_VBO` | on | on |
| Frame pacing on a high-resolution timer: 19.3% -> 15.0% of a core in the main menu | `PRECISE_WAIT` | on | on |
| Missing-file lookups cached: 5161 -> 1658 failed opens at each start | `FILE_MISS_CACHE` | on | on |
| Compiled shaders kept on disk (`savegame/shadercache.bin`) | `SHADER_CACHE` | on | on |
| Lower frame rate behind other windows and while minimized | `BACKGROUND_THROTTLE` | on | off |
| LAN Racing, and Online Racing in rooms of 2-10 players with no port forwarding | `MULTIPLAYER` | on | off |
| In-game money after LAN and Online races | `MULTIPLAYER_CASH` | on | off |
| Log of long frames, for bug reports | `SPIKE_MS` | 0 (off) | as set |
| Settings in the game: Options > Video Menu (five rows) and Options > GamePatch (eight rows) | (no key) | always | Original Mac row only |

[**Patch Notes**](PATCHNOTES.md) lists every default, fix and addition. [`FIXES.txt`](FIXES.txt) explains each key.

## Screenshots

Test captures of the Windows build, 1280x720.

Main menu.

![Main menu](docs/01-main-menu.webp)

In-game **Options > GamePatch** settings menu.

![Options and GamePatch menu](docs/02-options-patch.webp)

**Multiplayer > Online Racing** lobby browser showing a hosted room (`Adrian101`).

![Online Racing lobby browser](docs/03-lobbies.webp)

Two-player lobby room with `Adrian101` (host) and `ZiggyKungKing` (guest).

![Two-player lobby room](docs/04-lobby-room.webp)

Active multiplayer race with player names rendered above vehicles.

![Multiplayer race](docs/05-race.webp)

## Disclaimer

**Fast Five** is a trademark of its owners, and the game and its assets are the property of Gameloft and
their respective owners. This is a fan project. It is not official, and neither Gameloft nor the film's owners have
made, approved or supported it. It is not sold and must not be sold.

The authors do not promote or condone piracy in any way. The game is not included. To use this software you need
your own legally obtained copy of the Mac `FastFive.app`.

> [!NOTE]
> This repository contains no game binaries and no extracted game assets, the icon included. The only game pictures are
> the documentation screenshots, `docs/*.webp`. A program built from the source has no icon unless
> `host/games/fastfive/app.ico` is made from your own copy first: `python tools/icns2ico.py
> FastFive.app/Contents/Resources/IconMacOSX.icns host/games/fastfive/app.ico` (needs Pillow). It holds 16, 24, 32, 48,
> 64 and 128 px pictures and a 256 px PNG.

## System Requirements

| | Windows | Linux |
|---|---|---|
| Processor | x86 (Intel or AMD), 64-bit or 32-bit | 64-bit x86 (Intel or AMD) with 32-bit support |
| System | Windows 10 or 11 | Debian 13, Ubuntu 25.04 or newer, or another system with 32-bit SDL3 |
| Libraries | Included (`SDL3.dll`, SDL 3.4.20) | 32-bit SDL3 and OpenGL; `ffmpeg` and `ffprobe` for the logo movie; 32-bit `libcurl.so.4` for Online Racing |
| Graphics | OpenGL with framebuffer objects and GLSL shaders | the same |
| Disk | About 850 MB for the game, 5.9 MB for the port | About 850 MB for the game, 1 MB for the port |

**x86 processors only.** The program is 32-bit x86 code, like the game. **Not supported:** ARM processors (Raspberry Pi
and other ARM boards, Apple Silicon) and macOS.

**Memory (Windows):** about 180 MB in a race and 230 MB at most at start-up, at 1920x1080 with `MSAA` 4 and 16x
filtering.

## Setup Instructions (For Players)

1. Get your own copy of the Mac game, **version 1.0.0** (`FastFive.app`).

   > [!IMPORTANT]
   > The port works with **this build only**: version 1.0.0 (`CFBundleShortVersionString` and `CFBundleVersion` in
   > `FastFive.app/Contents/Info.plist`). `FastFive.app/Contents/MacOS/FastFive` must be 12,180,528 bytes, with SHA-1
   > `bfe44cf1f724ff1db7c9dc8f438b14b3bab7fb67`.
   >
   > On Windows: `certutil -hashfile "FastFive.app\Contents\MacOS\FastFive" SHA1`
   >
   > On Linux: `sha1sum FastFive.app/Contents/MacOS/FastFive`
   >
   > The port checks the binary against `fastfive_patch.bin` and stops with a message if they differ.

2. Put the program's folder somewhere you can write to:
   - **Windows:** `FastFive.exe`, `SDL3.dll` and `fastfive_patch.bin` together.
   - **Linux:** `FastFive` and `fastfive_patch.bin` together.
3. Put your `FastFive.app` folder next to the program, or up to four folders above it, or give its place with
   `--app`.
4. Start it:
   - **Windows:** double-click `FastFive.exe`.
   - **Linux:** run `./FastFive` in its folder. On Debian 13 or Ubuntu 25.04 and newer, install the 32-bit libraries
     first:

     ```sh
     sudo dpkg --add-architecture i386
     sudo apt update
     sudo apt install libsdl3-0:i386 libgl1:i386 libgl1-mesa-dri:i386 ffmpeg
     ```

     Without `ffmpeg` and `ffprobe` the game skips the logo movie. With NVIDIA's own driver, install its 32-bit
     libraries too.

The first start makes two folders next to the program: `savegame` (`profile1.sav`, the game's save, and
`FastFive.ini`, the port's settings) and `cache` (`FastFive.log`, and `FastFive.dmp` after a crash).

### Updating, backing up and uninstalling

- **Your progress** is `savegame/profile1.sav`. To back up, copy the `savegame` folder.
- **To update,** put the new program files over the old ones. New keys are added to the end of your `FastFive.ini` with
  their defaults.
- **To uninstall,** delete the folder. The port writes nothing anywhere else.
- **`cache` is safe to delete** at any time.

### Command line

| Option | What it does |
|---|---|
| `--app "<path to FastFive.app>"` | Use a copy of the game kept somewhere else |

## Controls

The game's own keyboard and mouse controls are unchanged. The port adds:

| Input | Action |
|---|---|
| **Alt+Enter** | Switch between full screen and a window. The game saves the mode when it closes and starts in it next time |
| **Alt+F4** or the close button | Quit |
| **Esc**, **Enter**, **Space**, a click or a pad button | Skip the logo movie (no pad button under the Mac preset) |
| Minimizing, or losing the focus | Pauses the game |
| Volume, mute and media keys | Go to Windows, never to the game |

Gamepads: any pad SDL3 supports (Xbox, PlayStation and others, wired or Bluetooth).

**In a race** (`MODERN_PAD_CONTROLS=1`, the default):

| Xbox | PlayStation | Action |
|---|---|---|
| **RT** | **R2** | Gas |
| **LT** | **L2** | Brake and reverse |
| **A** | **Cross** | Nitro; Rewind after a crash; drive on from a Rewind |
| **X** | **Square** | Gear down (drag race) |
| **B** | **Circle** | Gear up (drag race) |
| **Y** | **Triangle** | Camera |
| **LB** | **L1** | Look back while held; in a Rewind, back in time |
| **RB** | **R1** | Rewind; in a Rewind, forward in time |
| Left stick, d-pad | Left stick, d-pad | Steer |
| **Start** | **Options** | Pause |

**In the menus** (`MODERN_PAD_CONTROLS=1`):

| Input | Action |
|---|---|
| D-pad or left stick | Next button or row in that direction (the pointer glides there in 0.12 s); on a volume slider, left and right change it |
| Right stick | Moves the pointer; not on the Video Menu, GamePatch and Lobbies pages |
| **A** / **Cross** | Click; during a glide, the button it goes to |
| **B** / **Circle** | Back |

`MODERN_PAD_CONTROLS=0` is the game's own layout, set in Options > Controls; the menus then use the pointer and Esc. The
Video Menu, GamePatch and Lobbies pages take a pad in both, and with 1 the pointer glides to their picked row or button.
On the Video Menu and GamePatch pages:

| Input | Video Menu | GamePatch |
|---|---|---|
| **Up**/**Down**, d-pad or left stick | Pick a row | Pick a row |
| **Left**/**Right**, d-pad or left stick | Change the value | Change the value |
| Click on a row | Arrows only | Left half: previous value; right half: next value |
| **Enter**, pad **A** | **Accept** | Next value |
| **Delete**, pad **Y** | The row's default | Every row to its default |
| **Esc**, **Backspace**, pad **B** | Back to Options | Back to Options |

`SHOW_CURSOR=1` keeps the system's arrow over the game's pointer. `NO_INTRO=1` skips the logo movie.

## Settings

Every setting is in `savegame/FastFive.ini`, written on the first start with each key's default and a description.

- Delete the file to restore the defaults. Edit it while the game is closed.
- An environment variable `FASTFIVE_<KEY>` overrides a key for one run.
- A blank or missing key takes the default below, not the Mac's value. Only `ORIGINAL_MAC_EXPERIENCE=1` gives the Mac's.
- `FPS_UNLOCK` in an old file is read as `HIGH_FPS_PHYSICS`.

Two pages of the main menu's Options hold the most-used keys. A change applies and is saved at once, with no restart. A
key set by an environment variable shows `(Env)` and is locked.

**Options > Video Menu** has the game's Resolution and Full Screen Mode, then the port's rows. Accept with a new
resolution or mode reloads the menu (about 1 s) and opens Options.

| Row | Key | Values |
|---|---|---|
| GPU | (none) | The GPU's name (greyed) |
| Anti-Aliasing | `MSAA` | Auto, Off, 2x, 4x, 8x |
| Texture Filter | `ANISOTROPIC_FILTERING` | Auto, Off, 2x, 4x, 8x, 16x |
| Frame Rate | `FRAME_RATE` | Auto (the monitor's), 30, 60, 90, 120, 144, 165, 240. `30 FPS (Locked)` while High FPS + Physics Fix is Off |
| VSync | `SWAP_INTERVAL` | Off, On |

**Options > GamePatch** (under Tutorial):

| Row | Key | Values |
|---|---|---|
| Original Mac | `ORIGINAL_MAC_EXPERIENCE` | Off, On |
| High FPS + Physics Fix | `HIGH_FPS_PHYSICS` | Off, On |
| No Fake Shift | `NO_FAKE_SHIFT` | Off, On |
| Hide Online Menus | `HIDE_ONLINE_MENUS` | Off, On |
| Background Throttle | `BACKGROUND_THROTTLE` | Off, On |
| Shader Cache | `SHADER_CACHE` | Off, On. Applies from the next shader the game builds |
| Speedometer | `SPEEDOMETER` | Off, KM/H, MPH |
| Pad Controls | `MODERN_PAD_CONTROLS` | Original, Modern |

With Original Mac on, the Video Menu has only the game's two rows and GamePatch only Original Mac. The main menu shows
More games! and Gameloft LIVE!, and Online and LAN Racing say "No Internet connection".

**All keys:**

| Group | Keys | Default | Under the Mac preset |
|---|---|---|---|
| Preset | `ORIGINAL_MAC_EXPERIENCE` | 0 | n/a |
| Frame rate | `HIGH_FPS_PHYSICS` | 1 | 0 |
| | `FRAME_RATE` | 60 (30-240; 0 = the monitor's) | default; the game holds 30 |
| | `SWAP_INTERVAL` (vsync) | blank (0 while the port paces frames) | default (0) |
| | `PRECISE_WAIT` | 1 | 1 |
| | `BACKGROUND_THROTTLE` | 1 | 0 |
| | `BACKGROUND_FPS` (1-60) `MINIMIZED_FPS` (1-60) | 30, 10 | as set |
| Graphics | `GPU_PROFILE` (auto, integrated, discrete) | auto | as set (logged) |
| | `MSAA` (auto, 0, 2, 4, 8) | auto (2 integrated, 4 discrete) | 0 |
| | `ANISOTROPIC_FILTERING` (auto, 2-16) | auto (4 integrated, 16 discrete) | 0 |
| Game | `NO_FAKE_SHIFT` | 1 | 0 |
| | `HIDE_ONLINE_MENUS` | 1 | 0 |
| | `SPEEDOMETER` (0 off, 1 km/h, 2 mph) | 1 | 0 |
| Input | `MODERN_PAD_CONTROLS` | 1 | 0 |
| Multiplayer | `MULTIPLAYER` | 1 | 0 |
| | `LOBBY_URL` | `https://fastfive-rooms.adriansyah101.workers.dev` (blank = this default) | as set |
| | `MULTIPLAYER_CASH` | 1 | 0 |
| | `PLAYER_NAME` (up to 16 letters, digits, spaces, `-`, `_`) | `Player` | as set |
| Speed-ups (same picture and rules) | `FAST_PVRTC` `FAST_LOAD` `STATIC_VBO` `STREAM_VBO` `FAST_MEMMOVE` `FILE_MISS_CACHE` `SHADER_CACHE` | 1 | 1 |
| | `FAST_FTELL` `FAST_FSEEK` (Windows only) | 1 | 1 |
| Display | `SCREEN_WIDTH` `SCREEN_HEIGHT` | blank (1280x720 until the game sets its resolution) | as set |
| | `DPI_AWARE` (Windows only) | 1 | as set |
| Audio | `NO_AUDIO` | 0 | as set |
| | `AUDIO_FRAMES` (32-4096) | blank (256) | as set |
| Start and input | `NO_INTRO` `SHOW_CURSOR` | 0 | 0 |
| Log | `LOG` | 1 | as set |
| | `SPIKE_MS` | 0 (off; a number of ms logs every longer frame) | as set |
| Dev builds only (`[Diagnostics]`) | `GL_TRACE` `INPUT_TRACE` `FOPEN_TRACE` `VBO_TRACE` | 0 | as set |

The game keeps its own resolution and full-screen choice in `profile1.sav` and uses them at the next start.

## Multiplayer

Main menu > **Multiplayer** has two buttons, as on the Mac.

**LAN Racing** is the game's own local-network mode. Create sets up a race; Join lists the games on the network. Both
PCs must be on the same network and allow the game through their firewall (UDP port 7891).

**Online Racing** opens the Lobbies page: a list of open public rooms that refreshes every 10 s. It replaces Gameloft
LIVE, whose servers are gone.

| Control | What it does |
|---|---|
| A room's row | Host, `RIO, DAY` (a room does not send its track), players such as `1/6`, and `Open` or `Full`. Click to select; click twice to join |
| Join | Joins the selected room and opens the host's lobby |
| Create Lobby | **Public Room** is listed for everyone. **Private Room** shows a `Room Code` and waits for a player |
| Private Code | Type a 6-character room code; the sixth character joins |
| Name | Your name for other players (`PLAYER_NAME`). **Enter** saves, **Esc** cancels |
| Refresh | Fetches the list now |

Keys: **Up**/**Down** move, **Enter** or pad **A** joins or presses, **Esc**, **Backspace** or pad **B** goes back one
step, **Delete** or pad **Y** refreshes. With a pad, **Left**/**Right** pick a code character and **A** adds the next
one.

- **Room size** is the race setup's Slots, 2 to 10. Other players see a change at their next list refresh. Lowering
  Slots keeps the players already in.
- **Waiting:** if the host is still in the race setup, the guest waits on the game's list of races. The room stays open
  while the host is in the lobby.
- **Leaving:** BACK closes the room (or leaves it) and returns to the Lobbies page. Closing the game while hosting
  closes the room at once. After a crash the room leaves the list within 45 s of its last heartbeat.
- **Connection:** the PCs connect to each other by STUN and UDP hole punching, with no port forwarding or VPN. If a
  router uses a new port for every destination (symmetric NAT), the status says
  `NAT punch timeout - symmetric CGNAT detected`.
- **After an Online race:** the results page leads back to the room. The host opens the race setup, and the guests wait
  there until the host creates the next race, then join automatically. If the room is closed, the Lobbies page opens.
  After a LAN race, OK opens the LAN Racing menu, as on the Mac.
- **First to leave the results page:** the others see `Host has quit` or `Client has quit`. After an Online race, Back
  takes them to the room too; after a LAN race it opens the main menu, as on the Mac.
- **Money:** the host and the guests earn money at the finish: the race's points plus 10000, 6000 or 4000 for 1st, 2nd
  or 3rd place (a quarter of that in a drag race). It is saved at once. With `MULTIPLAYER_CASH=0`, or under the Mac
  preset, there is none.
- **Rooms server:** a Cloudflare Worker, already set in `LOBBY_URL`. To run your own, see
  [`cloud/fastfive-rooms/`](cloud/fastfive-rooms) and put its address in `LOBBY_URL`.

## Performance Tips

The CPU limits the frame rate in a race. With no frame cap an RTX 3050 Ti laptop reaches 267-280 fps, the same with
`MSAA` 0, 4 or 8. On integrated graphics or a slower PC:

1. Keep `STATIC_VBO`, `STREAM_VBO`, `FAST_PVRTC` and `FAST_LOAD` at 1. They do not change the picture.
2. Lower `MSAA` to 2 or 0, then `ANISOTROPIC_FILTERING` to 8 or 4. On a Ryzen 7 6800H's integrated graphics an uncapped
   race ran at 123 fps with both off, 101 with `MSAA=4` and 16x filtering, and 91 with `MSAA=8`.
3. Keep `FRAME_RATE` at 60, or set it to 30.

## Troubleshooting

| Problem | What to do |
|---|---|
| "The game was not found" | Put `FastFive.app` next to the program, so that `FastFive.app/Contents/MacOS/FastFive` is there, or pass `--app` |
| "...could not load the game: its files do not match what this port expects" | Your copy is another build of the game. Check its size and SHA-1 (step 1 above) |
| "fastfive_patch.bin is missing" | Keep `fastfive_patch.bin` in the same folder as the program |
| Windows: "SDL3.dll was not found" | Keep `SDL3.dll` in the same folder as `FastFive.exe` |
| Windows: SmartScreen or an antivirus warns about the exe | The exe is not signed. Click **More info**, then **Run anyway**, or build it yourself from this source |
| Linux: `./FastFive: No such file or directory`, though the file is there | The system's 32-bit support is missing: install the packages in step 4 |
| Linux: `error while loading shared libraries: libSDL3.so.0` | Install the 32-bit SDL3 package, as in step 4 |
| Linux: `Permission denied` | Run `chmod +x FastFive` once |
| Linux: the logo movie is skipped | Install `ffmpeg` (it brings `ffprobe`) |
| The game runs at 30 fps | `ORIGINAL_MAC_EXPERIENCE=1` or `HIGH_FPS_PHYSICS=0` is set; rates above 30 need `HIGH_FPS_PHYSICS=1` |
| A blurred window on a scaled display | Keep `DPI_AWARE=1` (Windows) |
| A black screen, a crash or an error box | Report it (see below) with `cache/FastFive.log` |

## Known Issues

1. **Wall scrapes keep more speed at high frame rates.** In the test race, 0.3 s after the hit: 53-57 km/h at 30 fps, 66
   at 60, 73-74 at 120, 76-78 uncapped. The game's collision is sampled more finely (item 38 of
   [`docs/NOTES.md`](docs/NOTES.md)).
2. **A frame of about 0.12 s while the main menu loads.** It is the game's own texture uploads, behind the load screen
   (items 9, 40 and 45).
3. **The game's own GL checks.** With NVIDIA's threaded optimization, `glGetError` takes about 3.5% of the main thread
   and `glMapBuffer` 0.6%. `glGetError` stays because the game acts on its answer.
4. **The settings pages are in the main menu only.** Changing the frame rate in a race would change the physics' timing.
   Opening a page needs the pointer.
5. **Gameloft's servers are gone.** More games! and Gameloft LIVE! report no connection, and the debrief's offer of
   Gameloft's web page is skipped.
6. **Online needs a punchable NAT.** Two players both behind symmetric NAT (many mobile and carrier-grade networks)
   cannot connect; there is no relay.
7. **Old menus show on BACK.** On the way back to the Lobbies page, the LAN and Multiplayer menus fade for about 0.3 s.

### Reporting a bug

Open an issue on the [**Issues**](https://github.com/Adriansyah101/FastFive-PC-Port/issues) page, with:

- your system and its version, your graphics card and its driver;
- the port's version, and whether you use a release or a build of your own (and which: plain, dev or release);
- what happened, and the steps that lead to it;
- `cache/FastFive.log`, attached as a file.

After a crash there is also `cache/FastFive.dmp`. Read what [Privacy](#privacy) says about it before you attach it.

## Privacy

At start, release builds send a standard HTTPS request to GitHub (`api.github.com`), whatever the settings, solely to
check for a newer release; it carries the port's name and version, with no personal data, telemetry, hardware
identifiers or save files, and GitHub sees your IP address, as any website does.

`MULTIPLAYER=0` (also under the Mac preset) stops all multiplayer traffic: LAN discovery, the lobby server, STUN and the
peer-to-peer connections. With `MULTIPLAYER=1` (the default) multiplayer sends:

- **LAN:** the game's own packets on the local network.
- **Online Racing**, only while the Lobbies page or a session is open:
  - a STUN request to `stun.l.google.com` or `stun.cloudflare.com`, which see your public address;
  - to the `LOBBY_URL` server: your name, room code, public and LAN address and port, and from a host the player count
    and room size;
  - packets straight to the other players, who see your address.

The public list shows names, player counts and room sizes only. The server deletes a room when its host leaves it or
closes the game. A room with no heartbeat for 45 s leaves the list and is deleted within about 15 minutes.

The game's sockets reach only the local network and a room's players. Host names are not looked up for the game, and
nothing goes to Gameloft.

`cache/FastFive.log` stays on your computer until you send it. It records your settings, graphics card, driver, display
modes and pad names. Your user folder, the program's folder and the game's folder appear as `%USERPROFILE%` (`$HOME` on
Linux), `%EXE%` and `%APP%`. The log of a dev or plain build also has traces.

After a crash, `cache/FastFive.dmp` holds the port's registers, stacks and module list. Those folders, your environment
values and the computer's name are blanked in it, and a dump that cannot be cleaned is deleted. It is still raw memory.

`LOG=0` turns off both the log and the crash dump.

## Build Instructions (For Developers)

The build is CMake (`host/CMakeLists.txt`). You need:

- your copy of the game, as above;
- Python 3 with Capstone (`pip install capstone`), for the patch table;
- **Windows:** [MSYS2](https://www.msys2.org/) at `C:\msys64` with its 32-bit toolchain:
  `pacman -S mingw-w64-i686-gcc mingw-w64-i686-cmake mingw-w64-i686-ninja`;
- **Linux:** a 32-bit gcc and the 32-bit development files. On Debian or Ubuntu, after `sudo dpkg --add-architecture
  i386`: `sudo apt install gcc-multilib cmake ninja-build libsdl3-dev:i386 libgl-dev:i386`.

Clone the repository and put your `FastFive.app` in its folder:

```sh
git clone https://github.com/Adriansyah101/FastFive-PC-Port.git
cd FastFive-PC-Port
```

Then, on Windows, in PowerShell:

```powershell
mkdir build

# SDL3 3.4.20, once: the official 32-bit build, checked by its hash, into host\third_party
tools\get_sdl3.ps1

# the patch table for the game's low code range, once per binary
py -3 -I tools\genlow.py FastFive.app\Contents\MacOS\FastFive build\fastfive_patch.bin

host\build.ps1 -Release           # build\release\FastFive.exe, with SDL3.dll and fastfive_patch.bin copied next to it
build\release\FastFive.exe
```

On Linux:

```sh
mkdir -p build
python3 -I tools/genlow.py FastFive.app/Contents/MacOS/FastFive build/fastfive_patch.bin
BUILD=release sh host/linux/build.sh        # build/linux/fastfive/release/FastFive, with fastfive_patch.bin
build/linux/fastfive/release/FastFive
```

| Windows | Linux | Output | Use |
|---|---|---|---|
| `host\build.ps1` | `sh host/linux/build.sh` | `build\` / `build/linux/fastfive/` | Daily work: `-g`, console, every diagnostic |
| `host\build.ps1 -Dev` | `BUILD=dev sh host/linux/build.sh` | `...\dev` | Every diagnostic, symbols stripped |
| `host\build.ps1 -Release` | `BUILD=release sh host/linux/build.sh` | `...\release` | Public build: no console, no diagnostics, stripped |
| `host\build.ps1 -Game template` | `sh host/linux/build.sh template` | `build\template\` | The game with no patches, which proves `core/` and `shims/` need no FastFive code |

The same presets exist for CMake itself: `cmake --preset windows` (`windows-dev`, `windows-release`, `linux`,
`linux-dev`, `linux-release`) in `host/`, then `cmake --build --preset <the same name>`.

Every build compiles with `-Wall -Wextra -Wshadow -Wredundant-decls -Wunused-macros` and no warnings.
`-ffile-prefix-map` keeps local paths out of every build. A release build leaves out the traces, test aids and their
`FASTFIVE_*` variables.

`py -3 tools\p2ptest\run.py` (gcc and Node on the PATH) tests the multiplayer tunnel on 127.0.0.1, and
`node cloud/fastfive-rooms/test/local.mjs test` the rooms server.

Windows and Linux build from the same source. Both have every feature except the keys marked Windows only.

| Where | What |
|---|---|
| [`host/core/`](host/core) | The loader: Mach-O, image and low-range copy, imports, initializers, faults, log, crash dump, settings file. It knows no game |
| [`host/shims/`](host/shims) | The macOS libraries over SDL3 and OpenGL. They know no game either |
| [`host/games/fastfive/`](host/games/fastfive) | This game: its layout, settings and preset, patches, menu pages, multiplayer, `HIGH_FPS_PHYSICS`, `FAST_PVRTC`, `STATIC_VBO` |
| [`host/games/template/`](host/games/template) | A game with no patches, for starting another |
| [`host/linux/`](host/linux), [`host/cmake/`](host/cmake) | The Linux build wrapper and its 32-bit toolchain file |
| [`tools/`](tools) | The patch table generator (`genlow.py`), SDL3 fetcher, Mach-O and Objective-C readers, Ghidra script, the multiplayer tunnel's loopback test (`p2ptest/run.py`) |
| [`cloud/fastfive-rooms/`](cloud/fastfive-rooms) | The Online rooms server (Cloudflare Worker + D1) and its local test |
| [`docs/NOTES.md`](docs/NOTES.md) | The technical reference: how the port works, every key and fix, the measurements |
| [`CHANGELOG.md`](CHANGELOG.md) | Everything the port does, by part |
| [`PATCHNOTES.md`](PATCHNOTES.md) | What changed in each release |
| [`FIXES.txt`](FIXES.txt) | Every key in plain words |

`.gitignore` keeps out the game binaries, extracted game assets, disassembly, saves, raw captures and the build output.
The documentation screenshots in `docs/` (`.webp`) are tracked.

## Contributing

Report problems on the [Issues](https://github.com/Adriansyah101/FastFive-PC-Port/issues) page with the log. For code,
see [`CONTRIBUTING.md`](CONTRIBUTING.md).

## Credits

- **[Adriansyah101](https://github.com/Adriansyah101)**, for the port.
- **Gameloft**, for the game.
- **[SDL](https://www.libsdl.org/)**, for the window, input, sound and gamepads.
- **[MSYS2](https://www.msys2.org/)** and **[mingw-w64](https://www.mingw-w64.org/)**, for the Windows toolchain.
- **[Capstone](https://www.capstone-engine.org/)**, for the disassembler behind the patch table.

## License

This project's own code and documents are under the MIT license; see [`LICENSE`](LICENSE). It does not cover the game,
its art, its icon or the screenshots in `docs/`, which stay under their owners' terms. SDL3 is under the zlib license.
