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
 */

/// install the event monitor (once, after SDL created the application)
void mac_gestures_init();

/// takes one pending zoom step from pinching: 1 zoom in, -1 zoom out, 0 none
int mac_gestures_take_zoom_step();

/// true when the last scroll event had precise deltas (trackpad, Magic Mouse)
bool mac_gestures_scroll_is_precise();

#endif
