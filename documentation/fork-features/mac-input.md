# macOS input: Retina, trackpad, touch screen (SDL2 build)

- Homebrew `sdl2` is sdl2-compat over SDL3. With `SDL_WINDOW_ALLOW_HIGHDPI` it reports mouse
  coordinates in Retina pixels, so every click missed. The flag is commented out in
  `sys/simsys_s2.cc`; keep it that way. Rendering is unchanged (the game draws a 1x texture).
- Trackpad: sdl2-compat sends many wheel events with integer `y == 0` (only `preciseY`), which stock took
  for wheel down (a swipe to zoom in zoomed out in between); `simsys_s2.cc` sums `preciseY` instead.
  SDL2 has no pinch, so `sys/mac_gestures.mm` (SDL2 on macOS only, `MAC_GESTURES`) installs an NSEvent
  monitor: pinch becomes wheel steps, and trackpad scrolls need 1.75 per step against 1 for a mouse notch.
- Touch screen (MacBook Pro M5 Pro, macOS 27, 2026-11-29): macOS emulates a mouse for one finger, but SDL3's view
  gets only the press and the release of a drag, and two fingers give nothing usable (a two-finger drag comes as
  magnify/rotate with a fixed location). `mac_gestures.mm` puts a `SimTouchRecognizer` (`allowedTouchTypes`
  Direct) on the window's content view: it gets every finger live, and macOS then stops emulating the mouse for
  touches (trackpad and mouse unchanged). `sys/touch_gestures.*` (portable) makes mouse events of them, read first
  in `internal_GetEvents`: tap = left click, one-finger drag = left drag (the press waits until the finger moves or
  lifts, and not within 60 ms, so a second finger never clicks), still 550 ms = right click, two-finger tap = right click; two fingers on
  the map = right drag (pan) plus wheel steps at their middle for every 1.3x of pinch (only once their distance
  changed 40 points and more than their middle moved, `PINCH_LOCK`: panning fingers close together zoomed every few
  moves; all fingers of one system event are moved before the gesture looks at them, `touches_done`), on a window
  (`win_is_window_at`) wheel steps every 24 points. While a finger is down `move_pointer` does not warp the cursor
  but rebases the reported pointer, scaled by -1/`scroll_multi`, so the map stays under the fingers.
  `SIMUTRANS_TOUCH_LOG=1` with `-debug 3` logs the events. Tried by the owner in-game; not testable with
  `tools/mac-test` (it can only fake mouse events).
