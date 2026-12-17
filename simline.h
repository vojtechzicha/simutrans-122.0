/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef SIMLINE_H
#define SIMLINE_H


#include "simtypes.h"
#include "simcolor.h"
#include "convoihandle_t.h"
#include "linehandle_t.h"

#include "tpl/minivec_tpl.h"
#include "tpl/vector_tpl.h"
#include "dataobj/ribi.h"
#include "utils/plainstring.h"

#define MAX_MONTHS     12 // Max history

#define LINE_CAPACITY          0 // the amount of ware that could be transported, theoretically
#define LINE_TRANSPORTED_GOODS 1 // the amount of ware that has been transported
#define LINE_CONVOIS           2 // number of convois for this line
#define LINE_REVENUE           3 // the income this line generated
#define LINE_OPERATIONS        4 // the cost of operations this line generated
#define LINE_PROFIT            5 // total profit of line
#define LINE_DISTANCE          6 // distance covered by all convois
#define LINE_MAXSPEED          7 // maximum speed for bonus calculation of all convois
#define LINE_WAYTOLL           8 // way toll paid by vehicles of line
#define MAX_LINE_COST          9 // Total number of cost items

class karte_ptr_t;
class loadsave_t;
class player_t;
class schedule_t;
struct schedule_entry_t;

class simline_t {

public:
	enum linetype { line = 0, truckline = 1, trainline = 2, shipline = 3, airline = 4, monorailline=5, tramline=6, maglevline=7, narrowgaugeline=8, MAX_LINE_TYPE};

protected:
	schedule_t * schedule;
	player_t *player;
	linetype type;

	bool withdraw;

	// fork, rail: all convois of the line are marked as Hold (see convoi_t::is_hold_marked)
	bool hold_marker;

private:
	static karte_ptr_t welt;
	plainstring name;

	/**
	 * Handle for ourselves. Can be used like the 'this' pointer
	 * Initialized by constructors
	 */
	linehandle_t self;

	/**
	 * the current state saved as color
	 * Meanings are BLACK (ok), WHITE (no convois), YELLOW (no vehicle moved), RED (last month income minus), BLUE (at least one convoi vehicle is obsolete)
	 */
	PIXVAL state_color;

	/**
	 * a list of all convoys assigned to this line
	 */
	vector_tpl<convoihandle_t> line_managed_convoys;

	/**
	 * Timetable (fork): per schedule entry the calendar minute of the slot a convoy last
	 * left in, so every slot is used by one convoy only. A schedule edit keeps it for the entries
	 * that stayed with the same timetable (keep_slots_across_edit).
	 * -1: nobody left there since the timetable came into force. On a new line (fresh_slots, and
	 * edits before its first departure) -2 - the minute the line was made or the entry edited.
	 */
	vector_tpl<sint64> last_departure_slot;

	/**
	 * Coupling (fork): slots a primary train used when it left without the train of this line
	 * that should have joined it at schedule entry `entry`. The next train of this line reaching
	 * that entry alone inherits the oldest one and runs late with it. A schedule edit keeps them
	 * for the entries that stayed.
	 */
	struct missed_coupling_t {
		uint8 entry;
		sint64 slot;
	};
	vector_tpl<missed_coupling_t> missed_couplings;

	/// fork: carries last_departure_slot and missed_couplings over to the entries of an edited schedule
	void keep_slots_across_edit(const schedule_t *old_schedule, const schedule_t *new_schedule);

	/**
	 * Departure board (fork): running times learned for the stops without a timetable. Per schedule entry,
	 * how many calendar minutes after being ready to leave `anchor` (the last entry with a timetable before
	 * it) the trains of the line were ready to leave this one, averaged, in 16ths of a minute; samples 0 =
	 * not learned yet. Saved (122.13); a schedule edit clears it.
	 */
	struct run_time_t {
		uint8 anchor;
		uint8 samples;
		sint32 minutes16;
	};
	vector_tpl<run_time_t> run_times;

	/**
	 * fork, platforms: per schedule entry the way its vehicles were seen to come in (low nibble) and to leave
	 * (high nibble), one ribi direction each, 0 = not seen yet. It tells which stand of a stop a line uses and
	 * which way the arrow on a platform card points. Saved (122.18); a schedule edit keeps it for entries whose
	 * neighbours stayed.
	 */
	vector_tpl<uint8> entry_ways;

	/**
	 * a list of all catg_index, which can be transported by this line.
	 */
	minivec_tpl<uint8> goods_catg_index;

	/**
	 * struct holds new financial history for line
	 */
	sint64 financial_history[MAX_MONTHS][MAX_LINE_COST];

	/**
	 * creates empty schedule with type depending on line-type
	 */
	void create_schedule();

	void init_financial_history();

	void recalc_status();

public:
	simline_t(player_t *player, linetype type);
	simline_t(player_t *player, linetype type, loadsave_t *file);

	~simline_t();

	linehandle_t get_handle() const { return self; }

	/**
	 * add convoy to route
	 */
	void add_convoy(convoihandle_t cnv);

	/**
	 * remove convoy from route
	 */
	void remove_convoy(convoihandle_t cnv);

	/**
	 * get convoy
	 */
	convoihandle_t get_convoy(int i) const { return line_managed_convoys[i]; }

	/**
	 * return number of manages convoys in this line
	 */
	uint32 count_convoys() const { return line_managed_convoys.get_count(); }

	vector_tpl<convoihandle_t> const& get_convoys() const { return line_managed_convoys; }

	/**
	 * Timetable (fork): the slot that is open right now for this entry, if any.
	 * Slots start at departure_offset minutes after midnight, every departure_interval
	 * minutes, and stay open for the entry's departure window (default half the gap to the
	 * next slot). Returns false outside a slot.
	 */
	static bool get_open_departure_slot(const schedule_entry_t &entry, sint64 &slot);

	/// Timetable (fork): the first slot a convoy may use from now on (the open one, else the next to come), and the slot after a slot
	static sint64 get_first_departure_slot(const schedule_entry_t &entry, sint64 now);
	static sint64 get_next_departure_slot(const schedule_entry_t &entry, sint64 slot);

	/// Timetable (fork): the slot a train of the line last left in at that entry (-1: none; below -1: a new line, see fresh_slots)
	sint64 get_last_departure_slot(uint8 entry) const { return entry < last_departure_slot.get_count() ? last_departure_slot[entry] : -1; }

	/**
	 * Timetable (fork): may the convoy leave its current stop now? True when a slot is open
	 * that no other convoy of the line used at this entry, and no other ready convoy of the
	 * line arrived there earlier. Books the slot for the convoy when it returns true.
	 */
	bool take_departure_slot(convoihandle_t cnv);

	/// Timetable (fork): like take_departure_slot, but only tells the slot without booking it
	bool can_take_departure_slot(convoihandle_t cnv, sint64 &slot) const;

	/**
	 * fork, timetable: is this slot at entry idx one this convoy's trip may leave in, at minute `at`? Not one at or
	 * before the slot it left its last timetabled stop in, and at a Terminal stop of a line with hidden intervals
	 * not one it would leave late in without having brought that delay
	 */
	bool is_own_slot(convoihandle_t cnv, uint8 idx, sint64 slot, sint64 at) const;

	/**
	 * fork, timetable: whole intervals the trains of the line need beyond the shortest circuit of its timetabled
	 * stops ((convoys x interval - sum of the gaps between their offsets) / interval; one gap of 0 counts as a whole
	 * interval). 0 unless every timetabled stop has one offset and the same interval.
	 */
	sint32 get_hidden_intervals() const;

	/// Timetable (fork): true if a train of this line left from that entry in that slot already
	bool is_departure_slot_used(uint8 entry, sint64 slot) const { return entry < last_departure_slot.get_count()  &&  last_departure_slot[entry] == slot; }

	/// Timetable (fork): marks the slot as used at this schedule entry
	void book_departure_slot(uint8 entry, sint64 slot);

	/// Timetable (fork): a train that booked its slot at this entry still stands there: the slot that began last is its own too
	void book_slot_left_in(uint8 entry);

	/// Timetable (fork): cnv's way out runs over a train of this line loading at that entry (that one leaves first)
	bool is_way_out_over_waiting(const convoi_t *cnv, uint8 entry) const;

	/// Timetable (fork): a new line's schedule, filled in place: no slot that opened before now counts
	void fresh_slots();

	/**
	 * Timetable (fork): the last slot of the convoy's current entry has closed and no train of
	 * this line left in it, so a convoy waiting there now missed it and waits for the next one.
	 */
	bool is_last_slot_missed(convoihandle_t cnv) const;

	/**
	 * Timetable (fork), a train running late after a missed coupling: the slot it may leave in
	 * right away, the inherited one (if still unused) or else the oldest slot of this entry that
	 * no train of the line used yet, as long as that one is due already. False when the train
	 * is on time again (the slot lies ahead), it then waits for its slot like any other.
	 */
	bool get_late_departure_slot(convoihandle_t cnv, sint64 inherited, sint64 &slot) const;

	/// Departure board (fork): the last entry with a timetable before entry (255 = none in the schedule)
	uint8 get_timetable_anchor(uint8 entry) const;

	/// Departure board (fork): a train of the line was ready to leave entry this many minutes after it was ready to leave anchor
	void learn_run_time(uint8 anchor, uint8 entry, sint64 minutes);

	/// Departure board (fork): the running time learned from anchor to entry, false if none yet
	bool get_run_time(uint8 anchor, uint8 entry, sint64 &minutes) const;

	/// Departure board (fork): running times from anchor to the entries of the stretch after it, learned or
	/// estimated (run[k] for the k-th entry after the anchor; also the JSON export's run_time)
	void estimate_run_times(const schedule_t *schedule, uint8 anchor, uint8 stretch, sint64 *run) const;

	/// Coupling (fork): the primary left alone in this slot; the next train of this line at entry inherits it
	void add_missed_coupling(uint8 entry, sint64 slot);

	/// Coupling (fork): takes the oldest slot missed at this entry, if any
	bool take_missed_coupling(uint8 entry, sint64 &slot);

	/// Timetable (fork): convoys of the line loading at the same schedule entry that arrived before cnv, and those
	/// that got their slot there but still stand (leaving: how many of these)
	uint32 count_earlier_waiting(convoihandle_t cnv, uint32 *leaving = NULL) const;

	/**
	 * Timetable (fork): the calendar minute of the slot cnv is expected to leave in, after the
	 * convoys that arrived before it, searched from ready_at (now, or the latest moment the
	 * loading rules let it go). False without a timetable at the current entry.
	 */
	bool get_planned_departure(convoihandle_t cnv, sint64 ready_at, sint64 &slot) const;

	/**
	 * returns the state of the line
	 */
	PIXVAL get_state_color() const { return state_color; }

	/**
	 * return the schedule of the line
	 */
	schedule_t * get_schedule() const { return schedule; }

	void set_schedule(schedule_t* schedule);

	/**
	 * get name of line
	 */
	char const* get_name() const { return name; }
	void set_name(const char *str);

	/// fork, platforms: the way vehicles come to entry (arrival) and leave it (departure), 0 = not seen yet
	ribi_t::ribi get_entry_arrival(uint8 entry) const { return entry < entry_ways.get_count() ? entry_ways[entry] & 15 : 0; }
	/// fork, platforms: the map turned; the learned directions turn with it
	void rotate_entry_ways() {
		FOR( vector_tpl<uint8>, &w, entry_ways ) {
			w = ribi_t::rotate90( w & 15 ) | (ribi_t::rotate90( w >> 4 ) << 4);
		}
	}
	ribi_t::ribi get_entry_departure(uint8 entry) const { return entry < entry_ways.get_count() ? entry_ways[entry] >> 4 : 0; }

	/// fork, platforms: a vehicle of the line came in (arrival) or left (departure) at entry that way (0: not seen)
	void learn_entry_way(uint8 entry, ribi_t::ribi arrival, ribi_t::ribi departure);

	/*
	 * load or save the line
	 */
	void rdwr(loadsave_t * file);

	/**
	 * method to load/save linehandles
	 */
	static void rdwr_linehandle_t(loadsave_t *file, linehandle_t &line);

	/*
	 * register line with stop
	 */
	void register_stops(schedule_t * schedule);

	void finish_rd();

	/*
	 * unregister line from stop
	 */
	void unregister_stops(schedule_t * schedule);
	void unregister_stops();

	/*
	 * renew line registration for stops
	 */
	void renew_stops();

	// called after tiles are removed from stations to change the load of connected convois
	void check_freight();

	sint64* get_finance_history() { return *financial_history; }

	sint64 get_finance_history(int month, int cost_type) const { return financial_history[month][cost_type]; }
	sint64 get_stat_converted(int month, int cost_type) const;

	void book(sint64 amount, int cost_type) { financial_history[0][cost_type] += amount; }

	static uint8 convoi_to_line_catgory(uint8 convoi_cost_type);

	void new_month();

	linetype get_linetype() { return type; }

	static waytype_t linetype_to_waytype( const linetype lt );
	static linetype waytype_to_linetype( const waytype_t wt );
	static const char *get_linetype_name( const linetype lt );

	const minivec_tpl<uint8> &get_goods_catg_index() const { return goods_catg_index; }

	// recalculates the good transported by this line and (in case of changes) will start schedule recalculation
	void recalc_catg_index();

	void set_withdraw( bool yes_no );

	bool get_withdraw() const { return withdraw; }

	bool get_hold_marker() const { return hold_marker; }
	void set_hold_marker(bool on) { hold_marker = on; }

	player_t *get_owner() const {return player;}


};

#endif
