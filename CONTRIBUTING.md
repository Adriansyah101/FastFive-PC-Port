# Contributing

This page is for changes to the source. Report bugs as [Reporting a bug](README.md#reporting-a-bug) says.

## Ground rules

- **Nothing from the game goes in.** No game files, art, sound, text, dumps or anything made from them, the icon
  included. The one exception is the documentation screenshots, `docs/*.webp`. `.gitignore` keeps out the usual places,
  but check your commit too.
- **The Mac game is the reference.** The port plays as the Mac did unless a setting says otherwise:
  - a fix for a problem that running on a PC causes, and a speed-up that changes no picture and no rule, is on, also
    under `ORIGINAL_MAC_EXPERIENCE=1`;
  - a fix for a bug the Mac game has too is on by default; it goes off under `ORIGINAL_MAC_EXPERIENCE=1` if it changes
    how the game plays, looks or sounds (the key-tap fix changes none of these and stays on);
  - an enhancement gets its own key, is on in a new `FastFive.ini` and goes into `mac_preset` in
    `games/fastfive/settings.c` with the Mac's value.

  A key left blank or missing takes its built-in value, which is the same as a new file's. If a new key differs, say so
  in its help text. Keep a help text under 500 characters: `core/config.c` reads the file in 512-byte lines.
- **Native UI only.** Settings go in `FastFive.ini`, or into the game's own menus; no overlay of the port's.
- **Multiplayer network.** Multiplayer code stays in `shims/shimsnet.c` and `shims/p2p.c`. The game's sockets reach only
  the local network and a room's players; host names are not looked up for the game. The only outside hosts in
  multiplayer are the two STUN servers and `LOBBY_URL`. `MULTIPLAYER=0` must leave no multiplayer traffic. A new
  multiplayer host or a new field sent to the rooms server needs a line in the README's Privacy section.
- **Release check.** The only network use outside multiplayer is the release check of release builds: a request to
  `api.github.com` at start, and the download from `github.com` if the player accepts the update. It sends the port's
  name and version and nothing else; keep it so.
- **Left as they are on purpose.** The HUD and menus, screen shake, the garage's turning filter (`0x29afa8`) and the
  swinging decoration (`0x43166c`) were checked at high frame rates and need no change. Change them only with a
  measurement that shows a difference.

## Where code goes

| Folder | What belongs there |
|---|---|
| `host/core/` | The loader. It knows no game, and reaches one only through `core/game.h` and the game's `layout.h` |
| `host/shims/` | The macOS libraries the game imports, over SDL3 and OpenGL, plus the sockets and the Online tunnel. No game addresses and no rooms-server address |
| `host/games/fastfive/` | Everything about this game: `layout.h`, `settings.c`, `game.c` (patches, between frames), `highfpsphysics.c`, `menuui.c`, `videomenu.c`, `gamepatch.c`, `multiplayer.c`, `speedometer.c`, `padnav.c`, `pvrtc.c`, `vbostatic.c` |
| `host/games/template/` | A game with no patches. It must keep building with `core/` and `shims/` alone |
| `cloud/fastfive-rooms/` | The Online rooms server (Cloudflare Worker and D1) and its checks |
| `tools/p2ptest/` | The loopback test of the Online tunnel |

System calls go through `core/platform.h` (the loader) or `shims/compat.h` (the Win32 subset the shims and the game
layer use, over pthreads and POSIX on Linux), never straight to one system. A host function the game's code calls
keeps 16-byte stack alignment (`__attribute__((force_align_arg_pointer))`). Every patch of the game's code checks the
bytes it replaces first; if they differ it logs a line and does nothing.

[`docs/NOTES.md`](docs/NOTES.md) explains how the parts work, with notes on the ABI and on adding another game.

## Building and checking

- Build as the [README](README.md#build-instructions-for-developers) says, on Windows, Linux or both.
- **No warnings.** `-Wall -Wextra -Wshadow -Wredundant-decls -Wunused-macros` with none, for Windows and Linux,
  plain, dev and release, `fastfive` and `template`.
- **Release builds stay clean.** Traces, test aids and their `FASTFIVE_*` variables go behind `FASTFIVE_DEV`
  (`core/log.h`; `fastfive_dbgenv` in `shims/shims.h` reads a variable only in a dev or plain build), so a release has
  none of them. Their rows in `settings.c` sit in `[Diagnostics]` under `#if FASTFIVE_DEV`; a setting players use for a
  bug report (`LOG`, `SPIKE_MS`) goes in `[Log]`. No build may hold a path or name of the machine that built it: search
  the exe or ELF for your user name, computer name and project folder, in 8-bit text and UTF-16LE. The log must not name
  the player's folders.

## Testing

The multiplayer code has automated tests; the rest is checked by hand. Before a change goes in:

- Multiplayer: `node cloud/fastfive-rooms/test/local.mjs test` (the rooms server) and `py -3 tools\p2ptest\run.py` (the
  tunnel, on 127.0.0.1) must pass.
- `FastFive.exe --verify-only` (dev or plain build) loads and checks the game with no window: it must end with
  `STAGE 1 PASSED` and the same patch and import counts as before.
- Start the game and play through to a Quick Race and back, with the dev build and a save of your own kept apart from
  the one you play with.
- For a change that touches timing, measure it at 30, 60 and 120 frames a second (`FRAME_RATE`, or `FASTFIVE_FRAME_MS`
  and `FASTFIVE_HIGH_FPS_PHYSICS` for one run) and compare; the numbers in `docs/NOTES.md` were made that way.
- On release builds, run the privacy search above.

## Documenting a change

Each fix or enhancement is written up in four places:

- [`docs/NOTES.md`](docs/NOTES.md): a numbered item that says **why** the change was made, **whose fault** the
  problem was (the original game's or the port's), **what it does under `ORIGINAL_MAC_EXPERIENCE`**, **how it was
  found** and how it was tested, with the game's addresses. A new key also gets a row in the table of every key's
  history.
- [`FIXES.txt`](FIXES.txt): the key in plain words, for players.
- [`CHANGELOG.md`](CHANGELOG.md): one entry, under the part of the port it belongs to.
- [`PATCHNOTES.md`](PATCHNOTES.md): one line, in its category.

The source has no comments, in C, assembly, the link script, CMake, PowerShell, shell, Python, JavaScript, SQL or TOML
(a `#!` line is not a comment). A game address, an instruction's bytes, a struct offset or a system value gets a named
constant (`DRAG_SHIFT_JE`, `OP_JMP_REL32`, `NSEV_KEYCODE`, `MAC_ETIMEDOUT`) instead of a note beside a number. The why
of a change, an ABI rule or a driver's quirk goes in its item in [`docs/NOTES.md`](docs/NOTES.md). Host names carry
`fastfive_` / `FASTFIVE_`, never a short form.

## Pull requests

Say what the change does, why, and how you tested it: which system, which build, which frame rates, and what you
looked at in the game. Keep a pull request to one change.
