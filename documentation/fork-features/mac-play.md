# Playing on a Mac

`tools/mac/mac-fork.sh` (`deps`, `build`, `install`, `update`, `status`, `run`, `uninstall`) builds a
release with its own `config.mac-release` into `build/mac-release` (the dev `config.default` stays as it
is) and installs `~/Applications/Simutrans Fork.app`: the binary, the tracked `simutrans/` data of the
built commit (`git archive`), `pak128.cs` linked to OneDrive's `Games/Simutrans/pak128.cs`, and
`~/Library/Simutrans` linked to OneDrive's `Documents/Simutrans` (a local one is moved aside), so the Mac
plays the same pakset and saves as the Windows PCs. The launcher warns (notification) when OneDrive's
`simutrans-fork.commit`, the Windows build, is not in the installed build; `update` pulls `main`
fast-forward and builds it. The Mac builds from origin, so the commit installed on Windows must be
pushed (`steam-fork.sh install` warns when it is not). First run on a Mac (2026-10-16, MacBook Pro M2 Pro):
deps, update and the app work; the owner's saves crashed on load until `searchfolder_t` sorted folder
listings like NTFS (NFC names, upper-cased, by UTF-16 unit). pak128.cs has ~1100 doubled objects and the
copy read last wins, so `readdir` order (APFS: hash order, NFD names) loaded other objects than Windows.
At start the game renames `autosave-pak128.cs.sve` to `temp-load.sve` and loads that (stock). Stock deleted
`temp-load.sve` first, so a session that ended without its save on quit (crash, force quit) lost the game at the next
start (it happened, 2026-11-29). The fork never deletes it (`take_last_game` in `simmain.cc`, renames only, nothing
copied): with an autosave, the old `temp-load.sve` goes to `save/backup/autosave-<pak>-previous.sve`; without one,
`temp-load.sve` of the same pakset is loaded again; if its load did not finish the last time (`temp-load.loading`
still there), it goes to `save/autosave-<pak>-crashed-<time>.sve` and the game starts without it (no crash loop).
A session that stops on an error saves itself first to `save/rescue-<pak>-<time>.sve` (never loaded at start; the
next start says where it is): `crash-rescue.md`.
