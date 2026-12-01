# Stop names stay on their first tile (fork feature, savegame 122.17)

The name of a stop is drawn on the tile that holds it (`tiles.front()`, the ground's text). Stock moves it to the tile
nearest the level-weighted centre of the stop (`haltestelle_t::recalc_basis_pos`) after every extension, upgrade, merge
and removal of a tile. `station_name_on_first_tile` (settings_t, saved with the game; checkbox in Settings > General, key
`i` in the owner's menuconf, next to `numbered_stations`; also simuconf.tab, which then wins over the saved value at load
like `station_far_reach`) makes `recalc_basis_pos` do nothing: a new stop has its name on its first tile and keeps it
there; when that tile is removed, `rem_grund` (stock) gives it to the oldest tile left. Switching it runs no code, so no
name moves; only the next change of a stop follows the rule in force. Names stock already centred stay where they are
(the first tile is not recorded). Export `station_name_on_first_tile` in the settings.
Tested headless on pak128.cs with a throwaway hook (grow, upgrade, remove the name tile, merge, both modes; switching
both ways moved no name; save/load, the simuconf override, a 0.122.16 copy) and the checkbox in the GDI window.

Moving a name by hand (no save change): the stop window's "Move name" button (next to the name field, pressed while
active) selects `tool_move_halt_name_t` (general tool `TOOL_MOVE_HALT_NAME`, `default_param` = the stop's id, no
menuconf entry); a click on a tile of that stop (the clicked level, else the stop's tile on another level of that square)
puts the name there, then the query tool comes back. Refused: a tile of no or another stop, a tile with a marker (its
text). `haltestelle_t::move_name_to` does the move for the tool and for `recalc_basis_pos`: it keeps the tile's road
reservation (stock dropped it when re-centring) and refreshes the open stop window's title, which pointed to the old
tile's freed text (stock showed garbage there after an extension). Same rights as renaming: anyone in a single player
game, the owner in network games. With `station_name_on_first_tile` the moved name stays; without it the next change
of the stop centres it again.
