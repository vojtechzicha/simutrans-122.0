/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <algorithm>

#include "freight_list_sorter.h"

#include "simcity.h"
#include "simcolor.h"
#include "simconvoi.h"
#include "simdebug.h"
#include "simfab.h"
#include "simhalt.h"
#include "simintr.h"
#include "simline.h"
#include "simmem.h"
#include "simmesg.h"
#include "simplan.h"
#include "player/simplay.h"
#include "gui/simwin.h"
#include "simworld.h"
#include "simware.h"

#include "bauer/hausbauer.h"
#include "bauer/goods_manager.h"

#include "descriptor/goods_desc.h"
#include "descriptor/tunnel_desc.h"

#include "boden/boden.h"
#include "boden/grund.h"
#include "boden/wasser.h"
#include "boden/wege/strasse.h"

#include "dataobj/settings.h"
#include "dataobj/schedule.h"
#include "dataobj/loadsave.h"
#include "dataobj/translator.h"
#include "dataobj/environment.h"
#include "dataobj/station_reach.h"

#include "obj/gebaeude.h"
#include "obj/label.h"
#include "obj/tunnel.h"
#include "obj/wayobj.h"

#include "gui/halt_info.h"
#include "gui/minimap.h"

#include "utils/simrandom.h"
#include "utils/simstring.h"
#include "utils/plainstring.h"

#include "tpl/binary_heap_tpl.h"

#include "vehicle/simpeople.h"

karte_ptr_t haltestelle_t::welt;

vector_tpl<halthandle_t> haltestelle_t::alle_haltestellen;

stringhashtable_tpl<halthandle_t> haltestelle_t::all_names;

// hash table only used during loading
inthashtable_tpl<sint32,halthandle_t> *haltestelle_t::all_koords = NULL;
// since size_x*size_y < 0x1000000, we have just to shift the high bits
#define get_halt_key(k,width) ( ((k).x*(width)+(k).y) /*+ ((k).z << 25)*/ )

uint8 haltestelle_t::status_step = 0;
uint8 haltestelle_t::reconnect_counter = 0;


static vector_tpl<convoihandle_t>stale_convois;
static vector_tpl<linehandle_t>stale_lines;


void haltestelle_t::reset_routing()
{
	reconnect_counter = welt->get_schedule_counter()-1;
}


void haltestelle_t::step_all()
{
	// fork, platforms: numbers of stops whose tiles changed
	platforms_t::step();

	// tell all stale convois to reroute their goods
	if(  !stale_convois.empty()  ) {
		convoihandle_t cnv = stale_convois.pop_back();
		if(  cnv.is_bound()  ) {
			cnv->check_freight();
		}
	}
	// same for stale lines
	if(  !stale_lines.empty()  ) {
		linehandle_t line = stale_lines.pop_back();
		if(  line.is_bound()  ) {
			line->check_freight();
		}
	}

	static vector_tpl<halthandle_t>::iterator iter( alle_haltestellen.begin() );
	if (alle_haltestellen.empty()) {
		return;
	}
	// fork, walking links: a new distance of the automatic links means new connections
	static sint16 last_walk_link_distance = -1;
	if(  last_walk_link_distance != welt->get_settings().get_walk_link_distance()  ) {
		if(  last_walk_link_distance >= 0  ) {
			welt->set_schedule_counter();
		}
		last_walk_link_distance = welt->get_settings().get_walk_link_distance();
	}
	const uint8 schedule_counter = welt->get_schedule_counter();
	if (reconnect_counter != schedule_counter) {
		// always start with reconnection, re-routing will happen after complete reconnection
		status_step = RECONNECTING;
		reconnect_counter = schedule_counter;
		iter = alle_haltestellen.begin();
		// fork, walking links: the 0-groups before the connections that use them
		rebuild_walk_groups();
		// fork, extra services: the stops where they are planned, before any connections
		rebuild_extra_only();
	}

	sint16 units_remaining = 128;
	for (; iter != alle_haltestellen.end(); ++iter) {
		if (units_remaining <= 0) return;

		// iterate until the specified number of units were handled
		if(  !(*iter)->step(status_step, units_remaining)  ) {
			// too much rerouted => needs to continue at next round!
			return;
		}
	}

	if (status_step == RECONNECTING) {
		// reconnecting finished, compute connected components in one sweep
		rebuild_connected_components();
		// reroute in next call
		status_step = REROUTING;
	}
	else if (status_step == REROUTING) {
		status_step = 0;
	}
	iter = alle_haltestellen.begin();
}


void haltestelle_t::start_load_game()
{
	all_koords = new inthashtable_tpl<sint32,halthandle_t>;
}


void haltestelle_t::end_load_game()
{
	delete all_koords;
	all_koords = NULL;
}

/**
 * return an index to a halt; it is only used for old games
 * by default create a new halt if none found
 */
halthandle_t haltestelle_t::get_halt_koord_index(koord k)
{
	if(!welt->is_within_limits(k)) {
		return halthandle_t();
	}
	// check in hashtable
	halthandle_t h;
	const sint32 n = get_halt_key(koord3d(k,-128), welt->get_size().y);
	assert(all_koords);
	h = all_koords->get( n );

	if(  !h.is_bound()  ) {
		// No halts found => create one
		h = haltestelle_t::create(k, NULL );
		all_koords->set( n,  h );
	}
	return h;
}


/* we allow only for a single stop per grund
 * this will only return something if this stop belongs to same player or is public, or is a dock (when on water)
 */
halthandle_t haltestelle_t::get_halt(const koord3d pos, const player_t *player )
{
	const grund_t *gr = welt->lookup(pos);
	if(gr) {
		if(gr->get_halt().is_bound()  &&  player_t::check_owner(player,gr->get_halt()->get_owner())  ) {
			return gr->get_halt();
		}
		// no halt? => we do the water check
		if(gr->is_water()) {
			// may catch bus stops close to water ...
			const planquadrat_t *plan = welt->access(pos.get_2d());
			const uint8 cnt = plan->get_haltlist_count();
			// first check for own stop
			for(  uint8 i=0;  i<cnt;  i++  ) {
				halthandle_t halt = plan->get_haltlist()[i];
				if(  halt->get_owner()==player  &&  halt->get_station_type()&dock  ) {
					return halt;
				}
			}
			// then for public stop
			for(  uint8 i=0;  i<cnt;  i++  ) {
				halthandle_t halt = plan->get_haltlist()[i];
				if(  halt->get_owner()==welt->get_public_player()  &&  halt->get_station_type()&dock  ) {
					return halt;
				}
			}
			// so: nothing found
		}
	}
	return halthandle_t();
}


koord haltestelle_t::get_basis_pos() const
{
	return get_basis_pos3d().get_2d();
}


koord3d haltestelle_t::get_basis_pos3d() const
{
	if (tiles.empty()) {
		return koord3d::invalid;
	}
	//assert(tiles.front().grund->get_pos().get_2d() == init_pos);
	return tiles.front().grund->get_pos();
}


// returns tile closest to this coordinate
grund_t *haltestelle_t::get_ground_closest_to( const koord here ) const
{
	uint32 distance = 0x7FFFFFFFu;
	grund_t *closest = NULL;
	FOR(slist_tpl<tile_t>, const& i, tiles) {
		uint32 dist = shortest_distance( i.grund->get_pos().get_2d(), here );
		if(  dist < distance  ) {
			distance = dist;
			closest = i.grund;
			if(  distance == 0  ) {
				break;
			}
		}
	}

	return closest;
}



/**
 * return the closest square that belongs to this halt
 */
koord haltestelle_t::get_next_pos( koord start ) const
{
	if(  grund_t *gr=get_ground_closest_to(start)  ) {
		return gr->get_pos().get_2d();
	}
	return koord::invalid;
}



/* Calculate and set basis position of this station
 * It is the avarage of all tiles' coordinate weighed by level of the building */
void haltestelle_t::recalc_basis_pos()
{
	if(  welt->get_settings().get_station_name_on_first_tile()  ) {
		// fork: the name stays where it is (a new stop has it on its first tile; when that tile goes,
		// rem_grund gives it to the oldest one left)
		return;
	}

	sint64 cent_x, cent_y;
	cent_x = cent_y = 0;
	uint64 level_sum;
	level_sum = 0;
	FOR(slist_tpl<tile_t>, const& i, tiles) {
		if(  gebaeude_t* const gb = i.grund->find<gebaeude_t>()  ) {
			uint32 lv;
			lv = gb->get_tile()->get_desc()->get_level() + 1;
			cent_x += gb->get_pos().get_2d().x * lv;
			cent_y += gb->get_pos().get_2d().y * lv;
			level_sum += lv;
		}
	}
	koord cent;
	cent = koord((sint16)(cent_x/level_sum),(sint16)(cent_y/level_sum));

	if ( level_sum > 0 ) {
		// move the name to new center, if there is not yet a name on it
		move_name_to( get_ground_closest_to( cent ) );
	}
	return;
}


bool haltestelle_t::move_name_to( grund_t *gr )
{
	if(  tiles.empty()  ) {
		return false;
	}
	grund_t *old = tiles.front().grund;
	if(  gr == old  ) {
		return true;
	}
	slist_tpl<tile_t>::iterator i = std::find( tiles.begin(), tiles.end(), gr );
	if(  i == tiles.end()  ||  gr->get_text() != NULL  ||  old->get_text() == NULL  ) {
		// not ours, or a marker shows its own text there
		return false;
	}
	gr->set_text( old->get_text() );

	// all_names contains pointers to ground-texts
	// we need to adjust them
	all_names.remove( old->get_text() );
	all_names.set( gr->get_text(), self );

	old->set_text( NULL );
	// the tile with the name comes first (with its reservation, which stock dropped here)
	const tile_t moved = *i;
	tiles.erase( i );
	tiles.insert( moved );
	init_pos = gr->get_pos().get_2d();
	// the window title pointed to the old tile's text (stock left it dangling)
	if(  halt_info_t *const info_frame = dynamic_cast<halt_info_t *>( win_get_magic( magic_halt_info + self.get_id() ) )  ) {
		info_frame->set_name( get_name() );
	}
	return true;
}

/**
 * Station factory method. Returns handles instead of pointers.
 */
halthandle_t haltestelle_t::create(koord pos, player_t *player)
{
	haltestelle_t * p = new haltestelle_t(pos, player);
	return p->self;
}


/**
 * removes a ground tile from a station
 */
bool haltestelle_t::remove(player_t *player, koord3d pos)
{
	grund_t *bd = welt->lookup(pos);

	// wrong ground?
	if(bd==NULL) {
		dbg->error("haltestelle_t::remove()","illegal ground at %d,%d,%d", pos.x, pos.y, pos.z);
		return false;
	}

	halthandle_t halt = bd->get_halt();
	if(!halt.is_bound()) {
		dbg->error("haltestelle_t::remove()","no halt at %d,%d,%d", pos.x, pos.y, pos.z);
		return false;
	}

DBG_MESSAGE("haltestelle_t::remove()","removing segment from %d,%d,%d", pos.x, pos.y, pos.z);
	// otherwise there will be marked tiles left ...
	halt->mark_unmark_coverage(false);

	// only try to remove connected buildings, when still in list to avoid infinite loops
	if(  halt->rem_grund(bd)  ) {
		// remove station building?
		gebaeude_t* gb = bd->find<gebaeude_t>();
		if(gb) {
			DBG_MESSAGE("haltestelle_t::remove()",  "removing building" );
			hausbauer_t::remove( player, gb );
			bd = NULL; // no need to recalc image
			// removing the building could have destroyed this halt already
			if (!halt.is_bound()){
				return true;
			}
		}
	}

	if(!halt->existiert_in_welt()) {
DBG_DEBUG("haltestelle_t::remove()","remove last");
		// all deleted?
DBG_DEBUG("haltestelle_t::remove()","destroy");
		haltestelle_t::destroy( halt );
	}
	else {
		halt->recalc_basis_pos();
	}

	// if building was removed this is false!
	if(bd) {
		bd->calc_image();
		minimap_t::get_instance()->calc_map_pixel(pos.get_2d());
	}
	return true;
}



/**
 * Station factory method. Returns handles instead of pointers.
 */
halthandle_t haltestelle_t::create(loadsave_t *file)
{
	haltestelle_t *p = new haltestelle_t(file);
	return p->self;
}


/**
 * Station destruction method.
 */
void haltestelle_t::destroy(halthandle_t const halt)
{
	delete halt.get_rep();
}


/**
 * Station destruction method.
 * Da destroy() alle_haltestellen modifiziert kann kein Iterator benutzt
 * werden!
 */
void haltestelle_t::destroy_all()
{
	platforms_t::clear_pending();
	while (!alle_haltestellen.empty()) {
		halthandle_t halt = alle_haltestellen.back();
		destroy(halt);
	}
	delete all_koords;
	all_koords = NULL;
	status_step = 0;
}


haltestelle_t::haltestelle_t(loadsave_t* file)
{
	last_loading_step = welt->get_steps();

	cargo = (vector_tpl<ware_t> **)calloc( goods_manager_t::get_max_catg_index(), sizeof(vector_tpl<ware_t> *) );
	all_links = new link_t[ goods_manager_t::get_max_catg_index() ];

	status_color = SYSCOL_TEXT_UNUSED;
	last_status_color = color_idx_to_rgb(COL_PURPLE);
	last_bar_count = 0;

	reconnect_counter = welt->get_schedule_counter()-1;

	enables = NOT_ENABLED;
	reach_served = 0;
	MEMZERON( extra_only, 8 );
	walk_key_bound = 9; // WEIGHT_MIN
	platform_flags = 0;
	platform_stamp = 0;
	platform_cache = NULL;

	sortierung = freight_list_sorter_t::by_name;
	resort_freight_info = true;

	rdwr(file);

	markers[ self.get_id() ] = current_marker;

	alle_haltestellen.append(self);
}


haltestelle_t::haltestelle_t(koord k, player_t* player)
{
	self = halthandle_t(this);
	assert( !alle_haltestellen.is_contained(self) );
	alle_haltestellen.append(self);

	markers[ self.get_id() ] = current_marker;

	last_loading_step = welt->get_steps();

	this->init_pos = k;
	owner = player;

	enables = NOT_ENABLED;
	reach_served = 0;
	MEMZERON( extra_only, 8 );
	walk_key_bound = 9; // WEIGHT_MIN
	platform_flags = 0;
	platform_stamp = 0;
	platform_cache = NULL;
	// force total re-routing
	reconnect_counter = welt->get_schedule_counter()-1;
	last_catg_index = 255;

	cargo = (vector_tpl<ware_t> **)calloc( goods_manager_t::get_max_catg_index(), sizeof(vector_tpl<ware_t> *) );
	all_links = new link_t[ goods_manager_t::get_max_catg_index() ];

	status_color = SYSCOL_TEXT_UNUSED;
	last_status_color = color_idx_to_rgb(COL_PURPLE);
	last_bar_count = 0;

	sortierung = freight_list_sorter_t::by_name;
	init_financial_history();
}


haltestelle_t::~haltestelle_t()
{
	assert(self.is_bound());

	// first: remove halt from all lists
	int i=0;
	while(alle_haltestellen.is_contained(self)) {
		alle_haltestellen.remove(self);
		i++;
	}
	if (i != 1) {
		dbg->error("haltestelle_t::~haltestelle_t()", "handle %i found %i times in haltlist!", self.get_id(), i );
	}

	// free name
	set_name(NULL);

	// fork, walking links: the other stops forget this one
	if(  !hand_links.empty()  ) {
		FOR( vector_tpl<walk_link_t>, const& l, hand_links ) {
			if(  l.halt.is_bound()  ) {
				vector_tpl<walk_link_t> &other = l.halt->hand_links;
				for(  uint32 i=0;  i<other.get_count();  i++  ) {
					if(  other[i].halt == self  ) {
						other.remove_at( i );
						break;
					}
				}
			}
		}
		hand_links.clear();
		welt->set_schedule_counter();
	}

	// fork, platforms
	delete platform_cache;
	platform_cache = NULL;

	// remove from ground and planquadrat (tile) haltlists
	koord ul(32767,32767);
	koord lr(0,0);
	while(  !tiles.empty()  ) {
		grund_t *gr = tiles.remove_first().grund;
		koord pos = gr->get_pos().get_2d();
		gr->set_halt( halthandle_t() );
		// bounding box for adjustments
		ul.clip_max(pos);
		lr.clip_min(pos);
	}

	// remove from all haltlists
	const koord tiles_ul = ul, tiles_lr = lr;
	uint16 const cov = welt->get_settings().get_station_coverage();
	ul.x = max(0, ul.x - cov);
	ul.y = max(0, ul.y - cov);
	lr.x = min(welt->get_size().x, lr.x + 1 + cov);
	lr.y = min(welt->get_size().y, lr.y + 1 + cov);
	for(  int y=ul.y;  y<lr.y;  y++  ) {
		for(  int x=ul.x;  x<lr.x;  x++  ) {
			planquadrat_t *plan = welt->access(x,y);
			if(plan->get_haltlist_count()>0) {
				plan->remove_from_haltlist(self);
			}
		}
	}
	// fork: no far entry may keep this handle, and the houses it reached need another stop
	station_reach_t::halt_removed( self, tiles_ul, tiles_lr );

	destroy_win( magic_halt_info + self.get_id() );

	// finally detach handle
	// before it is needed for clearing up the planqudrat and tiles
	self.detach();

	for(unsigned i=0; i<goods_manager_t::get_max_catg_index(); i++) {
		if (cargo[i]) {
			FOR(vector_tpl<ware_t>, const &w, *cargo[i]) {
				fabrik_t::update_transit(&w, false);
			}
			delete cargo[i];
			cargo[i] = NULL;
		}
	}
	free( cargo );
	delete[] all_links;

	// routes may have changed without this station ...
	verbinde_fabriken();
}


void haltestelle_t::rotate90( const sint16 y_size )
{
	init_pos.rotate90( y_size );

	// fork, platforms: the numbers go with their tiles and travel directions
	FOR( vector_tpl<platform_label_t>, &l, platform_labels ) {
		if(  l.anchor != koord3d::invalid  ) {
			l.anchor.rotate90( y_size );
		}
		l.dir = ribi_t::rotate90( l.dir );
	}
	platforms_changed();

	// rotate cargo (good) destinations
	// iterate over all different categories
	for(unsigned i=0; i<goods_manager_t::get_max_catg_index(); i++) {
		if(cargo[i]) {
			vector_tpl<ware_t>& warray = *cargo[i];
			for (size_t j = warray.get_count(); j-- != 0;) {
				ware_t& ware = warray[j];
				if(ware.menge>0) {
					ware.rotate90(y_size);
				}
				else {
					// empty => remove
					warray.remove_at(j);
				}
			}
		}
	}

	// re-linking factories
	verbinde_fabriken();
}



const char* haltestelle_t::get_name() const
{
	const char *name = "Unknown";
	if (tiles.empty()) {
		name = "Unnamed";
	}
	else {
		grund_t* bd = welt->lookup(get_basis_pos3d());
		if(bd  &&  bd->get_flag(grund_t::has_text)) {
			name = bd->get_text();
		}
	}
	return name;
}



/**
 * Sets the name. Creates a copy of name.
 */
void haltestelle_t::set_name(const char *new_name)
{
	// fork, platforms: next stops and destinations show stop names
	platforms_t::names_changed();
	grund_t *gr = welt->lookup(get_basis_pos3d());
	if(gr) {
		if(gr->get_flag(grund_t::has_text)) {
			halthandle_t h = all_names.remove(gr->get_text());
			if(h!=self) {
				DBG_MESSAGE("haltestelle_t::set_name()","removing name %s already used!",gr->get_text());
			}
		}
		if(!gr->find<label_t>()) {
			gr->set_text( new_name );
			if(new_name  &&  all_names.set(gr->get_text(),self).is_bound() ) {
				DBG_MESSAGE("haltestelle_t::set_name()","name %s already used!",new_name);
			}
		}
		halt_info_t *const info_frame = dynamic_cast<halt_info_t *>( win_get_magic( magic_halt_info + self.get_id() ) );
		if(  info_frame  ) {
			info_frame->set_name( get_name() );
		}
	}
}


// returns the number of % in a printf string ....
static int count_printf_param( const char *str )
{
	int count = 0;
	while( *str!=0  ) {
		if(  *str=='%'  ) {
			str++;
			if(  *str!='%'  ) {
				count++;
			}
		}
		str ++;
	}
	return count;
}


// creates stops with unique! names
char* haltestelle_t::create_name(koord const k, char const* const typ)
{
	int const lang = welt->get_settings().get_name_language_id();
	stadt_t *stadt = welt->find_nearest_city(k);
	const char *stop = translator::translate(typ,lang);
	cbuffer_t buf;

	// this fails only, if there are no towns at all!
	if(stadt==NULL) {
		for(  uint32 i=1;  i<65536;  i++  ) {
			// get a default name
			buf.printf( translator::translate("land stop %i %s",lang), i, stop );
			if(  !all_names.get(buf).is_bound()  ) {
				return strdup(buf);
			}
			buf.clear();
		}
		return strdup("Unnamed");
	}

	// now we have a city; fork, villages: the name of the village of the nearest building (or hall)
	// written with its code ("Lhota [BN]"), which the map and windows leave out
	const char *city_name = stadt->get_village_name( stadt->village_at( k ) );
	sint16 li_gr = stadt->get_linksoben().x - 2;
	sint16 re_gr = stadt->get_rechtsunten().x + 2;
	sint16 ob_gr = stadt->get_linksoben().y - 2;
	sint16 un_gr = stadt->get_rechtsunten().y + 2;

	// strings for intown / outside of town
	const bool inside = (li_gr < k.x  &&  re_gr > k.x  &&  ob_gr < k.y  &&  un_gr > k.y);
	const bool suburb = !inside  &&  (li_gr - 6 < k.x  &&  re_gr + 6 > k.x  &&  ob_gr - 6 < k.y  &&  un_gr + 6 > k.y);

	if (!welt->get_settings().get_numbered_stations()) {
		static const koord next_building[24] = {
			koord( 0, -1), // north
			koord( 1,  0), // east
			koord( 0,  1), // south
			koord(-1,  0), // west
			koord( 1, -1), // northeast
			koord( 1,  1), // southeast
			koord(-1,  1), // southwest
			koord(-1, -1), // northwest
			koord( 0, -2), // double nswo
			koord( 2,  0),
			koord( 0,  2),
			koord(-2,  0),
			koord( 1, -2), // all the remaining 3s
			koord( 2, -1),
			koord( 2,  1),
			koord( 1,  2),
			koord(-1,  2),
			koord(-2,  1),
			koord(-2, -1),
			koord(-1, -2),
			koord( 2, -2), // and now all buildings with distance 4
			koord( 2,  2),
			koord(-2,  2),
			koord(-2, -2)
		};

		// standard names:
		// order: factory, attraction, direction, normal name
		// first we try a factory name

		// is there a translation for factory defined?
		const char *fab_base_text = "%s factory %s %s";
		const char *fab_base = translator::translate(fab_base_text,lang);
		if(  fab_base_text != fab_base  ) {
			slist_tpl<fabrik_t *>fabs;
			if (self.is_bound()) {
				// first factories (so with same distance, they have priority)
				int this_distance = 999;
				FOR(slist_tpl<fabrik_t*>, const f, get_fab_list()) {
					int distance = koord_distance(f->get_pos().get_2d(), k);
					if(  distance < this_distance  ) {
						fabs.insert(f);
						this_distance = distance;
					}
					else {
						fabs.append(f);
					}
				}
			}
			else {
				// since the distance are presorted, we can just append for a good choice ...
				for(  int test=0;  test<24;  test++  ) {
					fabrik_t *fab = fabrik_t::get_fab(k+next_building[test]);
					if(fab  &&  fabs.is_contained(fab)) {
						fabs.append(fab);
					}
				}
			}

			// are there fabs?
			FOR(slist_tpl<fabrik_t*>, const f, fabs) {
				// with factories
				buf.printf(fab_base, city_name, f->get_name(), stop);
				if(  !all_names.get(buf).is_bound()  ) {
					return strdup(buf);
				}
				buf.clear();
			}
		}

		// no fabs or all names used up already
		// is there a translation for buildings defined?
		const char *building_base_text = "%s building %s %s";
		const char *building_base = translator::translate(building_base_text,lang);
		if(  building_base_text != building_base  ) {
			// check for other special building (townhall, monument, tourist attraction)
			for (int i=0; i<24; i++) {
				grund_t *gr = welt->lookup_kartenboden( next_building[i] + k);
				if(gr==NULL  ||  gr->get_typ()!=grund_t::fundament) {
					// no building here
					continue;
				}
				// since closes coordinates are tested first, we do not need to not sort this
				const char *building_name = NULL;
				const gebaeude_t* gb = gr->find<gebaeude_t>();
				if(gb==NULL) {
					// field may have foundations but no building
					continue;
				}
				// now we have a building here
				if (gb->is_monument()) {
					building_name = translator::translate(gb->get_name(),lang);
				}
				else if (gb->is_townhall() ||
					gb->get_tile()->get_desc()->get_type() == building_desc_t::attraction_land || // land attraction
					gb->get_tile()->get_desc()->get_type() == building_desc_t::attraction_city) { // town attraction
					building_name = make_single_line_string(translator::translate(gb->get_tile()->get_desc()->get_name(),lang), 2);
				}
				else {
					// normal town house => not suitable for naming
					continue;
				}
				// now we have a name: try it
				buf.printf( building_base, city_name, building_name, stop );
				if(  !all_names.get(buf).is_bound()  ) {
					return strdup(buf);
				}
				buf.clear();
			}
		}

		// if there are street names, use them
		if(  inside  ||  suburb  ) {
			const vector_tpl<char*>& street_names( translator::get_street_name_list() );
			// make sure we do only ONE random call regardless of how many names are available (to avoid desyncs in network games)
			if(  const uint32 count = street_names.get_count()  ) {
				uint32 idx = simrand( count );
				static const uint32 some_primes[] = { 19, 31, 109, 199, 409, 571, 631, 829, 1489, 1999, 2341, 2971, 3529, 4621, 4789, 7039, 7669, 8779, 9721 };
				// find prime that does not divide count
				uint32 offset = 1;
				for(uint8 i=0; i<lengthof(some_primes); i++) {
					if (count % some_primes[i]!=0) {
						offset = some_primes[i];
						break;
					}
				}
				// as count % offset != 0 we are guaranteed to test all street names
				for(uint32 i=0; i<count; i++) {
					buf.clear();
					if (cbuffer_t::check_format_strings("%s %s", street_names[idx])) {
						buf.printf( street_names[idx], city_name, stop );
						if(  !all_names.get(buf).is_bound()  ) {
							return strdup(buf);
						}
					}
					idx = (idx+offset) % count;
				}
				buf.clear();
			}
			else {
				/* the one random call to avoid desyncs */
				simrand(5);
			}
		}

		// still all names taken => then try the normal naming scheme ...
		char numbername[10];
		if(inside) {
			strcpy( numbername, "0center" );
		} else if(suburb) {
			// close to the city we use a different scheme, with suburbs
			strcpy( numbername, "0suburb" );
		}
		else {
			strcpy( numbername, "0extern" );
		}

		const char *dirname = NULL;
		static const char *diagonal_name[4] = { "nordwest", "nordost", "suedost", "suedwest" };
		static const char *direction_name[4] = { "nord", "ost", "sued", "west" };

		uint8 const rot = welt->get_settings().get_rotation();
		if (k.y < ob_gr  ||  (inside  &&  k.y*3 < (un_gr+ob_gr+ob_gr))  ) {
			if (k.x < li_gr) {
				dirname = diagonal_name[(4 - rot) % 4];
			}
			else if (k.x > re_gr) {
				dirname = diagonal_name[(5 - rot) % 4];
			}
			else {
				dirname = direction_name[(4 - rot) % 4];
			}
		} else if (k.y > un_gr  ||  (inside  &&  k.y*3 > (un_gr+un_gr+ob_gr))  ) {
			if (k.x < li_gr) {
				dirname = diagonal_name[(3 - rot) % 4];
			}
			else if (k.x > re_gr) {
				dirname = diagonal_name[(6 - rot) % 4];
			}
			else {
				dirname = direction_name[(6 - rot) % 4];
			}
		} else {
			if (k.x <= stadt->get_pos().x) {
				dirname = direction_name[(3 - rot) % 4];
			}
			else {
				dirname = direction_name[(5 - rot) % 4];
			}
		}
		dirname = translator::translate(dirname,lang);

		// Try everything to get a unique name
		while(true) {
			// well now try them all from "0..." over "9..." to "A..." to "Z..."
			for(  int i=0;  i<10+26;  i++  ) {
				numbername[0] = i<10 ? '0'+i : 'A'+i-10;
				const char *base_name = translator::translate(numbername,lang);
				if(base_name==numbername) {
					// not translated ... try next
					continue;
				}
				// allow for names without direction
				uint8 count_s = count_printf_param( base_name );
				if(count_s==3) {
					if (cbuffer_t::check_format_strings("%s %s %s", base_name) ) {
						// ok, try this name, if free ...
						buf.printf( base_name, city_name, dirname, stop );
					}
				}
				else {
					if (cbuffer_t::check_format_strings("%s %s", base_name) ) {
						// ok, try this name, if free ...
						buf.printf( base_name, city_name, stop );
					}
				}
				if(  buf.len()>0  &&  !all_names.get(buf).is_bound()  ) {
					return strdup(buf);
				}
				buf.clear();
			}
			// here we did not find a suitable name ...
			// ok, no suitable city names, try the suburb ones ...
			if(  strcmp(numbername+1,"center")==0  ) {
				strcpy( numbername, "0suburb" );
			}
			// ok, no suitable suburb names, try the external ones (if not inside city) ...
			else if(  strcmp(numbername+1,"suburb")==0  &&  !inside  ) {
				strcpy( numbername, "0extern" );
			}
			else {
				// no suitable unique name found at all ...
				break;
			}
		}
	}

	/* so far we did not found a matching station name
	 * as a last resort, we will try numbered names
	 * (or the user requested this anyway)
	 */

	// strings for intown / outside of town
	const char *base_name = translator::translate( inside ? "%s city %d %s" : "%s land %d %s", lang);

	// finally: is there a stop with this name already?
	for(  uint32 i=1;  i<65536;  i++  ) {
		buf.printf( base_name, city_name, i, stop );
		if(  !all_names.get(buf).is_bound()  ) {
			return strdup(buf);
		}
		buf.clear();
	}

	// emergency measure: But before we should run out of handles anyway ...
	assert(0);
	return strdup("Unnamed");
}



// add convoi to loading
void haltestelle_t::request_loading( convoihandle_t cnv )
{
	if(  !loading_here.is_contained( cnv )  ) {
		loading_here.append( cnv );
	}
	if(  last_loading_step != welt->get_steps()  ) {
		last_loading_step = welt->get_steps();
		// now iterate over all convois
		for(  slist_tpl<convoihandle_t>::iterator i = loading_here.begin(), end = loading_here.end();  i != end;  ) {
			convoihandle_t const c = *i;
			if (c.is_bound() && c->get_state() == convoi_t::LOADING) {
				// now we load into convoi
				c->hat_gehalten(self);
			}
			if (c.is_bound() && c->get_state() == convoi_t::LOADING) {
				++i;
			}
			else {
				i = loading_here.erase( i );
			}
		}
	}
}



bool haltestelle_t::has_available_network(const player_t* player, uint8 catg_index) const
{
	if(!player_t::check_owner( player, owner )) {
		return false;
	}
	if(  catg_index != goods_manager_t::INDEX_NONE  &&  !is_enabled(catg_index)  ) {
		return false;
	}
	// Check if there is a player's line
	FOR(vector_tpl<linehandle_t>, const l, registered_lines) {
		if(  l->get_owner() == player  &&  l->count_convoys()>0  ) {
			if(  catg_index == goods_manager_t::INDEX_NONE  ) {
				return true;
			}
			else if(  l->get_goods_catg_index().is_contained(catg_index)) {
				return true;
			}
		}
	}
	// Check lineless convoys
	FOR( vector_tpl<convoihandle_t>, cnv, registered_convoys ) {
		if(  cnv->get_owner() == player  &&  cnv->get_state() != convoi_t::INITIAL  ) {
			if(  catg_index == goods_manager_t::INDEX_NONE  ) {
				return true;
			}
			else if(  cnv->get_goods_catg_index().is_contained(catg_index)  ) {
				return true;
			}
		}
	};
	return false;
}




bool haltestelle_t::step(uint8 what, sint16 &units_remaining)
{
	switch(what) {
		case RECONNECTING:
			units_remaining -= (rebuild_connections()/256)+2;
			break;
		case REROUTING:
			if(  !reroute_goods(units_remaining)  ) {
				return false;
			}
			recalc_status();
			break;
		default:
			break;
	}
	return true;
}



/**
 * Called every month
 */
void haltestelle_t::new_month()
{
	if(  welt->get_active_player()==owner  &&  status_color==color_idx_to_rgb(COL_RED)  ) {
		cbuffer_t buf;
		buf.printf( translator::translate("%s\nis crowded."), get_name() );
		welt->get_message()->add_message(buf, get_basis_pos(),message_t::full|message_t::expire_after_one_month_flag, PLAYER_FLAG|owner->get_player_nr(), IMG_EMPTY );
		enables &= (PAX|POST|WARE);
	}

	// roll financial history
	for (int j = 0; j<MAX_HALT_COST; j++) {
		for (int k = MAX_MONTHS-1; k>0; k--) {
			financial_history[k][j] = financial_history[k-1][j];
		}
		financial_history[0][j] = 0;
	}
	// number of waiting should be constant ...
	financial_history[0][HALT_WAITING] = financial_history[1][HALT_WAITING];
}



/**
 * Called after schedule calculation of all stations is finished
 * will distribute the goods to changed routes (if there are any)
 * returns true upon completion
 */
bool haltestelle_t::reroute_goods(sint16 &units_remaining)
{
	if(  last_catg_index==255  ) {
		last_catg_index = 0;
	}

	for(  ; last_catg_index<goods_manager_t::get_max_catg_index(); last_catg_index++) {

		if(  units_remaining<=0  ) {
			return false;
		}

		if(cargo[last_catg_index]) {

			// first: clean out the array
			vector_tpl<ware_t> * warray = cargo[last_catg_index];
			vector_tpl<ware_t> * new_warray = new vector_tpl<ware_t>(warray->get_count());

			for (size_t j = warray->get_count(); j-- != 0;) {
				ware_t & ware = (*warray)[j];

				if(ware.menge==0) {
					continue;
				}

				// since also the factory halt list is added to the ground, we can use just this ...
				// (fork, walking links: or a stop of our 0-group)
				if(  reaches_target( ware )  ) {
					// we are already there!
					if(  ware.to_factory  ) {
						liefere_an_fabrik(ware);
					}
					continue;
				}

				// add to new array
				new_warray->append( ware );
			}

			// delete, if nothing connects here
			if(  new_warray->empty()  ) {
				if(  all_links[last_catg_index].connections.empty()  ) {
					// no connections from here => delete
					delete new_warray;
					new_warray = NULL;
				}
			}

			// replace the array
			delete cargo[last_catg_index];
			cargo[last_catg_index] = new_warray;

			// if something left
			// re-route goods to adapt to changes in world layout,
			// remove all goods whose destination was removed from the map
			if (cargo[last_catg_index] && !cargo[last_catg_index]->empty()) {

				vector_tpl<ware_t> &warray = *cargo[last_catg_index];
				uint32 last_goods_index = 0;
				units_remaining -= warray.get_count();
				while(  last_goods_index<warray.get_count()  ) {
					const halthandle_t board = search_route_resumable(warray[last_goods_index]);
					ware_t &w = warray[last_goods_index];
					if(  w.get_ziel()==halthandle_t()  ) {
						// remove invalid destinations
						fabrik_t::update_transit( &w, false);
						warray.remove_at(last_goods_index);
					}
					else if(  !w.get_zwischenziel().is_bound()  &&  w.get_ziel()!=self  ) {
						// fork, walking links: they walk to their destination
						if(  w.to_factory  ) {
							liefere_an_fabrik( w );
						}
						warray.remove_at(last_goods_index);
					}
					else if(  board != self  &&  w.get_zwischenziel().is_bound()  ) {
						// fork, walking links: they walk to the stop where their next ride boards
						board->take_walker( w );
						warray.remove_at(last_goods_index);
					}
					else {
						++last_goods_index;
					}
				}
			}
		}
	}
	// likely the display must be updated after this
	resort_freight_info = true;
	last_catg_index = 255; // all categories are rerouted
	return true; // all updated ...
}



/*
 * connects a factory to a halt
 */
bool haltestelle_t::connect_factory(fabrik_t *fab)
{
	if(!fab_list.is_contained(fab)) {
		// water factories can only connect to docks
		if(  fab->get_desc()->get_placement() != factory_desc_t::Water  ||  (station_type & dock) > 0  ) {
			// do no link to oil rigs via stations ...
			fab_list.insert(fab);
			return true;
		}
	}
	return false;
}


void haltestelle_t::verbinde_fabriken()
{
	// unlink all
	FOR(slist_tpl<fabrik_t*>, const f, fab_list) {
		f->unlink_halt(self);
	}
	fab_list.clear();

	// then reconnect
	FOR(slist_tpl<tile_t>, const& i, tiles) {
		koord const p = i.grund->get_pos().get_2d();

		uint16 const cov = welt->get_settings().get_station_coverage();
		FOR(vector_tpl<fabrik_t*>, const fab, fabrik_t::sind_da_welche(p - koord(cov, cov), p + koord(cov, cov))) {
			if (connect_factory(fab)) {
				// also connect the factory to this halt
				fab->link_halt(self);
			}
		}
	}
}


/*
 * removes factory to a halt
 */
void haltestelle_t::remove_fabriken(fabrik_t *fab)
{
	fab_list.remove(fab);
}


/**
 * Rebuilds the list of connections to directly reachable halts
 * Returns the number of stops considered
 */
#define WEIGHT_WAIT (8)
#define WEIGHT_HALT (1)
// the minimum weight of a connection from a transfer halt
#define WEIGHT_MIN (WEIGHT_WAIT+WEIGHT_HALT)
sint32 haltestelle_t::rebuild_connections()
{
	// fork, platforms: the lines here may have changed
	platforms_changed();

	// halts which either immediately precede or succeed self halt in serving schedules
	static vector_tpl<halthandle_t> consecutive_halts[256];
	// halts which either immediately precede or succeed self halt in currently processed schedule
	static vector_tpl<halthandle_t> consecutive_halts_schedule[256];
	// remember max number of consecutive halts for one schedule
	uint8 max_consecutive_halts_schedule[256];
	MEMZERON(max_consecutive_halts_schedule, goods_manager_t::get_max_catg_index());
	// previous halt supporting the ware categories of the serving line
	static halthandle_t previous_halt[256];
	// fork, stop types: a schedule has a terminal or all-off entry here, so cargo changes here
	// even when only one line serves the halt (the walk is blocked there, see below)
	bool changes_here[256];
	MEMZERON(changes_here, goods_manager_t::get_max_catg_index());

	// first, remove all old entries
	for(  uint8 i=0;  i<goods_manager_t::get_max_catg_index();  i++  ){
		all_links[i].clear();
		consecutive_halts[i].clear();
	}
	resort_freight_info = true; // might result in error in routing

	last_catg_index = 255; // must reroute everything
	sint32 connections_searched = 0;

// DBG_MESSAGE("haltestelle_t::rebuild_destinations()", "Adding new table entries");

	const player_t *owner;
	schedule_t *schedule;
	const minivec_tpl<uint8> *goods_catg_index;
	// fork, station far reach: what lines and lineless convoys carry here
	uint8 served = 0;

	minivec_tpl<uint8> supported_catg_index(32);

	/*
	 * In the first loops:
	 * lines==true => search for lines
	 * After this:
	 * lines==false => search for single convoys without lines
	 */
	bool lines = true;
	uint32 current_index = 0;
	while(  lines  ||  current_index < registered_convoys.get_count()  ) {

		// Now, collect the "schedule", "owner" and "add_catg_index" from line resp. convoy.
		if(  lines  ) {
			if(  current_index >= registered_lines.get_count()  ) {
				// We have looped over all lines.
				lines = false;
				current_index = 0; // start over for registered lineless convoys
				continue;
			}

			const linehandle_t line = registered_lines[current_index];
			++current_index;

			owner = line->get_owner();
			schedule = line->get_schedule();
			goods_catg_index = &line->get_goods_catg_index();
		}
		else {
			const convoihandle_t cnv = registered_convoys[current_index];
			++current_index;

			owner = cnv->get_owner();
			schedule = cnv->get_schedule();
			goods_catg_index = &cnv->get_goods_catg_index();
		}

		// fork, extra services: planned in full where only extra services call (is_extra_only), elsewhere only
		// the rides to such stops; nowhere else (waiting passengers choose it when it stops, fetch_extra)
		// extra_mode per category: 0 planned as an ordinary schedule, 1 only the edges to such stops, 2 not at all
		static uint8 extra_mode[256];
		if(  schedule->is_extra()  ) {
			bool any = false;
			FOR(minivec_tpl<uint8>, const catg_index, *goods_catg_index) {
				extra_mode[catg_index] = is_extra_only( catg_index ) ? 0 : 2;
				for(  uint8 j=0;  j<schedule->get_count()  &&  extra_mode[catg_index]==2;  ++j  ) {
					const halthandle_t h = get_halt( schedule->entries[j].pos, owner );
					if(  h.is_bound()  &&  h != self  &&  h->is_extra_only( catg_index )  ) {
						extra_mode[catg_index] = 1;
					}
				}
				any |= extra_mode[catg_index] != 2;
			}
			if(  !any  ) {
				continue;
			}
		}
		else {
			FOR(minivec_tpl<uint8>, const catg_index, *goods_catg_index) {
				extra_mode[catg_index] = 0;
			}
		}
		// find the index from which to start processing
		uint8 start_index = 0;
		while(  start_index < schedule->get_count()  &&  get_halt( schedule->entries[start_index].pos, owner ) != self  ) {
			++start_index;
		}
		++start_index; // the next index after self halt; it's okay to be out-of-range

		// determine goods category indices supported by this halt
		supported_catg_index.clear();
		FOR(minivec_tpl<uint8>, const catg_index, *goods_catg_index) {
			if(  is_enabled(catg_index)  &&  extra_mode[catg_index] != 2  ) {
				supported_catg_index.append(catg_index);
				previous_halt[catg_index] = self;
				consecutive_halts_schedule[catg_index].clear();
				if(  extra_mode[catg_index] == 1  ) {
					// fork, extra services: those who rode it from a stop of only extra services change here
					changes_here[catg_index] = true;
				}
			}
		}

		if(  supported_catg_index.empty()  ) {
			// this halt does not support the goods categories handled by the line/lineless convoy
			continue;
		}
		FOR(minivec_tpl<uint8>, const catg_index, supported_catg_index) {
			if(  extra_mode[catg_index] == 0  ) {
				served |= planquadrat_t::get_far_class( catg_index );
			}
		}

		INT_CHECK("simhalt.cc 612");

		// now we add the schedule to the connection array
		uint16 aggregate_weight = WEIGHT_WAIT;
		// fork, stop types: the last entry of self we passed decides whether cargo may leave with this
		// schedule; a terminal or all-off entry on the way blocks the walk until the next entry of self
		// (fork, through trains: nor across a change point or a stop the train passes; a stop passed
		// right after self cuts everything from self)
		const schedule_entry_t &home_entry = schedule->entries[ (start_index-1) % schedule->get_count() ];
		bool blocked = !home_entry.plans_departure()  ||  home_entry.has_passes();
		for(  uint8 j=0;  j<schedule->get_count();  ++j  ) {

			const schedule_entry_t &entry = schedule->entries[(start_index+j)%schedule->get_count()];
			halthandle_t current_halt = get_halt(entry.pos, owner );
			if(  !current_halt.is_bound()  ) {
				// ignore way points (fork: a stop passed after one cuts the walk there)
				if(  entry.has_passes()  ) {
					blocked = true;
				}
				continue;
			}
			if(  current_halt == self  ) {
				// check for consecutive halts which precede self halt
				FOR(minivec_tpl<uint8>, const catg_index, supported_catg_index) {
					if(  previous_halt[catg_index]!=self  &&  extra_mode[catg_index] == 0  ) {
						consecutive_halts[catg_index].append_unique(previous_halt[catg_index]);
						consecutive_halts_schedule[catg_index].append_unique(previous_halt[catg_index]);
						previous_halt[catg_index] = self;
					}
				}
				if(  !entry.rides_through()  ||  entry.cuts_planning()  ) {
					FOR(minivec_tpl<uint8>, const catg_index, supported_catg_index) {
						changes_here[catg_index] = true;
					}
				}
				// reset aggregate weight
				aggregate_weight = WEIGHT_WAIT;
				blocked = !entry.plans_departure()  ||  entry.has_passes();
				continue;
			}

			aggregate_weight += WEIGHT_HALT;
			const bool add_edge = !blocked  &&  entry.plans_arrival();

			FOR(minivec_tpl<uint8>, const catg_index, supported_catg_index) {
				if(  extra_mode[catg_index] == 1  ) {
					// fork, extra services: only the rides to a stop of only extra services
					if(  !add_edge  ||  !current_halt->is_extra_only( catg_index )  ) {
						continue;
					}
				}
				else {
					if(  !current_halt->is_enabled(catg_index)  ) {
						continue;
					}
					// check for consecutive halts which succeed self halt
					if(  previous_halt[catg_index] == self  ) {
						consecutive_halts[catg_index].append_unique(current_halt);
						consecutive_halts_schedule[catg_index].append_unique(current_halt);
					}
					previous_halt[catg_index] = current_halt;

					if(  !add_edge  ) {
						continue;
					}
				}
				// either add a new connection or update the weight of an existing connection where necessary
				connection_t *const existing_connection = all_links[catg_index].connections.insert_unique_ordered( connection_t( current_halt, aggregate_weight ), connection_t::compare );
				if(  existing_connection  &&  aggregate_weight<existing_connection->weight  ) {
					existing_connection->weight = aggregate_weight;
				}
			}
			if(  !entry.rides_through()  ||  entry.cuts_planning()  ) {
				// nothing aboard continues past this entry (fork: or the planner does not see it)
				blocked = true;
			}
		}

		FOR(minivec_tpl<uint8>, const catg_index, supported_catg_index) {
			if(  consecutive_halts_schedule[catg_index].get_count() > max_consecutive_halts_schedule[catg_index]  ) {
				max_consecutive_halts_schedule[catg_index] = consecutive_halts_schedule[catg_index].get_count();
			}
		}
		connections_searched += schedule->get_count();
	}
	// fork, walking links: the costed walks in use, by hand and automatic
	walks.clear();
	FOR( vector_tpl<walk_link_t>, const& l, hand_links ) {
		if(  l.halt.is_bound()  &&  l.cost > 0  &&  l.cost <= WALK_COST_MAX  ) {
			walks.append( l );
		}
	}
	add_automatic_walks();
	for(  uint8 i=0;  i<goods_manager_t::get_max_catg_index();  i++  ){
		if(  !is_enabled( i )  ) {
			continue;
		}
		bool walking = false;
		FOR( vector_tpl<halthandle_t>, const m, walk_group ) {
			walking |= m.is_bound()  &&  m->is_enabled( i );
		}
		FOR( vector_tpl<walk_link_t>, const& w, walks ) {
			walking |= walk_carries( w, i )  &&  w.halt->is_enabled( i );
		}
		if(  walking  ) {
			// a stop one can walk from is a place to change at
			all_links[i].is_transfer = true;
		}
	}
	for(  uint8 i=0;  i<goods_manager_t::get_max_catg_index();  i++  ){
		if(  !consecutive_halts[i].empty()  ) {
			if(  consecutive_halts[i].get_count() == max_consecutive_halts_schedule[i]  &&  !changes_here[i]  ) {
				// one schedule reaches all consecutive halts -> this is not transfer halt
				// (fork: unless cargo cannot ride through here; the route search goes on only from transfer halts)
			}
			else {
				all_links[i].is_transfer = true;
			}
		}
	}
	if(  served != reach_served  ) {
		// fork: houses beyond the Reach count only stops with a line
		reach_served = served;
		station_reach_t::update_halt( self );
	}
	return connections_searched;
}


void haltestelle_t::rebuild_linked_connections()
{
	vector_tpl<halthandle_t> all; // all halts connected to this halt
	for(  uint8 i=0;  i<goods_manager_t::get_max_catg_index();  i++  ){
		vector_tpl<connection_t>& connections = all_links[i].connections;

		FOR(vector_tpl<connection_t>, &c, connections) {
			all.append_unique( c.halt );
		}
	}
	FOR(vector_tpl<halthandle_t>, h, all) {
		h->rebuild_connections();
	}
}


void haltestelle_t::fill_connected_component(uint8 catg_idx, uint16 comp)
{
	if (all_links[catg_idx].catg_connected_component != UNDECIDED_CONNECTED_COMPONENT) {
		// already connected
		return;
	}
	all_links[catg_idx].catg_connected_component = comp;

	FOR(vector_tpl<connection_t>, &c, all_links[catg_idx].connections) {
		c.halt->fill_connected_component(catg_idx, comp);
		// cache the is_transfer value
		c.is_transfer = c.halt->is_transfer(catg_idx);
	}
	// fork, walking links: stops one walks between are in one component
	FOR( vector_tpl<halthandle_t>, const m, walk_group ) {
		if(  m.is_bound()  &&  m->is_enabled( catg_idx )  ) {
			m->fill_connected_component( catg_idx, comp );
		}
	}
	FOR( vector_tpl<walk_link_t>, const& w, walks ) {
		if(  w.halt.is_bound()  &&  walk_carries( w, catg_idx )  &&  w.halt->is_enabled( catg_idx )  ) {
			w.halt->fill_connected_component( catg_idx, comp );
		}
	}
}


void haltestelle_t::rebuild_connected_components()
{
	// fork, walking links: the queue key bound of search_route, min(WEIGHT_MIN, cheapest costed walk of the 0-group)
	FOR(vector_tpl<halthandle_t>, halt, alle_haltestellen) {
		uint8 bound = WEIGHT_MIN;
		FOR( vector_tpl<walk_link_t>, const& w, halt->walks ) {
			bound = min( bound, w.cost );
		}
		FOR( vector_tpl<halthandle_t>, const m, halt->walk_group ) {
			if(  m.is_bound()  ) {
				FOR( vector_tpl<walk_link_t>, const& w, m->walks ) {
					bound = min( bound, w.cost );
				}
			}
		}
		halt->walk_key_bound = bound;
	}
	for(uint8 catg_idx = 0; catg_idx<goods_manager_t::get_max_catg_index(); catg_idx++) {
		FOR(vector_tpl<halthandle_t>, halt, alle_haltestellen) {
			if (halt->all_links[catg_idx].catg_connected_component == UNDECIDED_CONNECTED_COMPONENT) {
				// start recursion
				halt->fill_connected_component(catg_idx, halt.get_id());
			}
		}
	}
}


sint8 haltestelle_t::is_connected(halthandle_t halt, uint8 catg_index) const
{
	if (!halt.is_bound()) {
		return 0; // not connected
	}
	const link_t& linka =       all_links[catg_index];
	const link_t& linkb = halt->all_links[catg_index];
	if (linka.connections.empty()  ||  linkb.connections.empty()) {
		return 0; // empty connections -> not connected
	}
	if (linka.catg_connected_component == UNDECIDED_CONNECTED_COMPONENT  ||  linkb.catg_connected_component == UNDECIDED_CONNECTED_COMPONENT) {
		return -1; // undecided - try later
	}
	// now check whether both halts are in the same component
	return linka.catg_connected_component == linkb.catg_connected_component ? 1 : 0;
}


bool haltestelle_t::can_leave_for(const ware_t &ware) const
{
	const halthandle_t via = ware.get_zwischenziel();
	if(  !via.is_bound()  ||  ware.get_ziel()==self  ) {
		return true;
	}
	// sorted by halt id (connection_t::compare)
	const vector_tpl<connection_t> &conns = all_links[ware.get_desc()->get_catg_index()].connections;
	uint32 lo = 0, hi = conns.get_count();
	while(  lo<hi  ) {
		const uint32 mid = (lo+hi)/2;
		if(  conns[mid].halt.get_id() < via.get_id()  ) {
			lo = mid+1;
		}
		else {
			hi = mid;
		}
	}
	return lo<conns.get_count()  &&  conns[lo].halt==via;
}


// ---- fork, walking links ----

const haltestelle_t::walk_link_t *haltestelle_t::get_hand_link( halthandle_t other ) const
{
	FOR( vector_tpl<walk_link_t>, const& l, hand_links ) {
		if(  l.halt == other  ) {
			return &l;
		}
	}
	return NULL;
}


bool haltestelle_t::set_hand_link( halthandle_t a, halthandle_t b, uint8 cost, bool remove )
{
	if(  !a.is_bound()  ||  !b.is_bound()  ||  a == b  ||  (cost > WALK_COST_MAX  &&  cost != WALK_BLOCKED)  ) {
		return false;
	}
	for(  int side=0;  side<2;  side++  ) {
		haltestelle_t *h = side == 0 ? a.get_rep() : b.get_rep();
		const halthandle_t other = side == 0 ? b : a;
		bool found = false;
		for(  uint32 i=0;  i<h->hand_links.get_count();  i++  ) {
			if(  h->hand_links[i].halt == other  ) {
				if(  remove  ) {
					h->hand_links.remove_at( i );
				}
				else {
					h->hand_links[i].cost = cost;
				}
				found = true;
				break;
			}
		}
		if(  !found  &&  !remove  ) {
			h->hand_links.append( walk_link_t( other, cost, true ) );
		}
	}
	rebuild_walk_groups();
	// every stop routes again with the new links (as after a change of a schedule)
	welt->set_schedule_counter();
	return true;
}


bool haltestelle_t::reaches_target( const ware_t &ware ) const
{
	const planquadrat_t *const plan = welt->access( ware.get_zielpos() );
	const uint8 catg = ware.get_desc()->get_catg_index();
	if(  plan->is_connected( self, catg )  ) {
		return true;
	}
	FOR( vector_tpl<halthandle_t>, const m, walk_group ) {
		if(  m.is_bound()  &&  m->is_enabled( catg )  &&  plan->is_connected( m, catg )  ) {
			return true;
		}
	}
	return false;
}


void haltestelle_t::take_walker( ware_t ware )
{
	if(  !vereinige_waren( ware )  ) {
		add_ware_to_halt( ware );
	}
}


void haltestelle_t::reconnect_all_now()
{
	rebuild_walk_groups();
	rebuild_extra_only();
	FOR( vector_tpl<halthandle_t>, const h, alle_haltestellen ) {
		h->rebuild_connections();
	}
	rebuild_connected_components();
	reconnect_counter = welt->get_schedule_counter();
	status_step = REROUTING;
}


void haltestelle_t::rebuild_walk_groups()
{
	static uint8 visited[65536];
	MEMZERON( visited, 65536 );
	static vector_tpl<halthandle_t> comp(8);
	FOR( vector_tpl<halthandle_t>, const h, alle_haltestellen ) {
		h->walk_group.clear();
	}
	FOR( vector_tpl<halthandle_t>, const h, alle_haltestellen ) {
		if(  visited[ h.get_id() ]  ) {
			continue;
		}
		bool zero = false;
		FOR( vector_tpl<walk_link_t>, const& l, h->hand_links ) {
			zero |= l.cost == 0  &&  l.halt.is_bound();
		}
		if(  !zero  ) {
			continue;
		}
		// all stops joined by 0 links to this one
		comp.clear();
		comp.append( h );
		visited[ h.get_id() ] = 1;
		for(  uint32 i=0;  i<comp.get_count();  i++  ) {
			FOR( vector_tpl<walk_link_t>, const& l, comp[i]->hand_links ) {
				if(  l.cost == 0  &&  l.halt.is_bound()  &&  !visited[ l.halt.get_id() ]  ) {
					visited[ l.halt.get_id() ] = 1;
					comp.append( l.halt );
				}
			}
		}
		FOR( vector_tpl<halthandle_t>, const m, comp ) {
			FOR( vector_tpl<halthandle_t>, const o, comp ) {
				if(  o != m  ) {
					m->walk_group.append( o );
				}
			}
		}
	}
}


// fork, walking links: the kind of a stop tile for split_off (0: no way, goes with any)
static uint8 split_kind( const grund_t *gr )
{
	if(  gr->is_water()  ) {
		return 1;
	}
	waytype_t wt = invalid_wt;
	if(  const weg_t *w = gr->get_weg_nr(0)  ) {
		wt = w->get_waytype();
	}
	else if(  const gebaeude_t *gb = gr->find<gebaeude_t>()  ) {
		// a station building or extension (parking) without a way: its own waytype
		const building_desc_t *desc = gb->get_tile()->get_desc();
		if(  desc->get_type() == building_desc_t::dock  ||  desc->get_type() == building_desc_t::flat_dock  ) {
			return 1;
		}
		if(  desc->get_type() == building_desc_t::generic_stop  ||  desc->get_type() == building_desc_t::generic_extension  ) {
			wt = (waytype_t)desc->get_extra();
		}
	}
	switch(  wt  ) {
		case invalid_wt:    return 0;
		case road_wt:       return 2;
		case water_wt:      return 1;
		case air_wt:        return 4;
		default:            return 3; // rail, tram, monorail, maglev, narrow gauge
	}
}


// a comma outside brackets: "Pečky, žel.st." has one, "Pečky [S11, R41] <011,012>" has not
static bool has_plain_comma( const char *s )
{
	int depth = 0;
	for(  ;  *s;  s++  ) {
		if(  *s == '['  ||  *s == '('  ||  *s == '<'  ||  *s == '{'  ) {
			depth++;
		}
		else if(  (*s == ']'  ||  *s == ')'  ||  *s == '>'  ||  *s == '}')  &&  depth > 0  ) {
			depth--;
		}
		else if(  *s == ','  &&  depth == 0  ) {
			return true;
		}
	}
	return false;
}


halthandle_t haltestelle_t::split_off( halthandle_t from, halthandle_t into, grund_t *clicked, const char *&error )
{
	error = NULL;
	if(  !from.is_bound()  ||  clicked == NULL  ||  clicked->get_halt() != from  ) {
		error = "This is no tile of the stop.";
		return halthandle_t();
	}
	// the clicked tile and the tiles touching it of its kind
	const uint8 kind = split_kind( clicked );
	vector_tpl<grund_t *> move;
	move.append( clicked );
	for(  uint32 i=0;  i<move.get_count();  i++  ) {
		const koord p = move[i]->get_pos().get_2d();
		FOR( slist_tpl<tile_t>, const& t, from->get_tiles() ) {
			grund_t *gr = t.grund;
			const koord q = gr->get_pos().get_2d();
			if(  !move.is_contained( gr )  &&  abs(p.x - q.x) <= 1  &&  abs(p.y - q.y) <= 1  ) {
				const uint8 k = split_kind( gr );
				if(  k == kind  ||  k == 0  ||  kind == 0  ) {
					move.append( gr );
				}
			}
		}
	}
	if(  move.get_count() >= from->get_tiles().get_count()  ) {
		error = "These are all the tiles of the stop.";
		return halthandle_t();
	}

	// the lines and lineless convoys of the stop, for the part that leaves
	vector_tpl<linehandle_t> lines = from->registered_lines;
	vector_tpl<convoihandle_t> convoys = from->registered_convoys;

	// the name goes on the first tile: one without a marker (a marker's text would be the name)
	for(  uint32 i=1;  i<move.get_count();  i++  ) {
		if(  move[0]->find<label_t>()  &&  !move[i]->find<label_t>()  ) {
			grund_t *t = move[0];
			move[0] = move[i];
			move[i] = t;
		}
	}
	const bool fresh = !into.is_bound();
	if(  fresh  ) {
		into = haltestelle_t::create( move[0]->get_pos().get_2d(), from->get_owner() );
	}
	FOR( vector_tpl<grund_t *>, gr, move ) {
		from->rem_grund( gr );
		into->add_grund( gr );
	}
	into->recalc_station_type();
	from->recalc_station_type();

	FOR( vector_tpl<linehandle_t>, const line, lines ) {
		FOR( minivec_tpl<schedule_entry_t>, const& e, line->get_schedule()->entries ) {
			if(  get_halt( e.pos, line->get_owner() ) == into  ) {
				into->add_line( line );
				break;
			}
		}
	}
	FOR( vector_tpl<convoihandle_t>, const cnv, convoys ) {
		FOR( minivec_tpl<schedule_entry_t>, const& e, cnv->get_schedule()->entries ) {
			if(  get_halt( e.pos, cnv->get_owner() ) == into  ) {
				into->add_convoy( cnv );
				break;
			}
		}
	}

	if(  fresh  ) {
		// the matching part of an "A / B" name: trains take the part with track numbers or without a comma, other
		// stops the first "Town, Stop" part; the rest stays the old stop's name
		char buf[512];
		tstrncpy( buf, from->get_name(), lengthof(buf) );
		const char *parts[16];
		uint32 count = 0;
		char *p = buf;
		parts[count++] = p;
		while(  count < lengthof(parts)  &&  (p = strstr( p, " / " )) != NULL  ) {
			*p = 0;
			p += 3;
			parts[count++] = p;
		}
		if(  count >= 2  ) {
			sint32 pick = -1;
			for(  uint32 i=0;  i<count  &&  pick < 0;  i++  ) {
				const bool tracks = strchr( parts[i], '<' ) != NULL;
				const bool comma = has_plain_comma( parts[i] );
				if(  kind == 3  ?  (tracks  ||  !comma)  :  comma  ) {
					pick = i;
				}
			}
			if(  pick < 0  ) {
				pick = count - 1;
			}
			cbuffer_t rest;
			for(  uint32 i=0;  i<count;  i++  ) {
				if(  (sint32)i != pick  ) {
					if(  rest.len() > 0  ) {
						rest.append( " / " );
					}
					rest.append( parts[i] );
				}
			}
			from->set_name( rest.get_str() );
			into->set_name( parts[pick] );
		}
		else {
			char *const n = into->create_name( move[0]->get_pos().get_2d(), "H" );
			into->set_name( n );
			free( n );
		}
		set_hand_link( from, into, 0, false );
	}
	welt->set_schedule_counter();
	return into;
}


uint32 haltestelle_t::get_tile_distance( halthandle_t a, halthandle_t b )
{
	uint32 best = 0xFFFFFFFFu;
	if(  !a.is_bound()  ||  !b.is_bound()  ) {
		return best;
	}
	FOR( slist_tpl<tile_t>, const& i, a->get_tiles() ) {
		const koord p = i.grund->get_pos().get_2d();
		FOR( slist_tpl<tile_t>, const& j, b->get_tiles() ) {
			const koord q = j.grund->get_pos().get_2d();
			const uint32 d = (uint32)max( abs(p.x - q.x), abs(p.y - q.y) );
			if(  d < best  ) {
				best = d;
			}
		}
	}
	return best;
}


// a serves a line or lineless convoy that b does not
static bool serves_other_schedules( const vector_tpl<linehandle_t> &la, const vector_tpl<convoihandle_t> &ca, const vector_tpl<linehandle_t> &lb, const vector_tpl<convoihandle_t> &cb )
{
	FOR( vector_tpl<linehandle_t>, const l, la ) {
		if(  !lb.is_contained( l )  ) {
			return true;
		}
	}
	FOR( vector_tpl<convoihandle_t>, const c, ca ) {
		if(  !cb.is_contained( c )  ) {
			return true;
		}
	}
	return false;
}


void haltestelle_t::get_automatic_walk_candidates( vector_tpl<halthandle_t> &out ) const
{
	out.clear();
	const sint32 r = welt->get_settings().get_walk_link_distance();
	if(  r <= 0  ||  !get_pax_enabled()  ||  (registered_lines.empty()  &&  registered_convoys.empty())  ) {
		return;
	}
	const player_t *const pub = welt->get_public_player();
	static vector_tpl<halthandle_t> seen(32);
	seen.clear();
	FOR( slist_tpl<tile_t>, const& t, tiles ) {
		const koord p = t.grund->get_pos().get_2d();
		for(  sint32 dy=-r;  dy<=r;  dy++  ) {
			for(  sint32 dx=-r;  dx<=r;  dx++  ) {
				const koord k( p.x + dx, p.y + dy );
				if(  !welt->is_within_limits( k )  ) {
					continue;
				}
				const planquadrat_t *const plan = welt->access( k );
				for(  uint32 b=0;  b<plan->get_boden_count();  b++  ) {
					const grund_t *const gr = plan->get_boden_bei( b );
					if(  !gr->is_halt()  ) {
						continue;
					}
					const halthandle_t h = gr->get_halt();
					if(  !h.is_bound()  ||  h == self  ||  seen.is_contained( h )  ) {
						continue;
					}
					seen.append( h );
					if(  !h->get_pax_enabled()  ||  (h->registered_lines.empty()  &&  h->registered_convoys.empty())  ) {
						continue;
					}
					if(  h->get_owner() != owner  &&  h->get_owner() != pub  &&  owner != pub  ) {
						continue;
					}
					if(  get_hand_link( h )  ) {
						// a link by hand wins (also "No walk")
						continue;
					}
					out.append( h );
				}
			}
		}
	}
}


void haltestelle_t::add_automatic_walks()
{
	static vector_tpl<halthandle_t> candidates(32);
	get_automatic_walk_candidates( candidates );
	FOR( vector_tpl<halthandle_t>, const h, candidates ) {
		// two stops of the same lines (both sides of a street) gain nothing
		if(  !serves_other_schedules( registered_lines, registered_convoys, h->registered_lines, h->registered_convoys )
		  &&  !serves_other_schedules( h->registered_lines, h->registered_convoys, registered_lines, registered_convoys )  ) {
			continue;
		}
		walks.append( walk_link_t( h, WALK_COST_MAX, false ) );
	}
}


// fork, extra services: sets the bits of the categories the lines and lineless convoys of h carry, extra ones or not
static void get_served_catgs( halthandle_t h, const vector_tpl<linehandle_t> &lines, const vector_tpl<convoihandle_t> &convoys, uint32 *ordinary, uint32 *extra )
{
	FOR( vector_tpl<linehandle_t>, const l, lines ) {
		if(  !l.is_bound()  ) {
			continue;
		}
		uint32 *const bits = l->get_schedule()->is_extra() ? extra : ordinary;
		FOR( minivec_tpl<uint8>, const c, l->get_goods_catg_index() ) {
			if(  h->is_enabled( c )  ) {
				bits[c >> 5] |= 1u << (c & 31);
			}
		}
	}
	FOR( vector_tpl<convoihandle_t>, const cnv, convoys ) {
		if(  !cnv.is_bound()  ||  !cnv->get_schedule()  ) {
			continue;
		}
		uint32 *const bits = cnv->get_schedule()->is_extra() ? extra : ordinary;
		FOR( minivec_tpl<uint8>, const c, cnv->get_goods_catg_index() ) {
			if(  h->is_enabled( c )  ) {
				bits[c >> 5] |= 1u << (c & 31);
			}
		}
	}
}


void haltestelle_t::rebuild_extra_only()
{
	// the categories an ordinary line or lineless convoy carries at each stop
	static vector_tpl<uint32> ordinary_bits;
	ordinary_bits.clear();
	ordinary_bits.resize( 8 * alle_haltestellen.get_count() );
	inthashtable_tpl<uint16, uint32> index;
	uint32 n = 0;
	static vector_tpl<uint32> extra_bits;
	extra_bits.clear();
	extra_bits.resize( 8 * alle_haltestellen.get_count() );
	FOR( vector_tpl<halthandle_t>, const h, alle_haltestellen ) {
		uint32 ord[8] = { 0, 0, 0, 0, 0, 0, 0, 0 }, ext[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
		get_served_catgs( h, h->registered_lines, h->registered_convoys, ord, ext );
		for(  int i=0;  i<8;  i++  ) {
			ordinary_bits.append( ord[i] );
			extra_bits.append( ext[i] );
		}
		index.set( h.get_id(), n++ );
	}
	#define ORDINARY(h, c) ((ordinary_bits[ 8 * index.get( (h).get_id() ) + ((c) >> 5) ] >> ((c) & 31)) & 1)
	static vector_tpl<halthandle_t> candidates(32);
	for(  uint32 k=0;  k<alle_haltestellen.get_count();  k++  ) {
		const halthandle_t h = alle_haltestellen[k];
		MEMZERON( h->extra_only, 8 );
		bool any = false;
		for(  int i=0;  i<8;  i++  ) {
			any |= (extra_bits[8*k+i] & ~ordinary_bits[8*k+i]) != 0;
		}
		if(  !any  ) {
			continue;
		}
		bool candidates_known = false;
		for(  uint32 c=0;  c<goods_manager_t::get_max_catg_index();  c++  ) {
			if(  !((extra_bits[8*k+(c>>5)] >> (c&31)) & 1)  ||  ((ordinary_bits[8*k+(c>>5)] >> (c&31)) & 1)  ) {
				continue;
			}
			// a walk to a stop with an ordinary line for it connects this stop (a walk to another stop of only
			// extra services does not)
			bool walks_on = false;
			FOR( vector_tpl<halthandle_t>, const m, h->walk_group ) {
				walks_on |= m.is_bound()  &&  ORDINARY( m, c );
			}
			FOR( vector_tpl<walk_link_t>, const& l, h->hand_links ) {
				walks_on |= l.halt.is_bound()  &&  l.cost > 0  &&  l.cost <= WALK_COST_MAX  &&  walk_carries( l, (uint8)c )  &&  ORDINARY( l.halt, c );
			}
			if(  !walks_on  &&  c == goods_manager_t::INDEX_PAS  ) {
				// (automatic links carry passengers only)
				if(  !candidates_known  ) {
					h->get_automatic_walk_candidates( candidates );
					candidates_known = true;
				}
				FOR( vector_tpl<halthandle_t>, const o, candidates ) {
					walks_on |= ORDINARY( o, c );
				}
			}
			if(  !walks_on  ) {
				h->extra_only[c >> 5] |= 1u << (c & 31);
			}
		}
	}
	#undef ORDINARY
}


/**
 * Helper class that combines a vector_tpl
 * with WEIGHT_HEAP elements and a binary_heap_tpl.
 * If inserted node has weight less than WEIGHT_HEAP,
 * then node is inserted in one of the vectors.
 * If weight is larger, then node goes into the heap.
 *
 * WEIGHT_HEAP = 200 should be safe for even the largest games.
 */
template<class T> class bucket_heap_tpl
{
#define WEIGHT_HEAP (200)
	vector_tpl<T> *buckets;  ///< array of vectors
	binary_heap_tpl<T> heap; ///< the heap

	uint16 min_weight; ///< current min_weight of nodes in the buckets
	uint32 node_count; ///< total count of nodes
public:
	bucket_heap_tpl() : heap(128)
	{
		min_weight = WEIGHT_HEAP;
		node_count = 0;
		buckets = new vector_tpl<T> [WEIGHT_HEAP];
	}

	~bucket_heap_tpl()
	{
		delete [] buckets;
	}

	void insert(const T item)
	{
		node_count++;
		uint16 weight = *item;

		if (weight < WEIGHT_HEAP) {
			if (weight < min_weight) {
				min_weight = weight;
			}
			buckets[weight].append(item);
		}
		else {
			heap.insert(item);
		}
	}

	T pop()
	{
		assert(!empty());
		node_count--;

		if (min_weight < WEIGHT_HEAP) {
			T ret = buckets[min_weight].pop_back();

			while(min_weight < WEIGHT_HEAP  &&  buckets[min_weight].empty()) {
				min_weight++;
			}
			return ret;
		}
		else {
			return heap.pop();
		}
	}

	void clear()
	{
		for(uint16 i=min_weight; i<WEIGHT_HEAP; i++) {
			buckets[i].clear();
		}
		min_weight = WEIGHT_HEAP;
		node_count = 0;

		heap.clear();
	}

	uint32 get_count() const
	{
		return node_count;
	}

	const T& front()
	{
		assert(!empty());
		if (min_weight < WEIGHT_HEAP) {
			return buckets[min_weight].back();
		}
		else {
			return heap.front();
		}
	}

	bool empty() const { return node_count == 0; }
};

/**
 * Data for route searching
 */
haltestelle_t::halt_data_t haltestelle_t::halt_data[65536];
bucket_heap_tpl<haltestelle_t::route_node_t> haltestelle_t::open_list;
uint8 haltestelle_t::markers[65536];
uint8 haltestelle_t::current_marker = 0;
/**
 * Data for resumable route search
 */
halthandle_t haltestelle_t::last_search_origin;
uint8 haltestelle_t::last_search_ware_catg_idx = 255;
/*
 * Fork, walking links (documentation/fork-features/walking-links.md). Kinds of edge in a route search:
 * a ride, a walk to a stop of the same 0-group (one place), a costed walk by hand, an automatic walk.
 */
#define WALK_RIDE (0)
#define WALK_ZERO (1)
#define WALK_HAND (2)
#define WALK_AUTO (3)

uint16 haltestelle_t::last_route_weight = 0;

// state of the running search_route(), for relax_static()
static uint16 sr_best_destination_weight;
static uint16 sr_allocation_pointer;
static uint16 sr_max_hops;
static uint32 sr_overcrowded_nodes;

/**
 * Fork: reach 'to' from 'from' with weight total. A stop met for the first time at no better weight than the best
 * destination so far stays open (stock closed it, so a cheaper way to it found later was lost). Stops reached
 * through their 0-group are not queued (they are expanded with the stop that is), except destinations.
 * @return true if the stop got this weight
 */
bool haltestelle_t::relax_static( halthandle_t from, halthandle_t to, uint16 total, uint8 walk_kind, bool to_is_transfer, uint8 ware_idx, bool no_routing_over_overcrowding )
{
	const halt_data_t fd = halt_data[ from.get_id() ];
	const uint16 id = to.get_id();
	halt_data_t &nd = halt_data[ id ];
	const bool rode = fd.rode  ||  walk_kind == WALK_RIDE;
	const bool auto_walk = fd.auto_walk  ||  walk_kind == WALK_AUTO;
	const bool last_costly = walk_kind == WALK_RIDE ? false : ( fd.last_costly  ||  walk_kind >= WALK_HAND );
	bool queue;

	if(  markers[ id ] != current_marker  ) {
		if(  !to_is_transfer  ||  sr_allocation_pointer >= sr_max_hops  ) {
			// no transfer halt (or the search is full) -> closed
			markers[ id ] = current_marker;
			nd.best_weight = 0;
			return false;
		}
		if(  total >= sr_best_destination_weight  ) {
			return false;
		}
		markers[ id ] = current_marker;
		nd.destination = 0;
		queue = walk_kind != WALK_ZERO;
		// fork: max_hops counts the stops met, not their improvements (else the improvements stock never made use it up)
		sr_allocation_pointer++;
	}
	else {
		if(  nd.best_weight == 0  ||  nd.depth == 0  ||  total >= nd.best_weight  ||  total >= sr_best_destination_weight  ) {
			return false;
		}
		if(  nd.destination  &&  !rode  &&  auto_walk  ) {
			// automatic walks only help a journey, they never make a trip of walking alone
			return false;
		}
		queue = walk_kind != WALK_ZERO  ||  nd.destination;
	}

	const bool overcrowded = no_routing_over_overcrowding  &&  ( fd.overcrowded  ||  ( !nd.destination  &&  to->is_overcrowded( ware_idx ) ) );
	nd.best_weight = total;
	nd.depth       = fd.depth + 1u;
	nd.transfer    = from;
	nd.overcrowded = overcrowded;
	nd.walks       = walk_kind == WALK_RIDE ? fd.walks : min( 15, fd.walks + 1 );
	nd.walked      = walk_kind != WALK_RIDE;
	nd.rode        = rode;
	nd.auto_walk   = auto_walk;
	nd.last_costly = last_costly;
	if(  nd.destination  ) {
		sr_best_destination_weight = total;
	}
	if(  queue  ) {
		sr_overcrowded_nodes += overcrowded;
		open_list.insert( route_node_t( to, nd.destination ? total : total + to->walk_key_bound ) );
	}
	return true;
}


/**
 * This routine tries to find a route for a good packet (ware)
 * it will be called for
 *  - new goods (either from simcity.cc or simfab.cc)
 *  - goods that transfer and cannot be joined with other goods
 *  - during re-routing
 * Therefore this routine eats up most of the performance in
 * later games. So all changes should be done with this in mind!
 *
 * If no route is found, ziel and zwischenziel are unbound handles.
 * If next_to_ziel in not NULL, it will get the koordinate of the stop
 * previous to target. Can be used to create passengers/mail back the
 * same route back
 *
 * Fork, walking links: start and end stops count with their 0-groups; costed walks are edges. board (if given)
 * gets the stop where the first ride boards; return_ware's ziel is that stop too (simcity starts there).
 */
int haltestelle_t::search_route( const halthandle_t *const start_halts, const uint16 start_halt_count, const bool no_routing_over_overcrowding, ware_t &ware, ware_t *const return_ware, halthandle_t *board )
{
	const uint8 ware_catg_idx = ware.get_desc()->get_catg_index();
	const uint8 ware_idx = ware.get_desc()->get_index();
	if(  board  ) {
		*board = halthandle_t();
	}

	// fork, walking links: the start halts and the stops of their 0-groups, with the start halt each belongs to
	static vector_tpl<halthandle_t> starts(16);
	static vector_tpl<halthandle_t> start_origin(16);
	starts.clear();
	start_origin.clear();
	for(  uint16 s=0;  s<start_halt_count;  ++s  ) {
		if(  !starts.is_contained( start_halts[s] )  ) {
			starts.append( start_halts[s] );
			start_origin.append( start_halts[s] );
		}
	}
	for(  uint16 s=0;  s<start_halt_count;  ++s  ) {
		FOR( vector_tpl<halthandle_t>, const m, start_halts[s]->walk_group ) {
			if(  m.is_bound()  &&  m->is_enabled( ware_catg_idx )  &&  !starts.is_contained( m )  ) {
				starts.append( m );
				start_origin.append( start_halts[s] );
			}
		}
	}

	// since also the factory halt list is added to the ground, we can use just this ...
	const planquadrat_t *const plan = welt->access( ware.get_zielpos() );
	const halthandle_t *const halt_list = plan->get_haltlist();
	// but we can only use a subset of these
	static vector_tpl<halthandle_t> end_halts(16);
	end_halts.clear();
	// target halts are in these connected components
	// we start from halts only in the same components
	static vector_tpl<uint16> end_conn_comp(16);
	end_conn_comp.clear();
	// if one target halt is undefined, we have to start search from all halts
	bool end_conn_comp_undefined = false;

	for( uint32 h=0;  h<plan->get_haltlist_count();  ++h ) {
		if(  plan->is_serving( h, ware_catg_idx )  ) {
			end_halts.append_unique( halt_list[h] );
		}
	}
	// fork, walking links: the stops of the end halts' 0-groups are as good as the end halts
	const uint32 serving_count = end_halts.get_count();
	for(  uint32 e=0;  e<serving_count;  ++e  ) {
		FOR( vector_tpl<halthandle_t>, const m, end_halts[e]->walk_group ) {
			if(  m.is_bound()  &&  m->is_enabled( ware_catg_idx )  ) {
				end_halts.append_unique( m );
			}
		}
	}
	for(  uint32 e=0;  e<end_halts.get_count();  ++e  ) {
		const halthandle_t halt = end_halts[e];
		// check if this is present in the list of start halts
		for(  uint32 s=0;  s<starts.get_count();  ++s  ) {
			if(  halt==starts[s]  ) {
				// destination halt is also a start halt -> within walking distance
				ware.set_ziel( starts[s] );
				ware.set_zwischenziel( halthandle_t() );
				if(  return_ware  ) {
					return_ware->set_ziel( start_origin[s] );
					return_ware->set_zwischenziel( halthandle_t() );
				}
				if(  board  ) {
					*board = start_origin[s];
				}
				return ROUTE_WALK;
			}
		}

		// check connected component of target halt
		uint16 endhalt_conn_comp = halt->all_links[ware_catg_idx].catg_connected_component;
		if (endhalt_conn_comp == UNDECIDED_CONNECTED_COMPONENT) {
			// undefined: all start halts are probably connected to this target
			end_conn_comp_undefined = true;
		}
		else {
			// store connected component
			if (!end_conn_comp_undefined) {
				end_conn_comp.append_unique( endhalt_conn_comp );
			}
		}
	}

	if(  end_halts.empty()  ) {
		// no end halt found
		ware.set_ziel( halthandle_t() );
		ware.set_zwischenziel( halthandle_t() );
		if(  return_ware  ) {
			return_ware->set_ziel( halthandle_t() );
			return_ware->set_zwischenziel( halthandle_t() );
		}
		return NO_ROUTE;
	}
	// invalidate search history
	last_search_origin = halthandle_t();

	// set current marker
	++current_marker;
	if(  current_marker==0  ) {
		MEMZERON(markers, halthandle_t::get_size());
		current_marker = 1u;
	}

	// initialisations for end halts => save some checking inside search loop
	FOR(vector_tpl<halthandle_t>, const e, end_halts) {
		uint16 const halt_id = e.get_id();
		halt_data[ halt_id ].best_weight = 65535u;
		halt_data[ halt_id ].destination = 1u;
		halt_data[ halt_id ].depth       = 1u; // to distinct them from start halts
		markers[ halt_id ] = current_marker;
	}

	uint16 const max_transfers = welt->get_settings().get_max_transfers();
	sr_max_hops = welt->get_settings().get_max_hops();
	sr_allocation_pointer = 0;
	sr_best_destination_weight = 65535u; // best weight among all destinations
	sr_overcrowded_nodes = 0;

	open_list.clear();

	// initialise the origin node(s)
	for(  uint32 s=0;  s<starts.get_count();  ++s, ++sr_allocation_pointer  ) {
		halthandle_t start_halt = starts[s];

		uint16 start_conn_comp = start_halt->all_links[ware_catg_idx].catg_connected_component;

		if (!end_conn_comp_undefined   &&  start_conn_comp != UNDECIDED_CONNECTED_COMPONENT  &&  !end_conn_comp.is_contained( start_conn_comp  )){
			// this start halt will not lead to any target
			continue;
		}
		open_list.insert( route_node_t(start_halt, 0) );

		halt_data_t & start_data = halt_data[ start_halt.get_id() ];
		start_data.best_weight = 65535u;
		start_data.destination = 0;
		start_data.depth       = 0;
		start_data.overcrowded = false; // start halt overcrowding is handled by routines calling this one
		start_data.transfer    = halthandle_t();
		start_data.walks       = 0;
		start_data.walked      = false;
		start_data.rode        = false;
		start_data.auto_walk   = false;
		start_data.last_costly = false;

		markers[ start_halt.get_id() ] = current_marker;
	}

	// here the normal routing with overcrowded stops is done
	static vector_tpl<halthandle_t> members(8);
	while (!open_list.empty())
	{
		if(  sr_overcrowded_nodes == open_list.get_count()  ) {
			// all unexplored routes go over overcrowded stations
			return ROUTE_OVERCROWDED;
		}

		// take node out of open list
		route_node_t current_node = open_list.pop();
		// do not use aggregate_weight as it is _not_ the weight of the current_node
		// there might be a heuristic weight added

		const uint16 current_halt_id = current_node.halt.get_id();
		halt_data_t & current_halt_data = halt_data[ current_halt_id ];
		sr_overcrowded_nodes -= current_halt_data.overcrowded;

		if(  current_halt_data.destination  ) {
			// destination found: back-track the way (the start halts have depth 0)
			static vector_tpl<halthandle_t> path(16);
			path.clear();
			halthandle_t h = current_node.halt;
			for(  uint32 guard=0;  guard<4096;  guard++  ) {
				path.insert_at( 0, h );
				if(  halt_data[ h.get_id() ].depth == 0  ||  !halt_data[ h.get_id() ].transfer.is_bound()  ) {
					break;
				}
				h = halt_data[ h.get_id() ].transfer;
			}
			const uint32 k = path.get_count() - 1;
			// the walks before the first ride end at the stop where the first ride boards
			uint32 j = 0;
			while(  j < k  &&  halt_data[ path[j+1].get_id() ].walked  ) {
				j++;
			}
			if(  j == k  ) {
				// walks only (0 links or links by hand): the passengers walk
				ware.set_ziel( current_node.halt );
				ware.set_zwischenziel( halthandle_t() );
				if(  return_ware  ) {
					return_ware->set_ziel( path[0] );
					return_ware->set_zwischenziel( halthandle_t() );
				}
				if(  board  ) {
					*board = path[0];
				}
				return ROUTE_WALK;
			}
			ware.set_ziel( current_node.halt );
			ware.set_zwischenziel( path[j+1] );
			if(  board  ) {
				*board = path[j];
			}
			if(  return_ware  ) {
				// return ware's destination halt is where the forward trip boards
				return_ware->set_ziel( path[j] );
				if(  current_halt_data.walked  ) {
					// the forward trip walks after its last ride: the return trip walks there first, so its next stop is
					// where the last ride started (not one of our connections: the caller searches from here)
					uint32 i = k;
					while(  i > j+1  &&  halt_data[ path[i].get_id() ].walked  ) {
						i--;
					}
					return_ware->set_zwischenziel( path[i-1] );
				}
				else {
					// next transfer for the reverse route
					// if the end halt and its connections contain more than one transfer halt then
					// the transfer halt may not be the last transfer of the forward route
					// (the re-routing will happen in haltestelle_t::fetch_goods)
					// count the connected transfer halts (including end halt)
					uint8 t = current_node.halt->is_transfer(ware_catg_idx);
					FOR(vector_tpl<connection_t>, const& i, current_node.halt->all_links[ware_catg_idx].connections) {
						if (t > 1) {
							break;
						}
						t += i.halt.is_bound() && i.is_transfer;
					}
					return_ware->set_zwischenziel(  t<=1  ?  current_halt_data.transfer  : halthandle_t());
				}
			}
			last_route_weight = current_halt_data.best_weight - 1;
			return current_halt_data.overcrowded ? ROUTE_OVERCROWDED : ROUTE_OK;
		}

		// check if the current halt is already in closed list
		if(  current_halt_data.best_weight==0  ) {
			// shortest path to the current halt has already been found earlier
			continue;
		}

		if(  current_halt_data.depth - current_halt_data.walks > max_transfers  ) {
			// maximum transfer limit is reached -> do not add reachable halts to open list
			continue;
		}

		// fork, walking links: the stops of the 0-group reached at this weight are one place with this stop
		members.clear();
		members.append( current_node.halt );
		FOR( vector_tpl<halthandle_t>, const m, current_node.halt->walk_group ) {
			if(  m.is_bound()  &&  markers[ m.get_id() ] == current_marker  ) {
				const halt_data_t &md = halt_data[ m.get_id() ];
				if(  md.best_weight == current_halt_data.best_weight  &&  !md.destination  ) {
					members.append( m );
				}
			}
		}

		FOR( vector_tpl<halthandle_t>, const member, members ) {
			const halt_data_t md = halt_data[ member.get_id() ];
			// start halts carry 65535 while open; their rides start at 1 (a 0 walk would wrap otherwise)
			const uint16 base = md.depth == 0 ? 1u : md.best_weight;

			FOR(vector_tpl<connection_t>, const& current_conn, member->all_links[ware_catg_idx].connections) {
				// halt may have been deleted or joined => test if still valid
				if(  !current_conn.halt.is_bound()  ) {
					continue;
				}
				const uint16 total = base + current_conn.weight;
				if(  relax_static( member, current_conn.halt, total, WALK_RIDE, current_conn.is_transfer, ware_idx, no_routing_over_overcrowding )  ) {
					FOR( vector_tpl<halthandle_t>, const m, current_conn.halt->walk_group ) {
						if(  m.is_bound()  &&  m->is_enabled( ware_catg_idx )  ) {
							relax_static( current_conn.halt, m, total, WALK_ZERO, true, ware_idx, no_routing_over_overcrowding );
						}
					}
				}
			}
			if(  md.last_costly  ) {
				// two costed walks never follow each other
				continue;
			}
			FOR( vector_tpl<walk_link_t>, const& w, member->walks ) {
				if(  !w.halt.is_bound()  ||  !walk_carries( w, ware_catg_idx )  ||  !w.halt->is_enabled( ware_catg_idx )  ) {
					continue;
				}
				if(  !w.by_hand  &&  !md.rode  &&  markers[ w.halt.get_id() ] == current_marker  &&  halt_data[ w.halt.get_id() ].destination  ) {
					// automatic walks only help a journey
					continue;
				}
				const uint16 total = base + w.cost;
				if(  relax_static( member, w.halt, total, w.by_hand ? WALK_HAND : WALK_AUTO, true, ware_idx, no_routing_over_overcrowding )  ) {
					FOR( vector_tpl<halthandle_t>, const m, w.halt->walk_group ) {
						if(  m.is_bound()  &&  m->is_enabled( ware_catg_idx )  ) {
							relax_static( w.halt, m, total, WALK_ZERO, true, ware_idx, no_routing_over_overcrowding );
						}
					}
				}
			}
		}

		// indicate that the current halt (and its group) is in closed list
		FOR( vector_tpl<halthandle_t>, const member, members ) {
			halt_data[ member.get_id() ].best_weight = 0;
		}
	}

	// if the loop ends, nothing was found
	ware.set_ziel( halthandle_t() );
	ware.set_zwischenziel( halthandle_t() );
	if(  return_ware  ) {
		return_ware->set_ziel( halthandle_t() );
		return_ware->set_zwischenziel( halthandle_t() );
	}
	return NO_ROUTE;
}


// state of the running search_route_resumable(), for relax_resumable()
static uint16 rs_allocation_pointer;
static uint16 rs_max_hops;

/**
 * Fork: reach 'to' from 'from' in the resumable search (a plain Dijkstra). transfer is the first stop where a ride
 * ends, board the stop where it boards (the start, or a stop the packet walks to first).
 * @return true if the stop got this weight
 */
bool haltestelle_t::relax_resumable( halthandle_t from, halthandle_t to, uint16 total, uint8 walk_kind, bool to_is_transfer )
{
	const halt_data_t fd = halt_data[ from.get_id() ];
	const uint16 id = to.get_id();
	halt_data_t &nd = halt_data[ id ];
	const bool ride = walk_kind == WALK_RIDE;
	const bool started = fd.transfer.is_bound();

	if(  !to.is_bound()  ) {
		// Case: halt removed -> make sure we never visit it again
		markers[ id ] = current_marker;
		nd.best_weight = 0;
		return false;
	}
	bool fresh = markers[ id ] != current_marker;
	if(  !fresh  &&  total >= nd.best_weight  ) {
		return false;
	}
	if(  fresh  ) {
		markers[ id ] = current_marker;
		nd.destination = false; // reset necessary if this was set by search_route
	}
	nd.best_weight = total;
	nd.transfer    = ride ? ( started ? fd.transfer : to ) : fd.transfer;
	nd.board       = started ? fd.board : ( ride ? from : to );
	nd.walks       = ride ? fd.walks : min( 15, fd.walks + 1 );
	nd.walked      = !ride;
	nd.last_costly = ride ? false : ( fd.last_costly  ||  walk_kind >= WALK_HAND );
	if(  fresh  ) {
		nd.depth = fd.depth + 1u;
		if(  to_is_transfer  &&  rs_allocation_pointer<rs_max_hops  ) {
			rs_allocation_pointer++;
			open_list.insert( route_node_t( to, total ) );
		}
	}
	else if(  ( nd.destination  ||  to_is_transfer )  &&  rs_allocation_pointer<rs_max_hops  ) {
		nd.depth = fd.depth + 1u;
		rs_allocation_pointer++;
		open_list.insert( route_node_t( to, total ) );
	}
	return true;
}


halthandle_t haltestelle_t::search_route_resumable(  ware_t &ware   )
{
	const uint8 ware_catg_idx = ware.get_desc()->get_catg_index();

	// continue search if start halt and good category did not change
	const bool resume_search = last_search_origin == self  &&  ware_catg_idx == last_search_ware_catg_idx;

	if (!resume_search) {
		last_search_origin = self;
		last_search_ware_catg_idx = ware_catg_idx;
		open_list.clear();
		// set current marker
		++current_marker;
		if(  current_marker==0  ) {
			MEMZERON(markers, halthandle_t::get_size());
			current_marker = 1u;
		}
	}

	// remember destination nodes, to reset them before returning
	static vector_tpl<uint16> dest_indices(16);
	dest_indices.clear();

	uint16 best_destination_weight = 65535u;
	halthandle_t best_board = self;

	// reset next transfer and destination halt to null -> if they remain null after search, no route can be found
	ware.set_ziel( halthandle_t() );
	ware.set_zwischenziel( halthandle_t() );
	// find suitable destination halts for the ware packet's target position
	const planquadrat_t *const plan = welt->access( ware.get_zielpos() );
	const halthandle_t *const halt_list = plan->get_haltlist();

	// check halt list for presence of current halt (fork: or a stop of its 0-group)
	for( uint8 h = 0;  h<plan->get_haltlist_count(); ++h  ) {
		if(  (halt_list[h] == self  ||  walk_group.is_contained( halt_list[h] ))  &&  (!plan->is_far_entry( h )  ||  plan->is_serving( h, ware_catg_idx ))  &&  halt_list[h]->is_enabled( ware_catg_idx )  ) {
			// a destination halt is the same as the current halt -> no route searching is necessary
			ware.set_ziel( self );
			return self;
		}
	}

	// the destination halts and (fork) the stops of their 0-groups
	static vector_tpl<halthandle_t> dests(16);
	dests.clear();
	for( uint8 h=0;  h<plan->get_haltlist_count();  ++h ) {
		if(  plan->is_serving( h, ware_catg_idx )  ) {
			dests.append_unique( halt_list[h] );
		}
	}
	const uint32 serving_count = dests.get_count();
	for(  uint32 e=0;  e<serving_count;  ++e  ) {
		FOR( vector_tpl<halthandle_t>, const m, dests[e]->walk_group ) {
			if(  m.is_bound()  &&  m->is_enabled( ware_catg_idx )  ) {
				dests.append_unique( m );
			}
		}
	}

	// check explored connection
	if (resume_search) {
		FOR( vector_tpl<halthandle_t>, const halt, dests ) {
			if (markers[ halt.get_id() ]==current_marker  &&  halt_data[ halt.get_id() ].best_weight < best_destination_weight) {
				best_destination_weight = halt_data[ halt.get_id() ].best_weight;
				ware.set_ziel( halt );
				ware.set_zwischenziel( halt_data[ halt.get_id() ].transfer );
				best_board = halt_data[ halt.get_id() ].board;
			}
		}
		// for all halts with halt_data.weight < explored_weight one of the best routes is found
		const uint16 explored_weight = open_list.empty()  ? 65535u : open_list.front().aggregate_weight;

		if (best_destination_weight <= explored_weight  &&  best_destination_weight < 65535u) {
			// we explored best route to this destination in last run
			// (any other not yet explored connection will have larger weight)
			// no need to search route for this ware
			return best_board.is_bound() ? best_board : self;
		}
	}
	// we start in this connected component
	uint16 const conn_comp = all_links[ ware_catg_idx ].catg_connected_component;

	// find suitable destination halt(s), if any
	FOR( vector_tpl<halthandle_t>, const halt, dests ) {
		// test for connected component
		uint16 const dest_comp = halt->all_links[ ware_catg_idx ].catg_connected_component;
		if (dest_comp != UNDECIDED_CONNECTED_COMPONENT  &&  conn_comp != UNDECIDED_CONNECTED_COMPONENT  &&  conn_comp != dest_comp) {
			continue;
		}

		// initialisations for destination halts => save some checking inside search loop
		if(  markers[ halt.get_id() ]!=current_marker  ) {
			// first time -> initialise marker and all halt data
			markers[ halt.get_id() ] = current_marker;
			halt_data[ halt.get_id() ].best_weight = 65535u;
			halt_data[ halt.get_id() ].destination = true;
		}
		else {
			// initialised before -> only update destination bit set
			halt_data[ halt.get_id() ].destination = true;
		}
		dest_indices.append(halt.get_id());
	}

	if(  dest_indices.empty()  ) {
		// no destination halt found or current halt is the same as (all) the destination halt(s)
		return self;
	}

	uint16 const max_transfers = welt->get_settings().get_max_transfers();
	rs_max_hops = welt->get_settings().get_max_hops();

	if (!resume_search) {
		// initialise the origin node
		rs_allocation_pointer = 1u;
		open_list.insert( route_node_t(self, 0) );

		halt_data_t & start_data = halt_data[ self.get_id() ];
		start_data.best_weight = 0;
		start_data.destination = 0;
		start_data.depth       = 0;
		start_data.transfer    = halthandle_t();
		start_data.board       = self;
		start_data.walks       = 0;
		start_data.walked      = false;
		start_data.last_costly = false;

		markers[ self.get_id() ] = current_marker;

		// fork, walking links: the stops of our 0-group are here too
		FOR( vector_tpl<halthandle_t>, const m, walk_group ) {
			if(  m.is_bound()  &&  m->is_enabled( ware_catg_idx )  ) {
				relax_resumable( self, m, 0, WALK_ZERO, true );
			}
		}
	}

	while(  !open_list.empty()  ) {

		if (best_destination_weight <= open_list.front().aggregate_weight) {
			// best route to destination found already
			break;
		}

		route_node_t current_node = open_list.pop();

		const uint16 current_halt_id = current_node.halt.get_id();
		const uint16 current_weight = current_node.aggregate_weight;
		halt_data_t & current_halt_data = halt_data[ current_halt_id ];

		// check if the current halt is already in closed list (or removed)
		if(  !current_node.halt.is_bound()  ) {
			continue;
		}
		else if(  current_halt_data.best_weight < current_weight) {
			// shortest path to the current halt has already been found earlier
			// assert(markers[ current_halt_id ]==current_marker);
			continue;
		}
		else {
			// no need to update weight, as it is already the right one
			// assert(current_halt_data.best_weight == current_weight);
		}

		if(  current_halt_data.destination  ) {
			// destination found
			ware.set_ziel( current_node.halt );
			ware.set_zwischenziel( current_halt_data.transfer );
			best_board = current_halt_data.board;
			// update best_destination_weight to leave loop due to first check above
			best_destination_weight = current_weight;
			// if this destination halt is not a transfer halt -> do not proceed to process its reachable halt(s)
			if(  !current_node.halt->is_transfer(ware_catg_idx)  ) {
				continue;
			}
		}

		// not start halt, not transfer halt -> do not expand further
		if(  current_halt_data.depth > 0   &&  !current_node.halt->is_transfer(ware_catg_idx)  ) {
			continue;
		}

		if(  current_halt_data.depth - current_halt_data.walks > max_transfers  ) {
			// maximum transfer limit is reached -> do not add reachable halts to open list
			continue;
		}

		FOR(vector_tpl<connection_t>, const& current_conn, current_node.halt->all_links[ware_catg_idx].connections) {
			const uint16 total_weight = current_weight + current_conn.weight;
			if(  relax_resumable( current_node.halt, current_conn.halt, total_weight, WALK_RIDE, current_conn.is_transfer )  ) {
				FOR( vector_tpl<halthandle_t>, const m, current_conn.halt->walk_group ) {
					if(  m.is_bound()  &&  m->is_enabled( ware_catg_idx )  ) {
						relax_resumable( current_conn.halt, m, total_weight, WALK_ZERO, true );
					}
				}
			}
		}
		if(  !current_halt_data.last_costly  ) {
			FOR( vector_tpl<walk_link_t>, const& w, current_node.halt->walks ) {
				if(  !w.halt.is_bound()  ||  !walk_carries( w, ware_catg_idx )  ||  !w.halt->is_enabled( ware_catg_idx )  ) {
					continue;
				}
				const uint16 total_weight = current_weight + w.cost;
				if(  relax_resumable( current_node.halt, w.halt, total_weight, w.by_hand ? WALK_HAND : WALK_AUTO, true )  ) {
					FOR( vector_tpl<halthandle_t>, const m, w.halt->walk_group ) {
						if(  m.is_bound()  &&  m->is_enabled( ware_catg_idx )  ) {
							relax_resumable( w.halt, m, total_weight, WALK_ZERO, true );
						}
					}
				}
			}
		}
	}

	// clear destinations since we may want to do another search with the same current_marker
	FOR(vector_tpl<uint16>, const i, dest_indices) {
		halt_data[i].destination = false;
		if (halt_data[i].best_weight == 65535u) {
			// not processed -> reset marker
			--markers[i];
		}
	}
	return ware.get_ziel().is_bound()  &&  best_board.is_bound() ? best_board : self;
}

/**
 * Found route and station uncrowded
 */
void haltestelle_t::add_pax_happy(int n)
{
	book(n, HALT_HAPPY);
	recalc_status();
}


/**
 * Station in walking distance
 */
void haltestelle_t::add_pax_walked(int n)
{
	book(n, HALT_WALKED);
}


/**
 * Station crowded
 */
void haltestelle_t::add_pax_unhappy(int n)
{
	book(n, HALT_UNHAPPY);
	recalc_status();
}


/**
 * Found no route
 */
void haltestelle_t::add_pax_no_route(int n)
{
	book(n, HALT_NOROUTE);
}



void haltestelle_t::liefere_an_fabrik(const ware_t& ware) const
{
	fabrik_t *const factory = fabrik_t::get_fab(ware.get_zielpos() );
	if(  factory  ) {
		factory->liefere_an(ware.get_desc(), ware.menge);
	}
}


/* retrieves a ware packet for any destination in the list
 * needed, if the factory in question wants to remove something
 */
bool haltestelle_t::recall_ware( ware_t& w, uint32 menge )
{
	w.menge = 0;
	vector_tpl<ware_t> *warray = cargo[w.get_desc()->get_catg_index()];
	if(warray!=NULL) {
		FOR(vector_tpl<ware_t>, & tmp, *warray) {
			// skip empty entries
			if(tmp.menge==0  ||  w.get_index()!=tmp.get_index()  ||  w.get_zielpos()!=tmp.get_zielpos()) {
				continue;
			}

			// not too much?
			if(tmp.menge > menge) {
				// not all can be loaded
				tmp.menge -= menge;
				w.menge = menge;
			}
			else {
				// leave an empty entry => joining will more often work
				w.menge = tmp.menge;
				tmp.menge = 0;
			}
			book(w.menge, HALT_ARRIVED);
			fabrik_t::update_transit( &w, false );
			resort_freight_info = true;
			return true;
		}
	}
	// nothing to take out
	return false;
}



const ride_cut_t *ride_rules_t::get_cut(halthandle_t h) const
{
	FOR( vector_tpl<ride_cut_t>, const &c, cuts ) {
		if(  c.halt == h  ) {
			return &c;
		}
	}
	return NULL;
}


void ride_rules_t::prepare(halthandle_t halt, const vector_tpl<halthandle_t> &destination_halts)
{
	const uint8 counter = world()->get_schedule_counter();
	bool same = at == halt  &&  counter == schedule_counter  &&  stops.get_count() == destination_halts.get_count();
	for(  uint32 i=0;  same  &&  i<stops.get_count();  i++  ) {
		same = stops[i] == destination_halts[i];
	}
	if(  !same  ) {
		choices.clear();
		at = halt;
		schedule_counter = counter;
		stops.clear();
		FOR( vector_tpl<halthandle_t>, const h, destination_halts ) {
			stops.append( h );
		}
	}
}


halthandle_t ride_rules_t::lookup(uint64 key, bool &known) const
{
	const uint32 v = choices.get( key );
	known = v != 0;
	halthandle_t h;
	if(  v >= 2  ) {
		h.set_id( (uint16)(v - 2) );
	}
	return h;
}


void ride_rules_t::remember(uint64 key, halthandle_t h)
{
	choices.set( key, h.is_bound() ? 2u + h.get_id() : 1u );
}


uint16 haltestelle_t::get_route_weight(const ware_t &ware)
{
	ware_t t( ware );
	search_route_resumable( t );
	if(  !t.get_ziel().is_bound()  ) {
		return 65535u;
	}
	if(  t.get_ziel() == self  ) {
		return 0;
	}
	return halt_data[ t.get_ziel().get_id() ].best_weight;
}


halthandle_t haltestelle_t::find_ride_through(const ware_t &ware, halthandle_t via, const vector_tpl<halthandle_t>& destination_halts, ride_rules_t &rules)
{
	if(  !via.is_bound()  ||  ware.get_ziel() == via  ||  rules.cuts.empty()  ) {
		return halthandle_t();
	}
	const uint64 key = ride_rules_t::make_key( 1, via, ware.get_desc()->get_catg_index(), ware.get_zielpos() );
	bool known;
	halthandle_t best = rules.lookup( key, known );
	if(  known  ) {
		return best;
	}
	// from the passenger's change one leg at a time, as the halts there would route them: a leg that ends at
	// a stop of ours beyond the cut lets them ride on to it; a leg that ends at a further cut goes on from there
	halthandle_t at = via;
	for(  int step=0;  step<8;  step++  ) {
		const ride_cut_t *cut = rules.get_cut( at );
		if(  (cut == NULL  &&  step > 0)  ||  ware.get_ziel() == at  ) {
			break;
		}
		// (a change somewhere else, before the first cut: the leg after it must end beyond that cut)
		const uint32 from = cut ? cut->from : rules.cuts[0].from;
		ware_t t( ware );
		at->search_route_resumable( t );
		const halthandle_t next = t.get_zwischenziel();
		if(  !t.get_ziel().is_bound()  ||  !next.is_bound()  ) {
			break;
		}
		bool beyond = false;
		for(  uint32 d=from;  d<destination_halts.get_count()  &&  !beyond;  d++  ) {
			beyond = destination_halts[d] == next;
		}
		if(  beyond  ) {
			best = next;
		}
		else if(  rules.get_cut( next ) == NULL  ) {
			break;
		}
		at = next;
	}
	rules.remember( key, best );
	return best;
}


bool haltestelle_t::board_packet( slist_tpl<ware_t> &load, ware_t &tmp, uint32 &requested_amount, halthandle_t stop )
{
	ware_t neu(tmp);
	neu.missed_connection = 0;
	if(  stop != tmp.get_zwischenziel()  ) {
		// fork: riding on past their planned change (through train) or another way (extra service)
		neu.planned_via = tmp.get_zwischenziel();
		neu.set_zwischenziel( stop );
	}
	if(  tmp.menge > requested_amount  ) {
		// not all can be loaded
		neu.menge = requested_amount;
		tmp.menge -= requested_amount;
		requested_amount = 0;
	}
	else {
		requested_amount -= tmp.menge;
		// leave an empty entry => joining will more often work
		tmp.menge = 0;
	}
	load.insert(neu);

	book(neu.menge, HALT_DEPARTED);
	resort_freight_info = true;
	return requested_amount > 0;
}


void haltestelle_t::fetch_extra( slist_tpl<ware_t> &load, vector_tpl<ware_t> &warray, uint32 requested_amount, const vector_tpl<halthandle_t>& destination_halts, bool only_missed, ride_rules_t &rules )
{
	// the destinations not looked at yet, one packet each; the searches go one origin at a time, so they resume
	inthashtable_tpl<uint64, uint32> seen;
	vector_tpl<uint32> todo;
	FOR( vector_tpl<ware_t>, const &w, warray ) {
		if(  w.menge == 0  ||  (only_missed  &&  !w.missed_connection)  ||  !w.get_ziel().is_bound()  ||  !w.get_zwischenziel().is_bound()  ) {
			continue;
		}
		const uint64 key = ride_rules_t::make_key( 2, halthandle_t(), w.get_desc()->get_catg_index(), w.get_zielpos() );
		bool known;
		rules.lookup( key, known );
		if(  !known  &&  !seen.get( key )  ) {
			seen.set( key, 1 );
			todo.append( (uint32)(&w - warray.begin()) );
		}
	}
	if(  !todo.empty()  ) {
		vector_tpl<uint16> planned( todo.get_count() );
		vector_tpl<uint32> best_total( todo.get_count() );
		vector_tpl<halthandle_t> best( todo.get_count() );
		FOR( vector_tpl<uint32>, const z, todo ) {
			planned.append( get_route_weight( warray[z] ) );
			best_total.append( 65535u );
			best.append( halthandle_t() );
		}
		for(  uint32 k=0;  k<destination_halts.get_count();  k++  ) {
			const halthandle_t t = destination_halts[k];
			if(  !t.is_bound()  ||  t == self  ) {
				continue;
			}
			for(  uint32 z=0;  z<todo.get_count();  z++  ) {
				const uint16 rest = t->get_route_weight( warray[todo[z]] );
				const uint32 total = WEIGHT_WAIT + (k + 1) * WEIGHT_HALT + rest;
				if(  rest != 65535u  &&  total < best_total[z]  ) {
					best_total[z] = total;
					best[z] = t;
				}
			}
		}
		for(  uint32 z=0;  z<todo.get_count();  z++  ) {
			const ware_t &w = warray[todo[z]];
			rules.remember( ride_rules_t::make_key( 2, halthandle_t(), w.get_desc()->get_catg_index(), w.get_zielpos() ), best_total[z] <= planned[z] ? best[z] : halthandle_t() );
		}
	}

	// board, nearest stop first, in a random order as fetch_goods does
	for(  uint32 k=0;  k<destination_halts.get_count();  k++  ) {
		const halthandle_t stop = destination_halts[k];
		uint32 offset = simrand( warray.get_count() );
		for(  uint32 n=0;  n<warray.get_count();  n++  ) {
			ware_t &tmp = warray[ (n + offset) % warray.get_count() ];
			if(  tmp.menge == 0  ||  (only_missed  &&  !tmp.missed_connection)  ||  !tmp.get_ziel().is_bound()  ||  !tmp.get_zwischenziel().is_bound()  ) {
				continue;
			}
			bool known;
			if(  rules.lookup( ride_rules_t::make_key( 2, halthandle_t(), tmp.get_desc()->get_catg_index(), tmp.get_zielpos() ), known ) != stop  ) {
				continue;
			}
			if(  !board_packet( load, tmp, requested_amount, stop )  ) {
				return;
			}
		}
	}
}


void haltestelle_t::fetch_goods( slist_tpl<ware_t> &load, const goods_desc_t *good_category, uint32 requested_amount, const vector_tpl<halthandle_t>& destination_halts, bool only_missed, ride_rules_t *rules)
{
	// first iterate over the next stop, then over the ware
	// might be a little slower, but ensures that passengers to nearest stop are served first
	// this allows for separate high speed and normal service
	vector_tpl<ware_t> *warray = cargo[good_category->get_catg_index()];

	// fork, extra services: where only extra services call they load as ordinary ones; elsewhere first those
	// planned to such a stop, then the others choose (fetch_extra)
	const uint8 catg = good_category->get_catg_index();
	const bool extra = rules  &&  rules->extra  &&  !is_extra_only( catg );
	// fork: a through train, passengers decide now whether they ride on past their change
	const bool through = rules  &&  !rules->cuts.empty();

	if(  warray  &&  !warray->empty()  ) {
		for(  uint32 i=0; i < destination_halts.get_count();  i++  ) {
			halthandle_t plan_halt = destination_halts[i];
			if(  extra  &&  !plan_halt->is_extra_only( catg )  ) {
				continue;
			}

				// The random offset will ensure that all goods have an equal chance to be loaded.
				uint32 offset = simrand(warray->get_count());
				for(  uint32 i=0;  i<warray->get_count();  i++  ) {
					ware_t &tmp = (*warray)[ i+offset ];

					// prevent overflow (faster than division)
					if(  i+offset+1>=warray->get_count()  ) {
						offset -= warray->get_count();
					}

					// skip empty entries
					if(tmp.menge==0  ||  (only_missed  &&  !tmp.missed_connection)) {
						continue;
					}

					// goods without route -> returning passengers/mail
					if(  !tmp.get_zwischenziel().is_bound()  ) {
						const halthandle_t board = search_route_resumable(tmp);
						if (!tmp.get_ziel().is_bound()) {
							// no route anymore
							tmp.menge = 0;
							continue;
						}
						if(  !tmp.get_zwischenziel().is_bound()  ) {
							// fork, walking links: there already, or they walk there
							if(  tmp.to_factory  ) {
								liefere_an_fabrik( tmp );
							}
							tmp.menge = 0;
							resort_freight_info = true;
							continue;
						}
						if(  board != self  ) {
							// fork, walking links: they walk to the stop where their ride boards; the empty entry
							// stays for joining (as after loading), but not with a next stop only that stop serves
							board->take_walker( tmp );
							tmp.set_zwischenziel( halthandle_t() );
							tmp.menge = 0;
							resort_freight_info = true;
							continue;
						}
					}

					// compatible car and right target stop?
					if(  tmp.get_zwischenziel()==plan_halt  ) {
						if(  plan_halt->is_overcrowded( tmp.get_index() )  ) {
							if (welt->get_settings().is_avoid_overcrowding() && tmp.get_ziel() != plan_halt) {
								// do not go for transfer to overcrowded transfer stop
								continue;
							}
						}

						// fork, through train: their next leg after this change may be on this train
						halthandle_t stop = plan_halt;
						if(  through  &&  tmp.get_ziel() != plan_halt  ) {
							const halthandle_t on = find_ride_through( tmp, plan_halt, destination_halts, *rules );
							if(  on.is_bound()  ) {
								stop = on;
							}
						}
						if(  !board_packet( load, tmp, requested_amount, stop )  ) {
							return;
						}
					}
				}

				// nothing there to load
		}

		// fork, through train: those who change somewhere this train does not stop (the stop it passes, or
		// another one) and whose next leg after that change is a later stop of the train
		if(  through  &&  requested_amount > 0  ) {
			uint32 offset = simrand( warray->get_count() );
			for(  uint32 n=0;  n<warray->get_count();  n++  ) {
				ware_t &tmp = (*warray)[ (n + offset) % warray->get_count() ];
				if(  tmp.menge==0  ||  (only_missed  &&  !tmp.missed_connection)  ||  !tmp.get_zwischenziel().is_bound()
					||  tmp.get_ziel()==tmp.get_zwischenziel()  ||  destination_halts.is_contained( tmp.get_zwischenziel() )  ) {
					continue;
				}
				const halthandle_t on = find_ride_through( tmp, tmp.get_zwischenziel(), destination_halts, *rules );
				if(  on.is_bound()  &&  !board_packet( load, tmp, requested_amount, on )  ) {
					return;
				}
			}
		}

		if(  extra  &&  requested_amount > 0  ) {
			// fork: an extra service, nobody else planned it
			fetch_extra( load, *warray, requested_amount, destination_halts, only_missed, *rules );
		}
	}
}



void haltestelle_t::mark_missed_connection( const goods_desc_t *good_category, const vector_tpl<halthandle_t>& destination_halts )
{
	vector_tpl<ware_t> *warray = cargo[good_category->get_catg_index()];
	if(  warray == NULL  ||  destination_halts.empty()  ) {
		return;
	}
	const bool avoid_overcrowding = welt->get_settings().is_avoid_overcrowding();
	FOR( vector_tpl<ware_t>, &tmp, *warray ) {
		if(  tmp.menge==0  ||  tmp.missed_connection  ||  !tmp.get_zwischenziel().is_bound()  ) {
			continue;
		}
		const halthandle_t via = tmp.get_zwischenziel();
		if(  !destination_halts.is_contained( via )  ) {
			continue;
		}
		if(  avoid_overcrowding  &&  tmp.get_ziel()!=via  &&  via->is_overcrowded( tmp.get_index() )  ) {
			// would not have boarded anyway (see fetch_goods)
			continue;
		}
		tmp.missed_connection = 1;
		resort_freight_info = true;
	}
}


uint32 haltestelle_t::get_ware_summe(const goods_desc_t *wtyp) const
{
	int sum = 0;
	const vector_tpl<ware_t> * warray = cargo[wtyp->get_catg_index()];
	if(warray!=NULL) {
		FOR(vector_tpl<ware_t>, const& i, *warray) {
			if (wtyp->get_index() == i.get_index()) {
				sum += i.menge;
			}
		}
	}
	return sum;
}


uint32 haltestelle_t::get_ware_summe_missed(const goods_desc_t *wtyp) const
{
	uint32 sum = 0;
	const vector_tpl<ware_t> * warray = cargo[wtyp->get_catg_index()];
	if(warray!=NULL) {
		FOR(vector_tpl<ware_t>, const& i, *warray) {
			if(  wtyp->get_index() == i.get_index()  &&  i.missed_connection  ) {
				sum += i.menge;
			}
		}
	}
	return sum;
}


uint32 haltestelle_t::get_ware_fuer_zielpos(const goods_desc_t *wtyp, const koord zielpos) const
{
	const vector_tpl<ware_t> * warray = cargo[wtyp->get_catg_index()];
	if(warray!=NULL) {
		FOR(vector_tpl<ware_t>, const& ware, *warray) {
			if(wtyp->get_index()==ware.get_index()  &&  ware.get_zielpos()==zielpos) {
				return ware.menge;
			}
		}
	}
	return 0;
}


uint32 haltestelle_t::get_ware_fuer_zwischenziel(const goods_desc_t *wtyp, const halthandle_t zwischenziel) const
{
	uint32 sum = 0;
	const vector_tpl<ware_t> * warray = cargo[wtyp->get_catg_index()];
	if(warray!=NULL) {
		for(unsigned i=0;  i<warray->get_count();  i++ ) {
			const ware_t &ware = (*warray)[i];
			if(wtyp->get_index()==ware.get_index()  &&  ware.get_zwischenziel()==zwischenziel) {
				sum += ware.menge;
			}
		}
	}
	return sum;
}


bool haltestelle_t::vereinige_waren(const ware_t &ware)
{
	// pruefen ob die ware mit bereits wartender ware vereinigt werden kann
	vector_tpl<ware_t> * warray = cargo[ware.get_desc()->get_catg_index()];
	if(warray!=NULL) {
		FOR(vector_tpl<ware_t>, & tmp, *warray) {
			// join packets with same destination
			if(ware.same_destination(tmp)) {
				if(  ware.get_zwischenziel().is_bound()  &&  ware.get_zwischenziel()!=self  ) {
					// update route if there is newer route
					tmp.set_zwischenziel( ware.get_zwischenziel() );
				}
				tmp.menge += ware.menge;
				resort_freight_info = true;
				return true;
			}
		}
	}
	return false;
}



// put the ware into the internal storage
// take care of all allocation necessary
void haltestelle_t::add_ware_to_halt(ware_t ware)
{
	// now we have to add the ware to the stop
	vector_tpl<ware_t> * warray = cargo[ware.get_desc()->get_catg_index()];
	if(warray==NULL) {
		// this type was not stored here before ...
		warray = new vector_tpl<ware_t>(4);
		cargo[ware.get_desc()->get_catg_index()] = warray;
	}
	// the ware will be put into the first entry with menge==0
	resort_freight_info = true;
	FOR(vector_tpl<ware_t>, & i, *warray) {
		if (i.menge == 0) {
			i = ware;
			return;
		}
	}
	// here, if no free entries found
	warray->append(ware);
}



/* same as liefere an, but there will be no route calculated,
 * since it hase be calculated just before
 * (execption: route contains us as intermediate stop)
 */
uint32 haltestelle_t::starte_mit_route(ware_t ware)
{
	// fork, walking links: a walk to the destination within our 0-group (search_route said ROUTE_WALK) is there too
	if(ware.get_ziel()==self  ||  (!ware.get_zwischenziel().is_bound()  &&  ware.get_ziel().is_bound()  &&  walk_group.is_contained( ware.get_ziel() ))) {
		if(  ware.to_factory  ) {
			// muss an factory geliefert werden
			liefere_an_fabrik(ware);
		}
		// already there: finished (may be happen with overlapping areas and returning passengers)
		return ware.menge;
	}

	// no valid next stops? Or we are the next stop?
	if(ware.get_zwischenziel()==self) {
		dbg->error("haltestelle_t::starte_mit_route()","route cannot contain us as first transfer stop => recalc route!");
		if(  search_route( &self, 1u, false, ware )==NO_ROUTE  ) {
			// no route found?
			dbg->error("haltestelle_t::starte_mit_route()","no route found!");
			return ware.menge;
		}
	}

	// fork, walking links: a route that boards at a stop of our 0-group (search_route started there)
	if(  ware.get_zwischenziel().is_bound()  &&  !can_leave_for( ware )  ) {
		FOR( vector_tpl<halthandle_t>, const m, walk_group ) {
			if(  m.is_bound()  &&  m->is_enabled( ware.get_desc() )  &&  m->can_leave_for( ware )  ) {
				m->take_walker( ware );
				return ware.menge;
			}
		}
	}

	// passt das zu bereits wartender ware ?
	if(vereinige_waren(ware)) {
		// dann sind wir schon fertig;
		return ware.menge;
	}

	// add to internal storage
	add_ware_to_halt(ware);

	return ware.menge;
}


uint32 haltestelle_t::liefere_an(ware_t ware)
{
	// no valid next stops?
	if(!ware.get_ziel().is_bound()  ||  !ware.get_zwischenziel().is_bound()) {
		// write a log entry and discard the goods
dbg->warning("haltestelle_t::liefere_an()","%d %s delivered to %s have no longer a route to their destination!", ware.menge, translator::translate(ware.get_name()), get_name() );
		return ware.menge;
	}

	// did we arrived? (fork, walking links: a stop of our 0-group counts)
	if(  reaches_target( ware )  ) {
		if(  ware.to_factory  ) {
			// muss an factory geliefert werden
			liefere_an_fabrik(ware);
		}
		else if(  ware.get_desc() == goods_manager_t::passengers  ) {
			// arriving passenger may create pedestrians
			if(  welt->get_settings().get_show_pax()  ) {
				int menge = ware.menge;
				FOR( slist_tpl<tile_t>, const& i, tiles ) {
					if (menge <= 0) {
						break;
					}
					menge = generate_pedestrians(i.grund->get_pos(), menge);
				}
				INT_CHECK("simhalt 938");
			}
		}
		return ware.menge;
	}

	// do we have already something going in this direction here?
	if(  vereinige_waren(ware)  ) {
		return ware.menge;
	}

	// not near enough => we need to do a re-routing
	halthandle_t old_target = ware.get_ziel();

	const halthandle_t board = search_route_resumable(ware);
	if (!ware.get_ziel().is_bound()) {
		// target halt no longer there => delete and remove from fab in transit
		fabrik_t::update_transit( &ware, false );
		return ware.menge;
	}
	if(  !ware.get_zwischenziel().is_bound()  ) {
		// fork, walking links: they walk to their destination
		if(  ware.to_factory  ) {
			liefere_an_fabrik(ware);
		}
		return ware.menge;
	}
	if(  board != self  ) {
		// fork, walking links: they walk to the stop where their next ride boards
		board->take_walker( ware );
		return ware.menge;
	}
	// try to join with existing freight only if target has changed
	if(old_target != ware.get_ziel()  &&  vereinige_waren(ware)) {
		return ware.menge;
	}
	// add to internal storage
	add_ware_to_halt(ware);

	return ware.menge;
}


/**
 * @param buf the buffer to fill
 * @return Goods description text (buf)
 */
void haltestelle_t::get_freight_info(cbuffer_t & buf)
{
	if(resort_freight_info) {
		// resort only inf absolutely needed ...
		resort_freight_info = false;
		buf.clear();

		for(unsigned i=0; i<goods_manager_t::get_max_catg_index(); i++) {
			const vector_tpl<ware_t> * warray = cargo[i];
			if(warray) {
				freight_list_sorter_t::sort_freight(*warray, buf, (freight_list_sorter_t::sort_mode_t)sortierung, NULL, "waiting");
			}
		}
	}
}



void haltestelle_t::get_short_freight_info(cbuffer_t & buf) const
{
	bool got_one = false;

	for(unsigned int i=0; i<goods_manager_t::get_count(); i++) {
		const goods_desc_t *wtyp = goods_manager_t::get_info(i);
		if(gibt_ab(wtyp)) {

			// ignore goods with sum=zero
			const int summe=get_ware_summe(wtyp);
			if(summe>0) {

				if(got_one) {
					buf.append(", ");
				}

				buf.printf("%d%s %s", summe, translator::translate(wtyp->get_mass()), translator::translate(wtyp->get_name()));

				got_one = true;
			}
		}
	}

	if(got_one) {
		buf.append(" ");
		buf.append(translator::translate("waiting"));
		buf.append("\n");
	}
	else {
		buf.append(translator::translate("no goods waiting"));
		buf.append("\n");
	}
}



void haltestelle_t::open_info_window()
{
	create_win( new halt_info_t(self), w_info, magic_halt_info + self.get_id() );
}


sint64 haltestelle_t::calc_maintenance() const
{
	sint64 maintenance = 0;
	FOR(  slist_tpl<tile_t>,  const& i,  tiles  ) {
		if(  gebaeude_t* const gb = i.grund->find<gebaeude_t>()  ) {
			maintenance += welt->get_settings().maint_building * gb->get_tile()->get_desc()->get_level();
		}
	}
	return maintenance;
}



// changes this to a public transfer exchange stop
void haltestelle_t::change_owner( player_t *player )
{
	// check if already public
	if(  owner == player  ) {
		return;
	}

	// process every tile of stop
	slist_tpl<halthandle_t> joining;
	FOR(slist_tpl<tile_t>, const& i, tiles) {

		grund_t* const gr = i.grund;
		if(  gebaeude_t* gb = gr->find<gebaeude_t>()  ) {
			// change ownership
			player_t *gbplayer =gb->get_owner();
			gb->set_owner(player);
			gb->set_flag(obj_t::dirty);
			sint64 const monthly_costs = welt->get_settings().maint_building * gb->get_tile()->get_desc()->get_level();
			waytype_t const costs_type = gb->get_waytype();
			player_t::add_maintenance(gbplayer, -monthly_costs, costs_type);
			player_t::add_maintenance(player, monthly_costs, costs_type);

			// cost is computed as cst_make_public_months
			sint64 const cost = -welt->scale_with_month_length(monthly_costs * welt->get_settings().cst_make_public_months);
			player_t::book_construction_costs(gbplayer, cost, get_basis_pos(), costs_type);
			player_t::book_construction_costs(player, -cost, koord::invalid, costs_type);
		}

		// change way ownership
		bool has_been_announced = false;
		for(  int j=0;  j<2;  j++  ) {
			if(  weg_t *w=gr->get_weg_nr(j)  ) {
				// change ownership of way...
				player_t *wplayer = w->get_owner();
				if(  owner==wplayer  ) {
					w->set_owner( player );
					w->set_flag(obj_t::dirty);
					sint32 cost = w->get_desc()->get_maintenance();
					// of tunnel...
					if(  tunnel_t *t=gr->find<tunnel_t>()  ) {
						t->set_owner( player );
						t->set_flag(obj_t::dirty);
						cost = t->get_desc()->get_maintenance();
					}
					waytype_t const financetype = w->get_desc()->get_finance_waytype();
					player_t::add_maintenance( wplayer, -cost, financetype);
					player_t::add_maintenance( player, cost, financetype);
					// multiplayer notification message
					if(  owner != welt->get_public_player()  &&  env_t::networkmode  &&  !has_been_announced  ) {
						cbuffer_t buf;
						buf.printf( translator::translate("(%s) now public way."), w->get_pos().get_str() );
						welt->get_message()->add_message( buf, w->get_pos().get_2d(), message_t::ai, PLAYER_FLAG|player->get_player_nr(), IMG_EMPTY );
						has_been_announced = true; // one message is enough
					}
					cost = -welt->scale_with_month_length(cost * (player==welt->get_public_player())*welt->get_settings().cst_make_public_months );
					player_t::book_construction_costs(wplayer, cost, koord::invalid, financetype);
				}
			}
		}

		// make way object public if any suitable
		for(  uint8 i = 1;  i < gr->get_top();  i++  ) {
			if(  wayobj_t *const wo = obj_cast<wayobj_t>(gr->obj_bei(i))  ) {
				player_t *woplayer = wo->get_owner();
				if(  owner==woplayer  ) {
					sint32 const cost = wo->get_desc()->get_maintenance();
					// change ownership
					wo->set_owner( player );
					wo->set_flag(obj_t::dirty);
					waytype_t const financetype = wo->get_desc()->get_waytype();
					player_t::add_maintenance( woplayer, -cost, financetype);
					player_t::add_maintenance( player, cost, financetype);
					player_t::book_construction_costs( woplayer, cost, koord::invalid, financetype);
				}
			}
		}
	}

	// now finally change owner
	owner = player;
	rebuild_connections();
	rebuild_linked_connections();

	// tell the world of it ...
	if(  player == welt->get_public_player()  &&  env_t::networkmode  ) {
		cbuffer_t buf;
		buf.printf( translator::translate("%s at (%i,%i) now public stop."), get_name(), get_basis_pos().x, get_basis_pos().y );
		welt->get_message()->add_message( buf, get_basis_pos(), message_t::ai, PLAYER_FLAG|player->get_player_nr(), IMG_EMPTY );
	}
}


// merge stop
void haltestelle_t::merge_halt( halthandle_t halt_merged )
{
	if(  halt_merged ==  self  ||  !halt_merged.is_bound()  ) {
		return;
	}

	halt_merged->change_owner( owner );

	// add statistics
	for(  int month=0;  month<MAX_MONTHS;  month++  ) {
		for(  int type=0;  type<MAX_HALT_COST;  type++  ) {
			financial_history[month][type] += halt_merged->financial_history[month][type];
			halt_merged->financial_history[month][type] = 0;
		}
	}

	slist_tpl<tile_t> tiles_to_join;
	FOR(slist_tpl<tile_t>, const& i, halt_merged->get_tiles()) {
		tiles_to_join.append(i);
	}

	while(  !tiles_to_join.empty()  ) {

		// ATTENTION: Anz convoi reservation to this tile will be lost!
		grund_t *gr = tiles_to_join.remove_first().grund;

		// transfer tiles to us
		halt_merged->rem_grund(gr);
		add_grund(gr);
	}

	assert(!halt_merged->existiert_in_welt());

	// fork, walking links: the merged stop's links by hand become ours (ours win)
	vector_tpl<walk_link_t> merged_links = halt_merged->hand_links;
	FOR( vector_tpl<walk_link_t>, const& l, merged_links ) {
		if(  l.halt.is_bound()  &&  l.halt != self  &&  !get_hand_link( l.halt )  ) {
			set_hand_link( self, l.halt, l.cost, false );
		}
	}

	// transfer goods
	halt_merged->transfer_goods(self);
	destroy(halt_merged);
	rebuild_walk_groups();

	recalc_basis_pos();

	// also rebuild our connections
	recalc_station_type();
	rebuild_connections();
	rebuild_linked_connections();
}


void haltestelle_t::transfer_goods(halthandle_t halt)
{
	if (!self.is_bound() || !halt.is_bound()) {
		return;
	}
	// transfer goods to halt
	for(uint8 i=0; i<goods_manager_t::get_max_catg_index(); i++) {
		const vector_tpl<ware_t> * warray = cargo[i];
		if (warray) {
			FOR(vector_tpl<ware_t>, const& j, *warray) {
				halt->add_ware_to_halt(j);
			}
			delete cargo[i];
			cargo[i] = NULL;
		}
	}
}


// private helper function for recalc_station_type()
void haltestelle_t::add_to_station_type( grund_t *gr )
{
	// init in any case ...
	if(  tiles.empty()  ) {
		capacity[0] = 0;
		capacity[1] = 0;
		capacity[2] = 0;
		enables = 0;
		station_type = invalid;
	}

	const gebaeude_t* gb = gr->find<gebaeude_t>();
	const building_desc_t *desc=gb?gb->get_tile()->get_desc():NULL;

	if(  gr->is_water()  &&  gb  ) {
		// may happen around oil rigs and so on
		station_type |= dock;
		// for water factories
		if(desc) {
			// enabled the matching types
			enables |= desc->get_enabled();
			if (welt->get_settings().is_separate_halt_capacities()) {
				if(desc->get_enabled()&1) {
					capacity[0] += desc->get_capacity();
				}
				if(desc->get_enabled()&2) {
					capacity[1] += desc->get_capacity();
				}
				if(desc->get_enabled()&4) {
					capacity[2] += desc->get_capacity();
				}
			}
			else {
				// no separate capacities: sum up all
				capacity[0] += desc->get_capacity();
				capacity[2] = capacity[1] = capacity[0];
			}
		}
		return;
	}

	if(  desc==NULL  ) {
		// no desc, but solid ground?!?
		dbg->error("haltestelle_t::get_station_type()","ground belongs to halt but no desc?");
		return;
	}

	// there is only one loading bay ...
	switch (desc->get_type()) {
		case building_desc_t::dock:
		case building_desc_t::flat_dock: station_type |= dock;         break;

		// two ways on ground can only happen for tram tracks on streets, there buses and trams can stop
		case building_desc_t::generic_stop:
			switch (desc->get_extra()) {
				case road_wt:
					station_type |= (desc->get_enabled()&3)!=0 ? busstop : loadingbay;
					if (gr->has_two_ways()) { // tram track on street
						station_type |= tramstop;
					}
					break;
				case water_wt:       station_type |= dock;            break;
				case air_wt:         station_type |= airstop;         break;
				case monorail_wt:    station_type |= monorailstop;    break;
				case track_wt:       station_type |= railstation;     break;
				case tram_wt:
					station_type |= tramstop;
					if (gr->has_two_ways()) { // tram track on street
						station_type |= (desc->get_enabled()&3)!=0 ? busstop : loadingbay;
					}
					break;
				case maglev_wt:      station_type |= maglevstop;      break;
				case narrowgauge_wt: station_type |= narrowgaugestop; break;
				default: ;
			}
			break;
		default: ;
	}

	// enabled the matching types
	enables |= desc->get_enabled();
	if (welt->get_settings().is_separate_halt_capacities()) {
		if(desc->get_enabled()&1) {
			capacity[0] += desc->get_capacity();
		}
		if(desc->get_enabled()&2) {
			capacity[1] += desc->get_capacity();
		}
		if(desc->get_enabled()&4) {
			capacity[2] += desc->get_capacity();
		}
	}
	else {
		// no separate capacities: sum up all
		capacity[0] += desc->get_capacity();
		capacity[2] = capacity[1] = capacity[0];
	}
}

/*
 * recalculated the station type(s)
 * since it iterates over all ground, this is better not done too often, because line management and station list
 * queries this information regularly; Thus, we do this, when adding new ground
 * This recalculates also the capacity from the building levels ...
 */
void haltestelle_t::recalc_station_type()
{
	const uint8 old_enables = enables;
	capacity[0] = 0;
	capacity[1] = 0;
	capacity[2] = 0;
	enables = 0;
	station_type = invalid;

	// iterate over all tiles
	FOR(slist_tpl<tile_t>, const& i, tiles) {
		grund_t* const gr = i.grund;
		add_to_station_type( gr );
	}
	// and set halt info again
	FOR(slist_tpl<tile_t>, const& i, tiles) {
		i.grund->set_halt( self );
	}
	recalc_status();

	if(  enables != old_enables  ) {
		// fork: the houses it serves beyond the Reach depend on what it handles
		station_reach_t::update_halt( self );
	}
}



int haltestelle_t::generate_pedestrians(koord3d pos, int count)
{
	pedestrian_t::generate_pedestrians_at(pos, count);
	for(int i=0; i<4 && count>0; i++) {
		pedestrian_t::generate_pedestrians_at(pos+koord::nsew[i], count);
	}
	return count;
}

// necessary to load pre0.99.13 savegames
void warenziel_rdwr(loadsave_t *file)
{
	koord ziel;
	ziel.rdwr(file);
	char tn[256];
	file->rdwr_str(tn, lengthof(tn));
}


void haltestelle_t::rdwr(loadsave_t *file)
{
	xml_tag_t h( file, "haltestelle_t" );

	sint32 owner_n;
	koord3d k;

	// will restore halthandle_t after loading
	if(file->is_version_atleast(110, 6)) {
		if(file->is_saving()) {
			uint16 halt_id = self.is_bound() ? self.get_id() : 0;
			file->rdwr_short(halt_id);
		}
		else {
			uint16 halt_id;
			file->rdwr_short(halt_id);
			self.set_id(halt_id);
			self = halthandle_t(this, halt_id);
		}
	}
	else {
		if (file->is_loading()) {
			self = halthandle_t(this);
		}
	}

	if(file->is_saving()) {
		owner_n = welt->sp2num( owner );
	}

	if(file->is_version_less(99, 8)) {
		init_pos.rdwr( file );
	}
	file->rdwr_long(owner_n);

	if(file->is_version_less(88, 6)) {
		bool dummy;
		file->rdwr_bool(dummy); // pax
		file->rdwr_bool(dummy); // mail
		file->rdwr_bool(dummy); // ware
	}

	if(file->is_loading()) {
		owner = welt->get_player(owner_n);
		k.rdwr( file );
		while(k!=koord3d::invalid) {
			grund_t *gr = welt->lookup(k);
			if(!gr) {
				dbg->error("haltestelle_t::rdwr()", "invalid position %s", k.get_str() );
				gr = welt->lookup_kartenboden(k.get_2d());
				dbg->error("haltestelle_t::rdwr()", "setting to %s", gr->get_pos().get_str() );
			}
			// during loading and saving halts will be referred by their base position
			// so we may already be defined ...
			if(gr->get_halt().is_bound()) {
				dbg->warning( "haltestelle_t::rdwr()", "bound to ground twice at (%i,%i)!", k.x, k.y );
			}
			// now check, if there is a building -> we allow no longer ground without building!
			const gebaeude_t* gb = gr->find<gebaeude_t>();
			const building_desc_t *desc=gb?gb->get_tile()->get_desc():NULL;
			if(desc) {
				add_grund( gr, false /*do not relink factories now*/ );
				// verbinde_fabriken will be called in finish_rd
			}
			else {
				dbg->warning("haltestelle_t::rdwr()", "will no longer add ground without building at %s!", k.get_str() );
			}
			k.rdwr( file );
		}
	}
	else {
		FOR(slist_tpl<tile_t>, const& i, tiles) {
			k = i.grund->get_pos();
			k.rdwr( file );
		}
		k = koord3d::invalid;
		k.rdwr( file );
	}

	init_pos = tiles.empty() ? koord::invalid : tiles.front().grund->get_pos().get_2d();
	if(file->is_saving()) {
		const char *s;
		for(unsigned i=0; i<goods_manager_t::get_max_catg_index(); i++) {
			vector_tpl<ware_t> *warray = cargo[i];
			if(warray) {
				s = "y"; // needs to be non-empty
				file->rdwr_str(s);
				if(  file->is_version_less(112, 3)  ) {
					uint16 count = warray->get_count();
					file->rdwr_short(count);
				}
				else {
					uint32 count = warray->get_count();
					file->rdwr_long(count);
				}
				FOR(vector_tpl<ware_t>, & ware, *warray) {
					ware.rdwr(file);
				}
			}
		}
		s = "";
		file->rdwr_str(s);
	}
	else {
		// restoring all goods in the station
		char s[256];
		file->rdwr_str(s, lengthof(s));
		while(*s) {
			uint32 count;
			if(  file->is_version_less(112, 3)  ) {
				uint16 scount;
				file->rdwr_short(scount);
				count = scount;
			}
			else {
				file->rdwr_long(count);
			}
			if(count>0) {
				for(  uint32 i = 0;  i < count;  i++  ) {
					// add to internal storage (use this function, since the old categories were different)
					ware_t ware(file);
					if(  ware.get_desc()  &&  ware.menge>0  &&  welt->is_within_limits(ware.get_zielpos())  ) {
						add_ware_to_halt(ware);
						// restore in-transit information
						fabrik_t::update_transit( &ware, true );
					}
					else if(  ware.menge>0  ) {
						if(  ware.get_desc()  ) {
							dbg->error( "haltestelle_t::rdwr()", "%i of %s to %s ignored!", ware.menge, ware.get_name(), ware.get_zielpos().get_str() );
						}
						else {
							dbg->error( "haltestelle_t::rdwr()", "%i of unknown to %s ignored!", ware.menge, ware.get_zielpos().get_str() );
						}
					}
				}
			}
			file->rdwr_str(s, lengthof(s));
		}

		// old games save the list with stations
		// however, we have to rebuilt them anyway for the new format
		if(file->is_version_less(99, 13)) {
			uint16 count;
			file->rdwr_short(count);
			for(int i=0; i<count; i++) {
				warenziel_rdwr(file);
			}
		}

	}

	if(  file->is_version_atleast(111, 1)  ) {
		for (int j = 0; j<MAX_HALT_COST; j++) {
			for (size_t k = MAX_MONTHS; k-- != 0;) {
				file->rdwr_longlong(financial_history[k][j]);
			}
		}
	}
	else {
		// old history did not know about walked pax
		for (int j = 0; j<7; j++) {
			for (size_t k = MAX_MONTHS; k-- != 0;) {
				file->rdwr_longlong(financial_history[k][j]);
			}
		}
		for (size_t k = MAX_MONTHS; k-- != 0;) {
			financial_history[k][HALT_WALKED] = 0;
		}
	}

	if(  file->is_version_atleast(122, 18)  ) {
		// fork, platforms: the numbers and the card settings
		file->rdwr_byte( platform_flags );
		uint16 count = (uint16)platform_labels.get_count();
		file->rdwr_short( count );
		if(  file->is_loading()  ) {
			platform_labels.clear();
		}
		for(  uint16 i = 0;  i < count;  i++  ) {
			platform_label_t l;
			if(  file->is_saving()  ) {
				l = platform_labels[i];
			}
			l.anchor.rdwr( file );
			file->rdwr_byte( l.dir );
			plainstring text = l.text;
			file->rdwr_str( text );
			if(  file->is_loading()  ) {
				tstrncpy( l.text, text ? text.c_str() : "", lengthof(l.text) );
				platform_labels.append( l );
			}
		}
	}

	if(  file->is_version_atleast(122, 25)  ) {
		// fork, walking links: the links by hand (the other stop's id and the cost)
		uint16 count = 0;
		if(  file->is_saving()  ) {
			FOR( vector_tpl<walk_link_t>, const& l, hand_links ) {
				count += l.halt.is_bound();
			}
		}
		else {
			hand_links.clear();
		}
		file->rdwr_short( count );
		uint32 i = 0;
		for(  uint16 n=0;  n<count;  n++  ) {
			uint16 id = 0;
			uint8 cost = 0;
			if(  file->is_saving()  ) {
				while(  !hand_links[i].halt.is_bound()  ) {
					i++;
				}
				id = hand_links[i].halt.get_id();
				cost = hand_links[i].cost;
				i++;
			}
			file->rdwr_short( id );
			file->rdwr_byte( cost );
			if(  file->is_loading()  ) {
				halthandle_t h;
				h.set_id( id );
				hand_links.append( walk_link_t( h, cost, true ) );
			}
		}
	}
}



void haltestelle_t::finish_rd()
{
	verbinde_fabriken();

	// fork, platforms: numbers for the tracks of an older save, numbers moved with their tiles
	platforms_t::update_labels( this );

	stale_convois.clear();
	stale_lines.clear();
	// fix good destination coordinates
	for(unsigned i=0; i<goods_manager_t::get_max_catg_index(); i++) {
		if(cargo[i]) {
			vector_tpl<ware_t> * warray = cargo[i];
			FOR(vector_tpl<ware_t>, & j, *warray) {
				j.finish_rd(welt);
			}
			// merge identical entries (should only happen with old games)
			for(unsigned j=0; j<warray->get_count(); j++) {
				if(  (*warray)[j].menge==0  ) {
					continue;
				}
				for(unsigned k=j+1; k<warray->get_count(); k++) {
					if(  (*warray)[k].menge>0  &&  (*warray)[j].same_destination( (*warray)[k] )  ) {
						(*warray)[j].menge += (*warray)[k].menge;
						(*warray)[k].menge = 0;
					}
				}
			}
		}
	}

	// what kind of station here?
	recalc_station_type();

	// handle name for old stations which don't exist in kartenboden
	grund_t* bd = welt->lookup(get_basis_pos3d());
	if(bd!=NULL  &&  !bd->get_flag(grund_t::has_text) ) {
		// restore label and bridges
		grund_t* bd_old = welt->lookup_kartenboden(get_basis_pos());
		if(bd_old) {
			// transfer name (if there)
			const char *name = bd->get_text();
			if(name) {
				set_name( name );
				bd_old->set_text( NULL );
			}
			else {
				set_name( "Unknown" );
			}
		}
	}
	else {
		const char *current_name = bd->get_text();
		if(  all_names.get(current_name).is_bound()  &&  fabrik_t::get_fab(get_basis_pos())==NULL  ) {
			// try to get a new name ...
			const char *new_name;
			if(  station_type & airstop  ) {
				new_name = create_name( get_basis_pos(), "Airport" );
			}
			else if(  station_type & dock  ) {
				new_name = create_name( get_basis_pos(), "Dock" );
			}
			else if(  station_type & (railstation|monorailstop|maglevstop|narrowgaugestop)  ) {
				new_name = create_name( get_basis_pos(), "BF" );
			}
			else {
				new_name = create_name( get_basis_pos(), "H" );
			}
			dbg->warning("haltestelle_t::set_name()","name already used: \'%s\' -> \'%s\'", current_name, new_name );
			bd->set_text( new_name );
			current_name = new_name;
		}
		all_names.set( current_name, self );
	}
	recalc_status();
	reconnect_counter = welt->get_schedule_counter()-1;
}



void haltestelle_t::book(sint64 amount, int cost_type)
{
	assert(cost_type <= MAX_HALT_COST);
	financial_history[0][cost_type] += amount;
}



void haltestelle_t::init_financial_history()
{
	for (int j = 0; j<MAX_HALT_COST; j++)
	{
		for (size_t k = MAX_MONTHS; k-- != 0;) {
			financial_history[k][j] = 0;
		}
	}
}



/**
 * Calculates a status color for status bars
 */
void haltestelle_t::recalc_status()
{
	status_color = color_idx_to_rgb(financial_history[0][HALT_CONVOIS_ARRIVED] > 0 ? COL_GREEN : COL_YELLOW);

	// since the status is ordered ...
	uint8 status_bits = 0;

	MEMZERO(overcrowded);

	uint64 total_sum = 0;
	if(get_pax_enabled()) {
		const uint32 max_ware = get_capacity(0);
		total_sum += get_ware_summe(goods_manager_t::passengers);
		if(total_sum>max_ware) {
			overcrowded[0] |= 1;
		}
		if(get_pax_unhappy() > 40 ) {
			status_bits = (total_sum>max_ware+200 || (total_sum>max_ware  &&  get_pax_unhappy()>200)) ? 2 : 1;
		}
		else if(total_sum>max_ware) {
			status_bits = total_sum>max_ware+200 ? 2 : 1;
		}
	}

	if(get_mail_enabled()) {
		const uint32 max_ware = get_capacity(1);
		const uint32 mail = get_ware_summe(goods_manager_t::mail);
		total_sum += mail;
		if(mail>max_ware) {
			status_bits |= mail>max_ware+200 ? 2 : 1;
			overcrowded[0] |= 2;
		}
	}

	// now for all goods
	if(status_color!=color_idx_to_rgb(COL_RED)  &&  get_ware_enabled()) {
		const uint8  count = goods_manager_t::get_count();
		const uint32 max_ware = get_capacity(2);
		for(  uint32 i = 3;  i < count;  i++  ) {
			goods_desc_t const* const wtyp = goods_manager_t::get_info(i);
			const uint32 ware_sum = get_ware_summe(wtyp);
			total_sum += ware_sum;
			if(ware_sum>max_ware) {
				status_bits |= ware_sum > max_ware + 32 ? 2 : 1; // for now report only serious overcrowding on transfer stops
				overcrowded[wtyp->get_index()/8] |= 1<<(wtyp->get_index()%8);
			}
		}
	}

	// take the worst color for status
	if(  status_bits  ) {
		status_color = color_idx_to_rgb(status_bits&2 ? COL_RED : COL_ORANGE);
	}
	else {
		status_color = color_idx_to_rgb((financial_history[0][HALT_WAITING]+financial_history[0][HALT_DEPARTED] == 0) ? COL_YELLOW : COL_GREEN);
	}

	financial_history[0][HALT_WAITING] = total_sum;
}



/**
 * Draws some nice colored bars giving some status information
 */
void haltestelle_t::display_status(KOORD_VAL xpos, KOORD_VAL ypos)
{
	// ignore freight that cannot reach to this station
	sint16 count = 0;
	for(  uint16 i = 0;  i < goods_manager_t::get_count();  i++  ) {
		if(  i == 2  ) {
			continue; // ignore freight none
		}
		if(  gibt_ab( goods_manager_t::get_info(i) )  ) {
			count++;
		}
	}
	if(  count != last_bar_count  ) {
		// bars will shift x positions, mark entire station bar region dirty
		KOORD_VAL max_bar_height = 0;
		for(  sint16 i = 0;  i < last_bar_count;  i++  ) {
			if(  last_bar_height[i] > max_bar_height  ) {
				max_bar_height = last_bar_height[i];
			}
		}
		const KOORD_VAL x = xpos - (last_bar_count * D_WAITINGBAR_WIDTH - get_tile_raster_width()) / 2;
		mark_rect_dirty_wc( x - 1 - D_WAITINGBAR_WIDTH, ypos - 11 - max_bar_height - 6, x + last_bar_count * D_WAITINGBAR_WIDTH + 12 - 2, ypos - 11 );

		// reset bar heights for new count
		last_bar_height.clear();
		last_bar_height.resize( count );
		for(  sint16 i = 0;  i < count;  i++  ) {
			last_bar_height.append(0);
		}
		last_bar_count = count;
	}

	ypos -= D_LABEL_HEIGHT/2 +D_WAITINGBAR_WIDTH;
	xpos -= (count * D_WAITINGBAR_WIDTH - get_tile_raster_width()) / 2;
	const KOORD_VAL x = xpos;

	sint16 bar_height_index = 0;
	uint32 max_capacity;
	for(  uint8 i = 0;  i < goods_manager_t::get_count();  i++  ) {
		if(  i == 2  ) {
			continue; // ignore freight none
		}
		const goods_desc_t *wtyp = goods_manager_t::get_info(i);
		if(  gibt_ab( wtyp )  ) {
			if(  i < 2  ) {
				max_capacity = get_capacity(i);
			}
			else {
				max_capacity = get_capacity(2);
			}
			const uint32 sum = get_ware_summe( wtyp );
			uint32 v = min( sum, max_capacity );
			if(  max_capacity > 512  ) {
				v = 2 + (v * 128) / max_capacity;
			}
			else {
				v = (v / 4) + 2;
			}

			display_fillbox_wh_clip_rgb( xpos, ypos - v - 1, 1, v, color_idx_to_rgb( COL_GREY4 ), false );
			display_fillbox_wh_clip_rgb( xpos + 1, ypos - v - 1, D_WAITINGBAR_WIDTH - 2, v, wtyp->get_color(), false );
			display_fillbox_wh_clip_rgb( xpos + D_WAITINGBAR_WIDTH - 1, ypos - v - 1, 1, v, color_idx_to_rgb( COL_GREY1 ), false );

			// show up arrow for capped values
			if(  sum > max_capacity  ) {
				display_fillbox_wh_clip_rgb( xpos + (D_WAITINGBAR_WIDTH / 2) - 1, ypos - v - 6, 2, 4, color_idx_to_rgb( COL_WHITE ), false );
				display_fillbox_wh_clip_rgb( xpos + (D_WAITINGBAR_WIDTH / 2) - 2, ypos - v - 5, 4, 1, color_idx_to_rgb( COL_WHITE ), false );
				v += 5; // for marking dirty
			}

			if(  last_bar_height[bar_height_index] != (KOORD_VAL)v  ) {
				if(  (KOORD_VAL)v > last_bar_height[bar_height_index]  ) {
					// bar will be longer, mark new height dirty
					mark_rect_dirty_wc( xpos, ypos - v - 1, xpos + D_WAITINGBAR_WIDTH, ypos - 1 );
				}
				else {
					// bar will be shorter, mark old height dirty
					mark_rect_dirty_wc( xpos, ypos - last_bar_height[ bar_height_index ] - 1, xpos + D_WAITINGBAR_WIDTH, ypos - 1 );
				}
				last_bar_height[bar_height_index] = v;
			}

			bar_height_index++;
			xpos += D_WAITINGBAR_WIDTH;
		}
	}

	// status color box below
	bool dirty = false;
	if(  get_status_farbe() != last_status_color  ) {
		last_status_color = get_status_farbe();
		dirty = true;
	}
	display_fillbox_wh_clip_rgb( x - 1 - 4, ypos, count * D_WAITINGBAR_WIDTH + 12 - 2, D_WAITINGBAR_WIDTH, get_status_farbe(), dirty );
}



bool haltestelle_t::add_grund(grund_t *gr, bool relink_factories)
{
	// fork, platforms: the rows of tiles change (numbers at the next world step; when loading in finish_rd)
	platforms_changed();
	if(  relink_factories  ) {
		platforms_t::labels_changed( self );
	}

	assert(gr!=NULL);

	// new halt?
	if(  tiles.is_contained(gr)  ) {
		return false;
	}

	koord pos = gr->get_pos().get_2d();
	const uint8 old_enables = tiles.empty() ? 0 : enables;
	add_to_station_type( gr );
	gr->set_halt( self );
	tiles.append( gr );

	// add to hashtable
	if (all_koords) {
		sint32 n = get_halt_key( gr->get_pos(), welt->get_size().y );
		all_koords->set( n, self );
	}

	// appends this to the ground
	// after that, the surrounding ground will know of this station
	bool insert_unsorted = !relink_factories;
	uint16 const cov = welt->get_settings().get_station_coverage();
	for (int y = -cov; y <= cov; y++) {
		for (int x = -cov; x <= cov; x++) {
			koord p=pos+koord(x,y);
			planquadrat_t *plan = welt->access(p);
			if(plan) {
				plan->add_to_haltlist( self, insert_unsorted);
				plan->get_kartenboden()->set_flag(grund_t::dirty);
			}
		}
	}

	// since suddenly other factories may be connect to us too
	if (relink_factories) {
		verbinde_fabriken();
	}

	// check if we have to register line(s) and/or lineless convoy(s) which serve this halt
	vector_tpl<linehandle_t> check_line(0);

	// public halt: must iterate over all players lines / convoys
	bool public_halt = get_owner() == welt->get_public_player();

	uint8 const pl_min = public_halt ? 0                : get_owner()->get_player_nr();
	uint8 const pl_max = public_halt ? MAX_PLAYER_COUNT : get_owner()->get_player_nr()+1;
	// iterate over all lines (public halt: all lines, other: only player's lines)
	for(  uint8 i=pl_min;  i<pl_max;  i++  ) {
		if(  player_t *player = welt->get_player(i)  ) {
			player->simlinemgmt.get_lines(simline_t::line, &check_line);
			FOR(  vector_tpl<linehandle_t>, const j, check_line  ) {
				// only add unknown lines
				if(  !registered_lines.is_contained(j)  &&  j->count_convoys() > 0  ) {
					FOR(  minivec_tpl<schedule_entry_t>, const& k, j->get_schedule()->entries  ) {
						if(  get_halt(k.pos, player) == self  ) {
							registered_lines.append(j);
							break;
						}
					}
				}
			}
		}
	}
	// iterate over all convoys
	FOR(vector_tpl<convoihandle_t>, const cnv, welt->convoys()) {
		// only check lineless convoys which have matching ownership and which are not yet registered
		if(  !cnv->get_line().is_bound()  &&  (public_halt  ||  cnv->get_owner()==get_owner())  &&  !registered_convoys.is_contained(cnv)  ) {
			if(  const schedule_t *const schedule = cnv->get_schedule()  ) {
				FOR(minivec_tpl<schedule_entry_t>, const& k, schedule->entries) {
					if (get_halt(k.pos, cnv->get_owner()) == self) {
						registered_convoys.append(cnv);
						break;
					}
				}
			}
		}
	}

	// This entire loop is just for the assertion below.
	// Consider deleting the assertion --neroden
	bool grund_is_where_it_should_be = false;
	const planquadrat_t* plan = welt->access(pos);
	for(  uint8 i=0;  i < plan->get_boden_count();  i++  ) {
		const grund_t* found_gr = plan->get_boden_bei(i);
		if (found_gr == gr) {
			grund_is_where_it_should_be = true;
			break;
		}
	}
	if (  !grund_is_where_it_should_be || gr->get_halt() != self || !gr->is_halt()  ) {
		dbg->error( "haltestelle_t::add_grund()", "no ground added to (%s)", gr->get_pos().get_str() );
	}
	init_pos = tiles.front().grund->get_pos().get_2d();
	welt->set_schedule_counter();

	// fork: houses beyond the Reach may get this stop as their nearest one
	if(  enables != old_enables  ) {
		station_reach_t::update_halt( self );
	}
	else {
		station_reach_t::update_area( pos );
	}

	return true;
}



bool haltestelle_t::rem_grund(grund_t *gr)
{
	// fork, platforms: the rows of tiles change (numbers at the next world step)
	platforms_changed();
	platforms_t::labels_changed( self );

	// namen merken
	if(!gr) {
		return false;
	}

	slist_tpl<tile_t>::iterator i = std::find(tiles.begin(), tiles.end(), gr);
	if (i == tiles.end()) {
		// was not part of station => do nothing
		dbg->error("haltestelle_t::rem_grund()","removed illegal ground from halt");
		return false;
	}

	// first tile => remove name from this tile ...
	char buf[256];
	const char* station_name_to_transfer = NULL;
	if (i == tiles.begin() && i->grund->get_name()) {
		tstrncpy(buf, get_name(), lengthof(buf));
		station_name_to_transfer = buf;
		set_name(NULL);
	}

	// now remove tile from list
	tiles.erase(i);
	welt->set_schedule_counter();
	init_pos = tiles.empty() ? koord::invalid : tiles.front().grund->get_pos().get_2d();

	// re-add name
	if (station_name_to_transfer != NULL  &&  !tiles.empty()) {
		label_t *lb = tiles.front().grund->find<label_t>();
		delete lb;
		set_name( station_name_to_transfer );
	}

	bool remove_halt = true;
	planquadrat_t *pl = welt->access( gr->get_pos().get_2d() );
	if(pl) {
		// no longer present on this level
		gr->set_halt(halthandle_t());
		// still connected elsewhere?
		for(unsigned i=0;  i<pl->get_boden_count();  i++  ) {
			if(pl->get_boden_bei(i)->get_halt()==self) {
				// still connected with other ground => do not remove from plan ...
				remove_halt = false;
				break;
			}
		}
	}

	if (remove_halt) {
		// otherwise remove from plan ...
		if (pl) {
			pl->get_kartenboden()->set_flag(grund_t::dirty);
		}

		uint16 const cov = welt->get_settings().get_station_coverage();
		for (int y = -cov; y <= cov; y++) {
			for (int x = -cov; x <= cov; x++) {
				planquadrat_t *pl = welt->access( gr->get_pos().get_2d()+koord(x,y) );
				if(pl) {
					pl->remove_from_haltlist(self);
					pl->get_kartenboden()->set_flag(grund_t::dirty);
				}
			}
		}

		// factory reach may have been changed ...
		verbinde_fabriken();
	}

	// needs to be done, if this was a dock
	recalc_station_type();

	// fork: the houses around it may need another nearest stop
	station_reach_t::update_area( gr->get_pos().get_2d() );

	// remove lines eventually
	for(  size_t j = registered_lines.get_count();  j-- != 0;  ) {
		bool ok = false;
		FOR(  minivec_tpl<schedule_entry_t>, const& k, registered_lines[j]->get_schedule()->entries  ) {
			if(  get_halt(k.pos, registered_lines[j]->get_owner()) == self  ) {
				ok = true;
				break;
			}
		}
		// need removal?
		if(!ok) {
			stale_lines.append_unique( registered_lines[j] );
			registered_lines.remove_at(j);
		}
	}

	// remove registered lineless convoys as well
	for(  size_t j = registered_convoys.get_count();  j-- != 0;  ) {
		bool ok = false;
		FOR(  minivec_tpl<schedule_entry_t>, const& k, registered_convoys[j]->get_schedule()->entries  ) {
			if(  get_halt(k.pos, registered_convoys[j]->get_owner()) == self  ) {
				ok = true;
				break;
			}
		}
		// need removal?
		if(  !ok  ) {
			stale_convois.append_unique( registered_convoys[j] );
			registered_convoys.remove_at(j);
		}
	}

	return true;
}



bool haltestelle_t::existiert_in_welt() const
{
	return !tiles.empty();
}


/* marks a coverage area
 */
void haltestelle_t::mark_unmark_coverage(const bool mark) const
{
	// iterate over all tiles
	uint16 const cov = welt->get_settings().get_station_coverage();
	koord  const size(cov * 2 + 1, cov * 2 + 1);
	FOR(slist_tpl<tile_t>, const& i, tiles) {
		welt->mark_area(i.grund->get_pos() - size / 2, size, mark);
	}
	// fork: and the houses it serves (or would serve, without a line yet) beyond the Reach
	station_reach_t::mark_halt( self, mark );
}



/* Find a tile where this type of vehicle could stop
 */
const grund_t *haltestelle_t::find_matching_position(const waytype_t w) const
{
	// iterate over all tiles
	FOR(slist_tpl<tile_t>, const& i, tiles) {
		if (i.grund->hat_weg(w)) {
			return i.grund;
		}
	}
	return NULL;
}



/* checks, if there is an unoccupied loading bay for this kind of thing
 */
bool haltestelle_t::find_free_position(const waytype_t w,convoihandle_t cnv,const obj_t::typ d) const
{
	// iterate over all tiles
	FOR(slist_tpl<tile_t>, const& i, tiles) {
		if (i.reservation == cnv || !i.reservation.is_bound()) {
			// not reserved
			grund_t* const gr = i.grund;
			assert(gr);
			if(  convoi_t::get_layover_kind( gr )  ) {
				// fork: bus layover bays are not stop positions (see convoi_t::plan_layover)
				continue;
			}
			// found a stop for this waytype but without object d ...
			if(gr->hat_weg(w)  &&  gr->suche_obj(d)==NULL) {
				// not occupied
				return true;
			}
		}
	}
	return false;
}


/* reserves a position (caution: railblocks work differently!
 */
bool haltestelle_t::reserve_position(grund_t *gr,convoihandle_t cnv)
{
	if(  convoi_t::get_layover_kind( gr )  ) {
		// fork: bus layover bays are not stop positions
		return false;
	}
	slist_tpl<tile_t>::iterator i = std::find(tiles.begin(), tiles.end(), gr);
	if (i != tiles.end()) {
		if (i->reservation == cnv) {
//DBG_MESSAGE("haltestelle_t::reserve_position()","gr=%d,%d already reserved by cnv=%d",gr->get_pos().x,gr->get_pos().y,cnv.get_id());
			return true;
		}
		// not reserved
		if (!i->reservation.is_bound()) {
			grund_t* gr = i->grund;
			if(gr) {
				// found a stop for this waytype but without object d ...
				vehicle_t const& v = *cnv->front();
				if (gr->hat_weg(v.get_waytype()) && !gr->suche_obj(v.get_typ())) {
					// not occupied
//DBG_MESSAGE("haltestelle_t::reserve_position()","success for gr=%i,%i cnv=%d",gr->get_pos().x,gr->get_pos().y,cnv.get_id());
					i->reservation = cnv;
					return true;
				}
			}
		}
	}
//DBG_MESSAGE("haltestelle_t::reserve_position()","failed for gr=%i,%i, cnv=%d",gr->get_pos().x,gr->get_pos().y,cnv.get_id());
	return false;
}


/** frees a reserved  position (caution: railblocks work differently!
 */
bool haltestelle_t::unreserve_position(grund_t *gr, convoihandle_t cnv)
{
	slist_tpl<tile_t>::iterator i = std::find(tiles.begin(), tiles.end(), gr);
	if (i != tiles.end()) {
		if (i->reservation == cnv) {
			i->reservation = convoihandle_t();
			return true;
		}
	}
DBG_MESSAGE("haltestelle_t::unreserve_position()","failed for gr=%p",gr);
	return false;
}


/** can a convoi reserve this position?
 */
bool haltestelle_t::is_reservable(const grund_t *gr, convoihandle_t cnv) const
{
	if(  convoi_t::get_layover_kind( gr )  ) {
		// fork: bus layover bays are not stop positions
		return false;
	}
	FOR(slist_tpl<tile_t>, const& i, tiles) {
		if (gr == i.grund) {
			if (i.reservation == cnv) {
DBG_MESSAGE("haltestelle_t::is_reservable()","gr=%d,%d already reserved by cnv=%d",gr->get_pos().x,gr->get_pos().y,cnv.get_id());
				return true;
			}
			// not reserved
			if (!i.reservation.is_bound()) {
				// found a stop for this waytype but without object d ...
				vehicle_t const& v = *cnv->front();
				if (gr->hat_weg(v.get_waytype()) && !gr->suche_obj(v.get_typ())) {
					// not occupied
					return true;
				}
			}
			return false;
		}
	}
DBG_MESSAGE("haltestelle_t::reserve_position()","failed for gr=%i,%i, cnv=%d",gr->get_pos().x,gr->get_pos().y,cnv.get_id());
	return false;
}


/* deletes factory references so map rotation won't segfault
*/
void haltestelle_t::release_factory_links()
{
	FOR(slist_tpl<fabrik_t*>, const f, fab_list) {
		f->unlink_halt(self);
	}
	fab_list.clear();
}

/* check if the station given is covered by this station */
bool haltestelle_t::is_halt_covered(const halthandle_t &halt) const
{
	uint16 const cov = welt->get_settings().get_station_coverage();
	FOR(slist_tpl<tile_t>, const& i, halt->get_tiles()) {
		if(  gebaeude_t* const gb = i.grund->find<gebaeude_t>()  ) {
			if ( koord_distance( gb->get_pos().get_2d(), get_next_pos( gb->get_pos().get_2d() )) <= cov ) {
				return true;
			}
		}
	}
	return false;
}


// fork, platforms
const vector_tpl<platform_t *> &haltestelle_t::get_platforms()
{
	if(  platform_cache == NULL  ) {
		platform_cache = new halt_platforms_t();
	}
	if(  platform_cache->stamp != platform_stamp  ||  platform_cache->epoch != platforms_t::epoch  ) {
		platforms_t::build( this, *platform_cache );
		platform_cache->stamp = platform_stamp;
		platform_cache->epoch = platforms_t::epoch;
	}
	return platform_cache->list;
}


bool haltestelle_t::set_platform_number(koord3d anchor, uint8 dir, const char *text)
{
	const vector_tpl<platform_t *> &list = get_platforms();
	const sint32 i = platforms_t::find( list, anchor, dir );
	if(  i < 0  ) {
		return false;
	}
	const platform_t *p = list[i];
	// the label of that platform goes, then the new one comes first (it wins over any other on the platform)
	for(  uint32 k = platform_labels.get_count();  k-- > 0;  ) {
		const platform_label_t &l = platform_labels[k];
		if(  p->contains( l.anchor )  &&  (p->kind != platform_t::STAND  ||  l.dir == p->dir)  ) {
			platform_labels.remove_at( k );
		}
	}
	platform_label_t l;
	l.anchor = p->get_anchor();
	l.dir = p->kind == platform_t::STAND ? p->dir : 0;
	tstrncpy( l.text, text ? text : "", lengthof(l.text) );
	// an empty label keeps a track without a number (else it would get the next free one again)
	platform_labels.insert_at( 0, l );
	platforms_changed();
	return true;
}
