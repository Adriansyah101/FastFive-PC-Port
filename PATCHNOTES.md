# Patch Notes

Every fix and addition in the port, compared with the original Mac game. Names in `code` style are keys in
`savegame/FastFive.ini`. `ORIGINAL_MAC_EXPERIENCE=1` is the Mac preset: it turns off every change to how the game plays,
looks and sounds, and keeps the fixes and speed-ups.

[`FIXES.txt`](FIXES.txt) explains each key. [`CHANGELOG.md`](CHANGELOG.md) describes each part of the port.

**Contents:** [Defaults](#patches-active-by-default) • [PC fixes](#fixes-for-running-on-a-pc) •
[Loading and speed](#loading-and-speed) •
[Original-game bugs](#bugs-in-the-original-game) • [High frame rates](#high-frame-rates) •
[Graphics and display](#graphics-and-display) • [Gameplay and controls](#gameplay-and-controls) •
[Settings in the game](#settings-in-the-game) •
[Multiplayer](#multiplayer) • [Log, privacy and builds](#log-privacy-and-builds)

## V1.0.0

The first version. It runs **version 1.0.0 of the Mac game** (`FastFive.app/Contents/MacOS/FastFive`, 12,180,528 bytes,
SHA-1 `bfe44cf1f724ff1db7c9dc8f438b14b3bab7fb67`) on Windows and Linux: the menus, the career, quick races, sound, the
logo movie, saves, mouse, keyboard and gamepads.

### Patches Active by Default

The values in a new `savegame/FastFive.ini`. A key left blank or missing takes the same value.

**Physics, timing and frame pacing**

| Key | Default | What it does |
|---|---|---|
| `HIGH_FPS_PHYSICS` (old name `FPS_UNLOCK`) | 1 | The game's 33 ms frame wait (in 0x1fdde0) becomes 1 ms. Code written for 33 ms frames is scaled by the frame's time (see [High frame rates](#high-frame-rates)) |
| `FRAME_RATE` | 60 | 30-240; 0 = the monitor's refresh rate, kept in 30-240. With `HIGH_FPS_PHYSICS=0` the game holds 30 |
| `SWAP_INTERVAL` | blank (0) | Vsync off while the port paces the frames |
| `PRECISE_WAIT` | 1 | The pacer sleeps on a high-resolution timer |
| `BACKGROUND_THROTTLE` | 1 | At most `BACKGROUND_FPS` (30) frames a second behind another window and `MINIMIZED_FPS` (10) while minimized |

**Gameplay, menus and UI**

| Key | Default | What it does |
|---|---|---|
| `NO_FAKE_SHIFT` | 1 | No scripted gear-change sound and body jolt in top gear. The rev limiter plays with nitro, after more than 0.25 s in the air, and on downhills steeper than 4 % |
| `HIDE_ONLINE_MENUS` | 1 | No More games! entry and no Gameloft LIVE! button in the main menu |
| `SPEEDOMETER` | 1 | Speed in km/h and the gear at the bottom-right while driving in a race. 2 = mph, 0 = off |
| `MODERN_PAD_CONTROLS` | 1 | A gamepad works in every menu and drives with a racing layout. 0 = the game's own pad layout |
| Video Menu rows | (no key) | Five rows under the game's two: GPU, Anti-Aliasing, Texture Filter, Frame Rate, VSync |
| GamePatch page | (no key) | Eight rows: Original Mac, High FPS + Physics Fix, No Fake Shift, Hide Online Menus, Background Throttle, Shader Cache, Speedometer, Pad Controls |

**Graphics and display**

| Key | Default | What it does |
|---|---|---|
| `GPU_PROFILE` | auto | Integrated or discrete GPU, found at each start |
| `MSAA` | auto | 2 on an integrated GPU, 4 on a discrete or unknown one; capped at 8 and the GPU's maximum |
| `ANISOTROPIC_FILTERING` | auto | 4 on an integrated GPU, 16 on a discrete or unknown one; capped at 16 and the GPU's maximum. Mipmapped textures also become trilinear |
| `SHADER_CACHE` | 1 | Shaders the driver has built are kept in `savegame/shadercache.bin` for the next start |
| `DPI_AWARE` | 1 (Windows) | Per-monitor DPI awareness (v2 where Windows has it) |

**Performance and loading** (same picture and rules)

| Key | Default | What it does |
|---|---|---|
| `FAST_LOAD` | 1 | No 60 Hz wait on the load screens |
| `FAST_PVRTC` | 1 | The port's SSE2 PVRTC decoder, in bands on up to 8 threads; the same pixels |
| `STATIC_VBO` | 1 | Models that never change stay in GPU buffers |
| `STREAM_VBO` | 1 | Draws from the game's own memory go through a 4 MB ring buffer |
| `FILE_MISS_CACHE` | 1 | Missing files remembered and each folder listed once |
| `FAST_FTELL` `FAST_FSEEK` | 1 (Windows) | A kept file position, and seeks inside a 64 KB read buffer |
| `FAST_MEMMOVE` | 1 | Overlapping backward copies with SSE2 |

**Multiplayer**

| Key | Default | What it does |
|---|---|---|
| `MULTIPLAYER` | 1 | LAN Racing on real sockets (UDP 7891). Online Racing in rooms of 2-10 players, with STUN (`stun.l.google.com`, then `stun.cloudflare.com`) and UDP hole punching |
| `LOBBY_URL` | `https://fastfive-rooms.adriansyah101.workers.dev` | The rooms server. Blank = this default |
| `MULTIPLAYER_CASH` | 1 | Money after a LAN or Online race, by the single-player rule |
| `PLAYER_NAME` | `Player` | Your name in rooms and lobbies: up to 16 letters, digits, spaces, `-`, `_` |

**`ORIGINAL_MAC_EXPERIENCE=1`** overrides the file and every `FASTFIVE_<KEY>` variable:

| As on the Mac | Kept on | Left as set |
|---|---|---|
| `HIGH_FPS_PHYSICS` `NO_FAKE_SHIFT` `HIDE_ONLINE_MENUS` `SPEEDOMETER` `MODERN_PAD_CONTROLS` `MSAA` `ANISOTROPIC_FILTERING` `BACKGROUND_THROTTLE` `MULTIPLAYER` `MULTIPLAYER_CASH` `NO_INTRO` `SHOW_CURSOR` 0; `FRAME_RATE` `SWAP_INTERVAL` `FRAME_MS` at their built-in values (the game holds 30); no pad skip of the intro | `FAST_FTELL` `FAST_FSEEK` `FAST_MEMMOVE` `STATIC_VBO` `FAST_PVRTC` `FAST_LOAD` `STREAM_VBO` `PRECISE_WAIT` `FILE_MISS_CACHE` `SHADER_CACHE` 1; every fix with no key (below) | `DPI_AWARE`, `GPU_PROFILE` (found and logged), `SCREEN_WIDTH` `SCREEN_HEIGHT`, `NO_AUDIO` `AUDIO_FRAMES`, `LOG` `SPIKE_MS`, `BACKGROUND_FPS` `MINIMIZED_FPS`, `LOBBY_URL` `PLAYER_NAME` |

### Fixes for running on a PC

Always on, with no key, under the Mac preset too.

- **Crash about 12 s in:** Gameloft's ad and tracking code (`0x80ceea`) takes 80 KB of stack in one step, and Windows
  grows a stack one page at a time. Game threads now have their 2 MB stack committed at the start.
- **Game stopped after YES on "More games":** the debrief opened Gameloft's web page in a WebView that the port does not
  have. `openIGP:` and `openGlLive:` now return as if the page had been closed.
- **Shaders rejected:** NVIDIA rejects the text after `#endif` / `#else`, and Mesa rejects the game's own `GL_ES`
  define. The port removes the first and renames the second `GLES_`.
- **Crash on Linux at start-up:** the game does not check the answer of `sysctlbyname("hw.machine")`. The port answers
  `x86_64`.
- **No pause when minimized:** SDL does not report a minimize as a focus loss. The port reports it, so the game pauses.
- **Volume and media keys** (Windows): they go to Windows, never to the game.
- **Volume display in full screen** (Windows): a window of exactly the monitor's size hides it. Full screen is a
  borderless, non-topmost window of `monitor_w x (monitor_h + 1)`, drawn at `monitor_w x monitor_h`.
- **Display mode forgotten at every start:** the game checked for its save in the wrong folder, so it always opened in
  full screen at the desktop's resolution. It now opens with the resolution and mode set in the Video Menu.
- **Window to full screen** (Windows): the picture kept the window's size in the top left corner. It now fills the
  screen.
- **GL state:** the scissor test, colour mask and clear colour are kept from the game's calls instead of asked of the
  driver.
- **Loader:** the game is mapped at its own addresses. Its 516 static initializers run, and 558 of its 581 imports have
  a shim.

### Loading and speed

Same picture and same rules, so these stay on under the Mac preset.

- **Textures** (`FAST_PVRTC`): decoding 13.1 s -> 0.92 s on the way to a race and 350 ms -> 52 ms to the main menu, byte
  for byte as the game does it. The longest frame of the menu load goes from 0.25 s to 0.12 s.
- **Load screens** (`FAST_LOAD`): race load 3.95 s -> 2.70 s, menu load at start-up 2.40 s -> 1.38 s.
- **GPU buffers** (`STATIC_VBO`, `STREAM_VBO`): with NVIDIA's threaded optimization, an uncapped race on an RTX 3050 Ti
  goes from 219-220 to 267-280 fps.
- **Shaders on disk** (`SHADER_CACHE`): 54 programs load in about 7 ms instead of 16 ms.
- **Missing files** (`FILE_MISS_CACHE`): 5161 -> 1658 failed opens to the main menu.
- **Frame pacing** (`PRECISE_WAIT`): 19.3% -> 15.0% of a CPU core in the main menu, same frame times.
- **File and memory calls** (`FAST_FTELL`, `FAST_FSEEK`, `FAST_MEMMOVE`): answered without asking the system each time.

### Bugs in the original game

- **Gears shifting by themselves in drag races:** the game loses a key's release when the press and the release arrive
  in the same update. A quick tap of shift-up went from 1st to 6th in about a second. The port holds the release for one
  frame. No key; on under the Mac preset, because it changes no rule.

### High frame rates

`HIGH_FPS_PHYSICS` removes the 30 fps limit, and `FRAME_RATE` sets the rate (60 by default, 30-240, or the monitor's).
Code written for 33 ms frames keeps the speed it has at 30. Off under the Mac preset.

- **Physics:** falls and jumps, the wheels' pull, steering, wall hits, the springs, the body's sway, and traction
  control under nitro. Unscaled, a wall scrape at 120 fps drove the front springs to about 30 times their peak at 30
  fps.
- **Timing:** gear changes (264 ms), slow motion after a takedown, the replay's record, particles, skid marks, the drift
  score, the AI's steering and the engine sound, other players' cars included.
- **Race camera:** turn, field of view, slide lean, push away from walls and swing.
- **Cutscenes:** the cars' wheels in the career's closing cutscene, which disappeared at 60.
- **Unchanged:** the HUD and menus, screen shake, the garage's turning car and a swinging decoration.

### Graphics and display

- **Anti-aliasing** (`MSAA`) and **texture filtering** (`ANISOTROPIC_FILTERING`): see the defaults above. Off under the
  Mac preset.
- **GPU profile** (`GPU_PROFILE`): Direct3D 11's unified-memory report on Windows, the PCI slot and the renderer's name
  on Linux. A number you set for `MSAA` or `ANISOTROPIC_FILTERING` wins.
- **Display scale** (`DPI_AWARE`, Windows): real screen pixels on every monitor, at any display scale.
- **Background** (`BACKGROUND_THROTTLE`): nothing is shown while minimized. Off under the Mac preset.
- **Port settings:** `SCREEN_WIDTH`, `SCREEN_HEIGHT`, `SWAP_INTERVAL`, `NO_AUDIO`, `AUDIO_FRAMES`, `NO_INTRO`,
  `SHOW_CURSOR`.
- **Icon:** `tools/icns2ico.py` makes `app.ico` from the Mac icon, 16 to 256 px.

### Gameplay and controls

- **No fake gear change** (`NO_FAKE_SHIFT`): the Mac game plays a gear-change sound and jolts the car every 6-7 s in top
  gear, though the gearbox does nothing. Off under the Mac preset. The engine sound in top gear is now:
  - **Flat road:** the real rpm, eased off below the rev limiter.
  - **Nitro:** the game's own sound, and for 1.5 s after.
  - **Downhill steeper than 4 %:** the real rpm, so the limiter plays past the flat top speed.
  - **In the air for more than 0.25 s** (any gear): revs to the limiter.
  - **Drag races:** the real rpm, as in the Mac game.
- **Speedometer** (`SPEEDOMETER`): the Mac game shows the speed nowhere and the gear only in a drag race. The port
  draws the speed (km/h, or mph with 2) and the gear (R, N, 1-6) at the bottom-right while the player drives, with the
  game's font and the drag race's gear disc. It is hidden before GO, in the pause menu and after the finish. In a drag
  race only the speed is added. Off under the Mac preset.
- **Pad in a race** (`MODERN_PAD_CONTROLS`): RT gas, LT brake, A nitro, X gear down, B gear up, Y camera, LB look back,
  RB Rewind, left stick or d-pad steering, Start pause. One press of X or B is one gear. Off under the Mac preset.
  - **Look back:** the rear view while LB is held. Letting go brings back the camera used before; the Mac game always
    goes back to the near one.
  - **Rewind:** RB starts it while driving, by the game's rules: 3 a race, after 3.1 s of driving. LB then goes back in
    time, RB forward, and A or a new press of RT drives on. Buttons held when it opens count after they are let go, so
    the gas does not end it at once.
- **Pad in the menus** (`MODERN_PAD_CONTROLS`): the Mac game's menus take no pad. The d-pad or left stick now goes from
  button to button, the right stick moves the pointer, A clicks and B goes back. The pointer glides to the next button
  in 0.12 s at any frame rate; A during the glide clicks that button, and the mouse or the right stick stops the glide.
- **Gamepads:** any pad SDL3 supports. A pad button skips the logo movie (off under the Mac preset).

### Settings in the game

- **Pages:** Options > Video Menu and Options > GamePatch use the game's own widgets, font and sounds. The pointer,
  arrow keys, Enter, Delete, Backspace, Esc and a pad work.
- **Live changes:** a change applies without a restart and is saved to `FastFive.ini`. `SHADER_CACHE` applies from the
  next shader. A key set by a `FASTFIVE_<KEY>` variable shows `(Env)` and is locked.
- **Accept:** a new resolution or full-screen mode reloads the menu (about 1 s) and opens Options. With neither changed
  it opens Options at once.
- **Frame Rate** shows `30 FPS (Locked)` while `HIGH_FPS_PHYSICS` is off.
- **Mac preset:** the Video Menu has only the game's two rows and GamePatch only Original Mac. The main menu shows More
  games! and Gameloft LIVE!, and Online and LAN Racing say "No Internet connection". Original Mac switches all of these
  at once.
- **`HIDE_ONLINE_MENUS`:** hides More games! and Gameloft LIVE!, which only led to "No Internet connection". The info
  button stays.
- **Old key name:** `FPS_UNLOCK` is read as `HIGH_FPS_PHYSICS`, and the file's line is renamed at the next start.

### Multiplayer

- **LAN Racing:** the game's own local-network mode on real sockets.
- **Online Racing:** the Lobbies page replaces Gameloft LIVE. It has open public rooms, Join, Create Lobby (Public Room,
  or Private Room with a 6-character code), Private Code, Name and Refresh. The list refreshes every 10 s.
- **One-step Join:** a guest goes straight into the host's lobby. The PCs connect to each other with no port forwarding.
- **Room size:** the race setup's Slots, 2 to 10 players.
- **Money** (`MULTIPLAYER_CASH`): the Mac game pays nothing after a LAN or Online race. The host and the guests now earn
  the race's points plus 10000, 6000 or 4000 for 1st, 2nd or 3rd place (a quarter in a drag race), saved at the finish.
  Off under the Mac preset.
- **After an Online race:** the results page leads back to the Online room, or to the Lobbies page if the room closed.
  Previously, it returned to the LAN Racing menu. LAN races still return to LAN Racing.
- **Waiting for the host:** the guest's list searches again every 3 s, so the guest joins as soon as the host's race is
  up.
- **Leaving:** BACK returns to the Lobbies page. Closing the game while hosting closes the room at once. After a crash
  it leaves the list 45 s after its last heartbeat.
- **Rooms server:** a Cloudflare Worker in `cloud/fastfive-rooms`. Heartbeats go out every 8 s in an empty room, every
  20 s with players, and at once on a change.
- **Reach:** the game's sockets reach only the local network and the room's players. Host names are not looked up for the
  game.

### Log, privacy and builds

- **Log** (`LOG`): folders appear as `%USERPROFILE%` (`$HOME`), `%EXE%` and `%APP%`.
- **Long frames** (`SPIKE_MS`, off by default): logs each frame longer than the value.
- **Crash dump:** a message box names the reason. `cache/FastFive.dmp` has every folder, environment value and the
  computer's name blanked.
- **Builds:** Windows and Linux (32-bit x86) from one source, with no warnings and no local path in any build.
