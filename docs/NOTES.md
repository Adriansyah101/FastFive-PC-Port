# Fast Five PC Port: technical notes

The reference behind the [README](../README.md): how the loader and the shims run the Mac game, the settings and the
preset, the source layout, the ABI rules, and one numbered item per fix, enhancement, audit and open question.
[`FIXES.txt`](../FIXES.txt) and the source cite the items as "notes item N"; the numbers do not change.

The game: Fast Five for Mac, version 1.0.0 (`CFBundleShortVersionString` and `CFBundleVersion`; bundle id
`com.gameloft.fastfivemac`, `LSMinimumSystemVersion` 10.6.6). Its `FastFive.app/Contents/MacOS/FastFive` is a non-PIE
i386 Mach-O of 12,180,528 bytes, SHA-1 `bfe44cf1f724ff1db7c9dc8f438b14b3bab7fb67`, entry 0x1f99b4, 5 segments, 33
sections, 5368 symbols, 22 dylibs. Its local symbols are stripped. Addresses below are the game's own (it never slides).

**Contents:** [How it works](#how-it-works) • [Running and settings](#running-and-settings) • [Source
layout](#source-layout) • [Shim coverage and ABI notes](#shim-coverage-and-abi-notes) • [Every key's
history](#every-keys-history) • [Fix, enhancement and investigation log](#fix-enhancement-and-investigation-log)

## How it works

### Address layout

| Range | What |
|---|---|
| 0x00001000-0x00989000 | `__TEXT` (code) |
| ..0x00a9e000 | `__DATA` |
| ..0x00aa0000 | `__OBJC` |
| ..0x00c6c000 | `__LINKEDIT`, the last segment (`FASTFIVE_MACHO_END`) |
| 0x00c70000 (+0x20000) | the copy of the low range (`FASTFIVE_LOWCOPY_BASE`) |
| 0x00c90000 (+0x8000) | the host's import thunks |
| 0x00c98000 (+0x8000) | no-access stand-ins for missing data imports |
| ..0x00d00000 | end of the reserved range |

On Windows the exe is based at 0x10000 with no relocations (`--image-base 0x10000`, `--disable-dynamicbase`), and its
first section (`core/reserve.S`, `core/fastfive.ld`) covers the game's range, so nothing else can be mapped there. On
Linux the program is linked at 0x08048000, above the range, and maps the range when it starts. The values are in
`games/fastfive/layout.h`.

### The low range

The code below 0x127bd cannot run at its own address: nothing may be mapped below 0x10000 on Windows, and the exe's
header page owns 0x10000-0x11000. That code (0x1000-0x127bd) runs from a copy at 0xc70000. `tools/genlow.py` finds every
branch into and out of the range with Capstone and writes `fastfive_patch.bin`: 44961 patches. The local symbols are
stripped, so the first named function past 0x11000 is 2 MB in; genlow ends the range at a called function after a
terminator instead. The table records the binary's size and a CRC32 of its `__TEXT`, and the loader refuses a table made
for another binary. Each patch is checked byte for byte before it is written. A stray jump into the range faults, and
the fault handler (`core/veh.c` on Windows, `core/fault_linux.c` on Linux, shared logic in `core/fault.c`) moves it into
the copy.

### Bind slots and initializers

The loader reads the dyld bind opcode streams (`core/macho.c`) and writes all 5505 bind slots for the 581 imported
symbols. 558 have a shim; the other 23 are weak and bound to NULL (item 41). The rebase information is present and
ignored, as the image never slides. The weak binds already point at the game's own definitions (14968 checked). Then
the game's 516 static initializers run in order (`core/runinit.c`), and `main()` (found through crt1's `start`,
0x1f9af6).

### Objective-C 1.0

The game has 12 Objective-C classes of its own (`FastFiveAppDelegate`, `CustomWindow`, `EAGLView`, `VideoView` and
others). `shims/shimsobjc.c` registers them from the `__OBJC` segment with their categories, runs `.cxx_construct`,
and walks the Cocoa superclass chain for class and super messages. `objc_msgSend`, `objc_msgSend_fpret` and
`objc_msgSendSuper` are in assembly (`shims/shimsobjc.S`); a message no class answers stops the game with exit code 7
and names the class and selector. Cocoa classes the game only instantiates are fake classes with the methods it sends.

### Foundation, AppKit and Cocoa

There is no nib: `shims/shimsappkit.c` makes `NSApp` and the `FastFiveAppDelegate` by hand, sends
`-applicationDidFinishLaunching:` and runs a real run loop: input, `-applicationWillUpdate:` (where the game checks
its full-screen toggle), deferred selectors and the due `NSTimer`s. The game's frame is an `NSTimer` that calls
`-[EAGLView drawView]` at 120 Hz. `shims/shimsfnd.c` and `shimsfnd2.c` hold `NSString`, `NSData`, arrays,
dictionaries, `NSBundle` (pointed at the real `.app`), `NSFileManager`, `NSUserDefaults` (the game keeps its own
settings in `profile1.sav`), `NSNotificationCenter`, `NSEvent`, `NSWindow`, `NSPasteboard` and `NSAlert`. Quitting:
`performClose:` or the close box -> `windowWillClose:` -> `applicationWillTerminate:` -> exit.

### The C++ runtime

The game was built against libstdc++ 4.2. `shims/shimsstr.c` holds its copy-on-write `std::string` and `std::wstring`
(4-byte `wchar_t`); `shims/shimsstream.c` holds `std::ostringstream` with the real vtable and VTT shapes, because the
game inlines its constructors and writes their vtable pointers itself (virtual base at +0x2c), plus `wstringstream` and
`fstream` (SlimXml's save and load). `FASTFIVE_STRINGBUF_VTABLE_SLOT` (0x98a464) is the non-lazy slot of the game's own
`basic_stringbuf<char, ..., glitch::SAllocator>` vtable. `shims/shimscxx.c` has the ABI support: exceptions,
`ios_base::Init`, the `__throw_*` reporters, nothrow `new` and `delete`, and the red-black tree and list helpers.

### Rendering

The game draws through `NSOpenGLContext` into its `EAGLView`. `shims/shimsgl.c` makes an SDL3 window and context the
first time a context is made, with the pixel format `ChoosePixelFormat` gives for 32-bit colour, 24-bit depth and
8-bit stencil (SDL copies it from a hidden window), and binds the game's 107 GL imports. They are cdecl on the Mac and
stdcall in `opengl32` on Windows, so each goes through a thunk; on Linux they go straight to the driver. The game's
framebuffer 0 is an FBO at its own resolution, blitted with black bars to the window. The 3D scene itself goes into two
ping-pong FBOs of the game's, each a colour texture at 1.2x the game's resolution sharing one depth renderbuffer; the
post-effect pass draws them to the screen and the car's reflection samples the previous frame's one.

- `STATIC_VBO` (`games/fastfive/vbostatic.c`, item 11) and `STREAM_VBO` (`shims/streamvbo.c`, item 12) take the game's
  client-memory draws into buffer objects.
- `FAST_PVRTC` (`games/fastfive/pvrtc.c`, item 9) unpacks the game's PVRTC textures; the Mac's GL has no PVRTC, so the
  game unpacks them in software.
- `FAST_LOAD` (`games/fastfive/game.c`, item 10) lets the loader's frames go unpaced.
- `MSAA` and `ANISOTROPIC_FILTERING` (`shims/glenhance.c`, item 33) work on the game's FBOs and textures; their
  `auto` follows `GPU_PROFILE` (`shims/gpuprofile.c`, item 49).

### Frames and pacing

The Mac's vsync (swap interval 1) becomes a pacer in `flushBuffer` at `FRAME_RATE`. The game's own update (0x1fdde0)
then waits until 33 ms have passed since its last frame (1 ms in `GS_Race_Load`, `GS_IGP` and `GS_MenuMain_Load`), so
the game runs at 30 frames a second, as on a Mac. `HIGH_FPS_PHYSICS` (item 14) makes that wait 1 ms. The game's time
comes from `mach_absolute_time`, which is `QueryPerformanceCounter` on Windows.

## Running and settings

### Files and folders

- The program finds `FastFive.app` next to itself, one to four folders up, or at `--app <path>`.
- `savegame/` next to the program: `profile1.sav` (the game's save, with its resolution and full-screen choice) and
  `FastFive.ini` (the port's settings).
- `cache/` next to the program: `FastFive.log`, and `FastFive.dmp` after a crash.

### Command line

| Option | Builds | What it does |
|---|---|---|
| `--app <path>` | all | The game's `.app` folder |
| `--verify-only` (`--no-run`) | dev, plain | Load, bind and check, then stop: no window. Ends with `STAGE 1 PASSED` and the counts |
| `--run-init [N]` | dev, plain | Run only the first N static initializers (all without N) |
| `--run-main` | dev, plain | Run the game (the default with no option) |

A release build reads only `--app` and runs the game.

### The settings file

`core/config.c` writes `savegame/FastFive.ini` from the game's table (`games/fastfive/settings.c`) on the first start,
with a help line per key. A file from an older build gets its missing keys added at its end, with their defaults.
`fastfive_getenv("FASTFIVE_X")` answers, in order: the environment variable `FASTFIVE_X`; key `X` from the file, if it
has a value; NULL, which means the call site's built-in default. Keys may be written with or without the `FASTFIVE_`
prefix, in any case; sections only group them. A key renamed before a release keeps its old name as an alias
(the game's table lists the pairs): the old key in the file or its `FASTFIVE_` variable is read as the new one, and
the file's line is rewritten under the new name, with the new help line, at the next start. The help texts that name
the system have a Linux wording.

The built-in default of each key is the value a new file has (for example `HIGH_FPS_PHYSICS` on, `MSAA` and
`ANISOTROPIC_FILTERING` `auto`). A blank or missing key is therefore not the Mac's; only the preset gives the Mac's
values. Help texts stay under 500 characters, because the file is read in 512-byte lines.

A change made while the game runs goes through `fastfive_config_set(key, value)`: a key with a `FASTFIVE_<KEY>`
environment variable is left alone (the variable keeps winning); otherwise the value replaces the one read from the
file, is written to the file (`fastfive_config_save`), and `fastfive_live_reload(key)` (shims: pacer, frame timer, swap
interval, `BACKGROUND_THROTTLE`, MSAA, filtering, `GPU_PROFILE`, `SHADER_CACHE`) and
`fastfive_game_setting_changed(key)` (the game: `HIGH_FPS_PHYSICS`, `NO_FAKE_SHIFT`; `HIDE_ONLINE_MENUS` is read by the
menu each frame) apply it. Its callers are the Video Menu rows, the GamePatch page (items 50-52), the Lobbies page's
Name and the blank `LOBBY_URL` at start-up (item 53). No key on the pages needs a restart.

### ORIGINAL_MAC_EXPERIENCE

`ORIGINAL_MAC_EXPERIENCE=1` answers its keys ahead of the environment and the file (`mac_preset` in `settings.c`), and
the log names each key it overrode. A change to how the game plays, looks or sounds goes back to the Mac's. Fixes the PC
needs and the port's speed-ups, which change no picture and no rule, stay on.

| Goes back to the Mac | Stays on | Left as set |
|---|---|---|
| `HIGH_FPS_PHYSICS` 0, `FRAME_RATE` and `SWAP_INTERVAL` default (the game holds 30), `NO_FAKE_SHIFT` 0, `HIDE_ONLINE_MENUS` 0, `SPEEDOMETER` 0, `MODERN_PAD_CONTROLS` 0, `MULTIPLAYER` 0, `MULTIPLAYER_CASH` 0, `MSAA` 0, `ANISOTROPIC_FILTERING` 0, `NO_INTRO` 0, `SHOW_CURSOR` 0, `BACKGROUND_THROTTLE` 0, the pad's intro skip (`fastfive_config_mac`) | `FAST_FTELL`, `FAST_FSEEK`, `FAST_MEMMOVE`, `STATIC_VBO`, `STREAM_VBO`, `FAST_PVRTC`, `FAST_LOAD`, `PRECISE_WAIT`, `FILE_MISS_CACHE`, `SHADER_CACHE`; with no key: the thread stacks, the web-page skip, the shader fixes, `hw.machine`, the key taps, the pause on minimizing, the volume and media keys, the full-screen window | `SCREEN_WIDTH`, `SCREEN_HEIGHT`, `DPI_AWARE`, `GPU_PROFILE` (detected and logged; `MSAA` and `ANISOTROPIC_FILTERING` are 0), `NO_AUDIO`, `AUDIO_FRAMES`, `LOG`, `SPIKE_MS`, `BACKGROUND_FPS`, `MINIMIZED_FPS`, `LOBBY_URL`, `PLAYER_NAME` |

Switching the preset on the GamePatch page applies at once: `fastfive_config_set` flips it and reloads every key (`key`
NULL), and the port's rows are hidden or shown (item 54). `NO_INTRO`, `SHOW_CURSOR` and the pad's intro skip only matter
at the start.

The intro's Esc, Enter, Space and click skip stay under the preset: they are the game's own (`VideoView` has
`keyDown:` and `mouseSkip`). Everything `HIGH_FPS_PHYSICS` does (items 14-31) goes off with it.

### The log, the error box and the crash dump

See item 35. With `SPIKE_MS` set, every build logs `[spike]` lines (item 46). The dev log also has `[cpu]` (CPU ms
per frame, every 600 frames), `[rate]` (frame-rate changes and frames over 250 ms), `[state]` (each change of the
game's state, with whether its loader works), `[pace]` (the throttle's state changes) and `[vbo] frames` (what
`STREAM_VBO` moved).

### Test aids (dev and plain builds)

| Variable | What it does |
|---|---|
| `FASTFIVE_TEST_FATAL=1..4` | Stops at frame 600: 1 a bad write, 2 a missing import, 3 an illegal instruction, 4 a crash on another thread |
| `FASTFIVE_PAD_TEST=xbox\|ds4\|ds5\|raw` | A virtual pad whose state is the text of `cache/padtest.txt` |
| `FASTFIVE_PVRTC_VERIFY=1` | Decodes each texture with both decoders and logs any difference (the game gets the game's bytes) |
| `FASTFIVE_PVRTC_SELFTEST=1` | The same on random blocks before the game starts, then quits (exit 3 if any differ) |
| `FASTFIVE_DUMP_FRAME=300,900` | Writes those frames as BMP files |
| `FASTFIVE_INPUT_TRACE`, `FASTFIVE_GL_TRACE`, `FASTFIVE_VBO_TRACE`, `FASTFIVE_FOPEN_TRACE` | Traces (also in the dev ini's `[Diagnostics]`) |
| `FASTFIVE_INTRO_TRACE`, `FASTFIVE_THREAD_TRACE`, `FASTFIVE_LOOP_TRACE`, `FASTFIVE_RES_TRACE` | More traces |
| `FASTFIVE_SDL_FORMAT=1` | SDL chooses the pixel format |
| `FASTFIVE_NO_SCREEN_FBO=1`, `FASTFIVE_INTRO_FLIP=1`, `FASTFIVE_AUDIO_NB` | Rendering, movie and sound experiments |
| `FASTFIVE_FRAME_MS` | The frame period in ms (0 = uncapped); wins over `FRAME_RATE` |
| `FASTFIVE_STUN_SERVER=host:port` | The tunnel asks this STUN server only (item 53's loopback tests) |
| `FASTFIVE_TEST_KEEP_FOCUS=1` | A focus loss or minimize is not passed to the game, so two copies run side by side |
| `WM_APP+3`, `WM_APP+4` (Windows) | A mouse press and release at the message's client position, put straight into the game's queue |

`fastfive_dbgenv` (`shims/shims.h`) reads these only when `FASTFIVE_DEV` is 1, so a release build has none of them.

## Source layout

```
host/
  CMakeLists.txt, CMakePresets.json   the build (windows, windows-dev, windows-release, linux, linux-dev, linux-release)
  build.ps1                           Windows wrapper: -Dev, -Release, -Game <folder>, -NoIcon
  linux/build.sh                      Linux wrapper: BUILD=dev|release, NOICON=1, [game]
  cmake/linux-i386.cmake              the 32-bit toolchain file for Linux
  core/        the loader; knows no game
  shims/       the macOS libraries; know no game
  games/fastfive/   this game
  games/template/   a game with no patches
  third_party/SDL3/ from tools/get_sdl3.ps1 (not in the repository)
tools/         genlow.py, the analysis scripts, and p2ptest (the Online tunnel's loopback test)
cloud/         fastfive-rooms: the Online rooms server (Cloudflare Worker and D1)
docs/          this file
```

### Tools

Run each with `python -I` (Windows: `py -3 -I`):

| Tool | Arguments | What it does |
|---|---|---|
| `genlow.py` | `<macho> <out.bin> [--report report.txt]` | writes `fastfive_patch.bin` |
| `machoinfo.py` | `<macho> [--imports] [--json out.json]` | load commands, segments, imports |
| `objc1dump.py` | `<macho>` | the Objective-C classes, ivars, methods and categories |
| `imports_by_lib.py` | `<analysis.json> [--names]` | imports by library |
| `initreach.py` | `<macho> [--report report.txt]` | what the initializers reach |
| `callers.py` | `<analysis.json> <macho> <substring> [max per symbol]` | callers of the matching imports |
| `disasm.py` | `<macho> 0xADDR [count]` | a disassembly at an address |
| `findsym.py` | `<macho> <regex or 0xADDR>` | symbols by name or address |
| `codeprobe.py` | `<macho>` | the stub size, `call $+5` sequences and absolute references in `__text` |
| `lowcode.py` | `<macho> [--dump]` | the symbols and instructions below 0x10000 |
| `icns2png.py` | `<in.icns> <out.png>` | the icon as a PNG |
| `icns2ico.py` | `<in.icns> <out.ico>` | `app.ico`: 16-128 px as 32-bit pictures, 256 px as PNG (needs Pillow) |
| `genlink.py`, `checklink.py` | `<macho> <out.bin> [--report report.txt]`, `<macho> <fastfive_link.bin>` | the link table of the earlier rebasing approach |

`fastfive_patch.bin` is `FASTFIVE`, the version (1), the binary's size, the CRC32 of its `__TEXT`, the low range's
start and end and the patch count, all 32-bit little-endian, then 8 bytes a patch: address, kind, register, 0.

### What a game supplies

Nothing in `core/` or `shims/` names this game. A game supplies, through `core/game.h`:

- `fastfive_game_settings`: its keys, defaults, help texts, the file's first line, the preset and its log line;
- `fastfive_apply_gamepatch()`: its patches, once, before `main`;
- `fastfive_game_between_frames()`: called from the run loop with no game code on the stack;
- `fastfive_game_pace_free(early)`: 1 = no pacer wait this frame (loading);
- `fastfive_game_after_present()`;
- `fastfive_game_state_name()`: the current state's name for `SPIKE_MS`, or NULL;
- `fastfive_game_setting_changed(key)`: a key changed while the game runs;

and, in its `layout.h`: the address layout, its names (`FASTFIVE_GAME_NAME`, `FASTFIVE_GAME_TITLE`), the Objective-C
classes the host makes or watches (`FASTFIVE_CLASS_DELEGATE`, `FASTFIVE_CLASS_VIEW`, `FASTFIVE_CLASS_WINDOW`) and the
stringbuf vtable slot.

### Adding another game

Copy `games/template` to `games/<name>`, fill `layout.h` from the new binary's load commands, make its patch table with
`tools/genlow.py`, and build with `host\build.ps1 -Game <name>` (Linux: `sh host/linux/build.sh <name>`).
`games/template` must keep building with `core/` and `shims/` alone. One game-specific case remains in the shims: the
web-page methods (item 7) are answered for `FASTFIVE_CLASS_DELEGATE` by selector name; another game whose delegate has
no such methods is not affected.

### Windows and Linux from one source

- The loader asks the system only through `core/platform.h` (`platform_win32.c`, `platform_linux.c`): UTF-8 paths,
  memory protection, threads, the error box, the address-space checks. `crashdump.c` and `veh.c` are Windows' own;
  `crashdump_linux.c` and `fault_linux.c` their Linux counterparts.
- The shims and the game layer use `shims/compat.h`: `windows.h` on Windows; on Linux the few Win32 calls they use,
  over pthreads, `clock_gettime`, `stat` and `/proc/self/maps`. Where Linux has the Mac's own call (`stat`, `opendir`,
  `pread`, `localtime_r`, `realpath`, the CPU-time clocks) it is used directly.
- On Linux, display modes, screen size, the clipboard and the run loop's wait come from SDL3; the GPU vendor from
  `/sys/class/drm`; CC_MD5 is computed by the host (RFC 1321); the logo movie goes through `ffmpeg` and `ffprobe`
  (`shims/ffpipe_linux.c`, two runs: pictures and sound); the window's icon is `app.ico` built into the program (Linux
  reads its 32-bit pictures and skips the 256 px PNG).
- `FAST_FTELL` and `FAST_FSEEK` are off on Linux: glibc keeps the position and seeks inside its buffer already.

### Where each thing is

| File | What |
|---|---|
| `core/main.c` | Start: settings, log, address space, game files, fault handler, map and patch, imports, protections, run |
| `core/macho.c`, `image.c`, `imports.c`, `runinit.c` | Mach-O parsing and bind opcodes; image, low copy and patch table; import binding; initializers |
| `core/fault.c`, `veh.c`, `fault_linux.c` | Faults: low-range redirects, reports |
| `core/log.c`, `crashdump.c`, `crashdump_linux.c` | Log with folder tags, error box, crash dump |
| `core/config.c` | The settings file, the preset and changes made while the game runs |
| `core/platform*.c`, `reserve.S`, `thunks.S`, `fastfive.ld` | System calls; the reserved range; thunks; the Windows link script |
| `shims/shims.c`, `shimsw.c`, `shimsnet.c` | libc, pthreads, time, files (`FAST_FTELL`, `FAST_FSEEK`, `FILE_MISS_CACHE`), `memmove`, `rand`; BSD sockets over Winsock or POSIX (item 53), `sysctlbyname` |
| `shims/p2p.c`, `p2p.h`, `netsock.h` | The Online tunnel: STUN, the rooms server over WinHTTP or libcurl (loaded at run time), hole punching, virtual addresses (item 53) |
| `shims/shimscxx.c`, `shimsstr.c`, `shimsstream.c` | The C++ runtime |
| `shims/shimsobjc.c`, `shimsobjc.S` | Objective-C runtime and dispatch; the web-page methods |
| `shims/shimsfnd.c`, `shimsfnd2.c`, `shimsappkit.c`, `shimscg.c` | Foundation, AppKit, the run loop, CoreGraphics |
| `shims/shimsgl.c`, `glenhance.c`, `gpuprofile.c`, `streamvbo.c`, `shadercache.c` | Window, GL binding, screen FBO, pacer (`PRECISE_WAIT`, `BACKGROUND_THROTTLE`, `SPIKE_MS`), GL state; MSAA and filtering; `GPU_PROFILE`; `STREAM_VBO`; `SHADER_CACHE` |
| `shims/shimsinput.c`, `shimsjoy.c`, `shimssdl.c` | Keyboard, mouse, the key window, the volume and media keys; gamepads; the game's SDL 1.3 calls |
| `shims/shimsaudio.c`, `shimsvideo.c`, `ffpipe_linux.c` | Sound; the logo movie |
| `shims/compat.h`, `compat_linux.c` | The Win32 subset on Linux |
| `games/fastfive/layout.h`, `settings.c`, `game.c` | Layout; keys and preset; patches, `NO_FAKE_SHIFT`, `FAST_LOAD` |
| `games/fastfive/highfpsphysics.c` | `HIGH_FPS_PHYSICS` (items 14-31) |
| `games/fastfive/gamepatch.c` | The GamePatch page and its Options entry, `HIDE_ONLINE_MENUS` (items 50-52) |
| `games/fastfive/videomenu.c` | The Video Menu's graphics, frame-rate and vsync rows (items 51-52) |
| `games/fastfive/multiplayer.c` | The Lobbies page in place of Gameloft LIVE, the way into the game's LAN pages and back (items 53, 57), `MULTIPLAYER_CASH` (item 56) |
| `games/fastfive/speedometer.c` | `SPEEDOMETER`, the speed and gear in a race (item 58) |
| `games/fastfive/padnav.c` | `MODERN_PAD_CONTROLS`, the pad in races and menus (item 59) |
| `games/fastfive/menuui.c`, `menuui.h` | Rows of `<` text `>` built from the game's own widgets; the settings behind them |
| `games/fastfive/pvrtc.c`, `vbostatic.c` | `FAST_PVRTC`, `STATIC_VBO` |

## Shim coverage and ABI notes

### Imports by library

| Library | Imports | Implemented |
|---|---|---|
| libSystem.B | 199 | 199 |
| libstdc++.6 | 143 | 143 |
| OpenGL | 107 | 107 |
| CoreFoundation | 22 | 22 |
| ApplicationServices | 18 | 18 |
| libcrypto 0.9.8 | 17 | 0 (weak, NULL) |
| SDL | 13 | 13 |
| IOKit | 11 | 11 |
| libobjc.A | 10 | 10 |
| AudioUnit | 9 | 9 |
| Security | 6 | 0 (weak, NULL) |
| SystemConfiguration | 6 | 6 |
| CoreVideo | 6 | 6 |
| AppKit | 6 | 6 |
| Foundation | 4 | 4 |
| Carbon | 3 | 3 |
| CoreServices | 1 | 1 |
| **All** | **581** | **558** |

The 23 left are the App Store receipt check's (item 41), which never runs in this copy.

### ABI (i386 macOS -> Windows and Linux)

- **Stack alignment.** The Mac keeps the stack 16-byte aligned at every call, and the game's SSE code
  (`movaps`, `movapd`) relies on it. Every host function the game's code calls, and every hook that calls back into the
  game, is marked `__attribute__((force_align_arg_pointer))`, with `noinline` where the compiler could
  otherwise fold it into a caller that is not aligned.
- **Struct returns.** A method returning a struct through a hidden pointer pops that pointer itself on the Mac
  (`ret $4`). Those shims use `__attribute__((callee_pop_aggregate_return(1)))` (`shims/shimscg.c`, the
  `objc_msgSend_stret` methods in `shims/shimsfnd.c`). Small structs come back in `eax:edx` on the Mac; Linux builds
  use `-freg-struct-return` to match.
- **GL calls.** cdecl in the game, stdcall in Windows' `opengl32`: thunks copy the arguments into a fresh frame
  (`fastfive_gl_forward`, `shims/shimsobjc.S`). cdecl on Linux, called directly.
- **Types.** `wchar_t` is 4 bytes on the Mac (UTF-32), 2 on Windows: the wide-character functions are the host's own.
  `time_t` is 32-bit on the Mac i386, so the time shims convert. `off_t` is 64-bit on the Mac; Linux builds use
  `_FILE_OFFSET_BITS=64`.
- **`rand`.** The Mac's `RAND_MAX` is 0x7fffffff, msvcrt's 32767; the shim is the Mac's.
- **Sockets.** The Mac's `sockaddr_in` starts with a length byte and a one-byte family; its `addrinfo` has
  `ai_canonname` before `ai_addr` (the game reads `+0x18`); its `fd_set` is a 1024-bit mask and `select`'s `timeval`
  two 32-bit fields; its errno numbers differ from Winsock's and Linux's (`EAGAIN` 35, `ECONNRESET` 54,
  `EHOSTUNREACH` 65). `shims/shimsnet.c` converts each; sockets get numbers 896-1023, so `close` can tell them from
  files.
- **Stacks.** Windows grows a thread's stack through a guard page one page at a time; the Mac's compiler takes a large
  frame in one step (item 4).

## Every key's history

All of these are in V1.0.0, the first version.

| Key | Kind | First in | Why it exists / what brought it up | Under the preset | Item |
|---|---|---|---|---|---|
| `ORIGINAL_MAC_EXPERIENCE` | preset | V1.0.0 | One switch back to the Mac game | n/a | none |
| `HIGH_FPS_PHYSICS` (old name `FPS_UNLOCK`, still read) | enhancement | V1.0.0 | The game holds 30 fps; at 60 the parts written for 33 ms frames ran at the wrong speed | off | 14-31 |
| `FRAME_RATE` | enhancement | V1.0.0 | A choice of rate (replaces the old `FRAME_MS` row); rates above 120 needed the frame timer to tick faster | default | 31, 52 |
| `SWAP_INTERVAL` | port setting | V1.0.0 | Vsync, off while the port paces frames; the Video Menu's VSync row | default | 3, 52 |
| `MSAA` | enhancement | V1.0.0 | Anti-aliasing; a multisampled window would change nothing, as the game draws into its own FBOs; `auto` = 2 integrated, 4 discrete | 0 | 33, 49 |
| `ANISOTROPIC_FILTERING` | enhancement | V1.0.0 | Anisotropic and trilinear texture filtering; `auto` = 4 integrated, 16 discrete | 0 | 33, 49 |
| `GPU_PROFILE` | port setting | V1.0.0 | `MSAA` 4 + AF 16 cost the integrated AMD graphics 18% of an uncapped race and the RTX 3050 Ti nothing (item 33): one default did not fit both | as set (logged) | 49 |
| `NO_FAKE_SHIFT` | enhancement | V1.0.0 | The game's fake top-gear shift every 6-7 s, which the drag race already leaves out; the flat sound kept under the limiter sample, which plays with nitro, downhill and jumps; no jolt | 0 | 23 |
| `HIDE_ONLINE_MENUS` | enhancement | V1.0.0 | More games! and Gameloft LIVE! only said "No Internet connection" | 0 | 52 |
| `SPEEDOMETER` | enhancement | V1.0.0 | The game shows the speed nowhere and the gear only in a drag race | 0 | 58 |
| `MODERN_PAD_CONTROLS` | enhancement | V1.0.0 | The Mac game's menus take no pad, and its race layout has gas and brake on A and B | 0 | 59 |
| `MULTIPLAYER` | enhancement | V1.0.0 | LAN and Online said "No Internet connection": the port had no sockets | 0 | 53 |
| `MULTIPLAYER_CASH` | enhancement | V1.0.0 | The Mac game pays nothing after a LAN or Online race | 0 | 56 |
| `LOBBY_URL` | port setting | V1.0.0 | The Online rooms server; Gameloft's lobby is gone. Default: the port's Worker, `https://fastfive-rooms.adriansyah101.workers.dev`; blank = the default again | as set | 53 |
| `PLAYER_NAME` | port setting | V1.0.0 | The game names a player after the computer (`gethostname`) | as set | 53 |
| `DPI_AWARE` | port setting | V1.0.0 | A system-aware process is blurred on a monitor of another scale | as set | 34 |
| `FAST_PVRTC` | speed-up | V1.0.0 | The game's single-threaded PVRTC decoding was half of a 31 s start-up | on | 9 |
| `FAST_LOAD` | speed-up | V1.0.0 | The loader does one step per frame, so the 60 Hz wait slowed every load | on | 10 |
| `STATIC_VBO` | speed-up | V1.0.0 | Models drawn from client memory every frame | on | 11 |
| `STREAM_VBO` | speed-up | V1.0.0 | Client-memory draws stall NVIDIA's threaded driver | on | 12 |
| `FAST_FTELL`, `FAST_FSEEK` | speed-up | V1.0.0 | msvcrt asks the kernel for each `ftell`; the Mac's library does not | on | 13 |
| `FAST_MEMMOVE` | speed-up | V1.0.0 | msvcrt's backward copy is slow | on | 13 |
| `SCREEN_WIDTH`, `SCREEN_HEIGHT` | port setting | V1.0.0 | The window's size before the game sets its resolution | as set | none |
| `NO_AUDIO`, `AUDIO_FRAMES` | port setting | V1.0.0 | No sound; the size of a sound slice (the Mac's 256) | as set | 36 |
| `NO_INTRO` | port setting | V1.0.0 | Skip the logo movie | 0 | none |
| `SHOW_CURSOR` | port setting | V1.0.0 | The system's arrow over the game's own pointer | 0 | none |
| `LOG` | port setting | V1.0.0 | The log and the crash dump | as set | 35 |
| `SPIKE_MS` | diagnostic | V1.0.0 | A stall in a player's log could not be placed without a dev build | as set | 46 |
| `PRECISE_WAIT` | speed-up | V1.0.0 | The pacer spun the last 1-1.5 ms of every frame in `Sleep(0)` | on | 43 |
| `BACKGROUND_THROTTLE`, `BACKGROUND_FPS`, `MINIMIZED_FPS` | port setting | V1.0.0 | A window behind others or minimized could keep drawing at the full rate | off | 44 |
| `FILE_MISS_CACHE` | speed-up | V1.0.0 | Thousands of failed opens of the same missing files at every start | on | 45 |
| `SHADER_CACHE` | speed-up | V1.0.0 | The game compiles and links all its shaders at every start | on | 48 |
| (no key) wall springs | `HIGH_FPS_PHYSICS` | V1.0.0 | The wall's spring kicks were per frame; at 120 fps the front springs reached about 30 times their 30 fps peak in a scrape | off | 42 |
| (no key) pause on minimizing | port fix | V1.0.0 | SDL reports a minimize without a focus loss, so the game did not pause as on a Mac | on | 44 |
| (no key) full-screen window (Windows) | port fix | V1.0.0 | A window of exactly the monitor's size hid Windows' volume display | on | 54 |
| (no key) display mode at the start | port fix | V1.0.0 | The game's check for its save looked outside `savegame/`, so its resolution and windowed choice were never read | on | 55 |
| (no key) back to the Online room | port fix | V1.0.0 | An Online race ended in the LAN Racing menu and the room was lost | n/a (`MULTIPLAYER` 0) | 57 |
| (no key) volume and media keys | port fix | V1.0.0 | They reached SDL as keys instead of Windows' own handling | on | 47 |
| (no key) key taps | original-game fix | V1.0.0 | Gears shifted by themselves in drag races | on | 8 |
| (no key) thread stacks, web pages, shaders, `hw.machine` | port fixes | V1.0.0 | Crashes and stops seen on Windows and Linux | on | 4-7 |
| (no key) pad intro skip | enhancement | V1.0.0 | Skip the logo movie with a pad | off | 36 |
| (no key) GamePatch page, Video Menu rows | port setting | V1.0.0 | The port's keys could only be changed in the file, with the game closed | only the game's two rows and Original Mac | 50-52, 54 |

## Fix, enhancement and investigation log

Each item says what was wrong or missing, whose fault it was (the original game's or the port's), what the port does,
what `ORIGINAL_MAC_EXPERIENCE` does with it, how it was found and how it was checked. Measurements were made on a
Ryzen 7 6800H laptop with an RTX 3050 Ti Laptop GPU (and its integrated AMD Radeon graphics where noted), in a Quick
Race with a test save, with keys sent by script, one run per rate unless a range is given. "Port fault" includes faults
that only `HIGH_FPS_PHYSICS` exposes, where the game assumed 33 ms frames. Items keep their number and their first form;
where a later item replaces a part, the item says so.

### Loading and running

1. **The low range and the patch table.** See [The low range](#the-low-range). The range ends at 0x127bd (a called
   function after a terminator), 44961 patches, all checked at load. Port need; no key.

2. **Imports and initializers.** 581 imports, 5505 slots, 558 shims, 23 weak NULLs (item 41). 516 static
   initializers, all pointing at code before they run. A missing function would stop with exit code 3 and its name;
   none is reached in play.

3. **The frame and the pacer.** The `NSTimer` asks for 1/120 s; the run loop (`shimsappkit.c`) waits for its
   deadline. The pacer in `flushBuffer` runs at `FRAME_RATE` (blank = 60); `SWAP_INTERVAL` blank = 0 while pacing.
   The game's own 33 ms wait in 0x1fdde0 makes 30 fps (item 14). A 7-minute run before `HIGH_FPS_PHYSICS` held 30.3 fps
   with no sound underruns.

   Memory, Windows dev build at the defaults (60 fps, `MSAA` 4, AF 16, 1920x1080), the process's working set read every
   250 ms from outside: about 158 MB on average from the logos to the garage, with the process's peak, 230 MB, in the
   first 10 s of start-up (about 145 MB in the menus after it); about 176 MB on average while the race loads; 179.6 MB
   on average and 182.1 MB at most in 40 s of a Quick Race with the gas held (private bytes at most 210.6 MB).

4. **Thread stacks (port fault, no key, on under the preset).** The Mac's compiler takes a large stack frame in one
   step. Windows grows a stack only page by page through its guard page. Gameloft's ad and tracking code at 0x80ceea
   ("sending Game information", which does not run at every start) takes 80 KB at once on a game thread, went past the
   guard page, and the game ended about 12 s in with no box and no dump: a fault with no stack left cannot be reported.
   Found while testing `HIGH_FPS_PHYSICS`; the builds before it had it too. Every thread's 2 MB stack is now committed
   up front (`-Xlinker --stack 0x200000,0x200000`). Linux's thread stacks have no such step.

5. **Shaders (port fault, no key).** Apple's GLSL compiler ignored text after `#endif` (the game has `#endif]`);
   NVIDIA rejects it (error C0116), so it is cleaned in `glShaderSource`. The game's shaders also define `GL_ES`, a
   name GLSL keeps for itself: NVIDIA let it pass, Mesa rejects every shader. It is renamed `GLES_` (same length,
   defined nowhere else), so the shader means the same; the log says so once. Found on Windows and on Linux.

6. **`sysctlbyname("hw.machine")` (port fault, no key).** The game asks the length first (0x4aa6a5), allocates that
   much and never checks the call. The shim failed without setting the length, so the game allocated whatever its
   stack held: a few bytes on Windows by luck, 4 GB on Linux, where it stopped ("GlitchAlloc ... ptr"). The shim now
   answers `x86_64`, which the game's device list does not know either, so it takes the same branch as before. Found
   by the Linux build.

7. **Gameloft's web pages (port fault, no key, on under the preset).** `-[FastFiveAppDelegate openIGP:]` and
   `-openGlLive:` swap the window's view for a WebView nib (igphtmlmac, GLLivehtmlmac) the port does not have, and
   `[NSViewController initWithNibName:bundle:]` stopped the game. The main menu's More games checks the connection
   first (0x3aa249) and shows "No Internet connection" (so does its Gameloft LIVE! button; `HIDE_ONLINE_MENUS`,
   item 52, hides both); the question the debrief asks every fifth race
   (0x294140 -> 0x4aa333) and the button at 0x2cb6c8 do not. Both methods are now answered by the host
   (`shimsobjc.c`): one log line, and the game goes on as if the page had been closed, before it pauses the sound
   (0x20a416). The question's YES is not remembered (only NO is, profile +0x68), so it comes back five races later, as
   on the Mac. Found in a play log; checked by calling both openers from the menu in a dev build.

8. **Key taps (original-game bug, no key, on under the preset).** In a drag race the gas is automatic and the gearbox
   manual (0x2134f8): it shifts up at each gear change while the shift-up input (bit 0x10: W, or Up by default) is
   held. A press is flagged only if the key is not held (0x2180f2), a release only if it is, and held is merged from
   those flags once per update (0x277c96, then 0x217fca). A press and its release before the same update lose the
   release, and the key stays held until it is pressed again: one tap went from 1st to 6th in about a second, and a
   play log showed one tap held for 31 s. The Mac's run loop would do the same; a very short tap, or a frame long enough
   to catch both events, exposes it. The port's key delivery (`shimsinput.c`, `deliver`) now holds a release for the
   next frame when its press went out in this one, with later events waiting behind it so the order is kept. It
   changes no rule (one tap is one gear, holding still shifts at each change), so it stays on under the preset.
   Checked in the career's Chapter 3 drag race with press and release sent back to back: before, one tap shifted 1st
   to 6th; after, one gear per tap. Played by hand afterwards with no fault.

### Speed

9. **`FAST_PVRTC` (speed-up, on under the preset).** The Mac's GL has no PVRTC, so the game unpacks these iPhone
   textures in software on the main thread: 0x7c9a60(data, is2bit, w, h, out), called from 0x7c9410, up to about
   190 ns a pixel (0.8 s for 2048x2048), half of a 31 s start-up. A jump at 0x7c9a60 goes to the host's decoder on up to
   8 threads. Same bytes: every texture of a run from the menu to a race (1024 and more, 0 differ) and 6348 pictures of
   random blocks at 23 sizes, square or not, power of 2 or not (0 differ; a bug planted on purpose showed in 2731).

   The decoder works in bands of 4 rows: the 4 blocks around a group of pixels are unpacked once for the group,
   and the block on the right becomes the next group's left, so each block is unpacked twice in all, not once a
   pixel as in the game's code. The 8 colour channels of a pixel (two colours, interpolated across the blocks) are
   one SSE2 vector of 16-bit lanes. Pictures of a power-of-2 size at least 8 high and 8 wide (16 for 2bpp) take this
   path; the others, which the game's mip chains end in, keep the per-pixel one. Single thread, 60 textures of the
   menu load (14.9 MPixel): 667 ms -> 71 ms; a 2048x2048 texture 28.7 ms -> 3.4 ms on 8 threads. Same bytes: the 60
   textures and 1728 random pictures (every power-of-2 size 1-2048 each way, both bit depths) against the previous
   decoder, `PVRTC_SELFTEST` (6348 pictures against the game's code), `PVRTC_VERIFY` on a start to the main menu
   (448 textures, 41 MPixel), and frame 700 of the main menu dumped byte for byte the same: 0 differ in each.

   | Measured | Before | After |
   |---|---|---|
   | Decoding, one run to a race (1024 textures, 106 MPixel) | 13.1 s | 0.92 s |
   | Decoding, a start to the main menu (448 textures, 41 MPixel), band decoder | 350-380 ms | 51-54 ms |
   | Start-up with no clicks, 40 s, 3 runs: frames over 250 ms | 13-14 | 1 |
   | Longest frame at start-up | about 1.6 s | about 0.3 s |
   | Their sum | about 8.6 s | about 0.3 s |
   | To the end of the loading icon (the logos take a fixed time) | about 22-23 s | 17 s |

10. **`FAST_LOAD` (speed-up, on under the preset).** The game's loader does one step per frame (the states' update
    0x2b3110, 0x2a9ab2). Between frames the port reads the state on top (0x2d15c0, through the manager's slot 0x9c89a8,
    as the getter 0x27cef8 would make the manager): `GS_Race_Load` with +0x20 set or `GS_MenuMain_Load` with +0xd set
    means the loader works, and the pacer does not wait. "Click to continue" (`GS_MenuMain_Load`, +0xd clear) and
    `GS_IGP` keep the 60 Hz limit. The load icon (0xa1e168) moves one picture per drawn frame, so the pacer's clock
    keeps running and a frame before its tick does not move it. Skipping the 120 Hz `NSTimer` too gained only
    30-130 ms, so it stays. 3 runs each way, frame counts unchanged: menu load at start-up about 2.40 s -> 1.38 s,
    race load 3.95 s -> 2.70 s, back to the menu 2.31 s -> 1.21 s.

11. **`STATIC_VBO` (speed-up, on under the preset).** The game's glitch `CBuffer`s with usage 4 are drawn from client
    memory every frame. Buffers that stay unchanged are moved into GL buffer objects; a map or new data puts them
    back. This binary has two map functions and its own skip list of places seen changing their buffers without
    either. Race, 2 runs each way, frames 1200-3600, at the 30 fps cap: main thread 5.6 -> 4.9 ms a frame, process
    8.3 -> 7.0 ms.

12. **`STREAM_VBO` and the host's GL questions (speed-up, on under the preset).** An uncapped race (Rio, Day, Normal
    Race, `MSAA` 4, AF 16) ran at 257-260 frames a second in some starts and 219-220 in others. A sampling profile of
    the main thread (1000 samples a second, from outside) showed it 90-98% busy, about 70% in the game's code, and
    the slow starts were those where NVIDIA's driver had turned on its threaded optimization (a driver thread at 22-29%
    of a core). In that mode the main thread waited for the driver's thread on: the game's draws with vertex arrays in
    its own memory (about 16-20 a frame, mostly with indices in a buffer object), 0.024 ms each instead of 0.003, as
    the driver reads the indices back to know how many vertices to copy; the host's own `glIsEnabled`,
    `glGetBooleanv` and `glGetFloatv` in the present and the MSAA resolve; and the game's `glGetError` around
    `glBufferData` (0x749380) and its `glMapBuffer`. Not a fault of the game: the Mac's driver has no such mode.
    - `STREAM_VBO` (`shims/streamvbo.c`): before such a draw the host finds the vertex range from the indices (the
      game's memory, or a copy of the element buffer read back once), copies those vertices into a 4 MB ring buffer,
      points the arrays at it and draws (`glDrawElementsBaseVertex` when the range does not start at 0), then puts the
      game's binding back.
    - The host keeps the scissor test, colour mask and clear colour from the game's calls (`shims/shimsgl.c`) instead
      of asking the driver. No key.

    | Build (frames a second over 15 s) | Driver threaded | Not threaded |
    |---|---|---|
    | Before | 219-220 (3 runs) | 257-260 (3 runs) |
    | `STREAM_VBO` only | 234-236 (2) | 247-249 (2) |
    | GL questions gone, `STREAM_VBO=0` | 230 (1) | 258 (1) |
    | Both | 267-280 (4 of 4 runs were threaded) | 0 of 4 runs |
    | Both, `FRAME_RATE` 240 | 237-238 (2) | |

    Checked: the garage's frame is the same pixel for pixel with `STREAM_VBO` 1 and 0; a whole race at 60 to the
    debrief and back, and about 6 minutes of an uncapped race, with no fault. Tried and dropped: a cache of
    `glUniform*` calls (85% of about 500 a frame repeat the value, but leaving them out changed no rate).

13. **`FAST_FTELL`, `FAST_FSEEK`, `FAST_MEMMOVE` (speed-ups, on under the preset).** `ftell` from a kept position and
    seeks inside a 64 KB read buffer, as the Mac's C library does (Windows only). Start-up to the menu, 3 runs each
    way: file reads 4929 -> 1962, the same load time (13.3-13.5 s). `FAST_MEMMOVE`: the game's overlapping backward
    copies with SSE2.

### High frame rates (`HIGH_FPS_PHYSICS`; enhancement, off under the preset)

14. **The limit and the shares.** The wait in 0x1fdde0 goes from 33 ms to 1 ms (the immediate at 0x1fe152; the bytes
    are checked first, and the key does nothing if they differ). The car's physics takes the frame's time, but the game
    has places written for 33 ms frames. Filters that move a fixed part of the way once per frame read their shares
    by absolute address; they are pointed at host floats that hold what 33 ms of filtering comes to in this frame's
    time: a share p becomes 1 - (1 - p)^(frame / 33 ms). The frame's time is 0x9c89e0, before slow motion, as the
    filters ran per frame in slow motion too. The shares are set from the frame's own ms by a wrapper on the world's
    update 0x277c96 (calls at 0x1fe361 and 0x1fe3ac), item 31. Frames in a trace are 16-17 ms at 60, 11-12 at 90,
    8-9 at 120, never 0. Multiplayer: item 53.

15. **Per-frame filters.** Engine rpm 0x3e8468 (0.9 old + 0.1 target; at 60 with no fix 0-40 m/s took about 6.4 s
    instead of 5.3), the camera's direction 0x41a4a2 (0.5 + 0.5), the camera's angle 0x41bce4 ((48 + 16) / 64,
    (32 + 32) / 64), the body's sway 0x428686 (0.8 + 0.2, and two at 0.9 + 0.1), the keys' steering going back to the
    middle 0x2123e6 ((32 + 32) / 64), the analog steering's filter 0x2143ca (0.3 + 0.7), and two ramps of 0.025 a frame
    (0x286274, and the camera's way back to the car in 0x41bce4). The camera's lean goes through
    0x215262(x, target, 0, 0.2 or 0.17, 1) four times a frame with the frame's own change of pitch, roll (0x422204,
    0x422226) and direction as targets, so those get the shares and are put back in units of 33 ms.

16. **The wheels' height, 0x3ed880.** It clamped the frame's time to 0.03-0.05 s, so a frame of 16 ms counted as 30
    and a car in the air fell about 3.2 times as hard. The low end now scales with the frame, as does 0.024, its 0.8.
    With the wheels down the height's speed is the change in height over the frame's time, and the ground is in steps
    of about 0.14, so one step gave twice the speed at 16 ms: the car classes' vtable slots for 0x3ed880 (0x994218,
    0x9943e8, 0x994544, 0x99575c) go through a host function that keeps a share of the old speed with both wheels of
    an axle down. Fall from 10 units: 0.844 s to land at 30, 0.469 s at 60 before, 0.844 s after.

17. **The wheels' force, 0x3e998a.** A wheel's speed steps by `h * (drive + G * (car speed - wheel speed))`, G 27.46/s,
    and its force reads the new wheel speed and the old car speed: `K * ((drive - a) / G + a * h)` at acceleration a.
    That `a * h` is a real part of the force at 33 ms, so a shorter step lost 5.3% of the pull at 60, 7.1% at 90 and
    8.0% at 120 (measured 5.4, 7.2 and 8.4%). A wheel now steps by `h / (1 - G * (33 ms - h))`, which keeps the force
    as at 33 ms; the wheel reads about 150 rpm higher while accelerating.

18. **Walls, 0x3f187c, 0x3f263e, 0x3f3f8a.** 0x3f187c adds a fixed 0.005 a frame to a steering of its own that fades
    in time, and takes a fixed 10 or 40 off the speed in a nose-on hit (0x3f3f8a likewise against a car). 0x3f263e
    rebuilds the wall's turn each frame as `ms * angle * speed * k`, a rate that shrinks with the frame, and takes a
    fixed 0.4 of the speed a frame in one branch. All now scale with the frame, and so do the wall's kicks to the
    springs (item 42). Item 38 is what is left.

19. **Springs, 0x3f54ae.** Each frame adds load differences to the springs' stretch and a kick for braking and
    turning, though the spring itself runs on time, so the body leaned twice as far at 16 ms. These scale too.

    Items 15-19, measured with a trace of the whole car class per frame (gas held, keys by script; "before" is the
    build without the fixes of items 16-19 and the camera lean):

    | What | 30 fps | 60 | 90 | 120 | Before, 60 / 90 / 120 |
    |---|---|---|---|---|---|
    | 10 to 70 km/h, s | 1.263 | 1.276 | 1.281 | 1.281 | 1.328 / 1.351 / 1.366 |
    | 10 to 140 km/h, s | 4.681 | 4.729 | 4.718 | 4.711 | 4.849 / 4.891 / 4.958 |
    | Undriven wheels' pull back at 40 km/h | -125 | -114 | -167 | -154 | -675 / -870 / -964 |
    | First wall: car turned, radians | 0.694 | 0.694 | 0.698 | 0.694 | 0.779 / 0.863 / 0.914 |
    | First wall: lowest speed, km/h | 143.4 | 143.0 | 143.2 | 143.3 | 142.4 / 141.0 / 140.5 |
    | First wall: steering of its own | -0.035 | -0.034 | -0.034 | -0.033 | -0.066 / -0.094 / -0.119 |
    | Body lean at 2 s (word 0x269) | 0.168 | 0.201 | | 0.171 | 0.306 / / 0.360 |
    | Camera lean in a turn (0x218) | -0.580 | -0.603 | | -0.615 | -0.32 / / -0.155 |
    | Fall from 10 units: time to land, s | 0.760 | 0.767 | 0.767 | 0.766 | 0.47 at 60 |
    | Fall's acceleration, units/s² | 31.9 | 33.0 | 33.0 | 33.5 | 98.4 at 60 |
    | The track's jump: in the air, top, distance | 0.71 s, 13.7, 30 | 0.72, 13.7, 31 | 0.72, 13.8, 32 | 0.72, 14.1, 32 | |
    | Key held 1 s at 139 km/h: car turned, radians | 1.116 | 1.108 | 1.106 | 1.109 | |
    | Whole race to the results screen, s | 306-317 (3 runs) | 317.8 | | 307.7 | |

    After about 20 s the paths spread at every rate, 30 included, as the AI's cars get in the way. A short key press
    at 30 lasts whole frames of 33 ms, so a 250 ms tap comes to 231-264 ms of steering at 30 and 233-250 ms at the
    higher rates; the steering for the same time held is the same. Driven by hand at 60 fps afterwards: turns, wall
    scrapes, jumps and takedowns feel as at 30.

20. **Slow motion's clocks.** The clock 0x2d8238 counted whole ms. After a takedown's camera 0x2d4d88 sets the scale
    to 0.05, and 0.05 * 16 ms truncated to 0, so the clock, the scale and the world stopped until a frame happened to
    be slow enough. The world's own time (calls at 0x277d47, 0x2b603b, 0x2bb533) and the replay's record (0x2ff07a, one
    sample per 250 ms; its call at 0x2fa00f is wrapped, and the scale getter at 0x2ff08b answers) now gain what they
    gained at 30: `(int)(scale * 33)` per 33 ms, spread over the frames with the fraction carried. Counting exact time
    instead had ended slow motion about 0.1 s sooner than at 30. Slow motion after a takedown: 1.735 s at 30, 1.700 at
    60, 1.675 at 120 (1.617 / 1.592 before). Takedown camera 1.00-1.02 s at every rate.

21. **Gear changes, 0x3e8468.** A change counts 250 ms down by the frame's time and the drive returns on the frame
    that reaches 0, so at 30 it lasts 8 whole frames, 264 ms, and 250 ms at higher rates. A change now starts at 264 ms
    there (calls at 0x3f842d, 0x3fa032, 0x3fbaa0), only when the value was written by the game (item 31). Time without
    drive per change: 264 ms at 30, 266-267 at 60, 266-271 at 120 (250 / 250 before).

22. **Traction control, 0x2117f2.** Called once a frame by the player's controller (0x21518b), it moves the throttle's
    cap (`car+0x810`, the class's word 0x1eb) by a fixed 2.5 a frame: down to 10 while the gas is held and the driven
    wheels turn 10 m/s faster than the car, else up to 100. Its four reads of 2.5 (0x2118cc, 0x2118e8, 0x21191c,
    0x21193c) now get 2.5 times the frame over 33 ms. Found by the nitro test, as nitro spins the wheels: the cap was
    at 10 after 0.6 s at 60 and 0.35 s at 120 instead of 1.2 s at 30.

    | Nitro (Space 4.0-4.3 s after the car moves) | 30 fps | 60 | 120 |
    |---|---|---|---|
    | Nitro's timer (`car+0x16a8`, 6000 ms) and first phase (`+0x16cc`, 3000 ms), 0.5 s after | 5538, 2538 | 5516, 2516 | 5511, 2511 |
    | Speed at 4.25 s and 5.5 s, km/h | 126.7 to 176.9 | 125.9 to 176.1 | 125.4 to 176.7 |
    | The cap first at 10, before the fix | 5.75 s | 5.0 s | 4.75 s |
    | The cap at 5.5 s, after | 12.5 | 11.7 | 10.0 |

23. **The engine sound in top gear, and `NO_FAKE_SHIFT`.** The automatic gearbox (0x21375a) never changes gear at top
    speed by itself: with the gas held for 40 s, fifth held 19 s at 185-232 km/h with no change started and undone.
    The "gear changes" heard at top speed are the engine sound's. 0x4880e2 (the race object `game+0x104`, once a
    frame) keeps its own rpm in top gear (race `+0x6ec + 4 * car`), which climbs each frame to
    `(int)((1 - k) * rpm + k * target) + 1` (target the class's word 0x14f; k = 0.005, + 0.001 to 0.003 by the class,
    + 0.002 with nitro after its first 2 s). Past word 0x150 it drops by word 0x152 less 1000-1999 at random, plays
    the car's gear-change sound (and nitro's with nitro), and sets the race's flag `+0x78c`, which the springs' update
    (0x3f55e6) takes as a gear change for the body's jolt. That is the game's design, on the Mac too.
    - `HIGH_FPS_PHYSICS` (port fault: the climb is per frame, so at 60 it came twice as often): k is scaled by the frame
      (0x488c6a and the reads at 0x488c8f, 0x488cbf, 0x488cef, 0x488d28), and the `+ 1` (0x488d8f) becomes + 0 or + 1 by
      turns, 0.5 + 0.5 * frame / 33 ms on the whole. Sound rpm's rise per 0.5 s in sixth: +351, +320 at 30; +703,
      +586 at 60 before; +362, +330 after. The cycle: about 6-7 s at 30, 60 and 120 (3.3 s at 60 before).
    - `NO_FAKE_SHIFT` (enhancement, off under the preset): the game leaves the fake shift out of race type 5, the drag
      race (0x1ff54e, the race's `+0x150`), where the sound follows the car's real rpm (0x288296) as below top gear.
      The pitch is `(rpm - 2000) * (hi - lo) / (word 0x150 - 2000) + lo` per car (race `+0x1d0`, `+0x1d4`), and with
      nitro on anything over `hi` is set to the nitro pitch (`+0x1d8`). The first form of the key (a `jmp` at
      0x488b0a for every race) gave the real rpm in top gear everywhere. Measured with it (dev, Quick Race, gas held
      75 s, nitro at 30 s and 50 s, 60 fps): on the flat the real rpm moves with the speed (5-gear car, words 0x150 /
      0x14f 9000 / 10000: fifth at 9300-9900; 6-gear career car: sixth at 8300-8800), but past the flat top speed it
      sits at the limit, word 0x14f: the pitch held the nitro pitch through nitro (6.0 s at 7200, 4.8 s at 9800),
      then the limit's pitch with no change at all, up to 4.9 s (7888, 5-gear) and 2.4 s (10827, 6-gear).
      Now three sites, all checked first. The call at 0x488a36 (0x288296, the rpm the sound uses) goes to the port,
      which reads the race, the car and its index from the caller's frame (`[ebp+8]`, `[ebp-0x54]`, `[ebp-0x50]`, the
      return address checked), and the race type call at 0x488b02 answers 5 in top gear except with nitro, so the
      fake shift is skipped and its rpm kept at 0. The pitch goes to the car's engine mixer (0x203b04, then
      0x20178a), which smooths it, clamps it to the class's range and plays a set of looped samples, each with a range
      of its own (instance `+0x34c` / `+0x350`, base rate `+0x348`); a sample outside its range is stopped (20 of
      hysteresis). The last sample's range starts at `hi` and ends at the nitro pitch (5-gear car 7000-7200, 6-gear
      car 9600-9800): it is the limiter, and with the game's own rpm only nitro reaches it. The real rpm over word
      0x150 took the pitch into it on the flat, the stutter heard with the key's earlier forms (a recording: the
      engine's tone broke up 5 s into top gear at full speed; the probe: 1994 of 2043 top-gear frames on the flat in
      that range, 5-gear car).
      On the flat in top gear the port eases the real rpm from word 0x150 - 500 toward word 0x150 - 100,
      `knee + span * (1 - exp(-(rpm - knee) / span))`, so the pitch stays high and under `hi`. With nitro (vtable
      `+0x80` >= 0) the game's own climb, drop and shift sound run, held 1.5 s after and on until the fake rpm meets
      the flat value. While the road falls more than 4 % (the car's height `+0x270` against the distance from its
      speed `+0x794`, 300 ms filter, two wheels down at least; held 1.5 s) the real rpm is given, so past the flat top
      speed the limiter plays. With fewer than two wheels down for 0.25 s (a jump; the road's bumps lift wheels for
      up to 0.23 s) the rpm goes to word 0x14f at 10000 rpm/s, in any gear. Other differences at a change of state
      are let out at 4000 rpm/s, but not at a change of gear. The store of the jolt flag `+0x78c` (0x488c0a, 6 bytes)
      becomes `nop`s while the key is on, so the springs never jolt; the shift sound, which needs only the player's
      flag on the stack, stays. Drag races are left as the game has them. The other cars' branch (0x488e94) is not
      changed by this key (item 53 scales it under `HIGH_FPS_PHYSICS`).
      Measured with a probe on the mixer (dev, scratch copy, Quick Race, gas held): on the flat in top gear 0 frames
      in the limiter's range, 5-gear car at 60 (mixer value 6892 median, 6932 at most; the limiter from 7000) and
      6-gear car at 30, 60 and 240 (9062 median, 9344 at most at 240; the limiter from 9600). Jumps of 0.83-0.87 s
      gave 0.53-0.70 s of limiter at each rate, bumps none; nitro 1.2-1.9 s of limiter in 6-8 s of nitro, as the game
      has it. The jolt flag stayed 0 (0 frames at 30-240 with the key on, 7 in a run with it at 0, where the game's
      cycle ran every 6-7 s).

24. **Particles, 0x4b967e and 0x4b8b48.** The race's smoke, sparks and nitro flames are the game's own emitters
    (scene nodes of 0x2f0 bytes made by 0x4be07c, set up by name in 0x441860: `wheel_smoke`, `engine_smoke`,
    `sparks_bike`, `NOS_Muzzle3`). Their OnAnimate (0x4baf7c) and the affectors (0x4c28a0, 0x4c3144, 0x4c3ab6,
    0x4c42b6) go by time, but the count of new particles (0x4b967e, 0x4b8b48, called at 0x4bae0a and 0x4baaca) is
    `(unsigned)(0.5 + t * rate)` from the time gathered, keeping `fmod(t, 1 / rate)`, so a particle rounded up is not
    taken off and more frames make more. The two calls are wrapped: each emitter makes its particles once per about
    33 ms of frames (0.9 of it) with the summed time; a frame of 30 ms or more goes straight through, and emitters are
    found in a table of 1024 by address.

    | Particles made | 30 fps | 60 | 120 |
    |---|---|---|---|
    | Gas held, 2nd-6th second, a second, before | 72-94 | 128-142 | |
    | Nitro's 7 s, a second, before | 266-510 | 408-790 | |
    | Gas held, seconds 7-11 summed, after (2 runs at 30 and 60) | 446, 435 | 432, 379 | 403 |
    | Nitro's 7 s summed, after | 2714 | 2525 | 2386 |

25. **Skid marks, 0x26c17e.** Each car has four wheel trails (`car+0x1614`, nodes of 0x184 bytes made in 0x43f592):
    skid marks (`Car_Skidmark.tga`, a ring of 32 segments, a new one when the wheel is 0.24 units from the last point,
    width 0.44) and nitro trails (`Car_Nitro_Streak.tga`, a ring of 4, 0.32, 0.6). The trails' update 0x26c17e (from
    drawAll 0x241d38) runs each trail's step 0x26b6be, which adds a segment once the wheel has moved 0.24 units and maps
    one texture tile onto each. Above about 26 km/h at 30 that is every frame, so at 60 the segments were half as long,
    the mark half as long and its texture twice as tight. 0x26c17e now runs once per 33 ms of frames (0.9 of it).

    | Segments a second / mean length | 30 fps | 60 before | 60 after | 120 after |
    |---|---|---|---|---|
    | Start (all cars) | 1164 / 0.522 | 1725 / 0.336 | 1137 / 0.519 | 1125 / 0.510 |
    | Turning, 8 s later | 124 / 0.921 | 240 / 0.437 | 120 / 0.862 | 112 / 0.948 |
    | Turning, 9 s later | 120 / 1.194 | 240 / 0.581 | 120 / 1.151 | 120 / 1.188 |

26. **The engine's idle before the start, 0x3e7c30.** Below top gear 0x4880e2 sets the pitch straight from the car's
    rpm, with no filter of its own, and the gear changes up came at the same times at 30, 60 and 120. One thing
    differed: before the start (0x28a4de, the countdown 0x28b27e, 0x28c7f2) the game puts every car's rpm at 2500 each
    frame, and the rpm filter takes one step from there to 2250 at 30. With the filter's share per frame one step gave
    2367-2375 at 60 and 2434-2468 at 120, by turns: a higher, wavering idle (pitch 1307 at 30, 1450-1460 at 60). Those
    three calls are wrapped and put the rpm at floor(2250 / share) + 1, so the step ends at 2250. After: rpm 2250 and
    pitch 1307 at 30, 60 and 120; gear changes up at 7.73 / 7.72 / 7.76 s, 9.35 / 9.34 / 9.42 s, 12.78 / 12.77 /
    12.86 s.

27. **Wheels in the career's closing cutscene, 0x2847fa.** The win shot (race state 0x3b) moves the cars along a path
    in slow motion (scale 0.05). It sets each wheel pair's spin (car `+0x40`, `+0x44`, 0x2852be) to the distance
    covered over the race's ms / 1000 (0x284930), and 0x418994 adds 0.001 * ms * spin to the spin angle (`+0x48`,
    `+0x4c`). Slow motion's ms are whole (`(int)(ms * scale)`): 1 every frame at 30, but at 60 item 20 spreads 1 ms per
    33 ms, so about every other frame gets 0. Then 0 / 0 made the spin NaN, the angle kept it (`fmodf`), and the wheel
    and rim nodes were drawn nowhere: every car without wheels after a won Elimination race in chapter 4. Found with a
    script that wins that event by five forced takedowns; a per-frame NaN scan found the frame and a hardware watch on
    `+0x48` the writer. The call at 0x284950 is wrapped: a spin that is not a number leaves the last one, as a 0 ms
    frame moves nothing. After, at 60: wheels and rims drawn, no NaN. The loss cutscene (0x3f)
    showed its wheels at 60 before too.

28. **The AI's steering, 0x414ec4.** The race update 0x48d276 calls each AI car's update 0x414ec4 (its controller at
    `car+0xfbc`) once a frame. Outside the drag race the steering `car+0xf00` becomes
    `0.5 * old + 0.5 * 0.3 * the way to its line` (the shares read at 0x4151c7 and 0x4151dd), clamped to 0.09, and the
    controller 0x213df8 puts it on the wheels as it is, so at 60 the AI steered twice as quickly. The two shares now
    get the camera direction's host floats, 0.5 per 33 ms. 9 AI cars, 55 s, 3 runs each, steering on one 30 Hz grid:
    change per second 0.024-0.028 at 30, 0.027-0.030 at 60 before, 0.027 after; its part faster than 0.3 s
    0.00066-0.00083, 0.00081-0.00092 and 0.00072-0.00078. Read in the code as going by time: nitro (4 s and 60 s
    timers in 0x414d0e, 0x410dc6, the drag race's clock 0x9cbefc), lane changes (0x41244c), avoiding (0x412932), the
    slide (0x41450e) and the target speeds (0x411718). The AI's gas and brake go to the car as key bits (0x410ff4).

29. **The drift's score, 0x43d2ae.** While the car drifts, its update 0x447dd4 calls 0x43d2ae each frame (at
    0x447e08), which adds `ms * 100 / 1000 * multiplier` to the points (`car+0x1808`) and cuts the sum to a whole
    number. The multiplier (`+0x180c`) is the base (`+0x11d4`) plus one per 2 s of the drift (`+0x1810`), at most 10.
    The cut is each frame's: at 30 a multiplier of 1 made 3 points per 33 ms (0.91 of 100 a second), at 60 1 per 16 ms
    (0.60), at 120 none. The call is wrapped: in a frame shorter than 30 ms the game's points are put back and the car
    gains `(unsigned)(3.3 * multiplier)` over 33 ms of the frame's time, with the fraction carried within the drift.
    Gathering frames into 33 ms instead lost the end of a short drift. Rio, Day > Drift, gas held, a tap of S with each
    turn:

    | What | 30 fps | 60 | 120 |
    |---|---|---|---|
    | First drift of about 0.56 s at multiplier 1, before | 51 | 34 | 0 a frame by the code |
    | Same, after (share of 100 a second) | 51 (0.909) | 51 (0.899) | 49 (0.891) |
    | A short drift after a crash, banked | 6 (66 ms) | 4 (50 ms) | 1 (16 ms) |

    Read as not tied to the frame: nitro items on the track (0x47108a, taken within 100 units, one charge,
    `car+0x16dc`, at most 4), Space spending one charge a press, `Game_GiveNitroCharges` (0x465730). Time Attack's clock
    at 30 and 60, two shots 10 s apart: 2:01 to 1:51 at both.

30. **The race camera, 0x41bce4.** The race (camera mode 3, view 3) runs 0x41bce4, then 0x41a4a2, each frame. Besides
    item 15's filters, 0x41bce4 has more that work per frame:
    - `+0x50`, the camera's turn, follows its aim by a slerp (0x289d56, call at 0x41cd75) of 0.35 a frame (0.5, 0.6, 1
      or `+0x88` in other cases); at 60 it swung after the car twice as quickly, most visible after a wall's bounce and
      in spins.
    - `+0x90`, the field of view's widening with speed, moves toward its value by at most 0.2 a frame (0x41be48,
      0x41be5d, 0x41bebf): from 4 to 0 in 1.2 s at 30, 0.6 s at 60, 0.3 s at 120 after a wall stops the car.
    - `+0x200`, the slide's lean, follows by a slerp of 0.13 a frame (0x41c8c0) and aims at 6 x the angle between the
      frame's travel and the car's heading (0x41c6d7), which is one frame's turn. The aim now gets 6 / frame and the
      lean's reading (0x41d7b0) is 180 again. The lean is put back to none when the frame's travel (0x401e7c) is under
      0.1 (its square under 0.01 at 0x41c548): 11 km/h at 30, 43 km/h at 120; that is now 0.01 x frame².
    - `+0x1c0`, `+0x1cc`: the push away from walls between camera and car, 0.3 a frame (0x41e9ee, 0x41f0a8).
    - `+0x1f4`, `+0x240`: (target - x) / 10 a frame (0x41de84, 0x41deb8, 0x41f8ba); `+0x240` follows the car's slide
      (`car+0x8c8`) and turns the view by 0.06 of it (`+0x244`).

    Shares go through 1 - (1 - share)^(frame / 33 ms), the step through 0.2 x frame / 33 ms, and the tenth through
    1 / (1 - 0.9^(frame / 33 ms)). An earlier audit compared the camera's words by their share of the mean, which hides
    small changes in large numbers, and drove straight, where a lag does not show. Recorded per frame, gas held, the
    left arrow 5-7 s after the start, the wall at 5.66-5.69 s, values at 30 / 60 / 120:

    | What, when | Before | After |
    |---|---|---|
    | Field of view's widening, 5.8 s | 2.82 / 1.93 / 0.16 | 3.02 / 2.99 / 2.95 |
    | Same, 6.0 s | 1.62 / 0 / 0 | 1.82 / 1.78 / 1.74 |
    | Slide's lean (`+0x200` x), 5.5 s | 0.058 / 0.038 / 0.021 | 0.058 / 0.057 / 0.056 |
    | Slide's swing (`+0x240`), 5.3 s | 0.221 / 0.332 / 0.436 | 0.221 / 0.215 / 0.210 |
    | Camera's lean (`+0x218`), 5.5 s | 0.516 / 0.666 / 0.735 | 0.516 / 0.493 / 0.476 |
    | Camera's lean at 6.3 s, 60 / 120 (car at about 16-19 km/h) | 0.805 / 0.277 | 0.976 / 0.966 |

    Before the hit every camera word agrees within about 5%; after it 60 and 120 agree, and 30 parts from them because
    the car does (item 38).

31. **`FRAME_RATE`, and rates above 120.** `FRAME_RATE` (30-240, 0 = the monitor's, kept in 30-240) sets the pacer;
    `FASTFIVE_FRAME_MS` (and a `FRAME_MS` line left in an older ini) wins when set. The game's frame timer is an
    `NSTimer` of 1/120 s, which held every rate above 120 at 120, so a frame timer now ticks at least as often as the
    pacer (`shimsfnd.c`). Uncapped with vsync off: 220-268 frames a second before item 12, held by the CPU (about 3.5 ms
    a frame), the same with `MSAA` 0, 4 or 8. Two faults of the port's own fixes showed only above 120:
    - The gear change (item 21) restarted when the timer, counting down, hit 250 again (264 - 7 - 7 at 144 fps):
      298-326 ms, and 10-140 km/h in 4.82 s instead of 4.67. Only a value the game wrote counts as a start now.
    - The shares had been set between frames from the time the game wrote in the frame before (0x9c89e0). At 240 the
      frames go 4, 5, 4, 5 ms, and a 5 ms floor on a 4 ms frame (item 16) made a car in the air fall 16% harder (34.5
      against 31.8). They are now set from the frame's own ms by the wrapper on 0x277c96.

    | What | 30 | 60 | 144 | 240 |
    |---|---|---|---|---|
    | 10-140 km/h, gas held | 4.66 s | 4.70 | 4.70 | 4.70 |
    | A gear change | 264-266 ms | 266-267 | 264-270 | 265-271 |
    | Fall from 10 units, standing start: gravity / time to land | 31.9 / 0.83 s | 31.9 / 0.85 | | 31.8 / 0.85 |
    | Takedown's slow motion | 1.72 s | 1.70 | 1.69 | 1.69 |
    | A 250 ms steering press, heading after 0.5 s | +0.088 | +0.079 | +0.078 | +0.079 |
    | Drift points, same first drift | 51 | 52 | | 50 |
    | Particles made a second (drift race) | 79 | 81 | | 79 |
    | Skid trail segments a second, mean length | 120, 0.94 | 120, 0.92 | | 124, 0.92 |
    | Engine sound: mean pitch, gear changes at | 2558, 7.7/9.3 s | 2535, 7.7/9.3 | | 2584, 7.7/9.3 |

32. **Checked and left as they are.**
    - **Screen shake.** Set only by a cutscene script's `set_shake` (0x227812) or a level trigger with `Time` and
      `Intensity` (0x467392), both through 0x4199c8 (camera +0x30c ms left, +0x310 ms in all, +0x314 intensity, +0x324
      speed = -20 x intensity), and applied only by the race camera through 0x41a28a, all by the frame's ms. A probe
      starting a 3 s shake every 10 s: the same size, length and pace at 30, 60 and 120 (first 500 ms: largest offset
      0.978 / 0.983 / 0.983, 5 turns each); only the last half second differs, where the turns come faster than the
      frames at 30.
    - **The HUD and menus.** UI pages (manager 0x316534) get the frame's ms; sprite animations go by time (0x3212e0:
      ms / 41.7 ticks), the countdown counts ms (0x28b27e), widgets fade and blink by ms (0x359502). The sprite whose
      step 0x2e2f80 moves one tick a call (vtable 0x992098) is never made. A probe on every call of the sprite library's
      paint frame 0x2e0bb4 (63 places), paint 0x2dee56 (38) and text 0x2dd8ec (32), start-up to the end of a race:
      30 and 60 agree within 1% for nearly all (the race's icons at 0x2e0df4: x 54.5 / 54.7, y 30.4 / 30.5 a second).
    - **Decoration only:** the garage's turning filter 0x29afa8 and the spring in 0x43166c (a swinging decoration: a
      random push each frame, 0.9 kept per bounce).

### Graphics, display, log and platforms

33. **`MSAA` and `ANISOTROPIC_FILTERING` (enhancements, 0 under the preset).** A GL probe in a Quick Race: the 3D scene
    goes into two ping-pong FBOs (colour textures at 1.2x the resolution, 2304x1296 at 1920x1080, sharing one depth
    renderbuffer); no `glReadPixels` or `glCopyTexSubImage2D`. So a multisampled window would change nothing. `MSAA`
    (0, 2, 4, 8, capped at `GL_MAX_SAMPLES`): each game FBO with a colour texture and a depth renderbuffer of the same
    size gets a twin with a multisampled colour renderbuffer and a multisampled twin of its depth renderbuffer, shared
    as the game shares it. Binding the game's FBO binds the twin; binding another resolves it into the game's texture
    first; `glGetIntegerv` answers the game's own names. `ANISOTROPIC_FILTERING` (2-16, capped at the GPU's maximum):
    the game sets 1 on most textures and 8 on about 80 in a race, mostly bilinear; every mipmapped 2D texture gets at
    least N and trilinear filtering. A difference map of one frame shows changes only on edges and the textured
    ground. Cost on the integrated AMD graphics, uncapped race: 123 fps off, 101 with `MSAA` 4 + AF 16, 91 with
    `MSAA` 8; none on the RTX 3050 Ti (CPU-bound).

34. **`DPI_AWARE` (port setting, Windows, as set under the preset).** The process was system aware
    (`SetProcessDPIAware`): real pixels only at the scale Windows had at sign-in, and a blurred, stretched window on a
    monitor of another scale or after the scale changed. `1` = per-monitor v2 (`SetProcessDpiAwarenessContext`; Windows
    8.1's per-monitor call, then the old call, on older Windows). On a scale change SDL keeps the client size in pixels,
    and the host fits the window to the game's resolution or the largest window of its shape in the work area
    (`fastfive_gl_display_scale_changed`). `0` = unaware: the game sees a smaller screen (1536x864 on 1920x1080 at
    125%). The DPI call comes after the settings are read (`fastfive_config_load`, then `fastfive_platform_early`).
    Checked on a laptop screen at 125%: full screen and windowed clients of 1920x1080 and 1751x985 pixels, clicks
    landing; `0` gave 1536x864 with clicks landing; a `WM_DPICHANGED` sent by a temporary test aid (120 -> 144 -> 96 ->
    120 dpi) kept the client at 1751 pixels wide.

35. **Log, error box and crash dump (port need, `LOG`).** A log or dump sent with a bug report must not carry the
    player's name or folders, and a release has no console. The log writes the Windows user's folder as `%USERPROFILE%`
    (`$HOME`), the exe's as `%EXE%` and the `.app` as `%APP%`, in UTF-8 and ANSI, either slash, any case. Every stop
    goes through `fastfive_fatal` (dump, log closed, cursor freed, sound stopped, then a message box on its own thread).
    `cache/FastFive.dmp` (`crashdump.c`, dbghelp from System32, on its own thread) holds threads' registers and stacks
    and the module list without folders; every copy of the three folders and of every environment value is blanked at
    the same length, and in the stacks every string holding one of those folders' names too, as a path there can be half
    overwritten by another. A dump that cannot be cleaned is deleted. Linux writes an ELF core file
    (`crashdump_linux.c`) cleaned the same way, plus the machine's name. Checked: `FASTFIVE_TEST_FATAL` 1-4 gave the
    box, exits 6/3/9/6 and dumps with no user name, computer name or project folder in ASCII or UTF-16; `LOG=0` gave the
    box and no files.

36. **SDL3 (port need).** The window, context, keyboard, mouse, pads and sound moved from the host's own Win32 code
    (XInput, winmm, waveOut) to SDL3, so the same host runs on Linux. Nothing the game sees was meant to change.
    Keys: SDL events become the same Cocoa events as before; letters and punctuation go by their label on the
    player's layout, the number row by place; a key message with only a key code gets its scan code before SDL reads
    it. Pads: SDL3's gamepad API in the game's layout, XInput's dead zones on Xbox pads; a pad button skips the logo
    movie (off under the preset). Sound: the render callback on its own thread into an SDL stream (256-frame slices,
    about 93 ms queued); SDL follows a change of the default device. One change seen: the app delegate now gets
    `windowDidBecomeKey:` when the window first shows, as on a Mac. Checked: the same frames as the Win32 host,
    Alt+Enter, the close box, the logo skipped by Esc and by a virtual pad, 0 sound underruns.

37. **Linux (port need).** One source, a 32-bit program. See [Windows and Linux from one
    source](#windows-and-linux-from-one-source). Items 5 and 6 were found by it. Checked in WSL2 (Debian 13, Mesa
    llvmpipe, about 14 fps in a race): the same stage 1 as on Windows, the logo movie with sound through ffmpeg, title,
    menu, garage and a Quick Race, 0 underruns, the icon, Alt+Enter, the close button (exit 0), crash tests 1-4 with
    core files gdb reads and no user, home or project folder in them.

### Open questions

38. **Wall scrapes at high frame rates (cause found, partly fixed).** Item 30's run (Quick Race, gas held, the left
    arrow 5-7 s after the start, the wall at about 5.65 s) with a probe on each step of the car's physics: the steps
    0x3f7596 and 0x3f72b4, the scrape 0x3f263e, the hit 0x3f3b9a, the angular integrator 0x402306, and inside the
    scrape the velocity scale (0x248280 at 0x3f3996) and 0x3f187c (call at 0x3f39be).
    - **Where the speed goes.** All of the loss is in 0x3f263e, and nearly all of that in 0x3f187c: it takes
      `min(10 x local_14, forward speed)` off the forward speed each frame (0x3f1efd, already scaled by the frame),
      with `local_14 = (into-wall speed / 80) x sin(...)` (lerp 0x215262 over 0..80). The scrape's own scale
      (`1 - L x g`, L = 0.25 / 0.35 / 0.15 x dt or 0.4, g = 0.05 + 0.95 x the contact timer `+0x380` / 700) is about
      1% per 33 ms at every rate.
    - **Fixed (item 42):** the spring kicks in 0x3f187c and 0x3f3f8a.
    - **Left as it is:** at 60 fps and above the front-left wheel's ground ray reaches the wall's raised base one frame
      before the car's body touches the wall (its height 0.088 above the other three wheels at the frame of the hit).
      The suspension 0x3ed880 takes that step as a launch, the front axle leaves the ground for about 0.1 s (bit
      0x10000 of class word 0xe8), and the slide model 0x3ec994 then gives no yaw (`+0x8c8` stays 0), so the car turns
      away from the wall later and 0x3f187c takes less. At 30 fps the car moves 1.3 units a frame: the body's contact
      and push-out come in the same frame and the wheel never reaches the base. Shifting the steering by 10 or 30 ms
      gave the same result at 30, so it is not the phase of the frames. It is the collision sampled more finely, not a
      step that misses the frame's time, and making high rates sample like 30 would change the collision itself.
      Speed 0.3 s after the hit, km/h: 30 fps 53-57 (5 runs), 60: 66-67 (2), 120: 73-74 (2), 240: 76 (1), uncapped
      (about 270 fps): 76-78 (5).
    - **Tried and taken back:** keeping the ground tolerance of 0x3ed880 (0x3ee211, 0x3ee244) at its 30 fps distance.
      It is `0.8 x dt` (a speed of 0.8 units/s) and decides when a wheel leaves the ground over a crest, so a fixed
      distance would hold wheels down over ramps at high rates; item 16's scaling stays.

39. **Other camera views and modes (read in the code).** Read for per-frame steps, as items 15 and 30 were found:
    0x41fdec (an orbiting camera) turns by the mouse's motion and by the car's own change of the frame (0x4220fc,
    0x422126), sums that come to the same at any rate; 0x423ec0 (the scripted path: the countdown's and cutscenes'
    cameras) moves by `ms / duration` (0x2d4e78) through the linear lerp 0x215262; 0x42048e (a free camera) moves by
    speed x ms; 0x41aaf0 only reads the camera's state. The views of camera mode 3 run 0x41bce4, whose per-frame steps
    are all scaled (item 30) whatever the view. A scan of the whole game for floats kept across calls and changed by a
    constant share with no time in the statement finds only 0x41a4a2 and 0x41bce4's, both scaled. Item 20 has the
    takedown camera's length.

40. **Start-up frames and the game's GL checks.** A sampling profile of the main thread from outside (about 1 sample
    a ms, each tagged with the frame number): the 7.7 s "frame" before `GS_Init` is the logo movie, which plays in
    its own loop. The long frames are 102 (about 0.34 s, `GS_Init`) and two of 0.24-0.30 s while `GS_MenuMain_Load`
    loads: in both, `glLinkProgram` (28-44% of the frame) and `glCompileShader` (10-22%) for the materials the
    collada loader makes (`createMaterialRendererForProfile<GLES2>`, 0x5eeab0), then `fopen` (7-16%) and texture
    uploads (9%). Over the whole start-up the main thread spent about 0.34 s linking, 0.16 s compiling, 0.19 s
    uploading textures and 0.49 s in `fopen` (item 45). The game asks for each shader's and program's status and
    lists their uniforms right after, so the driver cannot compile behind it. The game's `glGetError` stays (it
    deletes a buffer on an error), and its `glMapBuffer` already goes through `STREAM_VBO`'s wrapper. Measured again
    with item 48's counters, in five starts on the same machine, the shaders took about 16 ms of the whole start and
    frame 102 was 86-101 ms with or without the cache: the shader share of the first profile did not come back (it
    was likely NVIDIA's own shader cache being filled). Frame 417 (0.24-0.26 s, `GS_MenuMain_Load`) is the textures:
    in a new profile of frames 416-417 the main thread was in the PVRTC unpacking (`pv_rows`, `pv_unpack`,
    `pv_twiddle`, about 110 ms of 335), waiting for its worker threads and in `ntdll` (about 160 ms, the waits and the
    file opens), and in the game's own code (45 ms). It happens behind the load screen. Timed inside the frame (dev
    build, a probe since removed): PVRTC 101 ms for 126 textures (12 MPixel), 2800 opens 24.7 ms (1190 of them failed
    in the kernel, every one a new spelling), 126 uploads 27.6 ms, and the game's own code. With item 9's band decoder
    and item 45's folder listings the frame went from 241-264 ms to 122-129 ms (PVRTC 16 ms, opens 6 ms), and frames
    437 and 450 from 105-114 to 71-74 and 89-91 ms. What is left is the game's: the uploads (`glTexImage2D`, 27 ms),
    its `glGetError` after each one (0x750db0), which waits for NVIDIA's threaded driver to take the texture (21 ms),
    and the `memset` of each new buffer in its allocator (0xee540, about 45 ms with the first touch of the pages).
    These stay as the game makes them.

41. **The App Store receipt check.** 0x4d8e9d returns 1 in this copy, so the receipt code (the only `ifstream` user)
    never runs, and its 23 imports (libcrypto 0.9.8, Security) stay weak and NULL.

### Added after the first audit

42. **The wall's spring kicks (`HIGH_FPS_PHYSICS`).** While the car presses into a wall faster than 1 unit/s
    (0x3f187c's `param_2`, the into-wall speed), each frame adds 10 or -10 to the `+0x10` of the four springs
    (`+0x948`, `+0x994`, `+0x9e0`, `+0xa2c`, through 0x400156), and 0x3f3f8a does the same against a car: 16 places in
    each (0x3f1f95-0x3f23e8, 0x3f4d5d-0x3f50c5). They now read 10 x frame / 33 ms (`s_10`) or its negative. Found by
    item 38's probe. Highest spring value in the 0.45 s after the hit: 0.34-0.36 at 30 fps; 9.9-10.3 at 120 before,
    0.35 after; 0.8-1.5 at 240 and uncapped, from item 38's wheel step.

43. **`PRECISE_WAIT` (speed-up, on under the preset).** The pacer slept in whole ms and spun the last 1-1.5 ms of every
    frame in `Sleep(0)`. It now sleeps on a high-resolution waitable timer (`CreateWaitableTimerExW` with
    `CREATE_WAITABLE_TIMER_HIGH_RESOLUTION`, a plain one where that fails; `nanosleep` on Linux) until a margin before
    the deadline and spins the margin with `pause`. The margin is learnt: the 90th percentile of how late the last 64
    sleeps woke, plus 0.05 ms, within 0.05-2 ms. The run loop's short waits use the same. Main menu at 60 fps, the
    process's CPU over 12 s, one run each: 19.3% of a core before, 15.0% after.

44. **`BACKGROUND_THROTTLE`, and the pause on minimizing.** The game pauses itself when its window stops being the key
    window (`-[FastFiveAppDelegate windowDidResignKey:]` calls `managePauseState:` 1, as on a Mac) and stops drawing.
    SDL reports a minimize without a focus loss, so a minimized game was not paused (no `windowDidResignKey:` in the
    log) and went on drawing: 3.6% of a core in the main menu. The port now sends `windowDidResignKey:` on a minimize
    and `windowDidBecomeKey:` on a restore with the focus, once each (port fault, no key, on under the preset: a Mac
    window sent to the Dock stops being key). Minimized after that: 0.3% of a core. `BACKGROUND_THROTTLE` (on, off under
    the preset): without the focus a frame takes at least 1000 / `BACKGROUND_FPS` ms (30), minimized 1000 /
    `MINIMIZED_FPS` ms (10) with `glFlush` instead of the swap and the 1 ms timer period given back; it matters where
    the game draws on without the focus. 0 sound underruns in the minimize test.

45. **`FILE_MISS_CACHE` (speed-up, on under the preset).** From the start to the main menu the game opened 5239 files:
    84 opened and 5155 did not, the same names in up to seven folders of the bundle again and again (`glsl.config` 1728
    times). A read-only open that fails for a path inside `FastFive.app` is remembered by its spelling, and the same
    spelling fails at once afterwards with `ENOENT`; paths outside the bundle are always looked for, and an open for
    writing inside the bundle forgets every miss. With it the longest frame of the menu load went from 269 to 238 ms and
    the 104 ms frame at `GS_Init` went under 100 ms (one run each). Most of the misses left were new spellings, each a
    kernel call once: the first time a folder of the bundle is asked about, it is listed (`FindFirstFileEx`, `readdir`
    on Linux) and a name that is not in it fails at once. Windows matches ASCII names without case, as NTFS does; a name
    it would bend (an 8.3 name, a trailing dot or space, a stream, a byte above 127) is asked of the file system. A
    folder that does not exist answers every name, and so does one whose name cannot exist (the game's
    `res/Glitch/C:\...` spellings, `ERROR_INVALID_NAME`). An open for writing inside the bundle forgets the listings
    too. To the main menu: 5161 failed opens with `FILE_MISS_CACHE=0`, 1658 with it, the same 78 files opened in the
    same order (`FOPEN_TRACE=1`); in frame 417 the opens went from 23.5 to 6.0 ms. With only 84 good opens, keeping
    streams open between opens would gain nothing here.

46. **`SPIKE_MS` (diagnostic, every build).** With `SPIKE_MS=<ms>` in `[Log]`, a frame longer than that is logged with
    its number, its length, the game's work in it, the present's share and the game state's name, for example
    `[spike] frame 421: 238.5 ms (its work 238.3 ms, of it the present 0.1 ms), in GS_MenuMain_Load`. At most 10 lines a
    second, the rest counted; not while the throttle slows the window. `LOG` moved to `[Log]` with it, so a release
    build's file has no `[Diagnostics]` section; an older file keeps `LOG` where it is, as sections only group keys.

47. **Volume and media keys (port fix, no key).** The browser, volume, media and launch keys (0xA6-0xB7) reached SDL
    as keys, never Windows' default handling. They now go straight to `DefWindowProcW`, which makes the
    `WM_APPCOMMAND` that changes the volume and shows its display, and never to the game, as on a Mac, where the system
    takes them first. The game's sound is mixed in software and handed to SDL; nothing in the port sets the system's
    volume. The display over full screen: item 54.

48. **`SHADER_CACHE` (speed-up, on under the preset).** Each program the game links is kept as the driver's binary
    (`glGetProgramBinary`; GL 4.1 or `ARB_get_program_binary`, and at least one binary format) in
    `savegame/shadercache.bin`, keyed by a 64-bit FNV-1a hash of its shaders' sources as the driver got them (after
    item 5's fixes), the attribute locations bound before the link (the game binds none) and `GL_RENDERER` and
    `GL_VERSION`. The next start hands the binary back with `glProgramBinary` and checks `GL_LINK_STATUS`; a shader
    whose source is in the file is not compiled at all (it answers `GL_COMPILE_STATUS` 1 and an empty log, as it did)
    unless a program of it has to be linked after all. A refused binary (a new driver) is linked as before, its GL
    error kept from the game, and stored again; a file of another driver or version starts over, and a damaged entry
    ends the file there and it is written again. A new program's binary is read one a frame after the present,
    because reading it waits for the driver to finish the program (238 ms in one frame when read at the link, 76 ms
    spread over 54 frames after). File: `GLSC`, version, the driver's hash, the count, then {key, shader count,
    shader hashes, format, length, check, binary}; 575 KB for the 54 programs. Tested on the RTX 3050 Ti, dev build,
    from a start to the main menu: first start 106 compiled, 54 linked, 54 stored; later starts 0 compiled, 54 from
    the file in 6.4-7.2 ms against 16 ms of compiling and linking; a file cut 1000 bytes short (53 kept, 1 linked); a
    binary format changed in the file (refused, linked, stored again). Frame 700 of the main menu was the same,
    byte for byte, with and without it. NVIDIA keeps a shader cache of its own, so the gain there is about 9 ms a
    start; a driver without one compiles and links all of them at every start. The start-up's long frames are not
    shaders (item 40).

49. **`GPU_PROFILE` (port setting, as set under the preset).** `auto` (the default) finds out at each start whether the
    GPU the game draws on is integrated or discrete, for `MSAA=auto` (2 integrated, 4 discrete) and
    `ANISOTROPIC_FILTERING=auto` (4 and 16); `integrated` or `discrete` skips the test. A number in the file or in
    `FASTFIVE_MSAA` / `FASTFIVE_ANISOTROPIC_FILTERING` wins, and so do the preset's 0s; the profile is still found out
    for the log. Windows (`shims/gpuprofile.c`): when stage 2 begins, a thread loads `dxgi.dll` and `d3d11.dll` (no new
    import), makes a Direct3D 11 device on each hardware adapter and reads `UnifiedMemoryArchitecture`
    (`D3D11_FEATURE_D3D11_OPTIONS2`); at the GL context (`fastfive_glx_init`) the adapter of `GL_VENDOR` is taken, the
    one whose name is in `GL_RENDERER` when there are two. Linux: the GL vendor's only card in `/sys/class/drm` on PCI
    bus 0 is integrated. Otherwise, or with no answer in 2 s, the renderer's name decides: Intel integrated but Arc A, B
    and Pro; AMD integrated for "Graphics", a 3-digit M or S model or an APU code name, discrete for RX, Pro, HD and R9;
    NVIDIA discrete but Tegra; software renderers integrated. The log names each adapter, the profile, how it was found
    and the renderer. Tested with a test program built from the same source (a hidden window, no input) on the RTX 3050
    Ti + AMD Radeon laptop: unified memory no on the RTX, yes on the AMD; GL on the RTX gave discrete; the AMD's GL
    names with the same adapters gave integrated; the probe took 235 ms on its thread (it wakes the RTX);
    `GPU_PROFILE=integrated` and an unknown value worked as described. 24 renderer names (Windows, Mesa, WSL's D3D12)
    all came out as expected; the Linux build of the test program ran in WSL (no card of the GL vendor in sysfs, so the
    name decided). A game start (Windows dev build, 30 s to the main menu, no input, `MSAA` and `ANISOTROPIC_FILTERING`
    set to `auto` through `FASTFIVE_*`): the probe had ended before the GL context was made, so the window waited 0 ms
    (the log's "the window waited N ms" line is written only when it does wait); the log named both adapters, profile
    discrete by D3D11 unified memory, `MSAA=auto (4 on this discrete GPU)`, `ANISOTROPIC_FILTERING=auto (16 ...)`; the
    menu loaded, no fault, 0 audio underruns. Item 33 has the integrated graphics' frame
    rates (123 fps off, 101 at 4 / 16). A `FastFive.ini` written by an older build keeps the
    numbers it has (`MSAA=4`, `ANISOTROPIC_FILTERING=16`); a key it lacks is added at its end with the default, `auto`.

    The Video Menu's GPU row (item 51) shows the name of the GPU the game draws on, not the profile
    (`fastfive_gpu_name`): the D3D11 adapter picked above (`DXGI_ADAPTER_DESC1.Description`), else `GL_RENDERER`
    (with `GPU_PROFILE` set, and on Linux, where sysfs has only PCI ids). Cleaned: cut at the first `/` (`/PCIe/SSE2`);
    non-ASCII bytes, `(TM)`, `(R)`, any other `( ... )` (Mesa's driver details), " with Max-Q Design", " Laptop GPU",
    " Laptop" and a leading "Mesa " dropped; over 28 characters the vendor word goes, then the last words. The row is
    locked with no suffix (`MU_LOCK_INFO`, before the preset's `(Mac)`): arrows greyed, keys and Default do nothing.
    `GPU_PROFILE` stays a file and `FASTFIVE_GPU_PROFILE` key, still logged at each start with the name. 14 names
    through the same function (a test program): "NVIDIA GeForce RTX 3050 Ti Laptop GPU/PCIe/SSE2" -> "NVIDIA GeForce
    RTX 3050 Ti", "AMD Radeon(TM) Graphics" -> "AMD Radeon Graphics", "Mesa Intel(R) UHD Graphics 620 (KBL GT2)" ->
    "Intel UHD Graphics 620", "AMD Radeon Graphics (radeonsi, renoir, LLVM ...)" -> "AMD Radeon Graphics", "NVIDIA
    GeForce GTX 1650 with Max-Q Design/PCIe/SSE2" -> "NVIDIA GeForce GTX 1650"; none over 28 characters. In the game
    (Windows dev build, window shown, keys posted to it): "GPU: NVIDIA GeForce RTX 3050 Ti" between the arrows,
    greyed; Right and Left on the row changed nothing; the same with `FASTFIVE_GPU_PROFILE=integrated` (logged
    "profile integrated (GPU_PROFILE)", name from `GL_RENDERER`) and under the preset.

50. **The GamePatch page, first form (port setting UI).** The row list and layout are replaced by items 51, 52 and 54;
    the widget notes and the way the page is built still hold. Main menu > Options > GamePatch changed nine keys while
    the game runs: `ORIGINAL_MAC_EXPERIENCE`, `HIGH_FPS_PHYSICS`, `FRAME_RATE` (Auto = 0, 30-240), `NO_FAKE_SHIFT`,
    `GPU_PROFILE`, `MSAA`, `ANISOTROPIC_FILTERING`, `BACKGROUND_THROTTLE` and `SHADER_CACHE` (`(Restart)`: shaders are
    built at the start). A change applies at once and is written to `FastFive.ini`. Under the preset only the rows the
    preset does not fix are shown (Original Mac, GPU Profile). A key with a `FASTFIVE_<KEY>` variable shows `(Env)` and
    stays. `DPI_AWARE`, `NO_AUDIO` and the other start-up keys are left out.

    The game's menus are its own widget system, not gameswf: the `.swf` names in the binary (`soundOptions.swf`,
    `select_video_options.swf`, ...) are a table no menu reads. The UI manager (0x276fd0) keeps a page stack (+0xc),
    the pages (+0x18) and their containers (+0x54), switches pages by the messages `goto_screen:%d` and `prev_screen`
    (0x315fa4, page found by its id at `+8`), and clears the widgets' click flags at each update (slot `+0x38`). The
    main menu object (manager `+0xd0`, ctor 0x36b1b6) is built page by page by 0x36d3f6(menu, page), pages 1-0x2e,
    from one place (0x3190a2; the last call is 0x3198fa), and deleted with the manager's pages and containers
    (0x319df6). `GS_MenuMain`'s update (0x2aa6dc, vtable slot 0x991684) polls the widgets: text buttons (0x3440ec,
    byte `+0x70` through slot `+0x78`) and arrow buttons (0x3251cc, byte `+0x40` through slot `+0x90`, then
    `+0x50`(2)). Options is page 0x0b: five text buttons in slots 1-5 of layout sprite 0xb3 (Sound, Video Menu,
    Controls, Language, Tutorial), their box at `+0x28`/`+0x2c`. Video Menu is page 0x0d (container 0x3a): two rows of
    `<` text `>`, Accept and Back, built in 0x385eaa-0x386bc9 into `+0x200`-`+0x228` of the menu object and nothing
    else.

    `games/fastfive/gamepatch.c`: the call at 0x3198fa goes to `menu_build`, which builds page 0x2e, then page 0x0d a
    second time into a 0x300-byte object of its own, with the container id (0x385ed8, 0x386012: 0x3a -> 0x61) and the
    page id (0x385f2a: 0x0d -> 0x60) changed for that call only and checked first; that is page 96, opened with
    `goto_screen:96`. Its two texts show the setting and its value, Accept is labelled Default. A sixth text button
    "GamePatch" is made in the Options page as Tutorial is (text set directly) and placed one row below it. The update
    slot goes to `menu_update`, which runs the game's update, then reads the page's widgets and the keys. The game's
    menus have no key or pad focus: on the Video Menu the arrow keys, the d-pad and B did nothing; so the page reads
    `fastfive_input_nav()` (arrow keys, Delete, Backspace; the pad's d-pad, left stick, Y and B) and acts on a new
    press. The manager deletes the page and the button with the menu; the next build makes them again.

    Live changes: `HIGH_FPS_PHYSICS` puts its patches in or takes them out between frames from the bytes it checked
    (`fps_install` / `fps_remove`, item 14-31's sites and calls, the 33 ms wait). `NO_FAKE_SHIFT` puts its three patches
    in or takes them out. `FRAME_RATE` resets the pacer, the frame timer's interval (`fastfive_timer_repace`) and the
    swap interval. MSAA and filtering: their GL wrappers are now in at every start, idle at 0, so a start at 0 (the
    preset) can switch them on. After the frame is presented, a new sample count drops every twin (a bound one is
    resolved first) and the next bind makes them again; a new filtering level re-sets the minimum filter and level of
    every mipmapped texture the game named.

    Tested (dev build on Windows, by script, window shown, clicks and keys posted to the window, a virtual pad,
    `build\dev\savegame` copied and put back): the entry and the page in the game's font, every row, `(Env)`, Back and
    Esc; `FRAME_RATE` 90 -> `[pace] 90.00 frames/s`; `MSAA` 8, auto (2 with `GPU_PROFILE` integrated) and Off, each with
    the twins made again; filtering 8 (49 textures set again); the preset on and off; arrow keys, Delete, Backspace, the
    pad's d-pad, stick, Y and B; `HIGH_FPS_PHYSICS` Off -> a Quick Race at 30.2 fps, back to the menu, page built again
    and opened; a start with `ORIGINAL_MAC_EXPERIENCE=1` in the file (menu at 30 fps), switched off on the page:
    `HIGH_FPS_PHYSICS=1`, 4x twins made, 16x filtering. No fault.

51. **Video Menu rows, a one-screen GamePatch page, a 256 px icon (port setting UI).** The row lists and spacing are
    replaced by item 52, and the rows under the preset by item 54. The graphics and frame-rate keys (`GPU_PROFILE`,
    `MSAA`, `ANISOTROPIC_FILTERING`, `FRAME_RATE`) moved to Options > Video Menu, under the game's resolution and
    full-screen rows. GamePatch keeps `ORIGINAL_MAC_EXPERIENCE`, `HIGH_FPS_PHYSICS`, `NO_FAKE_SHIFT`,
    `BACKGROUND_THROTTLE` and `SHADER_CACHE`, all five on screen at once. Under the preset no row is hidden: the rows it
    fixes show its values with `(Mac)` (`MSAA` Off, `ANISOTROPIC_FILTERING` Off, `FRAME_RATE` 60, `HIGH_FPS_PHYSICS`
    Off, ...), their arrows greyed and deaf, so Original Mac stays in the same place.

    The widgets, read in the game (dev build, a dump of each at the main menu's build): the Video Menu's container is
    menu `+0x200` and every widget of the page is made with it as parent (a widget made under the page object `+0x204`
    is drawn by another camera, skewed like the Options list). The page's layout space is 960x640. An arrow button keeps
    no position of its own: its sprite instance (`+0x14`) holds the anchor (`+0x18`/`+0x1a`), its touch box
    (`+0x20`-`+0x26`, left, top, right, bottom) and a copy of the anchor (`+0x30`/`+0x32`); the first row's arrows sit
    at y 232 (left) and 240 (right), the second's at 341 and 346, Accept at 450-514, Back at 548-602. Moving an arrow
    adds the same amount to those four y values. A text widget (0x33fa8e) is drawn at `+0x28`/`+0x2c` (its box), with
    the font at `+0x54` (`0x3185d6`: 0-1 menu_font_big, 2-3 menu_font_medium, 4-6 menu_font_sm; 1, 5, 6 tinted). Slot
    `+0x2c` enables a widget (byte `+0x10`); a disabled arrow is drawn grey. Arrow states (slot `+0x50`): 2 normal, 4
    pressed (frame base + 1); `0x321c2c(sprite, frame, loop)` shows a frame without changing the state.

    `games/fastfive/menuui.c`: a row is a left arrow (layout 0xb4, slot 3, frames 0x0d-0x0f), a right arrow (slot 6,
    0x10-0x12) and a text (slot 1, medium font), made as the game makes the Video Menu's. The two pages are laid out
    from the game's own first two rows, scaled by their measured spacing (109 layout units): rows 72 apart (the arrow
    band is 54 high), from y 100 (Video Menu, six rows) or 136 (GamePatch, five rows); Accept / Default goes down 90,
    to the height of Back; every row takes the first row's arrow and text offsets; all texts use the medium font, so
    "Background Throttle: Off (Mac)" fits between the arrows. On GamePatch the left arrow's touch box reaches to the
    text's centre and the right one's starts there: a click on a row's left half steps back, on its right half
    forward (Off and On just switch). The selected row's arrows show their pressed frame once a key or pad button was
    used on the page.

    `games/fastfive/videomenu.c`: the game's Video Menu code reads its arrows' and Accept's clicks through slot `+0x90`
    of the arrow button's vtable (0x992c08, 0x3233c8, byte `+0x40`). That slot goes to `arrow_clicked`, which answers 1
    once for one widget the port names and passes every other call to 0x3233c8: Left or Right on the resolution or
    full-screen row is a click on that row's arrow, Enter or pad A a click on Accept, all handled by the game's own
    code. Accept, keyed or clicked, applies the resolution and display mode and reloads the menu at the title screen,
    as it always did; since item 52 only when one of them changed, and then the port opens Options again (below).
    The four port rows apply at once.

    `app.ico` was 128 px at most (16, 32, 48, 64, 128), so File Explorer had no 256 px picture for its large and
    extra-large icons. The Mac icon (`IconMacOSX.icns`: `ic09` 512 and `ic08` 256 in JPEG 2000, `it32` 128, `il32`
    32, `is32` 16) has no transparent margin (its alpha is opaque to the edges), so nothing was trimmed.
    `tools/icns2ico.py` makes 16, 24, 32, 48, 64 and 128 px from the 512 px picture (Lanczos) as 32-bit pictures and
    256 px as PNG; 224 KB.

    Tested (dev build on Windows, by script, window shown, clicks and keys posted to the window, a virtual pad,
    `build\dev\savegame` copied and put back): both pages drawn with no overlap; Video Menu: a click on Anti-Aliasing's
    `>` (MSAA 8, twins made again) and `<`, Up/Down, Right on Frame Rate (90), Delete (60), the pad's d-pad on Texture
    Filter, Right / Left on the resolution row (1920x1080 -> 1920x1200 -> back) and Down + Right on the full-screen row
    (Windowed Mode, then back), Enter (the game's Accept: back to the title screen, menu built again), Backspace; under
    the preset with `FASTFIVE_GPU_PROFILE=integrated`: "GPU Profile: Integrated (Env)", "Anti-Aliasing: Off (Mac)",
    "Texture Filter: Off (Mac)", "Frame Rate: 60 FPS (Mac)", greyed, clicks change nothing. GamePatch: a click on the
    left and right half of Background Throttle (0, 1), Original Mac on (four rows `(Mac)`, greyed) and off, Down, Enter
    twice on No Fake Shift, Default (all rows to their defaults), the pad's d-pad, A (Shader Cache Off: `(Restart)`), Y
    and B. No fault. The 10 builds have no warning.

    A new resolution or display mode, back to Options. The game's frame (0x1fdde0) reads Accept's request bytes: with
    `+5` set it gives the new size to the GL backing (0x1fc8ea -> 0x4d8a0d), calls 0x1fc6c6, which resets the game
    into `GS_MenuMain_Load` and its "Click to continue", then with `+6` switches full screen (0x4aa25e), and saves
    the options (0x2f70ae). Tried first, in place: the call at 0x1fded4 sent to the port without 0x1fc6c6. At
    1920x1080 -> 1920x1200 the menu stayed, clicks landed, but the picture kept the old 1920x1080 viewport with a black
    band above; with 0x1fa158 also called (the reset's UI scale and viewport sizes) the widgets, placed when the menu
    is built, no longer matched the scale (Back drawn over VSync) and the band stayed. So the reset stays: the call at
    0x1fded4 goes to `display_reset`, which calls 0x1fc6c6. Between frames, once `GS_MenuMain_Load` has loaded and
    waits (`+0xd` clear, `+0x14` set), its touch handler (0x2a998c, event 2: the click sound, then the main menu) is
    called; on the main menu's first frame (top page 5) `goto_screen:11` opens Options, so Back still leads to the
    main menu. After 15 s without Options the port gives up. The load is about 1 s (about 100 frames of load icon).

    Tested (dev build on Windows, by script, window shown, clicks and keys posted to the window, `build\dev\savegame`
    copied and put back each run): full screen 1920x1080 -> 1920x1200, Accept: Options filling 1920x1200, a click on
    Video Menu opened it with every row in place; Windowed Mode, Accept (the game's list gave 1920x1080): Options, the
    page again in the window; Full Screen Mode, Accept: Options; 1920x1080 -> 1680x1050, Accept: Options; Back: the
    main menu at 1680x1050. Enter with nothing changed: Options at once, no load. No fault.

    An apply with no load, traced and dropped. 0x1fc6c6 calls 0x279394, which deletes the application object
    (`*0x9c89d8`, 0x204 bytes) and builds a new one (0x278f4c); its constructor makes a new glitch device at the size
    in 0x989834/0x989850 (device `+0x60`/`+0x64`). Every texture, mesh, shader and render target belongs to that
    device, so `GS_MenuMain_Load` loads them again. Only 0x1fded4 calls 0x1fc6c6 and only 0x1fc6c6 calls 0x1fa158:
    the game has no other resize path. Measured in place with a temporary probe (dev build): the GL driver is device
    `+0x10` (vtable 0x9bd348); its screen framebuffer, render-target stack entry 0 (driver `+0xa4`), keeps its size at
    `+0xc`/`+0x10` and its viewport at `+0x1c`..`+0x28`. Set to 1920x1200, one frame drew in full, then every frame
    the scene's render pass (0x25884c) set the viewport from a rect of its own (`+0xa0`, 0x258990 -> 0x262644) at
    1920x1080, so the black band stayed. The 3D goes into two render targets of 2304x1296 (1.2x the old size; glitch
    textures, vtable 0x9bd788, sized once from their `STextureDesc`) that the passes hold by intrusive pointer; glitch
    has no call that resizes a texture or a render target. The UI: the main menu (UI manager `+0xd0`, 0x734 bytes,
    constructor 0x36b1b6) and its pages come from steps 8 and 12 of the loader 0x3190a2. Deleting it and running those
    two steps again built every page (the Video Menu and GamePatch hooks ran), but the UI manager's page stack
    (`+0xc`) and page change (0x3160ea, 0x316176) still used the old pages: faults at 0x316561, 0x316168 and 0x31ab17
    in three tries. An apply with no load would have to replace engine objects that the game makes only while it
    loads, with no call of its own to do it, so the reset stays.

    Tested again with the reset: 1920x1080 -> 1920x1200 (16:9 -> 16:10), Accept: Options, GamePatch and the Video
    Menu fill the screen, no band, every row in place; back to 1920x1080, Accept: the same. No fault.

52. **`HIGH_FPS_PHYSICS`, `HIDE_ONLINE_MENUS`, VSync in the Video Menu, `SHADER_CACHE` live, Accept without a
    reload, `30 FPS (Locked)` (port setting UI and enhancement, the new key off under the preset).** No row of either
    page needs a restart now, and the Video Menu's Accept reloads the menu only for a new display mode.

    `FPS_UNLOCK` is renamed `HIGH_FPS_PHYSICS` (`games/fastfive/highfpsphysics.c`, was `fpsunlock.c`): besides the
    30 fps limit it fixes every part written for 33 ms frames (items 14-31). The game's settings table gained an alias
    list (`fastfive_alias`, `{"FPS_UNLOCK", "HIGH_FPS_PHYSICS"}`); `core/config.c` stays free of game names. Reading
    the file, an old key is stored under its new name unless the new key is in the file too, which then wins; before
    the missing keys are appended, the old line and the help line above it are replaced by the new help line and
    `HIGH_FPS_PHYSICS=<value>` (or dropped when the new key is there), and the log says so. `FASTFIVE_HIGH_FPS_PHYSICS`
    is read first, then `FASTFIVE_FPS_UNLOCK`; either one shows `(Env)`.

    `HIDE_ONLINE_MENUS` (`[Game]`, default 1, 0 under the preset). Read in the main menu's builder 0x36d3f6 (page 1)
    and update 0x2aa6dc: menu `+0x70` is the text button "More games!" (text 0x40025, layout 0xb3 slot 5, frames
    0x13-0x15), whose click checks the connection (0x3aa249) and, offline, shows "No Internet connection"
    (0x5005b, page 4); `+0x74` is the arrow button at the bottom left (layout 0x13 slot 3, frames 1-3), whose click
    checks the connection and calls `-openGlLive:` (0x4aa2f8; `-openIGP:` is 0x4aa333); `+0x78` is the info button
    (slot 7, frames 0x4d-0x4f, page 0x13) and `+0x80` Exit (text 0x400e1, slot 6). The widget base (0x31e3b2,
    vtable 0x992a28) keeps enabled at `+0x10` (slot `+0x2c`) and visible at `+0x11` (slot `+0x30`); the text and
    arrow buttons' own `+0x30` (0x343f46, 0x324c3c) also reset the button's state when it is hidden. A hidden widget
    is not drawn and takes no click. `gamepatch.c` hides and disables `+0x70` and `+0x74` after each build of the
    menu and, each frame of `GS_MenuMain`, sets them again when the key and the visible byte differ, so a change in
    GamePatch shows on the way back from Options. `+0x78` and `+0x80` are not touched.

    VSync: `SWAP_INTERVAL` is the Video Menu's seventh row, Off (0) and On (1). A blank key is shown as Off: the port
    paces the frames at `FRAME_RATE` and runs at swap interval 0 then (item 3). The row goes through
    `fastfive_live_reload`, which already reset the pacer and called `SDL_GL_SetSwapInterval`. Under the preset the
    key is its default, shown "VSync: Off (Mac)": the pacer stands in for the Mac's swap interval 1. `menuui`'s
    setting has a `blank` value for this; its `restart` flag and remembered start value are gone, and Default writes
    the default only when the stored value differs from it.

    `SHADER_CACHE` live (`shims/shadercache.c`): the driver's support (program binaries, the entry points) is checked
    at every start whatever the key, and the source hashes and attribute bindings are kept from then on; the key only
    sets `g_on`. `fastfive_sc_set_enabled(on)` (through `fastfive_live_reload("SHADER_CACHE")`): on, the next compile
    or link reads `savegame/shadercache.bin` (made if missing) and stores new programs; off, nothing is read or stored
    and the queue of programs waiting to be read back is dropped, while a shader left to a link while it was on is
    still compiled at that link and still reports as compiled.

    Layout: Video Menu seven rows 60 layout units apart from y 100, GamePatch six rows 72 apart from y 100; Accept /
    Default stays 90 lower, level with Back (`mu_page_layout(page, rows, top, pitch)`, `MU_ROWS_MAX` 7).

    Tested (dev build on Windows, by script, window shown, clicks and keys posted to the window,
    `build\dev\savegame` copied and put back each run): the main menu without More games! and Gameloft LIVE!, the
    info and Exit buttons in place, a click where each hidden button was changes nothing; Hide Online Menus Off in
    GamePatch -> both back on the way out of Options, a click on More games! -> "No Internet connection", as before;
    On again -> hidden. Shader Cache Off then On (`[shader] SHADER_CACHE=0`, `=1`, no restart). VSync On and Off
    (`SWAP_INTERVAL=1`, `0`; no error from the driver). Both pages drawn with no overlap. An ini with
    `FPS_UNLOCK=0` -> `[config] FPS_UNLOCK renamed HIGH_FPS_PHYSICS in the ini file`, `HIGH_FPS_PHYSICS=0` in its
    place with the new help line (`--verify-only`); `FASTFIVE_FPS_UNLOCK=0` -> "High-FPS Physics: Off (Env)" and
    `[pace] HIGH_FPS_PHYSICS=0`; `FASTFIVE_SWAP_INTERVAL=1` -> "VSync: On (Env)", greyed, a click changes nothing.
    Original Mac On in the menu: every other GamePatch row `(Mac)` (Hide Online Menus Off, Shader Cache On), the
    Video Menu's port rows `(Mac)` with "VSync: Off (Mac)", both buttons back in the main menu. No fault. The 10
    builds have no warning.

    Video Menu Accept. The game's Accept (update 0x2aa6dc, at 0x2ae4e2) never compares: it copies the chosen size
    (0xa8f318, 0xa8f31c, set by the resolution arrows from the mode list) to the screen size (0xa97ae0, 0xa97ae4,
    through the pointers at 0x989834, 0x989850), compares the full-screen choice (0x9caf04) with
    `-isFullscreenMode` (0x4aa223) and sets the request bytes `+5` and `+6` of the object 0x29020a returns
    (0x1ff484); the main loop then reloads the menu at the title screen. `videomenu.c` keeps the chosen size and
    full-screen choice from the frame the page opens. In `arrow_clicked`, a click on Accept (clicked, or Enter / pad A)
    whose choice equals both that copy and the mode in use (screen size, `-isFullscreenMode`) answers 0 and puts the
    button back to normal; the next frame the game's own Back (`+0x208`) is clicked, which goes to Options as it
    always did. Any difference lets the click through, so a new size or mode is applied and the menu built again
    (then Options, item 51).

    `30 FPS (Locked)`. `menuui`'s setting has a `fixed` test: when it gives a value, the row shows that value with `
    (Locked)` and is locked like an `(Env)` row (arrows greyed, keys and Default do nothing); the Mac preset's `(Mac)`
    comes first. The Frame Rate row's test asks `fastfive_high_fps_physics_active()` (the state the patches are in,
    which can differ from the key) and gives 30 when it is off. The GamePatch row is labelled High FPS + Physics Fix
    (the key and its alias are unchanged); the longest label, "High FPS + Physics Fix: Off (Mac)", fits between the
    arrows.

    Tested (dev build on Windows, by script, window shown, clicks and keys posted to the window, `build\dev\savegame`
    copied and put back each run): Accept clicked after Anti-Aliasing 4x -> 8x, Enter with nothing changed, and the
    resolution 1920x1080 -> 1920x1200 -> 1920x1080 then Accept: each back to Options with no reload; the resolution
    changed then Accept: the title screen and the menu built again; full screen -> Windowed Mode -> full screen then
    Accept: back to Options; Windowed Mode then Accept: reloaded. `FPS_UNLOCK=0` in the file (renamed at the start):
    "Frame Rate: 30 FPS (Locked)", greyed; its arrows, Right and Delete on the row left `FRAME_RATE` as it was; High
    FPS + Physics Fix On -> "Frame Rate: 60 FPS"; Original Mac On -> "High FPS + Physics Fix: Off (Mac)", "Frame
    Rate: 60 FPS (Mac)". No fault.

53. **Multiplayer: LAN on real sockets, Online rooms over a Cloudflare Worker and UDP hole punching
    (`MULTIPLAYER`, enhancement, off under the preset; `LOBBY_URL`, `PLAYER_NAME`, port settings).**

    Current behaviour, in short (the paragraphs below are in the order the work was done; "first version" marks what was
    replaced):
    - Page: Lobbies (0x62), built from the Join page 0x2a. `Open` / `Full` rows, Join in one step, Create Lobby (Public
      Room, Private Room), Private Code, Name, Refresh. The list refreshes every 10 s, only while it is shown.
    - Rooms: 2-10 players from Slots. Heartbeat 8 s while empty, 20 s with players, at once on a change; TTL 45 s.
    - Leaving: BACK from the setup or lobby returns to Lobbies; Alt+F4, the close box and Quit close the room.

    The game's network, read first. The LAN code ("Comms", 0x39c000-0x3a6000) has one UDP socket (`+0x754`). A host
    (0x3a1820, then 0x3a13e6) binds 0.0.0.0:7891 from `getaddrinfo(NULL, "7891")` with `AI_PASSIVE`; a guest never
    binds and sends the 4-byte magic 0x0ab25571 to 255.255.255.255:7891 (0x3a1068, `SO_BROADCAST` set first). Every
    reply goes to the address `recvfrom` gave (stored per player, `+0x5c`), so a peer is known by address and port.
    Each poll is `select` with a zero timeout, then `recvfrom` into a 0x2800-byte buffer with a 16-byte address;
    `sendto` waits for `select` (write, 1 s). errno 32, 50, 51, 54 or 65 after `sendto` drops the player. The
    player's name is the profile name or else `gethostname` (20 bytes, cut at the first `.`; 0x39f3ce). Online type 3
    (`StartServer_WiFi online`) connects over TCP to Gameloft's lobby by name (0x39faca); the port never takes it.
    The multiplayer menu (update 0x2c3f44, vtable slot 0x991ba4): Online Racing (menu `+0x49c`) and LAN Racing
    (`+0x4a0`) both first ask 0x3aa249, `-[Reachability localWiFiConnectionStatus]` (0x3a9c89), which is 2 only when
    the flags of 169.254.0.0 include `IsDirect` (0x20000); the port's flags were 0, hence "No Internet connection".
    Online then goes to page 0x1a, state 0xf (`GS_MPOnlineLogin`, Gameloft LIVE); LAN to page 0x27, state 8
    (`GS_MPLocalWifi`), whose Create (`+0x604`) sets the UI's `+0x96` and opens page 0x29, state 9
    (`GS_MPCreateDetails`), and Join (`+0x600`) page 0x2a, state 0xa (`GS_MPLocalWifiJoin`) when the game's `+0x4d2`
    is set. In a race the cars' states (message 0x17, 0x2730ac) go into a history of 100 positions with their times
    (0x271046); speed comes from the times (0x271f44) and the drawn position from the time now (0x272140), so the
    other cars do not depend on the frame rate. The one per-frame step is the engine sound of the other cars
    (0x488df6, only while the game has a Comms object, 0x3a571a): the rise to the car's rpm takes 0.005 a frame
    (0x488e94) and the fall 0.009 * 2500 rpm a frame (0x488efe), so at 60 fps both went twice as fast.

    The port. `shims/shimsnet.c` now has real IPv4 UDP and TCP sockets, non-blocking underneath, with the Mac's blocking
    behaviour kept where the game asked for it (`fcntl` `O_NONBLOCK`, `FIONBIO`); Windows' "port unreachable" reset on
    UDP is off (`SIO_UDP_CONNRESET`). Only local-network addresses are reached (loopback, 10/8, 172.16/12, 192.168/16,
    169.254/16, broadcasts, the players' 10.254.254.n); others are refused with `ENETUNREACH`, and `getaddrinfo` and
    `gethostbyname` take numeric addresses only, so Gameloft's tracking code (which asks for host names at start-up)
    reaches nothing. `gethostname` answers `PLAYER_NAME`. `SCNetworkReachabilityCreateWithAddress` of 169.254.0.0
    reports `Reachable` and `IsDirect`, so LAN and Online open. With `MULTIPLAYER=0` every call gets the offline answer
    and the tunnel below does not start, so there is no multiplayer traffic. Outside multiplayer, release builds send
    one HTTPS request to `api.github.com` at start to check for a newer release (`games/fastfive/update.c`).

    Online, first version (timings and server replaced below). Online Racing's three calls (0x2c4128 to 0x31629c,
    0x2c413d to 0x315fa4, 0x2c4151 to 0x2780a2) go to the port, which opens its own page (0x62, built from the game's
    Join page, below) and leaves the state as it is. `shims/p2p.c` runs one UDP socket of its own (the tunnel) on a
    thread. Hosting: a STUN Binding request (RFC 5389; `XOR-MAPPED-ADDRESS`, else `MAPPED-ADDRESS`) to
    stun.l.google.com:19302, then stun.cloudflare.com:3478, from the tunnel's socket; `POST /rooms/host` with the public
    and LAN address and port; a heartbeat every 12 s, every 3 s while nobody has joined (so a guest is let in within 3 s
    instead of 12), with a new STUN answer every 20 s. Joining: STUN, then `POST /rooms/join` by room id or code
    (retried for 10 s while another guest's answer is pending). Both sides then send punches to the other's public and
    LAN address every 100 ms; the first that answers is kept, a punch from an address the host does not know yet is
    taken as the next guest, and after 20 s with no answer the status is the timeout. A tunnel packet has a 12-byte
    header: `F5`, version 1, kind (punch, answer, keep-alive every 2 s, data, bye), a key from the room id, and the
    game's source and destination ports. Each player appears to the game as 10.254.254.n. A game packet sent to a
    broadcast address or to 10.254.254.n while the tunnel is up goes through it (the socket is bound first if the game
    had not), and a packet from the tunnel waits for the game socket bound to its destination port, which `recvfrom` and
    `select` serve before the real socket. Once a guest has connected, the port leaves its page and takes the game's own
    way: LAN's page 0x27 and state 8 with the game's `+0x4d1`, `+0x4d2` set, then the host to the race setup (`+0x96` =
    1, page 0x29, state 9) and the guest to the list of games (page 0x2a, state 0xa). Back from the game's pages to the
    multiplayer menu, or to the main menu, ends the session (`POST /rooms/close` for a host). The rooms server
    (`cloud/fastfive-rooms`, a Worker with one D1 table) has `POST /rooms/host`, `/rooms/heartbeat`, `/rooms/join`,
    `/rooms/close` and `GET /rooms`, which lists public rooms seen in the last 35 s with name and player count only; a
    private room is found only by its code. Hosting removes rooms 35 s stale.

    `LOBBY_URL` defaults to the port's Worker, `https://fastfive-rooms.adriansyah101.workers.dev`. The address is in the
    game layer (`games/fastfive/fastfive.h`, used by `settings.c` and `multiplayer.c`); `core/` and `shims/` hold no
    address. An ini written before the default has `LOBBY_URL=` blank: at start-up (`fastfive_mp_install`) a blank
    stored value is set to the default and saved with `fastfive_config_set`, so Online works after an upgrade. A
    non-empty value and `FASTFIVE_LOBBY_URL` are kept; a blank key becomes the default again at the next start, and
    `MULTIPLAYER=0` is the way to turn Online off (forced under the preset). Checked with the real `config.c` and
    `settings.c` and the same start-up check: no ini, a blank key, no key, another address, the environment variable
    (file left blank), a second start (file unchanged). `GET /rooms` on the deployed Worker answered `{"rooms":[]}`.

    High frame rates: the other cars' engine sound steps (0x488e94, 0x488efe) are scaled by the frame like the
    player's (item 23), under `HIGH_FPS_PHYSICS` and back when it is off; the 16 bytes are checked first. A
    whole Online race ran with it on at 60 frames a second (below).

    Tested (dev builds, two copies of the game on one PC, windows shown, clicks and keys posted to them, each copy
    with its own copy of `build\dev\savegame`): LAN: one Created, the other's Join listed "Player, RIO, DAY, 1/10"
    from the real broadcast, Join, both lobbies showed both players, Ready, Start. `MULTIPLAYER=0`: LAN Racing shows
    the game's "No Internet connection" as before. Online, with the rooms server under Node and a STUN server on
    127.0.0.1: Host Public, the other copy's list showed "Room 1/1: Host (1/4)", Join; punched in under a second;
    both taken to the game's pages; the guest's list showed the host's race, Join, Ready, Start, and both copies drove
    in the same race (positions 9/10 and 10/10 with AI). Host Private: the code on the host's rows, not in the
    other's list, typed on the Join Code row, connected. `tools/p2ptest/run.py`: STUN encoding and decoding (11
    checks), a private room by code and a public room from the list with data both ways, the punch timeout ("NAT
    punch timeout - symmetric CGNAT detected" after 20 s), an unknown code: all pass. The rooms server's
    `test/local.mjs`: 46 checks pass (public and private, tokens, one waiting guest at a time, full rooms, 35 s
    staleness, bad input). Linux: the 10 builds; `p2ptest unit` passes; with no 32-bit `libcurl.so.4` the status says
    "No HTTPS library for the lobby".

    Live (two isolated copies of the dev build on one PC, the deployed Worker, the public STUN servers, no test
    overrides, `HIGH_FPS_PHYSICS=1`, `FRAME_RATE=60`): each copy started from an ini with `LOBBY_URL=` blank and
    wrote the Worker's address. `stun.l.google.com` answered every request (public port mapped, the same on each
    re-STUN; `stun.cloudflare.com` was never needed). A direct binding request to each server got a success answer
    with `XOR-MAPPED-ADDRESS` (0x0020) and a public, non-CGNAT IPv4 address, 26-30 ms. Host Private: code shown,
    `GET /rooms` stayed `{"rooms":[]}`, the code typed on the other copy, connected, both in the game's lobby with
    both names. Host Public: `GET /rooms` listed `Host` 1/4, then 2/4 after the join; the guest picked it from Public
    Rooms, connected, both in the lobby, Ready, Start, both in `GS_Race` at the same tick; gas held on both, each
    saw the other's car named over it; both reached `GS_DebriefMP` with the same table (Host 05:12.066, Guest
    05:17.066, eight AI). Race frames: 18966 in 316 s and 19272 in 321 s, 60.0 a second each; no fault, no
    `left`/`silent`/`dropped` line. Leaving: Back to the multiplayer menu on both, the host logged `stopped` and
    `GET /rooms` was `{"rooms":[]}` at once; closing the windows ended in `applicationWillTerminate`. A room left by
    a killed copy dropped from the list once its heartbeat was over 35 s old. The two copies share a LAN, so the
    punch took the LAN address (0-16 ms).

    Found by the first live run: a guest whose punch reached the host before the heartbeat handed over its record
    got a second, dead slot on the host ("player 2: no answer to the punches in 20 s"). `peer_add` now returns the
    known peer when either address of the new record matches one, and a connection from 10/8, 172.16/12 or
    192.168/16 is logged as LAN; the connect line gives the time since the punching began.

    Clicks on the Online page (the page of arrow rows, before the redesign below). The tests above chose Host with
    the keys; with the mouse, Host and Back could stop
    answering. The page shows its selected row by playing each of the row's arrows on its pressed frame every frame
    (`mu_light`). A click on such an arrow puts it in the released state (4), which waits for the press animation to
    end before it reports the click and goes back to normal (the arrow's update, 0x32473a); the animation was started
    again every frame, so it never ended, the click was lost and the arrow stayed released, with its id kept as the
    UI's released widget (0x31a998). After that no button on the page took a click. It came with a second click on an
    arrow while its first press was still playing, or a click on an arrow of the row the keys had selected; the Video
    Menu and GamePatch use the same code. `mu_light` now changes an arrow only in its normal state (2), so a press
    runs to its end and the row lights again after it. The rest of the page: a click on either arrow of Host Public
    or Host Private (their hit boxes reach the middle of the row, so a click on the row's text too) hosts at once, as
    Accept does; the other rows' arrows still step a room or a code letter. Host, Join by code and Join from the list
    are ignored, with a log line, while a session is being set up or is open (`p2p_state` not idle or failed); before,
    a second click started the whole flow again. A click on Accept lights the selected row, so the mouse shows what
    Accept will do. The Video Menu's Accept check (back to Options when nothing changed) now also asks that the top
    page is the Video Menu (0x0d).

    Tested (dev build, the dev save, which starts in full screen: 1920x1080 at 125% scale, client 1920x1081; clicks
    posted at client pixels; the deployed Worker): without the `mu_light` change, two quick clicks on Join Code's arrow
    lost the second, and then the page took no click, Back included; with it, the arrow stepped A, B, C on three quick
    clicks and Back left the page. Two quick clicks on Host Public's text opened one room ("ignored" for the second),
    Accept was ignored the same way, `GET /rooms` listed it, Back stopped it and `GET /rooms` gave `{"rooms":[]}`; Host
    Private from its right arrow opened a room with a code and no entry in `GET /rooms`, Back stopped it, `{"rooms":[]}`
    again. The mouse in full screen maps 1:1: the click at client (960, 957) reached the game at (960, 123), that is
    1080 - 957, and the top rows and the bottom buttons were hit where they are drawn.

    The Online page, second version (replaced by the Lobbies page below). The arrow rows (cloned from the Video Menu)
    were replaced by the game's own LAN page (`GS_MPLocalWifi`, page 0x27: Create, Join, BACK). Its builder is case 0x27
    of 0x36d3f6 (0x37fc4f): a container (id 0x53, `+0x5f4`), the page (id 0x27, `+0x5f8`), Create and Join as text
    buttons (0x3440ec; layout 0xb3, slots 1 and 2, frames 0x13-0x15; `+0x604`, `+0x600`) and BACK (`+0x5fc`); it reads
    the menu's UI at `+0x730`. `mu_clone` runs it on a 0x740-byte block with `+0x730` set and the three ids changed for
    the call (0x37fc7d, 0x37fccf, 0x37fdb7: 0x53 -> 0x63, 0x27 -> 0x62), so page 0x62 has the LAN page's buttons, fonts
    and BACK. Three more text buttons are made like Join and moved down by the step from Create to Join; a small text
    under the last one shown is the status. The menu draws its text on a slanted plane, so a longer label grows towards
    the right edge (the Options page does the same): labels over 8 characters use the medium font (2), shorter ones the
    big one (0). A text button's state is at `+0x18` (1 normal, 2 pressed, 3 released) and its click flag at `+0x70`
    (vfunc 0x78); the button the keys chose plays its pressed frame (0x14, the game's corner brackets) only in state 1,
    so a click still runs to its end. Steps: Create, Join, Name; Create: Public Room, Private Room; a room open: the
    room (Private: `Room Code: XXXXXX`) and the status; Join: up to three public rooms (`name (1/4)`, More Rooms past
    three), Refresh, Private Room Code. The sixth character of a code joins. BACK, Esc, Backspace and pad B go back one
    step: from an open room it closes it (`/rooms/close`), from a join it stops it. Name: a click or Enter edits it
    (`Name: text_`), Enter saves `PLAYER_NAME` (an empty name is refused), Esc puts the old one back. The game takes Esc
    itself on its menus (it closes the top page), so while page 0x62 is on top the port keeps Esc from the game
    (`fastfive_input_capture_escape` in `shims/shimsinput.c`, set between frames) and gives it to the page as Back; on
    the other pages Esc is the game's.

    The name in the game. Comms (game `+0x4cc`) is made anew for each session, as host (0x3a81f0, then 0x3a1820) or
    guest (0x3a819a, then 0x3a1770), by 0x3a809e, which asks 0x39f3ce for the local name: the profile's name (`+0x13`,
    read from `profile.sav` by 0x3b5aca) or else `gethostname`, 20 bytes, kept at Comms `+0x58` for the session. The
    port's `profile.sav` has no name and `gethostname` answers `PLAYER_NAME`, so a name saved on the page is the one
    in the next session's room list and lobby.

    Tested (dev build on copies of the dev save, posted clicks and keys, the deployed Worker; two copies windowed with
    `FASTFIVE_TEST_KEEP_FOCUS=1`, as the game pauses itself when its window loses focus): Create, Join, Name in the LAN
    page's style; the brackets followed Up/Down; Name: Esc gave back `Player`, typing and Enter wrote
    `PLAYER_NAME=tester7`; Public Room: `GET /rooms` listed `tester7` 1/4, Esc closed it, `{"rooms":[]}`; Private Room:
    `Room Code:` shown, not listed, BACK closed it; an unknown code: `No room with that code`. Two copies: a public
    room `racer7` was `racer7 (1/4)` in the other's Join list, a click joined (punched in 16 ms), the host went to the
    race setup and lobby, the guest's list of games showed `racer7`; a private room by its typed code: both lobbies
    listed `host5` and `guest9`, the names typed on each copy's page, and each ini had its own. `MULTIPLAYER=0`: Online
    shows the game's "No Internet connection" as before; Esc there and on GamePatch goes back one page.

    The Lobbies page (current). Built from the game's Join page (`GS_MPLocalWifiJoin`, page 0x2a), case 0x2a of
    0x36d3f6 (0x3816d9): a container (id 0x56, `+0x660`), the page (`+0x664`), a list (0x33cc76, 0x90 bytes, kind 9,
    `+0x66c`; five columns with header text ids 0x400e7-0x400eb set by 0x339ab0, widths by 0x339a6a), Refresh
    (`+0x674`) and Join (`+0x670`) as text buttons on layout 0xb6 (slots 1 and 2, fonts 0x17b/0xaa, pressed
    0x184/0xad) and BACK (`+0x668`). `mu_clone` runs it with the ids changed for the call (0x381707 and 0x381841:
    0x56 -> 0x63; 0x381759: 0x2a -> 0x62). The list's API: 0x33ad58 the row count (`+0x54`), 0x33a92a a cell's text
    (a `const char *`, copied), 0x339816 the selected row (`+0x50`, -1 none), vfunc 0x4c a row tapped this frame. Rows:
    host name, `RIO, DAY` (the race setup's default; the room does not carry the track), players, an empty Class and
    `Open` or `Full`; the Class and RT headers are set to -1, which draws nothing. Create Lobby, Private Code and Name
    are made like Refresh and placed left of it, right of it and under it. Font changes on these buttons show no
    difference, so the keys' choice is written as `> label <`. Create Lobby turns the buttons into Public Room, Cancel,
    Private Room. A public host goes to the race setup as soon as the room is registered (more players can join while
    it is in the lobby); a private host shows `Room Code: XXXXXX` (medium font) until a player connects. The guest
    side: the game's Join update (0x2c367c) on its Join button takes the selected row (0x339828), the session behind
    it (0x39cc76 on Comms, game `+0x4cc`), connects (0x3a0e56) and on success opens page 0x25, state 0xb, and sets the
    player's car (0x29e3de(0, car `+0x74`) of 0x1fffe4(0x277ea6())). A flag set on that Join button between frames
    was cleared by the button's own update before the state read it, so the port runs the same steps itself once the
    host's race is in the game's list (rows at list `+0x54`), for up to 120 s; the list is on screen for a few frames.
    `GET /rooms` carries no track.

    Tested (dev build, copies of the dev save, posted clicks and keys, the deployed Worker; two copies windowed with
    `FASTFIVE_TEST_KEEP_FOCUS=1`): the page showed the list (`No open rooms`), Create Lobby, Refresh, Private Code,
    Name and BACK; Create Lobby, Public Room: race setup at once, `GET /rooms` listed `Player` 1/4; the other copy's
    list showed `Player | RIO, DAY | 1/4 | Open`, a click selected it (orange row, Join shown), Join: connected,
    the game's list of games for 4 frames, then the lobby with both players. Private: names typed on each copy
    (`host5`, `guest9`), Room Code shown, not in `GET /rooms`, the other copy typed the code, connected, waited for the
    host's Create, landed in the lobby (`host5`, `guest9`). Esc closed a private room; a public room was closed by
    BACK from the race setup and the LAN page, `{"rooms":[]}`.

    Room size from Slots. The race setup (page 0x29, built with all pages at start-up by 0x36d3f6 from 0x319495 on)
    keeps Slots in a choice widget at menu `+0x640` (class 0x3251cc, 9 items, texts 0x50085-0x5008d); its vfunc 0x64
    is the item, and Create (0x2be1f9-0x2be21a) stores item + 2 in the game object's `+0x4c8`, the lobby's slot
    count. The choice is set to 10 when the setup opens, so before `GS_MPCreateDetails` a new room is sized 10; from
    that state on, while hosting, `multiplayer.c` reads the item each frame and calls `p2p_set_max_players` (2-10).
    `p2p.c` keeps 9 peers (players 10.254.254.1-9), counts punching peers too, and turns away a guest (from the
    heartbeat or an unknown punch) when 1 + peers reaches the size. Heartbeats: 8 s while nobody is connected, 20 s
    after, and at once when the count or the size changes. A guest punches for 40 s, because the host may learn of it up
    to 20 s late. The list refreshes every 10 s, only on the list itself.

    Back to the Lobbies page. The route to the race setup goes over LAN's page 0x27 (state 8, `GS_MPLocalWifi`), so the
    game's BACK from the setup or the lobby landed on LAN's Create and Join. Once a session has reached another state
    and is on page 0x27 in state 8 again, the port ends it (`p2p_stop`), does that page's BACK (0x2c0afc: page -1, then
    0x2d1452(0x277c88(), 7)) and, in `GS_MPMain`, opens page 0x62. LAN Racing itself starts no session and keeps its
    BACK. The room just closed is left out of the list by its id (a list fetched meanwhile may still hold it). Tested
    (dev build, deployed Worker): BACK from the setup and from the lobby, Lobbies page, `{"rooms":[]}`; LAN Racing,
    Create, BACK: Create and Join, BACK: the multiplayer menu. The two menus are seen fading for about 0.3 s.

    Closing the game. Alt+F4 and the close box (`SDL_EVENT_WINDOW_CLOSE_REQUESTED`, `shimsinput.c`), the window's
    close (`fastfive_app_close`) and the game's Quit (`-[NSApplication terminate:]`) end in `ExitProcess` without
    the session's close: the room stayed in D1, out of the list after 35 s, deleted only when someone next hosted.
    `p2p_shutdown` (all three paths) sends bye to the players and `POST /rooms/close` with a 2 s limit on the closing
    thread, then waits (2 s at most) for lobby calls still under way (BACK followed by a quick exit, or a room being
    opened). A crash or a killed process still leaves the room to its TTL.

    The rooms server's load. Before: `/rooms/heartbeat` read the room and wrote it on every call (3 s while waiting),
    `GET /rooms` read every 5 s. Now (`ROOM_TTL_MS` 45 000, column `expires_at`, index
    `idx_rooms_public_expires (is_private, expires_at)`):

    | | Before | Now |
    |---|---|---|
    | `GET /rooms` | 1 query | 0 within 3 s of the last in the same isolate, else 1 index seek; never a write |
    | Heartbeat, nothing changed, over 20 s left | read + write | read only |
    | Heartbeat, 20 s or less left, or count, size, address or queue changed | read + write | read + write |
    | Purge of dead rooms | each host | at most once a minute per isolate on host, and a cron every 15 min |
    | Guests waiting | 1 (`busy` for the rest) | up to 9 in a JSON queue (`guests`), each joined with a compare-and-set |

    The host reports only guests the server has handed over (one that punched in earlier is still in the queue; counted
    twice, a room of 10 could be `full` at 9). A delivered guest holds its place in `player_count` until the host's next
    heartbeat. `max_players` is 2-10 (default 10) and never below `player_count`; a join is `full` when `player_count`
    plus the queue reaches it. `test/local.mjs` counts the queries: 10 minutes of one waiting host and one open Lobbies
    page made 153 queries and 18 rows written; the old timings make 520 queries and 200 rows written (-71 % and -91 %).

    Tested: `test/local.mjs` 74 checks (10 -> 4 -> `full` at 4/4, 10/10 with nine queued guests, no write for an
    unchanged heartbeat, the list from the isolate, the index in the query plan, the cron purge);
    `tools/p2ptest/run.py` on loopback (1 host and 9 guests connected, the 11th told the room is full; Slots 10 -> 4
    seen in the list; a host closed with `p2p_shutdown`: its code unknown at once). Dev build against the Worker
    served locally (`node test/local.mjs serve`): Public Room listed 1/10 at the setup, 1/2 and 1/4 after presses on
    Slots, 1/4 in the lobby, the other copy's list `Player | RIO, DAY | 1/4 | Open`; the window closed while hosting:
    `room closed on the lobby (HTTP 200)`, `{"rooms":[]}` at once. On the deployed Worker, `p2ptest` saw 1/10 -> 1/4
    and no row left after a close. The game ran against the deployed Worker for the BACK tests above.

54. **The volume display over full screen (port fix, no key, Windows) and the Mac's menus under the preset.**

    Full screen. The game asks for it with `-[NSWindow setStyleMask:0]` (Alt+Enter, the Video Menu's Full Screen
    Mode, or a start with it saved in `profile1.sav`); the port's `fastfive_gl_set_fullscreen` used SDL's borderless
    full screen, a window exactly the monitor's size. An OpenGL window that covers the monitor exactly is presented
    past the desktop's composition (independent flip), so Windows' volume display, drawn by the shell, did not show
    over it, though the keys reached `DefWindowProcW` (item 47). Now on Windows the window loses its border and is
    placed with `SetWindowPos(HWND_NOTOPMOST, SWP_NOACTIVATE | SWP_FRAMECHANGED)` at the monitor's rectangle
    (`MonitorFromWindow`, `GetMonitorInfoW`) one pixel taller (`COVER_PAD_PX`). The port's client size leaves that row
    out, so the letterbox, the blit (to the top `monitor_w x monitor_h` pixels of the window's back buffer) and the
    mouse are as before, and no pixel is scaled or cut; the extra row is below the monitor. Leaving full screen puts
    the border and the window's old place back, then fits it as before. A change of display, display mode or display
    scale places it again. Linux keeps SDL's full screen.

    First run of that build: the picture filled only the top left of the screen (1280x720 of 1920x1080 at 125%
    scale). The log gave the window as 1280x719 pixels after the cover: SDL did not take the size set by the raw
    `SetWindowPos` (its window is not resizable, and its cached size stayed the old one), so the letterbox and the blit
    used the old size. Now the cover also gives SDL the size (`SDL_SetWindowSize`, `SDL_SyncWindow`), places it again
    if the client is still not `monitor_w x (monitor_h + 1)`, and while covering the port reads the client size from
    `GetClientRect` on the window itself (physical pixels under per-monitor awareness), not from SDL's cache. The blit
    goes to `(0, 1)-(monitor_w, monitor_h + 1)` in OpenGL's bottom-up rows, so the picture fills the monitor and the
    extra row is row 0, below the screen; the mouse maps through the same rectangle. Leaving full screen resizes from
    the size SDL now knows. The log line gives the monitor, the client and SDL's size. Run with the dev save (which
    starts in full screen): the log gave `client 1920x1081 (SDL 1920x1081)` at 125% scale, and clicks on the Online
    page reached the game where they were drawn (item 53).

    The preset's menus. `ORIGINAL_MAC_EXPERIENCE=1` gives the main menu More games! and Gameloft LIVE!
    (`HIDE_ONLINE_MENUS=0`, polled every menu frame) and Online and LAN the game's own "No Internet connection"
    (`MULTIPLAYER=0`, asked at each click by `online_goto`). In the first form the Video Menu and GamePatch kept the
    port's rows, locked and marked `(Mac)`. The Video Menu now saves the places and font of the game's two rows, Accept
    and Back before the port's layout (`mu_layout_save`), and under the preset puts them back (`mu_layout_apply`) and
    hides and disables the five port rows (`mu_page_rows`: visible and enabled off, text emptied); up/down then picks
    one of the game's two rows. GamePatch keeps only Original Mac (row 0), so the preset can be switched off in the
    game. Both pages check `fastfive_config_mac()` every menu frame, so a switch in GamePatch changes them, the main
    menu and Online at once; the widgets stay built and are only shown or hidden, so no pointer is freed. Accept on the
    Video Menu keeps its port behaviour (back to Options when nothing changed, Options again after a new mode).

55. **The resolution and the windowed choice at the next start (port fix, no key).**

    What the game does. The options save (0x2f6dc8) ends `profile1.sav` with nine bytes: the width and height (through
    0x989834 and 0x989850) and one byte for full screen (0x9cc518, through 0x989a38). `goFullScreen:` (0x4d6626) sets
    that byte and `goWindow` (0x4d649e) clears it. The Video Menu's Accept switches the mode (0x4aa25e) and then saves
    (0x2f70ae, in 0x1fdde0), and `windowWillClose:` (0x4d7dbc) saves again. At the start `initWindow` (0x4da80a) asks
    whether the file exists (0x2ea9c0, which calls `stat`). If it does and its version is above 12, it reads the last
    nine bytes and calls `toggleFullScreen:` with the byte. If not, it keeps its own values: the screen's size, full
    screen.

    The fault was the port's. The game's path for the file is in the folder the port gives as the Mac's Library, under
    `cache/`. `fopen` sent every `.sav` to `savegame/`; `stat` did not. So the file was written well, but the check at
    the start said there was none, and every start was in full screen at the desktop's size.

    Now `shim_stat` sends the same names to `savegame/` (`savegame_redirect`, shared by `fopen`). The other callers of
    0x2ea9c0 are the profile's load (0x2f74a2, which reads the same file again right after) and the Gameloft LIVE
    login's `profile.sav` (0x3b5702, 0x3b5aca). On under `ORIGINAL_MAC_EXPERIENCE=1`: it is how the Mac game starts.

    From a window to full screen (Windows). With that fixed, a switch to full screen after a windowed start gave a
    window of 1920x1081 whose client area was still 1783x1003, so the picture filled only the top left. For a
    borderless window that cannot be resized, SDL answers `WM_NCCALCSIZE` with the size it knows. The cover's first
    `SetWindowPos` came before `SDL_SetWindowSize`, and the second call asked for no new frame, so Windows never asked
    again. The second call now has `SWP_FRAMECHANGED` too (`cover_monitor`, item 54).

    Found by a restart after Windowed Mode and Accept: the last byte was 0 in the file, yet the log showed
    `full screen (borderless, scaled)` at the next start. Tested on Windows with copies of a save (release build, at
    1920x1080 and 125% scale): Windowed Mode, Accept, exit, then two starts, both in a window (client 1783x1003) with
    the byte still 0; then Full Screen Mode, Accept (client 1920x1081, the picture over the whole screen), exit, a start
    in full screen. 1280x720 full screen saved in the file: borderless full screen, client 1920x1081. Under the preset,
    1280x720 windowed and 1920x1080 full screen: each as saved. Dev build: five switches in one run between window and
    full screen, the sizes right each time. No save: full screen, as before. Alt+Enter goes
    through the game's own switch, so `windowWillClose:` saves it too: a 1280x720 windowed start, the switch, a close:
    byte 1, and the next start in full screen.

56. **Money after a multiplayer race (`MULTIPLAYER_CASH`, enhancement, off under the preset).**

    Single player. The race state's update calls `0x2b4bb8` (at 0x2b621e) to test for the finish. At the end that
    function pays the player: it adds the run's points (the player's car `+0x1804` and `+0x1818`, and `+0x181c` times
    1000) into the game object's `+0x1f4`, and the place's bonus into `+0x1f8`: 10000 for 1st, 6000 for 2nd, 4000 for
    3rd, none below, and a quarter of that in a drag race (event 5). `0x40e726` (called at 0x2b59ed) adds the sum to the
    profile's cash (`+0x70`) and to the total ever earned (`+0x128`), the race count (`+0x12c`) goes up by one, and
    `0x2f70ae` saves the profile. The result page `GS_Debrief` only shows the two numbers.

    Multiplayer. `0x3a571a` says whether the game has a Comms object (game object of 0x20c498, `+0x4cc`), which a LAN
    and an Online session both make with 0x3a809e. The race update asks it at 0x2b61fe: with a session it calls
    `0x2b3f32`, which records each player's time and place and opens `GS_DebriefMP`, and never calls `0x2b4bb8`. Inside
    `0x2b4bb8` the payment is skipped a second time by the same question (0x2b5790). `0x40e726` has one caller in the
    whole program and no pointer to it. The only other code that adds to `+0x70` is `0x277eb4`, called only by the cash
    shop's state `GS_UndergroundShopBuy`. `GS_DebriefMP` (0x295c56, 0x295190) touches no cash; for Gameloft LIVE's
    ranked races it posts a score to their server.

    So the Mac game pays nobody after a LAN or Online race, in any place. The port adds the payment.

    The port. The finish code `0x2b3f32` opens the results page (state 0x41) from five calls of `0x2780a2`: 0x2b40fb,
    0x2b4407, 0x2b46c8, 0x2b47ec, 0x2b4933, one for each way to finish, each reached once for the local player.
    `debrief_state` (`games/fastfive/multiplayer.c`) replaces them: it does the game's call, then pays as `0x2b4bb8`
    does. The place is the local car's `+0x16c0` (`0x2d7912(-1)`), the one the results page shows; `+0x10a0` is not used
    because a guest may never receive it. Points: `+0x1804` + `+0x1818` + `+0x181c` x 1000. Bonus: 10000, 6000, 4000,
    shifted right by two in a drag race (type 5 from `0x1ff54e`), and none for a car whose engine blew in a drag race
    (`+0x16ac`), which `0x2b4bb8` puts in 4th place. `0x40e726` adds the sum and `0x2f70ae` saves the profile. The race
    count and the trophies are left alone. The five calls' bytes are checked first; if one differs, nothing is patched.
    The key is read at the finish. Under the preset `MULTIPLAYER` is 0 as well, so no race can start there.

    Tested (Windows dev builds, two copies on one PC, copies of a save with 0 cash, Online through a local rooms
    server). Before the change, LAN and Online: cash 0 on both. After it: four Online drag races, 1st +2500 and 2nd
    +1500 each time, in the save at the finish and in the menu; an Online race with AI, 8th and 9th, +0; a LAN race,
    1st (05:18.133) +10000 and 2nd (05:22.800) +6000. With a test build that keeps `MULTIPLAYER` on under
    the preset: a LAN drag race, both 0.

57. **After an Online race, back to the room (port fix, no key).**

    The fault was the port's. Online rooms carry the game's LAN session, so the game's own way back led to LAN. OK on
    the results page (`GS_DebriefMP`, 0x295190) sets the byte behind 0x989830 and goes to state 4 (the menu's load).
    The menu's update (0x2aa6dc) then clears the byte and opens state 7 and, as `+0x4d2` is set, LAN's state 8, whose
    start (0x2c058e) deletes the session. On the way `GS_MenuMain` is on top for a frame, where the port took the
    session for ended and stopped the tunnel.

    Now `after_results` (`multiplayer.c`) follows an Online session from `GS_DebriefMP` on and keeps the tunnel and the
    room. During the load it sets the byte and the flags itself, because the Back of the game's `Host has quit`, `Client
    has quit` and `Connection Lost` pages (0x2952da, button `+0x214`) leaves them out and led to the main menu. Once
    LAN's page 0x27 is there, the port opens the next page at once: the race setup (page 0x29, state 9) for the host, the list
    of races (page 0x2a, state 0xa) for a guest whose tunnel is up, or, if the room is gone, the Lobbies page by the way
    of item 53. If the menu does not come within 5 s, the session ends as before.

    The guest's list. The game asks for races only when the list opens and on Refresh, so a guest there before the host
    pressed Create saw nothing. While a guest waits, the port does what Refresh does (0x39f534, 0x39f680) every 3 s. A
    guest back from a race waits without a time limit; if the host closes the room meanwhile, the port takes the list's
    BACK (0x3a6d48, page -1, `0x2d1452` to state 8) and the Lobbies page opens.

    LAN races have no Online session, so nothing above runs: OK on the results page opens LAN's Create and Join. On Back
    from `Client has quit` the game opens the main menu, as on the Mac.

    Tested (as in item 56): OK by the guest first, then Back by the host, and the other way round: race setup and list
    of races, the room still in `GET /rooms` with two players. The host's Create: the guest in the lobby with no key
    pressed; a second race, paid again, and back again. The game closed by the host on the results page: `Connection
    Lost`, Back, Lobbies page. BACK by the host in the setup while the guest waited: Lobbies page on both,
    `{"rooms":[]}`. A LAN race after it: Create and Join.

58. **The speed and gear in a race (`SPEEDOMETER`, enhancement, off under the preset).**

    The Mac game shows the speed nowhere. The gear is shown only in a drag race (type 5 from `0x1ff54e`), in the middle
    of the screen: HUD text `+0xa0` (`menu_font_medium`) on sprite `+0x9c`, frame 0x1d of `interface.bsprite`, inside
    the rev counter `+0x6c`. The HUD is one object (`0x2836fe`), built by 0x34e540 and 0x34cd82, updated by 0x34b36a and
    drawn by `0x35072a`. Three callers draw it: the driving part of `GS_Race` (0x28757c, call at 0x28759d), a second
    race part (0x28f8a8) and `GS_IGTutorial` (0x2a745e). The driving part already runs during the countdown, where the
    game draws its HUD too (a first build showed `0 KM/H` there), so the port also reads the race clock.

    The values. The local car is `0x2d7912(-1)` and its body is `car+0x64`. Gear: body `+0x77c` (getter 0x215422); -1 is
    neutral (0x3e8468 revs the engine freely), 0 reverse (the drag HUD writes `R`), 1-6 forward. Speed: body `+0x794`
    (getter 0x2153bc) in km/h, signed: the gearboxes (0x2134f8, 0x21375a) multiply it by 1/3.6 (0x88af28) to get m/s.
    The race clock is `car+0x1090` (its ms at `+4`, read by 0x2b6518), 0 until GO. `car+0x16b8` is set at the finish
    (0x275f06, from 0x2b4bb8).

    The port. `speedometer.c` sends the call at 0x28759d to `hud_draw`, which runs the game's HUD draw and then its own,
    so the cluster is only drawn where the game draws the HUD while the player drives. It is not drawn while the race
    clock is 0, after the finish, or when the top state is not `GS_Race` (the pause menu is `GS_IGM`). Text goes through
    the game's `0x2dd8ec` with `menu_font_medium` and `menu_font_sm` (looked up by 0x2e3c58), the font scaled to the
    screen's `+0x50` and `+0x4c` (object 0x29020a) as the HUD's text widget does (0x35ab04), then put back. The gear
    disc is frame 0x1d of `interface.bsprite` through `0x2e0bb4`. Positions are in the HUD's units (screen `+0x40`,
    `+0x44`: 960x640 at 1280x720 and 1280x800, 959x640 at 1024x768), at the bottom-right corner: the disc 42 units
    across from the edges, the speed and `KM/H` or `MPH` to its left. Drag races keep the game's gear and get the speed
    only. mph is km/h x 0.621371. The call's bytes are checked first; if they differ, nothing is patched. The GamePatch
    page has a seventh row, Speedometer (Off, KM/H, MPH); the rows moved closer together (top 72, step 64 layout units)
    so Default and BACK stay clear.

    Tested (Windows dev build, a copy of a save in a scratch folder, Quick Race, Rio): hidden in the start intro, the
    countdown and GO, shown from the race clock's first 16-17 ms; 81 km/h in 2nd, 141 in 3rd, 148 in 4th, and at
    1024x768 and 1280x800 clear of the nitro icon. Pause menu: hidden. GamePatch: KM/H to MPH applied at once and saved
    (`SPEEDOMETER=2`); Original Mac on hid the other rows and the cluster in a race (`[hud] SPEEDOMETER=0`). Drag race
    in mph: the game's gear in the middle, 51 to 112 mph at the bottom-right, nothing after the finish line or on the
    results page. Release build: the GamePatch page with seven rows.

59. **The gamepad in races and menus (`MODERN_PAD_CONTROLS`, enhancement, off under the preset).**

    The Mac game reads pads through SDL 1.3's joystick calls (0x1fd0c0, once a frame from 0x1fdde0) into 26 slots (pad
    object `+0x2d`: buttons 0-9, the d-pad's eight directions 10-17, the sticks 18-25). `0x1fcc2c` turns slots into
    input bits (0x1fa022, then 0x2180f2) by the profile's table of 14 actions (`+0x19c`; defaults at 0x88d5e0: gas 1,
    brake 2, steer 16/12 and 20/21, camera 25, nitro 0, look back 24, Rewind's 4/5 and 3, gears 5/4). Gas and brake are
    on A and B, and no menu reads a pad.

    The race. `padnav.c` sends the call of 0x1fcc2c at 0x1fddd4 to `pad_map`, which copies its own table over the
    profile's, makes the call and copies the profile's back, so nothing of it is saved and the Controls page shows the
    player's own. Gas RT (7), brake LT (6), steering left stick and d-pad, camera Y (bit 0x400), nitro A (0x200), look
    back LB and right stick left (0x200000), gear up B (0x10), gear down X (0x20), Rewind RB, and A after a crash (0x40),
    and in the Rewind A to drive on, LB and RB (0x80000, 0x100000) for back and forward in time. The pause is slot 8
    (Back) in the game; Start counts as it.
    The drag gearbox (0x2134f8) shifts again at each gear change while the bit is held, so a press of 250 ms took two
    gears; the two gear slots are now set for the first frame of a press only. The call's bytes are checked first. The
    26 slots are put back after the call.

    Look back. The driving state (0x286a0c) sets the camera to 0x11 (0x2834d4) when bit 0x200000 goes down and to 3 when
    it goes up, so the far camera was lost, and a release during the pause was never read. Driving is state id 0x34
    (0x2156c6); the crash (0x35) and the Rewind (0x3a) are other ids of the same `GS_Race`. In 0x34 the port sets the
    camera itself, 0x11 while held and then the one used before (3 to 6). In other states it sets the bit.

    Rewind. Besides the crash (0x28268a) the race mode's key handler (0x29129c) starts one in state 0x34 when the
    released bits are exactly 0x40, the game allows a Rewind (0x2f90a8: some left at `+4` of the manager 0x28381c, history
    `+0x40` at least `+0x58`, 3099 ms, and `+0xe` 0) and the camera's kind is not 1. RB sets the bit for one frame and
    clears it in the next one, or later while another slot falls, as those bits would be released with it. In the Rewind
    (0x28e5d6, 0x28e4e2) bit 0x80000 goes back in time, 0x100000 forward, and 0x40 or the gas (0x400000, set by 0x1fcc2c
    only in a Rewind) ends it on a press. The gas held from driving made that press in its first frame. Gas, LB, RB, A
    and the d-pad held when a Rewind opens are now 0 until released, as are A and RB in a crash and A when driving
    returns; the nitro, which fires on release, is 0 in crash, Rewind and pause.

    The menus. The top page (0x31363c) holds widgets in the vector at `+0x18`; its other widgets are in containers (ui
    `+0x54`) named by the page's four slots (`+0x40`). Clickable kinds by vtable: text button 0x993308 (hit box
    `+0x60`), sprite button 0x992c08 and toggle 0x993148 (box in the sprite instance, `+0x14` then `+0x20`), slider
    0x992e88 (knob `+0x18`), table 0x9931c8 (rows `+0x54`, pitch `+0x58`, scroll `+0x38`), list 0x992f08 (items `+0x20`,
    each with its place, box, shown and alpha; current item vtable `+0x58`). Boxes are in HUD units, and the slanted
    pages test a touch in page space: the page's vtable `+0x6c` maps a screen point to it. The port inverts that by
    Newton steps, or it aimed at GamePatch and clicked Tutorial. The d-pad or left stick picks the nearest box ahead, in
    a cone first. The game's own pointer moves there (`mouseMoved:`), A is `mouseDown:` / `mouseUp:` and B is Esc, all
    through the port's event queue. A new page puts the pointer on the list's current item, or on its top button, and
    follows it for 1.5 s as the page slides in. The right stick moves the pointer freely. The pointer does not jump: it
    runs for 120 ms along a cubic ease-out by the frame's time (performance counter, a frame counted as 100 ms at most),
    a new direction starts from where it is, A first puts it on its button, and a pointer moved by anything else or the
    right stick ends the run. Volume steps are set at once, as they need the pointer pressed. Nothing is sent while the
    window has no focus, or in a tutorial (`GS_Tutorial`) while the page has no button. The Video Menu (0x0d), GamePatch
    (0x60) and Lobbies (0x62) pages keep the navigation they had; with both, one B in Lobbies went back two pages. On
    Lobbies the pointer now goes to the focused button, as the font draws no marks around it, and to the picked room's
    row. On Video Menu and GamePatch it goes to the picked row's arrow, the left one after Left.

    Under the preset the key is 0: the profile's table is used as it is, and the menus take no pad but for the Original
    Mac row.

    Tested (Windows dev build, virtual Xbox and DualSense pads, a copy of a save, no mouse): logo, main menu, track,
    type, Garage, tutorial choice, race, pause, Main Menu and Yes, and from a race's results Retry and Main Menu;
    Options, its Sound sliders, GamePatch by d-pad, Multiplayer, Lobbies, Create Lobby, the race setup and back. Race:
    RT 87 km/h in 3 s, left stick and d-pad steer, RT + A 155 km/h with the nitro's flames, Y the far camera, LT to 0
    and then `R` at 35 km/h, Start the pause. Drag race: B 1st to 5th one by one, X 5th to 4th. Rewind tutorial: A after
    the crash, with no click sent. With Pad Controls on Original: RT nothing, A 88 km/h, d-pad nothing in the menus.
    With `ORIGINAL_MAC_EXPERIENCE=1` the same, and only its row on the page.

    Tested, glide: main menu, Options, Sound, Video Menu, GamePatch, Multiplayer and Lobbies (three rooms on a local
    server), d-pad and left stick; ends at 121 ms at 240 frames/s, 133 at 60 and 133 to 149 at 30. A during it opened
    GamePatch, Sound and Lobbies' Refresh; a mouse message and the right stick stopped it; Down and Up in turn started
    each run from where the pointer was. Look back: near and far camera, in a drag race, and across a pause. Rewind: RB
    with RT held, held for 5 s, tapped as RT was let go, after a crash, within 3 s of the last one and with none left
    (both nothing); LB back, A and a new RT drive on. Original and the Mac preset: LB and RB nothing, A gas, RT nothing,
    no glide.
