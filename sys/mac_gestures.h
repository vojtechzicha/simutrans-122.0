/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef SYS_MAC_GESTURES_H
#define SYS_MAC_GESTURES_H


/*
 * Fork: trackpad input on macOS that SDL2 does not pass on (sdl2-compat over SDL3 has no pinch events).
 * A local NSEvent monitor sums up pinch (magnify) gestures and notes whether the last scroll came
 * from a trackpad (precise deltas) or a mouse wheel. Only built for the SDL2 backend on macOS.
 *
 * Touch screens (macOS 27): macOS turns a finger into an emulated mouse, but SDL's view gets no drags from it
 * (only the press and the release) and two fingers give nothing usable. A gesture recognizer on the window's
 * view that takes direct touches gets every finger instead, and macOS then stops emulating the mouse for
 * them; the fingers go to touch_gestures_t, which makes mouse events of them. The trackpad is not affected.
 */

class touch_gestures_t;

/// install the event monitor and the touch recognizer (once, after SDL created the window);
/// nswindow is the NSWindow, on_touch is called after every batch of touches
void mac_gestures_init(void *nswindow, void (*on_touch)());

/// the gestures of the touch screen fingers
touch_gestures_t &mac_gestures_touch();

/// takes one pending zoom step from pinching: 1 zoom in, -1 zoom out, 0 none
int mac_gestures_take_zoom_step();

/// true when the last scroll event had precise deltas (trackpad, Magic Mouse)
bool mac_gestures_scroll_is_precise();

#endif
