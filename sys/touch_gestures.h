/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef SYS_TOUCH_GESTURES_H
#define SYS_TOUCH_GESTURES_H


#include "../simtypes.h"


/*
 * Fork: turns the fingers on a touch screen into the mouse events the game knows. Positions are window
 * points with the origin top left, times milliseconds (dr_time). Platform independent: the backend feeds
 * the touches (sys/mac_gestures.mm on macOS) and takes the events.
 *
 * One finger: a tap is a left click, a drag a left drag (building, moving windows; with the query tool the
 * game pans), holding still for LONG_PRESS_MS a right click. Two fingers on the map: dragging pans it under
 * the fingers (a right drag, as with the mouse) and pinching zooms (wheel steps at the middle of the
 * fingers, only once their distance changed clearly more than their middle moved); on a window, dragging up
 * or down scrolls it (wheel steps). A two-finger tap is a right click.
 * The press of a single finger waits until it is clear that no second finger comes (it moves, lifts, or
 * a second finger arrives), so a pinch never builds or clicks anything.
 */
class touch_gestures_t
{
public:
	struct output_t {
		uint8 type; // SIM_MOUSE_MOVE or SIM_MOUSE_BUTTONS
		uint8 code; // SIM_MOUSE_* code of the button event, SIM_MOUSE_MOVED for moves
		uint8 mb;   // MOUSE_LEFTBUTTON | MOUSE_RIGHTBUTTON held after the event
		float x, y;
	};

	/// true when a game window (or the status bar) is at that point; null: never
	bool (*is_over_window)(float x, float y);

	/// how far the reported pointer moves per point of finger movement while the game pans: the game
	/// moves the map by the pointer movement times scroll_multi, so -1/scroll_multi keeps it under the finger
	float pan_gain;

	touch_gestures_t();

	void touch_down(uintptr_t id, float x, float y, uint32 now);
	void touch_move(uintptr_t id, float x, float y, uint32 now);
	void touch_up(uintptr_t id, float x, float y, uint32 now, bool cancelled);

	/// after the touches of one system event: two-finger gestures move once all fingers have their new places
	void touches_done(uint32 now);

	/// no finger is on the screen any more (the system lost track of some): ends the gesture
	void all_up();

	/// call regularly: a finger held still becomes a right click
	void tick(uint32 now);

	/// The game moved the pointer back to where a drag started (infinite drag, while it pans the map).
	/// Returns true while fingers own the pointer: then the backend must not warp the system cursor,
	/// and the following moves are reported relative to that point.
	bool pointer_warped(float x, float y);

	/// any finger on the screen
	bool is_active() const { return finger_count > 0; }

	/// takes the next event; false if none
	bool take(output_t &out);

	// tuning, in points and milliseconds
	static const int TAP_SLOP = 10;         // a finger that moved less is still a tap
	static const uint32 LONG_PRESS_MS = 550; // held still that long: right click
	static const uint32 TWO_TAP_MS = 350;    // both fingers of a two-finger tap up within that time
	static const uint32 SECOND_FINGER_MS = 60; // a finger moving that soon may still get a second one: no drag yet
	static const int SCROLL_STEP = 24;       // two-finger scrolling over a window: points per wheel step

private:
	enum state_t {
		IDLE,
		PENDING,      // one finger down, not decided yet
		LEFT_DOWN,    // one finger dragging with the left button held
		TWO_PENDING,  // two fingers down, not decided yet
		PAN_MAP,      // two fingers on the map, right button held
		SCROLL_WINDOW,// two fingers on a window
		FINISHED      // gesture done, wait until every finger is up
	};

	struct finger_t {
		uintptr_t id;
		float x, y;
		float start_x, start_y;
		bool used;
	};

	enum { MAX_FINGERS = 2, QUEUE_SIZE = 64 };

	state_t state;
	finger_t fingers[MAX_FINGERS];
	int finger_count;    // fingers on the screen, also those not tracked
	uint32 down_time;    // when the gesture's first finger came down

	// reported pointer (what the game sees) and the finger point it follows
	float rep_x, rep_y;
	float last_x, last_y;
	float gain;          // 1 until the game warps the pointer, then pan_gain

	// two fingers
	float pinch_ref;     // finger distance at the last zoom step
	float scroll_acc;    // vertical movement not yet turned into wheel steps
	bool two_moved;
	bool pinching;       // the distance changed enough: zooming
	bool two_dirty;      // two fingers moved since the last touches_done
	float start_distance;// finger distance when the second finger came down

	output_t queue[QUEUE_SIZE];
	int queue_head, queue_count;

	finger_t *find(uintptr_t id);
	int tracked() const;
	void centre(float &x, float &y) const;
	float distance() const;

	void push(uint8 type, uint8 code, uint8 mb, float x, float y);
	void move_to(float x, float y, uint8 mb);
	void button(uint8 code, uint8 mb, float x, float y);
	void click_right(float x, float y);

	void start_left_drag();
	void follow(float x, float y, uint8 mb);
	void two_fingers_moved(uint32 now);
	void end_gesture();
};

#endif
