# Jump to a position from the status bar

A click on the cursor's coordinates in the status bar (the "(x,y,z)" at the right) opens the stock
"Jump to" dialog (`jump_frame_t`, also on the J key). The field holds the view's centre as "x, y", selected, so a
paste or typing replaces it; Enter or the button centres the map on the tile.

- `jump_frame_t::parse_position` takes the first two numbers of the text, whatever stands around them: "1234, 567"
  (simutrans-map's Copy X, Y), "1234,567", "(1234,567,3)" (the status bar's own text), "x 1234 y 567". Fewer than two
  numbers, or a tile off the map, does nothing.
- `gui/simwin.cc`: `win_display_flush` records where the coordinates are drawn (`statusbar_pos_left/right`, at least
  one line height wide when the cursor is off the map) and shows the tooltip "Click to go to a position (x, y)";
  `check_pos_win` opens the dialog on a left click there (magic_jump, so a second click only raises it).
- Coordinates are the game's current ones: after a map rotation they no longer match the map tool's.
- Nothing saved. Tested on the Mac on a copy of the owner's save (dialog opens with the centre selected, a pasted
  position centres the map); the Windows build was not tried (no platform code involved).
