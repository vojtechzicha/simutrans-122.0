/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef DATAOBJ_SCHEDULE_ENTRY_H
#define DATAOBJ_SCHEDULE_ENTRY_H


#include <string.h>
#include "koord3d.h"
#include "../utils/plainstring.h"

/**
 * A schedule entry.
 */
struct schedule_entry_t
{
public:
	/**
	 * Stop type (fork): what cargo may do at this entry and how the route planner
	 * treats it, see the table in the schedule documentation.
	 */
	enum stop_type_t {
		regular     = 0, ///< load, unload, transfer, ride through
		terminal    = 1, ///< everything off, then load; transfers allowed, nothing rides through
		all_off     = 2, ///< everything off, no loading; nothing rides through
		only_load   = 3, ///< no unloading; planner never routes cargo to here on this line
		only_unload = 4, ///< no loading; planner never routes cargo from here on this line
		hold        = 5, ///< stop to let passing trains overtake: no loading or unloading, planner ignores it, cargo rides through
		max_stop_type
	};

	/// more departure offsets per cycle besides departure_offset (fork)
	static const uint8 MAX_EXTRA_OFFSETS = 7;

	/// departure_window value: a slot stays open for half the gap to the next slot (fork)
	static const uint16 WINDOW_AUTO = 0xFFFF;

	schedule_entry_t() : minimum_loading(0), waiting_time_shift(0), waiting_time(0), departure_interval(0), departure_offset(0), extra_offset_count(0), departure_window(WINDOW_AUTO), stop_type(regular), couple_line_id(0), couple_max_wait(0), board_auto(0), change_point(0), passes(koord3d::invalid) { memset( extra_offsets, 0, sizeof(extra_offsets) ); }

	schedule_entry_t(koord3d const& pos, uint const minimum_loading, sint8 const waiting_time_shift, uint16 const waiting_time = 0, uint16 const departure_interval = 0, uint16 const departure_offset = 0, uint8 const stop_type = regular) :
		pos(pos),
		minimum_loading(minimum_loading),
		waiting_time_shift(waiting_time_shift),
		waiting_time(waiting_time),
		departure_interval(departure_interval),
		departure_offset(departure_offset),
		extra_offset_count(0),
		departure_window(WINDOW_AUTO),
		stop_type(stop_type < max_stop_type ? stop_type : (uint8)regular),
		couple_line_id(0),
		couple_max_wait(0),
		board_auto(0),
		change_point(0),
		passes(koord3d::invalid)
	{
		memset( extra_offsets, 0, sizeof(extra_offsets) );
	}

	/**
	 * target position
	 */
	koord3d pos;

	/**
	 * Wait for % load at this stops
	 * (ignored on waypoints)
	 */
	uint8 minimum_loading;

	/**
	 * maximum waiting time in 1/2^(16-n) parts of a month
	 * (only active if minimum_loading!=0)
	 */
	sint8 waiting_time_shift;

	/**
	 * maximum waiting time in calendar minutes (settings_t::minutes_per_month per month);
	 * takes precedence over waiting_time_shift when non-zero
	 * (only active if minimum_loading!=0)
	 */
	uint16 waiting_time;

	/// true if the convoy leaves after a maximum waiting time (either unit)
	bool has_waiting_time() const { return waiting_time > 0  ||  waiting_time_shift > 0; }

	/// maximum waiting time in ticks (0 if none)
	uint32 get_waiting_ticks() const;

	/**
	 * Timetable (fork, needs the world calendar and a line): convoys leave this stop only
	 * at fixed slots, every departure_interval calendar minutes counted from midnight
	 * plus departure_offset. 0 = no timetable. Applies on top of the loading rules.
	 */
	uint16 departure_interval;
	uint16 departure_offset;

	/**
	 * Further departures within one cycle (fork): a line that leaves every 60 minutes at
	 * :01, :11, :31 and :41 has interval 60, offset 1 and extras 11, 31, 41.
	 */
	uint16 extra_offsets[MAX_EXTRA_OFFSETS];
	uint8 extra_offset_count;

	bool has_timetable() const { return departure_interval > 0; }

	/**
	 * All departure offsets of one cycle, sorted, unique and below the interval; at least
	 * departure_offset. Returns their number (out must hold MAX_EXTRA_OFFSETS + 1).
	 */
	uint8 get_departure_offsets(uint16 *out) const;

	/// keeps only valid extra offsets: below the interval, not the main offset, unique, sorted
	void set_extra_offsets(const uint16 *offsets, uint8 count);

	/**
	 * How many calendar minutes after its slot a convoy may still leave in it (fork);
	 * WINDOW_AUTO = half the gap to the following slot. Never past the following slot.
	 */
	uint16 departure_window;

	bool has_departure_window() const { return departure_window != WINDOW_AUTO; }

	/// is a slot still open this many minutes after it, with the given gap to the following slot?
	bool is_slot_open(sint64 minutes_since_slot, sint64 gap) const {
		return has_departure_window() ? minutes_since_slot <= departure_window : minutes_since_slot * 2 <= gap;
	}

	/// the automatic window in minutes: half the shortest gap between two slots
	uint16 get_auto_departure_window() const;

	/// one of stop_type_t
	uint8 stop_type;

	/// the convoy loads cargo at this entry
	bool loads() const { return stop_type != all_off  &&  stop_type != only_unload  &&  stop_type != hold; }
	/// the convoy unloads cargo at this entry
	bool unloads() const { return stop_type != only_load  &&  stop_type != hold; }
	/// the convoy unloads everything, also cargo bound elsewhere
	bool unloads_all() const { return stop_type == terminal  ||  stop_type == all_off; }
	/// cargo aboard may stay aboard past this entry
	bool rides_through() const { return stop_type != terminal  &&  stop_type != all_off; }
	/// the planner may route cargo to this entry on this schedule
	bool plans_arrival() const { return stop_type != only_load  &&  stop_type != hold; }
	/// the planner may route cargo from this entry on this schedule
	bool plans_departure() const { return loads(); }

	static const char *get_stop_type_name(uint8 stop_type);

	/**
	 * Coupling (fork, rail): at this stop a train of this line joins a train of the line
	 * couple_line_id (the primary) and runs behind it while both schedules go on to the same
	 * stops; it uncouples at the first stop where their next stops differ. Whichever train
	 * comes first waits up to couple_max_wait calendar minutes after it would otherwise leave.
	 * 0 = no coupling here. Only the joining line carries the setting.
	 */
	uint16 couple_line_id;
	uint16 couple_max_wait;

	bool has_coupling() const { return couple_line_id != 0; }

	/**
	 * Departure board (fork): the line number and the destination that departure boards and destination
	 * signs show for departures from this stop on, until a later stop of the schedule sets its own. An
	 * empty text keeps what the stops before set; a bit in board_auto goes back to what the board works
	 * out by itself, a bit (1 << (BOARD_NONE_SHIFT + ...)) shows nothing (no line number). Saved (122.14,
	 * the none bits in the same byte).
	 */
	enum { BOARD_LINE = 0, BOARD_DESTINATION, MAX_BOARD_TEXTS, BOARD_NONE_SHIFT = 4 };
	plainstring board_text[MAX_BOARD_TEXTS];
	uint8 board_auto;   ///< bit (1 << BOARD_...), bit (1 << (BOARD_NONE_SHIFT + BOARD_...))

	bool has_board_text(uint8 what) const { return board_text[what].c_str()  &&  board_text[what].c_str()[0]; }
	bool is_board_auto(uint8 what) const { return (board_auto & (1 << what)) != 0; }
	bool is_board_none(uint8 what) const { return (board_auto & (1 << (BOARD_NONE_SHIFT + what))) != 0; }
	bool sets_board_text(uint8 what) const { return has_board_text( what )  ||  is_board_auto( what )  ||  is_board_none( what ); }

	/**
	 * Through trains (fork, 122.24): the route planner treats a change point as if the train ended
	 * here and began again (no connection across it), so passengers keep planning on the lines they
	 * change to; when the train loads, a waiting passenger whose next leg after the change goes to one
	 * of its later stops boards for that stop and stays aboard (haltestelle_t::fetch_goods).
	 */
	uint8 change_point;

	/**
	 * Through trains (fork, 122.24): after this entry the train passes this stop without stopping
	 * (it never drives there); the planner treats it as a change point at that stop. invalid: none.
	 */
	koord3d passes;

	bool is_change_point() const { return change_point != 0; }
	bool has_passes() const { return passes != koord3d::invalid; }
	/// nothing is planned across this entry: a change point, a passed stop after it, or no riding through
	bool cuts_planning() const { return change_point != 0  ||  passes != koord3d::invalid; }

	/// the same stop with the same settings, the board texts aside (they change no driving)
	bool same_except_board(const schedule_entry_t &b) const
	{
		return pos == b.pos  &&  minimum_loading == b.minimum_loading  &&  waiting_time_shift == b.waiting_time_shift  &&  waiting_time == b.waiting_time
			&&  departure_interval == b.departure_interval  &&  departure_offset == b.departure_offset  &&  stop_type == b.stop_type
			&&  extra_offset_count == b.extra_offset_count  &&  memcmp( extra_offsets, b.extra_offsets, extra_offset_count * sizeof(uint16) ) == 0
			&&  departure_window == b.departure_window
			&&  couple_line_id == b.couple_line_id  &&  couple_max_wait == b.couple_max_wait;
	}

	/// the same planning cuts (through trains: they change only how passengers plan and board, no driving)
	bool same_through(const schedule_entry_t &b) const
	{
		return change_point == b.change_point  &&  passes == b.passes;
	}

	bool same_board(const schedule_entry_t &b) const
	{
		if(  board_auto != b.board_auto  ) {
			return false;
		}
		for(  int i = 0;  i < MAX_BOARD_TEXTS;  i++  ) {
			const char *x = has_board_text( i ) ? board_text[i].c_str() : "";
			const char *y = b.has_board_text( i ) ? b.board_text[i].c_str() : "";
			if(  strcmp( x, y ) != 0  ) {
				return false;
			}
		}
		return true;
	}
};

inline bool operator ==(const schedule_entry_t &a, const schedule_entry_t &b)
{
	return a.same_except_board( b )  &&  a.same_board( b )  &&  a.same_through( b );
}


#endif
