/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#import <AppKit/AppKit.h>

#include "mac_gestures.h"


// Sum of NSEvent magnification (relative size change) for one zoom step. Simutrans zoom levels are
// about a third apart, a pinch that doubles the distance of the fingers sums to about 1.
static const double MAGNIFY_PER_STEP = 0.25;

static double magnify_sum = 0;
static int pending_steps = 0;
static bool scroll_precise = false;
static id monitor = nil;


void mac_gestures_init()
{
	if(  monitor  ) {
		return;
	}
	// local monitors run on the main thread while SDL pumps the event queue, before the event goes to the window
	monitor = [NSEvent addLocalMonitorForEventsMatchingMask:(NSEventMaskMagnify | NSEventMaskScrollWheel) handler:^NSEvent *(NSEvent *event) {
		if(  event.type == NSEventTypeScrollWheel  ) {
			scroll_precise = event.hasPreciseScrollingDeltas;
		}
		else if(  event.type == NSEventTypeMagnify  ) {
			if(  event.phase == NSEventPhaseBegan  ) {
				magnify_sum = 0;
			}
			const double m = event.magnification;
			if(  (m > 0) != (magnify_sum > 0)  ) {
				magnify_sum = 0; // turned round: start a new step
			}
			magnify_sum += m;
			while(  magnify_sum >= MAGNIFY_PER_STEP  ) {
				magnify_sum -= MAGNIFY_PER_STEP;
				pending_steps++;
			}
			while(  magnify_sum <= -MAGNIFY_PER_STEP  ) {
				magnify_sum += MAGNIFY_PER_STEP;
				pending_steps--;
			}
		}
		return event;
	}];
}


int mac_gestures_take_zoom_step()
{
	if(  pending_steps > 0  ) {
		pending_steps--;
		return 1;
	}
	if(  pending_steps < 0  ) {
		pending_steps++;
		return -1;
	}
	return 0;
}


bool mac_gestures_scroll_is_precise()
{
	return scroll_precise;
}
