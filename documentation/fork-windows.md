# Windows: the fork is the Steam game (since 2026-09-12)

The owner plays the fork through Steam. `tools/windows/steam-fork.sh` (run from Git Bash) builds
with MSYS2 MinGW64 and installs the result as `simutrans.exe` in the Steam game folder
(`D:\SteamLibrary\steamapps\common\Simutrans`); the exe Steam shipped is kept next to it as
`simutrans-stock.exe`, and a Steam update that replaces `simutrans.exe` is detected and backed up
again on the next install. `install` also appends the fork's `simutrans/text/en.tab` pairs that
Steam's `text/en.tab` lacks (Steam's file kept as `en.tab-stock`) and copies the help pages the
fork changed (`text/en/*`, originals as `*-stock`); `restore` puts both back. Commands: `build`, `install`, `update` (both), `restore` (stock exe
back), `status`, `downgrade NAME [OUT.sve]`, `export NAME OUT.json`.

**Every install goes to this PC and to OneDrive, so the owner's other PCs never fall behind.**
- After every fork change that is merged to `main`, run `tools/windows/steam-fork.sh update`. Its `install`
  puts the exe and texts into the local Steam folder *and* into `D:\OneDrive\Games\Simutrans`
  (`ONEDRIVE_GAME_DIR`), the folder the other PCs install from. Never copy `build/default/sim.exe` into the
  Steam folder by hand: that skips OneDrive, and a save written here then does not load on the other PC.
- `steam-fork.sh status` says whether the OneDrive copy matches the installed exe; fix a mismatch with
  `install`.
- Pakset changes go into `D:\OneDrive\Games\Simutrans\pak128.cs` (the pakset repo's `PAK_TARGET_DIR`).
  Steam's `pak128.cs` here and on every other PC is a junction to that folder, so a pak installed there
  reaches every PC; never install paks into a Steam folder directly.
- The user dir `D:\OneDrive\Documents\Simutrans` (saves, `simuconf.tab`) is the same OneDrive folder on
  every PC (Documents redirected).
- Push `main` before (or right after) `update`: a Mac builds the fork from origin with
  `tools/mac/mac-fork.sh update` (see `mac-play.md` in `documentation/fork-features/`), and `install` warns when the installed build
  is not on `origin/main`.
- On the other PCs, `D:\OneDrive\Games\Simutrans\install.ps1` (run by `Games\runas-<pc>.ps1`, on the Yoga
  every 15 minutes by the "Sync Games to OneDrive" task) junctions `pak128.cs` and copies the exe and texts
  into that PC's Steam folder when they changed (Steam's exe kept as `simutrans-stock.exe`). It is not in this
  repo; it skips everything when the OneDrive folder has no exe. The owner's how-to is the Obsidian note
  `D:\Notes\VZ Notes\Simutrans fork on another PC.md`.

The build is `STATIC = 1`, so the exe needs no MinGW DLLs and runs from Steam. `config.default`
for it (the script writes this if the file is missing):

```
BACKEND = gdi
OSTYPE = mingw
DEBUG = 0
OPTIMISE = 1
MULTI_THREAD = 1
USE_FREETYPE = 1
USE_ZSTD = 1
WITH_REVISION = 0
STATIC = 1
FREETYPE_CONFIG = pkg-config freetype2
```

MSYS2 is at `C:\msys64` (`winget install MSYS2.MSYS2`), packages: `make mingw-w64-x86_64-gcc
mingw-w64-x86_64-freetype mingw-w64-x86_64-zstd mingw-w64-x86_64-libpng mingw-w64-x86_64-brotli
mingw-w64-x86_64-bzip2 mingw-w64-x86_64-zlib mingw-w64-x86_64-pkg-config`. `FREETYPE_CONFIG` is
required or `display/font.cc` fails on `ft2build.h`. From Git Bash the build is
`MSYSTEM=MINGW64 /c/msys64/usr/bin/bash.exe -lc 'cd <repo> && make -j20'` (the login shell ignores
the caller's cwd). Visual Studio (`Simutrans.sln`, GDI Release) also works but needs the .lib files.

The user dir is the redirected Documents folder `D:\OneDrive\Documents\Simutrans` (saves in
`save/`, add-ons, `settings.xml`, autosave). Its `simuconf.tab` holds the owner's fork settings:
`minutes_per_month = 480`, `calendar_seasons = 1`, `pak_file_path = pak128.cs/` (no pakset dialog)
and `warn_doubled_objects = 0` (a fork key: the doubled-objects list is only logged). The
`addons/pak128.cs` folder there is empty, so "reading addon object data failed" at start is
expected; the add-ons live inside the pakset folder. The owner's main game is `save/FORK-CZR.sve` (fork
save format 0.122.1); `save/CZR.sve` is the last stock-format save of the same game.

Batch mode: `-load NAME -export FILE.json` dumps a game, `-load NAME -saveas FILE.sve
[-saveversion 0.122.0]` rewrites it and quits. Version 0.122.0 leaves out the fork's fields, so
the stock game (or the stock exe, `steam-fork.sh restore`) can open the file; that is what
`steam-fork.sh downgrade NAME` does (writes `save/NAME-122.0.sve`). Both must run from the Steam
folder with `-use_workdir -objects pak128.cs` so pakset and add-ons are found; the script does
that. Loading the 175 MB save takes about a minute. The pakset reports "doubled objects" and
missing producers for some goods; both are tolerated in batch mode.

Verified on the real save: export (65 MB JSON), the calendar clock, and the fork loading and
saving the game. To test the viewer with the real file, serve `tools/saveviewer/` and the JSON
over http (see `tools/saveviewer/README.md`); Playwright for Python is installed and drives the
installed Chrome (`channel="chrome"`).

Welcome screen build info: `tools/fork-build-info.sh` writes `fork_build_info.h` (ignored) with the
version (`122.0+N (hash)`, commits since the tag), build date and up to 12 commit subjects, which
`gui/banner.cc` shows under the version. `build` passes the commit installed in Steam
(`simutrans-fork.commit`, written by `install` from `build/default/sim.commit`) as `FORK_SINCE`, so
the list is what is new since the installed build (the latest commits when nothing is). The MSYS2
shell has no git, so the script runs from Git Bash before `make`; the Makefile runs it itself only
where git exists (macOS) and defines `FORK_BUILD_INFO` when the header is there.

GUI checks on Windows: `tools/win-test/win.ps1` screenshots the GDI window and sends clicks and
keys (`pwsh tools/win-test/win.ps1 shot out.png`, `click X Y [left|right|middle]`, `keys "{ESC}"`).
Coordinates are client-relative like the macOS helpers.

Saves and autosaves from the fork carry the fork's save version, which a stock exe refuses, so
`downgrade` the saves you need before `restore`. `settings.xml` is written with the stock version
string (`SETTINGS_SAVE_VER_NR`) on purpose: an exe that finds a newer `settings.xml` deletes it,
and the next start then asks for the language (the fork now picks English silently anyway).
