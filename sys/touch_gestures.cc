/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <math.h>

#include "touch_gestures.h"
#include "simsys.h"
#include "../simevent.h"


// finger distance ratio for one zoom step (the game's zoom levels are about a third apart)
static const float ZOOM_RATIO = 1.3f;
// two fingers that spread or close by this much are pinching, not tapping
static const float PINCH_START = 1.12f;
// Two fingers on the map pan it; they zoom only once the distance between them changed by this many points since
// they came down, and more than their middle moved (a pinch, not the drift of a pan). Panning fingers close
// together change their distance by a third easily, which zoomed every few moves.
static const float PINCH_LOCK = 40.0f;


touch_gestures_t::touch_gestures_t() :
	is_over_window(NULL),
	pan_gain(1.0f),
	state(IDLE),
	finger_count(0),
	down_time(0),
	rep_x(0), rep_y(0),
	last_x(0), last_y(0),
	gain(1.0f),
	pinch_ref(1.0f),
	scroll_acc(0),
	two_moved(false),
	pinching(false),
	two_dirty(false),
	start_distance(1.0f),
	queue_head(0),
	queue_count(0)
{
	for(  int i = 0;  i < MAX_FINGERS;  i++  ) {
		fingers[i].used = false;
	}
}


touch_gestures_t::finger_t *touch_gestures_t::find(uintptr_t id)
{
	for(  int i = 0;  i < MAX_FINGERS;  i++  ) {
		if(  fingers[i].used  &&  fingers[i].id == id  ) {
			return &fingers[i];
		}
	}
	return NULL;
}


int touch_gestures_t::tracked() const
{
	int n = 0;
	for(  int i = 0;  i < MAX_FINGERS;  i++  ) {
		n += fingers[i].used;
	}
	return n;
}


void touch_gestures_t::centre(float &x, float &y) const
{
	x = y = 0;
	int n = 0;
	for(  int i = 0;  i < MAX_FINGERS;  i++  ) {
		if(  fingers[i].used  ) {
			x += fingers[i].x;
			y += fingers[i].y;
			n++;
		}
	}
	if(  n > 0  ) {
		x /= n;
		y /= n;
	}
}


float touch_gestures_t::distance() const
{
	if(  !fingers[0].used  ||  !fingers[1].used  ) {
		return 1.0f;
	}
	const float dx = fingers[0].x - fingers[1].x;
	const float dy = fingers[0].y - fingers[1].y;
	const float d = sqrtf( dx*dx + dy*dy );
	return d < 1.0f ? 1.0f : d;
}


void touch_gestures_t::push(uint8 type, uint8 code, uint8 mb, float x, float y)
{
	if(  type == SIM_MOUSE_MOVE  &&  queue_count > 0  ) {
		// a move right after a move only updates it: the game reads one event per call, touches come at 120 Hz
		output_t &last = queue[(queue_head + queue_count - 1) % QUEUE_SIZE];
		if(  last.type == SIM_MOUSE_MOVE  &&  last.mb == mb  ) {
			last.x = x;
			last.y = y;
			return;
		}
	}
	if(  queue_count >= QUEUE_SIZE  ) {
		return; // the game stopped reading; drop it
	}
	output_t &o = queue[(queue_head + queue_count) % QUEUE_SIZE];
	o.type = type;
	o.code = code;
	o.mb = mb;
	o.x = x;
	o.y = y;
	queue_count++;
}


void touch_gestures_t::move_to(float x, float y, uint8 mb)
{
	push( SIM_MOUSE_MOVE, SIM_MOUSE_MOVED, mb, x, y );
}


void touch_gestures_t::button(uint8 code, uint8 mb, float x, float y)
{
	push( SIM_MOUSE_BUTTONS, code, mb, x, y );
}


void touch_gestures_t::click_right(float x, float y)
{
	move_to( x, y, 0 );
	button( SIM_MOUSE_RIGHTBUTTON, MOUSE_RIGHTBUTTON, x, y );
	button( SIM_MOUSE_RIGHTUP, 0, x, y );
}


bool touch_gestures_t::take(output_t &out)
{
	if(  queue_count == 0  ) {
		return false;
	}
	out = queue[queue_head];
	queue_head = (queue_head + 1) % QUEUE_SIZE;
	queue_count--;
	return true;
}


void touch_gestures_t::start_left_drag()
{
	finger_t &f = fingers[0].used ? fingers[0] : fingers[1];
	// the press goes where the finger came down, so a drag starts on the tile or button touched
	move_to( f.start_x, f.start_y, 0 );
	button( SIM_MOUSE_LEFTBUTTON, MOUSE_LEFTBUTTON, f.start_x, f.start_y );
	rep_x = last_x = f.start_x;
	rep_y = last_y = f.start_y;
	gain = 1.0f;
	state = LEFT_DOWN;
}


void touch_gestures_t::follow(float x, float y, uint8 mb)
{
	rep_x += (x - last_x) * gain;
	rep_y += (y - last_y) * gain;
	last_x = x;
	last_y = y;
	move_to( rep_x, rep_y, mb );
}


void touch_gestures_t::touch_down(uintptr_t id, float x, float y, uint32 now)
{
	finger_count++;
	if(  state == FINISHED  ||  state == LEFT_DOWN  ||  tracked() >= MAX_FINGERS  ||  find( id )  ) {
		return; // not part of this gesture
	}
	finger_t *f = !fingers[0].used ? &fingers[0] : &fingers[1];
	f->id = id;
	f->x = f->start_x = x;
	f->y = f->start_y = y;
	f->used = true;

	if(  state == IDLE  ) {
		state = PENDING;
		down_time = now;
	}
	else if(  state == PENDING  ) {
		// second finger: a two-finger gesture, measured from here
		for(  int i = 0;  i < MAX_FINGERS;  i++  ) {
			fingers[i].start_x = fingers[i].x;
			fingers[i].start_y = fingers[i].y;
		}
		state = TWO_PENDING;
		down_time = now;
		two_moved = false;
		pinching = false;
		pinch_ref = start_distance = distance();
		scroll_acc = 0;
	}
}


void touch_gestures_t::touch_move(uintptr_t id, float x, float y, uint32 now)
{
	finger_t *f = find( id );
	if(  !f  ) {
		return;
	}
	f->x = x;
	f->y = y;

	switch(  state  ) {
		case PENDING:
			// a drag, once the second finger of a two-finger gesture would have come down
			if(  (fabsf( x - f->start_x ) > TAP_SLOP  ||  fabsf( y - f->start_y ) > TAP_SLOP)  &&  now - down_time >= SECOND_FINGER_MS  ) {
				start_left_drag();
				follow( x, y, MOUSE_LEFTBUTTON );
			}
			break;

		case LEFT_DOWN:
			follow( x, y, MOUSE_LEFTBUTTON );
			break;

		case TWO_PENDING:
		case PAN_MAP:
		case SCROLL_WINDOW:
			// handled in touches_done, when every finger of the event has its new place: one finger moved
			// before the other changes their distance and middle for a moment
			two_dirty = true;
			break;

		default:
			break;
	}
}


void touch_gestures_t::touches_done(uint32 now)
{
	if(  two_dirty  ) {
		two_dirty = false;
		if(  state == TWO_PENDING  ||  state == PAN_MAP  ||  state == SCROLL_WINDOW  ) {
			two_fingers_moved( now );
		}
	}
}


void touch_gestures_t::two_fingers_moved(uint32)
{
	float cx, cy;
	centre( cx, cy );
	const float d = distance();

	if(  state == TWO_PENDING  ) {
		const float sx = (fingers[0].start_x + fingers[1].start_x) / 2;
		const float sy = (fingers[0].start_y + fingers[1].start_y) / 2;
		const float ratio = d / pinch_ref;
		if(  fabsf( cx - sx ) <= TAP_SLOP  &&  fabsf( cy - sy ) <= TAP_SLOP  &&  ratio < PINCH_START  &&  ratio > 1.0f / PINCH_START  ) {
			return;
		}
		two_moved = true;
		if(  is_over_window  &&  is_over_window( sx, sy )  ) {
			state = SCROLL_WINDOW;
			move_to( sx, sy, 0 );
			last_y = sy;
			scroll_acc = 0;
		}
		else {
			state = PAN_MAP;
			move_to( sx, sy, 0 );
			button( SIM_MOUSE_RIGHTBUTTON, MOUSE_RIGHTBUTTON, sx, sy );
			rep_x = last_x = sx;
			rep_y = last_y = sy;
			gain = pan_gain;
		}
	}

	if(  state == PAN_MAP  ) {
		follow( cx, cy, MOUSE_RIGHTBUTTON );

		if(  !pinching  ) {
			const float sx = (fingers[0].start_x + fingers[1].start_x) / 2;
			const float sy = (fingers[0].start_y + fingers[1].start_y) / 2;
			const float spread = fabsf( d - start_distance );
			pinching = spread >= PINCH_LOCK  &&  spread > sqrtf( (cx - sx) * (cx - sx) + (cy - sy) * (cy - sy) );
		}
		// pinch: wheel steps at the middle of the fingers, so the tile there stays under them
		const float ratio = d / pinch_ref;
		if(  pinching  &&  (ratio >= ZOOM_RATIO  ||  ratio <= 1.0f / ZOOM_RATIO)  ) {
			const bool zoom_in = ratio > 1.0f;
			if(  !is_over_window  ||  !is_over_window( cx, cy )  ) {
				// the game zooms around the cursor tile, which only moves without a button held
				button( SIM_MOUSE_RIGHTUP, 0, rep_x, rep_y );
				move_to( cx, cy, 0 );
				button( zoom_in ? SIM_MOUSE_WHEELUP : SIM_MOUSE_WHEELDOWN, 0, cx, cy );
				button( SIM_MOUSE_RIGHTBUTTON, MOUSE_RIGHTBUTTON, cx, cy );
				rep_x = last_x = cx;
				rep_y = last_y = cy;
				gain = pan_gain;
			}
			pinch_ref = zoom_in ? pinch_ref * ZOOM_RATIO : pinch_ref / ZOOM_RATIO;
		}
	}
	else if(  state == SCROLL_WINDOW  ) {
		scroll_acc += cy - last_y;
		last_y = cy;
		while(  scroll_acc <= -SCROLL_STEP  ) {
			// fingers up: the content follows them up, i.e. scroll down
			button( SIM_MOUSE_WHEELDOWN, 0, cx, cy );
			scroll_acc += SCROLL_STEP;
		}
		while(  scroll_acc >= SCROLL_STEP  ) {
			button( SIM_MOUSE_WHEELUP, 0, cx, cy );
			scroll_acc -= SCROLL_STEP;
		}
	}
}


void touch_gestures_t::end_gesture()
{
	switch(  state  ) {
		case LEFT_DOWN:
			button( SIM_MOUSE_LEFTUP, 0, rep_x, rep_y );
			break;
		case PAN_MAP:
			button( SIM_MOUSE_RIGHTUP, 0, rep_x, rep_y );
			break;
		default:
			break;
	}
	state = FINISHED;
}


void touch_gestures_t::touch_up(uintptr_t id, float x, float y, uint32 now, bool cancelled)
{
	if(  finger_count > 0  ) {
		finger_count--;
	}
	finger_t *f = find( id );
	if(  f  ) {
		f->x = x;
		f->y = y;

		switch(  state  ) {
			case PENDING:
				if(  !cancelled  ) {
					// tap: the click goes where the finger came down
					move_to( f->start_x, f->start_y, 0 );
					button( SIM_MOUSE_LEFTBUTTON, MOUSE_LEFTBUTTON, f->start_x, f->start_y );
					button( SIM_MOUSE_LEFTUP, 0, f->start_x, f->start_y );
				}
				state = FINISHED;
				break;

			case LEFT_DOWN:
				if(  !cancelled  ) {
					follow( x, y, MOUSE_LEFTBUTTON );
				}
				end_gesture();
				break;

			case TWO_PENDING:
				if(  !cancelled  &&  !two_moved  &&  now - down_time <= TWO_TAP_MS  ) {
					float cx, cy;
					centre( cx, cy );
					click_right( cx, cy );
				}
				state = FINISHED;
				break;

			case PAN_MAP:
			case SCROLL_WINDOW:
				end_gesture();
				break;

			default:
				break;
		}
		f->used = false;
	}

	if(  finger_count == 0  ) {
		if(  state != FINISHED  &&  state != IDLE  ) {
			end_gesture();
		}
		state = IDLE;
		for(  int i = 0;  i < MAX_FINGERS;  i++  ) {
			fingers[i].used = false;
		}
	}
}


void touch_gestures_t::all_up()
{
	if(  state != FINISHED  &&  state != IDLE  ) {
		end_gesture();
	}
	state = IDLE;
	finger_count = 0;
	for(  int i = 0;  i < MAX_FINGERS;  i++  ) {
		fingers[i].used = false;
	}
}


void touch_gestures_t::tick(uint32 now)
{
	if(  state != PENDING  ) {
		return;
	}
	const finger_t &f = fingers[0].used ? fingers[0] : fingers[1];
	if(  (fabsf( f.x - f.start_x ) > TAP_SLOP  ||  fabsf( f.y - f.start_y ) > TAP_SLOP)  ) {
		// moved before SECOND_FINGER_MS and then stood still: the drag starts now
		if(  now - down_time >= SECOND_FINGER_MS  ) {
			start_left_drag();
			follow( f.x, f.y, MOUSE_LEFTBUTTON );
		}
	}
	else if(  now - down_time >= LONG_PRESS_MS  ) {
		click_right( f.start_x, f.start_y );
		state = FINISHED;
	}
}


bool touch_gestures_t::pointer_warped(float x, float y)
{
	if(  state == LEFT_DOWN  ||  state == PAN_MAP  ) {
		// the game pans: from now on the pointer moves relative to this point, scaled so the map follows the finger
		rep_x = x;
		rep_y = y;
		gain = pan_gain;
	}
	return finger_count > 0;
}
