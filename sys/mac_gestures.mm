/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#import <AppKit/AppKit.h>

#include "mac_gestures.h"
#include "touch_gestures.h"
#include "simsys.h"


// Sum of NSEvent magnification (relative size change) for one zoom step. Simutrans zoom levels are
// about a third apart, a pinch that doubles the distance of the fingers sums to about 1.
static const double MAGNIFY_PER_STEP = 0.25;

static double magnify_sum = 0;
static int pending_steps = 0;
static bool scroll_precise = false;
static id monitor = nil;

static touch_gestures_t touch;
static void (*touch_callback)() = NULL;


touch_gestures_t &mac_gestures_touch()
{
	return touch;
}


/*
 * Takes the direct touches (a touch screen) of the view it is on and hands them to touch_gestures_t. It
 * never recognizes anything itself: being there with allowedTouchTypes Direct is what makes macOS send the
 * touches here instead of emulating a mouse. Trackpad touches (indirect) and real mouse clicks pass by.
 */
@interface SimTouchRecognizer : NSGestureRecognizer
@end

@implementation SimTouchRecognizer
{
	NSMutableDictionary *ids; // touch identity -> number for touch_gestures_t
	uintptr_t next_id;
}

- (void)handleTouches:(NSEvent *)event
{
	if(  !ids  ) {
		ids = [[NSMutableDictionary alloc] init]; // owned (the build may not use ARC)
	}
	NSView *view = self.view;
	const CGFloat h = view.bounds.size.height;
	const uint32 now = dr_time();
	for(  NSTouch *t in [event touchesMatchingPhase:NSTouchPhaseAny inView:view]  ) {
		if(  t.type != NSTouchTypeDirect  ) {
			continue;
		}
		NSPoint p = [t locationInView:view];
		const float x = (float)p.x;
		const float y = view.isFlipped ? (float)p.y : (float)(h - p.y);
		switch(  t.phase  ) {
			case NSTouchPhaseBegan: {
				const uintptr_t id = ++next_id;
				ids[t.identity] = @(id);
				touch.touch_down( id, x, y, now );
				break;
			}
			case NSTouchPhaseMoved: {
				NSNumber *id = ids[t.identity];
				if(  id  ) {
					touch.touch_move( id.unsignedLongValue, x, y, now );
				}
				break;
			}
			case NSTouchPhaseEnded:
			case NSTouchPhaseCancelled: {
				NSNumber *id = ids[t.identity];
				if(  id  ) {
					touch.touch_up( id.unsignedLongValue, x, y, now, t.phase == NSTouchPhaseCancelled );
					[ids removeObjectForKey:t.identity];
				}
				break;
			}
			default:
				break;
		}
	}
	touch.touches_done( now );
	if(  [event touchesMatchingPhase:NSTouchPhaseTouching inView:nil].count == 0  &&  touch.is_active()  ) {
		// every finger is off, also those whose end we did not see
		touch.all_up();
		[ids removeAllObjects];
	}
	if(  touch_callback  ) {
		touch_callback();
	}
}

- (void)touchesBeganWithEvent:(NSEvent *)event     { [self handleTouches:event]; }
- (void)touchesMovedWithEvent:(NSEvent *)event     { [self handleTouches:event]; }
- (void)touchesEndedWithEvent:(NSEvent *)event     { [self handleTouches:event]; }
- (void)touchesCancelledWithEvent:(NSEvent *)event { [self handleTouches:event]; }

@end


void mac_gestures_init(void *nswindow, void (*on_touch)())
{
	if(  monitor  ) {
		return;
	}
	touch_callback = on_touch;
	NSWindow *window = (__bridge NSWindow *)nswindow;
	if(  window  &&  window.contentView  ) {
		SimTouchRecognizer *recognizer = [[SimTouchRecognizer alloc] initWithTarget:nil action:nil];
		recognizer.allowedTouchTypes = NSTouchTypeMaskDirect;
		recognizer.delaysPrimaryMouseButtonEvents = NO;
		recognizer.delaysSecondaryMouseButtonEvents = NO;
		recognizer.delaysOtherMouseButtonEvents = NO;
		recognizer.delaysMagnificationEvents = NO;
		recognizer.delaysRotationEvents = NO;
		[window.contentView addGestureRecognizer:recognizer];
	}
	// local monitors run on the main thread while SDL pumps the event queue, before the event goes to the window
	monitor = [NSEvent addLocalMonitorForEventsMatchingMask:(NSEventMaskMagnify | NSEventMaskScrollWheel) handler:^NSEvent *(NSEvent *event) {
		if(  event.type == NSEventTypeScrollWheel  ) {
			scroll_precise = event.hasPreciseScrollingDeltas;
		}
		else if(  event.type == NSEventTypeMagnify  &&  !touch.is_active()  ) {
			// (a pinch on the touch screen zooms through touch_gestures_t)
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
