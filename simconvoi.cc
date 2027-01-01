/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <stdlib.h>

#include "simdebug.h"
#include "simunits.h"
#include "simworld.h"
#include "simware.h"
#include "player/finance.h" // convert_money
#include "player/simplay.h"
#include "simconvoi.h"
#include "simplatform.h"
#include "simhalt.h"
#include "simdepot.h"
#include "gui/simwin.h"
#include "simmenu.h"
#include "simcolor.h"
#include "simmesg.h"
#include "simcity.h"
#include "simintr.h"
#include "simlinemgmt.h"
#include "simline.h"
#include "freight_list_sorter.h"

#include "gui/minimap.h"
#include "gui/convoi_info_t.h"
#include "gui/schedule_gui.h"
#include "gui/depot_frame.h"
#include "gui/messagebox.h"
#include "gui/convoi_detail_t.h"
#include "boden/grund.h"
#include "boden/wege/schiene.h" // for railblocks
#include "bauer/goods_manager.h"

#include "descriptor/citycar_desc.h"
#include "descriptor/roadsign_desc.h"
#include "descriptor/vehicle_desc.h"

#include "dataobj/schedule.h"
#include "dataobj/route.h"
#include "dataobj/loadsave.h"
#include "dataobj/translator.h"
#include "dataobj/environment.h"
#include "sys/simsys.h"

#include "display/viewport.h"

#include "obj/crossing.h"
#include "obj/roadsign.h"
#include "obj/signal.h"
#include "obj/gebaeude.h"
#include "descriptor/building_desc.h"
#include "obj/wayobj.h"

#include "vehicle/simroadtraffic.h"
#include "vehicle/simvehicle.h"
#include "vehicle/overtaker.h"

#include "utils/simrandom.h"
#include "utils/simstring.h"
#include "utils/cbuffer_t.h"
#include "tpl/stringhashtable_tpl.h"
#include "tpl/inthashtable_tpl.h"
#include "tpl/ptrhashtable_tpl.h"


/*
 * Waiting time for loading (ms)
 */
#define WTT_LOADING 2000


karte_ptr_t convoi_t::welt;

// fork, coupling: see below
static halthandle_t next_stop_halt(const schedule_t *sched, uint8 from, const player_t *owner);

// fork, coupling: a tick count for timers where 0 means "not running"; max(1u,ticks) is no
// good for this, max() takes ints and ticks past 2^31 would come out as 1
static inline uint32 nonzero_ticks(uint32 ticks)
{
	return ticks ? ticks : 1;
}

// fork, timetable: calendar minutes from the given slot until now, 0 if early (no max(): it takes ints)
// fork, timetable: ticks to whole calendar minutes
static sint32 standing_minutes(uint32 ticks)
{
	karte_t *const welt = world();
	if(  !welt->has_calendar()  ||  welt->ticks_per_world_month == 0  ) {
		return 0;
	}
	return (sint32)( (sint64)ticks * welt->get_settings().get_minutes_per_month() / (sint64)welt->ticks_per_world_month );
}

static sint32 minutes_after_slot(sint64 slot)
{
	const sint64 late = world()->get_calendar_minutes() - slot;
	return late <= 0 ? 0 : late > 0x7FFFFFFF ? 0x7FFFFFFF : (sint32)late;
}

// fork, timetable: the same stops with the same settings (the current stop may differ)
static bool same_schedule_entries(const schedule_t *a, const schedule_t *b)
{
	if(  a == NULL  ||  b == NULL  ||  a->get_count() != b->get_count()  ) {
		return a == b;
	}
	for(  uint8 i=0;  i<a->get_count();  i++  ) {
		if(  !a->entries[i].same_except_board( b->entries[i] )  ) {
			return false;
		}
	}
	return true;
}

/*
 * Debugging helper - translate state value to human readable name
 */
static const char * state_names[convoi_t::MAX_STATES] =
{
	"INITIAL",
	"EDIT_SCHEDULE",
	"ROUTING_1",
	"",
	"",
	"NO_ROUTE",
	"DRIVING",
	"LOADING",
	"WAITING_FOR_CLEARANCE",
	"WAITING_FOR_CLEARANCE_ONE_MONTH",
	"CAN_START",
	"CAN_START_ONE_MONTH",
	"SELF_DESTRUCT",
	"WAITING_FOR_CLEARANCE_TWO_MONTHS",
	"CAN_START_TWO_MONTHS",
	"LEAVING_DEPOT",
	"ENTERING_DEPOT",
	"COUPLED",
	"UNCOUPLING"
};


/**
 * Fork, mixed traction: true, if the vehicle pulls (or is no engine) in the given mode,
 * so its power, running cost and top speed count.
 */
static bool is_traction_active(const vehicle_desc_t *desc, bool mixed, bool off_wire, bool both_under_wire)
{
	if(  !mixed  ||  desc->get_power()==0  ) {
		return true;
	}
	if(  desc->get_engine_type()==vehicle_desc_t::electric  ) {
		return !off_wire;
	}
	return off_wire  ||  both_under_wire;
}


void convoi_t::init(player_t *player)
{
	owner = player;
	ride_rules = NULL;

	is_electric = false;
	traction_mixed = traction_off_wire = traction_both_under_wire = false;
	traction_top_speed_under_wire = traction_top_speed_off_wire = SPEED_UNLIMITED;
	traction_power_speed_under_wire = traction_power_speed_off_wire = SPEED_UNLIMITED;
	sum_gesamtweight = sum_weight = 0;
	sum_running_costs = sum_fixed_costs = sum_gear_and_power = previous_delta_v = 0;
	sum_power = 0;
	min_top_speed = SPEED_UNLIMITED;
	speedbonus_kmh = SPEED_UNLIMITED; // speed_to_kmh() not needed

	schedule = NULL;
	schedule_target = koord3d::invalid;
	line = linehandle_t();

	anz_vehikel = 0;
	steps_driven = -1;
	withdraw = false;
	has_obsolete = false;
	no_load = false;
	hold_marker = false;
	hold_divert = false;
	passing_hold_since = 0;
	passing_hold_released = false;
	section_hold_since = 0;
	section_hold_released = false;
	claim_first = 0;
	claim_stops = false;
	claim_stop = koord3d::invalid;
	section_wait = SECTION_WAIT_NONE;
	section_wait_since = 0;
	section_lock_warned = false;
	section_wait_boundary = section_wait_from = section_wait_tile = koord3d::invalid;
	section_from = section_to = koord3d::invalid;
	coupled_first = 0;
	couple_wait_since = 0;
	couple_hold_slot = -1;
	leaving_loadable = 0;
	platform_hold = false;
	platform_boarded = false;
	reroute_tried = 0;
	running_late = false;
	late_slot = -1;
	departure_delay = NO_DEPARTURE_DELAY;
	departure_pending = false;
	departure_standing = 0;
	departing_entry = 255;
	platform_learn_entry = 255;
	anchor_entry = 255;
	anchor_slot = -1;
	anchor_ready = -1;
	uncouple_since = 0;
	uncouple_warned = false;
	layover_pos = koord3d::invalid;
	layover_bay = 0;
	layover_phase = LAYOVER_NONE;
	layover_since = 0;
	layover_warned = false;
	stand_wait_since = 0;
	stand_wait_warned = false;
	stand_checked_changes = 0;
	stand_checked_tick = 0;
	wait_lock = 0;
	arrived_time = 0;

	jahresgewinn = 0;
	total_distance_traveled = 0;

	distance_since_last_stop = 0;
	sum_speed_limit = 0;
	maxspeed_average_count = 0;
	next_reservation_index = 0;

	alte_richtung = ribi_t::none;
	next_wolke = 0;

	state = INITIAL;

	*name_and_id = 0;
	name_offset = 0;

	freight_info_resort = true;
	freight_info_order = 0;
	loading_level = 0;
	loading_limit = 0;

	speed_limit = SPEED_UNLIMITED;
	max_record_speed = 0;
	brake_speed_soll = SPEED_UNLIMITED;
	akt_speed_soll = 0;            // target speed
	akt_speed = 0;                 // current speed
	sp_soll = 0;

	next_stop_index = 65535;
	asks_ahead = false;

	line_update_pending = linehandle_t();

	home_depot = koord3d::invalid;

	recalc_data_front = true;
	recalc_data = true;
	recalc_speed_limit = true;
}


convoi_t::convoi_t(loadsave_t* file) : fahr(default_vehicle_length, NULL)
{
	self = convoihandle_t();
	init(0);
	rdwr(file);
}


convoi_t::convoi_t(player_t* player) : fahr(default_vehicle_length, NULL)
{
	self = convoihandle_t(this);
	player->book_convoi_number(1);
	init(player);
	// fork: in the list first, so set_name counts it for the id in front of the name
	welt->add_convoi( self );
	set_name( "Unnamed" );
	init_financial_history();
}


convoi_t::~convoi_t()
{
	owner->book_convoi_number( -1);

	assert(self.is_bound());
	assert(anz_vehikel==0);

	// close windows
	destroy_win( magic_convoi_info+self.get_id() );

DBG_MESSAGE("convoi_t::~convoi_t()", "destroying %d, %p", self.get_id(), this);
	// stop following
	if(welt->get_viewport()->get_follow_convoi()==self) {
		welt->get_viewport()->set_follow_convoi( convoihandle_t() );
	}

	welt->sync.remove( this );
	welt->rem_convoi( self );
	delete ride_rules;
	ride_rules = NULL;
	// fork: the one left with this name no longer needs its id in front
	refresh_name_ids( owner, get_internal_name() );

	// if lineless convoy -> unregister from stops
	if(  !line.is_bound()  ) {
		unregister_stops();
	}

	// force asynchronous recalculation
	if(schedule) {
		if(!schedule->is_editing_finished()) {
			destroy_win((ptrdiff_t)schedule);
		}
		if (!schedule->empty() && !line.is_bound()) {
			welt->set_schedule_counter();
		}
		delete schedule;
	}

	// deregister from line (again)
	unset_line();

	self.detach();
}


// waypoint: no stop, resp. for airplanes in air (i.e. no air strip below)
bool convoi_t::is_waypoint( koord3d ziel ) const
{
	if(  fahr[0]->get_waytype() == air_wt  ) {
		// separate logic for airplanes, since the can have waypoints over stops etc.
		grund_t *gr = welt->lookup_kartenboden(ziel.get_2d());
		if(  gr == NULL  ||  gr->get_weg(air_wt) == NULL  ) {
			// during flight always a waypoint
			return true;
		}
		else if(  gr->get_depot()  ) {
			// but a depot is not a waypoint
			return false;
		}
		// so we are on a taxiway/runway here ...
	}
	return !haltestelle_t::get_halt(ziel,get_owner()).is_bound();
}


bool convoi_t::is_claimed_tile(koord3d pos) const
{
	for(  uint32 i=claim_first;  i<claim_path.get_count();  i++  ) {
		if(  claim_path[i]==pos  ) {
			return true;
		}
	}
	return false;
}


void convoi_t::set_claim(const route_t &path, uint16 first, bool stops, koord3d for_stop)
{
	release_claim( true );
	for(  uint32 i=0;  i<path.get_count();  i++  ) {
		claim_path.append( path.at(i) );
	}
	claim_first = first;
	claim_stops = stops;
	claim_stop = for_stop;
	reserve_claim();
	if(  !claim_path.empty()  ) {
		rail_vehicle_t::update_boundary_aspect( claim_path[0] );
	}
}


void convoi_t::reserve_claim()
{
	if(  anz_vehikel==0  ) {
		return;
	}
	const waytype_t wt = front()->get_waytype();
	for(  uint32 i=claim_first;  i<claim_path.get_count();  i++  ) {
		if(  grund_t *gr = welt->lookup( claim_path[i] )  ) {
			if(  schiene_t *sch = (schiene_t *)gr->get_weg( wt )  ) {
				const koord3d from = claim_path[ i>0 ? i-1 : i ];
				const koord3d to = claim_path[ i+1<claim_path.get_count() ? i+1 : i ];
				sch->reserve( self, ribi_type( from, to ) );
			}
		}
	}
}


void convoi_t::set_section_wait(uint8 why, halthandle_t halt, koord3d boundary, koord3d from, koord3d tile)
{
	if(  (why==SECTION_WAIT_NONE) != (section_wait==SECTION_WAIT_NONE)  ) {
		// the wait at this signal starts or ends (the reason may change while waiting)
		section_wait_since = why==SECTION_WAIT_NONE ? 0 : nonzero_ticks( welt->get_ticks() );
		section_lock_warned = false;
	}
	section_wait = why;
	section_wait_halt = halt;
	section_wait_boundary = boundary;
	section_wait_from = from;
	section_wait_tile = tile;
}


void convoi_t::release_claim(bool unreserve)
{
	if(  unreserve  &&  anz_vehikel>0  ) {
		const waytype_t wt = front()->get_waytype();
		for(  uint32 i=claim_first;  i<claim_path.get_count();  i++  ) {
			bool under_us = false;
			for(  uint8 v=0;  v<anz_vehikel  &&  !under_us;  v++  ) {
				under_us = fahr[v]->get_pos()==claim_path[i];
			}
			if(  under_us  ) {
				continue;
			}
			if(  grund_t *gr = welt->lookup( claim_path[i] )  ) {
				if(  schiene_t *sch = (schiene_t *)gr->get_weg( wt )  ) {
					sch->unreserve( self );
				}
			}
		}
	}
	const koord3d boundary = get_claim_boundary();
	claim_path.clear();
	claim_first = 0;
	claim_stops = false;
	claim_stop = koord3d::invalid;
	if(  boundary!=koord3d::invalid  ) {
		rail_vehicle_t::update_boundary_aspect( boundary );
	}
}


bool convoi_t::route_follows_claim(const route_t &r, uint32 from) const
{
	if(  claim_path.get_count() < 2  ) {
		return true;
	}
	uint32 j = from;
	while(  j<r.get_count()  &&  r.at(j)!=claim_path[0]  ) {
		j++;
	}
	if(  j>=r.get_count()  ) {
		return true;
	}
	for(  uint32 k=1;  k<claim_path.get_count();  k++  ) {
		if(  j+k>=r.get_count()  ||  r.at(j+k)!=claim_path[k]  ) {
			return false;
		}
	}
	return !claim_stops  ||  j+claim_path.get_count()==r.get_count();
}


sint8 convoi_t::route_via_claim(route_t &r, uint32 from)
{
	if(  claim_path.get_count() < 2  ||  anz_vehikel==0  ) {
		return 0;
	}
	uint32 j = from;
	while(  j<r.get_count()  &&  r.at(j)!=claim_path[0]  ) {
		j++;
	}
	if(  j>=r.get_count()  ) {
		// not that far yet (a halt before the station)
		return 0;
	}
	// already on the claimed track (and, when passing, on from its end)?
	bool same = true;
	for(  uint32 k=1;  same  &&  k<claim_path.get_count();  k++  ) {
		same = j+k<r.get_count()  &&  r.at(j+k)==claim_path[k];
	}
	if(  same  &&  (!claim_stops  ||  j+claim_path.get_count()==r.get_count())  ) {
		return 1;
	}
	route_t nr;
	for(  uint32 i=0;  i<=j;  i++  ) {
		nr.append( r.at(i) );
	}
	for(  uint32 k=1;  k<claim_path.get_count();  k++  ) {
		nr.append( claim_path[k] );
	}
	if(  !claim_stops  ) {
		// passing: from the platform signal on to the end of the route (through the waypoints ahead)
		route_t cont;
		if(  !calc_route_on( claim_path.back(), r, j, claim_path, cont )  ) {
			return -1;
		}
		if(  cont.at(1)==claim_path[claim_path.get_count()-2]  ) {
			// that way turns back through the track
			return -1;
		}
		for(  uint32 k=1;  k<cont.get_count();  k++  ) {
			nr.append( cont.at(k) );
		}
	}
	r.clear();
	r.append( &nr );
	return 1;
}


uint32 convoi_t::get_last_waypoint_index(const route_t &r, uint32 after) const
{
	uint32 last = INVALID_INDEX;
	if(  schedule_target==koord3d::invalid  ||  schedule==NULL  ||  schedule->empty()  ||  anz_vehikel==0  ) {
		return last;
	}
	const uint8 count = schedule->get_count();
	uint8 idx = schedule->get_current_stop();
	for(  uint8 n=0;  n<count  &&  is_waypoint( schedule->entries[idx].pos );  n++  ) {
		for(  uint32 k=after+1;  k<r.get_count();  k++  ) {
			if(  r.at(k)==schedule->entries[idx].pos  ) {
				if(  last==INVALID_INDEX  ||  k>last  ) {
					last = k;
				}
				break;
			}
		}
		idx = (idx+1) % count;
	}
	return last;
}


bool convoi_t::is_pending_waypoint(koord3d pos) const
{
	if(  schedule_target==koord3d::invalid  ||  schedule==NULL  ||  schedule->empty()  ||  anz_vehikel==0  ) {
		return false;
	}
	const uint8 count = schedule->get_count();
	uint8 idx = schedule->get_current_stop();
	for(  uint8 n=0;  n<count  &&  is_waypoint( schedule->entries[idx].pos );  n++  ) {
		if(  schedule->entries[idx].pos==pos  ) {
			return true;
		}
		idx = (idx+1) % count;
	}
	return false;
}


uint8 convoi_t::get_route_entry() const
{
	uint8 idx = schedule->get_current_stop();
	if(  schedule_target==koord3d::invalid  ||  route.empty()  ||  anz_vehikel==0  ) {
		return idx;
	}
	const uint8 count = schedule->get_count();
	for(  uint8 n=0;  n+1<count;  n++  ) {
		const koord3d pos = schedule->entries[idx].pos;
		if(  !is_waypoint( pos )  ||  pos==route.back()  ||  !route.is_contained( pos )  ) {
			break;
		}
		idx = (idx+1) % count;
	}
	return idx;
}


bool convoi_t::calc_route_on(koord3d from, const route_t &r, uint32 after, const vector_tpl<koord3d> &covered, route_t &on)
{
	on.clear();
	if(  anz_vehikel==0  ||  r.empty()  ) {
		return false;
	}
	// the waypoints still ahead on r that covered does not pass, in route order
	vector_tpl<uint32> via;
	if(  schedule_target!=koord3d::invalid  &&  schedule!=NULL  &&  !schedule->empty()  ) {
		const uint8 count = schedule->get_count();
		uint8 idx = schedule->get_current_stop();
		for(  uint8 n=0;  n<count  &&  is_waypoint( schedule->entries[idx].pos );  n++  ) {
			const koord3d wp = schedule->entries[idx].pos;
			for(  uint32 k=after+1;  !covered.is_contained( wp )  &&  k+1<r.get_count();  k++  ) {
				if(  r.at(k)==wp  ) {
					uint32 i = 0;
					while(  i<via.get_count()  &&  via[i]<k  ) {
						i++;
					}
					via.insert_at( i, k );
					break;
				}
			}
			idx = (idx+1) % count;
		}
	}
	via.append( r.get_count()-1 );
	on.append( from );
	FOR( vector_tpl<uint32>, const k, via ) {
		if(  r.at(k)==on.back()  ) {
			continue;
		}
		route_t leg;
		if(  leg.calc_route( welt, on.back(), r.at(k), fahr[0], speed_to_kmh(min_top_speed), 8888 )==route_t::no_route  ||  leg.get_count()<2  ) {
			on.clear();
			return false;
		}
		for(  uint32 i=1;  i<leg.get_count();  i++  ) {
			on.append( leg.at(i) );
		}
	}
	return on.get_count()>=2;
}


/**
 * unreserves the whole remaining route
 */
void convoi_t::unreserve_route()
{
	// need a route, vehicles, and vehicles must belong to this convoi
	// (otherwise crash during loading when fahr[0]->convoi is not initialized yet
	if(  !route.empty()  &&  anz_vehikel>0  &&  fahr[0]->get_convoi() == this  ) {
		rail_vehicle_t* lok = dynamic_cast<rail_vehicle_t*>(fahr[0]);
		if (lok) {
			// free all reserved blocks
			uint16 dummy;
			lok->block_reserver(get_route(), back()->get_route_index(), dummy, dummy,  100000, false, true);
		}
	}
}


/**
 * reserves route until next_reservation_index
 */
void convoi_t::reserve_route()
{
	if(  !route.empty()  &&  anz_vehikel>0  &&  (is_waiting()  ||  state==DRIVING  ||  state==LEAVING_DEPOT)  ) {
		for(  int idx = back()->get_route_index();  idx < next_reservation_index  /*&&  idx < route.get_count()*/;  idx++  ) {
			if(  grund_t *gr = welt->lookup( route.at(idx) )  ) {
				if(  schiene_t *sch = (schiene_t *)gr->get_weg( front()->get_waytype() )  ) {
					sch->reserve( self, ribi_type( route.at(max(1u,idx)-1u), route.at(min(route.get_count()-1u,idx+1u)) ) );
				}
			}
		}
	}
}

/**
 * Sets route_index of all vehicles to startindex.
 * Puts all vehicles on tile at this position in the route.
 * Convoy stills needs to be pushed that the convoy is right on track.
 * @returns length of convoy minus last vehicle
 */
uint32 convoi_t::move_to(uint16 const start_index)
{
	steps_driven = -1;
	koord3d k = route.at(start_index);
	grund_t* gr = welt->lookup(k);

	uint32 train_length = 0;
	for (unsigned i = 0; i != anz_vehikel; ++i) {
		vehicle_t& v = *fahr[i];

		if(  grund_t const* gr = welt->lookup(v.get_pos())  ) {
			v.mark_image_dirty(v.get_image(), 0);
			v.leave_tile();
			// maybe unreserve this
			if(  schiene_t* const rails = obj_cast<schiene_t>(gr->get_weg(v.get_waytype()))  ) {
				// fork, coupling: a tile of the train we just uncoupled stays ours until we leave it
				if(  !handover_to.is_bound()  ||  !handover_to->uncouple_span.is_contained( v.get_pos() )  ) {
					rails->unreserve(&v);
				}
			}
		}
		// propagate new index to vehicle, will set all movement related variables, in particular pos
		v.initialise_journey(start_index, true);
		// now put vehicle on the tile
		if (gr) {
			v.enter_tile(gr);
		}
		// fork, coupling: a train that was off the map after uncoupling is on it now
		v.clear_flag( obj_t::not_on_map );

		if (i != anz_vehikel - 1U) {
			train_length += v.get_desc()->get_length();
		}
	}
	return train_length;
}


void convoi_t::finish_rd()
{
	if(schedule==NULL) {
		if(  state!=INITIAL  ) {
			grund_t *gr = welt->lookup(home_depot);
			if(gr  &&  gr->get_depot()) {
				dbg->warning( "convoi_t::finish_rd()","No schedule during loading convoi %i: State will be initial!", self.get_id() );
				for( uint8 i=0;  i<anz_vehikel;  i++ ) {
					fahr[i]->set_pos(home_depot);
				}
				state = INITIAL;
			}
			else {
				dbg->error( "convoi_t::finish_rd()","No schedule during loading convoi %i: Convoi will be destroyed!", self.get_id() );
				for( uint8 i=0;  i<anz_vehikel;  i++ ) {
					fahr[i]->set_pos(koord3d::invalid);
				}
				destroy();
				return;
			}
		}
		// anyway reassign convoi pointer ...
		for( uint8 i=0;  i<anz_vehikel;  i++ ) {
			vehicle_t* v = fahr[i];
			v->set_convoi(this);
			if(  state!=INITIAL  &&  welt->lookup(v->get_pos())  ) {
				// mark vehicle as used
				v->set_driven();
			}
		}
		return;
	}
	else {
		// restore next schedule target for non-stop waypoint handling
		const koord3d ziel = schedule->get_current_entry().pos;
		if(  anz_vehikel>0  &&  is_waypoint(ziel)  ) {
			schedule_target = ziel;
		}
	}

	// fork, coupling: a primary takes the vehicles of the train joined to it
	if(  coupled_convoi.is_bound()  &&  state!=COUPLED  &&  state!=UNCOUPLING  ) {
		convoi_t *c = coupled_convoi.get_rep();
		if(  c->state==COUPLED  &&  c->coupled_convoi==self  &&  c->anz_vehikel>0  &&  anz_vehikel>0  ) {
			coupled_first = anz_vehikel;
			fahr.resize( anz_vehikel + c->anz_vehikel, NULL );
			for(  uint8 i=0;  i<c->anz_vehikel;  i++  ) {
				vehicle_t *v = c->fahr[i];
				v->set_leading( false );
				v->set_convoi( this );
				fahr[anz_vehikel++] = v;
				sum_power += v->get_desc()->get_power();
				sum_weight += v->get_desc()->get_weight();
				// the tile was reserved for the joined train while loading
				if(  grund_t *gr = welt->lookup( v->get_pos() )  ) {
					if(  schiene_t *sch = obj_cast<schiene_t>( gr->get_weg( v->get_waytype() ) )  ) {
						sch->unreserve( coupled_convoi );
						sch->reserve( self, ribi_t::none );
					}
				}
			}
			sum_gesamtweight = sum_weight;
			calc_loading();
			recalc_traction( false );
		}
		else {
			dbg->error( "convoi_t::finish_rd()", "convoi %i: the joined train %i is gone", self.get_id(), coupled_convoi.get_id() );
			coupled_convoi = convoihandle_t();
		}
	}
	if(  state==COUPLED  &&  (!coupled_convoi.is_bound()  ||  coupled_convoi->coupled_convoi!=self)  ) {
		dbg->error( "convoi_t::finish_rd()", "convoi %i: coupled without a primary, standing on its own again", self.get_id() );
		coupled_convoi = convoihandle_t();
		state = ROUTING_1;
		welt->sync.add( this );
	}

	bool realign_position = false;
	if(  anz_vehikel>0  &&  (state==COUPLED  ||  state==UNCOUPLING)  ) {
		// fork, coupling: the primary drives our vehicles, or they are off the map for now
		if(  state==UNCOUPLING  ) {
			for(  uint8 i=0;  i<anz_vehikel;  i++  ) {
				fahr[i]->set_leading( false );
				fahr[i]->set_last( i+1==anz_vehikel );
				fahr[i]->set_convoi( this );
			}
		}
		if(  line.is_bound()  ) {
			line->add_convoy( self );
		}
		else {
			register_stops();
		}
		if(  state==UNCOUPLING  ) {
			check_freight();
		}
		recalc_catg_index();
		return;
	}
	if(  anz_vehikel>0  ) {
DBG_MESSAGE("convoi_t::finish_rd()","state=%s, next_stop_index=%d", state_names[state], next_stop_index );
		// only realign convois not leaving depot to avoid jumps through signals
		if(  steps_driven!=-1  ) {
			for( uint8 i=0;  i<anz_vehikel;  i++ ) {
				vehicle_t* v = fahr[i];
				v->set_leading( i==0 );
				v->set_last( i+1==anz_vehikel );
				v->calc_height();
				// this sets the convoi and will renew the block reservation, if needed!
				v->set_convoi(this);
			}
		}
		else {
			// test also for realignment
			sint16 step_pos = 0;
			koord3d drive_pos;
			uint8 const diagonal_vehicle_steps_per_tile = (uint8)(130560U / welt->get_settings().get_pak_diagonal_multiplier());
			for( uint8 i=0;  i<anz_vehikel;  i++ ) {
				vehicle_t* v = fahr[i];
				v->set_leading( i==0 );
				v->set_last( i+1==anz_vehikel );
				v->calc_height();
				// this sets the convoi and will renew the block reservation, if needed!
				v->set_convoi(this);

				// wrong alignment here => must relocate
				if(v->need_realignment()) {
					// diagonal => convoi must restart
					realign_position |= ribi_t::is_bend(v->get_direction())  &&  (state==DRIVING  ||  is_waiting());
				}
				// if version is 99.17 or lower, some convois are broken, i.e. had too large gaps between vehicles
				if(  !realign_position  &&  state!=INITIAL  &&  state!=LEAVING_DEPOT  ) {
					if(  i==0  ) {
						step_pos = v->get_steps();
					}
					else {
						if(  drive_pos!=v->get_pos()  ) {
							// with long vehicles on diagonals, vehicles need not to be on consecutive tiles
							// do some guessing here
							uint32 dist = koord_distance(drive_pos, v->get_pos());
							const uint32 front_index = fahr[i-1]->get_route_index(), index = v->get_route_index();
							if(  index>0  &&  front_index>index  &&  front_index<=route.get_count()  &&  route.at(front_index-1)==drive_pos  &&  route.at(index-1)==v->get_pos()  ) {
								// fork: the route knows the tiles in between (a vehicle longer than a tile skips one on
								// straight track too, and the train was moved at every load)
								for(  uint32 k=index;  k+1<front_index;  k++  ) {
									const koord3d from = route.at(k-1), to = route.at(k+1);
									step_pos += from.x!=to.x  &&  from.y!=to.y ? diagonal_vehicle_steps_per_tile : VEHICLE_STEPS_PER_TILE;
								}
							}
							else if (dist>1) {
								step_pos += (dist-1) * diagonal_vehicle_steps_per_tile;
							}
							step_pos += ribi_t::is_bend(v->get_direction()) ? diagonal_vehicle_steps_per_tile : VEHICLE_STEPS_PER_TILE;
						}
						dbg->message("convoi_t::finish_rd()", "v: pos(%s) steps(%d) len=%d ribi=%d prev (%s) step(%d)", v->get_pos().get_str(), v->get_steps(), v->get_desc()->get_length()*16, v->get_direction(),  drive_pos.get_2d().get_str(), step_pos);
						if(  abs( v->get_steps() - step_pos )>15  ) {
							// not where it should be => realign
							realign_position = true;
							dbg->warning( "convoi_t::finish_rd()", "convoi (%s) is broken => realign", get_name() );
						}
					}
					step_pos -= v->get_desc()->get_length_in_steps();
					drive_pos = v->get_pos();
				}
			}
		}
DBG_MESSAGE("convoi_t::finish_rd()","next_stop_index=%d", next_stop_index );

		linehandle_t new_line  = line;
		if(  !new_line.is_bound()  ) {
			// if there is a line with id=0 in the savegame try to assign cnv to this line
			new_line = get_owner()->simlinemgmt.get_line_with_id_zero();
		}
		if(  new_line.is_bound()  ) {
			if (  !schedule->matches( welt, new_line->get_schedule() )  ) {
				// 101 version produced broken line ids => we have to find our line the hard way ...
				vector_tpl<linehandle_t> lines;
				get_owner()->simlinemgmt.get_lines(schedule->get_type(), &lines);
				new_line = linehandle_t();
				FOR(vector_tpl<linehandle_t>, const l, lines) {
					if(  schedule->matches( welt, l->get_schedule() )  ) {
						// if a line is assigned, set line!
						new_line = l;
						break;
					}
				}
			}
			// now the line should match our schedule or else ...
			if(new_line.is_bound()) {
				line = new_line;
				line->add_convoy(self);
				DBG_DEBUG("convoi_t::finish_rd()","%s registers for %d", name_and_id, line.get_id());
			}
			else {
				line = linehandle_t();
			}
		}
	}
	else {
		// no vehicles in this convoi?!?
		dbg->error( "convoi_t::finish_rd()","No vehicles in Convoi %i: will be destroyed!", self.get_id() );
		destroy();
		return;
	}
	// put convoi again right on track?
	if(realign_position  &&  anz_vehikel>1) {
		// display just a warning
		dbg->warning("convoi_t::finish_rd()","cnv %i is currently too long.",self.get_id());

		if (route.empty()) {
			// realigning needs a route
			state = NO_ROUTE;
			owner->report_vehicle_problem( self, koord3d::invalid );
			dbg->error( "convoi_t::finish_rd()", "No valid route, but needs realignment at (%s)!", fahr[0]->get_pos().get_str() );
		}
		else {
			// since start may have been changed
			uint16 start_index = max(1,fahr[anz_vehikel-1]->get_route_index())-1;
			if (start_index > route.get_count()) {
				dbg->error( "convoi_t::finish_rd()", "Routeindex of last vehicle of (%s) too large!", get_name() );
				start_index = 0;
			}

			uint32 train_length = move_to(start_index) + 1;
			const koord3d last_start = fahr[0]->get_pos();

			// now advance all convoi until it is completely on the track
			fahr[0]->set_leading(false); // switches off signal checks ...
			for(unsigned i=0; i<anz_vehikel; i++) {
				vehicle_t* v = fahr[i];

				v->get_smoke(false);
				fahr[i]->do_drive( (VEHICLE_STEPS_PER_CARUNIT*train_length)<<YARDS_PER_VEHICLE_STEP_SHIFT );
				train_length -= v->get_desc()->get_length();
				v->get_smoke(true);

				// eventually reserve this again
				grund_t *gr=welt->lookup(v->get_pos());
				// airplanes may have no ground ...
				if (schiene_t* const sch0 = obj_cast<schiene_t>(gr->get_weg(fahr[i]->get_waytype()))) {
					sch0->reserve(self,ribi_t::none);
				}
			}
			fahr[0]->set_leading(true);
			if(  state != INITIAL  &&  state != EDIT_SCHEDULE  &&  fahr[0]->get_pos() != last_start  ) {
				state = WAITING_FOR_CLEARANCE;
			}
		}
	}
	if(  state!=INITIAL  ) {
		// fork: the tiles a long vehicle reaches over, the vehicles reserved only their own
		reserve_train_tiles();
	}
	if(  state==LOADING  ) {
		// the fully the shorter => register again as older convoi
		wait_lock = 2000-min(loading_level,100)*20;
	}
	// when saving with open window, this can happen
	if(  state==EDIT_SCHEDULE  ) {
		if (env_t::networkmode) {
			wait_lock = 30000; // 60s to drive on, if the client in question had left
		}
		schedule->finish_editing();
	}
	// remove wrong freight
	check_freight();
	// some convois had wrong old direction in them
	if(  state<DRIVING  ||  state==LOADING  ) {
		alte_richtung = fahr[0]->get_direction();
	}
	// if lineless convoy -> register itself with stops
	if(  !line.is_bound()  ) {
		register_stops();
	}

	// fork: the track claimed at the next station of a single-track section
	reserve_claim();
	if(  !claim_path.empty()  ) {
		// (saves from before entry signal aspects show red there otherwise)
		rail_vehicle_t::update_boundary_aspect( claim_path[0] );
	}

	calc_speedbonus_kmh();
}


// since now convoi states go via tool_t
void convoi_t::call_convoi_tool( const char function, const char *extra ) const
{
	tool_t *tmp_tool = create_tool( TOOL_CHANGE_CONVOI | SIMPLE_TOOL );
	cbuffer_t param;
	param.printf("%c,%u", function, self.get_id());
	if(  extra  &&  *extra  ) {
		param.printf(",%s", extra);
	}
	tmp_tool->set_default_param(param);
	welt->set_tool( tmp_tool, get_owner() );
	// since init always returns false, it is safe to delete immediately
	delete tmp_tool;
}


void convoi_t::rotate90( const sint16 y_size )
{
	record_pos.rotate90( y_size );
	home_depot.rotate90( y_size );
	route.rotate90( y_size );
	if(  schedule_target!=koord3d::invalid  ) {
		schedule_target.rotate90( y_size );
	}
	if(schedule) {
		schedule->rotate90( y_size );
	}
	// fork: the bay at a bus layover too (the table of owners is rebuilt in restore_layover_bays)
	if(  layover_pos!=koord3d::invalid  ) {
		layover_pos.rotate90( y_size );
	}
	for(  uint32 i=0;  i<layover_tiles.get_count();  i++  ) {
		layover_tiles[i].rotate90( y_size );
	}
	// fork: the claimed track turns with the map
	for(  uint32 i=0;  i<claim_path.get_count();  i++  ) {
		claim_path[i].rotate90( y_size );
	}
	if(  claim_stop!=koord3d::invalid  ) {
		claim_stop.rotate90( y_size );
	}
	if(  section_wait_boundary!=koord3d::invalid  ) {
		section_wait_boundary.rotate90( y_size );
	}
	if(  section_wait_from!=koord3d::invalid  ) {
		section_wait_from.rotate90( y_size );
	}
	if(  section_wait_tile!=koord3d::invalid  ) {
		section_wait_tile.rotate90( y_size );
	}
	if(  in_section()  ) {
		section_from.rotate90( y_size );
		section_to.rotate90( y_size );
	}
	for(  int i=0;  i<get_own_vehicle_count();  i++  ) {
		fahr[i]->rotate90_freight_destinations( y_size );
	}
	for(  uint32 i=0;  i<uncouple_span.get_count();  i++  ) {
		uncouple_span[i].rotate90( y_size );
	}
	// eventually correct freight destinations (and remove all stale freight)
	check_freight();
}


/**
 * Return the convoi position.
 * @return Convoi position
 */
koord3d convoi_t::get_pos() const
{
	if(anz_vehikel > 0 && fahr[0]) {
		return state==INITIAL ? home_depot : fahr[0]->get_pos();
	}
	else {
		return koord3d::invalid;
	}
}


/**
 * Fork: skips every "(number) " in front of a name. That is how the id is shown, so it is never part
 * of the name (older games kept one when the shown name of another convoi was pasted in).
 */
static const char *skip_shown_ids(const char *name)
{
	while(  name[0]=='('  ) {
		const char *p = name+1;
		while(  *p>='0'  &&  *p<='9'  ) {
			p++;
		}
		if(  p==name+1  ||  p[0]!=')'  ||  p[1]!=' '  ||  p[2]==0  ) {
			break;
		}
		name = p+2;
	}
	return name;
}


/**
 * Sets the name. Creates a copy of name.
 */
void convoi_t::set_name(const char *name, bool translate)
{
	char old_name[128];
	tstrncpy( old_name, get_internal_name(), lengthof(old_name) );

	char buf[128];
	if(  translate  ) {
		tstrncpy( buf, translator::translate(name, welt->get_settings().get_name_language_id()), lengthof(buf) );
	}
	else {
		tstrncpy( buf, name, lengthof(buf) );
	}
	name_offset = 0;
	tstrncpy( name_and_id, skip_shown_ids(buf), 128 );

	// fork: the id is shown only while another convoi of the owner has the same name
	if(  owner  ) {
		refresh_name_ids( owner, old_name );
		refresh_name_ids( owner, get_internal_name() );
	}
	notify_name_changed();
}


void convoi_t::show_name_id( bool show )
{
	if(  show == (name_offset>0)  ) {
		return;
	}
	char buf[lengthof(name_and_id)];
	if(  show  ) {
		const int offset = sprintf( buf, "(%i) ", self.get_id() );
		tstrncpy( buf+offset, get_internal_name(), lengthof(buf)-offset );
		name_offset = offset;
	}
	else {
		tstrncpy( buf, get_internal_name(), lengthof(buf) );
		name_offset = 0;
	}
	tstrncpy( name_and_id, buf, lengthof(name_and_id) );
	notify_name_changed();
}


void convoi_t::refresh_name_ids( const player_t *owner, const char *internal_name )
{
	if(  welt->is_destroying()  ) {
		return;
	}
	// the name may belong to one of the convois changed below
	char name[128];
	tstrncpy( name, internal_name, lengthof(name) );
	vector_tpl<convoi_t *> same;
	FOR( vector_tpl<convoihandle_t>, const cnv, welt->convoys() ) {
		if(  cnv->get_owner()==owner  &&  strcmp( cnv->get_internal_name(), name )==0  ) {
			same.append( cnv.get_rep() );
		}
	}
	FOR( vector_tpl<convoi_t *>, const cnv, same ) {
		cnv->show_name_id( same.get_count()>1 );
	}
}


void convoi_t::refresh_all_name_ids()
{
	// one pass per owner: count each name, then show the ids of those used more than once
	for(  int i=0;  i<MAX_PLAYER_COUNT;  i++  ) {
		const player_t *const player = welt->get_player(i);
		if(  !player  ) {
			continue;
		}
		stringhashtable_tpl<uint32> count;
		FOR( vector_tpl<convoihandle_t>, const cnv, welt->convoys() ) {
			if(  cnv->get_owner()==player  ) {
				uint32 *const n = count.access( cnv->get_internal_name() );
				if(  n  ) {
					(*n)++;
				}
				else {
					count.put( cnv->get_internal_name(), 1 );
				}
			}
		}
		// the keys point into the names, so decide for all before changing any
		vector_tpl<convoi_t *> show, hide;
		FOR( vector_tpl<convoihandle_t>, const cnv, welt->convoys() ) {
			if(  cnv->get_owner()==player  ) {
				( *count.access( cnv->get_internal_name() ) > 1 ? show : hide ).append( cnv.get_rep() );
			}
		}
		FOR( vector_tpl<convoi_t *>, const cnv, show ) {
			cnv->show_name_id( true );
		}
		FOR( vector_tpl<convoi_t *>, const cnv, hide ) {
			cnv->show_name_id( false );
		}
	}
}


// fork: a circle of vehicles waiting for each other, and since when it stands like this
struct deadlock_record_t {
	uint64 key;  // hash of the members and their tiles
	uint32 since;
	uint32 warned_at;  // last warning
	bool warned;
	bool seen;
};
static vector_tpl<deadlock_record_t> deadlock_records;
static uint32 deadlock_last_check = 0;
static bool deadlock_checked = false;
// tiles of the circles warned about and still there: a circle touching one is the same jam
struct deadlock_tile_t {
	koord3d pos;
	uint32 since;
	uint32 warned_at;
};
static vector_tpl<deadlock_tile_t> deadlock_warned_tiles;

// fork: one vehicle of the deadlock check, a convoy or a city car in the way of road convoys
struct deadlock_node_t {
	convoihandle_t cnv;
	const private_car_t *car;
};


void convoi_t::reset_deadlock_check()
{
	deadlock_records.clear();
	deadlock_warned_tiles.clear();
	deadlock_checked = false;
}


static bool is_waiting_state(const convoi_t *c)
{
	const int state = c->get_state();
	return state==convoi_t::WAITING_FOR_CLEARANCE  ||  state==convoi_t::WAITING_FOR_CLEARANCE_ONE_MONTH  ||  state==convoi_t::WAITING_FOR_CLEARANCE_TWO_MONTHS
		||  state==convoi_t::CAN_START  ||  state==convoi_t::CAN_START_ONE_MONTH  ||  state==convoi_t::CAN_START_TWO_MONTHS;
}


void convoi_t::check_deadlocks()
{
	const uint32 now = welt->get_ticks();
	uint32 interval = (uint32)welt->calendar_minutes_to_ticks( 5 );
	uint32 limit = (uint32)welt->calendar_minutes_to_ticks( 30 );
	if(  interval==0  ) {
		// no calendar
		interval = welt->ticks_per_world_month >> 6;
		limit = welt->ticks_per_world_month >> 4;
	}
	if(  deadlock_checked  &&  (uint32)(now - deadlock_last_check) < interval  ) {
		return;
	}
	deadlock_checked = true;
	deadlock_last_check = now;

	// each node points at the node in its way (next), or -1
	vector_tpl<deadlock_node_t> nodes;
	vector_tpl<sint32> next;

	// rail convoys waiting for a reservation, also at the platform signals, station boundaries and
	// block posts of single-track lines; not for a train to let through or a passing train, which time
	// out. A train at a station boundary waiting to enter (ENTRY) counts: the throat or its claimed track
	// may be held by a train that waits for it (Vršovice: a passing train's claim ran out of the station
	// past a track without a P, and a train stopping on that track waited for the line the first one
	// stood on); one waiting there for its partner running in points at that partner, which is no node
	inthashtable_tpl<uint16, uint32> rail_node_of;
	FOR( vector_tpl<convoihandle_t>, const cnv, welt->convoys() ) {
		const convoi_t *c = cnv.get_rep();
		if(  !is_waiting_state( c )  ||  c->get_vehicle_count()==0  ) {
			continue;
		}
		const waytype_t wt = c->front()->get_waytype();
		if(  wt!=track_wt  &&  wt!=monorail_wt  &&  wt!=maglev_wt  &&  wt!=narrowgauge_wt  ) {
			continue;
		}
		const uint8 sw = c->section_wait;
		if(  sw==SECTION_WAIT_YIELD  ||  sw==SECTION_WAIT_HOLD  ||  c->passing_hold_for.is_bound()  ||  c->section_hold_for.is_bound()  ) {
			continue;
		}
		rail_node_of.put( cnv.get_id(), nodes.get_count() );
		deadlock_node_t n;
		n.cnv = cnv;
		n.car = NULL;
		nodes.append( n );
	}
	// a rail convoy waits for the convoy holding the first tile ahead it has not reserved; one waiting
	// for a track at a station for every train on its tracks (all_of: index into all_members, or -1)
	const uint32 rail_count = nodes.get_count();
	vector_tpl<sint32> all_of( rail_count );
	vector_tpl<uint32> all_members;
	vector_tpl<uint32> all_count( rail_count );
	for(  uint32 i=0;  i<rail_count;  i++  ) {
		const convoihandle_t cnv = nodes[i].cnv;
		sint32 blocker = -1;
		all_of.append( -1 );
		all_count.append( 0 );
		const uint8 sw = cnv->section_wait;
		if(  (sw==SECTION_WAIT_TRACK  ||  sw==SECTION_WAIT_LAST_TRACK)  &&  cnv->section_wait_halt.is_bound()  ) {
			// a track there gets free only when one of them leaves
			vector_tpl<convoihandle_t> on_tracks;
			rail_vehicle_t::get_station_occupants( cnv->section_wait_halt, cnv->front()->get_waytype(), cnv->front()->get_desc()->get_waytype(), on_tracks );
			on_tracks.remove( cnv );
			bool all_wait = !on_tracks.empty();
			const uint32 first = all_members.get_count();
			FOR( vector_tpl<convoihandle_t>, const c, on_tracks ) {
				const uint32 *idx = rail_node_of.access( c.get_id() );
				if(  idx==NULL  ) {
					all_wait = false;
					break;
				}
				all_members.append( *idx );
			}
			if(  all_wait  ) {
				all_of[i] = first;
				all_count[i] = all_members.get_count() - first;
				blocker = all_members[first];
			}
			else {
				while(  all_members.get_count() > first  ) {
					all_members.pop_back();
				}
			}
			next.append( blocker );
			continue;
		}
		if(  sw==SECTION_WAIT_LINE  &&  cnv->section_wait_tile!=koord3d::invalid  ) {
			// the tile that keeps it off the single-track line
			const grund_t *gr = welt->lookup( cnv->section_wait_tile );
			const schiene_t *sch = gr ? (const schiene_t *)gr->get_weg( cnv->front()->get_waytype() ) : NULL;
			const convoihandle_t res = sch ? sch->get_reserved_convoi() : convoihandle_t();
			if(  res.is_bound()  &&  res!=cnv  ) {
				const uint32 *idx = rail_node_of.access( res.get_id() );
				next.append( idx ? (sint32)*idx : -1 );
				continue;
			}
		}
		const vehicle_t *front = cnv->front();
		const route_t *route = cnv->get_route();
		uint32 signals = 0;
		for(  uint32 k = front->get_route_index();  k < route->get_count()  &&  k < (uint32)front->get_route_index() + 256;  k++  ) {
			const grund_t *gr = welt->lookup( route->at(k) );
			const schiene_t *sch = gr ? (const schiene_t *)gr->get_weg( front->get_waytype() ) : NULL;
			if(  !sch  ) {
				break;
			}
			const convoihandle_t res = sch->get_reserved_convoi();
			if(  res.is_bound()  &&  res!=cnv  ) {
				const uint32 *idx = rail_node_of.access( res.get_id() );
				blocker = idx ? (sint32)*idx : -1;
				break;
			}
			// the reservation that failed ends at the next signal
			if(  res!=cnv  &&  sch->has_signal()  &&  ++signals >= 2  ) {
				break;
			}
		}
		next.append( blocker );
	}

	// road convoys waiting for a vehicle in their way (overtaker_t::get_blocked_by), and the
	// standing convoys and city cars in front of them, found by following the vehicles in the way
	ptrhashtable_tpl<const overtaker_t *, uint32> road_node_of;
	FOR( vector_tpl<convoihandle_t>, const cnv, welt->convoys() ) {
		if(  is_waiting_state( cnv.get_rep() )  &&  cnv->get_vehicle_count()>0  &&  cnv->front()->get_waytype()==road_wt  ) {
			road_node_of.put( cnv.get_rep(), nodes.get_count() );
			deadlock_node_t n;
			n.cnv = cnv;
			n.car = NULL;
			nodes.append( n );
		}
	}
	for(  uint32 i=rail_count;  i<nodes.get_count();  i++  ) {
		const overtaker_t *self = nodes[i].cnv.is_bound() ? (const overtaker_t *)nodes[i].cnv.get_rep() : (const overtaker_t *)nodes[i].car;
		sint32 blocker = -1;
		const grund_t *gr = self->get_blocked_by() ? welt->lookup( self->get_blocked_by_pos() ) : NULL;
		for(  uint8 k=0;  gr  &&  k<gr->get_top();  k++  ) {
			if(  gr->obj_bei(k)!=self->get_blocked_by()  ) {
				continue;
			}
			// still on that tile, so still a live vehicle: is it standing too?
			deadlock_node_t n;
			n.car = NULL;
			const overtaker_t *other = NULL;
			if(  const road_vehicle_t *v = obj_cast<road_vehicle_t>( gr->obj_bei(k) )  ) {
				if(  v->get_convoi()  &&  is_waiting_state( v->get_convoi() )  ) {
					n.cnv = v->get_convoi()->self;
					other = v->get_convoi();
				}
			}
			else if(  const private_car_t *car = obj_cast<private_car_t>( gr->obj_bei(k) )  ) {
				if(  car->get_current_speed()==0  ) {
					n.car = car;
					other = car;
				}
			}
			if(  other  &&  other!=self  ) {
				if(  const uint32 *idx = road_node_of.access( other )  ) {
					blocker = *idx;
				}
				else {
					blocker = nodes.get_count();
					road_node_of.put( other, nodes.get_count() );
					nodes.append( n );
				}
			}
			break;
		}
		next.append( blocker );
	}
	if(  nodes.empty()  &&  deadlock_records.empty()  ) {
		return;
	}

	// one blocker each: follow the chains, a chain running into itself is a circle
	vector_tpl<uint8> visit( nodes.get_count() );   // 0 new, 1 on the current chain, 2 done
	vector_tpl<sint32> circle_of( nodes.get_count() );  // circle a vehicle waits on, or -1
	for(  uint32 i=0;  i<nodes.get_count();  i++  ) {
		visit.append( 0 );
		circle_of.append( -1 );
	}
	vector_tpl<uint32> circle_members;  // all circles one after the other
	vector_tpl<uint32> circle_begin;    // where each starts in circle_members
	vector_tpl<uint32> chain;
	for(  uint32 start=0;  start<nodes.get_count();  start++  ) {
		chain.clear();
		sint32 n = start;
		while(  n>=0  &&  visit[n]==0  ) {
			visit[n] = 1;
			chain.append( n );
			n = next[n];
		}
		sint32 circle = -1;
		if(  n>=0  &&  visit[n]==1  ) {
			// a new circle from n on
			circle = circle_begin.get_count();
			circle_begin.append( circle_members.get_count() );
			for(  uint32 k = chain.index_of( (uint32)n );  k<chain.get_count();  k++  ) {
				circle_members.append( chain[k] );
			}
		}
		else if(  n>=0  ) {
			circle = circle_of[n];
		}
		FOR( vector_tpl<uint32>, const k, chain ) {
			visit[k] = 2;
			circle_of[k] = circle;
		}
	}

	FOR( vector_tpl<deadlock_record_t>, &rec, deadlock_records ) {
		rec.seen = false;
	}
	// while a jam stays, it is warned about again every hour (1/8 month without the calendar)
	uint32 repeat = (uint32)welt->calendar_minutes_to_ticks( 60 );
	if(  repeat==0  ) {
		repeat = welt->ticks_per_world_month >> 3;
	}
	vector_tpl<deadlock_tile_t> warned_tiles;
	for(  uint32 c=0;  c<circle_begin.get_count();  c++  ) {
		const uint32 begin = circle_begin[c];
		const uint32 end = c+1<circle_begin.get_count() ? circle_begin[c+1] : circle_members.get_count();
		// a train waiting for a track at a station is stuck only when every train on its tracks is
		bool stuck = true;
		for(  uint32 a=begin;  stuck  &&  a<end;  a++  ) {
			const uint32 m = circle_members[a];
			if(  m<rail_count  &&  all_of[m]>=0  ) {
				for(  uint32 k=0;  stuck  &&  k<all_count[m];  k++  ) {
					stuck = circle_of[ all_members[ all_of[m]+k ] ]>=0;
				}
			}
		}
		if(  !stuck  ) {
			continue;
		}
		// the same tiles as at the last check: the same circle (by tile, not by vehicle, since
		// buses coming in against the flow may take the place of a stuck one on a stop tile)
		vector_tpl<koord3d> tiles( end - begin );
		for(  uint32 a=begin;  a<end;  a++  ) {
			const deadlock_node_t &m = nodes[circle_members[a]];
			tiles.append( m.cnv.is_bound() ? m.cnv->front()->get_pos() : m.car->get_pos() );
		}
		for(  uint32 a=0;  a<tiles.get_count();  a++  ) {
			for(  uint32 b=a+1;  b<tiles.get_count();  b++  ) {
				const koord3d &pa = tiles[a], &pb = tiles[b];
				if(  pb.x<pa.x  ||  (pb.x==pa.x  &&  (pb.y<pa.y  ||  (pb.y==pa.y  &&  pb.z<pa.z)))  ) {
					const koord3d t = tiles[a];
					tiles[a] = tiles[b];
					tiles[b] = t;
				}
			}
		}
		uint64 key = 14695981039346656037ull;
		FOR( vector_tpl<koord3d>, const &p, tiles ) {
			const uint64 values[3] = { (uint64)(sint64)p.x, (uint64)(sint64)p.y, (uint64)(sint64)p.z };
			for(  int v=0;  v<3;  v++  ) {
				key = (key ^ values[v]) * 1099511628211ull;
			}
		}
		deadlock_record_t *rec = NULL;
		FOR( vector_tpl<deadlock_record_t>, &r, deadlock_records ) {
			if(  !r.seen  &&  r.key==key  ) {
				rec = &r;
				break;
			}
		}
		if(  !rec  ) {
			deadlock_record_t fresh;
			fresh.key = key;
			fresh.since = now;
			fresh.warned = false;
			fresh.warned_at = 0;
			deadlock_records.append( fresh );
			rec = &deadlock_records.back();
		}
		rec->seen = true;
		if(  !rec->warned  ) {
			// part of a jam already warned about (a stuck vehicle at its edge replaced by another):
			// it keeps that jam's times
			FOR( vector_tpl<koord3d>, const &p, tiles ) {
				FOR( vector_tpl<deadlock_tile_t>, const &t, deadlock_warned_tiles ) {
					if(  t.pos==p  ) {
						rec->warned = true;
						rec->since = t.since;
						rec->warned_at = t.warned_at;
						break;
					}
				}
				if(  rec->warned  ) {
					break;
				}
			}
		}
		const bool again = rec->warned  &&  (uint32)(now - rec->warned_at) >= repeat;
		const bool warn = again  ||  (!rec->warned  &&  (uint32)(now - rec->since) >= limit);
		if(  warn  ) {
			rec->warned = true;
			rec->warned_at = now;
		}
		if(  rec->warned  ) {
			FOR( vector_tpl<koord3d>, const &p, tiles ) {
				bool known = false;
				FOR( vector_tpl<deadlock_tile_t>, const &t, warned_tiles ) {
					known |= t.pos==p;
				}
				if(  !known  ) {
					deadlock_tile_t t;
					t.pos = p;
					t.since = rec->since;
					t.warned_at = rec->warned_at;
					warned_tiles.append( t );
				}
			}
		}
		if(  !warn  ) {
			continue;
		}

		// convoys stuck behind the circle; the message goes to the owner of a convoy in it or behind it
		uint32 behind = 0;
		convoihandle_t owner_cnv;
		for(  uint32 i=0;  i<nodes.get_count();  i++  ) {
			if(  circle_of[i]==(sint32)c  &&  nodes[i].cnv.is_bound()  ) {
				behind++;
				if(  !owner_cnv.is_bound()  ) {
					owner_cnv = nodes[i].cnv;
				}
			}
		}
		koord pos = koord::invalid;
		uint32 in_circle = 0;
		bool trams = true;
		bool road = false;
		cbuffer_t list;
		for(  uint32 a=begin;  a<end;  a++  ) {
			const deadlock_node_t &m = nodes[circle_members[a]];
			if(  m.cnv.is_bound()  ) {
				in_circle++;
				trams &= m.cnv->front()->get_desc()->get_waytype()==tram_wt;
				road |= m.cnv->front()->get_waytype()==road_wt;
				list.printf( " [%u %s at %s]", m.cnv.get_id(), m.cnv->get_name(), m.cnv->front()->get_pos().get_str() );
				if(  pos==koord::invalid  ) {
					pos = m.cnv->front()->get_pos().get_2d();
					owner_cnv = m.cnv;
				}
			}
			else {
				trams = false;
				road = true;
				list.printf( " [city car at %s]", m.car->get_pos().get_str() );
			}
		}
		behind -= in_circle;
		if(  pos==koord::invalid  ) {
			// city cars only, with our convoys stuck behind them
			pos = nodes[circle_members[begin]].car->get_pos().get_2d();
		}
		const char *text = road ? "Deadlock in %s: %i road vehicles wait for each other in a circle and cannot move." :
			trams ? "Deadlock in %s: %i trams wait for each other in a circle and cannot move." :
			"Deadlock in %s: %i trains wait for each other in a circle and cannot move.";
		const stadt_t *city = welt->find_nearest_city( pos );
		const koord3d first_tile = tiles[0];
		cbuffer_t buf;
		buf.printf( translator::translate( text ), city ? city->get_name() : first_tile.get_str(), (int)(end - begin) );
		if(  behind>0  ) {
			buf.append( " " );
			buf.printf( translator::translate( "%i more are stuck behind them." ), (int)behind );
		}
		if(  again  &&  welt->has_calendar()  ) {
			// since about when the circle closed (it is first seen up to 5 minutes later)
			const sint64 per_minute = welt->calendar_minutes_to_ticks( 1 );
			const sint64 minutes = per_minute>0 ? (sint64)(uint32)(now - rec->since) / per_minute : 0;
			char time[32];
			sprintf( time, "%ih%02i", (int)(minutes / 60), (int)(minutes % 60) );
			buf.append( " " );
			buf.printf( translator::translate( "Still stuck after %s." ), time );
		}
		dbg->warning( "convoi_t::check_deadlocks()", "%s circle:%s", (const char *)buf, (const char *)list );
		welt->get_message()->add_message( buf, pos, message_t::warnings, PLAYER_FLAG|owner_cnv->get_owner()->get_player_nr(), owner_cnv->front()->get_base_image() );
	}
	deadlock_warned_tiles.clear();
	FOR( vector_tpl<deadlock_tile_t>, const &t, warned_tiles ) {
		deadlock_warned_tiles.append( t );
	}
	// a circle that broke up may form again and is warned about again
	for(  uint32 i=deadlock_records.get_count();  i-- > 0;  ) {
		if(  !deadlock_records[i].seen  ) {
			deadlock_records.remove_at( i );
		}
	}
}


void convoi_t::notify_name_changed()
{
	if(  !self.is_bound()  ) {
		return;
	}
	// now tell the windows that we were renamed
	convoi_info_t *info = dynamic_cast<convoi_info_t*>(win_get_magic( magic_convoi_info+self.get_id()));
	if (info) {
		info->update_data();
	}
	if(  in_depot()  ) {
		const grund_t *const ground = welt->lookup( get_home_depot() );
		if(  ground  ) {
			const depot_t *const depot = ground->get_depot();
			if(  depot  ) {
				depot_frame_t *const frame = dynamic_cast<depot_frame_t *>( win_get_magic( (ptrdiff_t)depot ) );
				if(  frame  ) {
					frame->update_data();
				}
			}
		}
	}
}


// length of convoi (16 is one tile)
uint32 convoi_t::get_length() const
{
	uint32 len = 0;
	for( uint8 i=0; i<anz_vehikel; i++ ) {
		len += fahr[i]->get_desc()->get_length();
	}
	return len;
}


/**
 * convoi add their running cost for traveling one tile
 */
void convoi_t::add_running_cost( const weg_t *weg )
{
	if(  is_coupled_primary()  ) {
		// fork, coupling: the vehicles of the joined train cost its line
		sint32 coupled_costs = 0;
		for(  uint8 i=coupled_first;  i<anz_vehikel;  i++  ) {
			if(  !fahr[i]->is_idle()  ) {
				coupled_costs -= fahr[i]->get_desc()->get_running_cost();
			}
		}
		convoi_t *c = coupled_convoi.get_rep();
		c->jahresgewinn += coupled_costs;
		c->book( coupled_costs, CONVOI_OPERATIONS );
		c->book( coupled_costs, CONVOI_PROFIT );
		c->book( 1, CONVOI_DISTANCE );
		c->total_distance_traveled ++;
		get_owner()->book_running_costs( coupled_costs, get_schedule()->get_waytype() );
		if(  weg  &&  weg->get_owner()!=get_owner()  &&  weg->get_owner()!=NULL  ) {
			// its share of the toll on a foreign way that depends on running costs
			// (the maintenance share is paid once, by us, for the whole train)
			const sint32 toll = -(coupled_costs*welt->get_settings().get_way_toll_runningcost_percentage())/100l;
			weg->get_owner()->book_toll_received( toll, get_schedule()->get_waytype() );
			get_owner()->book_toll_paid( -toll, get_schedule()->get_waytype() );
			c->book( -toll, CONVOI_WAYTOLL );
			c->book( -toll, CONVOI_PROFIT );
		}
		// the rest is ours
		const sint32 all_costs = sum_running_costs;
		const uint32 speed_sum_before = sum_speed_limit;
		sum_running_costs -= coupled_costs;
		add_running_cost_own( weg );
		sum_running_costs = all_costs;
		// the joined train ran this tile at the same speed (average speed statistics)
		c->distance_since_last_stop ++;
		c->sum_speed_limit += sum_speed_limit - speed_sum_before;
		return;
	}
	add_running_cost_own( weg );
}


void convoi_t::add_running_cost_own( const weg_t *weg )
{
	jahresgewinn += sum_running_costs;

	if(  weg  &&  weg->get_owner()!=get_owner()  &&  weg->get_owner()!=NULL  ) {
		// running on non-public way costs toll (since running costs are positive => invert)
		sint32 toll = -(sum_running_costs*welt->get_settings().get_way_toll_runningcost_percentage())/100l;
		if(  welt->get_settings().get_way_toll_waycost_percentage()  ) {
			if(  weg->is_electrified()  &&  draws_electricity()  ) {
				// toll for using electricity
				grund_t *gr = welt->lookup(weg->get_pos());
				for(  int i=1;  i<gr->get_top();  i++  ) {
					obj_t *d=gr->obj_bei(i);
					if(  wayobj_t const* const wo = obj_cast<wayobj_t>(d)  )  {
						if(  wo->get_waytype()==weg->get_waytype()  ) {
							toll += (wo->get_desc()->get_maintenance()*welt->get_settings().get_way_toll_waycost_percentage())/100l;
							break;
						}
					}
				}
			}
			// now add normal way toll be maintenance
			toll += (weg->get_desc()->get_maintenance()*welt->get_settings().get_way_toll_waycost_percentage())/100l;
		}
		weg->get_owner()->book_toll_received( toll, get_schedule()->get_waytype() );
		get_owner()->book_toll_paid(         -toll, get_schedule()->get_waytype() );
		book( -toll, CONVOI_WAYTOLL);
		book( -toll, CONVOI_PROFIT);

	}
	get_owner()->book_running_costs( sum_running_costs, get_schedule()->get_waytype());

	book( sum_running_costs, CONVOI_OPERATIONS );
	book( sum_running_costs, CONVOI_PROFIT );

	total_distance_traveled ++;
	distance_since_last_stop++;

	sint32 tile_speed = min( min_top_speed, speed_limit );
	if(  traction_mixed  ) {
		// fork: the engines that pull here may not reach their top speed with this load (diesel off wires)
		tile_speed = min( tile_speed, traction_off_wire ? traction_power_speed_off_wire : traction_power_speed_under_wire );
	}
	sum_speed_limit += speed_to_kmh( tile_speed );
	book( 1, CONVOI_DISTANCE );
}


/**
 * Returns residual power given power, weight, and current speed.
 * @param speed (in internal speed unit)
 * @param total_power sum of power times gear (see calculation of sum_gear_and_power)
 * @param friction_weight weight including friction of the convoy
 * @param total_weight weight of the convoy
 * @returns residual power
 */
static inline sint32 res_power(sint64 speed, sint32 total_power, sint64 friction_weight, sint64 total_weight)
{
	sint32 res = total_power - (sint32)( ( (sint64)speed * ( (friction_weight * (sint64)speed ) / 3125ll + 1ll) ) / 2048ll + (total_weight * 64ll) / 1000ll);
	return res;
}

/* Calculates (and sets) new akt_speed
 * needed for driving, entering and leaving a depot)
 */
void convoi_t::calc_acceleration(uint32 delta_t)
{

	if(  !recalc_data  &&  !recalc_speed_limit  &&  !recalc_data_front  &&  (
		(sum_friction_weight == sum_gesamtweight  &&  akt_speed_soll <= akt_speed  &&  akt_speed_soll+24 >= akt_speed)  ||
		(sum_friction_weight > sum_gesamtweight  &&  akt_speed_soll == akt_speed)  )
		) {
		// at max speed => go with max speed and finish calculation here
		// at slopes/curves, only do this if there is absolutely now change
		akt_speed = akt_speed_soll;
		return;
	}

	// only compute this if a vehicle in the convoi hopped
	if(  recalc_data  ||  recalc_speed_limit  ) {
		// calculate total friction and lowest speed limit
		const vehicle_t* v = front();
		speed_limit = min( min_top_speed, v->get_speed_limit() );
		if (recalc_data) {
			sum_gesamtweight   = v->get_total_weight();
			sum_friction_weight = v->get_frictionfactor() * sum_gesamtweight;
		}

		for(  unsigned i=1; i<anz_vehikel; i++  ) {
			const vehicle_t* v = fahr[i];
			speed_limit = min( speed_limit, v->get_speed_limit() );

			if (recalc_data) {
				int total_vehicle_weight = v->get_total_weight();
				sum_friction_weight += v->get_frictionfactor() * total_vehicle_weight;
				sum_gesamtweight += total_vehicle_weight;
			}
		}
		recalc_data = recalc_speed_limit = false;
		akt_speed_soll = min( speed_limit, brake_speed_soll );
	}

	if(  recalc_data_front  ) {
		// brake at the end of stations/in front of signals and crossings
		const uint32 tiles_left = 1 + get_next_stop_index() - front()->get_route_index();
		brake_speed_soll = SPEED_UNLIMITED;
		if(  tiles_left < 4  ) {
			static sint32 brake_speed_countdown[4] = {
				kmh_to_speed(25),
				kmh_to_speed(50),
				kmh_to_speed(100),
				kmh_to_speed(200)
			};
			brake_speed_soll = brake_speed_countdown[tiles_left];
		}
		akt_speed_soll = min( speed_limit, brake_speed_soll );
		recalc_data_front = false;
	}

	// more pleasant and a little more "physical" model

	// try to simulate quadratic friction
	if(sum_gesamtweight != 0) {
		/*
		 * The parameter consist of two parts (optimized for good looking):
		 *  - every vehicle in a convoi has a the friction of its weight
		 *  - the dynamic friction is calculated that way, that v^2*weight*frictionfactor = 200 kW
		 *    This means that if a vehicle is loaded heavier and/or travels faster, less
		 *    power for acceleration is available.
		 *    since delta_t can have any value, we have to scale the step size by this value.
		 *    However, there is a quadratic friction term => if delta_t is too large the calculation may get weird results
		 *
		 * but for integer, we have to use the order below and calculate actually 64*deccel, like the sum_gear_and_power
		 * since akt_speed=10/128 km/h and we want 64*200kW=(100km/h)^2*100t, we must multiply by (128*2)/100
		 * But since the acceleration was too fast, we just decelerate 4x more => >>6 instead >>8
		 */
		//sint32 deccel = ( ( (akt_speed*sum_friction_weight)>>6 )*(akt_speed>>2) ) / 25 + (sum_gesamtweight*64); // this order is needed to prevent overflows!
		//sint32 deccel = (sint32)( ( (sint64)akt_speed * (sint64)sum_friction_weight * (sint64)akt_speed ) / (25ll*256ll) + sum_gesamtweight * 64ll) / 1000ll; // intermediate still overflows so sint64
		//sint32 deccel = (sint32)( ( (sint64)akt_speed * ( (sum_friction_weight * (sint64)akt_speed ) / 3125ll + 1ll) ) / 2048ll + (sum_gesamtweight * 64ll) / 1000ll);

		// note: result can overflow sint32 and double so we use sint64. Planes are ok.
		//sint32 delta_v =  (sint32)( ( (double)( (akt_speed>akt_speed_soll?0l:sum_gear_and_power) - deccel)*(double)delta_t)/(double)sum_gesamtweight);

		sint64 residual_power = res_power(akt_speed, akt_speed>akt_speed_soll? 0l : sum_gear_and_power, sum_friction_weight, sum_gesamtweight);

		// we normalize delta_t to 1/64th and check for speed limit */
		//sint32 delta_v = ( ( (akt_speed>akt_speed_soll?0l:sum_gear_and_power) - deccel) * delta_t)/sum_gesamtweight;
		sint64 delta_v = ( residual_power * (sint64)delta_t * 1000ll) / (sint64)sum_gesamtweight;

		// we need more accurate arithmetic, so we store the previous value
		delta_v += previous_delta_v;
		previous_delta_v = (uint16) (delta_v & 0x00000FFFll);
		// and finally calculate new speed
		akt_speed = max(akt_speed_soll>>4, akt_speed+(sint32)(delta_v>>12l) );
	}
	else {
		// very old vehicle ...
		akt_speed += 16;
	}

	// obey speed maximum with additional const brake ...
	if(akt_speed > akt_speed_soll) {
		if (akt_speed > akt_speed_soll + 24) {
			akt_speed -= 24;
			if(akt_speed > akt_speed_soll+kmh_to_speed(20)) {
				akt_speed = akt_speed_soll+kmh_to_speed(20);
			}
		}
		else {
			akt_speed = akt_speed_soll;
		}
	}

	// new record?
	if(akt_speed > max_record_speed) {
		max_record_speed = akt_speed;
		record_pos = fahr[0]->get_pos().get_2d();
	}
}


/**
 * Calculates maximal possible speed.
 * Uses iterative technique to take care of integer arithmetic.
 */
sint32 convoi_t::calc_max_speed(uint64 total_power, uint64 total_weight, sint32 speed_limit)
{
	// precision is 0.5 km/h
	const sint32 tol = kmh_to_speed(1)/2;
	// bisection to find max speed
	sint32 pl,pr,pm;
	sint64 sl,sr,sm;

	// test speed_limit
	sr = speed_limit;
	pr = res_power(sr, (sint32)total_power, total_weight, total_weight);
	if (pr >= 0) {
		return (sint32)sr; // convoy can travel at speed given by speed_limit
	}
	sl = 1;
	pl = res_power(sl, (sint32)total_power, total_weight, total_weight);
	if (pl <= 0) {
		return 0; // no power to move at all
	}

	// bisection algorithm to find speed for which residual power is zero
	while (sr - sl > tol) {
		sm = (sl + sr)/2;
		if (sm == sl) break;

		pm = res_power(sm, (sint32)total_power, total_weight, total_weight);

		if (((sint64)pl)*pm <= 0) {
			pr = pm;
			sr = sm;
		}
		else {
			pl = pm;
			sl = sm;
		}
	}
	return (sint32)sl;
}


int convoi_t::get_vehicle_at_length(uint16 length)
{
	int current_length = 0;
	for( int i=0;  i<anz_vehikel;  i++  ) {
		current_length += fahr[i]->get_desc()->get_length();
		if(length<current_length) {
			return i;
		}
	}
	return anz_vehikel;
}


// moves all vehicles of a convoi
sync_result convoi_t::sync_step(uint32 delta_t)
{
	// fork, timetable: standing after it got ready to leave adds to the delay
	if(  departure_pending  ) {
		if(  akt_speed == 0  ) {
			departure_standing += delta_t;
		}
		else if(  anz_vehikel > 0  &&  fahr[0]->get_waytype() != track_wt  &&  fahr[0]->get_waytype() != tram_wt
			&&  fahr[0]->get_waytype() != monorail_wt  &&  fahr[0]->get_waytype() != maglev_wt  &&  fahr[0]->get_waytype() != narrowgauge_wt  ) {
			// no signals to pass: it left once it moves
			finish_departure_delay();
		}
	}

	// still have to wait before next action?
	wait_lock -= delta_t;
	if(wait_lock > 0) {
		return SYNC_OK;
	}
	wait_lock = 0;

	switch(state) {
		case INITIAL:
			// in depot, should not be in sync list, remove
			return SYNC_REMOVE;

		case EDIT_SCHEDULE:
		case ROUTING_1:
		case DUMMY4:
		case DUMMY5:
		case NO_ROUTE:
		case CAN_START:
		case CAN_START_ONE_MONTH:
		case CAN_START_TWO_MONTHS:
			// this is an async task, see step()
			break;

		case ENTERING_DEPOT:
			break;

		case LEAVING_DEPOT:
			{
				// ok, so we will accelerate
				akt_speed_soll = max( akt_speed_soll, kmh_to_speed(30) );
				calc_acceleration(delta_t);
				sp_soll += (akt_speed*delta_t);

				// now actually move the units
				while(sp_soll>>12) {
					// Attempt to move one step.
					uint32 sp_hat = fahr[0]->do_drive(1<<YARDS_PER_VEHICLE_STEP_SHIFT);
					if(  sp_hat>0  ) {
						steps_driven++;
					}
					int v_nr = get_vehicle_at_length(steps_driven>>4);
					// stop when depot reached
					if (state==INITIAL) {
						return SYNC_REMOVE;
					}
					if (state==ROUTING_1) {
						break;
					}
					if(  v_nr==anz_vehikel  ) {
						// all are moving
						steps_driven = -1;
						state = DRIVING;
						return SYNC_OK;
					}
					else if(  sp_hat==0  ) {
						// something went wrong. wait for next sync_step()
						return SYNC_OK;
					}
					// now only the right numbers
					for(int i=1; i<=v_nr; i++) {
						fahr[i]->do_drive(sp_hat);
					}
					sp_soll -= sp_hat;
				}
				// smoke for the engines
				next_wolke += delta_t;
				if(next_wolke>500) {
					next_wolke = 0;
					for(int i=0;  i<anz_vehikel;  i++  ) {
						fahr[i]->make_smoke();
					}
				}
			}
			break; // LEAVING_DEPOT

		case DRIVING:
			{
				calc_acceleration(delta_t);

				// now actually move the units
				sp_soll += (akt_speed*delta_t);
				uint32 sp_hat = fahr[0]->do_drive(sp_soll);
				// stop when depot reached ...
				if(state==INITIAL) {
					return SYNC_REMOVE;
				}
				// now move the rest (so all vehikel are moving synchronously)
				for(unsigned i=1; i<anz_vehikel; i++) {
					fahr[i]->do_drive(sp_hat);
				}
				// maybe we have been stopped by something => avoid wide jumps
				sp_soll = (sp_soll-sp_hat) & 0x0FFF;

				// smoke for the engines
				next_wolke += delta_t;
				if(next_wolke>500) {
					next_wolke = 0;
					for(int i=0;  i<anz_vehikel;  i++  ) {
						fahr[i]->make_smoke();
					}
				}
			}
			break; // DRIVING

		case LOADING:
			// loading is an async task, see laden()
			break;

		case WAITING_FOR_CLEARANCE:
		case WAITING_FOR_CLEARANCE_ONE_MONTH:
		case WAITING_FOR_CLEARANCE_TWO_MONTHS:
			// waiting is asynchronous => fixed waiting order and route search
			break;

		case SELF_DESTRUCT:
			// see step, since destruction during a screen update may give strange effects
			break;

		case COUPLED:
		case UNCOUPLING:
			// fork: the primary moves the vehicles, or they are off the map
			return SYNC_REMOVE;

		default:
			dbg->fatal("convoi_t::sync_step()", "Wrong state %d!\n", state);
			break;
	}

	return SYNC_OK;
}


// fork: the step of drive_to() that left the route not starting under the front vehicle (read by
// can_go_alte_richtung() during the vorfahren() right after it)
static const char *route_off_front_by = NULL;


// the route does not start on the front vehicle's tile (a depot start is on it too)
bool convoi_t::route_off_front() const
{
	return anz_vehikel>0  &&  !route.empty()  &&  fahr[0]->get_pos()!=route.front();
}


/**
 * Berechne route von Start- zu Zielkoordinate
 */
bool convoi_t::drive_to()
{
	// a new route to the schedule's next stop: no platform detour to let a train by any more
	hold_divert = false;
	// fork: nor a wait at a platform signal for the old one (it is checked again there)
	set_section_wait( SECTION_WAIT_NONE, halthandle_t() );
	platform_hold = false;
	clear_section_hold();

	if(  anz_vehikel>0  ) {

		// unreserve all tiles that are covered by the train but do not contain one of the wagons,
		// otherwise repositioning of the train drive_to may lead to stray reserved tiles
		if (dynamic_cast<rail_vehicle_t*>(fahr[0])!=NULL  &&  anz_vehikel > 1) {
			// route-index points to next position in route
			// it is completely off when convoi leaves depot
			uint16 index0 = min(fahr[0]->get_route_index()-1, route.get_count());
			for(uint8 i=1; i<anz_vehikel; i++) {
				uint16 index1 = fahr[i]->get_route_index();
				for(uint16 j = index1; j<index0; j++) {
					// unreserve track on tiles between wagons
					grund_t *gr = welt->lookup(route.at(j));
					if (schiene_t *track = (schiene_t *)gr->get_weg( front()->get_waytype() ) ) {
						track->unreserve(self);
					}
				}
				index0 = min(index1-1, route.get_count());
			}
		}

		koord3d start = fahr[0]->get_pos();
		koord3d ziel = schedule->get_current_entry().pos;

		// avoid stopping mid-halt
		if(  start==ziel  ) {
			halthandle_t halt = haltestelle_t::get_halt(ziel,get_owner());
			if(  halt.is_bound()  &&  route.is_contained(start)  ) {
				for(  uint32 i=route.index_of(start);  i<route.get_count();  i++  ) {
					grund_t *gr = welt->lookup(route.at(i));
					if(  gr  && gr->get_halt()==halt  ) {
						ziel = gr->get_pos();
					}
					else {
						break;
					}
				}
			}
		}

		if(  !fahr[0]->calc_route( start, ziel, speed_to_kmh(min_top_speed), &route )  ) {
			if(  state != NO_ROUTE  ) {
				state = NO_ROUTE;
				get_owner()->report_vehicle_problem( self, ziel );
			}
			// wait 25s before next attempt
			wait_lock = 25000;
			// fork: no way to the claimed track either
			release_claim( true );
		}
		else {
			bool route_ok = true;
			const uint8 current_stop = schedule->get_current_stop();
			if(  fahr[0]->get_waytype() != water_wt  ) {
				air_vehicle_t *const plane = dynamic_cast<air_vehicle_t *>(fahr[0]);
				uint32 takeoff = 0, search = 0, landing = 0;
				air_vehicle_t::flight_state plane_state = air_vehicle_t::taxiing;
				if(  plane  ) {
					// due to the complex state system of aircrafts, we have to save index and state
					plane->get_event_index( plane_state, takeoff, search, landing );
				}

				// set next schedule target position if next is a waypoint
				if(  is_waypoint(ziel)  ) {
					schedule_target = ziel;
				}

				// continue route search until the destination is a station
				while(  is_waypoint(ziel)  ) {
					start = ziel;
					schedule->advance();
					ziel = schedule->get_current_entry().pos;

					if(  schedule->get_current_stop() == current_stop  ) {
						// looped around without finding a halt => entire schedule is waypoints.
						break;
					}

					route_t next_segment;
					if(  !fahr[0]->calc_route( start, ziel, speed_to_kmh(min_top_speed), &next_segment )  ) {
						// do we still have a valid route to proceed => then go until there
						if(  route.get_count()>1  ) {
							break;
						}
						// we are stuck on our first routing attempt => give up
						if(  state != NO_ROUTE  ) {
							state = NO_ROUTE;
							get_owner()->report_vehicle_problem( self, ziel );
						}
						// wait 25s before next attempt
						wait_lock = 25000;
						route_ok = false;
						break;
					}
					else {
						bool looped = false;
						if(  fahr[0]->get_waytype() != air_wt  ) {
							 // check if the route circles back on itself (only check the first tile, should be enough)
							looped = route.is_contained(next_segment.at(1));
#if 0
							// this will forbid an eight figure, which might be clever to avoid a problem of reserving one own track
							for(  unsigned i = 1;  i<next_segment.get_count();  i++  ) {
								if(  route.is_contained(next_segment.at(i))  ) {
									looped = true;
									break;
								}
							}
#endif
						}

						if(  looped  ) {
							// proceed upto the waypoint before the loop. Will pause there for a new route search.
							break;
						}
						else {
							uint32 count_offset = route.get_count()-1;
							route.append( &next_segment);
							if(  plane  ) {
								// maybe we need to restore index
								air_vehicle_t::flight_state dummy1;
								uint32 new_takeoff, new_search, new_landing;
								plane->get_event_index( dummy1, new_takeoff, new_search, new_landing );
								if(  takeoff == 0x7FFFFFFF  &&  new_takeoff != 0x7FFFFFFF  ) {
									takeoff = new_takeoff + count_offset;
								}
								if(  landing == 0x7FFFFFFF  &&  new_landing != 0x7FFFFFFF  ) {
									landing = new_landing + count_offset;
								}
								if(  search == 0x7FFFFFFF  &&  new_search != 0x7FFFFFFF ) {
									search = new_search + count_offset;
								}
							}
						}
					}
				}

				if(  plane  ) {
					// due to the complex state system of aircrafts, we have to restore index and state
					plane->set_event_index( plane_state, takeoff, search, landing );
				}
			}

			schedule->set_current_stop(current_stop);
			if(  route_ok  &&  has_claim()  ) {
				// fork: the new route may have been reserved over the claimed tiles and freed them
				reserve_claim();
				const sint8 via = route_via_claim( route, 0 );
				bool keep = via > 0;
				if(  via==0  ) {
					// not at that station yet: its stop must still be ahead in the schedule, and a way
					// to that stop must pass the station boundary (the schedule may have been edited)
					keep = schedule->get_current_entry().pos!=claim_stop;
					bool in_schedule = false;
					for(  uint8 i=0;  keep  &&  !in_schedule  &&  i<schedule->get_count();  i++  ) {
						in_schedule = schedule->entries[i].pos==claim_stop;
					}
					keep = keep  &&  in_schedule;
				}
				if(  !keep  ) {
					release_claim( true );
				}
			}
			else if(  !route_ok  ) {
				release_claim( true );
			}
			if(  route_ok  ) {
				// which step left the route not starting under the front vehicle, for can_go_alte_richtung()
				const char *off_by = route_off_front() ? "route search" : NULL;
				// fork, rail: not out through the throat and back into the next platform
				avoid_throat_turn();
				if(  !off_by  &&  route_off_front()  ) {
					off_by = "avoid_throat_turn";
				}
				// fork, bus layover: a bay at the stop the route ends at (may change the route)
				plan_layover();
				if(  !off_by  &&  route_off_front()  ) {
					off_by = "plan_layover";
				}
				// fork, coupling: the train we parted from may stand in our way out of the platform
				pass_standing_partner();
				if(  !off_by  &&  route_off_front()  ) {
					off_by = "pass_standing_partner";
				}
				if(  test_off_front  &&  route.get_count()>2  ) {
					// test harness: as if a step above had moved the route on by a tile (until the guard in
					// can_go_alte_richtung() catches it: a train turning back leaves that before the check)
					route_t on;
					for(  uint32 i=1;  i<route.get_count();  i++  ) {
						on.append( route.at(i) );
					}
					route.clear();
					route.append( &on );
					off_by = "test";
				}
				if(  off_by  ) {
					// fork: never lay the train out on a route that starts elsewhere: vorfahren() would move it to
					// the route's first tile (8 Dec 2026: Os 19422 from Lobkovice to the road at Praha, Letiště,
					// after its route search was overwritten by a bus's search, see route_t::is_searching)
					test_off_front = false;
					if(  !route_off_retry  ) {
						note_route_off( off_by, "%s: its new route did not start where it stands, searched again (%s)." );
						route_off_retry = true;
						const bool ok = drive_to();
						route_off_retry = false;
						return ok;
					}
					// the same again: stay here and try later, as with no route at all
					note_route_off( off_by, "%s: its new route did not start where it stands, waits for another (%s)." );
					route.clear();
					route.append( fahr[0]->get_pos() );
					release_claim( true );
					if(  state != NO_ROUTE  ) {
						state = NO_ROUTE;
						get_owner()->report_vehicle_problem( self, schedule->get_current_entry().pos );
					}
					wait_lock = 25000;
					return false;
				}
				route_off_front_by = off_by;
				vorfahren();
				route_off_front_by = NULL;
				return true;
			}
		}
	}
	return false;
}


/**
 * Ein Fahrzeug hat ein Problem erkannt und erzwingt die
 * Berechnung einer neuen Route
 */
void convoi_t::suche_neue_route()
{
	state = ROUTING_1;
	wait_lock = 0;
}


/**
 * Asynchrne step methode des Convois
 */
void convoi_t::step()
{
	// fork, timetable: ready to leave a timetabled stop, but still standing
	book_slots_while_held();

	// fork, coupling: not in the sync list, so wait_lock would never run down
	if(  state==COUPLED  ) {
		// the primary drives us; only follow changes of our line's schedule
		if(  line_update_pending.is_bound()  ) {
			check_pending_updates();
			state = COUPLED;
		}
		return;
	}
	if(  state==UNCOUPLING  ) {
		if(  line_update_pending.is_bound()  ) {
			check_pending_updates();
			state = UNCOUPLING;
		}
		step_uncoupling();
		return;
	}

	if(  wait_lock > 0  ) {
		return;
	}

	// moved check to here, as this will apply the same update
	// logic/constraints convois have for manual schedule manipulation
	if (line_update_pending.is_bound()) {
		check_pending_updates();
	}

	switch(state) {

		case LOADING:
			laden();
			break;

		case DUMMY4:
		case DUMMY5:
			break;

		case EDIT_SCHEDULE:
			// schedule window closed?
			if(schedule!=NULL  &&  schedule->is_editing_finished()) {

				set_schedule(schedule);
				schedule_target = koord3d::invalid;
				// fork, coupling: the joined train follows to wherever we go now
				resync_coupled_schedule();

				if(  schedule->empty()  ) {
					// no entry => no route ...
					state = NO_ROUTE;
					owner->report_vehicle_problem( self, koord3d::invalid );
				}
				else {
					// Schedule changed at station
					// this station? then complete loading task else drive on
					halthandle_t h = haltestelle_t::get_halt( get_pos(), get_owner() );
					if(  h.is_bound()  &&  h==haltestelle_t::get_halt( schedule->get_current_entry().pos, get_owner() )  ) {
						if (route.get_count() > 0) {
							koord3d const& pos = route.back();
							if (h == haltestelle_t::get_halt(pos, get_owner())) {
								state = get_pos() == pos ? LOADING : DRIVING;
								break;
							}
						}
						else {
							if(  drive_to()  ) {
								state = DRIVING;
								break;
							}
						}
					}

					if(  schedule->get_current_entry().pos==get_pos()  ) {
						// position in depot: waiting
						grund_t *gr = welt->lookup(schedule->get_current_entry().pos);
						if(  gr  &&  gr->get_depot()  ) {
							betrete_depot( gr->get_depot() );
						}
						else {
							state = ROUTING_1;
						}
					}
					else {
						// go to next
						state = ROUTING_1;
					}
				}
			}
			break;

		case ROUTING_1:
			{
				vehicle_t* v = fahr[0];

				if(  schedule->empty()  ) {
					state = NO_ROUTE;
					owner->report_vehicle_problem( self, koord3d::invalid );
				}
				else {
					// check first, if we are already there:
					assert( schedule->get_current_stop()<schedule->get_count()  );
					if(  v->get_pos()==schedule->get_current_entry().pos  ) {
						schedule->advance();
					}
					// now calculate a new route
					drive_to();
					// finally, was there a record last time?
					if(max_record_speed>welt->get_record_speed(fahr[0]->get_waytype())) {
						welt->notify_record(self, max_record_speed, record_pos);
					}
				}
			}
			break;

		case NO_ROUTE:
			// stuck vehicles
			if (schedule->empty()) {
				// no entries => no route ...
			}
			else {
				// now calculate a new route
				drive_to();
			}
			break;

		case CAN_START:
		case CAN_START_ONE_MONTH:
		case CAN_START_TWO_MONTHS:
			{
				vehicle_t* v = fahr[0];

				sint32 restart_speed = -1;
				if(  v->can_enter_tile( restart_speed, 0 )  ) {
					// can reserve new block => drive on
					state = (steps_driven>=0) ? LEAVING_DEPOT : DRIVING;
					clear_passing_hold();
					learn_departure_way();
					if(haltestelle_t::get_halt(v->get_pos(),owner).is_bound()) {
						play_start_sound();
					}
					if(  leaving_halt.is_bound()  ) {
						// fork: boarded full while held at the platform: who is left missed us
						mark_missed_after_hold();
						// fork: we leave first, those who boarded later trains here may change to us
						if(  state == DRIVING  ) {
							take_boarded_passengers();
						}
						leaving_halt = halthandle_t();
					}
				}
				else if(  reroute_round_taken()  ) {
					// fork: a new way out round a train at our stop (drive_to set the state)
				}
				else if(  is_platform_held()  ) {
					// fork: the exit signal keeps us at the platform, boarding goes on
					load_while_held();
				}
				else if(  steps_driven==0  ) {
					// on rail depot tile, do not reserve this
					if(  grund_t *gr = welt->lookup(fahr[0]->get_pos())  ) {
						if (schiene_t* const sch0 = obj_cast<schiene_t>(gr->get_weg(fahr[0]->get_waytype()))) {
							sch0->unreserve(fahr[0]);
						}
					}
				}
				if(restart_speed>=0) {
					akt_speed = restart_speed;
				}
				if(state==CAN_START  ||  state==CAN_START_ONE_MONTH) {
					set_tiles_overtaking( 0 );
				}
			}
			break;

		case WAITING_FOR_CLEARANCE_ONE_MONTH:
		case WAITING_FOR_CLEARANCE_TWO_MONTHS:
		case WAITING_FOR_CLEARANCE:
			{
				if(  !route.empty()  &&  fahr[0]->get_route_index() >= route.get_count()  &&  fahr[0]->get_pos()==route.back()  ) {
					// fork, coupling: our route was cut right behind our partner, we are there
					ziel_erreicht();
					break;
				}
				sint32 restart_speed = -1;
				if(  fahr[0]->can_enter_tile( restart_speed, 0 )  ) {
					state = (steps_driven>=0) ? LEAVING_DEPOT : DRIVING;
				}
				if(restart_speed>=0) {
					akt_speed = restart_speed;
				}
				if(state!=DRIVING) {
					set_tiles_overtaking( 0 );
				}
			}
			break;

		// must be here; may otherwise confuse window management
		case SELF_DESTRUCT:
			welt->set_dirty();
			destroy();
			return; // must not continue method after deleting this object

		default: /* keeps compiler silent*/
			break;
	}

	// calculate new waiting time
	switch( state ) {
		// handled by routine
		case LOADING:
			break;

		// immediate action needed
		case SELF_DESTRUCT:
		case LEAVING_DEPOT:
		case ENTERING_DEPOT:
		case DRIVING:
		case DUMMY4:
		case DUMMY5:
			wait_lock = 0;
			break;

		// just waiting for action here
		case INITIAL:
			welt->sync.remove(this);
			/* FALLTHROUGH */
		case EDIT_SCHEDULE:
		case NO_ROUTE:
			wait_lock = max( wait_lock, 25000 );
			break;

		// action soon needed
		case ROUTING_1:
		case CAN_START:
		case WAITING_FOR_CLEARANCE:
			wait_lock = max( wait_lock, 500 );
			break;

		// waiting for free way, not too heavy, not to slow
		case CAN_START_ONE_MONTH:
		case WAITING_FOR_CLEARANCE_ONE_MONTH:
		case CAN_START_TWO_MONTHS:
		case WAITING_FOR_CLEARANCE_TWO_MONTHS:
			wait_lock = 2500;
			break;
		default: ;
	}
}


void convoi_t::new_year()
{
	jahresgewinn = 0;
}


void convoi_t::new_month()
{
	// should not happen: leftover convoi without vehicles ...
	if(anz_vehikel==0) {
		DBG_DEBUG("convoi_t::new_month()","no vehicles => self destruct!");
		self_destruct();
		return;
	}
	// update statistics of average speed
	if(  maxspeed_average_count==0  ) {
		financial_history[0][CONVOI_MAXSPEED] = distance_since_last_stop>0 ? get_speedbonus_kmh() : 0;
	}
	maxspeed_average_count = 0;
	// everything normal: update histroy
	for (int j = 0; j<MAX_CONVOI_COST; j++) {
		for (int k = MAX_MONTHS-1; k>0; k--) {
			financial_history[k][j] = financial_history[k-1][j];
		}
		financial_history[0][j] = 0;
	}
	// remind every new month again
	if(  state==NO_ROUTE  ) {
		get_owner()->report_vehicle_problem( self, get_pos() );
	}
	// check for traffic jam
	if(state==WAITING_FOR_CLEARANCE) {
		state = WAITING_FOR_CLEARANCE_ONE_MONTH;
		// check, if now free ...
		// might also reset the state!
		sint32 restart_speed = -1;
		if(  fahr[0]->can_enter_tile( restart_speed, 0 )  ) {
			state = DRIVING;
		}
		if(restart_speed>=0) {
			akt_speed = restart_speed;
		}
	}
	else if(state==WAITING_FOR_CLEARANCE_ONE_MONTH) {
		// make sure, not another vehicle with same line is loading in front
		bool notify = true;
		// check, if we are not waiting for load
		if(  line.is_bound()  &&  loading_level==0  ) {
			for(  uint i=0;  i < line->count_convoys();  i++  ) {
				convoihandle_t cnv = line->get_convoy(i);
				if(  cnv.is_bound()  &&  cnv->get_state()==LOADING  &&  cnv->get_loading_level() < cnv->get_loading_limit()  ) {
					// convoi on this line is waiting for load => assume we are waiting behind
					notify = false;
					break;
				}
			}
		}
		if(  notify  ) {
			get_owner()->report_vehicle_problem( self, koord3d::invalid );
		}
		state = WAITING_FOR_CLEARANCE_TWO_MONTHS;
	}
	// check for traffic jam
	if(state==CAN_START) {
		state = CAN_START_ONE_MONTH;
	}
	else if(state==CAN_START_ONE_MONTH  ||  state==CAN_START_TWO_MONTHS  ) {
		get_owner()->report_vehicle_problem( self, koord3d::invalid );
		state = CAN_START_TWO_MONTHS;
	}
	// check for obsolete vehicles in the convoi
	if(!has_obsolete  &&  welt->use_timeline()) {
		// convoi has obsolete vehicles?
		const int month_now = welt->get_timeline_year_month();
		has_obsolete = false;
		for(unsigned j=0;  j<get_vehicle_count();  j++ ) {
			if (fahr[j]->get_desc()->is_retired(month_now)) {
				has_obsolete = true;
				break;
			}
		}
	}
	// book fixed cost as running cost
	book( sum_fixed_costs, CONVOI_OPERATIONS );
	book( sum_fixed_costs, CONVOI_PROFIT );
	// since convois can be in the depot, the waytypewithout schedule is determined from the vechile (if there)
	// one can argue that convois in depots should not cost money ...
	waytype_t wtyp = ignore_wt;
	if(  schedule_t* s = get_schedule()  ) {
		wtyp = s->get_waytype();
	}
	else if(  !fahr.empty()  ) {
		wtyp = fahr[0]->get_waytype();
	}
	get_owner()->book_running_costs( sum_fixed_costs, wtyp );
	jahresgewinn += sum_fixed_costs;
}


void convoi_t::betrete_depot(depot_t *dep)
{
	finish_departure_delay();
	release_layover();
	// first remove reservation, if train is still on track
	unreserve_route();
	release_claim( true );
	clear_section();
	set_section_wait( SECTION_WAIT_NONE, halthandle_t() );

	if(  is_coupled_primary()  ) {
		// fork, coupling: the joined train enters the depot as a train of its own
		convoi_t *c = coupled_convoi.get_rep();
		const sint32 own_fixed = sum_fixed_costs;
		while(  anz_vehikel > coupled_first  ) {
			vehicle_t *v = fahr[anz_vehikel-1];
			grund_t* gr = welt->lookup(v->get_pos());
			if(gr) {
				v->set_last(true);
				v->leave_tile();
				v->set_flag( obj_t::not_on_map );
			}
			remove_vehikel_bei( anz_vehikel-1 );
			v->set_convoi( c );
		}
		sum_fixed_costs = own_fixed;
		coupled_convoi = convoihandle_t();
		c->coupled_convoi = convoihandle_t();
		recalc_catg_index();
		c->set_erstes_letztes();
		dep->convoi_arrived(c->self, c->get_schedule());
		destroy_win( magic_convoi_info+c->self.get_id() );
		c->maxspeed_average_count = 0;
		c->state = INITIAL;
	}

	// fork: the autoblocks of the blocks we leave into the depot
	const koord3d ab_front = anz_vehikel>0 ? fahr[0]->get_pos() : koord3d::invalid;
	const koord3d ab_rear = anz_vehikel>0 ? fahr[anz_vehikel-1]->get_pos() : koord3d::invalid;

	// remove vehicles from world data structure
	for(unsigned i=0; i<anz_vehikel; i++) {
		vehicle_t* v = fahr[i];

		grund_t* gr = welt->lookup(v->get_pos());
		if(gr) {
			// remove from blockstrecke
			v->set_last(true);
			v->leave_tile();
			v->set_flag( obj_t::not_on_map );
		}
	}
	if(  anz_vehikel>0  ) {
		signal_t::refresh_autoblocks_around( ab_front, ab_rear, fahr[0]->get_waytype() );
	}

	dep->convoi_arrived(self, get_schedule());

	destroy_win( magic_convoi_info+self.get_id() );

	maxspeed_average_count = 0;
	state = INITIAL;
}


void convoi_t::start()
{
	if(state == INITIAL || state == ROUTING_1) {

		// set home depot to location of depot convoi is leaving
		if(route.empty()) {
			home_depot = fahr[0]->get_pos();
		}
		else {
			home_depot = route.front();
			fahr[0]->set_pos( home_depot );
		}
		// put the convoi on the depot ground, to get automatic rotation
		// (vorfahren() will remove it anyway again.)
		grund_t *gr = welt->lookup( home_depot );
		assert(gr);
		gr->obj_add( fahr[0] );

		// put into sync list
		welt->sync.add(this);

		alte_richtung = ribi_t::none;
		no_load = false;

		state = ROUTING_1;

		// recalc weight and image
		// also for any vehicle entered a depot, set_letztes is true! => reset it correctly
		sint64 restwert_delta = 0;
		for(unsigned i=0; i<anz_vehikel; i++) {
			fahr[i]->set_leading( false );
			fahr[i]->set_last( false );
			restwert_delta -= fahr[i]->calc_sale_value();
			fahr[i]->set_driven();
			restwert_delta += fahr[i]->calc_sale_value();
			fahr[i]->clear_flag( obj_t::not_on_map );
		}
		fahr[0]->set_leading( true );
		fahr[anz_vehikel-1]->set_last( true );
		// do not show the vehicle - it will be wrong positioned -vorfahren() will correct this
		fahr[0]->set_image(IMG_EMPTY);

		// update finances for used vehicle reduction when first driven
		owner->update_assets( restwert_delta, get_schedule()->get_waytype());

		// calc state for convoi
		calc_loading();
		calc_speedbonus_kmh();
		maxspeed_average_count = 0;

		if(line.is_bound()) {
			// might have changed the vehicles in this car ...
			line->recalc_catg_index();
		}
		else {
			welt->set_schedule_counter();
		}
		wait_lock = 0;

		DBG_MESSAGE("convoi_t::start()","Convoi %s wechselt von INITIAL nach ROUTING_1", name_and_id);
	}
	else {
		dbg->warning("convoi_t::start()","called with state=%s\n",state_names[state]);
	}
}


/* called, when at a destination
 * can be waypoint, depot or a stop
 * called from the first vehicle_t of a convoi */
// fork, platforms: the first step of our way out of the stop we stood at tells the line which way it leaves
void convoi_t::learn_departure_way()
{
	const uint8 entry = platform_learn_entry;
	platform_learn_entry = 255;
	if(  entry == 255  ||  !line.is_bound()  ||  is_coupled()  ||  route.get_count() < 2  ) {
		return;
	}
	// the entry must still be that stop of that line (an edit while we stood there may have moved it)
	if(  line != platform_learn_line  ||  entry >= schedule->get_count()
		||  haltestelle_t::get_halt( schedule->entries[entry].pos, get_owner() ) != platform_learn_halt  ) {
		return;
	}
	const koord3d start = route.at( 0 );
	for(  uint32 i = 1;  i < route.get_count();  i++  ) {
		if(  route.at( i ).get_2d() != start.get_2d()  ) {
			line->learn_entry_way( entry, 0, ribi_type( start, route.at( i ) ) );
			return;
		}
	}
}


void convoi_t::ziel_erreicht()
{
	const vehicle_t* v = fahr[0];
	alte_richtung = v->get_direction();
	// fork, timetable: no exit signal on the way, it is here now
	finish_departure_delay();

	// check, what is at destination!
	const grund_t *gr = welt->lookup(v->get_pos());
	depot_t *dp = gr->get_depot();

	if(  hold_divert  &&  !dp  ) {
		// fork: at the platform we took to let a passing train go by; wait there (see
		// rail_vehicle_t::is_held_for_passing_train), then go on to the next stop of the schedule
		hold_divert = false;
		clear_passing_hold();
		// fork, timetable: waiting here for a passing train makes us later
		start_departure_delay_count();
		akt_speed = 0;
		state = ROUTING_1;
		wait_lock = 0;
		return;
	}

	if(dp) {
		// ok, we are entering a depot
		cbuffer_t buf;

		// we still book the money for the trip; however, the freight will be deleted (by the vehicle in the depot itself)
		calc_gewinn();

		akt_speed = 0;
		buf.printf( translator::translate("%s has entered a depot."), get_name() );
		welt->get_message()->add_message(buf, v->get_pos().get_2d(),message_t::warnings, PLAYER_FLAG|get_owner()->get_player_nr(), IMG_EMPTY);

		betrete_depot(dp);
	}
	else {
		// no depot reached, check for stop!
		halthandle_t halt = haltestelle_t::get_halt(schedule->get_current_entry().pos,owner);
		if(  halt.is_bound() &&  gr->get_weg_ribi(v->get_waytype())!=0  ) {
			// seems to be a stop, so book the money for the trip
			akt_speed = 0;
			halt->book(1, HALT_CONVOIS_ARRIVED);
			state = LOADING;
			arrived_time = welt->get_ticks();
			// fork, bus layover: into the bay
			layover_arrived();
			// fork, platforms: which way the line's vehicles come in here
			platform_learn_entry = 255;
			if(  line.is_bound()  &&  !is_coupled()  ) {
				line->learn_entry_way( schedule->get_current_stop(), v->get_direction(), 0 );
				platform_learn_entry = schedule->get_current_stop();
				platform_learn_halt = halt;
				platform_learn_line = line;
			}
			couple_wait_since = 0;
			couple_hold_slot = -1;
			// fork: who boarded at the last stop rides on as anybody else (joined train included)
			for(  uint8 i=0;  i<anz_vehikel;  i++  ) {
				fahr[i]->clear_boarded_here();
			}
			leaving_halt = halthandle_t();
			if(  is_coupled_primary()  ) {
				// fork, coupling: the joined train stops here as well, or we part here (in laden(), since
				// this runs in sync_step, where the joined train cannot join the sync list)
				convoi_t *c = coupled_convoi.get_rep();
				c->arrived_time = arrived_time;
				c->follow_to_stop( halt );
			}
			else if(  line.is_bound()  ) {
				// fork, coupling: our primary left without us here, so we run late with its slot
				sint64 slot;
				if(  line->take_missed_coupling( schedule->get_current_stop(), slot )  ) {
					running_late = true;
					late_slot = slot;
				}
			}
		}
		else {
			// Neither depot nor station: waypoint
			schedule->advance();
			state = ROUTING_1;
		}
	}
	wait_lock = 0;
}


/**
 * Wartet bis Fahrzeug 0 freie Fahrt meldet
 */
void convoi_t::warten_bis_weg_frei(sint32 restart_speed)
{
	if(!is_waiting()) {
		state = WAITING_FOR_CLEARANCE;
		wait_lock = 0;
	}
	if(restart_speed>=0) {
		// langsam anfahren
		akt_speed = restart_speed;
	}
}


bool convoi_t::add_vehikel(vehicle_t *v, bool infront)
{
DBG_MESSAGE("convoi_t::add_vehikel()","at pos %i of %i total vehikels.",anz_vehikel,fahr.get_count());
	// extend array if requested
	if(anz_vehikel == fahr.get_count()) {
		fahr.resize(anz_vehikel+1,NULL);
DBG_MESSAGE("convoi_t::add_vehikel()","extend array_tpl to %i totals.",fahr.get_count());
	}
	// now append
	if (anz_vehikel < fahr.get_count()) {
		v->set_convoi(this);

		if(infront) {
			for(unsigned i = anz_vehikel; i > 0; i--) {
				fahr[i] = fahr[i - 1];
			}
			fahr[0] = v;
		}
		else {
			fahr[anz_vehikel] = v;
		}
		anz_vehikel ++;

		const vehicle_desc_t *info = v->get_desc();
		sum_power += info->get_power();
		sum_weight += info->get_weight();
		sum_fixed_costs -= welt->scale_with_month_length( info->get_fixed_cost() );
		sum_gesamtweight = sum_weight;
		calc_loading();
		// power, running costs, top speed and electrification depend on which engines pull
		recalc_traction( true );
		freight_info_resort = true;
		// Add good_catg_index:
		if(v->get_cargo_max() != 0) {
			const goods_desc_t *ware=v->get_cargo_type();
			if(ware!=goods_manager_t::none  ) {
				goods_catg_index.append_unique( ware->get_catg_index() );
			}
		}
		// check for obsolete
		if(!has_obsolete  &&  welt->use_timeline()) {
			has_obsolete = info->is_retired( welt->get_timeline_year_month() );
		}
	}
	else {
		return false;
	}

	// der convoi hat jetzt ein neues ende
	set_erstes_letztes();

DBG_MESSAGE("convoi_t::add_vehikel()","now %i of %i total vehikels.",anz_vehikel,fahr.get_count());
	return true;
}


vehicle_t *convoi_t::remove_vehikel_bei(uint16 i)
{
	vehicle_t *v = NULL;
	if(i<anz_vehikel) {
		v = fahr[i];
		if(v != NULL) {
			for(unsigned j=i; j<anz_vehikel-1u; j++) {
				fahr[j] = fahr[j + 1];
			}

			v->set_convoi(NULL);

			--anz_vehikel;
			fahr[anz_vehikel] = NULL;

			const vehicle_desc_t *info = v->get_desc();
			sum_power -= info->get_power();
			sum_weight -= info->get_weight();
			sum_fixed_costs += welt->scale_with_month_length( info->get_fixed_cost() );
			v->set_idle( false );
		}
		sum_gesamtweight = sum_weight;
		calc_loading();
		freight_info_resort = true;

		// der convoi hat jetzt ein neues ende
		if(anz_vehikel > 0) {
			set_erstes_letztes();
		}

		// power, running costs, top speed and electrification depend on which engines pull
		recalc_traction( true );

		// check for obsolete
		if(has_obsolete) {
			has_obsolete = false;
			const int month_now = welt->get_timeline_year_month();
			for(unsigned i=0; i<anz_vehikel; i++) {
				has_obsolete |= fahr[i]->get_desc()->is_retired(month_now);
			}
		}

		recalc_catg_index();
	}
	return v;
}


// recalc what good this convoy is moving
void convoi_t::recalc_catg_index()
{
	goods_catg_index.clear();

	// fork, coupling: a primary counts only its own vehicles
	for(  uint8 i = 0;  i < get_own_vehicle_count();  i++  ) {
		// Only consider vehicles that really transport something
		// this helps against routing errors through passenger
		// trains pulling only freight wagons
		if(get_vehikel(i)->get_cargo_max() == 0) {
			continue;
		}
		const goods_desc_t *ware=get_vehikel(i)->get_cargo_type();
		if(ware!=goods_manager_t::none  ) {
			goods_catg_index.append_unique( ware->get_catg_index() );
		}
	}
	/* since during composition of convois all kinds of composition could happen,
	 * we do not enforce schedule recalculation here; it will be done anyway all times when leaving the INTI state ...
	 */
}


void convoi_t::set_erstes_letztes()
{
	// anz_vehikel muss korrekt init sein
	if(anz_vehikel>0) {
		fahr[0]->set_leading(true);
		for(unsigned i=1; i<anz_vehikel; i++) {
			fahr[i]->set_leading(false);
			fahr[i - 1]->set_last(false);
		}
		fahr[anz_vehikel - 1]->set_last(true);
	}
	else {
		dbg->warning("convoi_t::set_erstes_letzes()", "called with anz_vehikel==0!");
	}
}


// remove wrong freight when schedule changes etc.
void convoi_t::check_freight()
{
	// fork, coupling: only our own vehicles, against our own schedule
	for(unsigned i=0; i<get_own_vehicle_count(); i++) {
		fahr[i]->remove_stale_cargo( schedule );
	}
	calc_loading();
	freight_info_resort = true;
}


bool convoi_t::set_schedule(schedule_t * f)
{
	if(  state==SELF_DESTRUCT  ) {
		return false;
	}

	DBG_DEBUG("convoi_t::set_schedule()", "new=%p, old=%p", f, schedule);
	assert(f != NULL);

	// happens to be identical?
	if(schedule!=f) {
		// fork: the delay of the last timetabled departure belongs to the old schedule
		if(  !same_schedule_entries( schedule, f )  ) {
			departure_delay = NO_DEPARTURE_DELAY;
			departure_pending = false;
			departing_entry = 255;
			anchor_entry = 255;
		}
		// now check, we we have been bond to a line we are about to lose:
		bool changed = false;
		if(  line.is_bound()  ) {
			if(  !f->matches( welt, line->get_schedule() )  ) {
				// change from line to individual schedule
				// -> unset line now and register stops from new schedule later
				changed = true;
				unset_line();
			}
		}
		else {
			if(  !f->matches( welt, schedule )  ) {
				// merely change schedule and do not involve line
				// -> unregister stops from old schedule now and register stops from new schedule later
				changed = true;
				unregister_stops();
			}
		}
		// destroy a possibly open schedule window
		if(  schedule  &&  !schedule->is_editing_finished()  ) {
			destroy_win((ptrdiff_t)schedule);
			delete schedule;
		}
		schedule = f;
		if(  changed  ) {
			// if line is unset or schedule is changed
			// -> register stops from new schedule
			register_stops();
			welt->set_schedule_counter(); // must trigger refresh
		}
	}

	// remove wrong freight
	check_freight();

	// ok, now we have a schedule
	if(state != INITIAL  &&  state != COUPLED  &&  state != UNCOUPLING) {
		state = EDIT_SCHEDULE;
	}
	// to avoid jumping trains
	alte_richtung = fahr[0]->get_direction();
	wait_lock = 0;
	return true;
}


schedule_t *convoi_t::create_schedule()
{
	if(schedule == NULL) {
		const vehicle_t* v = fahr[0];

		if (v != NULL) {
			schedule = v->generate_new_schedule();
			schedule->finish_editing();
		}
	}

	return schedule;
}


// the way from a tile to another over at most steps tiles in between, which are added to out
static bool find_tiles_between(const grund_t *from, const koord3d &to, waytype_t wt, ribi_t::ribi dirs, uint8 steps, vector_tpl<koord3d> &out)
{
	for(  uint8 i=0;  i<4;  i++  ) {
		const ribi_t::ribi dir = ribi_t::nsew[i];
		grund_t *gr;
		if(  (dirs & dir)==0  ||  !from->get_neighbour( gr, wt, dir )  ) {
			continue;
		}
		if(  gr->get_pos()==to  ) {
			return true;
		}
		if(  steps>0  ) {
			const uint32 count = out.get_count();
			out.append( gr->get_pos() );
			if(  find_tiles_between( gr, to, wt, gr->get_weg_ribi_unmasked( wt ) & ~ribi_t::backward( dir ), steps-1, out )  ) {
				return true;
			}
			while(  out.get_count()>count  ) {
				out.pop_back();
			}
		}
	}
	return false;
}


bool convoi_t::get_tiles_between(const vehicle_t *rear, const vehicle_t *front, vector_tpl<koord3d> &between)
{
	between.clear();
	const grund_t *from = welt->lookup( rear->get_pos() );
	if(  from==NULL  ||  koord_distance( rear->get_pos(), front->get_pos() )<=1  ) {
		return true;
	}
	// the fewest tiles; a diagonal one is about 11 carunits long
	const uint8 max_steps = 1 + front->get_desc()->get_length()/CARUNITS_PER_TILE;
	for(  uint8 steps=1;  steps<=max_steps;  steps++  ) {
		if(  find_tiles_between( from, front->get_pos(), rear->get_waytype(), rear->get_direction(), steps, between )  ) {
			return true;
		}
	}
	return false;
}


/* checks, if we go in the same direction;
 * true: convoy prepared
 * false: must recalculate position
 * on all error we better use the normal starting procedure ...
 */
bool convoi_t::can_go_alte_richtung()
{
	// invalid route? nothing to test, must start new
	if(route.empty()) {
		return false;
	}

	// going backwards? then recalculate all
	ribi_t::ribi neue_richtung_rwr = ribi_t::backward(fahr[0]->calc_direction(route.front(), route.at(min(2, route.get_count() - 1))));
//	DBG_MESSAGE("convoi_t::go_alte_richtung()","neu=%i,rwr_neu=%i,alt=%i",neue_richtung_rwr,ribi_t::backward(neue_richtung_rwr),alte_richtung);
	if(neue_richtung_rwr&alte_richtung) {
		akt_speed = 8;
		return false;
	}

	// now get the actual length and the tile length
	uint16 convoi_length = 15;
	uint16 tile_length = 24;
	unsigned i; // for visual C++
	const vehicle_t* pred = NULL;
	for(i=0; i<anz_vehikel; i++) {
		const vehicle_t* v = fahr[i];
		grund_t *gr = welt->lookup(v->get_pos());

		// not last vehicle?
		// the length of last vehicle does not matter when it comes to positioning of vehicles
		if ( i+1 < anz_vehikel) {
			convoi_length += v->get_desc()->get_length();
		}

		// fork: a vehicle longer than a tile may leave a whole tile between itself and the next one (stock allowed none and
		// laid the train out anew from the front's tile on: it jumped forward by its own length, out of the station)
		const sint16 max_apart = pred ? max( 1, (pred->get_desc()->get_length()+CARUNITS_PER_TILE-1)/CARUNITS_PER_TILE ) : 0;
		if(gr==NULL  ||  (pred!=NULL  &&  (abs(v->get_pos().x-pred->get_pos().x)>max_apart  ||  abs(v->get_pos().y-pred->get_pos().y)>max_apart))  ) {
			// ending here is an error!
			// this is an already broken train => restart
			dbg->warning("convoi_t::go_alte_richtung()","broken convoy (id %i) found => fixing!",self.get_id());
			akt_speed = 8;
			return false;
		}

		// now check, if ribi is straight and train is not
		ribi_t::ribi weg_ribi = gr->get_weg_ribi_unmasked(v->get_waytype());
		if(ribi_t::is_straight(weg_ribi)  &&  (weg_ribi|v->get_direction())!=weg_ribi) {
			dbg->warning("convoi_t::go_alte_richtung()","convoy with wrong vehicle directions (id %i) found => fixing!",self.get_id());
			akt_speed = 8;
			return false;
		}

		if(  pred  &&  pred->get_pos()!=v->get_pos()  ) {
			tile_length += (ribi_t::is_straight(welt->lookup(pred->get_pos())->get_weg_ribi_unmasked(pred->get_waytype())) ? 16 : 8192/vehicle_t::get_diagonal_multiplier())*koord_distance(pred->get_pos(),v->get_pos());
		}

		pred = v;
	}
	// check if convoi is way too short (even for diagonal tracks)
	tile_length += (ribi_t::is_straight(welt->lookup(fahr[anz_vehikel-1]->get_pos())->get_weg_ribi_unmasked(fahr[anz_vehikel-1]->get_waytype())) ? 16 : 8192/vehicle_t::get_diagonal_multiplier());
	if(  convoi_length>tile_length  ) {
		dbg->warning("convoi_t::go_alte_richtung()","convoy too short (id %i) => fixing!",self.get_id());
		akt_speed = 8;
		return false;
	}

	uint16 length = min((convoi_length/16u)+4u,route.get_count()); // maximum length in tiles to check

	// we just check, whether we go back (i.e. route tiles other than zero have convoi vehicles on them)
	for( int index=1;  index<length;  index++ ) {
		grund_t *gr=welt->lookup(route.at(index));
		// now check, if we are already here ...
		for(unsigned i=0; i<anz_vehikel; i++) {
			if (gr->obj_ist_da(fahr[i])) {
				// we are turning around => start slowly and rebuilt train
				akt_speed = 8;
				return false;
			}
		}
	}

//DBG_MESSAGE("convoi_t::go_alte_richtung()","alte=%d, neu_rwr=%d",alte_richtung,neue_richtung_rwr);

	// we continue our journey; however later cars need also a correct route entry
	// eventually we need to add their positions to the convois route
	koord3d pos = fahr[0]->get_pos();
	if(  pos!=route.front()  ) {
		// fork: stock asserted here, and the game stopped (the owner's game, 4 Dec 2026, a train starting from a stop;
		// not reproduced). The route does not start under the front vehicle: lay the train out on it anew, as for the
		// broken convoys above, and say so with what changed the route last (drive_to)
		// (drive_to() checks its route before vorfahren(), the only caller, so this is a last resort)
		test_off_front = false;
		note_route_off( route_off_front_by ? route_off_front_by : "unknown", "%s did not stand where its route starts and was set on it anew (%s)." );
		akt_speed = 8;
		return false;
	}
	if(welt->lookup(pos)->get_depot()) {
		return false;
	}
	else {
		for(i=0; i<anz_vehikel; i++) {
			vehicle_t* v = fahr[i];
			// eventually add current position to the route
			if (route.front() != v->get_pos() && route.at(1) != v->get_pos()) {
				if(  i>0  &&  route.front()==fahr[i-1]->get_pos()  ) {
					// fork: no hole in the route where a long vehicle reaches over a whole tile
					vector_tpl<koord3d> between;
					if(  get_tiles_between( v, fahr[i-1], between )  ) {
						for(  uint32 j=between.get_count();  j-- > 0;  ) {
							route.insert( between[j] );
						}
					}
				}
				route.insert(v->get_pos());
			}
		}
	}

	// since we need the route for every vehicle of this convoi,
	// we must set the current route index (instead assuming 1)
	length = min((convoi_length/8u),route.get_count()-1); // maximum length in tiles to check
	bool ok=false;
	for(i=0; i<anz_vehikel; i++) {
		vehicle_t* v = fahr[i];

		// this is such awkward, since it takes into account different vehicle length
		const koord3d vehicle_start_pos = v->get_pos();
		for( int idx=0;  idx<=length;  idx++  ) {
			if(route.at(idx)==vehicle_start_pos) {
				// set route index, no recalculations necessary
				v->initialise_journey(idx, false );
				ok = true;

				// check direction
				uint8 richtung = v->get_direction();
				uint8 neu_richtung = v->calc_direction( route.at(max(idx-1,0)), v->get_pos_next());
				if(  idx==0  &&  i!=0  &&  ribi_t::is_bend(richtung)  &&  ribi_t::is_single(neu_richtung)  &&  (richtung&neu_richtung)!=0
					&&  v->get_steps()<vehicle_base_t::get_diagonal_vehicle_steps_per_tile()  ) {
					// fork: the rear stands in a curve and the route does not know the tile behind it, so the new direction
					// is only the way out of the curve: it stands right (stock pulled the train back by up to a tile)
					break;
				}
				// we need to move to this place ...
				if(neu_richtung!=richtung  &&  (i!=0  ||  anz_vehikel==1  ||  ribi_t::is_bend(neu_richtung)) ) {
					// 90 deg bend!
					return false;
				}

				break;
			}
		}
		// too short?!? (rather broken then!)
		if(!ok) {
			return false;
		}
	}

	return true;
}


// fork: a route that does not start under the train, for the log and the player
void convoi_t::note_route_off(const char *by, const char *msg)
{
	const koord3d pos = fahr[0]->get_pos();
	// koord3d::get_str() has one buffer: copies
	const std::string front_at = pos.get_str(), starts_at = route.get_count()==0 ? std::string("-") : std::string( route.front().get_str() );
	const std::string next_at = route.get_count()>1 ? route.at(1).get_str() : "-";
	dbg->warning( "convoi_t::note_route_off()", "%s (id %i): front at %s, route starts at %s (%s)",
		get_name(), self.get_id(), front_at.c_str(), starts_at.c_str(), by );
	// the app writes no log: one line for each in the user dir, to find the cause from
	if(  FILE *f = dr_fopen( (std::string( env_t::user_dir ) + "route-fixes.txt").c_str(), "ab" )  ) {
		char stamp[32];
		const time_t now = time( NULL );
		strftime( stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", localtime( &now ) );
		fprintf( f, "%s\tminute %lld\t%s (id %i)\tfront %s\troute starts %s\tnext %s\t%s\t%s\n", stamp, (long long)welt->get_calendar_minutes(),
			get_name(), self.get_id(), front_at.c_str(), starts_at.c_str(), next_at.c_str(), line.is_bound() ? line->get_name() : "-", by );
		fclose( f );
	}
	cbuffer_t buf;
	buf.printf( translator::translate( msg ), get_name(), by );
	welt->get_message()->add_message( buf, pos.get_2d(), message_t::problems, PLAYER_FLAG | get_owner()->get_player_nr(), fahr[0]->get_base_image() );
}


// put the convoi on its way
bool convoi_t::lay_out_on_route(bool front_to_end)
{
	bool at_dest = false;
	// start route from the beginning at index 0, place everything on start
	uint32 train_length = move_to(0);

	// move one train length to the start position ...
	// in north/west direction, we leave the vehicle away to start as much back as possible
	ribi_t::ribi neue_richtung = fahr[0]->get_direction();
	if(neue_richtung==ribi_t::south  ||  neue_richtung==ribi_t::east) {
		// drive the convoi to the same position, but do not hop into next tile!
		if(  train_length%16==0  ) {
			// any space we need => just add
			train_length += fahr[anz_vehikel-1]->get_desc()->get_length();
		}
		else {
			// limit train to front of tile
			train_length += min( (train_length%CARUNITS_PER_TILE)-1, fahr[anz_vehikel-1]->get_desc()->get_length() );
		}
	}
	else {
		train_length += 1;
	}
	train_length = max(1,train_length);
	uint32 dist = VEHICLE_STEPS_PER_CARUNIT*train_length<<YARDS_PER_VEHICLE_STEP_SHIFT;
	if(  front_to_end  ) {
		// fork: the front where a train driving to the end of the route stops: at the end of the last
		// tile, or halfway through it heading north or west (as vehicle_t::hop() does for the leader)
		fahr[0]->set_leading(false);
		dist = fahr[0]->do_drive( (route.get_count()+1) * VEHICLE_STEPS_PER_TILE << YARDS_PER_VEHICLE_STEP_SHIFT );
		const ribi_t::ribi dir = fahr[0]->get_direction();
		if(  dir==ribi_t::north  ||  dir==ribi_t::west  ) {
			const uint32 steps = fahr[0]->get_steps();
			dist -= (steps - (steps/2+1)) << YARDS_PER_VEHICLE_STEP_SHIFT;
		}
		move_to(0);
	}

	// now advance all convoi until it is completely on the track
	fahr[0]->set_leading(false); // switches off signal checks ...
	for(unsigned i=0; i<anz_vehikel; i++) {
		vehicle_t* v = fahr[i];

		v->get_smoke(false);
		uint32 const driven = fahr[i]->do_drive( dist );
		if (i==0  &&  driven < dist) {
			// we are already at our destination
			at_dest = true;
		}
		// this gives the length in carunits, 1/CARUNITS_PER_TILE of a full tile => all cars closely coupled!
		v->get_smoke(true);

		uint32 const vlen = ((VEHICLE_STEPS_PER_CARUNIT*v->get_desc()->get_length())<<YARDS_PER_VEHICLE_STEP_SHIFT);
		if (vlen > dist) {
			break;
		}
		dist = driven - vlen;
	}
	fahr[0]->set_leading(true);
	return at_dest;
}


void convoi_t::vorfahren()
{
	// init speed settings
	sp_soll = 0;
	set_tiles_overtaking( 0 );
	recalc_data_front = true;
	recalc_data = true;

	koord3d k0 = route.front();
	grund_t *gr = welt->lookup(k0);
	bool at_dest = false;
	if(gr  &&  gr->get_depot()) {
		// start in depot
		for(unsigned i=0; i<anz_vehikel; i++) {
			vehicle_t* v = fahr[i];

			// remove from old position
			grund_t* gr = welt->lookup(v->get_pos());
			if(gr) {
				gr->obj_remove(v);
				if(gr->ist_uebergang()) {
					crossing_t *cr = gr->find<crossing_t>(2);
					cr->release_crossing(v);
				}
				// eventually unreserve this
				if(  schiene_t* const sch0 = obj_cast<schiene_t>(gr->get_weg(fahr[i]->get_waytype()))  ) {
					sch0->unreserve(v);
				}
			}
			v->initialise_journey(0, true);
			// set at new position
			gr = welt->lookup(v->get_pos());
			assert(gr);
			v->enter_tile(gr);
		}

		// just advances the first vehicle
		vehicle_t* v0 = fahr[0];
		v0->set_leading(false); // switches off signal checks ...
		v0->get_smoke(false);
		steps_driven = 0;
		// drive half a tile:
		for(int i=0; i<anz_vehikel; i++) {
			fahr[i]->do_drive( (VEHICLE_STEPS_PER_TILE/2)<<YARDS_PER_VEHICLE_STEP_SHIFT );
		}
		v0->get_smoke(true);
		v0->set_leading(true); // switches on signal checks to reserve the next route

		// the vehicles were placed without hopping: check the catenary under the electric engines
		recalc_traction( false );

		// until all other are on the track
		state = CAN_START;
	}
	else {
		// still leaving depot (steps_driven!=0) or going in other direction or misalignment?
		if(  steps_driven>0  ||  !can_go_alte_richtung()  ) {

			at_dest = lay_out_on_route();
		}
		// the vehicles may have been placed without hopping: check the catenary under the electric engines
		recalc_traction( false );
		if (!at_dest) {
			state = CAN_START;

			// to advance more smoothly
			sint32 restart_speed = -1;
			if(  fahr[0]->can_enter_tile( restart_speed, 0 )  ) {
				// can reserve new block => drive on
				if(haltestelle_t::get_halt(k0,owner).is_bound()) {
					play_start_sound();
				}
				state = DRIVING;
				learn_departure_way();
				if(  leaving_halt.is_bound()  ) {
					// fork: we leave first, those who boarded later trains here may change to us
					take_boarded_passengers();
				}
			}
		}
		else {
			ziel_erreicht();
		}
	}

	// finally reserve route (if needed)
	if(  fahr[0]->get_waytype()!=air_wt  &&  !at_dest  ) {
		// do not pre-reserve for airplanes
		for(unsigned i=0; i<anz_vehikel; i++) {
			// eventually reserve this
			vehicle_t const& v = *fahr[i];
			if (schiene_t* const sch0 = obj_cast<schiene_t>(welt->lookup(v.get_pos())->get_weg(v.get_waytype()))) {
				sch0->reserve(self,ribi_t::none);
			}
			else {
				break;
			}
		}
		// fork: also the tiles a long vehicle reaches over (drive_to() has freed them)
		reserve_train_tiles();
	}

	wait_lock = 0;
	INT_CHECK("simconvoi 711");
}


void convoi_t::rdwr_convoihandle_t(loadsave_t *file, convoihandle_t &cnv)
{
	if(  file->is_version_atleast(112, 3)  ) {
		uint16 id = (file->is_saving()  &&  cnv.is_bound()) ? cnv.get_id() : 0;
		file->rdwr_short( id );
		if (file->is_loading()) {
			cnv.set_id( id );
		}
	}
}


void convoi_t::rdwr(loadsave_t *file)
{
	xml_tag_t t( file, "convoi_t" );

	sint32 dummy;
	sint32 owner_n = welt->sp2num(owner);

	if(file->is_saving()) {
		if(  file->is_version_less(101, 0)  ) {
			file->wr_obj_id("Convoi");
			// the matching read is in karte_t::laden(loadsave*)...
		}
	}

	// do the update, otherwise we might lose the line after save & reload
	if(file->is_saving()  &&  line_update_pending.is_bound()) {
		check_pending_updates();
	}

	simline_t::rdwr_linehandle_t(file, line);

	// we want persistent convoihandles so we can keep dialogues open in network games
	if(  file->is_loading()  ) {
		if(  file->is_version_less(112, 3)  ) {
			self = convoihandle_t( this );
		}
		else {
			uint16 id;
			file->rdwr_short( id );
			self = convoihandle_t( this, id );
		}
	}
	else if(  file->is_version_atleast(112, 3)  ) {
		uint16 id = self.get_id();
		file->rdwr_short( id );
	}

	// fork, coupling: a primary saves only its own vehicles, the joined train saves the rest
	const uint8 saved_vehicles = file->is_saving() ? get_own_vehicle_count() : 0;
	dummy = file->is_saving() ? saved_vehicles : anz_vehikel;
	file->rdwr_long(dummy);
	anz_vehikel = file->is_saving() ? anz_vehikel : (uint8)dummy;

	if(file->is_version_less(99, 14)) {
		// was anz_ready
		file->rdwr_long(dummy);
	}

	file->rdwr_long(wait_lock);
	// some versions may produce broken safegames apparently
	if(wait_lock > 60000) {
		dbg->warning("convoi_t::sync_prepre()","Convoi %d: wait lock out of bounds: wait_lock = %d, setting to 60000",self.get_id(), wait_lock);
		wait_lock = 60000;
	}

	bool dummy_bool=false;
	file->rdwr_bool(dummy_bool);
	file->rdwr_long(owner_n);
	file->rdwr_long(akt_speed);
	file->rdwr_long(akt_speed_soll);
	file->rdwr_long(sp_soll);
	if(  file->is_saving()  &&  file->is_version_less(122, 6)  &&  (state==COUPLED  ||  state==UNCOUPLING)  ) {
		// fork, coupling: older games know no coupled trains; a joined train becomes a train of its
		// own standing behind the primary, which looks for a new route at once
		states old_state = ROUTING_1;
		file->rdwr_enum(old_state);
	}
	else {
		file->rdwr_enum(state);
	}
	file->rdwr_enum(alte_richtung);

	// read the yearly income (which has since then become a 64 bit value)
	// will be recalculated later directly from the history
	if(file->is_version_less(89, 4)) {
		file->rdwr_long(dummy);
	}

	route.rdwr(file);

	if(file->is_loading()) {
		// extend array if requested (only needed for trains)
		if(anz_vehikel > fahr.get_count()) {
			fahr.resize(anz_vehikel, NULL);
		}
		owner = welt->get_player( owner_n );

		// sanity check for values ... plus correction
		if(sp_soll < 0) {
			sp_soll = 0;
		}
	}

	file->rdwr_str(name_and_id + name_offset, 128);
	if(file->is_loading()) {
		// fork: translated as before; karte_t::load shows the ids of names used more than once
		char buf[128];
		tstrncpy( buf, name_and_id, lengthof(buf) );
		tstrncpy( name_and_id, skip_shown_ids( translator::translate(buf, welt->get_settings().get_name_language_id()) ), 128 );
		name_offset = 0;
	}

	koord3d dummy_pos;
	if(file->is_saving()) {
		for(unsigned i=0; i<saved_vehicles; i++) {
			file->wr_obj_id( fahr[i]->get_typ() );
			fahr[i]->rdwr_from_convoi(file);
		}
	}
	else {
		bool override_monorail = false;
		is_electric = false;
		for(  uint8 i=0;  i<anz_vehikel;  i++  ) {
			obj_t::typ typ = (obj_t::typ)file->rd_obj_id();
			vehicle_t *v = 0;

			const bool first = (i==0);
			const bool last = (i==anz_vehikel-1u);
			if(override_monorail) {
				// ignore type for ancient monorails
				v = new monorail_vehicle_t(file, first, last);
			}
			else {
				switch(typ) {
					case obj_t::old_automobil:
					case obj_t::road_vehicle: v = new road_vehicle_t(file, first, last);  break;
					case obj_t::old_waggon:
					case obj_t::rail_vehicle:    v = new rail_vehicle_t(file, first, last);     break;
					case obj_t::old_schiff:
					case obj_t::water_vehicle:    v = new water_vehicle_t(file, first, last);     break;
					case obj_t::old_aircraft:
					case obj_t::air_vehicle:    v = new air_vehicle_t(file, first, last);     break;
					case obj_t::old_monorailwaggon:
					case obj_t::monorail_vehicle:    v = new monorail_vehicle_t(file, first, last);     break;
					case obj_t::maglev_vehicle:         v = new maglev_vehicle_t(file, first, last);     break;
					case obj_t::narrowgauge_vehicle:    v = new narrowgauge_vehicle_t(file, first, last);     break;
					default:
						dbg->fatal("convoi_t::convoi_t()","Can't load vehicle type %d", typ);
				}
			}

			// no matching vehicle found?
			if(v->get_desc()==NULL) {
				// will create orphan object, but better than crashing at deletion ...
				dbg->error("convoi_t::convoi_t()","Can't load vehicle and no replacement found!");
				i --;
				anz_vehikel --;
				continue;
			}

			// in very old games, monorail was a railway
			// so we need to convert this
			// freight will be lost, but game will be loadable
			if(i==0  &&  v->get_desc()->get_waytype()==monorail_wt  &&  v->get_typ()==obj_t::rail_vehicle) {
				override_monorail = true;
				vehicle_t *v_neu = new monorail_vehicle_t( v->get_pos(), v->get_desc(), v->get_owner(), NULL );
				v->discard_cargo();
				delete v;
				v = v_neu;
			}

			if(file->is_version_less(99, 4)) {
				dummy_pos.rdwr(file);
			}

			const vehicle_desc_t *info = v->get_desc();
			assert(info);

			// if we load a game from a file which was saved from a
			// game with a different vehicle.tab, there might be no vehicle
			// info
			if(info) {
				sum_power += info->get_power();
				sum_weight += info->get_weight();
				sum_fixed_costs -= welt->scale_with_month_length( info->get_fixed_cost() );
				has_obsolete |= welt->use_timeline()  &&  info->is_retired( welt->get_timeline_year_month() );
				// we do not add maintenance here, the fixed costs are booked as running costs
			}

			// some versions save vehicles after leaving depot with koord3d::invalid
			if(v->get_pos()==koord3d::invalid) {
				state = INITIAL;
			}

			// fork, coupling: a train waiting to appear after uncoupling is not on the map
			if(state!=INITIAL  &&  state!=UNCOUPLING) {
				grund_t *gr;
				gr = welt->lookup(v->get_pos());
				if(!gr) {
					gr = welt->lookup_kartenboden(v->get_pos().get_2d());
					if(gr) {
						dbg->error("convoi_t::rdwr()", "invalid position %s for vehicle %s in state %d (setting to %i,%i,%i)", v->get_pos().get_str(), v->get_name(), state, gr->get_pos().x, gr->get_pos().y, gr->get_pos().z );
						v->set_pos( gr->get_pos() );
					}
					else {
						dbg->fatal("convoi_t::rdwr()", "invalid position %s for vehicle %s in state %d", v->get_pos().get_str(), v->get_name(), state);
					}
					state = INITIAL;
				}
				// add to blockstrecke
				if(v->get_waytype()==track_wt  ||  v->get_waytype()==monorail_wt  ||  v->get_waytype()==maglev_wt  ||  v->get_waytype()==narrowgauge_wt) {
					schiene_t* sch = (schiene_t*)gr->get_weg(v->get_waytype());
					if(sch) {
						sch->reserve(self,ribi_t::none);
					}
					// add to crossing
					if(gr->ist_uebergang()) {
						gr->find<crossing_t>()->add_to_crossing(v);
					}
				}
				if(  gr->get_top()>253  ) {
					dbg->warning( "convoi_t::rdwr()", "cannot put vehicle on ground at (%s)", gr->get_pos().get_str() );
				}
				gr->obj_add(v);
				v->clear_flag(obj_t::not_on_map);
			}
			else {
				v->set_flag(obj_t::not_on_map);
			}

			// add to convoi
			fahr[i] = v;
		}
		sum_gesamtweight = sum_weight;
	}

	bool has_schedule = (schedule != NULL);
	file->rdwr_bool(has_schedule);
	if(has_schedule) {
		//DBG_MESSAGE("convoi_t::rdwr()","convoi has a schedule, state %s!",state_names[state]);
		const vehicle_t* v = fahr[0];
		if(file->is_loading() && v) {
			schedule = v->generate_new_schedule();
		}
		// hack to load corrupted games -> there is a schedule
		// but no vehicle so we can't determine the exact type of
		// schedule needed. This hack is safe because convois
		// without vehicles get deleted right after loading.
		// Since generic schedules are not allowed, we use a train_schedule_t
		if(schedule == 0) {
			schedule = new train_schedule_t();
		}

		// now read the schedule, we have one for sure here
		schedule->rdwr( file );
	}

	if(file->is_loading()) {
		next_wolke = 0;
		calc_loading();
	}

	if(  file->is_loading()  ) {
		// power, running costs, top speed and electrification (the tiles are checked again in finish_rd)
		recalc_traction( false );
	}

	// since sp_ist became obsolete, sp_soll is used modulo 65536
	sp_soll &= 65535;

	if(file->is_version_less(88, 4)) {
		// load statistics
		int j;
		for (j = 0; j<3; j++) {
			for (size_t k = MAX_MONTHS; k-- != 0;) {
				file->rdwr_longlong(financial_history[k][j]);
			}
		}
		for (j = 2; j<5; j++) {
			for (size_t k = MAX_MONTHS; k-- != 0;) {
				file->rdwr_longlong(financial_history[k][j]);
			}
		}
		for (size_t k = MAX_MONTHS; k-- != 0;) {
			financial_history[k][CONVOI_DISTANCE] = 0;
			financial_history[k][CONVOI_MAXSPEED] = 0;
			financial_history[k][CONVOI_WAYTOLL] = 0;
		}
	}
	else if(  file->is_version_less(102, 3)  ){
		// load statistics
		for (int j = 0; j<5; j++) {
			for (size_t k = MAX_MONTHS; k-- != 0;) {
				file->rdwr_longlong(financial_history[k][j]);
			}
		}
		for (size_t k = MAX_MONTHS; k-- != 0;) {
			financial_history[k][CONVOI_DISTANCE] = 0;
			financial_history[k][CONVOI_MAXSPEED] = 0;
			financial_history[k][CONVOI_WAYTOLL] = 0;
		}
	}
	else if(  file->is_version_less(111, 1)  ){
		// load statistics
		for (int j = 0; j<6; j++) {
			for (size_t k = MAX_MONTHS; k-- != 0;) {
				file->rdwr_longlong(financial_history[k][j]);
			}
		}
		for (size_t k = MAX_MONTHS; k-- != 0;) {
			financial_history[k][CONVOI_MAXSPEED] = 0;
			financial_history[k][CONVOI_WAYTOLL] = 0;
		}
	}
	else if(  file->is_version_less(112, 8)  ){
		// load statistics
		for (int j = 0; j<7; j++) {
			for (size_t k = MAX_MONTHS; k-- != 0;) {
				file->rdwr_longlong(financial_history[k][j]);
			}
		}
		for (size_t k = MAX_MONTHS; k-- != 0;) {
			financial_history[k][CONVOI_WAYTOLL] = 0;
		}
	}
	else
	{
		// load statistics
		for (int j = 0; j<MAX_CONVOI_COST; j++) {
			for (size_t k = MAX_MONTHS; k-- != 0;) {
				file->rdwr_longlong(financial_history[k][j]);
			}
		}
	}

	// the convoi odometer
	if(  file->is_version_atleast(102, 3)  ){
		file->rdwr_longlong( total_distance_traveled);
	}

	// since it was saved as an signed int
	// we recalc it anyhow
	if(file->is_loading()) {
		jahresgewinn = 0;
		for(int i=welt->get_last_month()%12;  i>=0;  i--  ) {
			jahresgewinn += financial_history[i][CONVOI_PROFIT];
		}
	}

	// save/restore pending line updates
	if(file->is_version_atleast(84, 9)  &&  file->is_version_less(99, 13)) {
		file->rdwr_long(dummy); // ignore
	}
	if(file->is_loading()) {
		line_update_pending = linehandle_t();
	}

	if(file->is_version_atleast(84, 10)) {
		home_depot.rdwr(file);
	}

	// Old versions recorded last_stop_pos in convoi, not in vehicle
	koord3d last_stop_pos_convoi = koord3d(0,0,0);
	if (anz_vehikel !=0) {
		last_stop_pos_convoi = fahr[0]->last_stop_pos;
	}
	if(file->is_version_atleast(87, 1)) {
		last_stop_pos_convoi.rdwr(file);
	}
	else {
		last_stop_pos_convoi =
			!route.empty()   ? route.front()      :
			anz_vehikel != 0 ? fahr[0]->get_pos() :
			koord3d(0, 0, 0);
	}

	// for leaving the depot routine
	if(file->is_version_less(99, 14)) {
		steps_driven = -1;
	}
	else {
		file->rdwr_short(steps_driven);
	}

	// waiting time left ...
	if(file->is_version_atleast(99, 17)) {
		if(file->is_saving()) {
			if(  has_schedule  &&  (schedule->get_current_entry().has_waiting_time()  ||  file->is_version_atleast(122, 1))  ) {
				// fork: always, so the arrival order (timetable, coupling) survives loading; the loader
				// below (also stock 122.0) turns it back into arrived_time, wrapped around if negative
				uint32 diff_ticks = arrived_time + schedule->get_current_entry().get_waiting_ticks() - welt->get_ticks();
				file->rdwr_long(diff_ticks);
			}
			else {
				uint32 diff_ticks = 0xFFFFFFFFu; // write old WAIT_INFINITE value for backwards compatibility
				file->rdwr_long(diff_ticks);
			}
		}
		else {
			uint32 diff_ticks = 0;
			file->rdwr_long(diff_ticks);
			arrived_time = has_schedule ? welt->get_ticks() - schedule->get_current_entry().get_waiting_ticks() + diff_ticks : 0;
		}
	}

	// since 99015, the last stop will be maintained by the vehikels themselves
	if(file->is_version_less(99, 15)) {
		for(unsigned i=0; i<anz_vehikel; i++) {
			fahr[i]->last_stop_pos = last_stop_pos_convoi;
		}
	}

	// overtaking status
	if(file->is_version_less(100, 1)) {
		set_tiles_overtaking( 0 );
	}
	else {
		file->rdwr_byte(tiles_overtaking);
		set_tiles_overtaking( tiles_overtaking );
	}
	// no_load, withdraw
	if(file->is_version_less(102, 1)) {
		no_load = false;
		withdraw = false;
	}
	else {
		file->rdwr_bool(no_load);
		file->rdwr_bool(withdraw);
	}

	if(file->is_version_atleast(111, 1)) {
		file->rdwr_long( distance_since_last_stop );
		file->rdwr_long( sum_speed_limit );
	}

	if(  file->is_version_atleast(111, 2)  ) {
		file->rdwr_long( maxspeed_average_count );
	}

	if(  file->is_version_atleast(111, 3)  ) {
		file->rdwr_short( next_stop_index );
		file->rdwr_short( next_reservation_index );
	}

	if(  file->is_version_atleast(122, 5)  ) {
		// fork: Hold marker, on the way to a platform to let a passing train go by
		file->rdwr_bool( hold_marker );
		file->rdwr_bool( hold_divert );
	}

	if(  file->is_version_atleast(122, 6)  ) {
		// fork: coupling
		rdwr_convoihandle_t( file, coupled_convoi );
		file->rdwr_byte( coupled_first );
		rdwr_convoihandle_t( file, handover_to );
		uint16 span_count = uncouple_span.get_count();
		file->rdwr_short( span_count );
		if(  file->is_loading()  ) {
			uncouple_span.clear();
		}
		for(  uint16 i=0;  i<span_count;  i++  ) {
			koord3d pos = file->is_saving() ? uncouple_span[i] : koord3d::invalid;
			pos.rdwr( file );
			if(  file->is_loading()  ) {
				uncouple_span.append( pos );
			}
		}
		// waiting for the partner: saved as ticks waited so far
		uint32 waited = couple_wait_since ? welt->get_ticks() - couple_wait_since : 0;
		file->rdwr_long( waited );
		if(  file->is_loading()  ) {
			couple_wait_since = waited ? nonzero_ticks( welt->get_ticks() - waited ) : 0;
		}
		file->rdwr_longlong( couple_hold_slot );
		file->rdwr_bool( running_late );
		file->rdwr_longlong( late_slot );
	}
	else if(  file->is_loading()  ) {
		coupled_convoi = convoihandle_t();
		handover_to = convoihandle_t();
	}

	if(  file->is_version_atleast(122, 7)  ) {
		// fork: track claimed at the next station of a single-track section
		uint16 count = claim_path.get_count();
		file->rdwr_short( count );
		if(  file->is_loading()  ) {
			claim_path.clear();
		}
		for(  uint16 i=0;  i<count;  i++  ) {
			koord3d k = file->is_saving() ? claim_path[i] : koord3d::invalid;
			k.rdwr( file );
			if(  file->is_loading()  ) {
				claim_path.append( k );
			}
		}
		file->rdwr_short( claim_first );
		file->rdwr_bool( claim_stops );
		claim_stop.rdwr( file );
	}
	if(  file->is_version_atleast(122, 10)  ) {
		// fork: the single-track section it runs in and why it waits (block posts)
		section_from.rdwr( file );
		section_to.rdwr( file );
		file->rdwr_byte( section_wait );
		file->rdwr_long( section_wait_since );
		section_wait_boundary.rdwr( file );
		section_wait_from.rdwr( file );
		section_wait_tile.rdwr( file );
	}
	else if(  file->is_loading()  ) {
		clear_section();
	}

	if(  file->is_version_atleast(122, 11)  ) {
		// fork: how late it left the last stop with a timetable (with the time it stood since)
		if(  file->is_saving()  ) {
			sint32 d = get_departure_delay();
			file->rdwr_long( d );
		}
		else {
			file->rdwr_long( departure_delay );
			departure_pending = false;
			departing_entry = 255;
		}
	}
	else if(  file->is_loading()  ) {
		departure_delay = NO_DEPARTURE_DELAY;
	}

	if(  file->is_version_atleast(122, 12)  ) {
		// fork: the bay it holds at a bus layover (the owners are rebuilt in restore_layover_bays)
		layover_pos.rdwr( file );
		file->rdwr_byte( layover_bay );
		file->rdwr_byte( layover_phase );
		file->rdwr_long( layover_since );
		if(  file->is_loading()  &&  layover_phase>LAYOVER_PARKED  ) {
			layover_phase = LAYOVER_NONE;
		}
	}
	else if(  file->is_loading()  ) {
		layover_phase = LAYOVER_NONE;
		layover_pos = koord3d::invalid;
	}

	if(  file->is_version_atleast(122, 13)  ) {
		// fork: the last stop with a timetable it left, its slot there and when it was ready (departure board)
		file->rdwr_byte( anchor_entry );
		file->rdwr_longlong( anchor_slot );
		file->rdwr_longlong( anchor_ready );
	}
	else if(  file->is_loading()  ) {
		anchor_entry = 255;
		anchor_slot = -1;
		anchor_ready = -1;
	}

	if(  file->is_loading()  ) {
		reserve_route();
		recalc_catg_index();
	}
}


bool convoi_t::is_hold_marked() const
{
	return hold_marker  ||  (line.is_bound()  &&  line->get_hold_marker());
}


void convoi_t::open_info_window()
{
	if(  in_depot()  ) {
		// if ownership matches, we can try to open the depot dialog
		if(  get_owner()==welt->get_active_player()  ) {
			grund_t *const ground = welt->lookup( get_home_depot() );
			if(  ground  ) {
				depot_t *const depot = ground->get_depot();
				if(  depot  ) {
					depot->show_info();
					// try to activate this particular convoy in the depot
					depot_frame_t *const frame = dynamic_cast<depot_frame_t *>( win_get_magic( (ptrdiff_t)depot ) );
					if(  frame  ) {
						frame->activate_convoi(self);
					}
				}
			}
		}
	}
	else {
		if(  env_t::verbose_debug  ) {
			dump();
		}
		create_win( new convoi_info_t(self), w_info, magic_convoi_info+self.get_id() );
	}
}


void convoi_t::info(cbuffer_t & buf) const
{
	const vehicle_t* v = fahr[0];
	if (v != NULL) {
		char tmp[128];

		buf.printf("\n %d/%dkm/h (%1.2f$/km)\n", speed_to_kmh(min_top_speed), v->get_desc()->get_topspeed(), get_running_cost() / 100.0);
		buf.printf(" %s: %ikW\n", translator::translate("Leistung"), sum_power);
		buf.printf(" %s: %i (%i) t\n", translator::translate("Gewicht"), sum_weight, sum_gesamtweight - sum_weight);
		buf.printf(" %s: ", translator::translate("Gewinn"));
		money_to_string(tmp, (double)jahresgewinn);
		buf.append(tmp);
		buf.append("\n");
	}
}


// sort order of convoi
void convoi_t::set_sortby(uint8 sort_order)
{
	freight_info_order = sort_order;
	freight_info_resort = true;
}


// caches the last info; resorts only when needed
void convoi_t::get_freight_info(cbuffer_t & buf)
{
	if(freight_info_resort) {
		freight_info_resort = false;
		build_freight_info( buf, freight_info_order );
	}
}


// fork: always builds the list, e.g. for the window of the train coupled to this one
void convoi_t::build_freight_info(cbuffer_t & buf, uint8 sort_order) const
{
	// rebuilt the list with goods ...
	vector_tpl<ware_t> total_fracht;

	size_t const n = goods_manager_t::get_count();
	ALLOCA(uint32, max_loaded_waren, n);
	MEMZERON(max_loaded_waren, n);

	// fork, coupling: a primary lists its own vehicles, the joined train its own
	for(  uint32 i = 0;  i != get_own_vehicle_count();  ++i  ) {
		const vehicle_t* v = fahr[i];

		// first add to capacity indicator
		const goods_desc_t* ware_desc = v->get_desc()->get_freight_type();
		const uint16 menge = v->get_desc()->get_capacity();
		if(menge>0  &&  ware_desc!=goods_manager_t::none) {
			max_loaded_waren[ware_desc->get_index()] += menge;
		}

		// then add the actual load
		FOR(slist_tpl<ware_t>, ware, v->get_cargo()) {
			// (fork: boarded at this stop or earlier makes no difference here)
			ware.boarded_here = 0;
			FOR(vector_tpl<ware_t>, & tmp, total_fracht) {
				// could this be joined with existing freight?

				// for pax: join according next stop
				// for all others we *must* use target coordinates
				if( ware.same_destination(tmp) ) {
					tmp.menge += ware.menge;
					ware.menge = 0;
					break;
				}
			}

			// if != 0 we could not join it to existing => load it
			if(ware.menge != 0) {
				total_fracht.append(ware);
			}
		}

		INT_CHECK("simconvoi 2643");
	}
	buf.clear();

	// apend info on total capacity
	slist_tpl <ware_t>capacity;
	for (size_t i = 0; i != n; ++i) {
		if(max_loaded_waren[i]>0  &&  i!=goods_manager_t::INDEX_NONE) {
			ware_t ware(goods_manager_t::get_info(i));
			ware.menge = max_loaded_waren[i];
			// append to category?
			slist_tpl<ware_t>::iterator j   = capacity.begin();
			slist_tpl<ware_t>::iterator end = capacity.end();
			while (j != end && j->get_desc()->get_catg_index() < ware.get_desc()->get_catg_index()) ++j;
			if (j != end && j->get_desc()->get_catg_index() == ware.get_desc()->get_catg_index()) {
				j->menge += max_loaded_waren[i];
			} else {
				// not yet there
				capacity.insert(j, ware);
			}
		}
	}

	// show new info
	freight_list_sorter_t::sort_freight(total_fracht, buf, (freight_list_sorter_t::sort_mode_t)sort_order, &capacity, "loaded");
}


void convoi_t::open_schedule_window( bool show )
{
	DBG_MESSAGE("convoi_t::open_schedule_window()","Id = %ld, State = %d, Lock = %d",self.get_id(), state, wait_lock);

	// manipulation of schedule not allowed while:
	// - just starting
	// - a line update is pending
	if(  (state==EDIT_SCHEDULE  ||  line_update_pending.is_bound())  &&  get_owner()==welt->get_active_player()  ) {
		if (show) {
			create_win( new news_img("Not allowed!\nThe convoi's schedule can\nnot be changed currently.\nTry again later!"), w_time_delete, magic_none );
		}
		return;
	}
	if(  state==COUPLED  ||  state==UNCOUPLING  ) {
		// fork, coupling: the primary drives us; its line's schedule decides where we part
		if(  show  &&  get_owner()==welt->get_active_player()  ) {
			create_win( new news_img("Not allowed!\nThis train is coupled to another\ntrain. Change its line's\nschedule instead."), w_time_delete, magic_none );
		}
		return;
	}

	if(state==DRIVING) {
		// book the current value of goods
		calc_gewinn();
	}

	akt_speed = 0; // stop the train ...
	if(state!=INITIAL) {
		state = EDIT_SCHEDULE;
	}
	wait_lock = 25000;
	alte_richtung = fahr[0]->get_direction();

	if(  show  ) {
		// Open schedule dialog
		create_win( new schedule_gui_t(schedule,get_owner(),self), w_info, (ptrdiff_t)schedule );
		// TODO: what happens if no client opens the window??
	}
	schedule->start_editing();
}


/**
 * Check validity of convoi with respect to vehicle constraints
 */
bool convoi_t::pruefe_alle()
{
	bool ok = anz_vehikel == 0  ||  fahr[0]->get_desc()->can_follow(NULL);
	unsigned i;

	const vehicle_t* pred = fahr[0];
	for(i = 1; ok && i < anz_vehikel; i++) {
		const vehicle_t* v = fahr[i];
		ok = pred->get_desc()->can_lead(v->get_desc())  &&
				 v->get_desc()->can_follow(pred->get_desc());
		pred = v;
	}
	if(ok) {
		ok = pred->get_desc()->can_lead(NULL);
	}

	return ok;
}


/**
 * Kontrolliert Be- und Entladen
 *
 * minimum_loading is now stored in the object (not returned)
 */
void convoi_t::laden()
{
	if(  state == EDIT_SCHEDULE  ) {
		return;
	}

	// fork, coupling: where the joined train does not stop or goes on to another stop, we part: each
	// loads and leaves by its own rules
	if(  is_coupled_primary()  ) {
		const convoi_t *c = coupled_convoi.get_rep();
		const halthandle_t here = haltestelle_t::get_halt( schedule->get_current_entry().pos, owner );
		const halthandle_t next = next_stop_halt( schedule, schedule->get_current_stop(), owner );
		if(  here!=haltestelle_t::get_halt( c->schedule->get_current_entry().pos, owner )  ||  !next.is_bound()
			||  next!=next_stop_halt( c->schedule, c->schedule->get_current_stop(), owner )  ) {
			part_here( here );
		}
	}

	// fork, coupling: join the partner standing next to us
	if(  !coupled_convoi.is_bound()  &&  !handover_to.is_bound()  ) {
		bool standing;
		const convoihandle_t partner = find_partner_at( haltestelle_t::get_halt( schedule->get_current_entry().pos, owner ), standing );
		if(  partner.is_bound()  &&  standing  ) {
			if(  can_couple_here( partner.get_rep(), this )  ) {
				couple( partner, self );
			}
			else if(  can_couple_here( this, partner.get_rep() )  ) {
				couple( self, partner );
			}
			if(  state!=LOADING  ) {
				// we joined the other train
				return;
			}
		}
	}

	// just wait a little longer if this is a non-bound halt
	wait_lock = (WTT_LOADING*2)+(self.get_id())%1024;

	halthandle_t halt = haltestelle_t::get_halt(schedule->get_current_entry().pos,owner);
	// eigene haltestelle ?
	if(  halt.is_bound()  ) {
		const player_t* halt_owner = halt->get_owner();
		if(  halt_owner == get_owner()  ||  halt_owner == welt->get_public_player()  ) {
			// loading/unloading ...
			halt->request_loading( self );
		}
	}
}


/**
 * calculate income for last hop
 */
void convoi_t::calc_gewinn()
{
	sint64 gewinn = 0;

	for(unsigned i=0; i<anz_vehikel; i++) {
		vehicle_t* v = fahr[i];
		sint64 tmp = v->calc_revenue(v->last_stop_pos, v->get_pos() );
		// get_schedule is needed as v->get_waytype() returns track_wt for trams (instead of tram_wt
		owner->book_revenue(tmp, fahr[0]->get_pos().get_2d(), get_schedule()->get_waytype(), v->get_cargo_type()->get_index() );
		v->last_stop_pos = v->get_pos();
		if(  get_vehicle_owner(i) != self  ) {
			// fork, coupling: the joined train earned this
			convoi_t *c = coupled_convoi.get_rep();
			c->jahresgewinn += tmp;
			c->book( tmp, CONVOI_PROFIT );
			c->book( tmp, CONVOI_REVENUE );
		}
		else {
			gewinn += tmp;
		}
	}

	// update statistics of average speed
	if(  distance_since_last_stop  ) {
		financial_history[0][CONVOI_MAXSPEED] *= maxspeed_average_count;
		financial_history[0][CONVOI_MAXSPEED] += get_speedbonus_kmh();
		maxspeed_average_count ++;
		financial_history[0][CONVOI_MAXSPEED] /= maxspeed_average_count;
	}
	distance_since_last_stop = 0;
	sum_speed_limit = 0;

	if(gewinn) {
		jahresgewinn += gewinn;

		book(gewinn, CONVOI_PROFIT);
		book(gewinn, CONVOI_REVENUE);
	}
}


/**
 * The halts a convoi standing at halt with this schedule loads for, in schedule order: up to its next visit
 * of halt, a depot or a terminal/all-off entry (fork: stop types). next_depot: the next entry is a depot.
 */
static void collect_destination_halts(const schedule_t *sched, halthandle_t halt, player_t *owner, vector_tpl<halthandle_t> &destination_halts, bool &next_depot, vector_tpl<ride_cut_t> *cuts = NULL)
{
	const uint8 count = sched->get_count();
	// fork, through trains: the change points and passed stops ahead, and from which destination on a stop is beyond
	if(  cuts  &&  (sched->is_extra()  ||  !sched->has_planning_cuts())  ) {
		cuts = NULL;
	}
	if(  cuts  &&  sched->get_current_entry().has_passes()  ) {
		const halthandle_t passed = haltestelle_t::get_halt( sched->get_current_entry().passes, owner );
		if(  passed.is_bound()  &&  passed != halt  ) {
			cuts->append( ride_cut_t( passed, 0 ) );
		}
	}
	for(  uint8 i=1;  i<count;  i++  ) {
		const uint8 wrap_i = (i + sched->get_current_stop()) % count;
		const schedule_entry_t &next_entry = sched->entries[wrap_i];

		const halthandle_t plan_halt = haltestelle_t::get_halt(next_entry.pos, owner);
		if(plan_halt == halt) {
			// we will come later here again ...
			break;
		}
		else if(  !plan_halt.is_bound()  ) {
			if(  grund_t *gr = world()->lookup( next_entry.pos )  ) {
				if(  gr->get_depot()  ) {

					next_depot = i==1;
					// do not load for stops after a depot
					break;
				}
			}
			// fork, through trains: a stop passed after a waypoint
			if(  cuts  &&  next_entry.has_passes()  ) {
				const halthandle_t passed = haltestelle_t::get_halt( next_entry.passes, owner );
				if(  passed.is_bound()  &&  passed != halt  ) {
					cuts->append( ride_cut_t( passed, destination_halts.get_count() ) );
				}
			}
			continue;
		}
		if(  next_entry.unloads()  ) {
			destination_halts.append(plan_halt);
		}
		if(  !next_entry.rides_through()  ) {
			// terminal or all-off: nothing aboard continues past it
			break;
		}
		if(  cuts  &&  next_entry.is_change_point()  ) {
			cuts->append( ride_cut_t( plan_halt, destination_halts.get_count() ) );
		}
		if(  cuts  &&  next_entry.has_passes()  ) {
			const halthandle_t passed = haltestelle_t::get_halt( next_entry.passes, owner );
			if(  passed.is_bound()  &&  passed != halt  ) {
				cuts->append( ride_cut_t( passed, destination_halts.get_count() ) );
			}
		}
	}
}


ride_rules_t *convoi_t::prepare_ride_rules( halthandle_t halt, const vector_tpl<halthandle_t> &destination_halts, const vector_tpl<ride_cut_t> &cuts )
{
	if(  !schedule->is_extra()  &&  cuts.empty()  ) {
		if(  ride_rules  ) {
			// an ordinary train here: nothing remembered may count at this stop
			ride_rules->forget();
		}
		return NULL;
	}
	if(  ride_rules == NULL  ) {
		ride_rules = new ride_rules_t();
	}
	ride_rules->extra = schedule->is_extra();
	ride_rules->cuts.clear();
	FOR( vector_tpl<ride_cut_t>, const &c, cuts ) {
		ride_rules->cuts.append( c );
	}
	ride_rules->prepare( halt, destination_halts );
	return ride_rules;
}


ride_rules_t *convoi_t::get_ride_rules_at( halthandle_t halt ) const
{
	return ride_rules  &&  ride_rules->is_at( halt )  &&  ride_rules->needed() ? ride_rules : NULL;
}


/**
 * convoi an haltestelle anhalten
 *
 * minimum_loading is now stored in the object (not returned)
 */
void convoi_t::hat_gehalten(halthandle_t halt)
{
	grund_t *gr=welt->lookup(fahr[0]->get_pos());

	// now find out station length
	uint16 vehicles_loading = 0;
	if(  gr->is_water()  ) {
		// harbour has any size
		vehicles_loading = anz_vehikel;
	}
	else {
		// calculate real station length
		// and numbers of vehicles that can be (un)loaded
		koord zv = koord( ribi_t::backward(fahr[0]->get_direction()) );
		koord3d pos = fahr[0]->get_pos();
		// start on bridge?
		pos.z += gr->get_weg_yoff() / TILE_HEIGHT_STEP;
		// difference between actual station length and vehicle lenghts
		sint16 station_length = -fahr[vehicles_loading]->get_desc()->get_length();
		do {
			// advance one station tile
			station_length += CARUNITS_PER_TILE;

			while(station_length >= 0) {
				vehicles_loading++;
				if (vehicles_loading < anz_vehikel) {
					station_length -= fahr[vehicles_loading]->get_desc()->get_length();
				}
				else {
					// all vehicles fit into station
					goto station_tile_search_ready;
				}
			}

			// search for next station tile
			pos += zv;
			gr = welt->lookup(pos);
			if (gr == NULL) {
				gr = welt->lookup(pos-koord3d(0,0,1));
				if (gr == NULL) {
					gr = welt->lookup(pos-koord3d(0,0,2));
				}
				if (gr  &&  (pos.z != gr->get_hoehe() + gr->get_weg_yoff()/TILE_HEIGHT_STEP) ) {
					// not end/start of bridge
					break;
				}
			}

		}  while(  gr  &&  gr->get_halt() == halt  );
		// finished
station_tile_search_ready: ;
	}

	// what the vehicles of a train may do here; a coupled primary has a second set for the joined train
	struct portion_t {
		bool next_depot;          // next stop in schedule will be a depot
		bool loads, no_load, hold_loading;
		const schedule_entry_t *entry;
		const schedule_t *schedule;
		vector_tpl<halthandle_t> destination_halts;
		ride_rules_t *rules;      // fork: a through train or an extra service here
		portion_t() : next_depot(false), loads(false), no_load(false), hold_loading(false), entry(NULL), schedule(NULL), rules(NULL) {}
		bool may_load() const { return !no_load  &&  loads  &&  !hold_loading  &&  !next_depot; }
	};
	portion_t portions[2];
	convoi_t *const joined = is_coupled_primary() ? coupled_convoi.get_rep() : NULL;
	for(  int p=0;  p<(joined ? 2 : 1);  p++  ) {
		convoi_t *const c = p==0 ? this : joined;
		portion_t &pt = portions[p];
		const schedule_t *const sched = c->schedule;

		// stop type (fork): what this entry lets us do
		pt.schedule = sched;
		pt.entry = &sched->get_current_entry();
		pt.loads = pt.entry->loads();
		pt.no_load = c->no_load;

		// prepare a list of all destination halts in the schedule
		if (!pt.no_load  &&  pt.loads) {
			vector_tpl<ride_cut_t> cuts;
			collect_destination_halts( sched, halt, owner, pt.destination_halts, pt.next_depot, &cuts );
			pt.rules = c->prepare_ride_rules( halt, pt.destination_halts, cuts );
		}

		// timetable (fork): while a convoy of the line that arrived earlier still waits at this stop,
		// it leaves first and gets the passengers; we only unload until then
		if(  !pt.no_load  &&  c->line.is_bound()  &&  pt.entry->has_timetable()  &&  welt->has_calendar()  ) {
			pt.hold_loading = c->line->count_earlier_waiting( c->self ) > 0;
		}
	}

	// only load vehicles in station
	// don't load when vehicle is being withdrawn
	bool changed_loading_level = false;
	uint32 time = WTT_LOADING; // min time for loading/unloading
	sint64 gewinn = 0;

	// cargo type of previous vehicle that could not be filled
	const goods_desc_t* cargo_type_prev = NULL;

	for(unsigned i=0; i<vehicles_loading; i++) {
		vehicle_t* v = fahr[i];
		// fork, coupling: the vehicles of the joined train follow its schedule and earn for it
		const bool of_joined = joined  &&  i>=coupled_first;
		const portion_t &pt = portions[of_joined ? 1 : 0];

		// we need not to call this on the same position
		if(  v->last_stop_pos != v->get_pos()  ) {
			sint64 tmp;
			// calc_revenue
			tmp = v->calc_revenue(v->last_stop_pos, v->get_pos() );
			owner->book_revenue(tmp, fahr[0]->get_pos().get_2d(), get_schedule()->get_waytype(), v->get_cargo_type()->get_index());
			v->last_stop_pos = v->get_pos();
			if(  of_joined  ) {
				joined->jahresgewinn += tmp;
				joined->book( tmp, CONVOI_PROFIT );
				joined->book( tmp, CONVOI_REVENUE );
			}
			else {
				gewinn += tmp;
			}
		}

		uint16 amount = v->unload_cargo(halt, pt.next_depot  ||  pt.entry->unloads_all(), pt.entry->unloads()  );
		if(  of_joined  &&  amount  ) {
			// the vehicle booked it for the train it runs in
			book( -(sint64)amount, CONVOI_TRANSPORTED_GOODS );
			joined->book( amount, CONVOI_TRANSPORTED_GOODS );
		}

		if(  pt.may_load()  &&  v->get_total_cargo() < v->get_cargo_max()  ) {
			// load if: unloaded something (might go back) or previous non-filled car requested different cargo type
			if (amount>0  ||  cargo_type_prev==NULL  ||  !cargo_type_prev->is_interchangeable(v->get_cargo_type())) {
				// load
				amount += v->load_cargo(halt, pt.destination_halts, v->get_cargo_max(), false, pt.rules);
			}
			if (v->get_total_cargo() < v->get_cargo_max()) {
				// not full
				cargo_type_prev = v->get_cargo_type();
			}
		}

		if(  amount  ) {
			time = max( time, (amount*v->get_desc()->get_loading_time()) / max(v->get_cargo_max(), 1) );
			v->mark_image_dirty(v->get_image(), 0);
			v->calc_image();
			changed_loading_level = true;
		}
	}

	// fork: standing passengers board once every seat of their part of the train is taken, and
	// overcrowded ones (only those who missed a full convoy before) once every standing place is taken too;
	// space_left[portion][layer], layer 0 seats, 1 standing, 2 overcrowded
	bool has_crowd[2] = { false, false };
	bool space_left[2][3] = { { false, false, false }, { false, false, false } };
	for(  unsigned i=0;  i<vehicles_loading;  i++  ) {
		const vehicle_t *v = fahr[i];
		const int p = (joined  &&  i>=coupled_first) ? 1 : 0;
		if(  v->can_carry_crowd()  &&  portions[p].may_load()  ) {
			has_crowd[p] = true;
			space_left[p][0] |= v->get_total_cargo() < v->get_cargo_max();
		}
	}
	for(  uint8 layer=1;  layer<=2;  layer++  ) {
		bool allowed[2];
		for(  int p=0;  p<2;  p++  ) {
			allowed[p] = has_crowd[p]  &&  !space_left[p][layer-1]  &&
				(layer==1 ? portions[p].schedule->allows_standing() : portions[p].schedule->allows_overcrowding());
		}
		if(  !allowed[0]  &&  !allowed[1]  ) {
			continue;
		}
		for(  unsigned i=0;  i<vehicles_loading;  i++  ) {
			vehicle_t *v = fahr[i];
			const int p = (joined  &&  i>=coupled_first) ? 1 : 0;
			if(  !allowed[p]  ||  !v->can_carry_crowd()  ) {
				continue;
			}
			const uint16 limit = layer==1 ? v->get_standing_max() : v->get_overcrowded_max();
			if(  v->get_total_cargo() >= limit  ) {
				continue;
			}
			const uint16 amount = v->load_cargo( halt, portions[p].destination_halts, limit, layer==2, portions[p].rules );
			space_left[p][layer] |= v->get_total_cargo() < limit;
			if(  amount  ) {
				time = max( time, (amount*v->get_desc()->get_loading_time()) / max(v->get_cargo_max(), 1) );
				v->mark_image_dirty(v->get_image(), 0);
				v->calc_image();
				changed_loading_level = true;
			}
		}
	}

	freight_info_resort |= changed_loading_level;
	if(  changed_loading_level  ) {
		halt->recalc_status();
	}

	// any unloading/loading went on?
	if(  changed_loading_level  ) {
		calc_loading();
		if(  joined  ) {
			joined->calc_loading();
			joined->freight_info_resort = true;
		}
	}
	loading_limit = schedule->get_current_entry().minimum_loading;
	if(  joined  ) {
		// fork, coupling: the joined train's loading rules hold the whole train as well
		joined->loading_limit = joined->schedule->get_current_entry().minimum_loading;
	}

	// update statistics of average speed (fork, coupling: the joined train's too)
	for(  convoi_t *c = this;  c;  c = (c==this ? joined : NULL)  ) {
		if(  c->distance_since_last_stop  ) {
			c->financial_history[0][CONVOI_MAXSPEED] *= c->maxspeed_average_count;
			c->financial_history[0][CONVOI_MAXSPEED] += c->get_speedbonus_kmh();
			c->maxspeed_average_count ++;
			c->financial_history[0][CONVOI_MAXSPEED] /= c->maxspeed_average_count;
		}
		c->distance_since_last_stop = 0;
		c->sum_speed_limit = 0;
	}

	if(gewinn) {
		jahresgewinn += gewinn;

		book(gewinn, CONVOI_PROFIT);
		book(gewinn, CONVOI_REVENUE);
	}

	// loading is finished => maybe drive on
	bool depart = is_ready_to_depart()  &&  (joined==NULL  ||  joined->is_ready_to_depart());
	const bool timetabled = !no_load  &&  line.is_bound()  &&  schedule->get_current_entry().has_timetable()  &&  welt->has_calendar();
	sint64 slot = -1;
	if(  late_slot >= 0  ) {
		// fork, coupling: the slot of a primary that left without us, but the next one is here (or running in): go
		// with that one. Leaving in the old slot beside it made it miss us as well, and so on every round.
		bool standing;
		if(  find_partner_at( halt, standing ).is_bound()  ) {
			late_slot = -1;
			running_late = false;
		}
	}

	if(  depart  &&  timetabled  ) {
		// timetable (fork): only in an open slot, one convoy per slot, first come first served
		if(  couple_hold_slot >= 0  ) {
			// kept while we waited for our partner
			slot = couple_hold_slot;
		}
		else if(  running_late  ) {
			// after a missed coupling: the due slot at once
			if(  line->get_late_departure_slot( self, late_slot, slot )  ) {
				depart = slot >= 0;
			}
			else {
				// on time again
				running_late = false;
				late_slot = -1;
				depart = line->can_take_departure_slot( self, slot );
			}
		}
		else {
			depart = line->can_take_departure_slot( self, slot );
		}
	}

	// fork, coupling: wait for the train that joins us or that we join, but not for ever
	linehandle_t partner_line;
	uint8 partner_entry = 255;
	bool missed_partner = false;
	if(  depart  &&  !no_load  &&  late_slot < 0  ) {
		// (a train with a slot inherited here knows its primary is gone already)
		uint16 max_wait;
		if(  expects_partner( max_wait, partner_line, partner_entry )
			&&  !(slot >= 0  &&  partner_entry != 255  &&  partner_line->is_departure_slot_used( partner_entry, slot ))  ) {
			// (the joining line left in our slot from its entry here: its train waited for us and is gone, so
			// we neither wait nor hand it a missed slot, e.g. a unit left at Kralupy for the next S4 to Praha)
			if(  couple_wait_since==0  ) {
				couple_wait_since = nonzero_ticks( welt->get_ticks() );
				couple_hold_slot = slot;
			}
			if(  (sint64)(welt->get_ticks() - couple_wait_since) < welt->calendar_minutes_to_ticks( max_wait )  ) {
				depart = false;
			}
			else {
				missed_partner = true;
				// both stood here all along but could not get together: tell the player
				bool standing;
				const convoihandle_t partner = find_partner_at( halt, standing );
				if(  partner.is_bound()  &&  standing  ) {
					cbuffer_t buf;
					buf.printf( translator::translate("%s and %s could not couple at %s (no free track behind the first train). They run separately."), get_name(), partner->get_name(), halt->get_name() );
					welt->get_message()->add_message( buf, get_pos().get_2d(), message_t::warnings, PLAYER_FLAG|get_owner()->get_player_nr(), IMG_EMPTY );
				}
			}
		}
	}

	if(  depart  &&  timetabled  &&  slot >= 0  &&  line->is_departure_slot_used( schedule->get_current_stop(), slot )  ) {
		// timetable (fork): one train per slot, however we came by this one
		depart = false;
		if(  couple_hold_slot == slot  ) {
			// taken while we waited for our partner: the next free one
			couple_hold_slot = -1;
		}
	}

	if(  depart  ) {

		if(  withdraw  &&  (loading_level == 0  ||  goods_catg_index.empty())  ) {
			// destroy when empty
			self_destruct();
			return;
		}

		departing_entry = 255;
		if(  timetabled  &&  slot >= 0  ) {
			line->book_departure_slot( schedule->get_current_stop(), slot );
			departing_entry = schedule->get_current_stop();
			// fork: how late we leave, shown in the convoy window until the next stop with a timetable
			departure_delay = minutes_after_slot( slot );
			// fork, departure board: the stops on to the next timetable are timed from here
			anchor_entry = schedule->get_current_stop();
			anchor_slot = slot;
			anchor_ready = welt->get_calendar_minutes();
			if(  missed_partner  &&  partner_line.is_bound()  &&  partner_entry != 255  ) {
				// fork, coupling: the train that should have joined us runs late with this slot
				partner_line->add_missed_coupling( partner_entry, slot );
			}
		}
		else if(  line.is_bound()  &&  !no_load  &&  anchor_entry != 255  &&  !line_update_pending.is_bound()  &&  welt->has_calendar()
			&&  !schedule->get_current_entry().has_timetable()  ) {
			// fork, departure board: a stop without a timetable learns how long after the last one with a timetable trains leave it
			line->learn_run_time( anchor_entry, schedule->get_current_stop(), welt->get_calendar_minutes() - anchor_ready );
		}
		couple_wait_since = 0;
		couple_hold_slot = -1;
		late_slot = -1;

		if(  joined  ) {
			// fork, coupling: together on to the same next stop, or the joined train stays here (normally they
			// parted on arrival already; this is for a schedule edited while standing here)
			const halthandle_t next = next_stop_halt( schedule, schedule->get_current_stop(), owner );
			if(  !next.is_bound()  ||  next!=next_stop_halt( joined->schedule, joined->schedule->get_current_stop(), owner )  ) {
				part_here( halt );
			}
			else {
				// the joined line's timetable does not hold us (ours decides), but its open slot is used
				// up as well, unless it belongs to a train of that line that came here first
				sint64 joined_slot;
				if(  joined->line.is_bound()  &&  joined->schedule->get_current_entry().has_timetable()  &&  welt->has_calendar()
					&&  joined->line->can_take_departure_slot( joined->self, joined_slot )  ) {
					joined->line->book_departure_slot( joined->schedule->get_current_stop(), joined_slot );
					joined->departure_delay = minutes_after_slot( joined_slot );
					joined->departing_entry = joined->schedule->get_current_stop();
					joined->anchor_entry = joined->schedule->get_current_stop();
					joined->anchor_slot = joined_slot;
					joined->anchor_ready = welt->get_calendar_minutes();
				}
				else if(  timetabled  &&  slot >= 0  &&  joined->schedule->get_current_entry().has_timetable()  ) {
					// timetabled here, but no slot of its own: it is as late as we are
					joined->departure_delay = departure_delay;
				}
				joined->schedule->advance();
				// it stands as long as we do
				joined->start_departure_delay_count();
			}
		}
		// fork, timetable: from now on standing here makes us later
		start_departure_delay_count();

		// fork: when we really start from here, who boarded a train that leaves later may change to us
		// (a joined train that stays here takes no part, so after part_here)
		leaving_halt = halt;
		leaving_loadable = min( vehicles_loading, anz_vehikel );
		platform_boarded = false;
		for(  int p=0;  p<2;  p++  ) {
			leaving_halts[p].clear();
			if(  portions[p].may_load()  &&  (p==0  ||  is_coupled_primary())  ) {
				FOR( vector_tpl<halthandle_t>, const h, portions[p].destination_halts ) {
					leaving_halts[p].append( h );
				}
			}
		}

		// fork: a full train leaves; whoever still waits for its next stops missed it and may overcrowd the next one
		for(  int p=0;  p<(is_coupled_primary() ? 2 : 1);  p++  ) {
			if(  has_crowd[p]  &&  !space_left[p][0]  &&  (!portions[p].schedule->allows_standing()  ||  !space_left[p][1])  ) {
				halt->mark_missed_connection( goods_manager_t::passengers, portions[p].destination_halts );
			}
		}

		calc_speedbonus_kmh();

		// add available capacity after loading(!) to statistics
		for (unsigned i = 0; i<anz_vehikel; i++) {
			const vehicle_t *v = get_vehikel(i);
			get_vehicle_owner(i)->book( v->get_cargo_max() > v->get_total_cargo() ? v->get_cargo_max()-v->get_total_cargo() : 0, CONVOI_CAPACITY);
		}

		// Advance schedule
		schedule->advance();
		state = ROUTING_1;
		loading_limit = 0;
		if(  coupled_convoi.is_bound()  ) {
			coupled_convoi->loading_limit = 0;
		}
	}

	INT_CHECK( "convoi_t::hat_gehalten" );

	// at least wait the minimum time for loading
	wait_lock = time;
}


bool convoi_t::arrived_before(const convoi_t *other) const
{
	const sint32 diff = (sint32)(arrived_time - other->arrived_time);
	if(  diff != 0  ) {
		return diff < 0;
	}
	if(  self.get_id() != other->self.get_id()  ) {
		return self.get_id() < other->self.get_id();
	}
	// the same convoy (or both unbound): compare where they live, never both first
	return this < other;
}


// fork: position of h in halts, -1 if not there
static sint32 find_halt(const vector_tpl<halthandle_t> &halts, halthandle_t h)
{
	for(  uint32 i=0;  i<halts.get_count();  i++  ) {
		if(  halts[i] == h  ) {
			return (sint32)i;
		}
	}
	return -1;
}


// fork: rough ticks until a convoy leaving after 'dep' ticks gets 'tiles' away at its top speed
// (the tiles<<20/speed estimate of the passing hold), each stop on the way costing 'per_stop'
static sint64 estimate_arrival(sint64 dep, uint32 tiles, sint32 speed, sint32 stops_before, sint64 per_stop)
{
	return dep + (((sint64)tiles << 20) / (speed > 0 ? speed : 1)) + stops_before * per_stop;
}


void convoi_t::take_boarded_passengers()
{
	const halthandle_t halt = leaving_halt;
	leaving_halt = halthandle_t();
	if(  !halt.is_bound()  ||  anz_vehikel == 0  ||  haltestelle_t::get_halt( fahr[0]->get_pos(), owner ) != halt  ) {
		return;
	}

	// what a stop on the way costs in the estimate
	const sint64 per_stop = welt->has_calendar() ? welt->calendar_minutes_to_ticks( 2 ) : (sint64)(welt->ticks_per_world_month >> 8);
	uint32 moved_total = 0;

	// the trains loading there, and those held at the platform by their exit signal
	vector_tpl<convoi_t *> others;
	FOR( slist_tpl<convoihandle_t>, const &other_h, halt->get_loading_convois() ) {
		if(  other_h.is_bound()  &&  other_h != self  &&  other_h->get_state() == LOADING  &&  other_h->get_owner() == owner  ) {
			others.append( other_h.get_rep() );
		}
	}
	FOR( vector_tpl<convoihandle_t>, const other_h, welt->convoys() ) {
		if(  other_h != self  &&  other_h->get_owner() == owner  &&  other_h->is_platform_held()  &&  other_h->leaving_halt == halt  ) {
			others.append( other_h.get_rep() );
		}
	}

	for(  int p=0;  p<2;  p++  ) {
		const vector_tpl<halthandle_t> &ours = leaving_halts[p];
		if(  ours.empty()  ||  (p==1  &&  !is_coupled_primary())  ) {
			continue;
		}
		const convoi_t *const part = p==0 ? this : coupled_convoi.get_rep();
		const bool standing = part->get_schedule()->allows_standing();
		// only the vehicles that stood at the platform, of this part of the train
		const uint8 first = p==0 ? 0 : coupled_first;
		const uint8 end = (uint8)min( leaving_loadable, p==0  &&  is_coupled_primary() ? coupled_first : anz_vehikel );

		FOR( vector_tpl<convoi_t *>, const other, others ) {
			// held at the platform: its schedule has moved on, and nobody knows when its signal clears
			const bool other_held = other->get_state() != LOADING;

			// when does it leave? (worked out once it matters)
			bool other_known = false, other_leaves = false;
			sint64 other_dep = 0;
			vector_tpl<halthandle_t> other_halts[2];
			bool other_halts_done[2] = { false, false };
			bool other_changed = false;

			for(  uint8 i=0;  i<other->anz_vehikel;  i++  ) {
				vehicle_t *const sv = other->fahr[i];
				const goods_desc_t *const type = sv->get_cargo_type();
				if(  sv->get_total_cargo() == 0  ||  (type != goods_manager_t::passengers  &&  type != goods_manager_t::mail)  ) {
					continue;
				}
				// the next stops of those who boarded here
				// (fork: through riders and those on an extra service also by the change they had planned)
				vector_tpl<halthandle_t> vias;
				FOR( slist_tpl<ware_t>, const &w, sv->get_cargo() ) {
					if(  w.boarded_here  &&  w.menge > 0  ) {
						vias.append_unique( w.get_zwischenziel() );
						if(  w.planned_via.is_bound()  ) {
							vias.append_unique( w.planned_via );
						}
					}
				}
				const int op = (other->is_coupled_primary()  &&  i >= other->coupled_first) ? 1 : 0;

				FOR( vector_tpl<halthandle_t>, const via, vias ) {
					const sint32 our_idx = find_halt( ours, via );
					if(  our_idx < 0  ) {
						continue;
					}

					// no later than with their own train
					if(  !other_halts_done[op]  &&  !other_held  ) {
						other_halts_done[op] = true;
						const convoi_t *const c = op==0 ? other : other->coupled_convoi.get_rep();
						bool next_depot = false;
						collect_destination_halts( c->schedule, halt, owner, other_halts[op], next_depot );
					}
					// (held at the platform: the halts it loaded for when it finished loading)
					sint32 their_idx = find_halt( other_held ? other->leaving_halts[op] : other_halts[op], via );
					if(  their_idx < 0  ) {
						// fork: a through train passing that change counts as getting there after the stops before it
						const convoi_t *const c = op==0 ? other : other->coupled_convoi.get_rep();
						const ride_rules_t *const rr = c->get_ride_rules_at( halt );
						const ride_cut_t *const cut = rr ? rr->get_cut( via ) : NULL;
						if(  cut  ) {
							their_idx = (sint32)cut->from;
						}
					}
					if(  their_idx >= 0  ) {
						if(  !other_known  ) {
							other_known = true;
							sint64 minutes;
							bool latest;
							if(  other_held  ) {
								// waits for its signal, no telling how long: we are sooner
							}
							else if(  other->get_planned_departure( minutes, latest )  ) {
								other_leaves = true;
								const sint64 now = welt->get_calendar_minutes();
								other_dep = minutes > now ? welt->calendar_minutes_to_ticks( minutes - now ) : 0;
							}
							else if(  other->is_ready_to_depart()  &&  (!other->is_coupled_primary()  ||  other->coupled_convoi->is_ready_to_depart())  ) {
								// (not timetabled) it goes as soon as it can
								other_leaves = true;
							}
							else if(  !welt->has_calendar()  &&  other->schedule->get_current_entry().has_waiting_time()  ) {
								other_leaves = true;
								const sint64 waited = (sint64)(uint32)(welt->get_ticks() - other->arrived_time);
								other_dep = (sint64)other->schedule->get_current_entry().get_waiting_ticks() - waited;
								if(  other_dep < 0  ) {
									other_dep = 0;
								}
							}
							// else it waits for its load, no telling how long: we are sooner
						}
						if(  other_leaves  ) {
							const uint32 tiles = koord_distance( halt->get_basis_pos(), via->get_basis_pos() );
							if(  estimate_arrival( 0, tiles, get_min_top_speed(), our_idx, per_stop ) > estimate_arrival( other_dep, tiles, other->get_min_top_speed(), their_idx, per_stop )  ) {
								continue;
							}
						}
					}
					// (their_idx < 0: their train does not even go there any more)

					// room: seats first, then standing places if allowed
					uint32 room = 0;
					for(  uint8 j=first;  j<end;  j++  ) {
						const vehicle_t *v = fahr[j];
						if(  v->get_cargo_type()->get_catg_index() != type->get_catg_index()  ) {
							continue;
						}
						const uint16 limit = standing  &&  v->can_carry_crowd() ? v->get_standing_max() : v->get_cargo_max();
						if(  v->get_total_cargo() < limit  ) {
							room += limit - v->get_total_cargo();
						}
					}
					if(  room == 0  ) {
						continue;
					}

					slist_tpl<ware_t> moving;
					const uint16 sv_free_before = sv->get_cargo_max() > sv->get_total_cargo() ? sv->get_cargo_max() - sv->get_total_cargo() : 0;
					const uint16 taken = sv->take_boarded( via, (uint16)min( room, 65535u ), moving );
					if(  taken == 0  ) {
						continue;
					}
					for(  int layer=0;  layer<2  &&  !moving.empty();  layer++  ) {
						for(  uint8 j=first;  j<end;  j++  ) {
							vehicle_t *v = fahr[j];
							if(  v->get_cargo_type()->get_catg_index() != type->get_catg_index()  ) {
								continue;
							}
							if(  layer==1  &&  !(standing  &&  v->can_carry_crowd())  ) {
								continue;
							}
							const uint16 limit = layer==0 ? v->get_cargo_max() : v->get_standing_max();
							const uint16 free_before = v->get_cargo_max() > v->get_total_cargo() ? v->get_cargo_max() - v->get_total_cargo() : 0;
							bool added = false;
							FOR( slist_tpl<ware_t>, &w, moving ) {
								added |= v->add_cargo( w, limit ) > 0;
							}
							if(  added  ) {
								// the free capacity was booked at departure already
								const uint16 free_after = v->get_cargo_max() > v->get_total_cargo() ? v->get_cargo_max() - v->get_total_cargo() : 0;
								get_vehicle_owner(j)->book( (sint64)free_after - (sint64)free_before, CONVOI_CAPACITY );
								v->calc_image();
							}
						}
						// drop what is placed
						for(  slist_tpl<ware_t>::iterator k = moving.begin();  k != moving.end();  ) {
							if(  (*k).menge == 0  ) {
								k = moving.erase( k );
							}
							else {
								++k;
							}
						}
					}
					// whatever did not fit after all goes back (should not happen)
					uint16 back = 0;
					FOR( slist_tpl<ware_t>, &w, moving ) {
						w.boarded_here = 1;
						back += sv->add_cargo( w, 65535 );
					}
					moved_total += taken - back;
					if(  other_held  ) {
						// its free capacity was booked when it finished loading
						const uint16 sv_free_after = sv->get_cargo_max() > sv->get_total_cargo() ? sv->get_cargo_max() - sv->get_total_cargo() : 0;
						other->get_vehicle_owner(i)->book( (sint64)sv_free_after - (sint64)sv_free_before, CONVOI_CAPACITY );
					}
					sv->calc_image();
					other_changed = true;
				}
			}

			if(  other_changed  ) {
				other->calc_loading();
				other->freight_info_resort = true;
				if(  other->is_coupled_primary()  ) {
					other->coupled_convoi->calc_loading();
					other->coupled_convoi->freight_info_resort = true;
				}
			}
		}
	}

	if(  moved_total > 0  ) {
		DBG_MESSAGE( "convoi_t::take_boarded_passengers()", "%s leaves %s first and takes over %u boarded elsewhere", get_name(), halt->get_name(), moved_total );
		calc_loading();
		freight_info_resort = true;
		if(  is_coupled_primary()  ) {
			coupled_convoi->calc_loading();
			coupled_convoi->freight_info_resort = true;
		}
	}
}


void convoi_t::load_while_held()
{
	if(  !boards_while_held()  ) {
		return;
	}
	const halthandle_t halt = leaving_halt;
	convoi_t *const joined = is_coupled_primary() ? coupled_convoi.get_rep() : NULL;
	bool changed = false;
	uint32 time = 0;

	// the vehicles at the platform: seats first, standing places once no seat of that part of the train is free
	bool seat_left[2] = { false, false };
	for(  uint8 layer=0;  layer<2;  layer++  ) {
		// as in hat_gehalten: once a vehicle was left unfilled, the stop has no more of that kind for this part
		const goods_desc_t *unfilled[2] = { NULL, NULL };
		for(  uint8 i=0;  i<anz_vehikel;  i++  ) {
			const int p = (joined  &&  i>=coupled_first) ? 1 : 0;
			vehicle_t *v = fahr[i];
			if(  leaving_halts[p].empty()  ||  haltestelle_t::get_halt( v->get_pos(), owner ) != halt  ) {
				continue;
			}
			uint16 limit = v->get_cargo_max();
			if(  layer==1  ) {
				const convoi_t *const part = p==0 ? this : joined;
				if(  seat_left[p]  ||  !v->can_carry_crowd()  ||  !part->get_schedule()->allows_standing()  ) {
					continue;
				}
				limit = v->get_standing_max();
			}
			if(  v->get_total_cargo() < limit  &&  (unfilled[p]==NULL  ||  !unfilled[p]->is_interchangeable( v->get_cargo_type() ))  ) {
				const uint16 free_before = v->get_cargo_max() > v->get_total_cargo() ? v->get_cargo_max() - v->get_total_cargo() : 0;
				const convoi_t *const part = p==0 ? this : joined;
				const uint16 amount = v->load_cargo( halt, leaving_halts[p], limit, false, part->get_ride_rules_at( halt ) );
				if(  amount  ) {
					// the free capacity was booked at departure already
					const uint16 free_after = v->get_cargo_max() > v->get_total_cargo() ? v->get_cargo_max() - v->get_total_cargo() : 0;
					get_vehicle_owner(i)->book( (sint64)free_after - (sint64)free_before, CONVOI_CAPACITY );
					time = max( time, (amount*v->get_desc()->get_loading_time()) / max(v->get_cargo_max(), 1) );
					v->mark_image_dirty( v->get_image(), 0 );
					v->calc_image();
					changed = true;
				}
				if(  v->get_total_cargo() < limit  ) {
					unfilled[p] = v->get_cargo_type();
				}
			}
			if(  layer==0  &&  v->can_carry_crowd()  &&  v->get_total_cargo() < v->get_cargo_max()  ) {
				seat_left[p] = true;
			}
		}
	}

	if(  changed  ) {
		platform_boarded = true;
		// boarding takes its time, as while loading
		wait_lock = max( wait_lock, (sint32)time );
		halt->recalc_status();
		calc_loading();
		freight_info_resort = true;
		if(  joined  ) {
			joined->calc_loading();
			joined->freight_info_resort = true;
		}
	}
}


void convoi_t::mark_missed_after_hold()
{
	const halthandle_t halt = leaving_halt;
	if(  !platform_boarded  ||  !halt.is_bound()  ) {
		return;
	}
	platform_boarded = false;
	const bool joined = is_coupled_primary();
	for(  int p=0;  p<(joined ? 2 : 1);  p++  ) {
		if(  leaving_halts[p].empty()  ) {
			continue;
		}
		const schedule_t *const sched = p==0 ? schedule : coupled_convoi->get_schedule();
		bool has_crowd = false, seat_left = false, standing_left = false;
		for(  uint8 i=0;  i<anz_vehikel;  i++  ) {
			const vehicle_t *v = fahr[i];
			if(  (joined  &&  i>=coupled_first ? 1 : 0) != p  ||  !v->can_carry_crowd()  ||  haltestelle_t::get_halt( v->get_pos(), owner ) != halt  ) {
				continue;
			}
			has_crowd = true;
			seat_left |= v->get_total_cargo() < v->get_cargo_max();
			standing_left |= v->get_total_cargo() < v->get_standing_max();
		}
		if(  has_crowd  &&  !seat_left  &&  (!sched->allows_standing()  ||  !standing_left)  ) {
			halt->mark_missed_connection( goods_manager_t::passengers, leaving_halts[p] );
		}
	}
}


bool convoi_t::is_ready_to_depart() const
{
	const schedule_entry_t &entry = schedule->get_current_entry();
	if(  loading_level >= loading_limit  ||  no_load  ||  !entry.loads()  ) {
		return true;
	}
	return entry.has_waiting_time()  &&  welt->get_ticks() - arrived_time > entry.get_waiting_ticks();
}


bool convoi_t::get_planned_departure(sint64 &minutes, bool &latest) const
{
	if(  state != LOADING  ||  !welt->has_calendar()  ||  schedule == NULL  ||  schedule->empty()  ) {
		return false;
	}
	const schedule_entry_t &entry = schedule->get_current_entry();
	const sint64 now = welt->get_calendar_minutes();
	// when will the loading rules let us go?
	sint64 ready_at = now;
	latest = false;
	if(  !is_ready_to_depart()  ) {
		if(  !entry.has_waiting_time()  ) {
			// waits for its load, no telling how long
			return false;
		}
		ready_at = max( now, welt->get_calendar_minutes_at( arrived_time + entry.get_waiting_ticks() ) );
		latest = true;
	}
	if(  is_coupled_primary()  &&  !coupled_convoi->is_ready_to_depart()  ) {
		// fork, coupling: the joined train's loading rules hold us too
		const convoi_t *c = coupled_convoi.get_rep();
		const schedule_entry_t &c_entry = c->schedule->get_current_entry();
		if(  !c_entry.has_waiting_time()  ) {
			return false;
		}
		ready_at = max( ready_at, welt->get_calendar_minutes_at( c->arrived_time + c_entry.get_waiting_ticks() ) );
		latest = true;
	}
	if(  couple_wait_since  ) {
		// fork, coupling: waiting for the partner, but not longer than this
		uint16 max_wait;
		linehandle_t partner_line;
		uint8 partner_entry;
		if(  expects_partner( max_wait, partner_line, partner_entry )  ) {
			minutes = max( ready_at, welt->get_calendar_minutes_at( couple_wait_since + (uint32)welt->calendar_minutes_to_ticks( max_wait ) ) );
			latest = true;
			return true;
		}
	}
	if(  line.is_bound()  &&  entry.has_timetable()  &&  !no_load  ) {
		sint64 slot;
		if(  running_late  &&  line->get_late_departure_slot( self, late_slot, slot )  ) {
			// fork, coupling: late, in a slot that is due already
			if(  slot >= 0  ) {
				minutes = ready_at;
				return true;
			}
		}
		return line->get_planned_departure( self, ready_at, minutes );
	}
	if(  latest  ) {
		minutes = ready_at;
		return true;
	}
	return false;
}


sint32 convoi_t::get_departure_delay() const
{
	if(  !departure_pending  ||  departure_delay == NO_DEPARTURE_DELAY  ) {
		return departure_delay;
	}
	// a joined train stands as long as the train it rides with
	const uint32 standing = state == COUPLED  &&  coupled_convoi.is_bound() ? coupled_convoi->departure_standing : departure_standing;
	const sint64 d = (sint64)departure_delay + standing_minutes( standing );
	return d > 0x7FFFFFFF ? 0x7FFFFFFF : (sint32)d;
}


void convoi_t::start_departure_delay_count()
{
	departure_pending = departure_delay != NO_DEPARTURE_DELAY;
	departure_standing = 0;
}


void convoi_t::finish_departure_delay()
{
	if(  !departure_pending  ) {
		departing_entry = 255;
		return;
	}
	departure_delay = get_departure_delay();
	if(  is_coupled_primary()  &&  coupled_convoi->departure_pending  ) {
		convoi_t *const joined = coupled_convoi.get_rep();
		joined->departure_delay = joined->get_departure_delay();
		joined->departure_pending = false;
		joined->departure_standing = 0;
		joined->departing_entry = 255;
	}
	departure_pending = false;
	departure_standing = 0;
	departing_entry = 255;
}


bool convoi_t::is_leaving_stop(uint8 entry) const
{
	if(  !departure_pending  ||  departing_entry != entry  ||  state == NO_ROUTE  ) {
		return false;
	}
	// held at the platform or standing before its exit signal (a joined train stands with its primary);
	// once it moves, every slot that began while it stood is booked already (book_slots_while_held)
	const convoi_t *const mover = state == COUPLED  &&  coupled_convoi.is_bound() ? coupled_convoi.get_rep() : this;
	return mover->akt_speed == 0;
}


bool convoi_t::is_way_out_over(const convoi_t *other) const
{
	// (a joined train runs on its primary's route)
	const convoi_t *const mover = state == COUPLED  &&  coupled_convoi.is_bound() ? coupled_convoi.get_rep() : this;
	if(  mover->anz_vehikel == 0  ||  other->anz_vehikel == 0  ) {
		return false;
	}
	if(  mover->is_parked_in_bay()  ) {
		// its way out begins in the lane of its layover tile: a bus standing there (one too long for a bay)
		// goes first, else each waits for the other (Praha, Suchdol 2026-10-28: line 107 for two hours)
		// (a bus longer than a tile: the lane of every tile of its bay)
		for(  uint8 j = 0;  j < other->anz_vehikel;  j++  ) {
			const koord3d p = other->fahr[j]->get_pos();
			if(  (p == mover->layover_pos  ||  mover->layover_tiles.is_contained( p ))  &&  !other->fahr[j]->is_off_lane()  ) {
				return true;
			}
		}
	}
	const route_t *const r = mover->get_route();
	for(  uint32 i = mover->fahr[0]->get_route_index();  i < r->get_count();  i++  ) {
		const koord3d &pos = r->at( i );
		for(  uint8 j = 0;  j < other->anz_vehikel;  j++  ) {
			if(  other->fahr[j]->get_pos() == pos  ) {
				return true;
			}
		}
	}
	return false;
}


void convoi_t::book_slots_while_held()
{
	// held past the start of the next slot, we leave in that one: the next train of the line waits for
	// the slot after it instead of leaving right behind us (not while departing_entry may still be one
	// of the old schedule)
	if(  departing_entry != 255  &&  line.is_bound()  &&  !line_update_pending.is_bound()  &&  is_leaving_stop( departing_entry )
		&&  !line->is_way_out_over_waiting( this, departing_entry )  ) {
		line->book_slot_left_in( departing_entry );
	}
}


bool convoi_t::has_missed_slot() const
{
	// a train running late or holding a slot for its partner has a slot of its own; with a train of the
	// line ahead of it at this stop, the slot was that one's (it goes first)
	return state == LOADING  &&  line.is_bound()  &&  !no_load  &&  !running_late  &&  couple_hold_slot < 0
		&&  line->is_last_slot_missed( self )  &&  line->count_earlier_waiting( self ) == 0;
}


bool convoi_t::append_departure_text(cbuffer_t &buf) const
{
	// fork, stand bays: where at a layover or stand tile it stands
	enum { BAYS_NONE, BAYS_WAITING, BAYS_STAND, BAYS_LANE_TAKEN, BAYS_LANE_SIDE } bays = BAYS_NONE;
	cbuffer_t stand;
	if(  state==LOADING  &&  anz_vehikel>0  &&  fahr[0]->get_waytype()==road_wt  ) {
		const koord3d here = fahr[0]->get_pos();
		const grund_t *gr = welt->lookup( here );
		if(  get_layover_kind( gr )  ) {
			if(  is_parked_in_bay()  &&  layover_pos==here  ) {
				bays = get_bay_role( gr, layover_bay )==BAY_STAND ? BAYS_STAND : BAYS_WAITING;
			}
			else if(  get_needed_bay_role( here )==BAY_STAND  ) {
				bays = get_stand_bay( gr, fahr[0]->get_direction() )>=0 ? BAYS_LANE_TAKEN : BAYS_LANE_SIDE;
			}
			if(  bays==BAYS_STAND  ||  bays==BAYS_LANE_TAKEN  ) {
				// the number of the stand (the platform of this tile and direction)
				halthandle_t halt = haltestelle_t::get_halt( here, get_owner() );
				if(  halt.is_bound()  ) {
					FOR( vector_tpl<platform_t *>, const p, halt->get_platforms() ) {
						if(  p->kind==platform_t::STAND  &&  p->contains( here )  &&  (p->dir & fahr[0]->get_direction())  &&  p->number[0]  ) {
							stand.append( p->number );
							break;
						}
					}
				}
			}
		}
	}
	if(  bays!=BAYS_NONE  ) {
		const halthandle_t halt = haltestelle_t::get_halt( fahr[0]->get_pos(), get_owner() );
		switch(  bays  ) {
			case BAYS_WAITING:
				buf.printf( translator::translate("Waiting at %s"), halt.is_bound() ? halt->get_name() : "?" );
				break;
			case BAYS_STAND:
				if(  stand.len()  ) {
					buf.printf( translator::translate("Loading at stand %s"), (const char *)stand );
				}
				else {
					buf.append( translator::translate("Loading at the stand") );
				}
				break;
			case BAYS_LANE_TAKEN:
				if(  stand.len()  ) {
					buf.printf( translator::translate("Loading in the lane, stand %s taken"), (const char *)stand );
				}
				else {
					buf.append( translator::translate("Loading in the lane, the stand is taken") );
				}
				break;
			default:
				buf.append( translator::translate("Loading in the lane: no stand bay this way") );
				break;
		}
	}
	sint64 slot = 0;
	bool latest = false;
	if(  !get_planned_departure( slot, latest )  ) {
		return bays!=BAYS_NONE;
	}
	const sint64 now = welt->get_calendar_minutes();
	const karte_t::calendar_date_t date = welt->get_calendar_date( slot );
	const karte_t::calendar_date_t today = welt->get_calendar_date( now );
	if(  bays==BAYS_WAITING  ) {
		buf.printf( translator::translate(" until %02d:%02d"), date.hour, date.minute );
	}
	else {
		if(  bays!=BAYS_NONE  ) {
			buf.append( ". " );
		}
		buf.printf( translator::translate(latest ? "Departure: by %02d:%02d" : "Departure: %02d:%02d"), date.hour, date.minute );
	}
	if(  date.day_number != today.day_number  ) {
		buf.printf( " +%dd", (int)(date.day_number - today.day_number) );
	}
	if(  slot > now  ) {
		buf.printf( translator::translate(" (in %d min)"), (int)(slot - now) );
	}
	else {
		buf.append( translator::translate(" (now)") );
	}
	const uint32 ahead = line.is_bound()  &&  schedule->get_current_entry().has_timetable() ? line->count_earlier_waiting( self ) : 0;
	if(  ahead > 0  ) {
		buf.printf( translator::translate(", %d ahead"), (int)ahead );
	}
	// fork, platforms: the track or stand it leaves from ("track 3 instead of 7" when sent elsewhere; the stand
	// bay texts say it already)
	halthandle_t halt = haltestelle_t::get_halt( schedule->get_current_entry().pos, get_owner() );
	if(  halt.is_bound()  &&  bays==BAYS_NONE  ) {
		sint32 planned = -1, now_at = -1;
		platforms_t::get_platforms_of( halt, schedule, schedule->get_current_stop(), line, this, planned, now_at );
		const vector_tpl<platform_t *> &list = halt->get_platforms();
		const sint32 at = now_at >= 0 ? now_at : planned;
		if(  at >= 0  &&  list[at]->number[0]  ) {
			buf.append( ", " );
			platforms_t::get_platform_text( buf, list[at] );
			if(  now_at >= 0  &&  planned >= 0  &&  now_at != planned  &&  list[planned]->number[0]  &&  strcmp( list[planned]->number, list[now_at]->number )  ) {
				buf.printf( translator::translate( " instead of %s" ), list[planned]->number );
			}
		}
	}
	return true;
}


bool convoi_t::append_wait_reason(cbuffer_t &buf) const
{
	if(  passing_hold_for.is_bound()  ) {
		// waiting at the stop for a passing train to go by
		buf.printf( translator::translate("Waiting for %s to pass"), passing_hold_for->get_name() );
		return true;
	}
	if(  section_hold_for.is_bound()  &&  section_wait == SECTION_WAIT_HOLD  ) {
		// at the platform signal: a faster train coming through the station goes first
		if(  is_platform_held()  &&  boards_while_held()  ) {
			buf.printf( translator::translate("Held at the platform, boarding (%i%%)"), loading_level );
			buf.append( ": " );
		}
		buf.printf( translator::translate("Waiting for %s to pass"), section_hold_for->get_name() );
		return true;
	}
	const bool waiting = state>=WAITING_FOR_CLEARANCE  &&  state<=CAN_START_TWO_MONTHS  &&  state!=SELF_DESTRUCT;
	if(  layover_phase==LAYOVER_QUEUED  &&  waiting  ) {
		// fork: every bay of the layover stop is taken
		const halthandle_t halt = haltestelle_t::get_halt( layover_pos, owner );
		buf.printf( translator::translate("Waiting for a free layover bay at %s"), halt.is_bound() ? halt->get_name() : "?" );
		return true;
	}
	if(  is_waiting_in_stand()  &&  waiting  &&  !route.empty()  ) {
		// fork, stand bays: in its stand until a waiting bay of its layover is free (may_leave_stand)
		const halthandle_t halt = haltestelle_t::get_halt( route.back(), owner );
		buf.printf( translator::translate("Waiting in the stand for a free layover bay at %s"), halt.is_bound() ? halt->get_name() : "?" );
		return true;
	}
	if(  is_platform_held()  ) {
		// still at the stop position until the platform signal ahead clears, boarding meanwhile
		if(  boards_while_held()  ) {
			buf.printf( translator::translate("Held at the platform, boarding (%i%%)"), loading_level );
		}
		else {
			buf.append( translator::translate("Held at the platform") );
		}
		buf.append( ": " );
		if(  section_wait == SECTION_WAIT_NONE  ) {
			// an ordinary exit signal: the block after it is taken
			buf.append( translator::translate("Exit signal red") );
			return true;
		}
	}
	else if(  section_wait == SECTION_WAIT_NONE  ||  !waiting  ) {
		return false;
	}
	// at a platform signal or station boundary of a single-track line
	const char *halt_name = section_wait_halt.is_bound() ? section_wait_halt->get_name() : "?";
	switch(  section_wait  ) {
		case SECTION_WAIT_TRACK:
			buf.printf( translator::translate("No free track at %s"), halt_name );
			break;
		case SECTION_WAIT_LAST_TRACK:
			buf.printf( translator::translate("Keeping the last track at %s free"), halt_name );
			break;
		case SECTION_WAIT_ENTRY:
			buf.append( translator::translate("Waiting to enter the station") );
			break;
		case SECTION_WAIT_BLOCK:
			buf.append( translator::translate("Waiting at the block post") );
			break;
		case SECTION_WAIT_YIELD:
			buf.printf( translator::translate("Letting a train from %s through"), halt_name );
			break;
		default:
			buf.append( translator::translate("Waiting for the single track") );
			break;
	}
	return true;
}


sint64 convoi_t::calc_restwert() const
{
	sint64 result = 0;

	// fork, coupling: the joined train's vehicles count for the joined train
	for(uint i=0; i<get_own_vehicle_count(); i++) {
		result += fahr[i]->calc_sale_value();
	}
	return result;
}


/**
 * Calculate loading_level and loading_limit. This depends on current state (loading or not).
 */
void convoi_t::calc_loading()
{
	int fracht_max = 0;
	int fracht_menge = 0;
	// fork, coupling: a primary's load is that of its own vehicles, the joined train has its own
	for(unsigned i=0; i<get_own_vehicle_count(); i++) {
		const vehicle_t* v = fahr[i];
		fracht_max += v->get_cargo_max();
		fracht_menge += v->get_total_cargo();
	}
	loading_level = fracht_max > 0 ? (fracht_menge*100)/fracht_max : 100;
	loading_limit = 0; // will be set correctly from hat_gehalten() routine

	// since weight has changed
	recalc_data=true;
}


void convoi_t::calc_traction_sums(bool off_wire, bool both_under_wire, sint32 &gear_and_power, sint32 &top_speed, sint32 &running_costs) const
{
	gear_and_power = 0;
	top_speed = SPEED_UNLIMITED;
	running_costs = 0;
	for(  uint8 i=0;  i<anz_vehikel;  i++  ) {
		const vehicle_desc_t *desc = fahr[i]->get_desc();
		if(  is_traction_active( desc, traction_mixed, off_wire, both_under_wire )  ) {
			gear_and_power += desc->get_power()*desc->get_gear();
			top_speed = min( top_speed, kmh_to_speed( desc->get_topspeed() ) );
			running_costs -= desc->get_running_cost();
		}
	}
}


void convoi_t::recalc_traction(bool choose)
{
	bool has_electric = false;
	bool has_other = false;
	for(  uint8 i=0;  i<anz_vehikel;  i++  ) {
		const vehicle_desc_t *desc = fahr[i]->get_desc();
		if(  desc->get_power()  ) {
			if(  desc->get_engine_type()==vehicle_desc_t::electric  ) {
				has_electric = true;
			}
			else {
				has_other = true;
			}
		}
	}
	is_electric = has_electric  &&  !has_other;
	traction_mixed = has_electric  &&  has_other;

	traction_off_wire = false;
	if(  traction_mixed  ) {
		for(  uint8 i=0;  i<anz_vehikel;  i++  ) {
			const vehicle_desc_t *desc = fahr[i]->get_desc();
			if(  desc->get_power()  &&  desc->get_engine_type()==vehicle_desc_t::electric  &&  !fahr[i]->update_on_wire()  ) {
				traction_off_wire = true;
			}
		}
		if(  choose  ) {
			// the other engines pull under wires only if that gives a higher top speed with the current load
			sint64 total_weight = 0;
			for(  uint8 i=0;  i<anz_vehikel;  i++  ) {
				total_weight += fahr[i]->get_total_weight();
			}
			sint32 power_electric, top_electric, power_both, top_both, costs;
			calc_traction_sums( false, false, power_electric, top_electric, costs );
			calc_traction_sums( false, true, power_both, top_both, costs );
			traction_both_under_wire = total_weight > 0  &&
				calc_max_speed( power_both, total_weight, top_both ) > calc_max_speed( power_electric, total_weight, top_electric );
		}
	}
	else {
		traction_both_under_wire = false;
	}

	if(  traction_mixed  ) {
		// the limits in both modes, for route checks of tiles with and without catenary
		sint32 power, costs;
		calc_traction_sums( false, traction_both_under_wire, power, traction_top_speed_under_wire, costs );
		calc_traction_sums( true, false, power, traction_top_speed_off_wire, costs );
	}

	const sint32 old_gear_and_power = sum_gear_and_power;
	const sint32 old_top_speed = min_top_speed;
	calc_traction_sums( traction_off_wire, traction_both_under_wire, sum_gear_and_power, min_top_speed, sum_running_costs );
	for(  uint8 i=0;  i<anz_vehikel;  i++  ) {
		fahr[i]->set_idle( !is_traction_active( fahr[i]->get_desc(), traction_mixed, traction_off_wire, traction_both_under_wire ) );
	}
	if(  old_gear_and_power != sum_gear_and_power  ||  old_top_speed != min_top_speed  ) {
		recalc_speed_limit = true;
		// other road vehicles judge overtaking by the speed this convoy reaches with the engines that pull now
		if(  anz_vehikel > 0  &&  front()->get_overtaker()  ) {
			sint64 total_weight = 0;
			for(  uint8 i=0;  i<anz_vehikel;  i++  ) {
				total_weight += fahr[i]->get_total_weight();
			}
			if(  total_weight > 0  ) {
				max_power_speed = calc_max_speed( sum_gear_and_power, total_weight, min_top_speed );
			}
		}
	}
}


uint32 convoi_t::get_active_power() const
{
	uint32 power = 0;
	for(  uint8 i=0;  i<anz_vehikel;  i++  ) {
		if(  !fahr[i]->is_idle()  ) {
			power += fahr[i]->get_desc()->get_power();
		}
	}
	return power;
}


sint32 convoi_t::calc_traction_max_speed(uint64 total_weight, bool off_wire) const
{
	sint32 power, top_speed, costs;
	if(  !traction_mixed  ) {
		calc_traction_sums( false, false, power, top_speed, costs );
		return calc_max_speed( power, total_weight, top_speed );
	}
	if(  off_wire  ) {
		calc_traction_sums( true, false, power, top_speed, costs );
		return calc_max_speed( power, total_weight, top_speed );
	}
	calc_traction_sums( false, false, power, top_speed, costs );
	const sint32 speed_electric = calc_max_speed( power, total_weight, top_speed );
	calc_traction_sums( false, true, power, top_speed, costs );
	return max( speed_electric, calc_max_speed( power, total_weight, top_speed ) );
}


void convoi_t::play_start_sound() const
{
	if(  !traction_mixed  ) {
		fahr[0]->play_sound();
		return;
	}
	for(  uint8 i=0;  i<anz_vehikel;  i++  ) {
		if(  fahr[i]->get_desc()->get_power()  &&  !fahr[i]->is_idle()  ) {
			fahr[i]->play_sound();
			return;
		}
	}
}


void convoi_t::calc_speedbonus_kmh()
{
	// fork: choose the engines for the current load first, this also sets min_top_speed
	recalc_traction( true );

	// init with default
	const sint32 cnv_min_top_kmh = speed_to_kmh( min_top_speed );
	speedbonus_kmh = cnv_min_top_kmh;
	// flying aircraft have 0 friction --> speed not limited by power, so just use top_speed
	if(  front()!=NULL  &&  front()->get_waytype() != air_wt  ) {
		sint32 total_max_weight = 0;
		sint32 total_weight = 0;
		for(  unsigned i=0;  i<anz_vehikel;  i++  ) {
			const vehicle_desc_t* const desc = fahr[i]->get_desc();
			total_max_weight += desc->get_weight();
			total_weight += fahr[i]->get_total_weight(); // convoi_t::sum_gesamweight may not be updated yet when this method is called...
			if(  desc->get_freight_type() == goods_manager_t::none  ) {
				; // nothing
			}
			else if(  desc->get_freight_type()->get_catg() == 0  ) {
				// use full weight for passengers, mail, and special goods
				total_max_weight += desc->get_freight_type()->get_weight_per_unit() * desc->get_capacity();
			}
			else {
				// use actual weight for regular goods
				total_max_weight += fahr[i]->get_cargo_weight();
			}
		}
		// very old vehicles have zero weight ...
		if(  total_weight>0  ) {

			// fork: under wires with the better choice of engines; the average of the speed limits
			// (sum_speed_limit) accounts for the slower sections off wires
			speedbonus_kmh = speed_to_kmh( calc_traction_max_speed( total_max_weight, false ) );
			if(  traction_mixed  ) {
				// credited per tile in add_running_cost(), so a slow section off wires lowers the average
				traction_power_speed_under_wire = calc_traction_max_speed( total_max_weight, false );
				traction_power_speed_off_wire = calc_traction_max_speed( total_max_weight, true );
			}

			// convoi overtakers use current actual weight for achievable speed
			if(  front()->get_overtaker()  ) {
				max_power_speed = calc_max_speed(sum_gear_and_power, total_weight, min_top_speed);
			}
		}
	}
}


// return the current bonus speed
sint32 convoi_t::get_speedbonus_kmh() const
{
	if(  distance_since_last_stop > 0  &&  front()!=NULL  &&  front()->get_waytype() != air_wt  ) {
		return min( speedbonus_kmh, (sint32)(sum_speed_limit / distance_since_last_stop) );
	}
	return speedbonus_kmh;
}


// return the current bonus speed
uint32 convoi_t::get_average_kmh() const
{
	if(  distance_since_last_stop > 0  ) {
		return sum_speed_limit / distance_since_last_stop;
	}
	return speedbonus_kmh;
}


/**
 * Schedule convois for self destruction. Will be executed
 * upon next sync step
 */
void convoi_t::self_destruct()
{
	line_update_pending = linehandle_t(); // does not bother to add it to a new line anyway ...
	// convois in depot are not contained in the map array!
	if(state==INITIAL) {
		destroy();
	}
	else {
		// fork, coupling: a joined train parts from the leading one now. In the state SELF_DESTRUCT it would count as a
		// leading one itself, and when both are removed in one step each would take the other's vehicles
		if(  (state==COUPLED  ||  state==UNCOUPLING)  &&  coupled_convoi.is_bound()  &&  coupled_convoi->coupled_convoi==self  ) {
			coupled_convoi->detach_coupled_vehicles();
		}
		state = SELF_DESTRUCT;
		wait_lock = 0;
	}
}


/**
 * Helper method to remove convois from the map that cannot
 * removed normally (i.e. by sending to a depot) anymore.
 * This is a workaround for bugs in the game.
 */
void convoi_t::destroy()
{
	release_claim( true );
	release_layover();
	clear_section();
	set_section_wait( SECTION_WAIT_NONE, halthandle_t() );

	// fork, coupling: part from the other train first
	if(  coupled_convoi.is_bound()  ) {
		convoi_t *other = coupled_convoi.get_rep();
		if(  other->coupled_convoi==self  &&  other->is_coupled_primary()  ) {
			// we are joined to it: our vehicles leave its train (and the map, below)
			other->detach_coupled_vehicles();
		}
		else if(  is_coupled_primary()  ) {
			release_coupled_in_place();
		}
		coupled_convoi = convoihandle_t();
	}
	if(  handover_to.is_bound()  ) {
		// the train we uncoupled takes the platform when it is free
		handover_to = convoihandle_t();
	}

	// can be only done here, with a valid convoihandle ...
	if(fahr[0]) {
		fahr[0]->set_convoi(NULL);
	}

	if(  state == INITIAL  ) {
		// in depot => not on map
		for(  uint8 i = anz_vehikel;  i-- != 0;  ) {
			fahr[i]->set_flag( obj_t::not_on_map );
		}
	}
	state = SELF_DESTRUCT;

	if(schedule!=NULL  &&  !schedule->is_editing_finished()) {
		destroy_win((ptrdiff_t)schedule);
	}

	if(  line.is_bound()  ) {
		// needs to be done here to remove correctly ware catg from lines
		unset_line();
		delete schedule;
		schedule = NULL;
	}

	// pay the current value
	owner->book_new_vehicle( calc_restwert(), get_pos().get_2d(), fahr[0] ? fahr[0]->get_desc()->get_waytype() : ignore_wt );

	// fork: the autoblocks of the blocks we held
	const bool ab_on_map = anz_vehikel>0  &&  !fahr[0]->get_flag( obj_t::not_on_map );
	const koord3d ab_front = ab_on_map ? fahr[0]->get_pos() : koord3d::invalid;
	const koord3d ab_rear = ab_on_map ? fahr[anz_vehikel-1]->get_pos() : koord3d::invalid;
	const waytype_t ab_wt = anz_vehikel>0 ? fahr[0]->get_waytype() : ignore_wt;

	for(  uint8 i = anz_vehikel;  i-- != 0;  ) {
		if(  !fahr[i]->get_flag( obj_t::not_on_map )  ) {
			// remove from rails/roads/crossings
			grund_t *gr = welt->lookup(fahr[i]->get_pos());
			fahr[i]->set_last( true );
			fahr[i]->leave_tile();
			if(  gr  &&  gr->ist_uebergang()  ) {
				gr->find<crossing_t>()->release_crossing(fahr[i]);
			}
			fahr[i]->set_flag( obj_t::not_on_map );

		}
		// no need to substract maintenance, since it is booked as running costs

		fahr[i]->discard_cargo();
		fahr[i]->cleanup(owner);
		delete fahr[i];
	}
	anz_vehikel = 0;
	if(  ab_on_map  ) {
		signal_t::refresh_autoblocks_around( ab_front, ab_rear, ab_wt );
	}

	delete this;
}


/**
 * Debug info nach stderr
 */
void convoi_t::dump() const
{
	dbg->debug("convoi::dump()",
		"\nanz_vehikel = %d\n"
		"wait_lock = %d\n"
		"owner_n = %d\n"
		"akt_speed = %d\n"
		"akt_speed_soll = %d\n"
		"sp_soll = %d\n"
		"state = %d\n"
		"statename = %s\n"
		"alte_richtung = %d\n"
		"jahresgewinn = %ld\n" // %lld crashes mingw now, cast gewinn to long ...
		"name = '%s'\n"
		"line_id = '%d'\n"
		"schedule = '%p'",
		(int)anz_vehikel,
		(int)wait_lock,
		(int)welt->sp2num(owner),
		(int)akt_speed,
		(int)akt_speed_soll,
		(int)sp_soll,
		(int)state,
		(const char *)(state_names[state]),
		(int)alte_richtung,
		(long)(jahresgewinn/100),
		(const char *)name_and_id,
		line.is_bound() ? line.get_id() : 0,
		(const void *)schedule );
}


void convoi_t::book(sint64 amount, int cost_type)
{
	assert(  cost_type<MAX_CONVOI_COST);

	financial_history[0][cost_type] += amount;
	if (line.is_bound()) {
		line->book( amount, simline_t::convoi_to_line_catgory(cost_type) );
	}
}


void convoi_t::init_financial_history()
{
	for (int j = 0; j<MAX_CONVOI_COST; j++) {
		for (size_t k = MAX_MONTHS; k-- != 0;) {
			financial_history[k][j] = 0;
		}
	}
}


sint64 convoi_t::get_purchase_cost() const
{
	sint64 purchase_cost = 0;
	for(  unsigned i = 0;  i < get_own_vehicle_count();  i++  ) {
		purchase_cost += fahr[i]->get_desc()->get_price();
	}
	return purchase_cost;
}


/**
* set line
* since convoys must operate on a copy of the route's schedule, we apply a fresh copy
*/
void convoi_t::set_line(linehandle_t org_line)
{
	// to remove a convoi from a line, call unset_line(); passing a NULL is not allowed!
	if(!org_line.is_bound()) {
		return;
	}
	if(  line.is_bound()  ) {
		unset_line();
	}
	else {
		// originally a lineless convoy -> unregister itself from stops as it now belongs to a line
		unregister_stops();
		// must trigger refresh if old schedule was not empty
		if (schedule  &&  !schedule->empty()) {
			welt->set_schedule_counter();
		}
	}
	line_update_pending = org_line;
	check_pending_updates();
}


/**
* unset line
* removes convoy from route without destroying its schedule
* => no need to recalculate connections!
*/
void convoi_t::unset_line()
{
	if(  line.is_bound()  ) {
DBG_DEBUG("convoi_t::unset_line()", "removing old destinations from line=%d, schedule=%p",line.get_id(),schedule);
		line->remove_convoy(self);
		line = linehandle_t();
		line_update_pending = linehandle_t();
	}
}


// matches two halts; if the pos is not identical, maybe the halt still is the same
bool convoi_t::matches_halt( const koord3d pos1, const koord3d pos2 )
{
	halthandle_t halt1 = haltestelle_t::get_halt(pos1, owner );
	return pos1==pos2  ||  (halt1.is_bound()  &&  halt1==haltestelle_t::get_halt( pos2, owner ));
}


// fork: is this entry a stop (halt or depot), not a waypoint?
bool convoi_t::is_stop_entry(const schedule_t *sched, uint8 idx) const
{
	const koord3d pos = sched->entries[idx].pos;
	const grund_t *gr = welt->lookup( pos );
	return haltestelle_t::get_halt( pos, owner ).is_bound()  ||  (gr  &&  gr->get_depot());
}


// fork: up to max stops after entry idx (waypoints skipped); returns how many
uint8 convoi_t::get_following_stops(const schedule_t *sched, uint8 idx, koord3d *stops, uint8 max) const
{
	uint8 n = 0;
	const uint8 count = sched->get_count();
	for(  uint8 i=1;  i<count  &&  n<max;  i++  ) {
		const uint8 j = (idx+i) % count;
		if(  is_stop_entry( sched, j )  ) {
			stops[n++] = sched->entries[j].pos;
		}
	}
	return n;
}


// fork: the stop before entry idx (waypoints skipped); invalid if there is none
koord3d convoi_t::get_previous_stop(const schedule_t *sched, uint8 idx) const
{
	const uint8 count = sched->get_count();
	for(  uint8 i=1;  i<count;  i++  ) {
		const uint8 j = (idx+count-i) % count;
		if(  is_stop_entry( sched, j )  ) {
			return sched->entries[j].pos;
		}
	}
	return koord3d::invalid;
}


// fork: after a line edit, the entry of sched at target (same tile or same halt) whose following
// stops match old_next best, in order and with stops added or removed in between; nearest to
// old_idx on a tie; -1 if none. Which entries count: IN_PLACE the stop before it is still old_prev
// or the stop after it is still old_next[0]; AFTER_REMOVED the stop before it is old_prev; ANY all.
int convoi_t::find_matching_entry(const schedule_t *sched, koord3d target, koord3d old_prev, const koord3d *old_next, uint8 old_n, int old_idx, uint8 mode)
{
	static const int weight[3] = { 4, 2, 1 };
	const uint8 count = sched->get_count();
	int best = -1, best_score = -1, best_dist = 0;
	for(  uint8 i=0;  i<count;  i++  ) {
		if(  !matches_halt( target, sched->entries[i].pos )  ) {
			continue;
		}
		koord3d next[3];
		const uint8 n = get_following_stops( sched, i, next, 3 );
		const koord3d prev = get_previous_stop( sched, i );
		const bool prev_same = old_prev!=koord3d::invalid  &&  prev!=koord3d::invalid  &&  matches_halt( old_prev, prev );
		if(  mode==MATCH_IN_PLACE  &&  !prev_same  &&  !(old_n>0  &&  n>0  &&  matches_halt( old_next[0], next[0] ))  ) {
			continue;
		}
		if(  mode==MATCH_AFTER_REMOVED  &&  !prev_same  ) {
			continue;
		}
		// the old following stops in order; each outweighs all later ones, so taking them greedily is best
		int score = 0;
		uint8 j = 0;
		for(  uint8 m=0;  m<old_n;  m++  ) {
			for(  uint8 t=j;  t<n;  t++  ) {
				if(  matches_halt( old_next[m], next[t] )  ) {
					score += weight[m];
					j = t+1;
					break;
				}
			}
		}
		const int d = abs( (int)i - old_idx );
		const int dist = min( d, count - d );
		if(  score > best_score  ||  (score == best_score  &&  dist < best_dist)  ) {
			best = i;
			best_score = score;
			best_dist = dist;
		}
	}
	return best;
}


// updates a line schedule and tries to find the best next station to go
void convoi_t::check_pending_updates()
{
	if(  line_update_pending.is_bound()  ) {
		// create dummy schedule
		if(  schedule==NULL  ) {
			schedule = create_schedule();
		}
		schedule_t* new_schedule = line_update_pending->get_schedule();
		if(  line != line_update_pending  ||  !same_schedule_entries( schedule, new_schedule )  ) {
			// fork: the delay of the last timetabled departure belongs to the old schedule
			departure_delay = NO_DEPARTURE_DELAY;
			departure_pending = false;
			departing_entry = 255;
			anchor_entry = 255;
		}
		int current_stop = schedule->get_current_stop(); // save current position of schedule
		bool is_same = false;
		bool is_depot = false;
		koord3d current = koord3d::invalid, depot = koord3d::invalid;

		if (schedule->empty() || new_schedule->empty()) {
			// was no entry or is no entry => goto  1st stop
			current_stop = 0;
		}
		else {
			// something to check for ...
			current = schedule->get_current_entry().pos;

			if(  current_stop<new_schedule->get_count() &&  current==new_schedule->entries[current_stop].pos  ) {
				// next pos is the same => keep the convoi state
				is_same = true;
			}
			else {
				// check depot first (must also keept this state)
				is_depot = (welt->lookup(current)  &&  welt->lookup(current)->get_depot() != NULL);

				if(is_depot) {
					// depot => current_stop+1 (depot will be restore later before this)
					depot = current;
					schedule->remove();
					current = schedule->get_current_entry().pos;
				}

				// fork: our stop stays our stop as long as it is still in the schedule in the same place (the stop
				// before or after it unchanged). The stock scoring compared entries at fixed distances, so an
				// edit in front of our entry that also shifted the next few (e.g. a waypoint inserted at the
				// start while we go to one of the last stops) made us skip a stop that was still there.
				koord3d old_next[3];
				const uint8 old_idx = schedule->get_current_stop();
				const uint8 old_n = get_following_stops( schedule, old_idx, old_next, 3 );
				const koord3d old_prev = get_previous_stop( schedule, old_idx );
				int found = find_matching_entry( new_schedule, current, old_prev, old_next, old_n, old_idx, MATCH_IN_PLACE );
				for(  uint8 k=0;  found<0  &&  k<old_n;  k++  ) {
					// our stop was removed (with the ones after it up to k): go to the first one still there
					found = find_matching_entry( new_schedule, old_next[k], old_prev, old_next+k+1, old_n-k-1, old_idx, MATCH_AFTER_REMOVED );
				}
				// everything around changed: our stop anywhere, else the next one still there
				if(  found<0  ) {
					found = find_matching_entry( new_schedule, current, old_prev, old_next, old_n, old_idx, MATCH_ANY );
				}
				for(  uint8 k=0;  found<0  &&  k<old_n;  k++  ) {
					found = find_matching_entry( new_schedule, old_next[k], old_prev, old_next+k+1, old_n-k-1, old_idx, MATCH_ANY );
				}
				if(  found<0  ) {
					// nothing matches => take the one from the line
					current_stop = new_schedule->get_current_stop();
				}
				else {
					current_stop = found;
				}
				// if we go to same, then we do not need route recalculation ...
				is_same = matches_halt(current,new_schedule->entries[current_stop].pos);
			}
		}

		// we may need to update the line and connection tables
		if(  !line.is_bound()  ) {
			line_update_pending->add_convoy(self);
		}
		line = line_update_pending;
		line_update_pending = linehandle_t();

		// destroy old schedule and all related windows
		if(!schedule->is_editing_finished()) {
			schedule->copy_from( new_schedule );
			schedule->set_current_stop(current_stop); // set new schedule current position to best match
			schedule->start_editing();
		}
		else {
			schedule->copy_from( new_schedule );
			schedule->set_current_stop(current_stop); // set new schedule current position to one before best match
		}

		if(is_depot) {
			// next was depot. restore it
			schedule->insert(welt->lookup(depot));
			schedule->set_current_stop( (schedule->get_current_stop()+schedule->get_count()-1)%schedule->get_count() );
		}

		if (state != INITIAL) {
			// remove wrong freight
			check_freight();

			if(  state==COUPLED  ||  state==UNCOUPLING  ) {
				// fork, coupling: the primary drives us, we part where the schedules part
			}
			else if(is_same  ||  is_depot) {
				/* same destination
				 * We are already there => keep current state
				 */
				if(  (layover_phase==LAYOVER_QUEUED  ||  layover_phase==LAYOVER_APPROACHING)  &&  !get_layover_kind( welt->lookup( schedule->get_current_entry().pos ) )  ) {
					// fork, bus layover: the entry moved off the layover within the same stop: a new way there
					release_layover();
					suche_neue_route();
				}
			}
			else {
				// need re-routing
				state = EDIT_SCHEDULE;
			}
			// make this change immediately
			if(  state!=LOADING  ) {
				wait_lock = 0;
			}
		}

		// fork, coupling: the joined train keeps following the primary
		if(  is_coupled_primary()  ) {
			resync_coupled_schedule();
		}
		else if(  state==COUPLED  &&  coupled_convoi.is_bound()  ) {
			coupled_convoi->resync_coupled_schedule();
		}
	}
}


/**
 * Register the convoy with the stops in the schedule
 */
void convoi_t::register_stops()
{
	if(  schedule  ) {
		FOR(minivec_tpl<schedule_entry_t>, const& i, schedule->entries) {
			halthandle_t const halt = haltestelle_t::get_halt(i.pos, get_owner());
			if(  halt.is_bound()  ) {
				halt->add_convoy(self);
			}
		}
	}
}


/**
 * Unregister the convoy from the stops in the schedule
 */
void convoi_t::unregister_stops()
{
	if(  schedule  ) {
		FOR(minivec_tpl<schedule_entry_t>, const& i, schedule->entries) {
			halthandle_t const halt = haltestelle_t::get_halt(i.pos, get_owner());
			if(  halt.is_bound()  ) {
				halt->remove_convoy(self);
			}
		}
	}
}


// set next stop before breaking will occur (or route search etc.)
// currently only used for tracks
void convoi_t::set_next_stop_index(uint16 n)
{
	// stop at station or signals, not at waypoints
	if(  n==INVALID_INDEX  ) {
		// find out if stop or waypoint, waypoint: do not brake at waypoints
		grund_t const* const gr = welt->lookup(route.back());
		if(  gr  &&  gr->is_halt()  ) {
			n = route.get_count()-1-1; // extra -1 to brake 1 tile earlier when entering station
		}
	}
	next_stop_index = n+1;
}


/* including this route_index, the route was reserved the last time
 * currently only used for tracks
 */
void convoi_t::set_next_reservation_index(uint16 n)
{
	// stop at station or signals, not at waypoints
	if(  n==INVALID_INDEX  ) {
		n = route.get_count()-1;
	}
	next_reservation_index = n;
}


/*
 * the current state saved as color
 * Meanings are BLACK (ok), WHITE (no convois), YELLOW (no vehicle moved), RED (last month income minus), BLUE (at least one convoi vehicle is obsolete)
 */
PIXVAL convoi_t::get_status_color() const
{
	if(state==INITIAL) {
		// in depot/under assembly
		return SYSCOL_TEXT_HIGHLIGHT;
	}
	else if (state == WAITING_FOR_CLEARANCE_ONE_MONTH || state == CAN_START_ONE_MONTH || get_state() == NO_ROUTE) {
		// stuck or no route
		return color_idx_to_rgb(COL_ORANGE);
	}
	else if(financial_history[0][CONVOI_PROFIT]+financial_history[1][CONVOI_PROFIT]<0) {
		// ok, not performing best
		return MONEY_MINUS;
	}
	else if((financial_history[0][CONVOI_OPERATIONS]|financial_history[1][CONVOI_OPERATIONS])==0) {
		// nothing moved
		return SYSCOL_TEXT_UNUSED;
	}
	else if(has_obsolete) {
		return SYSCOL_OBSOLETE;
	}
	// normal state
	return SYSCOL_TEXT;
}


// returns tiles needed for this convoi
uint16 convoi_t::get_tile_length() const
{
	uint16 carunits=0;
	for(uint8 i=0;  i<anz_vehikel-1;  i++) {
		carunits += fahr[i]->get_desc()->get_length();
	}
	// the last vehicle counts differently in stations and for reserving track
	// (1) add 8 = 127/256 tile to account for the driving in stations in north/west direction
	//     see at the end of vehicle_t::hop()
	// (2) for length of convoi for loading in stations the length of the last vehicle matters
	//     see convoi_t::hat_gehalten
	carunits += max(CARUNITS_PER_TILE/2, fahr[anz_vehikel-1]->get_desc()->get_length());

	uint16 tiles = (carunits + CARUNITS_PER_TILE - 1) / CARUNITS_PER_TILE;
	return tiles;
}


// if withdraw and empty, then self destruct
void convoi_t::set_withdraw(bool new_withdraw)
{
	withdraw = new_withdraw;
	if(  withdraw  &&  (loading_level==0  ||  goods_catg_index.empty())) {
		// test if convoi in depot and not driving
		grund_t *gr = welt->lookup( get_pos());
		if(  gr  &&  gr->get_depot()  &&  state == INITIAL  ) {
#if 1
			// do not touch line bound convois in depots
			withdraw = false;
			no_load = false;
#else
			// disassemble also line bound convois in depots
			gr->get_depot()->disassemble_convoi(self, true);
#endif
		}
		else {
			self_destruct();
		}
	}
}


/**
 * conditions for a city car to overtake another overtaker.
 * The city car is not overtaking/being overtaken.
 */
bool convoi_t::can_overtake(overtaker_t *other_overtaker, sint32 other_speed, sint16 steps_other)
{
	if(fahr[0]->get_waytype()!=road_wt) {
		return false;
	}

	if (!other_overtaker->can_be_overtaken()) {
		return false;
	}

	if(  other_speed == 0  ) {
		// passing a standing convoi: only alongside it, the tile after it is checked when we get there
		const sint8 tiles = get_tiles_to_pass_standing( other_overtaker, fahr[0]->get_route_index() );
		if(  tiles == 0  ) {
			return false;
		}
		set_tiles_passing_standing( tiles );
		return true;
	}

	int diff_speed = akt_speed - other_speed;
	if(  diff_speed < kmh_to_speed(5)  ) {
		return false;
	}

	// Number of tiles overtaking will take
	int n_tiles = 0;

	// Distance it takes overtaking (unit: vehicle_steps) = my_speed * time_overtaking
	// time_overtaking = tiles_to_overtake/diff_speed
	// tiles_to_overtake = convoi_length + current pos within tile + (pos_other_convoi within tile + length of other convoi) - one tile
	sint32 distance = akt_speed*(fahr[0]->get_steps()+get_length_in_steps()+steps_other-VEHICLE_STEPS_PER_TILE)/diff_speed;
	sint32 time_overtaking = 0;

	// Conditions for overtaking:
	// Flat tiles, with no stops, no crossings, no signs, no change of road speed limit
	// First phase: no traffic except me and my overtaken car in the dangerous zone
	unsigned int route_index = fahr[0]->get_route_index()+1;
	koord3d pos = fahr[0]->get_pos();
	koord3d pos_prev = route_index > 2 ? route.at(route_index-2) : pos;
	koord3d pos_next;

	while( distance > 0 ) {

		if(  route_index >= route.get_count()  ) {
			return false;
		}

		pos_next = route.at(route_index++);
		grund_t *gr = welt->lookup(pos);
		// no ground, or slope => about
		if(  gr==NULL  ||  gr->get_weg_hang()!=slope_t::flat  ) {
			return false;
		}

		weg_t *str = gr->get_weg(road_wt);
		if(  str==NULL  ) {
			return false;
		}
		// the only roadsign we must account for are choose points and traffic lights
		if(  str->has_sign()  ) {
			const roadsign_t *rs = gr->find<roadsign_t>(1);
			if(rs) {
				const roadsign_desc_t *rb = rs->get_desc();
				if(rb->is_choose_sign()  ||  rb->is_traffic_light()  ) {
					// because we may need to stop here ...
					return false;
				}
			}
		}
		// not overtaking on railroad crossings or on normal crossings ...
		if(  str->is_crossing()  ||  ribi_t::is_threeway(str->get_ribi())  ) {
			return false;
		}
		// street gets too slow (TODO: should be able to be correctly accounted for)
		if(  akt_speed > kmh_to_speed(str->get_max_speed())  ) {
			return false;
		}

		int d = ribi_t::is_straight(str->get_ribi()) ? VEHICLE_STEPS_PER_TILE : vehicle_base_t::get_diagonal_vehicle_steps_per_tile();
		distance -= d;
		time_overtaking += d;

		// Check for other vehicles
		const uint8 top = gr->get_top();
		for(  uint8 j=1;  j<top;  j++ ) {
			if (vehicle_base_t* const v = obj_cast<vehicle_base_t>(gr->obj_bei(j))) {
				if(  v->is_off_lane()  ) {
					// fork: parked in a layover bay
					continue;
				}
				// check for other traffic on the road
				const overtaker_t *ov = v->get_overtaker();
				if(ov) {
					if(this!=ov  &&  other_overtaker!=ov) {
						return false;
					}
				}
				else if(  v->get_waytype()==road_wt  &&  v->get_typ()!=obj_t::pedestrian  ) {
					// sheeps etc.
					return false;
				}
			}
		}
		n_tiles++;
		pos_prev = pos;
		pos = pos_next;
	}

	// Second phase: only facing traffic is forbidden

	// the original routine was checking using the maximum road speed.
	// However, we can tolerate slower vehicles if they are closer

	// Furthermore, if we reach the end of the route for a vehcile as fast as us,
	// we simply assume it to be ok too
	sint32 overtaking_distance = time_overtaking;
	distance = 0; // distance to needed traveled to crash int us from this point
	time_overtaking = (time_overtaking << 16)/akt_speed;
	while(  time_overtaking > 0  ) {

		if(  route_index >= route.get_count()  ) {
			return distance>=time_overtaking; // we assume ok, if there is enough distance when we would face ourselves
		}

		pos_next = route.at(route_index++);
		grund_t *gr= welt->lookup(pos);
		if(  gr==NULL  ) {
			// will cause a route search, but is ok
			break;
		}

		weg_t *str = gr->get_weg(road_wt);
		if(  str==NULL  ) {
			break;
		}
		// cannot check for oncoming traffic over crossings
		if(  ribi_t::is_threeway(str->get_ribi()) ) {
			return false;
		}

		if(  ribi_t::is_straight(str->get_ribi())  ) {
			time_overtaking -= (VEHICLE_STEPS_PER_TILE<<16) / kmh_to_speed(str->get_max_speed());
			distance -= VEHICLE_STEPS_PER_TILE;
		}
		else {
			time_overtaking -= (vehicle_base_t::get_diagonal_vehicle_steps_per_tile()<<16) / kmh_to_speed(str->get_max_speed());
			distance -= vehicle_base_t::get_diagonal_vehicle_steps_per_tile();
		}

		// Check for other vehicles in facing direction
		ribi_t::ribi their_direction = ribi_t::backward( fahr[0]->calc_direction(pos_prev, pos_next) );
		const uint8 top = gr->get_top();
		for(  uint8 j=1;  j<top;  j++ ) {
			vehicle_base_t* const v = obj_cast<vehicle_base_t>(gr->obj_bei(j));
			if(  v  &&  v->get_direction() == their_direction  &&  v->get_overtaker()  &&  !v->is_off_lane()  ) {
				// tolerated distance us>them: total_distance*akt_speed > current_distance*other_speed
				if(  road_vehicle_t const* const car = obj_cast<road_vehicle_t>(v)  ) {
					convoi_t* const ocnv = car->get_convoi();
					if(  ocnv  &&  ocnv->get_max_power_speed()*distance > akt_speed*overtaking_distance  ) {
						return false;
					}
				}
				else if(  private_car_t* const caut = obj_cast<private_car_t>(v)  ) {
					if(  caut->get_desc()->get_topspeed()*distance > akt_speed*overtaking_distance  ) {
						return false;
					}
				}
			}
		}
		pos_prev = pos;
		pos = pos_next;
	}

	set_tiles_overtaking( 1+n_tiles );
	other_overtaker->set_tiles_overtaking( -1-(n_tiles*(akt_speed-diff_speed))/akt_speed );
	return true;
}


/**
 * Passing a standing convoi: our route from start_index must run along its tiles (no
 * crossings or junctions there, since nothing is checked alongside it) and go on for at
 * least one tile, and all of these must be free of other traffic. Bends, junctions and
 * crossings before it or after it do not matter, the tile after it is checked like in
 * normal driving when we get there.
 */
sint8 convoi_t::get_tiles_to_pass_standing(const overtaker_t *other, uint32 start_index) const
{
	sint8 alongside = 0;
	for(  uint32 idx = start_index;  idx < route.get_count()  &&  alongside < 16;  idx++  ) {
		const grund_t *gr = welt->lookup( route.at(idx) );
		const weg_t *str = gr ? gr->get_weg(road_wt) : NULL;
		bool other_here;
		if(  str==NULL  ||  !vehicle_base_t::is_free_for_passing( gr, this, other, other_here )  ) {
			return 0;
		}
		if(  !other_here  ) {
			// first tile after it
			return alongside > 0 ? alongside + 1 : 0;
		}
		if(  str->is_crossing()  ||  ribi_t::is_threeway( str->get_ribi() )  ) {
			return 0;
		}
		alongside++;
	}
	// our route ends alongside it: we stop behind it
	return 0;
}


sint64 convoi_t::get_stat_converted(int month, int cost_type) const
{
	sint64 value = financial_history[month][cost_type];
	switch(cost_type) {
		case CONVOI_REVENUE:
		case CONVOI_OPERATIONS:
		case CONVOI_PROFIT:
		case CONVOI_WAYTOLL:
			value = convert_money(value);
			break;
		default: ;
	}
	return value;
}


/* ---------------------------------------------------------------------------------------------
 * Fork: coupling of trains (see coupled_convoi in simconvoi.h and documentation/fork-features/coupling.md)
 */

// the halt of the first stop after schedule entry `from`, waypoints skipped; unbound if a depot comes first
static halthandle_t next_stop_halt(const schedule_t *sched, uint8 from, const player_t *owner)
{
	karte_ptr_t welt;
	const uint8 count = sched->get_count();
	for(  uint8 i=1;  i<=count;  i++  ) {
		const koord3d pos = sched->entries[(from+i)%count].pos;
		const halthandle_t halt = haltestelle_t::get_halt( pos, owner );
		if(  halt.is_bound()  ) {
			return halt;
		}
		const grund_t *gr = welt->lookup( pos );
		if(  gr  &&  gr->get_depot()  ) {
			break;
		}
	}
	return halthandle_t();
}


// the line of this player with this id
static linehandle_t find_line_by_id(player_t *owner, uint16 id)
{
	vector_tpl<linehandle_t> lines;
	owner->simlinemgmt.get_lines( simline_t::line, &lines );
	FOR( vector_tpl<linehandle_t>, const l, lines ) {
		if(  l.get_id()==id  ) {
			return l;
		}
	}
	return linehandle_t();
}


// some entry of this line couples with the line with this id
static bool line_couples_with(linehandle_t l, uint16 id)
{
	FOR( minivec_tpl<schedule_entry_t>, const &e, l->get_schedule()->entries ) {
		if(  e.couple_line_id==id  ) {
			return true;
		}
	}
	return false;
}


bool convoi_t::reroute_round_taken()
{
	rail_vehicle_t *const lok = anz_vehikel>0 ? dynamic_cast<rail_vehicle_t *>(fahr[0]) : NULL;
	if(  lok==NULL  ||  lok->get_desc()->get_waytype()==tram_wt  ||  route.get_count()<2  ||  has_claim()  ||  section_wait!=SECTION_WAIT_NONE  ||  steps_driven>=0  ) {
		// single-track sections and their claims choose their tracks themselves; trams queue at their stops
		return false;
	}
	const uint32 now = welt->get_ticks();
	const uint32 interval = welt->has_calendar() ? (uint32)welt->calendar_minutes_to_ticks( 2 ) : (uint32)(welt->ticks_per_world_month >> 8);
	if(  reroute_tried!=0  &&  now - reroute_tried < interval  ) {
		return false;
	}
	grund_t const* const gr = welt->lookup( lok->get_pos() );
	const halthandle_t halt = gr ? gr->get_halt() : halthandle_t();
	const uint32 from = lok->get_route_index()>0 ? lok->get_route_index()-1 : 0;
	if(  !halt.is_bound()  ||  from+1>=route.get_count()  ||  route.at(from)!=lok->get_pos()  ) {
		return false;
	}
	// the first tile ahead that another train holds: on a track of our stop, after our way left it? (a train
	// standing in front of us on our own platform is simply waited for)
	convoihandle_t holder;
	bool at_stop = false, left = false;
	for(  uint32 i=from+1;  i<route.get_count()  &&  i<=from+64  &&  !holder.is_bound();  i++  ) {
		grund_t const* const g = welt->lookup( route.at(i) );
		schiene_t const* const sch = g ? obj_cast<schiene_t>( g->get_weg( lok->get_waytype() ) ) : NULL;
		left |= g!=NULL  &&  g->get_halt()!=halt;
		if(  sch  &&  sch->get_reserved_convoi().is_bound()  &&  sch->get_reserved_convoi()!=self  ) {
			holder = sch->get_reserved_convoi();
			at_stop = left  &&  g->get_halt()==halt;
		}
	}
	if(  !holder.is_bound()  ||  !at_stop  ) {
		return false;
	}
	if(  line.is_bound()  &&  holder->get_line().is_bound()  &&  (line_couples_with( line, holder->get_line().get_id() )  ||  line_couples_with( holder->get_line(), line.get_id() ))  ) {
		// coupling brings the two together on purpose
		return false;
	}
	reroute_tried = nonzero_ticks( now );
	route_t alt;
	const uint32 rest = route.get_count() - from;
	if(  !lok->find_route_round_taken( halt, from, alt )  ||  alt.get_count() > rest + rest/4 + 16  ) {
		return false;
	}
	// as at the departure: a new route from here, turning round when it leads the other way
	dbg->message( "convoi_t::reroute_round_taken()", "%s at %s: way out over the track of %s at %s, leaves round it", get_name(), lok->get_pos().get_str(), holder->get_name(), halt->get_name() );
	lok->set_avoid_taken_halt( halt );
	const bool ok = drive_to();
	lok->set_avoid_taken_halt( halthandle_t() );
	return ok;
}


void convoi_t::avoid_throat_turn()
{
	rail_vehicle_t *const lok = anz_vehikel>0 ? dynamic_cast<rail_vehicle_t *>(fahr[0]) : NULL;
	if(  lok==NULL  ||  lok->get_desc()->get_waytype()==tram_wt  ||  route.get_count()<3  ||  has_claim()  ) {
		return;
	}
	grund_t const* const gr = welt->lookup( route.front() );
	const halthandle_t halt = gr  &&  !gr->get_depot() ? gr->get_halt() : halthandle_t();
	if(  !halt.is_bound()  ) {
		return;
	}
	// out of the stop at a, back into it at b within 40 tiles, heading the other way
	uint32 a = 1;
	while(  a<route.get_count()  &&  haltestelle_t::get_halt( route.at(a), owner )==halt  ) {
		a++;
	}
	uint32 b = a;
	while(  b<route.get_count()  &&  b<a+40  &&  haltestelle_t::get_halt( route.at(b), owner )!=halt  ) {
		b++;
	}
	if(  b>=route.get_count()  ||  b>=a+40  ||  ribi_type( route.at(b-1), route.at(b) )!=ribi_t::backward( ribi_type( route.at(a-1), route.at(a) ) )  ) {
		return;
	}
	// the tiles of the stop but ours: the way out of it, and our track on behind us up to a switch
	vector_tpl<koord3d> own;
	for(  uint32 i=0;  i<a;  i++  ) {
		own.append( route.at(i) );
	}
	koord3d prev = route.at(1), cur = route.front();
	for(  int n=0;  n<256;  n++  ) {
		grund_t const* const g = welt->lookup( cur );
		grund_t *to = NULL;
		if(  g==NULL  ||  !g->get_neighbour( to, lok->get_waytype(), ribi_type( prev, cur ) )  ||  to->get_halt()!=halt  ) {
			break;
		}
		own.append( to->get_pos() );
		weg_t const* const w = to->get_weg( lok->get_waytype() );
		if(  w==NULL  ||  ribi_t::is_threeway( w->get_ribi_unmasked() )  ) {
			break;
		}
		prev = cur;
		cur = to->get_pos();
	}
	vector_tpl<koord3d> others;
	FOR( slist_tpl<haltestelle_t::tile_t>, const &t, halt->get_tiles() ) {
		if(  t.grund->get_weg( lok->get_waytype() )  &&  !own.is_contained( t.grund->get_pos() )  ) {
			others.append( t.grund->get_pos() );
		}
	}
	route_t alt;
	if(  !lok->find_route_avoiding( others, alt )  ||  alt.get_count() > route.get_count() + route.get_count()/4 + 16  ) {
		return;
	}
	dbg->message( "convoi_t::avoid_throat_turn()", "%s at %s: leaves without turning through the throat into another platform of %s", get_name(), route.front().get_str(), halt->get_name() );
	route.clear();
	route.append( &alt );
}


// two neighbouring tiles connected by track of this waytype
static bool tiles_connected(koord3d a, koord3d b, waytype_t wt)
{
	karte_ptr_t welt;
	if(  a==b  ||  koord_distance( a.get_2d(), b.get_2d() )!=1  ) {
		return false;
	}
	grund_t *gr = welt->lookup( a );
	grund_t *to;
	return gr  &&  gr->get_neighbour( to, wt, ribi_type( a, b ) )  &&  to->get_pos()==b;
}


// the tiles of this halt that go on straight from `from` (coming from `prev`) and are free or held by a or b
static void free_platform_beyond(koord3d prev, koord3d from, halthandle_t halt, waytype_t wt, convoihandle_t a, convoihandle_t b, uint32 max, vector_tpl<koord3d> &out)
{
	karte_ptr_t welt;
	out.clear();
	if(  !halt.is_bound()  ||  koord_distance( prev.get_2d(), from.get_2d() )!=1  ) {
		return;
	}
	const ribi_t::ribi dir = ribi_type( prev, from );
	koord3d pos = from;
	while(  out.get_count() < max  ) {
		grund_t *gr = welt->lookup( pos );
		grund_t *to;
		if(  gr==NULL  ||  !gr->get_neighbour( to, wt, dir )  ||  to->get_halt()!=halt  ) {
			return;
		}
		const schiene_t *sch = obj_cast<schiene_t>( to->get_weg( wt ) );
		if(  sch==NULL  ||  (sch->is_reserved()  &&  sch->get_reserved_convoi()!=a  &&  sch->get_reserved_convoi()!=b)  ) {
			return;
		}
		pos = to->get_pos();
		out.append( pos );
	}
}


void convoi_t::get_train_tiles(vector_tpl<koord3d> &tiles) const
{
	tiles.clear();
	for(  uint8 i=anz_vehikel;  i-- > 0;  ) {
		const koord3d pos = fahr[i]->get_pos();
		if(  tiles.empty()  ||  tiles.back()!=pos  ) {
			if(  !tiles.empty()  ) {
				vector_tpl<koord3d> between;
				get_tiles_between( fahr[i+1], fahr[i], between );
				FOR( vector_tpl<koord3d>, const k, between ) { tiles.append( k ); }
			}
			tiles.append( pos );
		}
	}
}


void convoi_t::reserve_train_tiles()
{
	vector_tpl<koord3d> tiles;
	get_train_tiles( tiles );
	FOR( vector_tpl<koord3d>, const k, tiles ) {
		if(  grund_t *gr = welt->lookup( k )  ) {
			if(  schiene_t *sch = obj_cast<schiene_t>( gr->get_weg( fahr[0]->get_waytype() ) )  ) {
				sch->reserve( self, ribi_t::none );
			}
		}
	}
}


bool convoi_t::can_couple_here(const convoi_t *P, const convoi_t *C)
{
	if(  P==C  ||  P->owner!=C->owner  ||  !P->line.is_bound()  ||  P->line==C->line  ) {
		return false;
	}
	if(  P->coupled_convoi.is_bound()  ||  C->coupled_convoi.is_bound()  ||  P->handover_to.is_bound()  ||  C->handover_to.is_bound()  ) {
		// one partner per train
		return false;
	}
	if(  P->anz_vehikel==0  ||  C->anz_vehikel==0  ||  P->schedule==NULL  ||  C->schedule==NULL  ||  P->schedule->empty()  ||  C->schedule->empty()  ) {
		return false;
	}
	if(  (uint32)P->anz_vehikel + C->anz_vehikel > 255  ) {
		// the vehicle count of a convoi is a uint8
		return false;
	}
	if(  !dynamic_cast<rail_vehicle_t *>(P->fahr[0])  ||  !dynamic_cast<rail_vehicle_t *>(C->fahr[0])  ||  P->fahr[0]->get_waytype()!=C->fahr[0]->get_waytype()  ) {
		return false;
	}
	const schedule_entry_t &entry = C->schedule->get_current_entry();
	if(  entry.couple_line_id!=P->line.get_id()  ) {
		return false;
	}
	const halthandle_t halt = haltestelle_t::get_halt( entry.pos, C->owner );
	if(  !halt.is_bound()  ||  halt!=haltestelle_t::get_halt( P->schedule->get_current_entry().pos, P->owner )  ) {
		return false;
	}
	// both go on to the same stop
	const halthandle_t next = next_stop_halt( C->schedule, C->schedule->get_current_stop(), C->owner );
	return next.is_bound()  &&  next==next_stop_halt( P->schedule, P->schedule->get_current_stop(), P->owner );
}


bool convoi_t::expects_partner(uint16 &max_wait, linehandle_t &partner_line, uint8 &partner_entry) const
{
	max_wait = 0;
	partner_line = linehandle_t();
	partner_entry = 255;
	if(  !welt->has_calendar()  ||  schedule==NULL  ||  schedule->empty()  ||  anz_vehikel==0  ||  coupled_convoi.is_bound()  ||  !dynamic_cast<rail_vehicle_t *>(fahr[0])  ) {
		return false;
	}
	const schedule_entry_t &entry = schedule->get_current_entry();
	const halthandle_t halt = haltestelle_t::get_halt( entry.pos, owner );
	if(  !halt.is_bound()  ) {
		return false;
	}
	const halthandle_t next = next_stop_halt( schedule, schedule->get_current_stop(), owner );
	if(  !next.is_bound()  ) {
		return false;
	}
	if(  entry.has_coupling()  ) {
		// we join a train of that line here
		linehandle_t l = find_line_by_id( owner, entry.couple_line_id );
		if(  l.is_bound()  &&  l!=line  &&  l->count_convoys()>0  &&  entry.couple_max_wait>0  ) {
			max_wait = entry.couple_max_wait;
			partner_line = l;
			return true;
		}
	}
	if(  line.is_bound()  ) {
		// a train of another line joins us here
		FOR( vector_tpl<linehandle_t>, const l, halt->registered_lines ) {
			if(  l==line  ||  l->count_convoys()==0  ) {
				continue;
			}
			const schedule_t *ls = l->get_schedule();
			for(  uint8 i=0;  i<ls->get_count();  i++  ) {
				const schedule_entry_t &e = ls->entries[i];
				if(  e.couple_line_id==line.get_id()  &&  e.couple_max_wait>0  &&  haltestelle_t::get_halt( e.pos, owner )==halt  &&  next_stop_halt( ls, i, owner )==next  ) {
					max_wait = e.couple_max_wait;
					partner_line = l;
					partner_entry = i;
					return true;
				}
			}
		}
	}
	return false;
}


uint16 convoi_t::get_platform_length_needed(halthandle_t halt) const
{
	const uint16 own = get_tile_length();
	bool standing;
	const convoihandle_t partner = find_partner_at( halt, standing );
	if(  partner.is_bound()  ) {
		return own + partner->get_tile_length();
	}
	if(  !halt.is_bound()  ||  schedule==NULL  ||  schedule->empty()  ||  coupled_convoi.is_bound()  ) {
		return own;
	}
	const schedule_entry_t &entry = schedule->get_current_entry();
	if(  haltestelle_t::get_halt( entry.pos, owner )!=halt  ) {
		return own;
	}
	// a partner may still come: room for the longest train of the lines we couple with here
	uint16 longest = 0;
	FOR( vector_tpl<linehandle_t>, const l, halt->registered_lines ) {
		if(  l==line  ||  l->get_owner()!=owner  ) {
			continue;
		}
		bool couples = entry.couple_line_id==l.get_id();
		if(  !couples  &&  line.is_bound()  ) {
			FOR( minivec_tpl<schedule_entry_t>, const &e, l->get_schedule()->entries ) {
				if(  e.couple_line_id==line.get_id()  &&  haltestelle_t::get_halt( e.pos, owner )==halt  ) {
					couples = true;
					break;
				}
			}
		}
		if(  couples  ) {
			FOR( vector_tpl<convoihandle_t>, const c, l->get_convoys() ) {
				if(  c->get_tile_length()>longest  ) {
					longest = c->get_tile_length();
				}
			}
		}
	}
	return own + longest;
}


convoihandle_t convoi_t::find_partner_at(halthandle_t halt, bool &standing) const
{
	standing = false;
	if(  !halt.is_bound()  ||  anz_vehikel==0  ||  schedule==NULL  ||  schedule->empty()  ||  coupled_convoi.is_bound()  ||  handover_to.is_bound()  ||  !dynamic_cast<rail_vehicle_t *>(fahr[0])  ) {
		return convoihandle_t();
	}
	const schedule_entry_t &entry = schedule->get_current_entry();
	if(  haltestelle_t::get_halt( entry.pos, owner )!=halt  ) {
		return convoihandle_t();
	}

	// the trains that may couple with us: those of the lines at this stop we join or that join us
	vector_tpl<convoihandle_t> candidates;
	FOR( vector_tpl<linehandle_t>, const l, halt->registered_lines ) {
		if(  l==line  ||  l->get_owner()!=owner  ) {
			continue;
		}
		if(  entry.couple_line_id==l.get_id()  ||  (line.is_bound()  &&  line_couples_with( l, line.get_id() ))  ) {
			FOR( vector_tpl<convoihandle_t>, const c, l->get_convoys() ) {
				candidates.append( c );
			}
		}
	}
	if(  line.is_bound()  ) {
		// trains without a line may join us too
		FOR( vector_tpl<convoihandle_t>, const c, halt->registered_convoys ) {
			if(  c.is_bound()  &&  !c->get_line().is_bound()  ) {
				candidates.append( c );
			}
		}
	}

	convoihandle_t best, heading;
	FOR( vector_tpl<convoihandle_t>, const other, candidates ) {
		const convoi_t *o = other.get_rep();
		if(  !can_couple_here( this, o )  &&  !can_couple_here( o, this )  ) {
			continue;
		}
		if(  o->state==LOADING  ) {
			// standing there: the one that came first
			if(  !best.is_bound()  ||  o->arrived_before( best.get_rep() )  ) {
				best = other;
			}
		}
		else if(  (o->state==DRIVING  ||  (o->state>=WAITING_FOR_CLEARANCE  &&  o->state<=CAN_START_TWO_MONTHS  &&  o->state!=SELF_DESTRUCT))  &&  !o->route.empty()  ) {
			// on its way in: its route is reserved into this stop
			const grund_t *gr = welt->lookup( o->route.back() );
			const schiene_t *sch = gr ? obj_cast<schiene_t>( gr->get_weg( o->fahr[0]->get_waytype() ) ) : NULL;
			// (not one behind us on the same single-track line: it may wait at a block post for us to go on)
			const bool behind_us = in_section()  &&  o->in_section()  &&  o->get_section_to()==section_to  &&  o->get_section_from()==section_from;
			if(  sch  &&  sch->get_reserved_convoi()==other  &&  gr->get_halt()==halt  &&  !behind_us  ) {
				heading = other;
			}
		}
	}
	if(  best.is_bound()  ) {
		standing = true;
		return best;
	}
	return heading;
}


bool convoi_t::cut_route_before_partner(uint16 start_index)
{
	if(  route.get_count()<2  ||  schedule==NULL  ||  schedule->empty()  ||  schedule_target!=koord3d::invalid  ||  anz_vehikel==0  ) {
		return false;
	}
	const halthandle_t halt = haltestelle_t::get_halt( schedule->get_current_entry().pos, owner );
	if(  !halt.is_bound()  ||  haltestelle_t::get_halt( route.back(), owner )!=halt  ) {
		return false;
	}
	bool standing;
	const convoihandle_t partner = find_partner_at( halt, standing );
	if(  !partner.is_bound()  ||  !standing  ) {
		return false;
	}
	const waytype_t wt = fahr[0]->get_waytype();
	const uint32 next_index = fahr[0]->get_route_index();
	for(  uint32 i=max((uint32)start_index,1u);  i<route.get_count();  i++  ) {
		const grund_t *gr = welt->lookup( route.at(i) );
		const schiene_t *sch = gr ? obj_cast<schiene_t>( gr->get_weg( wt ) ) : NULL;
		if(  sch  &&  sch->get_reserved_convoi()==partner  ) {
			if(  i < next_index  ) {
				return false;
			}
			// stop on the tile before, right behind our partner
			route.remove_koord_from( i-1 );
			return true;
		}
	}
	return false;
}


// the tiles of this row (rear to front) that can hold trains a and b, from tile `at` on towards its rear (step -1)
// or its front (step 1)
static uint32 count_couple_tiles(const vector_tpl<koord3d> &row, uint32 at, int step, waytype_t wt, convoihandle_t a, convoihandle_t b, bool electric)
{
	karte_ptr_t welt;
	uint32 n = 0;
	for(  sint32 i=at;  i>=0  &&  i<(sint32)row.get_count();  i+=step  ) {
		const grund_t *gr = welt->lookup( row[i] );
		const schiene_t *sch = gr ? obj_cast<schiene_t>( gr->get_weg( wt ) ) : NULL;
		if(  sch==NULL  ||  (electric  &&  !sch->is_electrified())  ||  (sch->is_reserved()  &&  sch->get_reserved_convoi()!=a  &&  sch->get_reserved_convoi()!=b)  ) {
			break;
		}
		n++;
	}
	return n;
}


/* A row of `needed` tiles for trains a and b together, rear to front: the tiles `own` one of them stands on (rear to
 * front, at least one) and the free tiles of the stop in line with them, behind first (the front stays where it is
 * if it can). `dir` is the way it faces, for a train on one tile.
 */
static bool find_couple_row(const vector_tpl<koord3d> &own, ribi_t::ribi dir, halthandle_t halt, waytype_t wt, convoihandle_t a, convoihandle_t b, bool electric, uint32 needed, vector_tpl<koord3d> &chain)
{
	chain.clear();
	if(  own.empty()  ) {
		return false;
	}
	const koord3d rear = own[0], front = own.back();
	const koord3d after_rear = own.get_count()>=2 ? own[1] : rear + koord( dir );
	const koord3d before_front = own.get_count()>=2 ? own[own.get_count()-2] : front - koord( dir );
	vector_tpl<koord3d> behind, ahead, row;
	free_platform_beyond( after_rear, rear, halt, wt, a, b, 64, behind );
	free_platform_beyond( before_front, front, halt, wt, a, b, 64, ahead );
	for(  uint32 i=behind.get_count();  i-- > 0;  ) { row.append( behind[i] ); }
	const uint32 own_from = row.get_count();
	FOR( vector_tpl<koord3d>, const k, own ) { row.append( k ); }
	const uint32 own_to = row.get_count()-1;
	FOR( vector_tpl<koord3d>, const k, ahead ) { row.append( k ); }

	if(  count_couple_tiles( row, own_from, 1, wt, a, b, electric ) < own.get_count()  ) {
		return false;
	}
	const uint32 to_rear = count_couple_tiles( row, own_from, -1, wt, a, b, electric ) - 1;
	const uint32 to_front = count_couple_tiles( row, own_to, 1, wt, a, b, electric ) - 1;
	if(  to_rear + own.get_count() + to_front < needed  ) {
		return false;
	}
	const uint32 more = needed > own.get_count() ? needed - own.get_count() : 0;
	const uint32 back = min( more, to_rear );
	for(  uint32 i=own_from-back;  i<=own_to+(more-back);  i++  ) {
		chain.append( row[i] );
	}
	return true;
}


bool convoi_t::can_leave_from(koord3d start) const
{
	// as drive_to() does it later, from that platform
	const uint8 next = (schedule->get_current_stop()+1) % schedule->get_count();
	route_t way;
	return way.calc_route( welt, start, schedule->entries[next].pos, fahr[0], speed_to_kmh( min_top_speed ), 8888 )!=route_t::no_route;
}


bool convoi_t::find_couple_place(const convoi_t *P, const convoi_t *C, uint32 needed, vector_tpl<koord3d> &chain)
{
	const halthandle_t halt = haltestelle_t::get_halt( P->schedule->get_current_entry().pos, P->owner );
	const waytype_t wt = P->fahr[0]->get_waytype();
	const bool electric = P->needs_electrification()  ||  C->needs_electrification();
	const ribi_t::ribi dir = P->fahr[0]->get_direction();
	if(  !halt.is_bound()  ||  !ribi_t::is_single( dir )  ) {
		return false;
	}
	vector_tpl<koord3d> own;

	// where the primary stands: also ahead of it. Its route ends behind it when the train it came with left
	// through it (pass_standing_partner), and then the free platform is in front of it.
	P->get_train_tiles( own );
	if(  find_couple_row( own, dir, halt, wt, P->self, C->self, electric, needed, chain )  ) {
		return true;
	}

	// on the joining train's platform, facing as the primary if the track runs that way
	C->get_train_tiles( own );
	const ribi_t::ribi c_dir = C->fahr[0]->get_direction();
	if(  ribi_t::is_single( c_dir )  &&  find_couple_row( own, c_dir, halt, wt, P->self, C->self, electric, needed, chain )  ) {
		if(  c_dir == ribi_t::backward( dir )  ) {
			vector_tpl<koord3d> turned;
			for(  uint32 i=chain.get_count();  i-- > 0;  ) { turned.append( chain[i] ); }
			chain.clear();
			FOR( vector_tpl<koord3d>, const k, turned ) { chain.append( k ); }
		}
		if(  P->can_leave_from( chain.back() )  ) {
			return true;
		}
	}

	// on any other free track of the stop, the nearest one
	vector_tpl<koord3d> best;
	uint32 best_dist = 0xFFFFFFFFul;
	FOR( slist_tpl<haltestelle_t::tile_t>, const &t, halt->get_tiles() ) {
		const schiene_t *sch = obj_cast<schiene_t>( t.grund->get_weg( wt ) );
		if(  sch==NULL  ||  sch->is_reserved()  ||  (sch->get_ribi_unmasked() & dir)==0  ) {
			continue;
		}
		const uint32 dist = koord_distance( t.grund->get_pos().get_2d(), P->get_pos().get_2d() );
		if(  dist >= best_dist  ) {
			continue;
		}
		own.clear();
		own.append( t.grund->get_pos() );
		if(  find_couple_row( own, dir, halt, wt, P->self, C->self, electric, needed, chain )  ) {
			best.clear();
			FOR( vector_tpl<koord3d>, const k, chain ) { best.append( k ); }
			best_dist = dist;
		}
	}
	chain.clear();
	FOR( vector_tpl<koord3d>, const k, best ) { chain.append( k ); }
	return !chain.empty()  &&  P->can_leave_from( chain.back() );
}


bool convoi_t::couple(convoihandle_t primary, convoihandle_t joining)
{
	convoi_t *P = primary.get_rep();
	convoi_t *C = joining.get_rep();

	// the tiles of both trains in a row, rear to front in the direction of the primary
	vector_tpl<koord3d> tp, tc, chain;
	P->get_train_tiles( tp );
	C->get_train_tiles( tc );
	const waytype_t wt = P->fahr[0]->get_waytype();
	if(  tiles_connected( tp.back(), tc.front(), wt )  ) {
		// the joining train stands ahead of the primary, facing the same way
		FOR( vector_tpl<koord3d>, const k, tp ) { chain.append( k ); }
		FOR( vector_tpl<koord3d>, const k, tc ) { chain.append( k ); }
	}
	else if(  tiles_connected( tp.back(), tc.back(), wt )  ) {
		// head to head
		FOR( vector_tpl<koord3d>, const k, tp ) { chain.append( k ); }
		for(  uint32 i=tc.get_count();  i-- > 0;  ) { chain.append( tc[i] ); }
	}
	else if(  tiles_connected( tp.front(), tc.back(), wt )  ) {
		// the joining train stands behind the primary, facing the same way
		FOR( vector_tpl<koord3d>, const k, tc ) { chain.append( k ); }
		FOR( vector_tpl<koord3d>, const k, tp ) { chain.append( k ); }
	}
	else if(  tiles_connected( tp.front(), tc.front(), wt )  ) {
		// tail to tail
		for(  uint32 i=tc.get_count();  i-- > 0;  ) { chain.append( tc[i] ); }
		FOR( vector_tpl<koord3d>, const k, tp ) { chain.append( k ); }
	}
	else {
		// not next to each other (another platform of the same stop): the joining train comes over to
		// the track behind the primary, on which it came in, if that is free and long enough
		uint32 length = 0;
		for(  uint8 i=0;  i<P->anz_vehikel;  i++  ) {
			length += P->fahr[i]->get_desc()->get_length();
		}
		for(  uint8 i=0;  i<C->anz_vehikel;  i++  ) {
			length += C->fahr[i]->get_desc()->get_length();
		}
		const uint32 needed = (length + CARUNITS_PER_TILE - 1) / CARUNITS_PER_TILE + 1;
		const uint32 back_index = P->back()->get_route_index();
		const uint32 front_index = P->fahr[0]->get_route_index();
		bool way_behind = true;
		if(  back_index==0  ||  front_index==0  ||  front_index > P->route.get_count()  ||  back_index > front_index
			||  P->route.at(back_index-1)!=P->back()->get_pos()  ||  P->route.at(front_index-1)!=P->fahr[0]->get_pos()  ) {
			way_behind = false;
		}
		uint32 first = way_behind ? back_index-1 : 0;
		while(  way_behind  &&  front_index-first < needed  ) {
			if(  first==0  ) {
				// the way behind is too short
				way_behind = false;
				break;
			}
			first --;
			const grund_t *gr = welt->lookup( P->route.at(first) );
			const schiene_t *sch = gr ? obj_cast<schiene_t>( gr->get_weg( wt ) ) : NULL;
			if(  sch==NULL  ||  (sch->is_reserved()  &&  sch->get_reserved_convoi()!=primary)  ) {
				// taken by another train
				way_behind = false;
			}
		}
		if(  way_behind  ) {
			for(  uint32 i=first;  i<front_index;  i++  ) {
				chain.append( P->route.at(i) );
			}
		}
		else if(  !find_couple_place( P, C, needed, chain )  ) {
			// no track of the stop is free and long enough
			return false;
		}
	}
	if(  chain.get_count() >= INVALID_INDEX  ) {
		return false;
	}

	// the trips up to here are paid before the vehicles are moved (the move itself is no trip)
	P->calc_gewinn();
	C->calc_gewinn();

	// all their reservations go, the whole row is reserved for the primary below
	C->unreserve_route();
	P->unreserve_route();
	FOR( vector_tpl<koord3d>, const k, tc ) {
		if(  grund_t *gr = welt->lookup( k )  ) {
			if(  schiene_t *sch = obj_cast<schiene_t>( gr->get_weg( wt ) )  ) {
				sch->unreserve( joining );
			}
		}
	}
	FOR( vector_tpl<koord3d>, const k, tp ) {
		// (the primary may move to another track too)
		if(  grund_t *gr = welt->lookup( k )  ) {
			if(  schiene_t *sch = obj_cast<schiene_t>( gr->get_weg( wt ) )  ) {
				sch->unreserve( primary );
			}
		}
	}
	FOR( vector_tpl<koord3d>, const k, chain ) {
		if(  grund_t *gr = welt->lookup( k )  ) {
			if(  schiene_t *sch = obj_cast<schiene_t>( gr->get_weg( wt ) )  ) {
				sch->unreserve( joining );
				sch->unreserve( primary );
			}
		}
	}

	// the vehicles of the joining train go to the end of the primary;
	// they stay in its list too, and their fixed costs and goods stay its own
	const sint32 own_fixed = P->sum_fixed_costs;
	const uint8 first = P->anz_vehikel;
	for(  uint8 i=0;  i<C->anz_vehikel;  i++  ) {
		vehicle_t *v = C->fahr[i];
		v->set_leading( false );
		v->set_last( false );
		v->set_convoi( NULL );
		P->add_vehikel( v );
	}
	P->sum_fixed_costs = own_fixed;
	P->coupled_first = first;
	P->coupled_convoi = joining;
	C->coupled_convoi = primary;
	P->recalc_catg_index();

	// the whole train anew on the row of tiles: primary first, then the joined train.
	// The row goes on over free tiles of the stop at both ends: a train that stopped right behind its
	// partner may stand partly beyond the platform (on a switch, which it would hold until it leaves)
	// while the platform has room at the other end.
	// (the stop of the schedule entry: the front may stand beyond the platform)
	const halthandle_t halt = haltestelle_t::get_halt( P->schedule->get_current_entry().pos, P->owner );
	vector_tpl<koord3d> row, ext;
	if(  chain.get_count()>=2  ) {
		free_platform_beyond( chain[1], chain[0], halt, wt, primary, joining, 64, ext );
		for(  uint32 i=ext.get_count();  i-- > 0;  ) { row.append( ext[i] ); }
	}
	const uint32 chain_start = row.get_count();
	FOR( vector_tpl<koord3d>, const k, chain ) { row.append( k ); }
	if(  chain.get_count()>=2  ) {
		free_platform_beyond( chain[chain.get_count()-2], chain.back(), halt, wt, primary, joining, 64, ext );
		FOR( vector_tpl<koord3d>, const k, ext ) { row.append( k ); }
	}
	// the front stays at the end of the row, where the train at the front stood (not packed from the rear)
	const uint32 front0 = chain_start + chain.get_count() - 1;
	P->route.clear();
	for(  uint32 i=0;  i<=front0;  i++  ) {
		P->route.append( row[i] );
	}
	P->lay_out_on_route( true );
	if(  halt.is_bound()  ) {
		// how many tiles it covers there, and the place covering most tiles of the stop, as near as possible
		vector_tpl<koord3d> on;
		P->get_train_tiles( on );
		const uint32 len = on.get_count();
		sint32 best = -1, best_score = -1;
		for(  uint32 e=len-1;  e<row.get_count();  e++  ) {
			sint32 score = 0;
			for(  uint32 i=e+1-len;  i<=e;  i++  ) {
				const grund_t *gr = welt->lookup( row[i] );
				score += gr  &&  gr->get_halt()==halt;
			}
			const sint32 dist = abs( (sint32)e - (sint32)front0 );
			if(  score > best_score  ||  (score == best_score  &&  dist < abs( best - (sint32)front0 ))  ) {
				best = e;
				best_score = score;
			}
		}
		if(  best >= 0  &&  (uint32)best != front0  ) {
			P->route.clear();
			for(  sint32 i=0;  i<=best;  i++  ) {
				P->route.append( row[i] );
			}
			P->lay_out_on_route( true );
		}
	}
	for(  uint8 i=0;  i<P->anz_vehikel;  i++  ) {
		P->fahr[i]->last_stop_pos = P->fahr[i]->get_pos();
	}
	P->alte_richtung = P->fahr[0]->get_direction();
	P->recalc_traction( false );
	P->calc_loading();
	P->freight_info_resort = true;
	// it holds the tiles it stands on, from its rear to its front
	const route_t &laid = P->route;
	const uint32 rear_index = P->back()->get_route_index() > 0 ? P->back()->get_route_index()-1 : 0;
	for(  uint32 i=rear_index;  i<laid.get_count();  i++  ) {
		if(  grund_t *gr = welt->lookup( laid.at(i) )  ) {
			if(  schiene_t *sch = obj_cast<schiene_t>( gr->get_weg( wt ) )  ) {
				sch->reserve( primary, ribi_type( laid.at(max(1u,i)-1u), laid.at(min(laid.get_count()-1u,i+1u)) ) );
			}
		}
	}
	P->next_reservation_index = 0;
	P->couple_wait_since = 0;
	P->clear_passing_hold();

	// the joined train rides along
	C->state = COUPLED;
	// (its arrived_time stays its own: its maximum wait counts from its own arrival)
	C->couple_wait_since = 0;
	C->couple_hold_slot = -1;
	C->running_late = false;
	C->late_slot = -1;
	C->route.clear();
	C->clear_passing_hold();
	C->freight_info_resort = true;
	C->wait_lock = 0;
	welt->sync.remove( C );

	DBG_MESSAGE( "convoi_t::couple()", "%s joined %s", C->get_name(), P->get_name() );
	return true;
}


halthandle_t convoi_t::get_uncouple_halt() const
{
	// the rules of laden() (next stops differ) and follow_to_stop() (joined train does not stop there),
	// played forward over both schedules
	if(  !is_coupled_primary()  ) {
		return halthandle_t();
	}
	const convoi_t *c = coupled_convoi.get_rep();
	const uint8 pcount = schedule->get_count();
	const uint8 ccount = c->schedule->get_count();
	if(  pcount==0  ||  ccount==0  ) {
		return halthandle_t();
	}
	uint8 pi = schedule->get_current_stop();
	uint8 ci = c->schedule->get_current_stop();
	for(  uint16 n=0;  n<2*(uint16)pcount+2;  n++  ) {
		// the stop we reach next, over waypoints
		halthandle_t halt;
		for(  uint8 k=0;  k<pcount  &&  !halt.is_bound();  k++  ) {
			halt = haltestelle_t::get_halt( schedule->entries[pi].pos, owner );
			if(  !halt.is_bound()  ) {
				const grund_t *gr = welt->lookup( schedule->entries[pi].pos );
				if(  gr  &&  gr->get_depot()  ) {
					return halthandle_t();
				}
				pi = (pi+1) % pcount;
			}
		}
		if(  !halt.is_bound()  ) {
			return halt;
		}
		// the joined train follows over waypoints only
		bool follows = false;
		for(  uint8 k=0;  k<ccount;  k++  ) {
			const koord3d pos = c->schedule->entries[ci].pos;
			const halthandle_t h = haltestelle_t::get_halt( pos, c->owner );
			if(  h==halt  ) {
				follows = true;
				break;
			}
			const grund_t *gr = welt->lookup( pos );
			if(  h.is_bound()  ||  (gr  &&  gr->get_depot())  ) {
				break;
			}
			ci = (ci+1) % ccount;
		}
		if(  !follows  ) {
			return halt;
		}
		const halthandle_t next = next_stop_halt( schedule, pi, owner );
		if(  !next.is_bound()  ||  next!=next_stop_halt( c->schedule, ci, c->owner )  ) {
			return halt;
		}
		pi = (pi+1) % pcount;
		ci = (ci+1) % ccount;
	}
	return halthandle_t();
}


bool convoi_t::follow_to_stop(halthandle_t halt)
{
	// our schedule goes to the entry of this stop, over waypoints only
	const uint8 count = schedule->get_count();
	uint8 idx = schedule->get_current_stop();
	for(  uint8 n=0;  n<count;  n++  ) {
		const koord3d pos = schedule->entries[idx].pos;
		const halthandle_t h = haltestelle_t::get_halt( pos, owner );
		if(  h==halt  ) {
			schedule->set_current_stop( idx );
			return true;
		}
		const grund_t *gr = welt->lookup( pos );
		if(  h.is_bound()  ||  (gr  &&  gr->get_depot())  ) {
			// another stop or a depot first
			return false;
		}
		idx = (idx+1) % count;
	}
	return false;
}


void convoi_t::resync_coupled_schedule()
{
	if(  !is_coupled_primary()  ) {
		return;
	}
	convoi_t *c = coupled_convoi.get_rep();
	const uint8 pcount = schedule->get_count();
	const uint8 ccount = c->schedule->get_count();
	if(  pcount==0  ||  ccount==0  ) {
		return;
	}
	// the stop we stand at or reach next, over waypoints
	uint8 pi = schedule->get_current_stop();
	halthandle_t halt;
	for(  uint8 k=0;  k<pcount  &&  !halt.is_bound();  k++  ) {
		halt = haltestelle_t::get_halt( schedule->entries[pi].pos, owner );
		if(  !halt.is_bound()  ) {
			const grund_t *gr = welt->lookup( schedule->entries[pi].pos );
			if(  gr  &&  gr->get_depot()  ) {
				return;
			}
			pi = (pi+1) % pcount;
		}
	}
	if(  !halt.is_bound()  ) {
		return;
	}
	const halthandle_t next = next_stop_halt( schedule, pi, owner );
	if(  !next.is_bound()  ) {
		return;
	}

	// the joined train's entry of that stop that goes on to the same next stop, the nearest ahead;
	// a line edit may have moved its current stop elsewhere, or we left a stop without advancing it.
	// Without such an entry the schedules part there anyway (on arrival or departure), so leave it.
	sint16 first_stop = -1, best = -1;
	uint8 ci = c->schedule->get_current_stop();
	for(  uint8 n=0;  n<ccount  &&  best<0;  n++,  ci = (ci+1) % ccount  ) {
		const koord3d pos = c->schedule->entries[ci].pos;
		const halthandle_t h = haltestelle_t::get_halt( pos, c->owner );
		if(  first_stop < 0  ) {
			const grund_t *gr = welt->lookup( pos );
			if(  h.is_bound()  ||  (gr  &&  gr->get_depot())  ) {
				first_stop = ci;
			}
		}
		if(  h==halt  &&  next==next_stop_halt( c->schedule, ci, c->owner )  ) {
			best = ci;
		}
	}
	if(  best >= 0  &&  best != first_stop  ) {
		DBG_MESSAGE( "convoi_t::resync_coupled_schedule()", "%s: entry %d instead of %d", c->get_name(), best, c->schedule->get_current_stop() );
		c->schedule->set_current_stop( (uint8)best );
	}
}


void convoi_t::part_here(halthandle_t halt)
{
	convoi_t *c = coupled_convoi.get_rep();

	// both stay where they stand, each a train of its own
	release_coupled_in_place();
	recalc_traction( false );
	if(  halt.is_bound()  &&  halt==haltestelle_t::get_halt( c->schedule->get_current_entry().pos, owner )  ) {
		// it stopped here with us: it loads and leaves by its own rules (its arrival time is ours)
		c->state = LOADING;
	}
	c->couple_wait_since = 0;
	c->couple_hold_slot = -1;
	c->next_reservation_index = 0;

	DBG_MESSAGE( "convoi_t::part_here()", "%s and %s parted", get_name(), c->get_name() );
}


bool convoi_t::pass_standing_partner()
{
	if(  anz_vehikel==0  ||  route.get_count()<2  ||  akt_speed>0  ||  !line.is_bound()  ||  coupled_convoi.is_bound()  ||  handover_to.is_bound()  ||  !dynamic_cast<rail_vehicle_t *>(fahr[0])  ) {
		return false;
	}
	const waytype_t wt = fahr[0]->get_waytype();
	const halthandle_t halt = haltestelle_t::get_halt( fahr[0]->get_pos(), owner );
	if(  !halt.is_bound()  ) {
		return false;
	}
	vector_tpl<koord3d> ours;
	get_train_tiles( ours );

	// the first tile of our way out that we do not stand on, right behind our tiles
	uint32 k = 0;
	while(  k<route.get_count()  &&  ours.is_contained( route.at(k) )  ) {
		k++;
	}
	if(  k==0  ||  k>=route.get_count()  ) {
		return false;
	}
	const grund_t *gr = welt->lookup( route.at(k) );
	const schiene_t *sch = gr ? obj_cast<schiene_t>( gr->get_weg( wt ) ) : NULL;
	const convoihandle_t other = sch ? sch->get_reserved_convoi() : convoihandle_t();
	if(  !other.is_bound()  ||  other==self  ) {
		return false;
	}

	// a train standing at this stop that we just parted from or couple with
	convoi_t *B = other.get_rep();
	if(  B->owner!=owner  ||  B->state!=LOADING  ||  B->anz_vehikel==0  ||  B->coupled_convoi.is_bound()  ||  B->handover_to.is_bound()  ||  !B->line.is_bound()
		||  (!line_couples_with( B->line, line.get_id() )  &&  !line_couples_with( line, B->line.get_id() ))
		||  haltestelle_t::get_halt( B->fahr[0]->get_pos(), owner )!=halt  ||  B->fahr[0]->get_waytype()!=wt  ) {
		return false;
	}

	// all its tiles (but one we share) come next on our way, and our way goes on beyond them
	vector_tpl<koord3d> theirs;
	B->get_train_tiles( theirs );
	uint32 n = 0;
	FOR( vector_tpl<koord3d>, const t, theirs ) {
		if(  !ours.is_contained( t )  ) {
			n++;
		}
	}
	const uint32 last = k + n - 1;
	if(  n==0  ||  last+1 >= route.get_count()  ) {
		return false;
	}
	for(  uint32 i=k;  i<=last;  i++  ) {
		if(  !theirs.is_contained( route.at(i) )  ) {
			return false;
		}
	}

	// the row of both trains, in the direction we leave
	vector_tpl<koord3d> chain;
	if(  ours.back()==route.at(k-1)  ) {
		// we stand behind it, facing that way
		FOR( vector_tpl<koord3d>, const t, ours ) { chain.append( t ); }
	}
	else if(  ours.front()==route.at(k-1)  ) {
		// we turn back through it
		for(  uint32 i=ours.get_count();  i-- > 0;  ) { chain.append( ours[i] ); }
	}
	else {
		return false;
	}
	for(  uint32 i=k;  i<=last;  i++  ) {
		chain.append( route.at(i) );
	}
	for(  uint32 i=1;  i<chain.get_count();  i++  ) {
		if(  !tiles_connected( chain[i-1], chain[i], wt )  ) {
			return false;
		}
	}

	// change places: we go to the end we leave from, the other train behind us (facing the same way)
	vector_tpl<koord3d> way_on;
	for(  uint32 i=last;  i<route.get_count();  i++  ) {
		way_on.append( route.at(i) );
	}
	FOR( vector_tpl<koord3d>, const t, chain ) {
		if(  grund_t *g = welt->lookup( t )  ) {
			if(  schiene_t *s = obj_cast<schiene_t>( g->get_weg( wt ) )  ) {
				s->unreserve( self );
				s->unreserve( other );
			}
		}
	}
	route.clear();
	FOR( vector_tpl<koord3d>, const t, chain ) { route.append( t ); }
	lay_out_on_route( true );
	B->route.clear();
	FOR( vector_tpl<koord3d>, const t, chain ) { B->route.append( t ); }
	B->lay_out_on_route();
	const uint32 b_next = B->fahr[0]->get_route_index();
	B->route.remove_koord_from( b_next>0 ? b_next-1 : 0 );
	// the other train keeps the tiles it stands on (a shared one too), we hold the rest of ours
	for(  int pass=0;  pass<2;  pass++  ) {
		convoi_t *c = pass==0 ? B : this;
		for(  uint8 i=0;  i<c->anz_vehikel;  i++  ) {
			c->fahr[i]->last_stop_pos = c->fahr[i]->get_pos();
			if(  grund_t *g = welt->lookup( c->fahr[i]->get_pos() )  ) {
				if(  schiene_t *s = obj_cast<schiene_t>( g->get_weg( wt ) )  ) {
					if(  !s->is_reserved()  ) {
						s->reserve( c->self, ribi_t::none );
					}
				}
			}
		}
		c->reserve_train_tiles();
		c->alte_richtung = c->fahr[0]->get_direction();
		c->recalc_traction( false );
		c->next_reservation_index = 0;
	}
	// our way on from the end of the row (vorfahren() puts our vehicles on it again)
	route.clear();
	FOR( vector_tpl<koord3d>, const t, way_on ) { route.append( t ); }

	DBG_MESSAGE( "convoi_t::pass_standing_partner()", "%s changed places with %s to leave", get_name(), B->get_name() );
	return true;
}


void convoi_t::handover_tile(koord3d pos)
{
	if(  !handover_to.is_bound()  ||  handover_to->state!=UNCOUPLING  ) {
		handover_to = convoihandle_t();
		return;
	}
	if(  handover_to->uncouple_span.is_contained( pos )  ) {
		if(  grund_t *gr = welt->lookup( pos )  ) {
			if(  schiene_t *sch = obj_cast<schiene_t>( gr->get_weg( fahr[0]->get_waytype() ) )  ) {
				if(  !sch->is_reserved()  ) {
					sch->reserve( handover_to, ribi_t::none );
				}
			}
		}
	}
}


void convoi_t::step_uncoupling()
{
	convoi_t *P = coupled_convoi.is_bound() ? coupled_convoi.get_rep() : NULL;
	if(  P  &&  P->handover_to!=self  ) {
		// it gave us up
		P = NULL;
	}
	const waytype_t wt = fahr[0]->get_waytype();

	// take over the tiles, as far as the primary does not need them any more
	bool all_ours = true;
	FOR( vector_tpl<koord3d>, const k, uncouple_span ) {
		grund_t *gr = welt->lookup( k );
		schiene_t *sch = gr ? obj_cast<schiene_t>( gr->get_weg( wt ) ) : NULL;
		if(  sch==NULL  ) {
			continue;
		}
		const convoihandle_t holder = sch->get_reserved_convoi();
		if(  holder==self  ) {
			continue;
		}
		if(  !holder.is_bound()  ) {
			sch->reserve( self, ribi_t::none );
			continue;
		}
		if(  P  &&  holder==P->self  ) {
			// does the primary still stand there or will it drive through?
			bool needed = P->state==ROUTING_1  ||  P->state==LOADING  ||  P->state==EDIT_SCHEDULE  ||  P->state==NO_ROUTE;
			for(  uint8 i=0;  !needed  &&  i<P->anz_vehikel;  i++  ) {
				needed = P->fahr[i]->get_pos()==k;
			}
			if(  !needed  &&  P->anz_vehikel>0  ) {
				for(  uint32 idx=max(1,P->back()->get_route_index())-1;  !needed  &&  idx<P->route.get_count();  idx++  ) {
					needed = P->route.at(idx)==k;
				}
			}
			if(  !needed  ) {
				sch->unreserve( P->self );
				sch->reserve( self, ribi_t::none );
				continue;
			}
		}
		all_ours = false;
	}
	if(  !all_ours  ) {
		// the platform stays taken: warn once, the player may have to clear it
		if(  uncouple_since==0  ) {
			uncouple_since = nonzero_ticks( welt->get_ticks() );
		}
		const sint64 limit = welt->has_calendar() ? welt->calendar_minutes_to_ticks( 30 ) : (sint64)(welt->ticks_per_world_month >> 3);
		if(  !uncouple_warned  &&  (sint64)(welt->get_ticks() - uncouple_since) > limit  ) {
			uncouple_warned = true;
			const halthandle_t halt = haltestelle_t::get_halt( uncouple_span.back(), owner );
			cbuffer_t buf;
			buf.printf( translator::translate("%s cannot continue after uncoupling at %s: its platform is still occupied."), get_name(), halt.is_bound() ? halt->get_name() : uncouple_span.back().get_str() );
			welt->get_message()->add_message( buf, uncouple_span.back().get_2d(), message_t::warnings, PLAYER_FLAG|get_owner()->get_player_nr(), IMG_EMPTY );
		}
		return;
	}
	uncouple_since = 0;
	uncouple_warned = false;

	// appear at the rear end of the tiles, facing as the whole train did
	route.clear();
	FOR( vector_tpl<koord3d>, const k, uncouple_span ) {
		route.append( k );
	}
	set_erstes_letztes();
	lay_out_on_route();
	for(  uint8 i=0;  i<anz_vehikel;  i++  ) {
		fahr[i]->last_stop_pos = fahr[i]->get_pos();
	}
	// keep only the tiles we stand on
	FOR( vector_tpl<koord3d>, const k, uncouple_span ) {
		if(  grund_t *gr = welt->lookup( k )  ) {
			if(  schiene_t *sch = obj_cast<schiene_t>( gr->get_weg( wt ) )  ) {
				bool on_it = false;
				for(  uint8 i=0;  !on_it  &&  i<anz_vehikel;  i++  ) {
					on_it = fahr[i]->get_pos()==k;
				}
				if(  on_it  ) {
					sch->reserve( self, ribi_t::none );
				}
				else {
					sch->unreserve( self );
				}
			}
		}
	}
	if(  P  ) {
		P->handover_to = convoihandle_t();
	}
	coupled_convoi = convoihandle_t();
	uncouple_span.clear();
	reserve_train_tiles();
	alte_richtung = fahr[0]->get_direction();
	recalc_traction( false );
	calc_loading();
	next_reservation_index = 0;
	welt->sync.add( this );

	const halthandle_t halt = haltestelle_t::get_halt( fahr[0]->get_pos(), owner );
	if(  halt.is_bound()  &&  halt==haltestelle_t::get_halt( schedule->get_current_entry().pos, owner )  ) {
		// load here as a train of its own
		state = LOADING;
		arrived_time = welt->get_ticks();
	}
	else {
		state = ROUTING_1;
	}
	wait_lock = 0;
	DBG_MESSAGE( "convoi_t::step_uncoupling()", "%s is back on the map", get_name() );
}


void convoi_t::detach_coupled_vehicles()
{
	if(  !is_coupled_primary()  ) {
		return;
	}
	convoi_t *c = coupled_convoi.get_rep();
	const sint32 own_fixed = sum_fixed_costs;
	while(  anz_vehikel > coupled_first  ) {
		vehicle_t *v = fahr[anz_vehikel-1];
		v->set_leading( false );
		remove_vehikel_bei( anz_vehikel-1 );
		v->set_convoi( c );
	}
	sum_fixed_costs = own_fixed;
	coupled_convoi = convoihandle_t();
	c->coupled_convoi = convoihandle_t();
	recalc_catg_index();
	calc_loading();
	c->set_erstes_letztes();
	c->recalc_traction( false );
	c->calc_loading();
	freight_info_resort = true;
	c->freight_info_resort = true;
}


void convoi_t::release_coupled_in_place()
{
	if(  !is_coupled_primary()  ) {
		return;
	}
	convoi_t *c = coupled_convoi.get_rep();
	detach_coupled_vehicles();
	// it stands where it is and finds its way on
	const waytype_t wt = c->fahr[0]->get_waytype();
	for(  uint8 i=0;  i<c->anz_vehikel;  i++  ) {
		if(  grund_t *gr = welt->lookup( c->fahr[i]->get_pos() )  ) {
			if(  schiene_t *sch = obj_cast<schiene_t>( gr->get_weg( wt ) )  ) {
				sch->unreserve( self );
				sch->reserve( c->self, ribi_t::none );
			}
		}
	}
	c->route.clear();
	c->alte_richtung = c->fahr[0]->get_direction();
	c->state = ROUTING_1;
	c->wait_lock = 0;
	welt->sync.add( c );
}


const char* convoi_t::send_to_depot(bool local)
{
	if(  state==COUPLED  ||  state==UNCOUPLING  ) {
		// fork, coupling: the primary decides where the vehicles go
		return "Not allowed while coupled to another train";
	}
	// iterate over all depots and try to find shortest route
	route_t *shortest_route = new route_t();
	route_t *route = new route_t();
	koord3d home = koord3d::invalid;
	vehicle_t *v = front();
	FOR(slist_tpl<depot_t*>, const depot, depot_t::get_depot_list()) {
		if (depot->get_waytype() != v->get_desc()->get_waytype()  ||  depot->get_owner() != get_owner()) {
			continue;
		}
		koord3d pos = depot->get_pos();

		if(!shortest_route->empty()  &&  koord_distance(pos, get_pos()) >= shortest_route->get_count()-1) {
			// the current route is already shorter, no need to search further
			continue;
		}
		if (v->calc_route(get_pos(), pos, 50, route)) { // do not care about speed
			if(  route->get_count() < shortest_route->get_count()  ||  shortest_route->empty()  ) {
				// just swap the pointers
				sim::swap(shortest_route, route);
				home = pos;
			}
		}
	}
	delete route;
	DBG_MESSAGE("shortest route has ", "%i hops", shortest_route->get_count()-1);

	if (local) {
		if (convoi_info_t *info = dynamic_cast<convoi_info_t*>(win_get_magic( magic_convoi_info+self.get_id()))) {
			info->route_search_finished();
		}
	}
	// if route to a depot has been found, update the convoi's schedule
	const char *txt;
	if(  !shortest_route->empty()  ) {
		schedule_t *schedule = get_schedule()->copy();
		schedule->insert(welt->lookup(home));
		schedule->set_current_stop( (schedule->get_current_stop()+schedule->get_count()-1)%schedule->get_count() );
		set_schedule(schedule);
		txt = "Convoi has been sent\nto the nearest depot\nof appropriate type.\n";
	}
	else {
		txt = "Home depot not found!\nYou need to send the\nconvoi to the depot\nmanually.";
	}
	delete shortest_route;

	return txt;
}


/*
 * Fork: bus layover. A layover tile (a road stop building with building_desc_t::get_layover_kind)
 * has two bays beside the lanes; a bus parked in one is off the lane (road_vehicle_t::is_off_lane),
 * so traffic and other buses drive past it. See layover_phase in simconvoi.h.
 */
inthashtable_tpl<uint64, convoi_t::layover_bays_t> convoi_t::layover_bays;
uint32 convoi_t::layover_changes = 0;

// queued convoys of all layover stops, in no particular order (see is_first_in_layover_queue)
static vector_tpl<convoihandle_t> layover_queue;


uint8 convoi_t::get_layover_kind(const grund_t *gr)
{
	if(  !gr  ||  !gr->is_halt()  ||  !gr->hat_weg(road_wt)  ) {
		return 0;
	}
	const gebaeude_t *gb = gr->find<gebaeude_t>();
	return gb ? gb->get_tile()->get_desc()->get_layover_kind() : 0;
}


/*
 * Fork: stand bays (Pelhřimov, 2026-11-29). A layover tile whose building has standbay set: a bus whose schedule
 * entry there is no Hold loads in the stand bay on its driving side, off the lane, booked only when it arrives and
 * never moved to another tile (the stand is the tile and travel direction, as the platforms count it). With the
 * bay taken, or coming the other way, it loads in the lane as at any stop. Hold entries use the waiting bays as
 * any layover. Only tiles with a waiting bay belong to a waiting area (get_waiting_kind).
 */
uint8 convoi_t::get_bay_role(const grund_t *gr, uint8 bay)
{
	const uint8 kind = get_layover_kind( gr );
	if(  kind==0  ||  bay>1  ) {
		return BAY_NONE;
	}
	const building_tile_desc_t *tile = gr->find<gebaeude_t>()->get_tile();
	switch(  tile->get_desc()->get_standbay()  ) {
		case building_desc_t::STANDBAY_ALL:
			// both sides: both bays are stands; one side: its outer bay
			return kind==building_desc_t::LAYOVER_ONE_SIDE  &&  bay==0 ? (uint8)BAY_NONE : (uint8)BAY_STAND;
		case building_desc_t::STANDBAY_MIXED: {
			// the stand on the side of the layout (0 east, 1 north, 2 west, 3 south); bay 0 is east or south
			const uint8 side = tile->get_layout() & 3;
			const uint8 stand = (side==0  ||  side==3) ? 0 : 1;
			return bay==stand ? (uint8)BAY_STAND : (uint8)BAY_WAIT;
		}
		default:
			return BAY_WAIT;
	}
}


uint8 convoi_t::get_waiting_kind(const grund_t *gr)
{
	const uint8 kind = get_layover_kind( gr );
	return kind  &&  (get_bay_role( gr, 0 )==BAY_WAIT  ||  get_bay_role( gr, 1 )==BAY_WAIT) ? kind : 0;
}


bool convoi_t::has_stand_bay(const grund_t *gr)
{
	return get_bay_role( gr, 0 )==BAY_STAND  ||  get_bay_role( gr, 1 )==BAY_STAND;
}


uint8 convoi_t::get_needed_bay_role(koord3d pos) const
{
	const grund_t *gr = welt->lookup( pos );
	if(  !schedule  ||  !has_stand_bay( gr )  ) {
		return BAY_WAIT;
	}
	// our entry there: the current one, or the first after it (waypoints on the way)
	const uint8 n = schedule->get_count();
	for(  uint8 k=0;  k<n;  k++  ) {
		const schedule_entry_t &e = schedule->entries[ (schedule->get_current_stop() + k) % n ];
		if(  e.pos==pos  ) {
			return e.stop_type==schedule_entry_t::hold ? (uint8)BAY_WAIT : (uint8)BAY_STAND;
		}
	}
	return BAY_WAIT;
}


bool convoi_t::next_stand_is_at(koord3d pos) const
{
	if(  !schedule  ||  schedule->get_count()<2  ) {
		return false;
	}
	const schedule_entry_t &next = schedule->entries[ (schedule->get_current_stop() + 1) % schedule->get_count() ];
	return next.pos==pos  &&  next.stop_type!=schedule_entry_t::hold  &&  has_stand_bay( welt->lookup( pos ) );
}


bool convoi_t::get_bay_offset(const grund_t *gr, uint8 bay, sint16 &dx, sint16 &dy)
{
	dx = dy = 0;
	const uint8 kind = get_layover_kind( gr );
	if(  kind==0  ||  bay>1  ) {
		return false;
	}
	const uint8 layout = gr->find<gebaeude_t>()->get_tile()->get_layout();
	switch(  kind  ) {
		case building_desc_t::LAYOVER_ONE_SIDE: {
			// both bays on the side of the layout: 0 = east, 1 = north, 2 = west, 3 = south; bay 0 next to the lane
			const sint16 d = bay==0 ? 275 : 415;
			switch(  layout & 3  ) {
				case 0:  dx =  d; break;
				case 1:  dy = -d; break;
				case 2:  dx = -d; break;
				default: dy =  d; break;
			}
			break;
		}
		case building_desc_t::LAYOVER_BOTH_SIDES: {
			// bay 0 east or south of the road, bay 1 west or north; a stand bay is closer to the lane (0.36, so the
			// island beside it has room for the canopy)
			const sint16 a = get_bay_role( gr, bay )==BAY_STAND ? 360 : 400;
			const sint16 d = bay==0 ? a : -a;
			if(  layout & 1  ) {
				dy = d;
			}
			else {
				dx = d;
			}
			break;
		}
		default: {
			// dead end: the road leaves 0 = south, 1 = east, 2 = north, 3 = west; the bays either side of it
			const sint16 d = bay==0 ? 250 : -250;
			if(  layout & 1  ) {
				dy = d;
			}
			else {
				dx = d;
			}
			break;
		}
	}
	return true;
}


convoihandle_t convoi_t::get_bay_owner(koord3d pos, uint8 bay)
{
	if(  layover_bays_t *b = layover_bays.access( layover_key(pos) )  ) {
		const convoihandle_t c = b->owner[bay];
		if(  c.is_bound()  &&  c->layover_bay==bay  &&  (c->layover_phase==LAYOVER_APPROACHING  ||  c->layover_phase==LAYOVER_PARKED)
			&&  (c->layover_pos==pos  ||  c->layover_tiles.is_contained( pos ))  ) {
			return c;
		}
	}
	return convoihandle_t();
}


// the bay lies beyond the other lane for a bus heading dir (it crosses that lane to get in and out)
static bool is_far_bay(const grund_t *gr, uint8 bay, ribi_t::ribi dir)
{
	sint16 dx, dy;
	if(  !convoi_t::get_bay_offset( gr, bay, dx, dy )  ) {
		return false;
	}
	sint16 rx = 0, ry = 0;
	if(  dir==ribi_t::north  ) { rx = 1; }
	else if(  dir==ribi_t::south  ) { rx = -1; }
	else if(  dir==ribi_t::east  ) { ry = 1; }
	else if(  dir==ribi_t::west  ) { ry = -1; }
	if(  world()->get_settings().is_drive_left()  ) {
		rx = -rx;
		ry = -ry;
	}
	return (rx  ||  ry)  &&  dx*rx + dy*ry < 0;
}


sint8 convoi_t::get_stand_bay(const grund_t *gr, ribi_t::ribi dir)
{
	if(  !ribi_t::is_single( dir )  ) {
		return -1;
	}
	for(  uint8 bay=0;  bay<2;  bay++  ) {
		if(  get_bay_role( gr, bay )==BAY_STAND  ) {
			// beside our lane (the one side kind lies beside one lane, so only that lane's direction has it)
			sint16 dx, dy;
			get_bay_offset( gr, bay, dx, dy );
			sint16 rx = 0, ry = 0;
			if(  dir==ribi_t::north  ) { rx = 1; }
			else if(  dir==ribi_t::south  ) { rx = -1; }
			else if(  dir==ribi_t::east  ) { ry = 1; }
			else if(  dir==ribi_t::west  ) { ry = -1; }
			if(  world()->get_settings().is_drive_left()  ) {
				rx = -rx;
				ry = -ry;
			}
			if(  dx*rx + dy*ry > 0  ) {
				return (sint8)bay;
			}
		}
	}
	return -1;
}


uint8 convoi_t::get_bay_tiles_needed() const
{
	if(  anz_vehikel==0  ) {
		return 0;
	}
	const uint32 len = get_length();
	if(  len<=CARUNITS_PER_TILE  ) {
		return 1;
	}
	uint32 n = (len + CARUNITS_PER_TILE - 1) / CARUNITS_PER_TILE;
	// heading north or west the front stops halfway through its tile (vehicle_t::hop), so the last vehicle
	// stands up to half a tile further back: it must still be on a tile of the bay
	const uint32 behind = len - fahr[anz_vehikel-1]->get_desc()->get_length();
	const uint32 half = CARUNITS_PER_TILE / 2;
	const uint32 nw = 1 + (behind > half ? (behind - half + CARUNITS_PER_TILE - 1) / CARUNITS_PER_TILE : 0);
	if(  nw > n  ) {
		n = nw;
	}
	return n<=MAX_BAY_TILES ? (uint8)n : 0;
}


// tile gr continues a row of bays of a tile like first heading along dir: a one-side or both-sides layover
// tile of the owner with the same layout (so the same bay lies at the same place), on a road along dir
static bool continues_bay_row(const grund_t *first, const grund_t *gr, ribi_t::ribi dir, const player_t *owner)
{
	const uint8 kind = convoi_t::get_waiting_kind( gr );
	if(  kind==0  ||  kind==building_desc_t::LAYOVER_DEAD_END  ||  kind!=convoi_t::get_waiting_kind( first )  ) {
		return false;
	}
	if(  gr->find<gebaeude_t>()->get_tile()->get_layout()!=first->find<gebaeude_t>()->get_tile()->get_layout()  ) {
		return false;
	}
	if(  !haltestelle_t::get_halt( gr->get_pos(), owner ).is_bound()  ) {
		return false;
	}
	const weg_t *w = gr->get_weg( road_wt );
	const ribi_t::ribi axis = ribi_t::doubles( dir );
	return w  &&  (w->get_ribi_unmasked() & axis)==axis;
}


bool convoi_t::get_bay_run(koord3d pos, ribi_t::ribi dir, uint8 n, const player_t *owner, vector_tpl<koord3d> &tiles)
{
	tiles.clear();
	const grund_t *first = welt->lookup( pos );
	if(  !first  ||  get_layover_kind( first )==0  ) {
		return false;
	}
	tiles.append( pos );
	if(  n<=1  ) {
		return true;
	}
	if(  !ribi_t::is_single( dir )  ||  !continues_bay_row( first, first, dir, owner )  ) {
		tiles.clear();
		return false;
	}
	const grund_t *gr = first;
	while(  tiles.get_count() < n  ) {
		grund_t *to;
		if(  !gr->get_neighbour( to, road_wt, ribi_t::backward( dir ) )  ||  !continues_bay_row( first, to, dir, owner )  ||  tiles.is_contained( to->get_pos() )  ) {
			tiles.clear();
			return false;
		}
		tiles.append( to->get_pos() );
		gr = to;
	}
	return true;
}


uint8 convoi_t::get_long_places_lost(const vector_tpl<koord3d> &tiles, uint8 bay, ribi_t::ribi dir) const
{
	if(  tiles.empty()  ||  !ribi_t::is_single( dir )  ) {
		return 0;
	}
	const grund_t *first = welt->lookup( tiles[0] );
	if(  !first  ||  !continues_bay_row( first, first, dir, owner )  ) {
		// a dead end, or a tile across the road: no row
		return 0;
	}
	// free bays of the row ahead of the front tile and behind the last one
	uint32 free_side[2] = { 0, 0 };
	for(  uint8 side=0;  side<2;  side++  ) {
		const grund_t *gr = welt->lookup( side==0 ? tiles[0] : tiles.back() );
		const ribi_t::ribi d = side==0 ? dir : ribi_t::backward( dir );
		grund_t *to;
		while(  gr  &&  free_side[side] < 8  &&  gr->get_neighbour( to, road_wt, d )  &&  continues_bay_row( first, to, dir, owner )  &&  !tiles.is_contained( to->get_pos() )  ) {
			const convoihandle_t holder = get_bay_owner( to->get_pos(), bay );
			if(  holder.is_bound()  &&  holder!=self  ) {
				break;
			}
			free_side[side]++;
			gr = to;
		}
	}
	// a long place is two tiles of a bay in a row
	const uint32 before = (free_side[0] + tiles.get_count() + free_side[1]) / 2;
	const uint32 after = free_side[0] / 2 + free_side[1] / 2;
	return (uint8)(before - after);
}


sint8 convoi_t::find_place(const grund_t *gr, ribi_t::ribi arrive_dir, vector_tpl<koord3d> &tiles, uint8 &loss, uint8 role) const
{
	tiles.clear();
	loss = 0;
	const uint8 kind = get_layover_kind( gr );
	const uint8 n = get_bay_tiles_needed();
	if(  kind==0  ||  n==0  ) {
		return -1;
	}
	if(  role==BAY_STAND  ) {
		// a stand: the stand bay on our driving side of this tile, one tile long (a bus longer than a tile loads in
		// the lane)
		const sint8 bay = n==1 ? get_stand_bay( gr, arrive_dir ) : -1;
		if(  bay<0  ) {
			return -1;
		}
		const convoihandle_t holder = get_bay_owner( gr->get_pos(), bay );
		if(  holder.is_bound()  &&  holder!=self  ) {
			return -1;
		}
		tiles.append( gr->get_pos() );
		return bay;
	}
	if(  get_waiting_kind( gr )==0  ||  next_stand_is_at( gr->get_pos() )  ) {
		// no waiting bay here, or our next stop is a stand of this tile: a bus in the waiting bay could not get
		// across to it, so it waits on another tile
		return -1;
	}
	// a bus longer than a tile: the same bay on the tiles behind, which it drives over to get there
	vector_tpl<koord3d> run;
	if(  !get_bay_run( gr->get_pos(), arrive_dir, n, owner, run )  ) {
		return -1;
	}
	// the bay that costs the buses longer than a tile the fewest places (short buses keep to single tiles
	// and dead ends while those have room), then both sides: the bay on our driving side first, the one
	// beyond the other lane only when it is taken (a one-way loop has all buses on one side)
	sint8 best = -1;
	uint8 best_loss = 255;
	for(  uint8 pass=0;  pass<2;  pass++  ) {
		for(  uint8 bay=0;  bay<2;  bay++  ) {
			if(  get_bay_role( gr, bay )!=BAY_WAIT  ) {
				continue;
			}
			if(  kind==building_desc_t::LAYOVER_BOTH_SIDES  &&  is_far_bay( gr, bay, arrive_dir )!=(pass==1)  ) {
				continue;
			}
			if(  kind!=building_desc_t::LAYOVER_BOTH_SIDES  &&  pass==1  ) {
				continue;
			}
			bool free = true;
			FOR( vector_tpl<koord3d>, const p, run ) {
				const convoihandle_t holder = get_bay_owner( p, bay );
				if(  holder.is_bound()  &&  holder!=self  ) {
					free = false;
					break;
				}
			}
			if(  !free  ) {
				continue;
			}
			if(  n>1  ) {
				// a bus longer than a tile pulls up to the end of the row: not here while that bay of the next
				// tile of the row is free
				grund_t *ahead;
				if(  gr->get_neighbour( ahead, road_wt, arrive_dir )  &&  continues_bay_row( gr, ahead, arrive_dir, owner )  ) {
					const convoihandle_t holder = get_bay_owner( ahead->get_pos(), bay );
					if(  !holder.is_bound()  ||  holder==self  ) {
						continue;
					}
				}
			}
			const uint8 l = get_long_places_lost( run, bay, arrive_dir );
			if(  l < best_loss  ) {
				best = bay;
				best_loss = l;
			}
		}
	}
	if(  best>=0  ) {
		tiles.clear();
		FOR( vector_tpl<koord3d>, const p, run ) { tiles.append( p ); }
		loss = best_loss;
	}
	return best;
}


bool convoi_t::has_bay_run_for_us(const vector_tpl<koord3d> &group, koord3d start) const
{
	const uint8 n = get_bay_tiles_needed();
	if(  n==0  ) {
		return false;
	}
	vector_tpl<koord3d> candidates( group );
	FOR( vector_tpl<koord3d>, const p, group ) {
		const halthandle_t halt = haltestelle_t::get_halt( p, owner );
		if(  halt.is_bound()  ) {
			FOR( slist_tpl<haltestelle_t::tile_t>, const &t, halt->get_tiles() ) {
				if(  get_waiting_kind( t.grund )  ) {
					candidates.append_unique( t.grund->get_pos() );
				}
			}
		}
	}
	// the next stop after the layover, to check that we can go on from there (as find_other_layover)
	const koord3d next = get_stop_after_route();
	const sint32 speed = speed_to_kmh( min_top_speed );
	vector_tpl<koord3d> run;
	FOR( vector_tpl<koord3d>, const p, candidates ) {
		// cheap first: a row of bays there in some direction
		bool any = false;
		for(  uint8 i=0;  i<4  &&  !any;  i++  ) {
			any = get_bay_run( p, ribi_t::nsew[i], n, owner, run );
		}
		if(  !any  ) {
			continue;
		}
		// we can drive in along the row (find_place's rules: its end, the bay tiles behind) and go on from there
		route_t r;
		if(  r.calc_route( welt, start, p, fahr[0], speed, 1 )==route_t::no_route  ||  r.get_count()<2  ) {
			continue;
		}
		const ribi_t::ribi dir = ribi_type( r.at( r.get_count()-2 ), r.back() );
		const grund_t *gr = welt->lookup( p );
		grund_t *ahead;
		if(  !get_bay_run( p, dir, n, owner, run )  ||  r.at( r.get_count()-2 )!=run[1]
			||  (gr->get_neighbour( ahead, road_wt, dir )  &&  continues_bay_row( gr, ahead, dir, owner ))  ) {
			continue;
		}
		if(  next!=koord3d::invalid  ) {
			route_t on;
			if(  on.calc_route( welt, p, next, fahr[0], speed, 1 )==route_t::no_route  ) {
				continue;
			}
		}
		return true;
	}
	return false;
}


void convoi_t::take_bay(koord3d pos, uint8 bay, uint8 phase, const vector_tpl<koord3d> &tiles_in)
{
	// (a copy: tiles_in may be our own layover_tiles, which release_layover clears)
	vector_tpl<koord3d> tiles( tiles_in );
	if(  tiles.empty()  ) {
		tiles.append( pos );
	}
	release_layover();
	layover_changes++;
	layover_pos = pos;
	layover_bay = bay;
	layover_phase = phase;
	layover_tiles.clear();
	FOR( vector_tpl<koord3d>, const p, tiles ) { layover_tiles.append( p ); }
	FOR( vector_tpl<koord3d>, const p, tiles ) {
		const uint64 key = layover_key( p );
		layover_bays_t *b = layover_bays.access( key );
		if(  !b  ) {
			layover_bays.put( key, layover_bays_t() );
			b = layover_bays.access( key );
		}
		b->owner[bay] = self;
	}
}


void convoi_t::release_layover()
{
	if(  layover_phase!=LAYOVER_NONE  ) {
		layover_changes++;
	}
	stand_wait_since = 0;
	stand_wait_warned = false;
	if(  layover_phase==LAYOVER_QUEUED  ) {
		layover_queue.remove( self );
	}
	else if(  layover_phase==LAYOVER_APPROACHING  ||  layover_phase==LAYOVER_PARKED  ) {
		vector_tpl<koord3d> tiles( layover_tiles );
		tiles.append_unique( layover_pos );
		FOR( vector_tpl<koord3d>, const p, tiles ) {
			const uint64 key = layover_key( p );
			if(  layover_bays_t *b = layover_bays.access( key )  ) {
				if(  b->owner[layover_bay]==self  ) {
					b->owner[layover_bay] = convoihandle_t();
				}
				if(  !b->owner[0].is_bound()  &&  !b->owner[1].is_bound()  ) {
					layover_bays.remove( key );
				}
			}
		}
	}
	if(  layover_phase==LAYOVER_PARKED  ) {
		// back into the lane on the screen
		for(  uint8 i=0;  i<anz_vehikel;  i++  ) {
			fahr[i]->mark_image_dirty( fahr[i]->get_image(), 0 );
		}
		layover_phase = LAYOVER_NONE;
		for(  uint8 i=0;  i<anz_vehikel;  i++  ) {
			fahr[i]->mark_image_dirty( fahr[i]->get_image(), 0 );
		}
	}
	layover_phase = LAYOVER_NONE;
	layover_pos = koord3d::invalid;
	layover_bay = 0;
	layover_since = 0;
	layover_warned = false;
	layover_tiles.clear();
}


// a road tile of the waiting area: a layover tile of one of our stops, or a road tile next to one
bool convoi_t::is_in_layover_area(const grund_t *gr, const player_t *owner)
{
	if(  !gr  ) {
		return false;
	}
	if(  get_waiting_kind( gr )  ) {
		return haltestelle_t::get_halt( gr->get_pos(), owner ).is_bound();
	}
	const weg_t *w = gr->get_weg( road_wt );
	if(  !w  ) {
		return false;
	}
	for(  uint8 i=0;  i<4;  i++  ) {
		grund_t *to;
		if(  (w->get_ribi_unmasked() & ribi_t::nsew[i])  &&  gr->get_neighbour( to, road_wt, ribi_t::nsew[i] )  ) {
			if(  get_waiting_kind( to )  &&  haltestelle_t::get_halt( to->get_pos(), owner ).is_bound()  ) {
				return true;
			}
		}
	}
	return false;
}


void convoi_t::get_layover_group(koord3d start, const player_t *owner, vector_tpl<koord3d> &group)
{
	group.clear();
	vector_tpl<koord3d> open, seen;
	open.append( start );
	seen.append( start );
	while(  !open.empty()  &&  seen.get_count() < 256  ) {
		const koord3d p = open.pop_back();
		const grund_t *gr = welt->lookup( p );
		if(  !gr  ) {
			continue;
		}
		if(  get_waiting_kind( gr )  &&  haltestelle_t::get_halt( p, owner ).is_bound()  ) {
			group.append( p );
		}
		const weg_t *w = gr->get_weg( road_wt );
		if(  !w  ) {
			continue;
		}
		for(  uint8 i=0;  i<4;  i++  ) {
			grund_t *to;
			if(  (w->get_ribi_unmasked() & ribi_t::nsew[i])  &&  gr->get_neighbour( to, road_wt, ribi_t::nsew[i] )
				&&  !seen.is_contained( to->get_pos() )  &&  is_in_layover_area( to, owner )  ) {
				seen.append( to->get_pos() );
				open.append( to->get_pos() );
			}
		}
	}
}


bool convoi_t::is_first_in_layover_queue(const vector_tpl<koord3d> &group) const
{
	// the order is that of arrival in front of the waiting area (layover_since); a convoy still on its way does not count
	FOR( vector_tpl<convoihandle_t>, const c, layover_queue ) {
		if(  !c.is_bound()  ||  c==self  ||  c->layover_phase!=LAYOVER_QUEUED  ||  c->layover_since==0  ||  !group.is_contained( c->layover_pos )  ) {
			continue;
		}
		if(  layover_phase!=LAYOVER_QUEUED  ||  layover_since==0  ) {
			// somebody waits in front of it already
			return false;
		}
		// (by the time waited: the tick counter may wrap)
		const uint32 now = welt->get_ticks();
		const uint32 waited = now - layover_since, c_waited = now - c->layover_since;
		if(  c_waited > waited  ||  (c_waited==waited  &&  c->self.get_id() < self.get_id())  ) {
			return false;
		}
	}
	return true;
}


// direction of the last step of a route (all: it has one tile only)
static ribi_t::ribi get_arrival_dir(const route_t &r)
{
	return r.get_count()>1 ? ribi_type( r.at(r.get_count()-2), r.back() ) : (ribi_t::ribi)ribi_t::all;
}


bool convoi_t::find_other_layover(const vector_tpl<koord3d> &group, koord3d start, koord3d not_here, uint8 max_loss, uint32 max_count,
	koord3d &pos, route_t &way, sint8 &bay, vector_tpl<koord3d> &tiles, uint8 &loss, koord3d behind)
{
	if(  anz_vehikel==0  ) {
		return false;
	}
	// the next stop after the layover, to check that we can go on from there
	const koord3d next = get_stop_after_route();
	// also the layover tiles of the same stops beyond the waiting area (rows of bays round a stop with
	// plain road between them); the queue stays that of our waiting area
	vector_tpl<koord3d> candidates( group );
	FOR( vector_tpl<koord3d>, const p, group ) {
		const halthandle_t halt = haltestelle_t::get_halt( p, owner );
		if(  !halt.is_bound()  ) {
			continue;
		}
		FOR( slist_tpl<haltestelle_t::tile_t>, const &t, halt->get_tiles() ) {
			if(  get_waiting_kind( t.grund )  ) {
				candidates.append_unique( t.grund->get_pos() );
			}
		}
	}
	const koord3d here = fahr[0]->get_pos();
	const sint32 speed = speed_to_kmh( min_top_speed );
	uint32 best = 0xFFFFFFFFu;
	uint8 best_loss = 255;
	vector_tpl<koord3d> place;
	FOR( vector_tpl<koord3d>, const p, candidates ) {
		const grund_t *gr = welt->lookup( p );
		if(  p==not_here  ||  get_waiting_kind( gr )==0  ) {
			continue;
		}
		const convoihandle_t h0 = get_bay_owner( p, 0 ), h1 = get_bay_owner( p, 1 );
		if(  h0.is_bound()  &&  h0!=self  &&  h1.is_bound()  &&  h1!=self  ) {
			continue;
		}
		if(  !group.is_contained( p )  ) {
			// another waiting area: not before the buses that wait in front of it
			vector_tpl<koord3d> other;
			get_layover_group( p, owner, other );
			if(  !is_first_in_layover_queue( other )  ) {
				continue;
			}
		}
		// (route_t directly: road_vehicle_t::calc_route would drop a choose sign's reservation)
		route_t r;
		if(  p==start  &&  start!=here  ) {
			// the tile in front of a bus at the gate (calc_route finds no way to the tile it starts on)
			r.append( start );
		}
		else if(  r.calc_route( welt, start, p, fahr[0], speed, 1 )==route_t::no_route  ) {
			continue;
		}
		if(  r.get_count() > max_count  ) {
			continue;
		}
		if(  start!=here  &&  r.get_count()>1  &&  r.at(1)==(behind!=koord3d::invalid ? behind : here)  ) {
			// would turn round on the road behind us (or at the waypoint the way starts from); not when that tile is
			// a dead end: every way out of it turns there (Tábor, aut.nádraží, 2026-12-08: a bus queued in front of a
			// dead-end layover tile whose bays were taken could reach the eight other tiles of the stop only by turning
			// in it, and waited half an hour beside 16 free bays)
			const grund_t *sg = welt->lookup( start );
			const weg_t *sw = sg ? sg->get_weg( road_wt ) : NULL;
			if(  !sw  ||  !ribi_t::is_single( sw->get_ribi_unmasked() )  ) {
				continue;
			}
		}
		// the way in (a way of one tile: from our tile)
		const ribi_t::ribi dir = r.get_count()>1 ? get_arrival_dir( r ) : (start!=here ? ribi_type( here, start ) : (ribi_t::ribi)ribi_t::all);
		uint8 l;
		const sint8 b = find_place( gr, dir, place, l );
		if(  b<0  ||  l>max_loss  ) {
			continue;
		}
		if(  l > best_loss  ||  (l==best_loss  &&  r.get_count() >= best)  ) {
			continue;
		}
		if(  place.get_count()>1  &&  (r.get_count()>1 ? r.at( r.get_count()-2 ) : here)!=place[1]  ) {
			// a bus longer than a tile must come in over the tiles of its bay
			continue;
		}
		if(  next!=koord3d::invalid  ) {
			route_t on;
			if(  on.calc_route( welt, p, next, fahr[0], speed, 1 )==route_t::no_route  ) {
				continue;
			}
		}
		best = r.get_count();
		best_loss = l;
		pos = p;
		bay = b;
		tiles.clear();
		FOR( vector_tpl<koord3d>, const p, place ) { tiles.append( p ); }
		loss = l;
		way.clear();
		way.append( &r );
	}
	return best != 0xFFFFFFFFu;
}


uint32 convoi_t::get_layover_splice(uint32 from) const
{
	const uint32 last = get_last_waypoint_index( route, from );
	return last!=INVALID_INDEX  &&  last>from ? last : from;
}


koord3d convoi_t::get_stop_after_route() const
{
	if(  !schedule  ||  schedule->get_count()<2  ) {
		return koord3d::invalid;
	}
	return schedule->entries[ (get_route_entry()+1) % schedule->get_count() ].pos;
}


bool convoi_t::is_at_layover_group(const grund_t *gr, const vector_tpl<koord3d> &group)
{
	if(  group.is_contained( gr->get_pos() )  ) {
		return true;
	}
	const weg_t *w = gr->get_weg( road_wt );
	for(  uint8 i=0;  w  &&  i<4;  i++  ) {
		grund_t *to;
		if(  (w->get_ribi_unmasked() & ribi_t::nsew[i])  &&  gr->get_neighbour( to, road_wt, ribi_t::nsew[i] )  &&  group.is_contained( to->get_pos() )  ) {
			return true;
		}
	}
	return false;
}


void convoi_t::plan_layover()
{
	if(  anz_vehikel==0  ||  fahr[0]->get_waytype()!=road_wt  ) {
		release_layover();
		return;
	}
	if(  layover_phase==LAYOVER_PARKED  ) {
		if(  fahr[0]->get_pos()==layover_pos  &&  get_layover_kind( welt->lookup(layover_pos) )  ) {
			// still in the bay: it pulls out when it moves (leave_bay)
			return;
		}
		release_layover();
	}
	if(  route.empty()  ) {
		release_layover();
		return;
	}
	const koord3d target = route.back();
	const grund_t *gr = welt->lookup( target );
	if(  get_needed_bay_role( target )==BAY_STAND  ) {
		// a stand bay is booked only when the bus gets there (layover_arrived): a bus far away must not hold a
		// stand against the one at the station
		release_layover();
		return;
	}
	if(  get_waiting_kind( gr )==0  ||  !haltestelle_t::get_halt( target, owner ).is_bound()  ||  !fits_in_bay()  ) {
		// not a layover, or too long for a bay: stands in the lane as at any stop
		release_layover();
		return;
	}
	if(  layover_phase==LAYOVER_APPROACHING  &&  layover_pos==target  ) {
		return;
	}
	vector_tpl<koord3d> group;
	get_layover_group( target, owner, group );
	// with waypoints on the way, another tile only by a way from the last of them (Pelhřimov, ICOM, 2026-12-03:
	// a bus over three waypoints to a full tile queued with five tiles of its area free)
	const uint32 splice = get_layover_splice( 0 );
	const koord3d start = route.at( splice );
	if(  get_bay_tiles_needed()>1  ) {
		// longer than a tile: a bay on a row of layover tiles; with none in reach (dead ends, single tiles) it
		// stands in the lane as before rather than wait for good
		if(  !has_bay_run_for_us( group, start )  ) {
			release_layover();
			return;
		}
	}
	const bool queued_here = layover_phase==LAYOVER_QUEUED  &&  group.is_contained( layover_pos );
	if(  !queued_here  ) {
		release_layover();
	}
	if(  is_first_in_layover_queue( group )  ) {
		vector_tpl<koord3d> tiles;
		uint8 loss;
		const sint8 bay = find_place( gr, get_arrival_dir( route ), tiles, loss );
		if(  bay>=0  &&  loss==0  ) {
			take_bay( target, bay, LAYOVER_APPROACHING, tiles );
			return;
		}
		// another layover tile of the area with a free bay (the way to it from the last waypoint on the way);
		// with a bay here, only one that costs the longer buses fewer places and is not far out of the way
		koord3d pos;
		route_t way;
		vector_tpl<koord3d> other_tiles;
		sint8 other_bay;
		uint8 other_loss;
		if(  find_other_layover( group, start, target, bay>=0 ? loss-1 : 255, bay>=0 ? route.get_count()-splice+16 : 0xFFFFFFFFu,
				pos, way, other_bay, other_tiles, other_loss, splice>0 ? route.at( splice-1 ) : koord3d::invalid )  ) {
			// the way starts at the tile it is spliced on
			route.remove_koord_from( splice );
			route.append( &way );
			take_bay( pos, other_bay, LAYOVER_APPROACHING, other_tiles );
			return;
		}
		if(  bay>=0  ) {
			take_bay( target, bay, LAYOVER_APPROACHING, tiles );
			return;
		}
	}
	// no bay: it will wait in front of the waiting area
	if(  queued_here  ) {
		layover_pos = target;
	}
	else {
		// the place in the queue counts from the arrival in front of it (layover_gate)
		layover_phase = LAYOVER_QUEUED;
		layover_pos = target;
		layover_since = 0;
		layover_queue.append( self );
		layover_changes++;
	}
}


bool convoi_t::take_bay_at_gate(const vector_tpl<koord3d> &group, const grund_t *next, uint32 next_index)
{
	return find_bay_on_way( layover_pos, group, next, next_index, true );
}


bool convoi_t::find_bay_on_way(koord3d target, const vector_tpl<koord3d> &group, const grund_t *next, uint32 next_index, bool book)
{
	vector_tpl<koord3d> tiles;
	uint8 loss;
	const sint8 bay = find_place( welt->lookup( target ), get_arrival_dir( route ), tiles, loss );
	if(  bay>=0  &&  loss==0  ) {
		if(  book  ) {
			take_bay( target, bay, LAYOVER_APPROACHING, tiles );
		}
		return true;
	}
	// with a bay at our tile, another only if it costs the longer buses fewer places and is not far out of the way;
	// the next tile stays the same, only the way after it changes (after the last waypoint, if there is one)
	if(  next  &&  next_index < route.get_count()  &&  route.at(next_index)==next->get_pos()  ) {
		const uint32 splice = get_layover_splice( next_index );
		const uint32 left = route.get_count() - splice;
		koord3d pos;
		route_t way;
		vector_tpl<koord3d> other_tiles;
		sint8 other_bay;
		uint8 other_loss;
		if(  find_other_layover( group, route.at( splice ), target, bay>=0 ? loss-1 : 255, bay>=0 ? left+16 : 0xFFFFFFFFu,
				pos, way, other_bay, other_tiles, other_loss, splice>next_index ? route.at( splice-1 ) : koord3d::invalid )  ) {
			if(  book  ) {
				route.remove_koord_from( splice );
				route.append( &way );
				take_bay( pos, other_bay, LAYOVER_APPROACHING, other_tiles );
			}
			return true;
		}
	}
	if(  bay>=0  ) {
		if(  book  ) {
			take_bay( target, bay, LAYOVER_APPROACHING, tiles );
		}
		return true;
	}
	return false;
}


/*
 * Bays are booked when a bus sets off for the layover (plan_layover), so a bus that set off later from
 * nearer can get to the gate first, find every bay booked and queue on the way in, in front of the buses
 * that booked them (Praha-Uhříněves 2026-11-02: four buses of line 126 out of a far depot booked all
 * four bays, one out of a near one stood on the only tile into the layover with them behind it).
 */
bool convoi_t::take_bay_from_behind(const vector_tpl<koord3d> &group, const grund_t *next, uint32 next_index)
{
	vector_tpl<koord3d> tiles;
	tiles.append( layover_pos );
	FOR( vector_tpl<koord3d>, const p, group ) {
		tiles.append_unique( p );
	}
	vector_tpl<koord3d> place;
	uint8 loss;
	FOR( vector_tpl<koord3d>, const p, tiles ) {
		for(  uint8 i=0;  i<4;  i++  ) {
			if(  find_place( welt->lookup( p ), ribi_t::nsew[i], place, loss )>=0  ) {
				// a place for us is free: it goes by the queue (it may be one we cannot reach, then we wait as before)
				return false;
			}
		}
	}
	FOR( vector_tpl<koord3d>, const p, tiles ) {
		for(  uint8 bay=0;  bay<2;  bay++  ) {
			const convoihandle_t holder = get_bay_owner( p, bay );
			if(  !holder.is_bound()  ||  holder==self  ||  holder->layover_phase!=LAYOVER_APPROACHING  ||  holder->anz_vehikel==0
				||  holder->route.empty()  ||  holder->route.back()!=p  ||  holder->layover_pos!=p  ) {
				continue;
			}
			// its way on to the bay runs over a tile we stand on
			bool behind = false;
			for(  uint32 i=holder->front()->get_route_index();  i<holder->route.get_count()  &&  !behind;  i++  ) {
				for(  uint8 v=0;  v<anz_vehikel  &&  !behind;  v++  ) {
					behind = holder->route.at(i)==fahr[v]->get_pos();
				}
			}
			if(  !behind  ) {
				continue;
			}
			// it queues (from its arrival at the gate, so behind us) and we try again
			const vector_tpl<koord3d> holder_tiles( holder->layover_tiles );
			holder->release_layover();
			holder->layover_phase = LAYOVER_QUEUED;
			holder->layover_pos = p;
			holder->layover_since = 0;
			layover_queue.append( holder );
			if(  take_bay_at_gate( group, next, next_index )  ) {
				dbg->message( "convoi_t::take_bay_from_behind()", "%s takes the layover bay at %s of %s behind it", get_name(), layover_pos.get_str(), holder->get_name() );
				return true;
			}
			// no use to us (the other way there is closed, or too short for us): it keeps it
			holder->take_bay( p, bay, LAYOVER_APPROACHING, holder_tiles );
		}
	}
	return false;
}


bool convoi_t::layover_gate(const grund_t *next, uint32 next_index)
{
	if(  layover_phase!=LAYOVER_QUEUED  ) {
		return true;
	}
	const grund_t *target = welt->lookup( layover_pos );
	const halthandle_t halt = haltestelle_t::get_halt( layover_pos, owner );
	if(  get_waiting_kind( target )==0  ||  !halt.is_bound()  ||  route.empty()  ||  route.back()!=layover_pos  ) {
		// the stop was rebuilt or the route changed
		release_layover();
		return true;
	}
	// a queued bus waits in front of a layover tile or a junction next to one
	if(  !next  ||  !is_in_layover_area( next, owner )  ) {
		return true;
	}
	if(  !get_waiting_kind( next )  ) {
		const weg_t *w = next->get_weg( road_wt );
		if(  !w  ||  !ribi_t::is_threeway( w->get_ribi_unmasked() )  ) {
			return true;
		}
	}
	vector_tpl<koord3d> group;
	get_layover_group( layover_pos, owner, group );
	// only in front of the waiting area it queues for, and past its waypoints: not in front of the waiting bays of
	// another stop on the way (Pelhřimov, 2026-12-03: a bus for ICOM queued on the bus station's stop tile)
	if(  !is_at_layover_group( next, group )  ||  get_layover_splice( next_index )!=next_index  ) {
		return true;
	}
	if(  layover_since==0  ) {
		// arrived in front of the waiting area: in the queue from now on
		layover_since = nonzero_ticks( welt->get_ticks() );
		layover_changes++;
	}
	if(  is_first_in_layover_queue( group )  &&  take_bay_at_gate( group, next, next_index )  ) {
		return true;
	}
	// a bay booked by a bus behind us is no use to the buses in front of us in the queue either (they
	// may wait at another gate of the area), so this does not wait for our turn
	if(  take_bay_from_behind( group, next, next_index )  ) {
		return true;
	}
	// wait here; warn once after half an hour
	const sint64 limit = welt->has_calendar() ? welt->calendar_minutes_to_ticks( 30 ) : (sint64)(welt->ticks_per_world_month >> 4);
	if(  !layover_warned  &&  (sint64)(welt->get_ticks() - layover_since) > limit  ) {
		layover_warned = true;
		cbuffer_t buf;
		buf.printf( translator::translate("%s has been waiting for a free layover bay at %s for half an hour."), get_name(), halt->get_name() );
		welt->get_message()->add_message( buf, fahr[0]->get_pos().get_2d(), message_t::warnings, PLAYER_FLAG|get_owner()->get_player_nr(), IMG_EMPTY );
	}
	return false;
}


void convoi_t::layover_arrived()
{
	if(  anz_vehikel==0  ||  fahr[0]->get_waytype()!=road_wt  ) {
		return;
	}
	const koord3d here = fahr[0]->get_pos();
	// a waiting bay for a Hold, a stand bay for any other entry at a stand tile (plain layover tiles: waiting bays)
	const uint8 role = get_needed_bay_role( here );
	if(  (layover_phase==LAYOVER_PARKED  ||  layover_phase==LAYOVER_APPROACHING)  &&  here==layover_pos  &&  get_bay_role( welt->lookup( here ), layover_bay )!=role  ) {
		// in the bay of the other role of this tile (the schedule changed): choose again
		release_layover();
	}
	if(  layover_phase==LAYOVER_PARKED  &&  here==layover_pos  ) {
		return;
	}
	if(  layover_phase==LAYOVER_APPROACHING  &&  here==layover_pos  ) {
		for(  uint8 i=0;  i<anz_vehikel;  i++  ) {
			fahr[i]->mark_image_dirty( fahr[i]->get_image(), 0 );
		}
		layover_phase = LAYOVER_PARKED;
		for(  uint8 i=0;  i<anz_vehikel;  i++  ) {
			fahr[i]->mark_image_dirty( fahr[i]->get_image(), 0 );
		}
		return;
	}
	release_layover();
	// came here without a bay of this tile: take one if free, else it stands in the lane
	const grund_t *gr = welt->lookup( here );
	if(  get_layover_kind( gr )  &&  fits_in_bay()  ) {
		vector_tpl<koord3d> tiles;
		uint8 loss;
		const sint8 bay = find_place( gr, fahr[0]->get_direction(), tiles, loss, role );
		if(  bay>=0  ) {
			take_bay( here, bay, LAYOVER_APPROACHING, tiles );
			layover_arrived();
		}
	}
}


bool convoi_t::may_leave_bay() const
{
	const grund_t *gr = welt->lookup( layover_pos );
	if(  !gr  ) {
		return true;
	}
	// the one-side bays and the far bay of both sides lie beyond one lane: cross only when the tile is
	// clear; else mind our lane only
	const ribi_t::ribi dir = fahr[0]->get_direction();
	const uint8 kind = get_layover_kind( gr );
	const bool crosses = kind==building_desc_t::LAYOVER_ONE_SIDE  ||  (kind==building_desc_t::LAYOVER_BOTH_SIDES  &&  is_far_bay( gr, layover_bay, dir ));
	// fork, stand bays: a bus in a stand bay pulls out in front of a bus standing still in a lane of the tile (one that
	// came to a taken stand and loads beside it), also when it turns to leave the other way across that lane, so a
	// later bus does not hold it in its bay ("if a bus is in a stand, it waits and the others go around it"); moving
	// traffic still keeps it in, and the next tile is checked as for every pull-out (road_vehicle_t::can_enter_tile)
	const bool past_standing = get_bay_role( gr, layover_bay )==BAY_STAND;
	// every tile of the bay: a bus longer than a tile comes back into the lane on all of them
	vector_tpl<koord3d> tiles( layover_tiles );
	tiles.append_unique( layover_pos );
	FOR( vector_tpl<koord3d>, const p, tiles ) {
		const grund_t *t = welt->lookup( p );
		if(  !t  ) {
			continue;
		}
		for(  uint8 i=1;  i<t->get_top();  i++  ) {
			const vehicle_base_t *v = obj_cast<vehicle_base_t>( t->obj_bei(i) );
			if(  !v  ||  v->get_typ()==obj_t::pedestrian  ||  v->get_waytype()!=road_wt  ||  v->is_off_lane()  ) {
				continue;
			}
			if(  const road_vehicle_t *rv = obj_cast<road_vehicle_t>( v )  ) {
				if(  rv->get_convoi()==this  ) {
					continue;
				}
				if(  past_standing  &&  rv->get_convoi()  &&  rv->get_convoi()->is_standing()  &&  rv->get_convoi()->get_akt_speed()==0  ) {
					continue;
				}
			}
			if(  crosses  ||  v->get_direction()==dir  ) {
				return false;
			}
		}
	}
	return true;
}


bool convoi_t::get_layover_after_stand(koord3d &target) const
{
	if(  route.empty()  ||  route.back()==fahr[0]->get_pos()  ) {
		return false;
	}
	target = route.back();
	return get_needed_bay_role( target )==BAY_WAIT  &&  get_waiting_kind( welt->lookup( target ) )
		&&  haltestelle_t::get_halt( target, owner ).is_bound()  &&  fits_in_bay();
}


bool convoi_t::may_leave_stand(const grund_t *next, uint32 next_index)
{
	// fork, stand bays (the owner, 2026-12-08: "if all are full, it stands at the last stop", bus stations only): a
	// bus set down in a stand bay that goes on to a layover waits in the stand while every waiting bay there is
	// taken, rather than queue in the lane in front of the layover. Buses at ordinary stops queue as before.
	koord3d target;
	if(  get_bay_role( welt->lookup( layover_pos ), layover_bay )!=BAY_STAND  ||  !get_layover_after_stand( target )
		||  next_index >= route.get_count()  ) {
		stand_wait_since = 0;
		return true;
	}
	// searched already and nothing changed since: wait on (and look again at least every calendar minute)
	const uint32 now = welt->get_ticks();
	const uint32 recheck = welt->has_calendar() ? (uint32)welt->calendar_minutes_to_ticks( 1 ) : (uint32)(welt->ticks_per_world_month >> 8);
	if(  stand_wait_since  &&  stand_checked_changes==layover_changes  &&  now - stand_checked_tick < recheck  ) {
		return false;
	}
	stand_checked_changes = layover_changes;
	stand_checked_tick = now;
	vector_tpl<koord3d> group;
	get_layover_group( target, owner, group );
	if(  get_bay_tiles_needed()>1  &&  !has_bay_run_for_us( group, route.at( get_layover_splice( next_index ) ) )  ) {
		// longer than a tile with no row for it: stands in the lane there as before, never waits for good
		stand_wait_since = 0;
		return true;
	}
	// the buses queued in front of the layover go first
	if(  is_first_in_layover_queue( group )  &&  find_bay_on_way( target, group, next, next_index, false )  ) {
		stand_wait_since = 0;
		return true;
	}
	if(  stand_wait_since==0  ) {
		stand_wait_since = nonzero_ticks( now );
	}
	const sint64 limit = welt->has_calendar() ? welt->calendar_minutes_to_ticks( 30 ) : (sint64)(welt->ticks_per_world_month >> 4);
	if(  !stand_wait_warned  &&  (sint64)(now - stand_wait_since) > limit  ) {
		stand_wait_warned = true;
		const halthandle_t halt = haltestelle_t::get_halt( target, owner );
		cbuffer_t buf;
		buf.printf( translator::translate("%s has been waiting for a free layover bay at %s for half an hour."), get_name(), halt.is_bound() ? halt->get_name() : "?" );
		welt->get_message()->add_message( buf, fahr[0]->get_pos().get_2d(), message_t::warnings, PLAYER_FLAG|get_owner()->get_player_nr(), IMG_EMPTY );
	}
	return false;
}


void convoi_t::leave_bay(const grund_t *next, uint32 next_index)
{
	if(  layover_phase==LAYOVER_PARKED  ) {
		// fork, stand bays: plan_layover books nothing while a bus stands in a bay; from a stand bay (a set-down
		// stand) to a layover it chooses now, as plan_layover does from an ordinary stop: a free bay of its tile,
		// else of another tile in reach (Tábor, aut.nádraží, 2026-12-08: it only queued for its tile, and the queue
		// never looked at the eight other tiles), the queue only with none free (2026-11-29: before, it held in the
		// lane of its scheduled tile, beside the bus in that tile's waiting bay, which then could not pull out)
		const grund_t *here = welt->lookup( layover_pos );
		const bool from_stand = get_bay_role( here, layover_bay )==BAY_STAND;
		release_layover();
		koord3d target;
		if(  from_stand  &&  get_layover_after_stand( target )  ) {
			vector_tpl<koord3d> group;
			get_layover_group( target, owner, group );
			if(  get_bay_tiles_needed()>1  &&  next_index < route.get_count()  &&  !has_bay_run_for_us( group, route.at( get_layover_splice( next_index ) ) )  ) {
				// longer than a tile with no row for it: stands in the lane there as before
				return;
			}
			if(  is_first_in_layover_queue( group )  &&  find_bay_on_way( target, group, next, next_index, true )  ) {
				return;
			}
			layover_phase = LAYOVER_QUEUED;
			layover_pos = target;
			layover_since = 0;
			layover_queue.append( self );
			layover_changes++;
		}
	}
}


void convoi_t::restore_layover_bays()
{
	layover_bays.clear();
	layover_queue.clear();
	FOR( vector_tpl<convoihandle_t>, const c, welt->convoys() ) {
		convoi_t *cnv = c.get_rep();
		if(  cnv->layover_phase==LAYOVER_NONE  ) {
			continue;
		}
		const bool usable = get_layover_kind( welt->lookup( cnv->layover_pos ) )  &&  cnv->get_vehicle_count()>0  &&  cnv->front()->get_waytype()==road_wt;
		if(  cnv->layover_phase==LAYOVER_QUEUED  ) {
			if(  usable  &&  get_waiting_kind( welt->lookup( cnv->layover_pos ) )  ) {
				layover_queue.append( c );
			}
			else {
				cnv->layover_phase = LAYOVER_NONE;
				cnv->layover_pos = koord3d::invalid;
			}
			continue;
		}
		// the tiles of its bay: the tiles behind the front one for a bus longer than a tile, heading the way
		// it stands (parked) or comes in (on its way there)
		vector_tpl<koord3d> tiles;
		bool free = usable  &&  cnv->layover_bay<2;
		if(  free  ) {
			ribi_t::ribi dir = cnv->front()->get_direction();
			if(  cnv->layover_phase==LAYOVER_APPROACHING  &&  cnv->route.get_count()>1  &&  cnv->route.back()==cnv->layover_pos  ) {
				dir = get_arrival_dir( cnv->route );
			}
			free = cnv->get_bay_tiles_needed()>0  &&  get_bay_run( cnv->layover_pos, dir, cnv->get_bay_tiles_needed(), cnv->owner, tiles );
			FOR( vector_tpl<koord3d>, const p, tiles ) {
				if(  get_bay_owner( p, cnv->layover_bay ).is_bound()  ) {
					free = false;
				}
			}
		}
		if(  free  ) {
			const uint8 phase = cnv->layover_phase;
			cnv->layover_phase = LAYOVER_NONE;
			cnv->take_bay( cnv->layover_pos, cnv->layover_bay, phase, tiles );
		}
		else {
			// the bay is taken or gone: it stands in the lane
			cnv->layover_phase = LAYOVER_NONE;
			cnv->layover_pos = koord3d::invalid;
			cnv->layover_tiles.clear();
		}
	}
}


bool convoi_t::is_bay_occupied(koord3d pos)
{
	for(  uint8 bay=0;  bay<2;  bay++  ) {
		const convoihandle_t c = get_bay_owner( pos, bay );
		if(  c.is_bound()  &&  c->is_parked_in_bay()  ) {
			return true;
		}
	}
	return false;
}


void convoi_t::release_bays_at(koord3d pos)
{
	for(  uint8 bay=0;  bay<2;  bay++  ) {
		const convoihandle_t c = get_bay_owner( pos, bay );
		if(  c.is_bound()  ) {
			c->release_layover();
		}
	}
}
