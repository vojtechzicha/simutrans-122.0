/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef VEHICLE_SIMVEHICLE_H
#define VEHICLE_SIMVEHICLE_H


#include "../simtypes.h"
#include "../simobj.h"
#include "../halthandle_t.h"
#include "../convoihandle_t.h"
#include "../ifc/simtestdriver.h"
#include "../boden/grund.h"
#include "../descriptor/vehicle_desc.h"
#include "../vehicle/overtaker.h"
#include "../tpl/slist_tpl.h"

class convoi_t;
class schedule_t;
struct schedule_entry_t;
class signal_t;
class roadsign_t;
class ware_t;
class route_t;
class ride_rules_t;
struct station_tracks_t;

/*----------------------- Movables ------------------------------------*/

/**
 * Base class for all vehicles
 */
class vehicle_base_t : public obj_t
{
protected:
	// offsets for different directions
	static sint8 dxdy[16];

	// to make the length on diagonals configurable
	// Number of vehicle steps along a diagonal...
	// remember to subtract one when stepping down to 0
	static uint8 diagonal_vehicle_steps_per_tile;
	static uint8 old_diagonal_vehicle_steps_per_tile;
	static uint16 diagonal_multiplier;

	// [0]=xoff [1]=yoff
	static sint8 driveleft_base_offsets[8][2];
	static sint8 overtaking_base_offsets[8][2];

	/**
	 * Actual travel direction in screen coordinates
	 */
	ribi_t::ribi direction;

	// true on slope (make calc_height much faster)
	uint8 use_calc_height:1;

	/**
	 * Thing is moving on this lane.
	 * Possible values:
	 * (Back)
	 * 0 - sidewalk (going on the right side to w/sw/s)
	 * 1 - road     (going on the right side to w/sw/s)
	 * 2 - middle   (everything with waytype != road)
	 * 3 - road     (going on the right side to se/e/../nw)
	 * 4 - sidewalk (going on the right side to se/e/../nw)
	 * (Front)
	 */
	uint8 disp_lane:3;

	sint8 dx, dy;

	// number of steps in this tile (255 per tile)
	uint8 steps, steps_next;

	/**
	 * Next position on our path
	 */
	koord3d pos_next;

	/**
	 * Offsets for uphill/downhill.
	 * Have to be multiplied with -TILE_HEIGHT_STEP/2.
	 * To obtain real z-offset, interpolate using steps, steps_next.
	 */
	uint8 zoff_start:4, zoff_end:4;

	// cached image
	image_id image;

	/**
	 * Vehicle movement: check whether this vehicle can enter the next tile (pos_next).
	 * @returns NULL if check fails, otherwise pointer to the next tile
	 */
	virtual grund_t* hop_check() = 0;

	/**
	 * Vehicle movement: change tiles, calls leave_tile and enter_tile.
	 * @param gr pointer to ground of new position (never NULL)
	 */
	virtual void hop(grund_t* gr) = 0;

	void calc_image() OVERRIDE = 0;

	// check for road vehicle, if next tile is free
	vehicle_base_t *no_cars_blocking( const grund_t *gr, const convoi_t *cnv, const uint8 current_direction, const uint8 next_direction, const uint8 next_90direction );

	// only needed for old way of moving vehicles to determine position at loading time
	bool is_about_to_hop( const sint8 neu_xoff, const sint8 neu_yoff ) const;

public:
	// only called during load time: set some offsets
	static void set_diagonal_multiplier( uint32 multiplier, uint32 old_multiplier );
	static uint16 get_diagonal_multiplier() { return diagonal_multiplier; }
	static uint8 get_diagonal_vehicle_steps_per_tile() { return diagonal_vehicle_steps_per_tile; }

	static void set_overtaking_offsets( bool driving_on_the_left );

	/* passing a standing vehicle: true, if there is no road traffic on this tile except the
	 * two overtakers; other_here is set, if the passed one is on this tile
	 */
	static bool is_free_for_passing( const grund_t *gr, const overtaker_t *self, const overtaker_t *other, bool &other_here );

	// if true, this convoi needs to restart for correct alignment
	bool need_realignment() const;

	uint32 do_drive(uint32 dist); // basis movement code

	inline void set_image( image_id b ) { image = b; }
	image_id get_image() const OVERRIDE {return image;}

	sint16 get_hoff(const sint16 raster_width=1) const;
	uint8 get_steps() const {return steps;}

	uint8 get_disp_lane() const { return disp_lane; }

	// to make smaller steps than the tile granularity, we have to calculate our offsets ourselves!
	virtual void get_screen_offset( int &xoff, int &yoff, const sint16 raster_width ) const;

	/**
	 * Vehicle movement: calculates z-offset of vehicles on slopes,
	 * handles vehicles that are invisible in tunnels.
	 * @param gr vehicle is on this ground
	 * @note has to be called after loading to initialize z-offsets
	 */
	void calc_height(grund_t *gr = NULL);

	void rotate90() OVERRIDE;

	template<class K1, class K2>
	static ribi_t::ribi calc_direction(const K1& from, const K2& to)
	{
		return ribi_type(from, to);
	}

	ribi_t::ribi calc_set_direction(const koord3d& start, const koord3d& ende);

	ribi_t::ribi get_direction() const {return direction;}

	koord3d get_pos_next() const {return pos_next;}

	waytype_t get_waytype() const OVERRIDE = 0;

	// true, if this vehicle did not moved for some time
	virtual bool is_stuck() { return true; }

	/**
	 * Vehicle movement: enter tile, add this to the ground.
	 * @pre position (obj_t::pos) needs to be updated prior to calling this functions
	 * @return pointer to ground (never NULL)
	 */
	virtual void enter_tile(grund_t*);

	/**
	 * Vehicle movement: leave tile, release reserved crossing, remove vehicle from the ground.
	 */
	virtual void leave_tile();

	virtual overtaker_t *get_overtaker() { return NULL; }

	/// fork: a bus parked in a layover bay, beside the lanes: road traffic ignores it
	virtual bool is_off_lane() const { return false; }

	vehicle_base_t();

	vehicle_base_t(koord3d pos);

	virtual bool is_flying() const { return false; }
};


template<> inline vehicle_base_t* obj_cast<vehicle_base_t>(obj_t* const d)
{
	return d->is_moving() ? static_cast<vehicle_base_t*>(d) : 0;
}


/**
 * Class for all vehicles with route
 */
class vehicle_t : public vehicle_base_t, public test_driver_t
{
private:
	/**
	* Date of purchase in months
	*/
	sint32 purchase_time;

	/**
	* For the more physical acceleration model friction is introduced
	* frictionforce = gamma*speed*weight
	* since the total weight is needed a lot of times, we save it
	*/
	uint32 sum_weight;

	grund_t* hop_check() OVERRIDE;

	/**
	 * Calculate friction caused by slopes and curves.
	 */
	virtual void calc_friction(const grund_t *gr);

protected:
	void hop(grund_t*) OVERRIDE;

	// current limit (due to track etc.)
	sint32 speed_limit;

	ribi_t::ribi previous_direction;

	// for target reservation and search
	halthandle_t target_halt;

	/** The friction is calculated new every step, so we save it too
	*/
	sint16 current_friction;

	/**
	* Current index on the route
	*/
	uint16 route_index;

	uint16 total_freight; // since the sum is needed quite often, it is cached
	slist_tpl<ware_t> fracht;   // list of goods being transported

	const vehicle_desc_t *desc;

	convoi_t *cnv;  // != NULL if the vehicle is part of a Convoi

	bool leading:1; // true, if vehicle is first vehicle of a convoi
	bool last:1;    // true, if vehicle is last vehicle of a convoi
	bool smoke:1;
	bool check_for_finish:1; // true, if on the last tile
	bool has_driven:1;
	bool idle:1;    // fork, mixed traction: engine hauled without pulling (no power, cost, smoke, sound)
	bool on_wire:1; // fork: the tile has catenary (tracked only for electric engines of mixed traction convoys)

	bool check_next_tile(const grund_t* ) const OVERRIDE {return false;}

public:
	void calc_image() OVERRIDE;

	// the coordinates, where the vehicle was loaded the last time
	koord3d last_stop_pos;

	convoi_t *get_convoi() const { return cnv; }

	void rotate90() OVERRIDE;


	/**
	 * Method checks whether next tile is free to move on.
	 * Looks up next tile, and calls @ref can_enter_tile(const grund_t*, sint32&, uint8).
	 */
	bool can_enter_tile(sint32 &restart_speed, uint8 second_check_count);

	/**
	 * Method checks whether next tile is free to move on.
	 * @param gr_next next tile, must not be NULL
	 */
	virtual bool can_enter_tile(const grund_t *gr_next, sint32 &restart_speed, uint8 second_check_count) = 0;

	void enter_tile(grund_t*) OVERRIDE;

	void leave_tile() OVERRIDE;

	waytype_t get_waytype() const OVERRIDE = 0;

	/**
	* Determine the direction bits for this kind of vehicle.
	*/
	ribi_t::ribi get_ribi(const grund_t* gr) const OVERRIDE { return gr->get_weg_ribi(get_waytype()); }

	sint32 get_purchase_time() const {return purchase_time;}

	void get_smoke(bool yesno ) { smoke = yesno;}

	/// fork, mixed traction: set by the convoy when this engine does not pull
	void set_idle(bool yesno) { idle = yesno; }
	bool is_idle() const { return idle; }

	/// fork: reads whether the current tile has catenary and remembers it
	bool update_on_wire();

	virtual bool calc_route(koord3d start, koord3d ziel, sint32 max_speed, route_t* route);
	uint16 get_route_index() const {return route_index;}

	/**
	* Get the base image.
	*/
	image_id get_base_image() const { return desc->get_base_image(); }

	/**
	 * @return image with base direction and freight image taken from loaded cargo
	 */
	image_id get_loaded_image() const;

	/**
	* @return vehicle description object
	*/
	const vehicle_desc_t *get_desc() const {return desc; }

	/**
	* @return die running_cost in Cr/100Km
	*/
	int get_operating_cost() const { return desc->get_running_cost(); }

	/**
	* Play sound, when the vehicle is visible on screen
	*/
	void play_sound() const;

	/**
	 * Prepare vehicle for new ride.
	 * Sets route_index, pos_next, steps_next.
	 * If @p recalc is true this sets position and recalculates/resets movement parameters.
	 */
	void initialise_journey( uint16 start_route_index, bool recalc );

	vehicle_t();
	vehicle_t(koord3d pos, const vehicle_desc_t* desc, player_t* player);

	~vehicle_t();

	void make_smoke() const;

	void show_info() OVERRIDE;

	void info(cbuffer_t & buf) const OVERRIDE;

	/**
	 * return friction constant: changes in hill and curves; may even negative downhill *
	 */
	inline sint16 get_frictionfactor() const { return current_friction; }

	/**
	 * Return total weight including freight (in kg!)
	 */
	inline uint32 get_total_weight() const { return sum_weight; }

	// returns speedlimit of ways (and if convoi enters station etc)
	// the convoi takes care of the max_speed of the vehicle
	sint32 get_speed_limit() const { return speed_limit; }

	const slist_tpl<ware_t> & get_cargo() const { return fracht;}   // list of goods being transported

	/**
	 * Rotate freight target coordinates, has to be called after rotating factories.
	 */
	void rotate90_freight_destinations(const sint16 y_size);

	/**
	* Calculate the total quantity of goods moved
	*/
	uint16 get_total_cargo() const { return total_freight; }

	/**
	* Calculate transported cargo total weight in KG
	*/
	uint32 get_cargo_weight() const;

	/**
	* get the type of cargo this vehicle can transport
	*/
	const goods_desc_t* get_cargo_type() const { return desc->get_freight_type(); }

	/**
	* Get the maximum capacity
	*/
	uint16 get_cargo_max() const {return desc->get_capacity(); }

	/// fork: passenger vehicles take standing and overcrowded passengers beyond their seats
	bool can_carry_crowd() const;

	/// fork: seats plus standing places (1x the seats)
	uint16 get_standing_max() const;

	/// fork: seats, standing and overcrowded places (4.5x the seats more)
	uint16 get_overcrowded_max() const;

	/// fork: how many passengers aboard sit, stand and are overcrowded (seats fill first)
	void get_crowd_split(uint16 &seated, uint16 &standing, uint16 &overcrowded) const;

	const char * get_cargo_mass() const;

	/**
	* create an info text for the freight
	* e.g. to display in a info window
	*/
	void get_cargo_info(cbuffer_t & buf) const;

	/**
	* Delete all vehicle load
	*/
	void discard_cargo();

	/**
	* Payment is done per hop. It iterates all goods and calculates
	* the income for the last hop. This method must be called upon
	* every stop.
	* @return income total for last hop
	*/
	sint64 calc_revenue(const koord3d& start, const koord3d& end) const;

	// sets or query begin and end of convois
	void set_leading(bool janein) {leading = janein;}
	bool is_leading() {return leading;}

	void set_last(bool janein) {last = janein;}
	bool is_last() {return last;}

	// marks the vehicle as really used
	void set_driven() { has_driven = true; }

	virtual void set_convoi(convoi_t *c);

	/**
	 * Unload freight to halt: everything if all is set (depot ahead, terminal or all-off stop),
	 * nothing if any is false (only-load stop), otherwise what ends or changes here.
	 * @return sum of unloaded goods
	 */
	uint16 unload_cargo(halthandle_t halt, bool all, bool any = true );

	/**
	 * Load freight from halt up to limit (fork: above get_cargo_max() for standing or overcrowded passengers;
	 * only_missed takes only those who missed a full convoy before)
	 * @return amount loaded
	 */
	uint16 load_cargo(halthandle_t halt, const vector_tpl<halthandle_t>& destination_halts, uint16 limit, bool only_missed = false, ride_rules_t *rules = NULL);

	/// fork: on arrival, those who boarded at the last stop become ordinary riders (ware_t::boarded_here)
	void clear_boarded_here();

	/**
	 * Fork: removes up to amount of those who boarded here and change at via, into out
	 * (for a train that leaves first, see convoi_t::take_boarded_passengers)
	 * @return amount taken
	 */
	uint16 take_boarded(halthandle_t via, uint16 amount, slist_tpl<ware_t> &out);

	/// fork: loads from ware (of this vehicle's cargo type) up to limit, subtracts it there; @return amount loaded
	uint16 add_cargo(ware_t &ware, uint16 limit);

	/**
	* Remove freight that no longer can reach it's destination
	* i.e. because of a changed schedule
	*/
	/// fork: sched is the schedule to check against (default: the convoi's; a coupled train's own)
	void remove_stale_cargo(const schedule_t *sched = NULL);

	/**
	* Generate a matching schedule for the vehicle type
	*/
	virtual schedule_t *generate_new_schedule() const = 0;

	const char *is_deletable(const player_t *player) OVERRIDE;

	void rdwr(loadsave_t *file) OVERRIDE;
	virtual void rdwr_from_convoi(loadsave_t *file);

	uint32 calc_sale_value() const;

	// true, if this vehicle did not moved for some time
	bool is_stuck() OVERRIDE;

	// this routine will display a tooltip for lost, on depot order, and stuck vehicles
#ifdef MULTI_THREAD
	void display_overlay(int xpos, int ypos) const OVERRIDE;
#else
	void display_after(int xpos, int ypos, bool dirty) const OVERRIDE;
#endif

	/**
	 * Fork: the labels over the vehicles (state, sign) are queued while the map is drawn and drawn by this after the
	 * platform cards (main_view_t::display), so no card covers them.
	 */
	static void display_queued_labels();
};


template<> inline vehicle_t* obj_cast<vehicle_t>(obj_t* const d)
{
	return dynamic_cast<vehicle_t*>(d);
}


/**
 * A class for road vehicles. Manages the look of the vehicles
 * and the navigability of tiles.
 * @see vehicle_t
 */
class road_vehicle_t : public vehicle_t
{
private:
	// called internally only from ist_weg_frei()
	// returns true on success
	bool choose_route(sint32 &restart_speed, ribi_t::ribi start_direction, uint16 index);

	// true during a choose sign search that may pick a stop position beyond a standing convoi
	bool choose_pass_standing;

	// fork: frees a position of target_halt reserved by a convoi that must pass our tile to get there
	bool take_reservation_from_behind();

	// the stock checks of can_enter_tile (fork: that one adds the bus layover around them)
	bool can_enter_tile_lane(const grund_t *gr_next, sint32 &restart_speed, uint8 second_check_count);

	// fork: true when the vehicles in our way form a closed circle back to us, all waiting (roundabouts)
	bool waits_in_circle(const obj_t *blocker) const;

protected:
	bool check_next_tile(const grund_t *bd) const OVERRIDE;

public:
	void enter_tile(grund_t*) OVERRIDE;

	void rotate90() OVERRIDE;

	void calc_disp_lane();

	waytype_t get_waytype() const OVERRIDE { return road_wt; }

	road_vehicle_t(loadsave_t *file, bool first, bool last);
	road_vehicle_t(koord3d pos, const vehicle_desc_t* desc, player_t* player, convoi_t* cnv); // start and schedule

	void set_convoi(convoi_t *c) OVERRIDE;

	// how expensive to go here (for way search)
	int get_cost(const grund_t *gr, const weg_t *w, const sint32 max_speed, ribi_t::ribi from) const OVERRIDE;

	uint32 get_cost_upslope() const OVERRIDE { return 15; }

	bool calc_route(koord3d start, koord3d ziel, sint32 max_speed, route_t* route) OVERRIDE;

	bool can_enter_tile(const grund_t *gr_next, sint32 &restart_speed, uint8 second_check_count) OVERRIDE;

	// returns true for the way search to an unknown target.
	bool is_target(const grund_t *,const grund_t *) const OVERRIDE;

	// since we must consider overtaking, we use this for offset calculation
	void get_screen_offset( int &xoff, int &yoff, const sint16 raster_width ) const OVERRIDE;

	obj_t::typ get_typ() const OVERRIDE { return road_vehicle; }

	schedule_t * generate_new_schedule() const OVERRIDE;

	overtaker_t* get_overtaker() OVERRIDE;

	bool is_off_lane() const OVERRIDE;
};


/**
 * A class for rail vehicles (trains). Manages the look of the vehicles
 * and the navigability of tiles.
 * @see vehicle_t
 */
class rail_vehicle_t : public vehicle_t
{
private:
	// during the search for a detour through a choose area (see reserve_choose_detour):
	// start tile, end of choose tile to reach and the tile after it on the planned route;
	// invalid while no such search runs
	koord3d detour_start, detour_target, detour_exit;

	// during the search for a platform to let a passing train by (see reserve_hold_platform):
	// 1 = not on the planned route between hold_avoid_from and hold_avoid_to, 2 = anywhere; 0 = no search
	uint8 hold_search;
	uint16 hold_avoid_from, hold_avoid_to;

	// during the check that a Hold platform leads on to the end of choose: any track, reserved or not
	bool detour_any_track;

	// fork, coupling: during the search for the way to the platform of this partner: any of its tiles
	// when it stands there, else couple_goal (the end of its route); unbound while no such search runs
	convoihandle_t couple_search;
	koord3d couple_goal;
	// with couple_search: the search stays in the station, not past a signal or station boundary that applies
	bool couple_in_station;

	// fork, coupling: from the station boundary at route index start, the way to our partner standing in
	// that station, ending right behind it on its platform; false when there is none, there is no platform
	// left behind it, or its track behind it is taken
	bool find_partner_track(const route_t *route, uint32 start, convoihandle_t partner, route_t &path);

	// fork, coupling: at a choose signal, the way to the platform of our partner:
	// 1 reserved, 0 wait at red (partner still running in, or the way is taken), -1 no way there
	int reserve_to_partner(signal_t *sig, uint16 start_block, convoihandle_t partner, bool standing, sint32 &restart_speed);

	// from the end of this way to a platform, the track leads on forward to the end of choose
	bool has_onward_path(const route_t &to_platform, uint16 end_of_choose);

	// end of choose index on the route, if this train passes the choose area of the signal at
	// start_block without stopping (no schedule waypoint in the area either); else INVALID_INDEX
	uint16 get_passed_end_of_choose(uint16 start_block) const;

	// end of choose index on the route, if this train passes the choose area of the signal
	// at start_block without stopping and a train it may overtake blocks its way; else INVALID_INDEX
	uint16 get_choose_detour_end(uint16 start_block) const;

	// a free platform in the choose area to let a passing train by; true when the route was changed
	bool reserve_hold_platform(uint16 start_block, uint16 end_of_choose, uint16 &next_signal, uint16 &next_crossing);

	// gr is the end of a stop position of this halt for this train, coming from prev_gr
	bool is_stop_position(const grund_t *gr, const grund_t *prev_gr, halthandle_t halt) const;

	// searches and reserves a free way through the choose area; true when the route was changed
	bool reserve_choose_detour(uint16 start_block, uint16 end_of_choose, uint16 &next_signal, uint16 &next_crossing);

	// platform types (haltestelle_t::PAX|POST|WARE) a stop position must offer during a choose search, 0 = any
	uint8 platform_needs;

	// platform types this train needs at the stop of this schedule entry in this halt, 0 = any
	uint8 get_platform_needs(const schedule_entry_t &entry, halthandle_t halt) const;
	// the same for train c
	static uint8 get_platform_needs(const convoi_t *c, waytype_t wt, const schedule_entry_t &entry, halthandle_t halt);

	// the platform at this tile offers what platform_needs asks for
	bool is_platform_suitable(const grund_t *gr) const;

	// fork: length of the platform a stop search found (rt ends at its stop position): suitable tiles
	// of the halt in a row back from there, up to a tile that masks the way in (a signal against us)
	uint16 get_found_platform_length(const route_t &rt) const;

	// the stop position at the end of the planned route offers what platform_needs asks for
	bool is_planned_platform_suitable() const;

	// fork: bay platforms (ending in a buffer stop) during a stop search: 0 = any platform, 1 = no bay,
	// 2 = only a bay; the bay tiles of the halt searched are kept in a list while the search runs
	uint8 bay_search;

	// fork: before a stop search at halt, for a stop at the end of route (searched from index start):
	// a train that does not turn back there gets no bay (bay_search 1, unless halt has only bays, or
	// the planned stop is a bay and no other platform of halt, taken or not and however short, can be
	// reached from start; station_search as in can_enter_without_turning); true when it turns back
	// and halt has a bay, then bays go first after the planned platform
	bool setup_bay_search(const route_t *route, uint32 start, halthandle_t halt, koord3d next_stop, bool station_search);

	// fork: the train turns back at the stop at the end of route to go on to next_stop; judged from the
	// last switch before it when the stop itself only leads back (a bay would always)
	bool reverses_at_stop(const route_t *route, uint32 start, koord3d next_stop);

	// fork: while set, the stop searches (stock choose and find_station_track) take reserved track too
	bool turn_probe;

	// fork: while set, a stop position need not be as long as the train (the probe in setup_bay_search)
	bool stop_any_length;

	// fork: some stop position of halt can be reached from start (heading dir) without running through
	// the station the other way first, taken or not; station_search: find_station_track's search rules
	// (not past a signal that applies), else the stock choose search
	bool can_enter_without_turning(koord3d start, ribi_t::ribi dir, halthandle_t halt, bool station_search);

	/* A train that should pass this one in the choose area ending at end_of_choose on our route:
	 * it runs through the area without stopping, enters it through a choose signal, and would reach
	 * the end of choose within passing_hold_minutes (passenger trains wait for passenger trains only).
	 * behind: when valid, it must still have to pass this tile (it is behind us).
	 * stuck (only with a halt): some train waits at red at a choose signal into this halt or area,
	 * nobody should wait then.
	 */
	convoihandle_t get_passing_train(uint32 end_of_choose, halthandle_t halt, koord3d behind, bool &stuck) const;

	// at a stop: wait for a passing train to go by first; keeps the convoi's hold state
	bool is_held_for_passing_train();

	/* fork: at the platform signal of a single-track station, a train that runs through this station
	 * behind us and leaves it through our exit (leave_boundary) without stopping, and is faster or
	 * runs through our next stop: it already holds or reserves a track here, is in the station, or
	 * waits at the platform signal of the station before for the line we just left. Its way out must
	 * not need a tile we hold. stuck: such a train finds no track here, nobody should wait for it.
	 */
	convoihandle_t get_section_overtaker(koord3d leave_boundary, bool &stuck, bool any_way=false) const;

	/* fork: claiming a platform at the next station (we stop there, its boundary enter_boundary) at the
	 * platform signal we leave through leave_boundary: the way through that station of a train that
	 * would overtake us there (see get_section_overtaker, any_way), from its station boundary to the one
	 * it leaves through, goes to overtaker_ways, its next tiles to overtaker_routes. False: none.
	 */
	bool get_station_overtaker_ways(koord3d leave_boundary, koord3d enter_boundary);

	// fork: wait at this platform signal for such a train (we stopped in this station, or are marked
	// Hold); keeps the convoi's section hold state
	bool holds_for_overtaker(koord3d leave_boundary, uint16 next_block);

	/* fork: before choosing a platform at the choose signal at start_block: the ways of the trains that
	 * will come by while we stand at our stop. Such a train passes that signal after us without stopping
	 * in the area and reaches the end of its way through it (an end of choose, or the next signal that
	 * applies) before we would leave: our arrival plus a timetable slot or maximum wait, plus
	 * passing_hold_minutes (once there we wait for it anyway). Its way goes to way, the next tiles of its
	 * route after it to onward; false when there is no such train (or no calendar)
	 */
	bool get_overtaker_ways(uint16 start_block, vector_tpl<koord3d> &way, vector_tpl<koord3d> &onward) const;

	/* fork: stepping aside, the platform at the end of rt is one of our direction: every track on from it
	 * runs back into the way or route of a train passing us (see get_overtaker_ways) or ends; not one that
	 * runs on to a signal or station boundary against us, into another station or far away (the other
	 * direction's main track of a double-track line)
	 */
	bool leads_back_to_overtaker(const route_t &rt) const;

	/* fork: platform signals and station boundaries (see documentation/fork-rail-signalling-plan.md)
	 * track_search: 0 = none, 1 = a stop position of track_search_halt, 2 = a signal that applies at the
	 * end of a track, 3 = any track (way on after a choice); only free tiles in modes 1 and 2
	 */
	uint8 track_search;
	halthandle_t track_search_halt;
	koord3d track_search_start;
	// is_target found a signal that applies but is no target: do not search on from there
	mutable bool track_search_block;

	/* fork: while bound, a stop search does not run on out of the far end of a platform of this halt
	 * (get_ribi). The route search enters each tile only once, from whichever side it reaches it
	 * first: through one platform, round the throat and back, it could reach another platform from
	 * behind and take its tiles before the way in from the front got there. When nothing is found
	 * that way, the search runs again without it (a platform only reached through a short one)
	 */
	halthandle_t stop_search_halt;
	koord3d stop_search_start; // the search may leave this tile (a signal on a platform end)

	/* fork: while bound, the route search keeps off the tiles of this halt that other trains hold
	 * (convoi_t::reroute_round_taken: a train that cannot leave its stop because its route runs over
	 * another track of the stop held by another train looks for a way round it)
	 */
	halthandle_t avoid_taken_halt;

	// fork: while set, the route search keeps off these tiles (convoi_t::avoid_throat_turn)
	const vector_tpl<koord3d> *avoid_tiles;

	// the signal on this tile applies to a train leaving it in direction dir (never a block post:
	// those count only for a train in a single-track section, see is_stop_point)
	bool signal_applies(const grund_t *gr, ribi_t::ribi dir) const;

	// the block post on this tile applies to a train leaving it in direction dir
	static bool block_post_applies(const grund_t *gr, ribi_t::ribi dir);

	// a signal that applies, a block post that applies to a train in a single-track section, or a
	// station boundary entered here: a train must be cleared to go on
	bool is_stop_point(const route_t *route, uint32 index) const;

	// a free track in the station ahead, searched from route index start (a station boundary or a
	// choose signal): a stop position of halt (with needs, leading on to next_stop if valid), or with
	// no halt a track up to a signal that applies at its end from which the way leads on to
	// route->back(); path runs from route->at(start) to the stop end or to that signal.
	// Schedule waypoints ahead stay on the way: stopping, the path follows the route up to keep_to (the
	// last of them, convoi_t::get_last_waypoint_index) and the search starts there; passing, a waypoint
	// on the planned track allows only that track, the way on from another one goes through the rest
	/* fork: the tiles of rt from index from on up to the station boundary it leaves the station through
	 * (included), at most 128
	 */
	void collect_way_out(const route_t &rt, uint32 from, vector_tpl<koord3d> &tiles) const;

	// fork: the way out of train c from the station where its route runs over via (its route on from
	// there, then from its stop on to its next one)
	void get_way_out(convoihandle_t c, koord3d via, vector_tpl<koord3d> &tiles);

	/* fork: taking the station track at the end of track (its tiles from track_from on) with way_out as
	 * our way out of the station: a train holding a tile of way_out has its own way out over that track,
	 * so each would wait for the other for good
	 */
	bool locks_with_others(const route_t &track, uint32 track_from, const vector_tpl<koord3d> &way_out);

	// fork: locks_with_others for the track at the end of track and our way on from there to next_stop
	bool track_locks(const route_t &track, koord3d next_stop);

	/* fork: the station track at the end of track (its tiles from its claim start on) lies on the way in of
	 * a track another train has claimed (claim_path: only its own track is reserved, the way in is not):
	 * taking it, we would stand in that train's way while it waits for us (a stop in the throat that a
	 * passing train has to cross: Čachovice, 2026-12-21)
	 */
	bool on_claimed_way_in(const route_t &track) const;

	/* fork: a train passing a station from route index start whose track there ends at the station
	 * boundary of the next station, where rt stops (entry: the schedule entry rt ends at): it chooses its
	 * track there at that boundary, so it should go only when one is free for it now. False when none is
	 * (halt: that station); true otherwise, with boundary set to that station boundary when there is one
	 * (the train on the planned track there is then no lock partner, see locks_with_others)
	 */
	bool next_station_takes(const route_t &rt, uint32 start, uint8 entry, bool first_leg, halthandle_t &halt, koord3d &boundary);

	// fork: the station a train passes from route index start: the halt of the first halt tile up to the
	// end of its track there (the next stop point), else the halt the route ends at
	halthandle_t get_passed_halt(const route_t &rt, uint32 start) const;

	bool find_station_track(const route_t *route, uint32 start, halthandle_t halt, uint8 needs, koord3d next_stop, route_t &path, uint32 keep_to);

	// tiles of the way on from a stop at from to next_stop (any track, turning allowed), 0 if there is none;
	// crosses (if given): that way turns off onto another track and runs over a platform of halt there
	uint32 get_onward_length(koord3d from, koord3d next_stop, halthandle_t halt = halthandle_t(), bool *crosses = NULL);

	// how a platform other than the planned one leads on (leads_on_like_planned)
	enum { ONWARD_NONE, ONWARD_OK, ONWARD_CROSSING };

	// a platform other than the planned one: the way on from it to next_stop exists and is not much
	// longer than planned_length (from the planned platform, 0 = unknown); a platform on the other side
	// with no crossover after it would only lead back. ONWARD_CROSSING: it leads on, but over another
	// platform of halt (a far side track whose line on leaves only from the others); the searches take
	// such a platform only when no other is free
	uint8 leads_on_like_planned(koord3d from, koord3d next_stop, uint32 planned_length, halthandle_t halt);

	// path (from find_station_track, starting at route index start) in place of the route from there on;
	// when the train passes (!stops), on from the end of path to the end of the route (through the
	// schedule waypoints ahead)
	bool route_through(route_t *route, uint32 start, const route_t &path, bool stops);

	bool is_platform_signal_clear(signal_t *sig, uint16 next_block, sint32 &restart_speed);
	// the station boundary the route leaves through after the signal at next_block (the first one on the
	// way, before any signal that applies, and it applies the other way); else koord3d::invalid. Then a
	// single-track section starts at that signal
	koord3d get_leave_boundary(const route_t *route, uint16 next_block) const;
	// the route ends at a stop with no signal and no station boundary after the signal at next_block (a
	// platform in a station's throat, past its platform signals: Čachovice)
	bool ends_at_stop_before_signal(const route_t *route, uint16 next_block) const;
	// the station boundary the next schedule leg leaves through from the stop the route ends at, before
	// any signal that applies (as get_leave_boundary); a route search: only in a step
	koord3d get_leave_boundary_after_stop(const route_t *route);
	// route index of the platform signal at the end of the station track the train stands on at a halt,
	// if it is the first stop point from here on (no switch, crossing, depot or other halt before it);
	// else INVALID_INDEX. The train waits for it at its stop position (convoi_t::platform_hold)
	uint32 get_platform_exit_signal(uint32 here) const;
	// fork: track on every tile of the route from index from on, each joined to the next (false: rebuilt since)
	bool is_route_connected(const route_t *route, uint16 from) const;
	bool is_station_boundary_clear(uint16 next_block, sint32 &restart_speed);
	bool is_block_post_clear(signal_t *sig, uint16 next_block, sint32 &restart_speed);

	// fork, block posts: c is on the single-track line ahead going the same way into station
	// boundary to, with its track there claimed, so we may follow it once the first block is free
	bool may_follow(convoihandle_t c, koord3d to) const;
	// a train that holds the single-track line from leave to enter the other way round (entered it at
	// enter, is bound for leave) but holds no tile on it: it stands at a platform in the throat behind
	// enter (ends_at_stop_before_signal), or is on its way there. Not a train turning back towards enter
	convoihandle_t get_opposite_section_holder(koord3d leave, koord3d enter) const;
	// another train has waited long for the single-track line we would leave onto through station
	// boundary from (it enters through it, or leaves through it too): the longest waiter goes first.
	// who: the station it waits at
	// A train from our side counts only if the tile that keeps it waiting is on our way (ahead up to last)
	bool yields_to_waiting(koord3d from, bool follows, const vector_tpl<koord3d> &ahead, uint32 last, halthandle_t &who) const;

	/* fork: keeping stations of single-track lines from locking up. A station's tracks are its
	 * platform rows plus the plain track on to the next switch (where its platform signals stand);
	 * the trains at a station are those that reserve any of those tiles (standing, or claimed).
	 */
	struct section_check_t {
		halthandle_t full;           // full after the claim in question (the newcomer is there)
		halthandle_t freed;          // has one more free track (the newcomer leaves it)
		convoihandle_t newcomer;
		koord3d claimed;             // the newcomer's tile on the track it claims at full
		vector_tpl<halthandle_t> visited;
	};
	// the next station c goes to from station at over a single-track section (entered through a
	// station boundary); false when it leaves at without one, or it is not known. stop_entry: the
	// schedule entry at which c stops there, 0xFF when it runs through
	bool get_section_after(convoi_t *c, halthandle_t at, halthandle_t &next, uint8 *stop_entry = NULL);
	// some train at station s can leave it, looking depth stations further on
	bool station_can_release(halthandle_t s, int depth, section_check_t &ck);
	// the station of the train before its platform signal (the tracks behind it), if any
	halthandle_t get_section_origin(uint16 next_block) const;
	// taking the last free track of halt x (claimed_tile on it) could lock the stations up; needs: the
	// platform types this train needs there (0 any), so that tracks it cannot use do not count as free
	bool keeps_last_track(halthandle_t x, koord3d claimed_tile, uint16 next_block, uint8 needs);
	// the train has waited long for a track at x: tell the player once if the stations are locked
	void check_section_lock(halthandle_t x, uint16 next_block);
	// fork, choose signals: whether the last free track of halt may be taken (KEEP_TAKE), is kept
	// for a train coming the other way (KEEP_HOLD) or the check needs a step (KEEP_STEP)
	enum { KEEP_TAKE = 0, KEEP_HOLD, KEEP_STEP };
	uint8 keeps_track_for_other_side(halthandle_t halt, uint16 start_block, uint32 through_at, koord3d next_stop);
	uint8 check_track_for_other_side(halthandle_t halt, uint16 start_block, uint32 through_at, koord3d next_stop);
	// the side (direction along axis) by which train c leaves the station tracks st, from path[from]
	// on or, when path ends there, its way on to schedule entry next_entry; none if not known, or if
	// that way out runs over a tile of avoid
	ribi_t::ribi get_leaving_side(convoihandle_t c, const vector_tpl<koord3d> &path, uint32 from, uint8 next_entry, const station_tracks_t &st, ribi_t::ribi axis, const vector_tpl<koord3d> *avoid = NULL);
	// the way of train c from from to to over any track (needs a step)
	bool calc_leg(convoihandle_t c, koord3d from, koord3d to, route_t &leg);
	// the last answer of keeps_track_for_other_side (not saved)
	uint32 keep_check_tick;
	halthandle_t keep_check_halt;
	uint8 keep_check_result;
	// applies its result at the choose signal sig: false while the signal stays red
	bool may_take_last_track(uint8 keep, halthandle_t halt, signal_t *sig, sint32 &restart_speed);

	// cache of get_section_after (on the leading vehicle, not saved)
	halthandle_t section_after_at, section_after_next;
	koord3d section_after_pos;
	uint8 section_after_stop;
	uint8 section_after_entry;
	bool section_after_found;
	uint32 section_after_tick;

protected:
	bool check_next_tile(const grund_t *bd) const OVERRIDE;

	void enter_tile(grund_t*) OVERRIDE;

	bool is_signal_clear(uint16 start_index, sint32 &restart_speed);

	// fork: a train let past the last autoblock before a main signal asks that signal at once, so the autoblock
	// can show green (see documentation/fork-features/autoblock.md)
	void ask_signal_after_autoblock(uint16 autoblock);

	// fork: the next stop from route index from (behind a level crossing) when the signal there let us past already
	// (ask_signal_after_autoblock), all of it reserved; else false
	bool get_stop_after_crossing(uint16 from, uint16 &next_stop) const;
	bool is_pre_signal_clear(signal_t *sig, uint16 start_index, sint32 &restart_speed);
	bool is_priority_signal_clear(signal_t *sig, uint16 start_index, sint32 &restart_speed);
	bool is_longblock_signal_clear(signal_t *sig, uint16 start_index, sint32 &restart_speed);
	bool is_choose_signal_clear(signal_t *sig, uint16 start_index, sint32 &restart_speed);

public:
	// fork: the station boundary sign (lichobeznikova tabulka) on this tile, if any
	static const roadsign_t *get_station_boundary(const grund_t *gr);
	// fork: the station a train waiting at a signal stands at, for "Letting a train from X through": where its route
	// starts (its front may stand past the platform), its front, its rear, else the first stop on its way before a
	// station boundary (a train at a platform signal off the platforms, e.g. Čachovice 2966,1749: before, "?")
	static halthandle_t get_waiting_station(const convoi_t *c);

	// fork: the trains on (or with a reservation on) the tracks of a station (get_station_tracks; stop_wt: the
	// vehicles' own waytype, so a tram stop of the halt is no track for trains)
	static void get_station_occupants(halthandle_t halt, waytype_t wt, waytype_t stop_wt, vector_tpl<convoihandle_t> &trains);
	// fork: how many tracks the single-track and keep-a-track rules count at a station (for the tests)
	static uint16 count_station_tracks(halthandle_t halt, waytype_t wt, waytype_t stop_wt);

	// fork: sets the aspect of the station boundary at pos when it is drawn as an entry signal: green or
	// yellow for the train let in there or holding a track behind it, else red (display only)
	static void update_boundary_aspect(koord3d pos);

	waytype_t get_waytype() const OVERRIDE { return track_wt; }

	// since we might need to un-reserve previously used blocks, we must do this before calculation a new route
	bool calc_route(koord3d start, koord3d ziel, sint32 max_speed, route_t* route) OVERRIDE;

	// fork: the way from here along the convoy's route (from index from on, through its waypoints) to its end
	// that keeps off the tiles of halt other trains hold (see avoid_taken_halt)
	bool find_route_round_taken(halthandle_t halt, uint32 from, route_t &alt);
	// fork: while set, every route search keeps off them (the caller clears it)
	void set_avoid_taken_halt(halthandle_t halt) { avoid_taken_halt = halt; }

	// fork: the way from here along the convoy's route (through its waypoints) to its end that keeps off
	// these tiles (a plain route search otherwise)
	bool find_route_avoiding(const vector_tpl<koord3d> &tiles, route_t &alt);
	// fork: while set, every route search keeps off these tiles (the caller clears it)
	void set_avoid_tiles(const vector_tpl<koord3d> *tiles) { avoid_tiles = tiles; }

	// how expensive to go here (for way search)
	int get_cost(const grund_t *gr, const weg_t *w, const sint32 max_speed, ribi_t::ribi from) const OVERRIDE;

	uint32 get_cost_upslope() const OVERRIDE { return 25; }

	// returns true for the way search to an unknown target.
	bool is_target(const grund_t *,const grund_t *) const OVERRIDE;

	// fork: the way's directions; during a stop search not out of a platform of stop_search_halt
	ribi_t::ribi get_ribi(const grund_t *gr) const OVERRIDE;

	// handles all block stuff and route choosing ...
	bool can_enter_tile(const grund_t *gr_next, sint32 &restart_speed, uint8) OVERRIDE;

	// reserves or un-reserves all blocks and returns the handle to the next block (if there)
	// returns true on successful reservation
	bool block_reserver(const route_t *route, uint16 start_index, uint16 &next_signal, uint16 &next_crossing, int signal_count, bool reserve, bool force_unreserve ) const;

	// fork: sets the signals and entry signals freed by block_reserver once the whole way is freed
	static void refresh_freed_signals(const vector_tpl<signal_t *> &signals, const vector_tpl<koord3d> &boundaries);

	void leave_tile() OVERRIDE;

	typ get_typ() const OVERRIDE { return rail_vehicle; }

	rail_vehicle_t(loadsave_t *file, bool is_first, bool is_last);
	rail_vehicle_t(koord3d pos, const vehicle_desc_t* desc, player_t* player, convoi_t *cnv);
	~rail_vehicle_t();

	void set_convoi(convoi_t *c) OVERRIDE;

	schedule_t * generate_new_schedule() const OVERRIDE;
};



/**
 * very similar to normal railroad, so we can implement it here completely ...
 * @see vehicle_t
 */
class monorail_vehicle_t : public rail_vehicle_t
{
public:
	waytype_t get_waytype() const OVERRIDE { return monorail_wt; }

	// all handled by rail_vehicle_t
	monorail_vehicle_t(loadsave_t *file, bool is_first, bool is_last) : rail_vehicle_t(file,is_first, is_last) {}
	monorail_vehicle_t(koord3d pos, const vehicle_desc_t* desc, player_t* player, convoi_t* cnv) : rail_vehicle_t(pos, desc, player, cnv) {}

	typ get_typ() const OVERRIDE { return monorail_vehicle; }

	schedule_t * generate_new_schedule() const OVERRIDE;
};



/**
 * very similar to normal railroad, so we can implement it here completely ...
 * @see vehicle_t
 */
class maglev_vehicle_t : public rail_vehicle_t
{
public:
	waytype_t get_waytype() const OVERRIDE { return maglev_wt; }

	// all handled by rail_vehicle_t
	maglev_vehicle_t(loadsave_t *file, bool is_first, bool is_last) : rail_vehicle_t(file, is_first, is_last) {}
	maglev_vehicle_t(koord3d pos, const vehicle_desc_t* desc, player_t* player, convoi_t* cnv) : rail_vehicle_t(pos, desc, player, cnv) {}

	typ get_typ() const OVERRIDE { return maglev_vehicle; }

	schedule_t * generate_new_schedule() const OVERRIDE;
};



/**
 * very similar to normal railroad, so we can implement it here completely
 * @see vehicle_t
 */
class narrowgauge_vehicle_t : public rail_vehicle_t
{
public:
	waytype_t get_waytype() const OVERRIDE { return narrowgauge_wt; }

	// all handled by rail_vehicle_t
	narrowgauge_vehicle_t(loadsave_t *file, bool is_first, bool is_last) : rail_vehicle_t(file, is_first, is_last) {}
	narrowgauge_vehicle_t(koord3d pos, const vehicle_desc_t* desc, player_t* player, convoi_t* cnv) : rail_vehicle_t(pos, desc, player, cnv) {}

	typ get_typ() const OVERRIDE { return narrowgauge_vehicle; }

	schedule_t * generate_new_schedule() const OVERRIDE;
};



/**
 * A class for naval vehicles. Manages the look of the vehicles
 * and the navigability of tiles.
 * @see vehicle_t
 */
class water_vehicle_t : public vehicle_t
{
protected:
	// how expensive to go here (for way search)
	int get_cost(const grund_t *, const weg_t*, const sint32, ribi_t::ribi) const OVERRIDE { return 1; }

	void calc_friction(const grund_t *gr) OVERRIDE;

	bool check_next_tile(const grund_t *bd) const OVERRIDE;

	void enter_tile(grund_t*) OVERRIDE;

public:
	waytype_t get_waytype() const OVERRIDE { return water_wt; }

	bool can_enter_tile(const grund_t *gr_next, sint32 &restart_speed, uint8) OVERRIDE;

	// returns true for the way search to an unknown target.
	bool is_target(const grund_t *,const grund_t *) const OVERRIDE {return 0;}

	water_vehicle_t(loadsave_t *file, bool is_first, bool is_last);
	water_vehicle_t(koord3d pos, const vehicle_desc_t* desc, player_t* player, convoi_t* cnv);

	obj_t::typ get_typ() const OVERRIDE { return water_vehicle; }

	schedule_t * generate_new_schedule() const OVERRIDE;
};


/**
 * A class for aircrafts. Manages the look of the vehicles
 * and the navigability of tiles.
 * @see vehicle_t
 */
class air_vehicle_t : public vehicle_t
{
public:
	enum flight_state { taxiing=0, departing=1, flying=2, landing=3, looking_for_parking=4, circling=5, taxiing_to_halt=6  };

private:
	// only used for is_target() (do not need saving)
	ribi_t::ribi approach_dir;
#ifdef USE_DIFFERENT_WIND
	static uint8 get_approach_ribi( koord3d start, koord3d ziel );
#endif
	// only used for route search and approach vectors of get_ribi() (do not need saving)
	koord3d search_start;
	koord3d search_end;

	flight_state state; // functions needed for the search without destination from find_route

	sint16 flying_height;
	sint16 target_height;
	uint32 search_for_stop, touchdown, takeoff;

protected:
	// jumps to next tile and correct the height ...
	void hop(grund_t*) OVERRIDE;

	bool check_next_tile(const grund_t *bd) const OVERRIDE;

	void enter_tile(grund_t*) OVERRIDE;

	bool block_reserver( uint32 start, uint32 end, bool reserve ) const;

	// find a route and reserve the stop position
	bool find_route_to_stop_position();

public:
	air_vehicle_t(loadsave_t *file, bool is_first, bool is_last);
	air_vehicle_t(koord3d pos, const vehicle_desc_t* desc, player_t* player, convoi_t* cnv); // start and schedule

	// to shift the events around properly
	void get_event_index( flight_state &state_, uint32 &takeoff_, uint32 &stopsearch_, uint32 &landing_ ) { state_ = state; takeoff_ = takeoff; stopsearch_ = search_for_stop; landing_ = touchdown; }
	void set_event_index( flight_state state_, uint32 takeoff_, uint32 stopsearch_, uint32 landing_ ) { state = state_; takeoff = takeoff_; search_for_stop = stopsearch_; touchdown = landing_; }

	// since we are drawing ourselves, we must mark ourselves dirty during deletion
	~air_vehicle_t();

	waytype_t get_waytype() const OVERRIDE { return air_wt; }

	// returns true for the way search to an unknown target.
	bool is_target(const grund_t *,const grund_t *) const OVERRIDE;

	// return valid direction
	ribi_t::ribi get_ribi(const grund_t* ) const OVERRIDE;

	// how expensive to go here (for way search)
	int get_cost(const grund_t *gr, const weg_t *w, const sint32 max_speed, ribi_t::ribi from) const OVERRIDE;

	bool can_enter_tile(const grund_t *gr_next, sint32 &restart_speed, uint8) OVERRIDE;

	void set_convoi(convoi_t *c) OVERRIDE;

	bool calc_route(koord3d start, koord3d ziel, sint32 max_speed, route_t* route) OVERRIDE;

	typ get_typ() const OVERRIDE { return air_vehicle; }

	schedule_t *generate_new_schedule() const OVERRIDE;

	void rdwr_from_convoi(loadsave_t *file) OVERRIDE;

	int get_flyingheight() const {return flying_height-get_hoff()-2;}

	// image: when flying empty, on ground the plane
	image_id get_image() const OVERRIDE {return !is_on_ground() ? IMG_EMPTY : image;}

	// image: when flying the shadow, on ground empty
	image_id get_outline_image() const OVERRIDE {return !is_on_ground() ? image : IMG_EMPTY;}

	// shadow has black color (when flying)
	FLAGGED_PIXVAL get_outline_colour() const OVERRIDE {return !is_on_ground() ? TRANSPARENT75_FLAG | OUTLINE_FLAG | color_idx_to_rgb(COL_BLACK) : 0;}

#ifdef MULTI_THREAD
	// this draws the "real" aircrafts (when flying)
	void display_after(int xpos, int ypos, const sint8 clip_num) const OVERRIDE;

	// this routine will display a tooltip for lost, on depot order, and stuck vehicles
	void display_overlay(int xpos, int ypos) const OVERRIDE;
#else
	// this draws the "real" aircrafts (when flying)
	void display_after(int xpos, int ypos, bool dirty) const OVERRIDE;
#endif

	void calc_friction(const grund_t*) OVERRIDE {}

	bool is_on_ground() const { return flying_height==0  &&  !(state==circling  ||  state==flying); }

	const char *is_deletable(const player_t *player) OVERRIDE;

	bool is_flying() const OVERRIDE { return !is_on_ground(); }
};

#endif
