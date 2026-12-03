# Changelog

Everything the port does, by the part that does it. It runs version 1.0.0 of the Mac game. The game is not included and
is never changed on disk; every item below happens in memory.

- **The loader** (`host/core`) loads the Mac game and runs it.
- **The macOS wrapper** (`host/shims`) replaces the macOS libraries the game imports. Neither layer contains
  game-specific code.
- **The game layer** (`host/games/fastfive`) holds what is specific to Fast Five.

Every setting named here is a key in `savegame/FastFive.ini`. [`FIXES.txt`](FIXES.txt) explains each in plain words, and
[`docs/NOTES.md`](docs/NOTES.md) has the technical detail.

## The loader

- **Runs the Mac game as it is.** There is no CPU emulation. The non-PIE i386 Mach-O is mapped at its own addresses
  (`__TEXT` 0x1000-0x989000, the last segment ending at 0xc6c000). The Windows exe is based at 0x10000 and reserves the
  range; the Linux program is linked at 0x08048000 and maps it at start.
- **The low range.** Code below 0x127bd runs from a copy at 0xc70000, because Windows maps nothing below 0x10000. All
  44961 patches are checked byte for byte at load. `tools/genlow.py` makes the table, `fastfive_patch.bin`, which
  refuses another build of the game.
- **Imports.** 5505 bind slots are written; 558 of 581 imports have a shim. A missing function stops with a message that
  names it.
- **Start-up.** The game's 516 static initializers run in order, then its `main()`.
- **Faults.** Every fatal error writes a crash dump, closes the log and shows a message box with the reason. Exit codes:
  1 start failed, 3 missing import, 4 missing data or internal error, 5 C++ runtime, 6 bad memory access, 7 missing
  Objective-C message, 8 Objective-C exception, 9 other, 10 window or OpenGL.
- **Crash dump.** `cache/FastFive.dmp`: a minidump on Windows, an ELF core file on Linux. Hidden folders, environment
  values and the computer's name are blanked. A dump that cannot be cleaned is deleted.
- **Log.** `cache/FastFive.log` writes folders as `%USERPROFILE%` (`$HOME`), `%EXE%` and `%APP%`. `LOG=0` turns off the
  log and the dump. `SPIKE_MS` logs each longer frame, at most 10 lines a second.
- **Settings file.** Written on the first start with each key's default and help. An older file gets its missing keys at
  its end. `FASTFIVE_<KEY>` overrides a key; `ORIGINAL_MAC_EXPERIENCE=1` overrides both.
- **Port settings:** `SCREEN_WIDTH` and `SCREEN_HEIGHT` (blank = 1280x720), `SWAP_INTERVAL` (blank = 0), `NO_AUDIO`,
  `AUDIO_FRAMES` (blank = 256), `NO_INTRO`, `SHOW_CURSOR`, `BACKGROUND_THROTTLE`, `BACKGROUND_FPS`, `MINIMIZED_FPS`. Dev
  and plain builds add `[Diagnostics]` traces (`GL_TRACE`, `INPUT_TRACE`, `FOPEN_TRACE`, `VBO_TRACE`).
- **Display scale** (`DPI_AWARE`, Windows): per-monitor v2 awareness, set before any window.
- **System calls** go through `core/platform.h` (`platform_win32.c`, `platform_linux.c`).

## The macOS wrapper

### Libraries

- **C library:** stdio, files, time (the Mac's 32-bit `time_t`), the Mac's `rand` (`RAND_MAX` 0x7fffffff), 32-bit
  `wchar_t` functions, pthreads over Windows threads, `sysctlbyname("hw.machine")` answered as `x86_64`, CC_MD5.
- **C++ runtime:** libstdc++ 4.2's copy-on-write `std::string` and `std::wstring`, `std::ostringstream` with the
  real vtable and VTT shapes the game's inlined code expects (virtual base at +0x2c), `wstringstream`, `fstream`,
  red-black tree and list helpers, exceptions.
- **Objective-C 1.0 runtime:** the game's 12 classes, categories, `.cxx_construct`, the Cocoa superclass walk for class
  and super messages, `objc_setProperty`, and the dispatcher `objc_msgSend` (plus `_fpret` and `Super`) in assembly.
- **Foundation, AppKit, Cocoa:** `NSApplication` and the app delegate made by hand (no nib), a real run loop with
  `NSTimer`s, deferred selectors and notifications, `NSString`, `NSData`, arrays, dictionaries, `NSBundle`,
  `NSFileManager`, `NSUserDefaults`, `NSPasteboard` (the system clipboard), `NSEvent`, `NSWindow` and `NSAlert`.
- **CoreGraphics:** display modes, in the order the saved resolution indexes, and screen size.
- **Sockets:** real ones (see [Network](#network)); every call fails as offline with `MULTIPLAYER=0`.
- **Gameloft's web pages:** `-[FastFiveAppDelegate openIGP:]` and `-openGlLive:` are answered by the port, which has
  no WebView; the game goes on as if the page had been closed.

### Window and graphics

- **Window:** an SDL3 window and OpenGL context behind the game's `NSOpenGLContext`. Alt+Enter switches full screen.
- **Full screen (Windows):** a borderless window placed with `SetWindowPos(HWND_NOTOPMOST)` at
  `monitor_w x (monitor_h + 1)`, so Windows' volume display can show. The picture fills the top
  `monitor_w x monitor_h`. Linux keeps SDL's full screen.
- **Display mode at the start:** the game's check for its own save looks in `savegame/`, so the resolution and the
  full-screen or windowed choice are used at the next start. Going from a window to full screen fills the monitor.
- **Screen:** the game's framebuffer 0 is an FBO at its own resolution, scaled with black bars into the window.
- **Pacer:** the Mac's vsync becomes a frame pacer at `FRAME_RATE`. The game's 120 Hz frame timer ticks at least as
  often.
  - `PRECISE_WAIT`: sleeps on a high-resolution waitable timer (`nanosleep` on Linux) to a learnt margin before the
    deadline, then spins only that margin.
  - `BACKGROUND_THROTTLE`: at least 1000 / `BACKGROUND_FPS` ms a frame without the focus, and 1000 / `MINIMIZED_FPS` ms
    minimized. Off under the Mac preset.
- **GL imports:** thunks turn the game's cdecl calls into the driver's stdcall ones on Windows. Linux calls the driver
  directly.
- **Shaders:** text after `#endif` is removed and `GL_ES` is renamed `GLES_`.
- **GL state:** the scissor test, colour mask and clear colour come from the game's calls, not from the driver.
- **`STREAM_VBO`:** vertices drawn from the game's memory go through a 4 MB ring buffer.
- **`MSAA`, `ANISOTROPIC_FILTERING`:** the game's FBOs with colour and depth get a multisampled twin. Mipmapped textures
  get N-times anisotropic and trilinear filtering.
- **`GPU_PROFILE`:** picks the `auto` values of `MSAA` (2 / 4) and `ANISOTROPIC_FILTERING` (4 / 16). Windows reads
  Direct3D 11's `UnifiedMemoryArchitecture`; Linux reads the PCI bus in `/sys/class/drm`; otherwise the renderer's name
  decides.
- **Display scale:** a window moved to another scale is resized to the game's size in pixels.

### Sound

- The game's CoreAudio render callback runs on a thread of its own into an SDL3 stream on the default device
  (256-frame slices, about 93 ms queued), and follows a change of the default device.
- The logo movie plays through Media Foundation on Windows and the system's `ffmpeg` on Linux, its sound on a second
  stream.

### Input

- **Keyboard and mouse:** SDL3's events become Cocoa events with Mac key codes, characters and modifier flags; the
  mouse is mapped into the game's pixels. A key message with only a key code (pad-to-key mappers, the on-screen
  keyboard) gets its scan code first.
- **Key taps:** a key released in the frame it was pressed in is held for one frame (see the game layer).
- **The key window:** a minimize sends the app delegate `windowDidResignKey:` and a restore with the focus
  `windowDidBecomeKey:`, once each, as a Mac window sent to the Dock and back does; SDL reports neither as a focus
  change. The game pauses in the first.
- **Volume and media keys** (Windows): the keys 0xA6-0xB7 go straight to `DefWindowProcW`, which turns them into the
  system's own volume and media commands, and never to SDL or the game.
- **Gamepads:** the game's SDL 1.3 joystick calls over SDL3's gamepad API, any pad SDL knows, in the game's layout,
  with XInput's dead zones on Xbox pads.

### File speed

- `FAST_FTELL` and `FAST_FSEEK` (Windows): `ftell` from a kept position and seeks inside a 64 KB read buffer, as the
  Mac's C library does. Linux's C library already does both.
- `FAST_MEMMOVE`: the game's overlapping backward copies with SSE2.
- `SHADER_CACHE` (`shims/shadercache.c`): each linked program is kept as the driver's binary in
  `savegame/shadercache.bin`, keyed by its shaders' sources, attribute bindings and the driver. A refused binary is
  linked and stored again. It can be switched while the game runs. On under the Mac preset.
- `FILE_MISS_CACHE`: a failed read-only open inside the bundle is remembered, and each folder of the bundle is listed
  once. An open for writing inside the bundle clears both.

### Network

- **Sockets** (`shims/shimsnet.c`): IPv4 UDP and TCP over Winsock 2 or POSIX, with the Mac's structures and errno
  numbers. They reach only the local network and the room's players. Names are not looked up. `gethostname` answers
  `PLAYER_NAME`.
- **Reachability** (`shims/shimsappkit.c`): 169.254.0.0 reports `Reachable` and `IsDirect` with `MULTIPLAYER` on.
- **The Online tunnel** (`shims/p2p.c`): an RFC 5389 STUN client, the rooms server's REST calls over WinHTTP or libcurl
  (loaded at run time), and UDP hole punching to up to 9 peers. Players appear to the game as 10.254.254.n.
  - `p2p_set_max_players` (2-10) turns away guests past the room size.
  - Heartbeats: every 8 s while waiting, 20 s with players, at once on a change.
  - `p2p_shutdown` (Alt+F4, close box, Quit) says bye and closes the room, with a 2 s limit.

### Linux

- `shims/compat.h` gives the shims the few Win32 calls they use, over pthreads, `clock_gettime`, `stat` and
  `/proc/self/maps`. Display modes, the clipboard and the run loop's wait come from SDL3, the GPU's vendor from
  `/sys/class/drm`, and the window's icon from the program itself.

## The game layer

### Options

- The keys, help texts and Mac preset are in `games/fastfive/settings.c`.
- **GamePatch page** (`games/fastfive/gamepatch.c`): the game's Video Menu page built a second time as page 96, with eight
  rows and Default. A sixth Options entry opens it. Under the Mac preset only Original Mac is shown.
- **Video Menu rows** (`games/fastfive/videomenu.c`, `menuui.c`): GPU, `MSAA`, `ANISOTROPIC_FILTERING`, `FRAME_RATE` and
  `SWAP_INTERVAL`, built from the game's arrow and text widgets.
  - **Layout:** seven rows fit. Under the Mac preset the port's rows are hidden and the game's widgets go back to their
    own places (`mu_layout_save`, `mu_layout_apply`).
  - **Keys:** the arrow button's click query (vtable 0x992c08, slot `+0x90`) is hooked, so Left / Right and Enter work
    the game's own arrows and Accept.
  - **Accept:** with nothing changed, the game's Back is clicked instead, with no reload.
  - **New size or display mode:** the game's reset (0x1fc6c6, called at 0x1fded4) rebuilds the menu. The port then
    answers "Click to continue" (0x2a998c) and opens Options (page 11).
  - **`30 FPS (Locked)`:** shown while `HIGH_FPS_PHYSICS` is off.
  - **GPU row:** shows `fastfive_gpu_name()` (`shims/gpuprofile.c`).
- **Saving:** each change goes through `fastfive_config_set` (`core/config.c`), which writes the file and calls the
  reload hooks. A key set by an environment variable shows `(Env)` and is locked.
- **`HIDE_ONLINE_MENUS`** (`games/fastfive/gamepatch.c`): More games! (menu `+0x70`) and Gameloft LIVE! (`+0x74`) are
  hidden and disabled. Off under the Mac preset.
- **Old key name:** `core/config.c` reads `FPS_UNLOCK` as `HIGH_FPS_PHYSICS` and rewrites the file's line at the next
  start.
- **Live changes:**
  - `HIGH_FPS_PHYSICS` and `NO_FAKE_SHIFT` put their patches in or take them out between frames.
  - `FRAME_RATE` resets the pacer, the frame timer and the swap interval; `SWAP_INTERVAL` sets the swap interval.
  - `SHADER_CACHE` switches the cache from the next shader (`fastfive_sc_set_enabled`).
  - `MSAA` makes new twins after the frame; `ANISOTROPIC_FILTERING` sets every mipmapped texture again.
  - The Mac preset switches both ways.

### Multiplayer

- **Lobbies page** (`games/fastfive/multiplayer.c`): Online Racing's page and state changes (0x2c413d, 0x2c4128,
  0x2c4151) open page 0x62 instead. It is built by the game's Join page builder (case 0x2a of 0x36d3f6), and its list
  (0x33cc76) holds the rooms from `GET /rooms`. It refreshes every 10 s while it is shown.
- **Name** edits `PLAYER_NAME`. While the page is open, Esc goes back one step (`fastfive_input_capture_escape`).
- **Into the race:** a public host goes to the race setup (page 0x29, state 9) at once, a private host once a player has
  connected. A guest is joined to the host's race as soon as it is in the game's list (0x39cc76, 0x3a0e56, page 0x25,
  state 0xb).
- **Room size:** the Slots choice (menu `+0x640`, item + 2), read each frame while hosting.
- **Money** (`MULTIPLAYER_CASH`): the five calls of the multiplayer finish code (0x2b3f32) that open the results page
  (0x2b40fb, 0x2b4407, 0x2b46c8, 0x2b47ec, 0x2b4933) also pay the local player through the game's 0x40e726 and save the
  profile (0x2f70ae).
- **After an Online race:** the results page leads back through the menu's load to LAN's page 0x27 (the flag behind
  0x989830). From there the port opens the race setup (host) or the race list (guest) while the room is up, or the
  Lobbies page. LAN races keep the game's own way back.
- **Race list:** while a guest waits for the host, the game's Refresh (0x39f534, 0x39f680) runs every 3 s.
- **Leaving:** the multiplayer or main menu ends the session. Back on LAN's page 0x27 from an online session, the port
  takes that page's own BACK (page -1, 0x2d1452 to state 7) and opens page 0x62.
- **Default rooms server:** `https://fastfive-rooms.adriansyah101.workers.dev`. A blank `LOBBY_URL=` is set to it at
  start-up; another address, or `FASTFIVE_LOBBY_URL`, is kept.
- **The other cars' engine sound:** the steps at 0x488e94 and 0x488efe are scaled by the frame (`highfpsphysics.c`).

### Port fixes

- Thread stacks (2 MB committed up front), the web-page skip, the shader text, `hw.machine`, the pause on minimizing,
  the volume keys, the full-screen window and the display mode at the start (see the parts above): on under every
  setting, no key.

### Original-game bugs fixed

- **Key taps** (no key, on under every setting): the game flags a press only when the key is not held (`0x2180f2`) and a
  release only when it is, then merges both once per update (`0x277c96` -> `0x217fca`). A press and release in the same
  update lose the release, and the manual gearbox (`0x2134f8`) keeps shifting. The port holds such a release for the
  next frame.

### Loading

- **`FAST_LOAD`:** between frames the port reads the game's state (`GS_Race_Load` +0x20, `GS_MenuMain_Load` +0xd) and
  skips the 60 Hz wait while its loader works, keeping the load icon's pace.
- **`FAST_PVRTC`:** a jump at the game's PVRTC decoder (`0x7c9a60`) to the port's, on up to 8 threads, with the same
  bytes out. Power-of-2 pictures are decoded in bands of 4 rows with SSE2: 350-380 ms -> 51-54 ms to the main menu.

### High frame rates

- **`HIGH_FPS_PHYSICS`:** the wait in the game's update (`0x1fdde0`, its 33 at `0x1fe152`) becomes 1 ms, so the pacer
  sets the rate. The shares are set each frame from that frame's own time by a wrapper on the world's update
  (`0x277c96`).
  - Per-frame filters get what 33 ms of them comes to in the frame's time: engine rpm (`0x3e8468`), the camera's
    direction and angle (`0x41a4a2`, `0x41bce4`), the body's sway (`0x428686`), the steering's return and filter
    (`0x2123e6`, `0x2143ca`), two ramps of 0.025 a frame, traction control (`0x2117f2`) and the AI's steering
    (`0x414ec4`).
  - The wheels' height (`0x3ed880`): its 0.03 s floor scales with the frame, and its speed on the ground keeps a share
    of the old one.
  - The wheels' force (`0x3e998a`), wall hits (`0x3f187c`, `0x3f263e`, `0x3f3f8a`) and the springs (`0x3f54ae`) scale
    with the frame, and so do the 32 spring kicks of 10 a frame in the wall and car hits.
  - Slow motion's clocks (`0x2d8238`, the world's time and the replay's record `0x2ff07a`) gain `(int)(scale * 33)`
    per 33 ms, as at 30; a gear change lasts 264 ms.
  - The engine sound's top-gear cycle (`0x4880e2`) and its idle before the start (`0x3e7c30`).
  - Particles (`0x4b967e`, `0x4b8b48`) and skid marks (`0x26c17e`) run once per 33 ms of frames.
  - The drift score (`0x43d2ae`) gains what a 33 ms frame gives, with the fraction carried.
  - The race camera (`0x41bce4`): its turn (`+0x50`), field of view (`+0x90`), slide lean (`+0x200`), wall push
    (`+0x1c0`, `+0x1cc`) and swing (`+0x1f4`, `+0x240`).
  - The closing cutscene's wheel spin (call at `0x284950`) keeps its last value when a 0 ms frame would make it NaN.
- **`FRAME_RATE`:** 30-240, or the monitor's rate; needs `HIGH_FPS_PHYSICS`.

### Speed

- **`STATIC_VBO`:** the game's `CBuffer`s with usage 4 are drawn from client memory; those that stay unchanged are moved
  into GL buffer objects, and a map or new data puts them back.

### Graphics enhancements

- `MSAA` and `ANISOTROPIC_FILTERING` (in the wrapper, above), off under the Mac preset; their `auto` by
  `GPU_PROFILE`, which the preset leaves as set.

### Gameplay

- **`NO_FAKE_SHIFT`:** three sites in the engine sound (`0x4880e2`), bytes checked first.
  - The rpm call at `0x488a36` goes to the port. The race type call at `0x488b02` answers 5 (drag) in top gear without
    nitro, which skips the fake shift. The jolt flag's store at `0x488c0a` becomes `nop`s.
  - **Flat road, top gear:** rpm eased from word 0x150 - 500 toward word 0x150 - 100, so the pitch stays under `hi`
    (race `+0x1d4`), where the limiter sample of the engine mixer (`0x20178a`) starts.
  - **Nitro:** the game's own cycle, held 1.5 s after.
  - **Downhill over 4 %** (held 1.5 s): the real rpm.
  - **Fewer than two wheels down for 0.25 s** (any gear): rpm rises to word 0x14f at 10000 rpm/s.
- **`SPEEDOMETER`** (`games/fastfive/speedometer.c`): the race HUD's draw call at `0x28759d` (0x35072a, in the driving
  part of `GS_Race`) goes to the port, which draws after the HUD.
  - **Values:** the local car (`0x2d7912(-1)`), its body `+0x64`: gear `+0x77c` (-1 N, 0 R), speed `+0x794` in km/h.
  - **Drawing:** the game's text call `0x2dd8ec` with `menu_font_medium` and `menu_font_sm`, scaled as the HUD's texts
    are, and frame 0x1d of `interface.bsprite` (the drag race's gear disc) through `0x2e0bb4`.
  - **Hidden:** before GO (race clock `car+0x1094` at 0), after the finish (`car+0x16b8`), and when the top state is
    not `GS_Race`. Drag races (type 5) get the speed only.

### Controls

- **`MODERN_PAD_CONTROLS`, race** (`games/fastfive/padnav.c`): the call at 0x1fddd4 of the game's pad mapping (0x1fcc2c)
  goes to the port, which puts its own table over the profile's (`+0x19c`, 14 actions) for that call only, so the saved
  mapping stays. Start counts as Back (pause), diagonals of the d-pad steer, and the two gear buttons last one frame.
  - **LB, look back:** in the driving state (id 0x34) the port sets the camera (0x2834d4) to 0x11 while LB is held and
    to the camera used before on release. Elsewhere LB sets the game's own look-back bit.
  - **RB, Rewind:** the game's key is bit 0x40, taken on release and only when no other bit is released with it
    (0x29129c). RB sends it for one frame, longer while another button is being let go. Gas, LB, RB, A and the d-pad
    held at the start of a Rewind are ignored until released; A and RB at the start of a crash, A when the race returns.
- **`MODERN_PAD_CONTROLS`, menus:** the port lists the clickable widgets of the top page (the page's children and its
  slot containers, page `+0x40`), moves the game's pointer to the next one and sends the click or Esc through
  `shims/shimsinput.c` (`fastfive_input_post_pointer`, `fastfive_input_post_key`). The pointer takes 120 ms to the next
  widget (cubic ease-out, by the frame's time). The focus changes at once: A ends the glide on its button, a new
  direction starts from where the pointer is, and the mouse or the right stick stops it.
- **`MODERN_PAD_CONTROLS`, port pages:** the pointer also glides to the picked row's arrow on Video Menu and GamePatch
  and to the picked room on Lobbies.
- **Lobbies page:** the pointer follows the focused button, and Create Lobby's first choice is focused.
- A pad button skips the logo movie, as Esc, Enter, Space and a click already do in the game (off under the Mac
  preset).

### Menus and cutscenes

- The debrief's offer of Gameloft's web page is skipped. `HIDE_ONLINE_MENUS` hides More games! and Gameloft LIVE!. The
  closing cutscene's wheels are kept at high frame rates.

### Unchanged at high frame rates

- The HUD and menus, screen shake (`0x4199c8`, `0x41a28a`), the garage's turning filter (`0x29afa8`) and a swinging
  decoration (`0x43166c`).

## Builds and tools

- **The rooms server** (`cloud/fastfive-rooms`): a Cloudflare Worker (`src/index.js`) with one D1 table (`schema.sql`).
  Rooms hold 2-10 players and up to 9 waiting guests, with a 45 s TTL and a cron purge every 15 min. An unchanged
  heartbeat writes nothing, and the list is cached for 3 s. `test/local.mjs` runs its checks and serves it locally.
- **Tunnel test:** `tools/p2ptest/` runs the tunnel against the rooms server and a local STUN server.
- **CMake** (`host/CMakeLists.txt`, `host/CMakePresets.json`): one source for 32-bit Windows (MSYS2 mingw-w64 i686)
  and 32-bit Linux (`gcc -m32`). `host/build.ps1` and `host/linux/build.sh` wrap it.
- **Build kinds:** plain (`-g`, console), dev (every diagnostic, stripped) and release (no console, no diagnostics,
  stripped; `FASTFIVE_RELEASE`). `games/template` builds the loader and wrapper with no FastFive code.
- **Checks:** `-Wall -Wextra -Wshadow -Wredundant-decls -Wunused-macros` with no warnings; `-ffile-prefix-map` on
  every build, so no build holds the folder it was built in. The source has no comments; numbers from the game and
  the Mac's ABI are named constants.
- **Names:** every host function, variable, macro and build variable carries `fastfive_` / `FASTFIVE_`; environment
  variables are `FASTFIVE_<KEY>`; the patch table is `fastfive_patch.bin` (it starts with `FASTFIVE`); the Windows
  link script is `core/fastfive.ld`, which puts the game's range in the `.gameimg` section; the shader cache file
  starts with `GLSC`.
- **Tools:** `icns2ico.py` (`app.ico`), `genlow.py` (the patch table, with Capstone), `get_sdl3.ps1` (SDL 3.4.20,
  checked by hash), `machoinfo.py`, `objc1dump.py`, `imports_by_lib.py`, `initreach.py`, `callers.py`, `disasm.py`,
  `findsym.py`, `codeprobe.py`, `lowcode.py`, `icns2png.py`, and `ghidra/DecompAt.java` for headless decompiling.
  `genlink.py` and `checklink.py` make and check the link table of an earlier approach that moved the image to another
  base; the build no longer uses them.
- **Test aids (dev builds only):** `FASTFIVE_TEST_FATAL=1..4` (the error box and dump), `FASTFIVE_PAD_TEST` (a virtual
  pad), `FASTFIVE_PVRTC_VERIFY` and `FASTFIVE_PVRTC_SELFTEST` (the decoder against the game's), `FASTFIVE_DUMP_FRAME`,
  the input, GL, file and buffer traces, and the `--verify-only`, `--run-init` and `--run-main` modes.
