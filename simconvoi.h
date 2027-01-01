/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef SIMCONVOI_H
#define SIMCONVOI_H


#include "simtypes.h"
#include "simunits.h"
#include "simcolor.h"
#include "linehandle_t.h"

#include "ifc/sync_steppable.h"

#include "dataobj/route.h"
#include "vehicle/overtaker.h"
#include "tpl/array_tpl.h"
#include "tpl/minivec_tpl.h"
#include "tpl/vector_tpl.h"
#include "tpl/inthashtable_tpl.h"

#include "convoihandle_t.h"
#include "halthandle_t.h"

#define MAX_MONTHS               12 // Max history

class weg_t;
class grund_t;
class depot_t;
class karte_ptr_t;
class player_t;
class vehicle_t;
class vehicle_desc_t;
class schedule_t;
class cbuffer_t;
class ride_rules_t;
struct ride_cut_t;

/**
 * Base class for all vehicle consists. Convoys can be referenced by handles, see halthandle_t.
 */
class convoi_t : public sync_steppable, public overtaker_t
{
public:
	enum {
		CONVOI_CAPACITY = 0,       // the amount of ware that could be transported, theoretically
		CONVOI_TRANSPORTED_GOODS,  // the amount of ware that has been transported
		CONVOI_REVENUE,            // the income this CONVOI generated
		CONVOI_OPERATIONS,         // the cost of operations this CONVOI generated
		CONVOI_PROFIT,             // total profit of this convoi
		CONVOI_DISTANCE,           // total distance traveled this month
		CONVOI_MAXSPEED,           // average max. possible speed
		CONVOI_WAYTOLL,
		MAX_CONVOI_COST            // Total number of cost items
	};

	/** Constants */
	enum { default_vehicle_length=4};

	enum states {INITIAL,
		EDIT_SCHEDULE,
		ROUTING_1,
		DUMMY4,
		DUMMY5,
		NO_ROUTE,
		DRIVING,
		LOADING,
		WAITING_FOR_CLEARANCE,
		WAITING_FOR_CLEARANCE_ONE_MONTH,
		CAN_START,
		CAN_START_ONE_MONTH,
		SELF_DESTRUCT,
		WAITING_FOR_CLEARANCE_TWO_MONTHS,
		CAN_START_TWO_MONTHS,
		LEAVING_DEPOT,
		ENTERING_DEPOT,
		COUPLED,        ///< fork: joined to a primary train, which drives its vehicles (see coupled_convoi)
		UNCOUPLING,     ///< fork: just uncoupled, off the map until the primary has left the platform (older fork saves only)
		MAX_STATES
	};

private:
	/* The data is laid out such that the most important variables for sync_step and step are
	 * concentrated at the beginning of the structure.
	 * All computations are for 64bit builds.
	 *
	 * We start with a 24 bytes header from virtual tables and data of overtaker_t :(
	 */

	/**
	 * The convoi is not processed every sync step for various actions
	 * (like waiting before signals, loading etc.) Such action will only
	 * continue after a waiting time larger than wait_lock
	 */
	sint32 wait_lock;

	states state;
	// 32 bytes (state is int is 4 byte)

	/**
	* holds id of line with pending update
	* -1 if no pending update
	*/
	linehandle_t line_update_pending;

	uint16 recalc_data_front  : 1; ///< true, when front vehicle has to recalculate braking
	uint16 recalc_data        : 1; ///< true, when convoy has to recalculate weights and speed limits
	uint16 recalc_speed_limit : 1; ///< true, when convoy has to recalculate speed limits

	uint16 previous_delta_v   :12; /// 12 bit! // Stores the previous delta_v value; otherwise these digits are lost during calculation and vehicle do not accelerate
	// 36 bytes
	/**
	 * Overall performance with Gear.
	 * Used in movement calculations.
	 */
	sint32 sum_gear_and_power;

	// 40 bytes
	/**
	 * sum_weight: unloaded weight of all vehicles
	 * sum_gesamtweight: total weight of all vehicles
	 * Not stored, but calculated from individual weights
	 * when loading/driving.
	 */
	sint64 sum_gesamtweight;
	sint64 sum_friction_weight;
	// 56 bytes
	sint32 akt_speed_soll;    // target speed
	sint32 akt_speed;         // current speed
	// 64 bytes

	/**
	 * this give the index of the next signal or the end of the route
	 * convois will slow down before it, if this is not a waypoint or the cannot pass
	 * The slowdown is done by the vehicle routines
	 */
	uint16 next_stop_index;

	/// fork: the signal after the last autoblock is asked now, tiles ahead of the train (not saved, only set during
	/// the call): not waiting there, so no route search from it (rail_vehicle_t::ask_signal_after_autoblock)
	bool asks_ahead;

	sint32 speed_limit;
	// needed for speed control/calculation
	sint32 brake_speed_soll;    // brake target speed
	/**
	 * Lowest top speed of all vehicles. Doesn't get saved, but calculated
	 * from the vehicles data
	 */
	sint32 min_top_speed;

	sint32 sp_soll;           // steps to go
	sint32 max_record_speed; // current convois fastest speed ever

	// things for the world record
	koord record_pos;

	/* Number of steps the current convoi did already
	 * (only needed for leaving/entering depot)
	 */
	sint16 steps_driven;
	/**
	 * The vehicles of this convoi
	 *
	 */
	array_tpl<vehicle_t*> fahr;
	/**
	 * Number of vehicles in this convoi.
	 */
	// TODO number of vehicles is stored in array_tpl too!
	uint8 anz_vehikel;

	uint32 next_wolke; // time to next smoke

	/**
	 * Route of this convoi - a sequence of coordinates. Actually
	 * the path of the first vehicle
	 */
	route_t route;

	/**
	 * assigned line
	 */
	linehandle_t line;

	/**
	* All vehicle-schedule pointers point here
	*/
	schedule_t *schedule;

	koord3d schedule_target;

	/**
	* loading_level was minimum_loading before. Actual percentage loaded for loadable vehicles (station length!).
	* needed as int, since used by the gui
	*/
	sint32 loading_level;

	/**
	* At which loading level is the train allowed to start? 0 during driving.
	* needed as int, since used by the gui
	*/
	sint32 loading_limit;

	/*
	 * a list of all catg_index, which can be transported by this convoy.
	 */
	minivec_tpl<uint8> goods_catg_index;

	/**
	* Convoi owner
	*/
	player_t *owner;

	/**
	* Current map
	*/
	static karte_ptr_t welt;

	/**
	* the convoi is being withdrawn from service
	*/
	bool withdraw;

	/**
	* nothing will be loaded onto this convoi
	*/
	bool no_load;

	/**
	 * Fork, rail: marked as Hold, the convoi may stop at stations it passes to let a passing train
	 * go by (see rail_vehicle_t::is_choose_signal_clear); a line can set it for all its convois
	 */
	bool hold_marker;

	/**
	 * Fork, rail: on the way to a platform off the schedule to let a passing train go by; arriving
	 * there is no stop of the schedule, the convoi only waits and then goes on to its next stop
	 */
	bool hold_divert;

	/// test harness (offroute): drive_to() starts its route a tile ahead of the train until the guard catches it
	bool test_off_front = false;

	/// fork: drive_to() is searching again because the route it found did not start under the train
	bool route_off_retry = false;

	/**
	 * Fork, rail: waiting at a stop for this passing train to go by since passing_hold_since (ticks),
	 * see rail_vehicle_t::is_held_for_passing_train(); passing_hold_released: done waiting at this
	 * stop (time limit or a train stuck at the entry signal). Not saved.
	 */
	convoihandle_t passing_hold_for;
	uint32 passing_hold_since;
	bool passing_hold_released;

	/**
	 * Fork, rail: at the platform signal of a single-track station, waiting for this faster train that
	 * runs through the station to go first, since section_hold_since (ticks; kept while it waits at
	 * this signal); section_hold_released: done waiting here (time limit, or that train is stuck).
	 * See rail_vehicle_t::holds_for_overtaker(). Not saved.
	 */
	convoihandle_t section_hold_for;
	uint32 section_hold_since;
	bool section_hold_released;

	/**
	 * Fork, rail: the track claimed at the next station of a single-track section, see
	 * rail_vehicle_t::is_platform_signal_clear(). claim_path runs from the station boundary through
	 * the claimed track, to the stop (claim_stops) or to the platform signal at its far end; its tiles
	 * from claim_first on are reserved for this convoi. Empty: no claim. Saved (122.7).
	 */
	vector_tpl<koord3d> claim_path;
	uint16 claim_first;
	bool claim_stops;
	// the schedule stop whose way enters that station (the claim is out of date without it)
	koord3d claim_stop;

	// fork, rail: why the convoi waits at a platform signal, block post or station boundary
	// (reason, since and boundary saved 122.10: the yield at a block post depends on them)
	uint8 section_wait;
	halthandle_t section_wait_halt;
	// since this tick (0 = not waiting); warned once that the stations are locked
	uint32 section_wait_since;
	bool section_lock_warned;
	// SECTION_WAIT_LINE: the station boundary it waits to enter at the far end of the line, the one
	// it leaves through, and the tile of the line that is taken
	koord3d section_wait_boundary, section_wait_from, section_wait_tile;

	/**
	 * Fork, rail: the single-track section this convoi entered at a platform signal, from the
	 * station boundary it left through (section_from) to the one it enters next (section_to);
	 * both the same for a train that turns back on the line. Block posts stop it only while it is
	 * set. Cleared at that station boundary. Saved (122.10).
	 */
	koord3d section_from, section_to;

	/**
	 * Fork, coupling (rail). A primary train carries the vehicles of the train that joined it at
	 * the end of fahr, from index coupled_first on, and coupled_convoi is that train. The joined
	 * train is in state COUPLED: its fahr points to the same vehicles (they belong to the primary
	 * while coupled, see get_vehicle_owner) and its coupled_convoi is the primary.
	 * Where they part, both become trains of their own standing where they are (part_here).
	 * Only saves of older fork builds have a train in state UNCOUPLING: its vehicles are off the map
	 * until the primary (its coupled_convoi) has left uncouple_span (tiles, rear to front), then it
	 * appears there. The primary hands over the span tiles as its last vehicle leaves them (handover_to).
	 */
	convoihandle_t coupled_convoi;
	uint8 coupled_first;
	convoihandle_t handover_to;
	vector_tpl<koord3d> uncouple_span;

	/**
	 * Fork, coupling: waiting at a stop for the partner since this tick (0 = not waiting), and the
	 * timetable slot held meanwhile (-1 = none), so a late departure keeps it.
	 */
	uint32 couple_wait_since;
	sint64 couple_hold_slot;

	/**
	 * Fork: the stop this convoi just finished loading at and still stands at, the halts each part
	 * (0 own, 1 the joined train) takes passengers to from there, and how many vehicles stood at the
	 * platform. When it starts moving, it takes over those who boarded other trains there that leave
	 * later (take_boarded_passengers). Not saved.
	 */
	halthandle_t leaving_halt;
	uint16 leaving_loadable;
	vector_tpl<halthandle_t> leaving_halts[2];

	/**
	 * Fork: through trains and extra services, how passengers choose it at the stop it stands at and
	 * what they chose (NULL until needed). Not saved: made again when loading.
	 */
	ride_rules_t *ride_rules;

	/// fork: the ride rules for loading at halt for these destination halts and cuts, or NULL for an ordinary train
	ride_rules_t *prepare_ride_rules( halthandle_t halt, const vector_tpl<halthandle_t> &destination_halts, const vector_tpl<ride_cut_t> &cuts );
public:
	/// fork: the ride rules last made at halt (NULL: none, an ordinary train there)
	ride_rules_t *get_ride_rules_at( halthandle_t halt ) const;
private:

	/**
	 * Fork, rail: the platform signal at the end of the station track the train stands on is red, so it
	 * waits at its stop position (CAN_START) instead of creeping up to the signal, and goes on boarding
	 * for its next stops (load_while_held). Set by rail_vehicle_t::can_enter_tile; only meaningful in
	 * CAN_START*. Not saved: the first step after loading sets it again.
	 * platform_boarded: something boarded while held (whoever is left then missed a full train).
	 */
	bool platform_hold;
	bool platform_boarded;

	// fork, rail: when reroute_round_taken last searched a way round (ticks, 0 = not yet); not saved
	uint32 reroute_tried;

	// fork: at the real start after boarding while held, as at departure in hat_gehalten: a full
	// passenger train leaves those still waiting for its next stops behind (mark_missed_connection)
	void mark_missed_after_hold();

	/**
	 * Fork, coupling: running late after the primary left without us; late_slot is the slot
	 * inherited for the current stop (-1 = none), see simline_t::get_late_departure_slot.
	 */
	bool running_late;
	sint64 late_slot;

	/**
	 * Fork, timetable: calendar minutes after its slot the convoy left the last stop with a timetable
	 * (NO_DEPARTURE_DELAY = none yet). Stops without a timetable keep it, a new schedule or line
	 * clears it. Saved (122.11).
	 */
	sint32 departure_delay;

	/**
	 * Fork, departure board: the last schedule entry with a timetable this convoy left (255 = none), the slot
	 * it booked there and the calendar minute it was ready to leave in it. The line learns from it how long
	 * after that its trains leave the stops without a timetable (simline_t::learn_run_time); the board times
	 * those stops from it. Saved (122.13), cleared with the departure delay.
	 */
	uint8 anchor_entry;
	sint64 anchor_slot;
	sint64 anchor_ready;

	/**
	 * Fork, timetable: departure_delay was set when the convoy got ready to leave its stop (a slot
	 * booked, or loading done at a stop without a timetable); until it passes the first signal or
	 * station boundary after the stop (rail; other convoys: until they move), the ticks it stands still
	 * meanwhile (held at the platform, waiting for a passing train, red at the exit signal) are added
	 * to it. Not saved (a save writes the delay with them).
	 */
	bool departure_pending;
	uint32 departure_standing;

	/**
	 * Fork, timetable: the schedule entry whose slot it booked when it got ready to leave (255 = none), kept
	 * while departure_pending. While it stands, the next train of the line there books no slot, and a slot
	 * that begins meanwhile is used up by it (is_leaving_stop, book_slots_while_held). Not saved.
	 */
	uint8 departing_entry;

	/// fork, platforms: the schedule entry of the stop we stand at, to learn which way the line leaves it (255: none; not saved)
	uint8 platform_learn_entry;
	halthandle_t platform_learn_halt;  ///< its stop and line: a schedule edit or line change before we leave drops the lesson
	linehandle_t platform_learn_line;

	/// fork, platforms: we left the stop of platform_learn_entry; tells the line which way
	void learn_departure_way();

	/// Fork, coupling: UNCOUPLING since this tick; warned once that the platform stays taken. Not saved.
	uint32 uncouple_since;
	bool uncouple_warned;

	/**
	 * Fork, bus layover: a road convoy whose stop is a layover tile (building flag, see
	 * building_desc_t::get_layover_kind) holds one of its two bays there: APPROACHING from the
	 * departure at the previous stop, PARKED (off the lane, see road_vehicle_t::is_off_lane) from its
	 * arrival until it pulls out into the lane. QUEUED: no bay free in the whole stop, it waits in front
	 * of it (road_vehicle_t::can_enter_tile) until it is first in the queue and a bay is free. The
	 * owners of all bays are in layover_bays. Saved (122.12).
	 */
	enum { LAYOVER_NONE=0, LAYOVER_QUEUED, LAYOVER_APPROACHING, LAYOVER_PARKED };
	koord3d layover_pos;
	uint8 layover_bay;
	uint8 layover_phase;
	/// waits in front of the stop since (ticks, the queue order); 0 while still on its way there
	uint32 layover_since;
	/// fork, bus layover: warned once that it waits long for a bay (not saved)
	bool layover_warned;
	/// fork, stand bays: waits in its stand bay for a free waiting bay since (ticks; 0: not waiting), warned once,
	/// and layover_changes and the tick at its last search (not saved: after loading it searches again)
	uint32 stand_wait_since;
	bool stand_wait_warned;
	uint32 stand_checked_changes, stand_checked_tick;
	/// fork, bus layover: counts the changes of bay owners and of the queue, so a bus waiting in its stand searches
	/// again only after one
	static uint32 layover_changes;
	/// fork, bus layover: the tiles of the bay it holds, layover_pos first, then for a bus longer than a tile
	/// the tiles behind it (the same bay on each, a row of layover tiles, see get_bay_run). Not saved:
	/// restore_layover_bays rebuilds it from layover_pos, the direction and the bus's length.
	vector_tpl<koord3d> layover_tiles;

	struct layover_bays_t {
		convoihandle_t owner[2];
	};
	/// fork, bus layover: owners of the bays by tile (layover_key); rebuilt after loading
	static inthashtable_tpl<uint64, layover_bays_t> layover_bays;
	static uint64 layover_key(koord3d pos) { return ((uint64)(uint16)pos.z<<32) | ((uint32)(uint16)pos.x<<16) | (uint16)pos.y; }
	/// the place this convoy may take with its front at gr, arriving heading arrive_dir: the bay (-1: none),
	/// its tiles (gr's tile and, for a bus longer than a tile, the ones behind it) and how many long places
	/// (two tiles of one bay in a row, see get_long_places_lost) it costs; the bay costing the fewest first. A
	/// bus longer than a tile pulls up to the end of the row: no bay whose next tile of the row is free
	/// Only bays of that role (BAY_WAIT for a layover, BAY_STAND for a stand: then only the bay on our driving side).
	sint8 find_place(const grund_t *gr, ribi_t::ribi arrive_dir, vector_tpl<koord3d> &tiles, uint8 &loss, uint8 role = BAY_WAIT) const;
public:
	/// fork, stand bays: the role of the bay our schedule entry at pos needs there (BAY_STAND: the tile has a stand
	/// bay and the entry is no Hold; else BAY_WAIT)
	uint8 get_needed_bay_role(koord3d pos) const;
	/// fork, stand bays: the next schedule entry after the current one stops at a stand of the tile pos (a bus in
	/// a waiting bay there could not get across to it, so it waits elsewhere)
	bool next_stand_is_at(koord3d pos) const;
private:
	/// the tiles of a bay n tiles long with its front at pos, for a bus arriving heading dir: pos and the
	/// n-1 tiles behind it, all one-side or both-sides layover tiles of the owner's stops with the same layout
	/// on a straight road (the same bay lies on each); false if there is no such row
	static bool get_bay_run(koord3d pos, ribi_t::ribi dir, uint8 n, const player_t *owner, vector_tpl<koord3d> &tiles);
	/// the long places lost when a bay of these tiles (front first, heading dir) is taken: free bays of that
	/// row in pairs before and after, minus those left (0 at dead ends and single tiles)
	uint8 get_long_places_lost(const vector_tpl<koord3d> &tiles, uint8 bay, ribi_t::ribi dir) const;
	/// some layover tile of these (or of their stops) is the end of a row of bay tiles long enough for us, taken
	/// or not, that we can drive into along the row from start and go on from to the next stop
	bool has_bay_run_for_us(const vector_tpl<koord3d> &group, koord3d start) const;
	/// a convoy that holds the bay according to its own record, or unbound
	static convoihandle_t get_bay_owner(koord3d pos, uint8 bay);
	/// takes the bay on these tiles (front first; empty: pos only)
	void take_bay(koord3d pos, uint8 bay, uint8 phase, const vector_tpl<koord3d> &tiles);
	/// the waiting area: road tiles that are layover tiles of the owner's stops or next to one
	static bool is_in_layover_area(const grund_t *gr, const player_t *owner);
	/// the layover tiles of the waiting area of the one at start (one or several stops: rows of bays
	/// that do not touch are stops of their own), found over the road through the waiting area
	static void get_layover_group(koord3d start, const player_t *owner, vector_tpl<koord3d> &group);
	/// first among the convoys queued in front of that waiting area (by layover_since, then id)
	bool is_first_in_layover_queue(const vector_tpl<koord3d> &group) const;
	/// at the gate (layover_gate): a free bay of our tile, else of another tile of the area; true: taken
	bool take_bay_at_gate(const vector_tpl<koord3d> &group, const grund_t *next, uint32 next_index);
	/// a free waiting bay for the layover at target, seen from the next tile of the route (index next_index): the
	/// target's, else another tile's of the area or of the same stops (the way changes after the next tile, or after
	/// the last waypoint on the way). With book it is taken and the route changed. True: there is one
	bool find_bay_on_way(koord3d target, const vector_tpl<koord3d> &group, const grund_t *next, uint32 next_index, bool book);
	/// a bus leaving a stand bay: the waiting-bay layover its route ends at (false: none, it leaves as from any stop)
	bool get_layover_after_stand(koord3d &target) const;
	/// at the gate with every bay of the area booked: the bay of a bus whose way to it runs over our
	/// tiles (it could never get there first), which queues instead; true: taken
	bool take_bay_from_behind(const vector_tpl<koord3d> &group, const grund_t *next, uint32 next_index);
	/// a layover tile of the group, or of a stop of the group (another waiting area, if no bus waits
	/// there longer than we do), other than not_here with a bay for us costing at most max_loss long places
	/// (fewest first) and the shortest way there from start, at most max_count tiles (and on to the next stop
	/// of the schedule); its bay, tiles and cost; false if none
	/// (behind: the tile the bus comes to start from, not to turn back onto; invalid: the tile it stands on)
	bool find_other_layover(const vector_tpl<koord3d> &group, koord3d start, koord3d not_here, uint8 max_loss, uint32 max_count,
		koord3d &pos, route_t &way, sint8 &bay, vector_tpl<koord3d> &tiles, uint8 &loss, koord3d behind = koord3d::invalid);
	/// the route index from which the way to the layover may be replaced by one to another tile: from, or the
	/// last waypoint still ahead on the route if it lies beyond (the bus follows its waypoints first)
	uint32 get_layover_splice(uint32 from) const;
	/// the schedule entry after the stop the route ends at (over the waypoints on the way), invalid if none
	koord3d get_stop_after_route() const;
	/// gr is a tile of that waiting area or a road tile next to one of them
	static bool is_at_layover_group(const grund_t *gr, const vector_tpl<koord3d> &group);

	/**
	* the convoi caches its freight info; it is only recalculation after loading or resorting
	*/
	bool freight_info_resort;

	// true, if at least one vehicle of a convoi is obsolete
	bool has_obsolete;

	// true, if all engines require catenary (fork: an electric engine together with another engine does not)
	bool is_electric;

	/**
	 * Fork, mixed traction: the convoy has electric engines and other engines (diesel, steam, ...).
	 * The electric ones pull only under wires, the others off wires, and under wires only when that
	 * gives a higher loaded top speed (traction_both_under_wire, chosen at departure).
	 * An idle engine adds neither power, running cost nor its top speed limit. Not saved.
	 */
	bool traction_mixed;
	bool traction_off_wire;        ///< at least one electric engine is on a tile without catenary
	bool traction_both_under_wire; ///< under wires the other engines pull too
	sint32 traction_top_speed_under_wire; ///< top speed limit of the engines that pull under wires
	sint32 traction_top_speed_off_wire;   ///< top speed limit of the engines that pull off wires
	sint32 traction_power_speed_under_wire; ///< speed reachable under wires with the load at departure
	sint32 traction_power_speed_off_wire;   ///< speed reachable off wires with the load at departure

	/**
	* the convoi caches its freight info; it is only recalculation after loading or resorting
	*/
	uint8 freight_info_order;

	/*
	 * caches the running costs (fork: only of the vehicles that are not idle engines)
	 */
	sint32 sum_running_costs;
	sint32 sum_fixed_costs;

	/**
	* Overall performance.
	* Not used in movement code.
	*/
	uint32 sum_power;

	/// sum_weight: unloaded weight of all vehicles
	sint64 sum_weight;

	/**
	 * this give the index until which the route has been reserved. It is used for
	 * restoring reservations after loading a game.
	 */
	uint16 next_reservation_index;

	/**
	 * Time when convoi arrived at the current stop
	 * Used to calculate when it should depart due to the 'month wait time'
	 */
	uint32 arrived_time;

	/**
	* accumulated profit over a year
	*/
	sint64 jahresgewinn;

	/* the odometer */
	sint64 total_distance_traveled;

	uint32 distance_since_last_stop; // number of tiles entered since last stop
	uint32 sum_speed_limit; // sum of the speed limits encountered since the last stop

	sint32 speedbonus_kmh; // speed used for speedbonus calculation in km/h
	sint32 maxspeed_average_count; // just a simple count to average for statistics


	ribi_t::ribi alte_richtung;

	/**
	 * struct holds new financial history for convoi
	 */
	sint64 financial_history[MAX_MONTHS][MAX_CONVOI_COST];


	/**
	 * the koordinate of the home depot of this convoi
	 * the last depot visited is considered being the home depot
	 */
	koord3d home_depot;

	/**
	 * Name of the convoi.
	 * @see set_name
	 * Fork: name_and_id is the internal name with "(id) " in front only while another convoi of
	 * the same owner has the same internal name (refresh_name_ids).
	 */
	uint8 name_offset;
	char name_and_id[128+16];

	/// fork: shows or hides the "(id) " in front of the name and tells the windows
	void show_name_id( bool show );
	void notify_name_changed();

	/**
	* Initialize all variables with default values.
	* Each constructor must call this method first!
	*/
	void init(player_t *player);

	/**
	* Calculate route from Start to Target Coordinate
	*/
	bool drive_to();

	/**
	* Setup vehicles for moving in same direction than before
	* if the direction is the same as before
	*/
	bool can_go_alte_richtung();

	/// fork: the route does not start on the front vehicle's tile
	bool route_off_front() const;

	/// fork: log (route-fixes.txt in the user dir) and post a message that the route did not start under
	/// the train; by is the step of drive_to() that left it so, msg the message text with two %s (name, by)
	void note_route_off(const char *by, const char *msg);

	/**
	 * remove all track reservations (trains only)
	 */
	void unreserve_route();

	// reserve route until next_reservation_index
	void reserve_route();

	/**
	* Mark first and last vehicle.
	*/
	void set_erstes_letztes();

	// returns the index of the vehikel at position length (16=1 tile)
	int get_vehicle_at_length(uint16);

	/**
	* calculate income for last hop
	* only used for entering depot or recalculating routes when a schedule window is opened
	*/
	void calc_gewinn();

	/**
	* Recalculates loading level and limit.
	* While driving loading_limit will be set to 0.
	*/
	void calc_loading();

	/* Calculates (and sets) akt_speed
	 * needed for driving, entering and leaving a depot)
	 */
	void calc_acceleration(uint32 delta_t);

	/**
	* initialize the financial history
	*/
	void init_financial_history();

	/**
	* unset line -> remove cnv from line
	*/
	void unset_line();

	// matches two halts; if the pos is not identical, maybe the halt still is
	bool matches_halt( const koord3d pos1, const koord3d pos2 );

	/// fork: helpers to find a convoy's place in its line's changed schedule (check_pending_updates)
	bool is_stop_entry(const schedule_t *sched, uint8 idx) const;
	uint8 get_following_stops(const schedule_t *sched, uint8 idx, koord3d *stops, uint8 max) const;
	koord3d get_previous_stop(const schedule_t *sched, uint8 idx) const;
	enum { MATCH_IN_PLACE, MATCH_AFTER_REMOVED, MATCH_ANY };
	int find_matching_entry(const schedule_t *sched, koord3d target, koord3d old_prev, const koord3d *old_next, uint8 old_n, int old_idx, uint8 mode);

	/**
	 * Register the convoy with the stops in the schedule
	 */
	void register_stops();

	/**
	 * Unregister the convoy from the stops in the schedule
	 */
	void unregister_stops();

	uint32 move_to(uint16 start_index);

	/**
	 * Puts the whole train on the start of its route and drives it on until it is completely on
	 * the track (the vehicles are placed without hopping). Returns true if the route was too
	 * short for that, i.e. the train is at its destination already.
	 * fork: front_to_end drives the front to the end of the route instead, the rest closely behind it
	 */
	bool lay_out_on_route(bool front_to_end = false);

	/// fork, coupling: the tiles under the vehicles, rear to front
	void get_train_tiles(vector_tpl<koord3d> &tiles) const;

	/// fork: the tiles between two neighbouring vehicles, rear to front (a vehicle longer than a tile reaches over a
	/// whole one); false if there is no way between them
	static bool get_tiles_between(const vehicle_t *rear, const vehicle_t *front, vector_tpl<koord3d> &between);

	/// fork: reserves every tile the train covers (rail only), also those no vehicle has its front on
	void reserve_train_tiles();

	/// fork, coupling: joins the train C to the primary P standing at the same stop
	static bool couple(convoihandle_t P, convoihandle_t C);

	/// fork, coupling: a way from this tile to the next entry of the schedule?
	bool can_leave_from(koord3d start) const;

	/**
	 * Fork, coupling: a row of `needed` free tiles of the stop for P and C together, rear to front: where P stands,
	 * on C's platform or on another track. For partners not next to each other when the way behind P is no use.
	 */
	static bool find_couple_place(const convoi_t *P, const convoi_t *C, uint32 needed, vector_tpl<koord3d> &chain);

	/// fork, coupling: at a stop where the schedules part, the two trains become two trains standing where they are
	void part_here(halthandle_t halt);

	/// fork, coupling: before leaving, a train whose way out runs through the train it just parted from (or
	/// one it couples with) standing at the same platform changes places with it; true if it did
	bool pass_standing_partner();

	/// fork, coupling: while UNCOUPLING (saves of older fork builds), takes the span tiles over and appears when all are ours
	void step_uncoupling();

	/// fork, coupling: the joined train takes its vehicles back where they stand (primary removed)
	void release_coupled_in_place();

	/// fork, coupling: a primary gives the joined train its vehicles back (they stay where they are)
	void detach_coupled_vehicles();

	/// fork, coupling: the joined train's schedule follows the primary to this stop; false if it does not stop here
	bool follow_to_stop(halthandle_t halt);

	/// fork, coupling: after a schedule change of either train, points the joined train's schedule at the stop the primary is at or goes to
	void resync_coupled_schedule();

public:
	/**
	* Convoi haelt an Haltestelle und setzt quote fuer Fracht
	*/
	void hat_gehalten(halthandle_t halt);

	const route_t* get_route() const { return &route; }

	/// test harness: drive_to() leaves its route not starting under the front vehicle until the guard catches it, as in the owner's
	/// game on 4 Dec 2026 (the guard in can_go_alte_richtung() must set the train on it anew)
	void test_route_off_front() { test_off_front = true; }
	route_t* access_route() { return &route; }

	const koord3d get_schedule_target() const { return schedule_target; }
	void set_schedule_target( koord3d t ) { schedule_target = t; }

	/**
	* get line
	*/
	linehandle_t get_line() const {return line;}

	/// tick of the arrival at the current stop (valid while loading)
	uint32 get_arrived_time() const { return arrived_time; }

	/// fork: true if this convoy arrived before other; the same tick goes by convoy number, so two
	/// convoys never both come first (saves before the fix load all waiting convoys with one tick)
	bool arrived_before(const convoi_t *other) const;

	/**
	 * Fork: this convoi starts from leaving_halt. Passengers and mail who boarded another train of the
	 * same owner loading there change to us if we take them to their next stop no later than that
	 * train would (departure, top speed and intermediate stops; see estimate_arrival).
	 */
	void take_boarded_passengers();

	/**
	 * Fork, rail: held at the platform by its exit platform signal (see platform_hold): passengers and
	 * cargo for the next stops keep boarding the vehicles at the platform, seats first, then standing
	 * places if the schedule allows, never overcrowded places.
	 */
	void load_while_held();

	// fork, rail: waiting at the stop position until the platform signal ahead is green
	bool is_platform_held() const { return platform_hold  &&  (state==CAN_START  ||  state==CAN_START_ONE_MONTH  ||  state==CAN_START_TWO_MONTHS); }
	void set_platform_hold(bool on) { platform_hold = on; }

	/**
	 * Fork, rail: a train standing at its stop that cannot start because its route runs over another
	 * track of that stop held by another train takes a way round it from there (reversing if it leads
	 * the other way), when there is one not much longer. The route search ignores other trains, so a
	 * train may plan to leave through the throat behind it and come back in over the next platform,
	 * and would then wait for that platform for good while the way out ahead is free. Tried every two
	 * calendar minutes; true when it took a new route.
	 */
	bool reroute_round_taken();

	/**
	 * Fork, rail (not trams): a new route from a stop that leaves the station through its throat and comes
	 * straight back into another platform of it the other way (the route search sees no difference
	 * between that and turning round at the platform, and takes it when the way out ahead is a little
	 * slower) is replaced by the way that keeps off the other platforms of the stop, when there is one
	 * not much longer. Called in drive_to before the train sets off.
	 */
	void avoid_throat_turn();
	// fork: the stop it finished loading at and still stands at (see leaving_halt)
	halthandle_t get_leaving_halt() const { return leaving_halt; }
	// fork, rail: may wait at the platform for its exit signal (not leaving a depot, not handing the
	// platform over to the train just uncoupled from it)
	bool may_hold_at_platform() const { return steps_driven<0  &&  !handover_to.is_bound(); }
	// fork: goes on boarding at leaving_halt while held there
	bool boards_while_held() const { return leaving_halt.is_bound()  &&  (!leaving_halts[0].empty()  ||  (is_coupled_primary()  &&  !leaving_halts[1].empty())); }

	/**
	 * loading rules satisfied: the minimum load is reached, the maximum waiting time is over,
	 * or the convoy must not load at all. Without a timetable this is the departure condition.
	 */
	bool is_ready_to_depart() const;

	/**
	 * Fork: the calendar minute this convoy is expected to leave its current stop, while loading.
	 * With a timetable it is the planned slot; otherwise the end of the maximum waiting time.
	 * latest is set when the convoy is still waiting for its minimum load, so it may leave earlier.
	 * False when nothing is known (no calendar, ready without a timetable, no maximum wait).
	 */
	bool get_planned_departure(sint64 &minutes, bool &latest) const;

	/**
	 * Fork: appends "Departure: HH:MM (in N min), K ahead" from get_planned_departure; false if unknown.
	 * For the convoy window and the label over the train.
	 */
	bool append_departure_text(cbuffer_t &buf) const;

	/**
	 * Fork: appends why a convoy standing at a signal or stop does not go on: a passing train it
	 * waits for, or the single-track section rules; false if neither. For the window and the label.
	 */
	bool append_wait_reason(cbuffer_t &buf) const;

	/* true, if electrification needed for this convoi */
	bool needs_electrification() const { return is_electric; }

	/// fork: true, if the convoy has electric and other engines (mixed traction)
	bool has_mixed_traction() const { return traction_mixed; }

	/// fork: true, if electric engines of this convoy are pulling now (for the electricity toll)
	bool draws_electricity() const { return is_electric  ||  (traction_mixed  &&  !traction_off_wire); }

	/// fork, mixed traction: true, if the other engines pull under wires as well
	bool get_traction_both_under_wire() const { return traction_both_under_wire; }

	/// fork, mixed traction: true, if an electric engine is off wires, so only the other engines pull
	bool is_traction_off_wire() const { return traction_off_wire; }

	/**
	 * fork: top speed limit of the engines that pull on a tile with (@p electrified) or without
	 * catenary; for route checks like minimum speed signs. min_top_speed for other convoys.
	 */
	sint32 get_traction_top_speed(bool electrified) const
	{
		return traction_mixed ? (electrified ? traction_top_speed_under_wire : traction_top_speed_off_wire) : min_top_speed;
	}

	/// fork: power (kW, without gear) of the engines that pull now
	uint32 get_active_power() const;

	/**
	 * Fork: recalculates which engines pull (power, running costs, top speed) from the tiles of the
	 * electric engines. With @p choose also decides whether the other engines pull under wires,
	 * from the current weight. Called when the convoy changes, departs, and when an electric engine
	 * of a mixed traction convoy enters or leaves catenary.
	 */
	void recalc_traction(bool choose);

	/**
	 * Fork: the power (times gear) and the top speed of the engines that pull in a mode, plus the
	 * unpowered vehicles. For a convoy without mixed traction everything counts in every mode.
	 */
	void calc_traction_sums(bool off_wire, bool both_under_wire, sint32 &gear_and_power, sint32 &top_speed, sint32 &running_costs) const;

	/**
	 * Fork: top speed at @p total_weight under wires (the better choice of engines) or off wires.
	 * Same as calc_max_speed() with all engines for a convoy without mixed traction.
	 */
	sint32 calc_traction_max_speed(uint64 total_weight, bool off_wire) const;

	/// fork: plays the sound of the first engine that pulls (stock: of the front vehicle)
	void play_start_sound() const;

	/**
	* set line
	*/
	void set_line(linehandle_t );

	// updates a line schedule and tries to find the best next station to go
	void check_pending_updates();

	// true if this is a waypoint
	bool is_waypoint( koord3d ) const;

	/* changes the state of a convoi via tool_t; mandatory for networkmode!
	 * for list of commands and parameter see tool_t::tool_change_convoi_t
	 */
	void call_convoi_tool( const char function, const char *extra ) const;

	/**
	 * set state: only use by tool_t::tool_change_convoi_t
	 */
	void set_state( uint16 new_state ) { assert(new_state<MAX_STATES); state = (states)new_state; }

	/**
	* get state
	*/
	int get_state() const { return state; }

	/**
	* true if in waiting state (maybe also due to starting)
	*/
	bool is_waiting() { return !asks_ahead  &&  (state>=WAITING_FOR_CLEARANCE  &&  state<=CAN_START_TWO_MONTHS)  &&  state!=SELF_DESTRUCT; }

	/**
	* reset state to no error message
	*/
	void reset_waiting() { state=WAITING_FOR_CLEARANCE; }

	/**
	* The handle for ourselves. In Anlehnung an 'this' aber mit
	* allen checks beim Zugriff.
	*/
	convoihandle_t self;

	/**
	 * The profit in this year
	 */
	const sint64 & get_jahresgewinn() const {return jahresgewinn;}

	const sint64 & get_total_distance_traveled() const { return total_distance_traveled; }

	/**
	 * @return the total monthly fix cost for all vehicles in convoi
	 */
	sint64 get_fixed_cost() const { return -sum_fixed_costs; }

	/**
	 * returns the total running cost for all vehicles in convoi
	 */
	sint32 get_running_cost() const { return -sum_running_costs; }

	/**
	 * returns the total new purchase cost for all vehicles in convoy
	 */
	sint64 get_purchase_cost() const;

	/**
	* Constructor for loading from file,
	*/
	convoi_t(loadsave_t *file);

	convoi_t(player_t* player);

	virtual ~convoi_t();

	/**
	* Load or save this convoi data
	*/
	void rdwr(loadsave_t *file);

	/**
	 * method to load/save convoihandle_t
	 */
	static void rdwr_convoihandle_t(loadsave_t *file, convoihandle_t &cnv);

	void finish_rd();

	void rotate90( const sint16 y_size );

	/**
	* Called if a vehicle enters a depot
	*/
	void betrete_depot(depot_t *dep);

	/**
	* Return the internal name of the convois
	* @return Name of the convois
	*/
	const char *get_internal_name() const {return name_and_id+name_offset;}

	/**
	* Allows editing ...
	* @return Name of the Convois
	*/
	char *access_internal_name() {return name_and_id+name_offset;}

	/**
	* Return the name of the convois
	* @return Name of the convois
	*/
	const char *get_name() const {return name_and_id;}

	/**
	* Sets the name. Copies name into this->name and translates it.
	* Fork: translate=false (renaming) takes the name as it is, without an "(id) " of this convoi in
	* front. The id is shown only while the name is not unique among the owner's convois.
	*/
	void set_name(const char *name, bool translate = true);

	/// fork: shows the id in front of the names of the owner's convois named internal_name if more than one has it
	static void refresh_name_ids( const player_t *owner, const char *internal_name );

	/// fork: the same for all convois after loading
	static void refresh_all_name_ids();

	/**
	 * Fork: deadlock warning. Every few minutes, each rail or tram convoy waiting at a signal or
	 * stop for a reservation points at the convoy holding the first tile ahead it has not reserved
	 * (waiting for a single-track line: the tile that keeps it off; for a track at a station: the
	 * trains on its tracks, all of which must be stuck too), each waiting road convoy and standing
	 * city car at the vehicle that stopped it last (overtaker_t::get_blocked_by); a circle of them
	 * in which nobody moved for half an hour (1/16 month without the calendar) posts a warning,
	 * and again every hour (1/8 month) while it stays. Called from karte_t::step;
	 * reset_deadlock_check after loading.
	 */
	static void check_deadlocks();
	static void reset_deadlock_check();

	/// fork, bus layover: the layover kind of a stop tile (building_desc_t::get_layover_kind), 0 = none
	static uint8 get_layover_kind(const grund_t *gr);
	/// fork, stand bays: what a bay of a layover tile is for. Plain layover tiles have waiting bays only; a stand
	/// bay is a bus stand where buses load (building_desc_t::get_standbay); a one-side stand tile leaves its inner
	/// bay unused
	enum { BAY_NONE=0, BAY_WAIT, BAY_STAND };
	static uint8 get_bay_role(const grund_t *gr, uint8 bay);
	/// fork, stand bays: the layover kind of a tile with a waiting bay (the waiting area, Hold entries), 0 = none
	static uint8 get_waiting_kind(const grund_t *gr);
	/// fork, stand bays: the tile has a stand bay
	static bool has_stand_bay(const grund_t *gr);
	/// fork, stand bays: the stand bay for a bus heading dir on that tile (the one on its driving side), -1 none
	static sint8 get_stand_bay(const grund_t *gr, ribi_t::ribi dir);
	/// fork, bus layover: bay offsets (1/1000 tile, map frame) of a layover tile; false if none
	static bool get_bay_offset(const grund_t *gr, uint8 bay, sint16 &dx, sint16 &dy);
	/// fork, bus layover: the bays of all convoys after loading
	static void restore_layover_bays();
	/// fork, bus layover: the stop building of that tile is replaced: whoever holds a bay there gives it up
	static void release_bays_at(koord3d pos);
	/// fork, bus layover: a bus stands in a bay of that tile (its stop building must not be removed or replaced)
	static bool is_bay_occupied(koord3d pos);

	/**
	 * Return the position of the convois.
	 * @return Position of the convois
	 */
	koord3d get_pos() const;

	/**
	 * @return current speed, this might be different from topspeed
	 *         actual currently set speed.
	 */
	const sint32& get_akt_speed() const { return akt_speed; }

	/**
	 * @return total power of this convoi
	 */
	const uint32 & get_sum_power() const {return sum_power;}
	const sint32 & get_min_top_speed() const {return min_top_speed;}
	const sint32 & get_speed_limit() const {return speed_limit;}

	void set_speed_limit(sint32 s) { speed_limit = s;}

	/// @returns weight of the convoy's vehicles (excluding freight)
	const sint64 & get_sum_weight() const {return sum_weight;}

	/// @returns weight of convoy including freight
	const sint64 & get_sum_gesamtweight() const {return sum_gesamtweight;}

	/// changes sum_friction_weight, called when vehicle changed tile and friction changes as well.
	void update_friction_weight(sint64 delta_friction_weight) { sum_friction_weight += delta_friction_weight; }

	/// @returns theoretical max speed of a convoy with given @p total_power and @p total_weight
	static sint32 calc_max_speed(uint64 total_power, uint64 total_weight, sint32 speed_limit);

	uint32 get_length() const;

	/**
	 * @return length of convoi in the correct units for movement
	 */
	uint32 get_length_in_steps() const { return get_length() * VEHICLE_STEPS_PER_CARUNIT; }

	/**
	 * Add the costs for travelling one tile
	 */
	void add_running_cost( const weg_t *weg );

	/// fork, coupling: add_running_cost for our own vehicles (sum_running_costs)
	void add_running_cost_own( const weg_t *weg );

	/**
	 * moving the vehicles of a convoi and acceleration/deceleration
	 * all other stuff => convoi_t::step()
	 */
	sync_result sync_step(uint32 delta_t) OVERRIDE;

	/**
	 * All things like route search or loading, that may take a little
	 */
	void step();

	/**
	* sets a new convoi in route
	*/
	void start();

	void ziel_erreicht(); ///< Called, when the first vehicle reaches the target

	/**
	* When a vehicle has detected a problem
	* force calculate a new route
	*/
	void suche_neue_route();

	/**
	* Wait until vehicle 0 reports free route
	* will be called during a hop_check, if the road/track is blocked
	*/
	void warten_bis_weg_frei(sint32 restart_speed);

	/**
	* @return Vehicle count
	*/
	uint8 get_vehicle_count() const { return anz_vehikel; }

	/**
	 * @return Vehicle at position i
	 */
	vehicle_t* get_vehikel(uint16 i) const { return fahr[i]; }

	vehicle_t* front() const { return fahr[0]; }

	vehicle_t* back() const { return fahr[anz_vehikel - 1]; }

	/**
	* Adds a vehicle at the start or end of the convoi.
	*/
	bool add_vehikel(vehicle_t *v, bool infront = false);

	/**
	* Removes vehicles at position i
	*/
	vehicle_t * remove_vehikel_bei(unsigned short i);

	const minivec_tpl<uint8> &get_goods_catg_index() const { return goods_catg_index; }

	// recalculates the good transported by this convoy and (in case of changes) will start schedule recalculation
	void recalc_catg_index();

	/**
	* Sets a schedule
	*/
	bool set_schedule(schedule_t *f);

	schedule_t* get_schedule() const { return schedule; }

	/**
	* Creates a new schedule if there isn't one already.
	*/
	schedule_t * create_schedule();

	// remove wrong freight when schedule changes etc.
	void check_freight();

	/**
	* @return Owner of this convoi
	*/
	player_t * get_owner() const { return owner; }

	/**
	* Opens an information window
	* @see simwin
	*/
	void open_info_window();

	/**
	* @return a description string for the object, der z.B. in einem
	* Beobachtungsfenster angezeigt wird.
	* @see simwin
	*/
	void info(cbuffer_t & buf) const;

	/**
	* @param buf the buffer to fill
	* @return Freight description text (buf)
	*/
	void get_freight_info(cbuffer_t & buf);

	/// fork: builds the freight list into buf now, without the cache of get_freight_info()
	void build_freight_info(cbuffer_t & buf, uint8 sort_order) const;
	void set_sortby(uint8 order);
	uint8 get_sortby() const { return freight_info_order; }

	/**
	* Opens the schedule window
	* @see simwin
	*/
	void open_schedule_window( bool show );

	/**
	* pruefe ob Beschraenkungen fuer alle Fahrzeuge erfuellt sind
	*/
	bool pruefe_alle();

	/**
	* Control loading and unloading
	*/
	void laden();

	/**
	* Setup vehicles before starting to move
	*/
	void vorfahren();

	/**
	* Calculate the total value of the convoi as the sum of all vehicle values.
	*/
	sint64 calc_restwert() const;

	/**
	* Check if this convoi has entered a depot.
	*/
	bool in_depot() const { return state == INITIAL; }

	/**
	* loading_level was minimum_loading before. Actual percentage loaded of loadable
	* vehicles.
	*/
	const sint32 &get_loading_level() const { return loading_level; }

	/**
	* At which loading level is the train allowed to start? 0 during driving.
	*/
	const sint32 &get_loading_limit() const { return loading_limit; }

	/**
	* Schedule convois for self destruction. Will be executed
	* upon next sync step
	*/
	void self_destruct();

	/**
	* Helper method to remove convois from the map that cannot
	* removed normally (i.e. by sending to a depot) anymore.
	* This is a workaround for bugs in the game.
	*/
	void destroy();

	/**
	* Debug info to stderr
	*/
	void dump() const;

	/**
	* book a certain amount into the convois financial history
	* is called from vehicle during un/load
	*/
	void book(sint64 amount, int cost_type);

	/**
	* return a pointer to the financial history
	*/
	sint64* get_finance_history() { return *financial_history; }

	/**
	* return a specified element from the financial history
	*/
	sint64 get_finance_history(int month, int cost_type) const { return financial_history[month][cost_type]; }
	sint64 get_stat_converted(int month, int cost_type) const;

	/**
	* only purpose currently is to roll financial history
	*/
	void new_month();

	/**
	 * Method for yearly action
	 */
	void new_year();

	void set_update_line(linehandle_t l) { line_update_pending = l; }

	void set_home_depot(koord3d hd) { home_depot = hd; }

	koord3d get_home_depot() { return home_depot; }

	/**
	 * Sends convoi to nearest depot.
	 * Has to be called synchronously on all clients in networkmode!
	 * @returns success message
	 */
	const char* send_to_depot(bool local);

	/**
	 * this give the index of the next signal or the end of the route
	 * convois will slow down before it, if this is not a waypoint or the cannot pass
	 * The slowdown is done by the vehicle routines
	 */
	uint16 get_next_stop_index() const {return next_stop_index;}

	void set_asks_ahead(bool yesno) { asks_ahead = yesno; }
	void set_next_stop_index(uint16 n);

	/* including this route_index, the route was reserved the last time
	 * currently only used for tracks
	 */
	uint16 get_next_reservation_index() const {return next_reservation_index;}
	void set_next_reservation_index(uint16 n);

	/* the current state of the convoi */
	PIXVAL get_status_color() const;

	// returns tiles needed for this convoi
	uint16 get_tile_length() const;

	bool has_obsolete_vehicles() const { return has_obsolete; }

	bool get_withdraw() const { return withdraw; }

	void set_withdraw(bool new_withdraw);

	bool get_no_load() const { return no_load; }

	void set_no_load(bool new_no_load) { no_load = new_no_load; }

	void must_recalc_data() { recalc_data = true; }
	void must_recalc_data_front() { recalc_data_front = true; }
	void must_recalc_speed_limit() { recalc_speed_limit = true; }

	// calculates the speed used for the speedbonus base, and the max achievable speed at current power/weight for overtakers
	void calc_speedbonus_kmh();
	sint32 get_speedbonus_kmh() const;

	// just a guess of the speed
	uint32 get_average_kmh() const;

	// Overtaking for convois
	bool can_overtake(overtaker_t *other_overtaker, sint32 other_speed, sint16 steps_other) OVERRIDE;

	// standing at a stop (loading, or finding its route before leaving): road traffic may pass it
	bool is_standing() const { return state==LOADING  ||  state==ROUTING_1  ||  state==NO_ROUTE; }

	// fork, bus layover (see layover_phase)
	bool is_parked_in_bay() const { return layover_phase==LAYOVER_PARKED; }
	bool is_queued_for_bay() const { return layover_phase==LAYOVER_QUEUED; }
	koord3d get_layover_pos() const { return layover_pos; }
	uint8 get_layover_bay() const { return layover_bay; }
	/// fork, bus layover: the layover tiles in a row a bay must have for this bus: 1 when its sections together
	/// are at most a tile long (get_tile_length counts the last section as at least half a tile, which made a
	/// 9+5 articulated bus two tiles and an 8+6 one one), else as many as hold it whole, also heading north or
	/// west, where it stops with its front halfway through its tile (vehicle_t::hop); 0: longer than
	/// MAX_BAY_TILES, no bay
	uint8 get_bay_tiles_needed() const;
	enum { MAX_BAY_TILES = 4 };
	bool fits_in_bay() const { return get_bay_tiles_needed()>0; }
	/// the tiles of the bay it holds or goes to (front first), empty without one
	const vector_tpl<koord3d> &get_layover_tiles() const { return layover_tiles; }
	/// after drive_to: a bay for the stop the route ends at, or the queue (road convoys)
	void plan_layover();
	/// gives up the bay or the place in the queue (idempotent)
	void release_layover();
	/// arrived at the end of the route (ziel_erreicht): park in the bay
	void layover_arrived();
	/// next is the tile after the front vehicle's tile (route index next_index): a queued convoy waits in
	/// front of the layover stop until it gets a bay; may change the route after next. True: go on.
	bool layover_gate(const grund_t *next, uint32 next_index);
	/// the parked bus may pull out of its bay into the lane on its tile (true: go, the bay is freed
	/// once it moves, see leave_bay)
	bool may_leave_bay() const;
	/// fork, stand bays: a bus in a stand bay whose route ends at a layover leaves only when it can take a waiting bay
	/// there, or at another tile of it (true); with every one taken it waits in its stand (false)
	bool may_leave_stand(const grund_t *next, uint32 next_index);
	/// pulled out of the bay onto next (route index next_index): the bay is freed; from a stand bay to a layover it
	/// takes a waiting bay, else it queues
	void leave_bay(const grund_t *next, uint32 next_index);
	/// fork, stand bays: waiting in its stand bay for a free waiting bay (may_leave_stand)
	bool is_waiting_in_stand() const { return stand_wait_since!=0; }

	// fork, coupling (see coupled_convoi)
	bool is_coupled() const { return state==COUPLED; }
	bool is_coupled_primary() const { return coupled_convoi.is_bound()  &&  state!=COUPLED  &&  state!=UNCOUPLING; }
	convoihandle_t get_coupled_convoi() const { return coupled_convoi; }
	uint8 get_coupled_first() const { return coupled_first; }
	/// the convoi whose vehicle i is (the joined train for its part of a coupled primary)
	convoihandle_t get_vehicle_owner(uint8 i) const { return is_coupled_primary()  &&  i>=coupled_first ? coupled_convoi : self; }
	/// the number of the primary's own vehicles, at the start of fahr
	uint8 get_own_vehicle_count() const { return is_coupled_primary() ? coupled_first : anz_vehikel; }
	/// fork, coupling: the stop where a coupled primary will leave its joined train behind (unbound: none found)
	halthandle_t get_uncouple_halt() const;
	bool is_running_late() const { return running_late; }
	enum { NO_DEPARTURE_DELAY = -1 };
	/// fork, timetable: minutes late at the last timetabled departure, NO_DEPARTURE_DELAY if none
	sint32 get_departure_delay() const;
	/// fork, timetable: the delay grows with the time it stands from now on (see departure_pending)
	void start_departure_delay_count();
	/// fork, timetable: it passed its exit signal (or arrived): the time it stood is part of the delay now
	void finish_departure_delay();
	bool is_departure_pending() const { return departure_pending; }
	/// fork, departure board: the last entry with a timetable it left (255 = none), its slot there and when it was ready to leave
	uint8 get_anchor_entry() const { return anchor_entry; }
	sint64 get_anchor_slot() const { return anchor_slot; }
	sint64 get_anchor_ready() const { return anchor_ready; }
	/// fork, timetable: booked its slot at that entry of its line's schedule and still stands there (or at its exit signal)
	bool is_leaving_stop(uint8 entry) const;
	/// fork, timetable: while it is_leaving_stop, a slot of that entry that begins is used up by it (called in step)
	void book_slots_while_held();
	/// fork, timetable: its route on from its front runs over a tile a vehicle of other stands on
	bool is_way_out_over(const convoi_t *other) const;
	/// fork, timetable: waits at a stop with a timetable whose last slot closed unused (see simline_t::is_last_slot_missed)
	bool has_missed_slot() const;
	bool is_waiting_for_coupling() const { return couple_wait_since!=0; }
	/// fork, coupling: the primary hands the tile over to the train it just uncoupled
	void handover_tile(koord3d pos);

	/**
	 * Fork, coupling: does this train wait for a partner at its current stop? max_wait is the
	 * waiting time in calendar minutes; for a primary also the line and entry of the partner.
	 */
	bool expects_partner(uint16 &max_wait, linehandle_t &partner_line, uint8 &partner_entry) const;

	/**
	 * Fork, coupling: the partner at the stop this train heads for, standing there or with its
	 * route reserved into it (standing is set accordingly). Unbound if there is none.
	 */
	convoihandle_t find_partner_at(halthandle_t halt, bool &standing) const;

	/**
	 * Fork, coupling: tiles of platform this train wants at halt (the stop it heads for): its own
	 * length, plus its partner's when it couples there (the partner at the stop or on its way in, else
	 * the longest train of the lines it couples with there)
	 */
	uint16 get_platform_length_needed(halthandle_t halt) const;

	/**
	 * Fork, coupling, called when reserving: cut our route before the first tile of our partner
	 * standing at our next stop, so we stop right behind it. Returns true if the route was cut.
	 */
	bool cut_route_before_partner(uint16 start_index);

	/// fork, coupling: can the train C join the primary P at the stop where both stand?
	static bool can_couple_here(const convoi_t *P, const convoi_t *C);

	// fork, rail: marked as Hold by itself or by its line
	bool get_hold_marker() const { return hold_marker; }
	void set_hold_marker(bool on) { hold_marker = on; }
	bool is_hold_marked() const;
	bool is_hold_divert() const { return hold_divert; }
	void set_hold_divert(bool on) { hold_divert = on; }

	// fork, rail: waiting at a stop for a passing train (see passing_hold_for)
	convoihandle_t get_passing_hold_for() const { return passing_hold_for; }
	uint32 get_passing_hold_since() const { return passing_hold_since; }
	bool is_passing_hold_released() const { return passing_hold_released; }
	void set_passing_hold(convoihandle_t for_cnv, uint32 since) { passing_hold_for = for_cnv; passing_hold_since = since; }
	void release_passing_hold() { passing_hold_for = convoihandle_t(); passing_hold_released = true; }
	void clear_passing_hold() { passing_hold_for = convoihandle_t(); passing_hold_released = false; }

	// fork, rail: waiting at a platform signal for a faster train to go first (see section_hold_for)
	convoihandle_t get_section_hold_for() const { return section_hold_for; }
	uint32 get_section_hold_since() const { return section_hold_since; }
	bool is_section_hold_released() const { return section_hold_released; }
	void set_section_hold(convoihandle_t for_cnv, uint32 since) { section_hold_for = for_cnv; section_hold_since = since; }
	void release_section_hold() { section_hold_for = convoihandle_t(); section_hold_released = true; }
	void clear_section_hold() { section_hold_for = convoihandle_t(); section_hold_since = 0; section_hold_released = false; }

	// fork, rail: track claimed at the next station of a single-track section (see claim_path)
	bool has_claim() const { return !claim_path.empty(); }
	koord3d get_claim_boundary() const { return claim_path.empty() ? koord3d::invalid : claim_path[0]; }
	koord3d get_claim_end() const { return claim_path.empty() ? koord3d::invalid : claim_path.back(); }
	const vector_tpl<koord3d> &get_claim_path() const { return claim_path; }
	bool get_claim_stops() const { return claim_stops; }
	koord3d get_claim_stop() const { return claim_stop; }
	bool is_claimed_tile(koord3d pos) const;
	// path: from the station boundary through the track; reserves its tiles from first on;
	// for_stop: the schedule stop whose way enters that station
	void set_claim(const route_t &path, uint16 first, bool stops, koord3d for_stop);
	// unreserve: free the claimed tiles (not those under this convoi)
	void release_claim(bool unreserve);
	// reserves the claimed tiles again (after loading)
	void reserve_claim();
	// the route from index from on goes through the claimed track (and on to its end when passing):
	// 1 done, 0 the route does not reach the station boundary, -1 the claimed track does not lead on
	sint8 route_via_claim(route_t &r, uint32 from);
	// true when route_via_claim would not change the route (no route search needed)
	bool route_follows_claim(const route_t &r, uint32 from) const;

	// fork: the route runs through the schedule waypoints ahead (drive_to). Route index of the last of
	// them on r after index after, INVALID_INDEX if none
	uint32 get_last_waypoint_index(const route_t &r, uint32 after) const;
	// fork: pos is one of the schedule waypoints ahead
	bool is_pending_waypoint(koord3d pos) const;
	// fork: the schedule entry the route ends at: the current one, or the one after the waypoints ahead
	uint8 get_route_entry() const;
	// fork: the way from pos to the end of r through the schedule waypoints ahead on r after index
	// after that covered does not pass; false if there is none
	bool calc_route_on(koord3d from, const route_t &r, uint32 after, const vector_tpl<koord3d> &covered, route_t &on);

	// SECTION_WAIT_LAST_TRACK: the last free track there is kept, taking it could lock the stations up
	// SECTION_WAIT_BLOCK: at a block post, the next block is taken
	// SECTION_WAIT_YIELD: could follow a train onto the line, but one waits at the other end
	// SECTION_WAIT_HOLD: the line is free, but a faster train coming through the station goes first
	enum { SECTION_WAIT_NONE = 0, SECTION_WAIT_LINE, SECTION_WAIT_TRACK, SECTION_WAIT_ENTRY, SECTION_WAIT_LAST_TRACK, SECTION_WAIT_BLOCK, SECTION_WAIT_YIELD, SECTION_WAIT_HOLD };
	void set_section_wait(uint8 why, halthandle_t halt, koord3d boundary = koord3d::invalid, koord3d from = koord3d::invalid, koord3d tile = koord3d::invalid);
	uint8 get_section_wait() const { return section_wait; }
	halthandle_t get_section_wait_halt() const { return section_wait_halt; }
	koord3d get_section_wait_boundary() const { return section_wait_boundary; }
	koord3d get_section_wait_from() const { return section_wait_from; }
	koord3d get_section_wait_tile() const { return section_wait_tile; }

	// fork, rail: the single-track section it runs in (see section_from)
	void set_section(koord3d from, koord3d to) { section_from = from; section_to = to; }
	void clear_section() { section_from = section_to = koord3d::invalid; }
	bool in_section() const { return section_to!=koord3d::invalid; }
	koord3d get_section_from() const { return section_from; }
	koord3d get_section_to() const { return section_to; }
	uint32 get_section_wait_since() const { return section_wait_since; }
	bool is_section_lock_warned() const { return section_lock_warned; }
	void set_section_lock_warned() { section_lock_warned = true; }

	/**
	 * Passing a standing convoi (see convoi_t::is_standing()), whose first tile is route tile start_index.
	 * @return tiles for set_tiles_passing_standing(), or 0 if we cannot pass it
	 */
	sint8 get_tiles_to_pass_standing(const overtaker_t *other, uint32 start_index) const;
};

#endif
