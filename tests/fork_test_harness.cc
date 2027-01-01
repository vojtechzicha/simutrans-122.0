/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

/*
 * Fork: headless test harness, the batch mode -forktest SCRIPT (see tests/README.md).
 * Reads a command script, builds layouts with the game's own tools (or works on a game given with
 * -load), runs the simulation headless, logs what the trains do to SCRIPT.log and checks the
 * expect commands; the log ends with RESULT PASS or RESULT FAIL. tests/run.sh runs the scenarios.
 * It is compiled into every build, so it keeps compiling with the code it tests.
 */

#include "fork_test_harness.h"
#include "fork_town_restore.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <string>
#include <vector>
#include <map>
#include <chrono>
#include "../utils/cbuffer_t.h"
#include "../simdebug.h"
#include <stdarg.h>

#include "../simworld.h"
#include "../simmenu.h"
#include "../simtool.h"
#include "../simmesg.h"
#include "../simconvoi.h"
#include "../simline.h"
#include "../simlinemgmt.h"
#include "../simhalt.h"
#include "../simplatform.h"
#include "../gui/departure_board.h"
#include "../simdepot.h"
#include "../player/simplay.h"
#include "../bauer/wegbauer.h"
#include "../bauer/hausbauer.h"
#include "../bauer/vehikelbauer.h"
#include "../boden/grund.h"
#include "../boden/wege/schiene.h"
#include "../obj/roadsign.h"
#include "../obj/signal.h"
#include "../obj/wayobj.h"
#include "../simcity.h"
#include "../dataobj/regions.h"
#include "../boden/wege/weg.h"
#include "../obj/label.h"
#include "../dataobj/station_reach.h"
#include "../dataobj/villages.h"
#include "../gui/simwin.h"
#include "../gui/city_info.h"
#include "../gui/village_info.h"
#include "../gui/map_frame.h"
#include "../gui/citylist_frame_t.h"
#include "../gui/regions_frame.h"
#include "../gui/halt_info.h"
#include "../gui/line_management_gui.h"
#include "../gui/schedule_list.h"
#include "../simevent.h"
#include "../siminteraction.h"
#include "../gui/region_edit.h"
#include "../obj/zeiger.h"
#include "../obj/baum.h"
#include "../gui/minimap.h"
#include <math.h>
#include "../descriptor/way_obj_desc.h"
#include "../descriptor/roadsign_desc.h"
#include "../descriptor/building_desc.h"
#include "../descriptor/vehicle_desc.h"
#include "../descriptor/way_desc.h"
#include "../dataobj/schedule.h"
#include "../dataobj/environment.h"
#include "../dataobj/settings.h"
#include "../dataobj/translator.h"
#include "../vehicle/simvehicle.h"
#include "../utils/simrandom.h"
#include "../display/simview.h"
#include "../display/viewport.h"
#include "../display/simgraph.h"
#include "../sys/simsys.h"
#include "../gui/platform_cards.h"
#include "../vehicle/simroadtraffic.h"
#include "../boden/wege/strasse.h"

#define IS_H(d) (d)->is_block_post()
#define IS_P(d) (d)->is_platform_signal()
#define IS_LT(d) (d)->is_station_boundary()
#define HAS_CLAIM(c) (c)->has_claim()
#define CLAIM_B(c) (c)->get_claim_boundary()
#define SWAIT(c) ((int)(c)->get_section_wait())
static bool sign_applies(const roadsign_t *rs, ribi_t::ribi d)
{
	return rs->applies_to(d);
}

static const char *state_name(int s)
{
	static const char *n[] = { "INITIAL","EDIT_SCHEDULE","ROUTING_1","?","?","NO_ROUTE","DRIVING","LOADING",
		"WAIT_CLEAR","WAIT_CLEAR_1M","CAN_START","CAN_START_1M","SELF_DESTRUCT","WAIT_CLEAR_2M","CAN_START_2M",
		"LEAVING_DEPOT","ENTERING_DEPOT","COUPLED","UNCOUPLING" };
	return s>=0  &&  s<(int)(sizeof(n)/sizeof(n[0])) ? n[s] : "??";
}

static karte_t *W;
static player_t *PL;
static FILE *LOG;
static std::vector<std::string> keep; // keeps default_param strings alive
static const way_desc_t *track_desc = NULL;
static std::vector<const vehicle_desc_t *> vehicles;
static schedule_t *cur_sched = NULL;
static std::string cur_line_name;
static bool cur_line_tram = false;
static bool cur_line_bus = false;
static std::map<std::string, linehandle_t> lines;
static int failures = 0;

static void logf(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vfprintf(LOG, fmt, ap);
	va_end(ap);
	fflush(LOG);
}

static const char *keepstr(const char *s)
{
	keep.push_back(s);
	return strdup(s);
}

static grund_t *ground(int x, int y)
{
	grund_t *gr = W->lookup_kartenboden(koord(x, y));
	if(  !gr  ) {
		logf("ERROR no ground at %d,%d\n", x, y);
		failures++;
	}
	return gr;
}

static ribi_t::ribi dir_of(const char *d)
{
	switch(  d[0]  ) {
		case 'N': return ribi_t::north;
		case 'S': return ribi_t::south;
		case 'E': return ribi_t::east;
		case 'W': return ribi_t::west;
	}
	return ribi_t::none;
}

static const char *use_tool(int id, const char *param, koord3d a, koord3d b = koord3d::invalid)
{
	tool_t *t = tool_t::general_tool[id];
	t->set_default_param( keepstr(param) );
	t->flags = 0;
	t->init( PL );
	const char *err = t->work( PL, a );
	if(  b!=koord3d::invalid  &&  (err==NULL  ||  !*err)  ) {
		err = t->work( PL, b );
	}
	t->exit( PL );
	return err;
}


// --- first-leaving test helpers ---
#include "../simware.h"
#include "../bauer/goods_manager.h"
static void cmd_pax(int x, int y, int dx, int dy, int n)
{
	halthandle_t h = haltestelle_t::get_halt( ground(x,y)->get_pos(), PL );
	halthandle_t d = haltestelle_t::get_halt( ground(dx,dy)->get_pos(), PL );
	if(  !h.is_bound()  ||  !d.is_bound()  ) { logf("ERROR pax: no halt\n"); failures++; return; }
	ware_t w( goods_manager_t::passengers );
	w.menge = n;
	w.set_ziel( d );
	w.set_zwischenziel( d );
	w.set_zielpos( d->get_basis_pos() );
	h->starte_mit_route( w );
	logf("  pax %d at %s for %s\n", n, h->get_name(), d->get_name());
}
// --- fork, walking links -----------------------------------------------------------------------
static halthandle_t walk_halt_at(int x, int y)
{
	grund_t *gr = ground( x, y );
	return gr ? haltestelle_t::get_halt( gr->get_pos(), PL ) : halthandle_t();
}
static std::string halt_label(halthandle_t h) { return h.is_bound() ? std::string( h->get_name() ) : std::string( "-" ); }
// walklink X1 Y1 X2 Y2 COST|block|remove: the link by hand between the stops on the two tiles
static void cmd_walklink(int x1, int y1, int x2, int y2, const char *what)
{
	halthandle_t a = walk_halt_at( x1, y1 ), b = walk_halt_at( x2, y2 );
	if(  !a.is_bound()  ||  !b.is_bound()  ||  !what  ) { logf("ERROR walklink: no halt\n"); failures++; return; }
	const bool remove = !strcmp( what, "remove" );
	const uint8 cost = !strcmp( what, "block" ) ? (uint8)haltestelle_t::WALK_BLOCKED : (uint8)atoi( what );
	if(  !haltestelle_t::set_hand_link( a, b, cost, remove )  ) { logf("ERROR walklink refused\n"); failures++; return; }
	logf("walklink %s - %s %s\n", a->get_name(), b->get_name(), what);
}
// route / expect_route SX SY DX DY [TEXT]: a new passenger's route (search_route) from the stop on SX,SY to the tile
// DX,DY: "ok BOARD>NEXT", "walk" or "none"; reroute / expect_reroute: the same for a passenger waiting at that stop
// (search_route_resumable)
static void cmd_route(bool expect, bool resumable, int sx, int sy, int dx, int dy, const std::string &want)
{
	halthandle_t h = walk_halt_at( sx, sy );
	if(  !h.is_bound()  ) { logf("ERROR route: no halt\n"); failures++; return; }
	ware_t w( goods_manager_t::passengers );
	w.menge = 1;
	w.set_zielpos( koord( dx, dy ) );
	std::string got;
	if(  resumable  ) {
		const halthandle_t board = h->search_route_resumable( w );
		if(  !w.get_ziel().is_bound()  ) got = "none";
		else if(  !w.get_zwischenziel().is_bound()  ) got = "walk";
		else got = "ok " + halt_label( board ) + ">" + halt_label( w.get_zwischenziel() );
	}
	else {
		ware_t ret( goods_manager_t::passengers );
		halthandle_t board;
		const int r = haltestelle_t::search_route( &h, 1u, false, w, &ret, &board );
		if(  r == haltestelle_t::NO_ROUTE  ) got = "none";
		else if(  r == haltestelle_t::ROUTE_WALK  ) got = "walk";
		else got = std::string( r == haltestelle_t::ROUTE_OVERCROWDED ? "crowded " : "ok " ) + halt_label( board ) + ">" + halt_label( w.get_zwischenziel() );
	}
	if(  expect  &&  got != want  ) { logf("FAIL %s %d,%d -> %d,%d: %s, not %s\n", resumable ? "reroute" : "route", sx, sy, dx, dy, got.c_str(), want.c_str()); failures++; }
	else logf("%s %s %d,%d -> %d,%d: %s\n", expect ? "OK" : "", resumable ? "reroute" : "route", sx, sy, dx, dy, got.c_str());
}
// paxto SX SY DX DY N: N passengers from the stop on SX,SY to the tile DX,DY, routed and started as a town does
static void cmd_paxto(int sx, int sy, int dx, int dy, int n)
{
	halthandle_t h = walk_halt_at( sx, sy );
	if(  !h.is_bound()  ) { logf("ERROR paxto: no halt\n"); failures++; return; }
	ware_t w( goods_manager_t::passengers );
	w.menge = n;
	w.set_zielpos( koord( dx, dy ) );
	ware_t ret( goods_manager_t::passengers );
	halthandle_t board;
	const int r = haltestelle_t::search_route( &h, 1u, false, w, &ret, &board );
	if(  r != haltestelle_t::ROUTE_OK  ) { logf("ERROR paxto: route %d\n", r); failures++; return; }
	ret.get_ziel()->starte_mit_route( w );
	logf("  paxto %d at %s (boarding %s) for %d,%d\n", n, h->get_name(), ret.get_ziel()->get_name(), dx, dy);
}
// the passengers waiting at stops and aboard convoys
static sint64 pax_in_network()
{
	sint64 n = 0;
	FOR(vector_tpl<halthandle_t>, h, haltestelle_t::get_alle_haltestellen()) {
		n += h->get_ware_summe( goods_manager_t::passengers );
	}
	FOR(vector_tpl<convoihandle_t>, cnv, W->convoys()) {
		for(  uint8 i=0;  i<cnv->get_vehicle_count();  i++  ) {
			FOR(slist_tpl<ware_t>, const &w, cnv->get_vehikel(i)->get_cargo()) {
				if(  w.get_desc() == goods_manager_t::passengers  ) n += w.menge;
			}
		}
	}
	return n;
}
// routebench N R SEED [FILE [CX CY CR]]: N route searches (search_route) from a random stop with lines (within CR tiles of
// CX,CY) to the position of a random such stop within R tiles (Manhattan); found, walks, none and the time per search;
// FILE gets a line per trip: origin position, destination tile, result, weight, next stop's position (to compare builds:
// positions stay when stops are split)
static void cmd_routebench(int n, int r, int seed, const char *file, int cx, int cy, int cr)
{
	vector_tpl<halthandle_t> served;
	vector_tpl<halthandle_t> origins;
	FOR(vector_tpl<halthandle_t>, h, haltestelle_t::get_alle_haltestellen()) {
		if(  h->get_pax_enabled()  &&  !h->get_connections( goods_manager_t::INDEX_PAS ).empty()  ) {
			served.append( h );
			const koord p = h->get_basis_pos();
			if(  cr <= 0  ||  abs(p.x - cx) + abs(p.y - cy) <= cr  ) origins.append( h );
		}
	}
	if(  origins.empty()  ) { logf("ERROR routebench: no stops\n"); failures++; return; }
	uint32 rnd = (uint32)seed * 2654435761u + 1;
	vector_tpl<halthandle_t> from, to;
	vector_tpl<halthandle_t> cand;
	while(  (int)from.get_count() < n  ) {
		rnd = rnd * 1664525u + 1013904223u;
		halthandle_t a = origins[ (rnd >> 8) % origins.get_count() ];
		const koord pa = a->get_basis_pos();
		cand.clear();
		FOR( vector_tpl<halthandle_t>, const b, served ) {
			const koord pb = b->get_basis_pos();
			if(  b != a  &&  abs(pa.x - pb.x) + abs(pa.y - pb.y) <= r  ) cand.append( b );
		}
		if(  cand.empty()  ) continue;
		rnd = rnd * 1664525u + 1013904223u;
		from.append( a );
		to.append( cand[ (rnd >> 8) % cand.get_count() ] );
	}
	int found = 0, walk = 0, none = 0;
	FILE *f = file  &&  *file  &&  strcmp( file, "-" ) ? fopen( file, "w" ) : NULL;
	uint32 ms = 0;
	for(  int i=0;  i<n;  i++  ) {
		ware_t w( goods_manager_t::passengers );
		w.menge = 1;
		w.set_zielpos( to[i]->get_basis_pos() );
		ware_t ret( goods_manager_t::passengers );
		halthandle_t a = from[i];
		const uint32 t0 = dr_time();
		const int res = haltestelle_t::search_route( &a, 1u, false, w, &ret );
		ms += dr_time() - t0;
		if(  res == haltestelle_t::ROUTE_WALK  ) walk++; else if(  res == haltestelle_t::NO_ROUTE  ) none++; else found++;
		if(  f  ) {
			const koord pa = a->get_basis_pos(), pz = w.get_zielpos();
			const koord nx = w.get_zwischenziel().is_bound() ? w.get_zwischenziel()->get_basis_pos() : koord::invalid;
			fprintf( f, "%d,%d\t%d,%d\t%d\t%d\t%d,%d\n", pa.x, pa.y, pz.x, pz.y, res, res == haltestelle_t::ROUTE_OK || res == haltestelle_t::ROUTE_OVERCROWDED ? (int)haltestelle_t::last_route_weight : -1, nx.x, nx.y );
		}
	}
	if(  f  ) fclose( f );
	logf("routebench n=%d r=%d seed=%d: found %d walk %d none %d, %u ms, %.1f us per search\n", n, r, seed, found, walk, none, (unsigned)ms, 1000.0 * ms / n);
}
// routefile IN OUT: the trips of a routebench FILE again (from the stop on the origin's tile), results to OUT
static void cmd_routefile(const char *in, const char *out)
{
	FILE *fi = in ? fopen( in, "r" ) : NULL;
	FILE *fo = out ? fopen( out, "w" ) : NULL;
	if(  !fi  ||  !fo  ) { logf("ERROR routefile: cannot open\n"); failures++; if( fi ) fclose( fi ); if( fo ) fclose( fo ); return; }
	int ox, oy, dx, dy, n = 0;
	char line[256];
	while(  fgets( line, sizeof(line), fi )  ) {
		if(  sscanf( line, "%d,%d\t%d,%d", &ox, &oy, &dx, &dy ) != 4  ) continue;
		halthandle_t a = walk_halt_at( ox, oy );
		int res = -2, wgt = -1;
		koord nx = koord::invalid;
		if(  a.is_bound()  ) {
			ware_t w( goods_manager_t::passengers );
			w.menge = 1;
			w.set_zielpos( koord( dx, dy ) );
			ware_t ret( goods_manager_t::passengers );
			res = haltestelle_t::search_route( &a, 1u, false, w, &ret );
			if(  res == haltestelle_t::ROUTE_OK  ||  res == haltestelle_t::ROUTE_OVERCROWDED  ) wgt = haltestelle_t::last_route_weight;
			if(  w.get_zwischenziel().is_bound()  ) nx = w.get_zwischenziel()->get_basis_pos();
		}
		fprintf( fo, "%d,%d\t%d,%d\t%d\t%d\t%d,%d\n", ox, oy, dx, dy, res, wgt, nx.x, nx.y );
		n++;
	}
	fclose( fi );
	fclose( fo );
	logf("routefile %s -> %s: %d trips\n", in, out, n);
}
static void cmd_loads(const char *tag)
{
	logf("LOADS %s at minute %lld\n", tag ? tag : "", (long long)W->get_calendar_minutes());
	FOR(vector_tpl<convoihandle_t>, cnv, W->convoys()) {
		std::map<std::string, int> by, boarded;
		int tot = 0, brd = 0;
		for(  uint8 i=0;  i<cnv->get_vehicle_count();  i++  ) {
			FOR(slist_tpl<ware_t>, const &w, cnv->get_vehikel(i)->get_cargo()) {
				std::string k = w.get_ziel().is_bound() ? w.get_ziel()->get_name() : "?";
				by[k] += w.menge; tot += w.menge;
				if(  w.boarded_here  ) { boarded[k] += w.menge; brd += w.menge; }
			}
		}
		halthandle_t at = haltestelle_t::get_halt( cnv->front()->get_pos(), PL );
		logf("  %s %s at %s: %d aboard (%d boarded here)", cnv->get_name(), state_name(cnv->get_state()), at.is_bound() ? at->get_name() : "-", tot, brd);
		for(  std::map<std::string,int>::iterator it=by.begin();  it!=by.end();  ++it  ) logf(" | %s %d (b %d)", it->first.c_str(), it->second, boarded[it->first]);
		logf("\n");
	}
	FOR(vector_tpl<halthandle_t>, h, haltestelle_t::get_alle_haltestellen()) {
		logf("  halt %s waiting pax %u\n", h->get_name(), (unsigned)h->get_ware_summe( goods_manager_t::passengers ));
	}
}
// --- commands --------------------------------------------------------------------------------

static void cmd_newworld(int w, int h)
{
	settings_t sets = env_t::default_settings;
	sets.set_size( w, h );
	sets.set_city_count( 0 );
	sets.set_factory_count( 0 );
	sets.set_tourist_attractions( 0 );
	sets.set_traffic_level( 0 );
	sets.set_tree( 0 );
	sets.set_use_timeline( 0 );
	sets.set_default_climates();
	sets.heightfield = "flat";
	sint8 *hf = new sint8[w*h];
	memset( hf, sets.get_groundwater()+4, w*h );
	W->init( &sets, hf );
	delete [] hf;
	PL = W->get_player(0);
	W->switch_active_player( 0, true );
	logf("newworld %dx%d groundwater %d minutes_per_month %d bits_per_month %d\n", w, h, sets.get_groundwater(),
		(int)W->get_settings().get_minutes_per_month(), (int)W->get_settings().get_bits_per_month());
}

/// every road sign on the map with its tile, direction and owner, then the numbers per object
static void cmd_countsigns()
{
	stringhashtable_tpl<uint32> n;
	const koord size = W->get_size();
	for(  sint16 y=0;  y<size.y;  y++  ) for(  sint16 x=0;  x<size.x;  x++  ) {
		const planquadrat_t *pl = W->access( koord( x, y ) );
		for(  uint8 b=0;  pl  &&  b<pl->get_boden_count();  b++  ) {
			const grund_t *gr = pl->get_boden_bei( b );
			for(  uint8 i=0;  i<gr->get_top();  i++  ) {
				const obj_t *o = gr->obj_bei( i );
				if(  o->get_typ()==obj_t::roadsign  ||  o->get_typ()==obj_t::signal  ) {
					const roadsign_desc_t *d = static_cast<const roadsign_t *>( o )->get_desc();
					if(  d->get_wtyp()!=road_wt  ) continue;
					n.set( d->get_name(), n.get( d->get_name() ) + 1 );
					const weg_t *w = gr->get_weg( road_wt );
					// flags and minimum speed: what the sign does; ways: where cars may leave the tile
					logf( "SIGNAT %s %s dir %d own %d flags %d min %d ways %d\n", d->get_name(), gr->get_pos().get_str(), (int)static_cast<const roadsign_t *>( o )->get_dir(), o->get_owner() ? (int)o->get_owner()->get_player_nr() : -1,
						(int)d->get_flags(), (int)speed_to_kmh( d->get_min_speed() ), w ? (int)w->get_ribi() : -1 );
				}
			}
		}
	}
	FOR(stringhashtable_tpl<uint32>, const &i, n) logf( "SIGNCOUNT %s %d\n", i.key, (int)i.value );
	logf( "timeline %d year %d\n", (int)W->use_timeline(), (int)W->get_last_year() );
}


/// one line per one-way street: from the junction where cars enter it to the one where they leave, with its signs
static char street_letter(const grund_t *gr, ribi_t::ribi &d)
{
	for(  uint8 i=0;  i<gr->get_top();  i++  ) {
		const obj_t *o = gr->obj_bei( i );
		if(  o->get_typ()==obj_t::roadsign  &&  static_cast<const roadsign_t *>( o )->get_desc()->get_wtyp()==road_wt  ) {
			const roadsign_t *r = static_cast<const roadsign_t *>( o );
			const char *n = r->get_desc()->get_name();
			d = r->get_dir();
			if(  !strcmp( n, "NoEntry" )  ||  !strcmp( n, "VZ-Signs-OneWay-NoEntry" )  ) return 'C';
			if(  !strcmp( n, "NoEntry_Zn" )  ||  !strcmp( n, "VZ-Signs-NoEntry" )  ) return 'N';
			if(  !strncmp( n, "OneWay", 6 )  ||  !strcmp( n, "VZ-Signs-OneWay" )  ) return 'O';
			if(  !strncmp( n, "RoundAbout", 10 )  ||  !strcmp( n, "VZ-Signs-RoundAbout" )  ) return 'R';
			return r->get_desc()->is_single_way() ? 'm' : '+';
		}
	}
	return '.';
}

static void cmd_streets()
{
	const koord size = W->get_size();
	for(  sint16 y=0;  y<size.y;  y++  ) for(  sint16 x=0;  x<size.x;  x++  ) {
		const planquadrat_t *pl = W->access( koord( x, y ) );
		for(  uint8 b=0;  pl  &&  b<pl->get_boden_count();  b++  ) {
			grund_t *gr = pl->get_boden_bei( b );
			ribi_t::ribi d = 0;
			const char l = street_letter( gr, d );
			if(  (l!='C'  &&  l!='N'  &&  l!='O')  ||  !ribi_t::is_single( d )  ) continue;
			// cars leave the tile everywhere but towards d; walk back towards where they come from, then forward
			std::string text;
			int own = 0;
			char ends[2];
			int wrong = 0;
			bool multi = ribi_t::is_threeway( gr->get_weg_ribi_unmasked( road_wt ) );
			for(  int pass=0;  pass<2;  pass++  ) {
				grund_t *at = gr;
				ribi_t::ribi to = pass==0 ? d : (ribi_t::ribi)(gr->get_weg_ribi_unmasked( road_wt ) & ~d);
				ends[pass] = '?';
				for(  int k=0;  k<200;  k++  ) {
					if(  !ribi_t::is_single( to )  ) { ends[pass] = to==0 ? 'X' : 'J'; break; }
					grund_t *next = NULL;
					if(  !at->get_neighbour( next, road_wt, to )  ) { ends[pass] = 'X'; break; }
					const ribi_t::ribi all = next->get_weg_ribi_unmasked( road_wt );
					ribi_t::ribi nd = 0;
					const char nl = street_letter( next, nd );
					if(  ribi_t::is_threeway( all )  ) {
						ends[pass] = nl=='R' ? 'R' : 'J';
						// how many other arms bring cars to the far end, who could enter against the traffic
						for(  uint8 a=0;  pass==1  &&  a<4;  a++  ) {
							grund_t *arm = NULL;
							const ribi_t::ribi ad = (ribi_t::ribi)(1 << a);
							if(  ad!=ribi_t::backward( to )  &&  (all & ad)  &&  next->get_neighbour( arm, road_wt, ad )  &&  (arm->get_weg_ribi( road_wt ) & ribi_t::backward( ad ))  ) wrong++;
						}
						break;
					}
					if(  nl=='R'  ) { ends[pass] = 'R'; break; }
					// the sign's direction against the direction of travel here
					char c = nl;
					const ribi_t::ribi from = pass==0 ? (ribi_t::ribi)(all & ~ribi_t::backward( to )) : ribi_t::backward( to );
					if(  nl!='.'  &&  nl!='+'  &&  nd!=from  ) c = nl=='m' ? 'w' : (char)(nl + 32);
					if(  pass==0  ) { text.insert( text.begin(), c ); own++; } else { text.push_back( c ); }
					at = next;
					to = all & ~ribi_t::backward( to );
				}
				if(  pass==0  ) text.push_back( l );
			}
			logf( "STREET %c %s own %d %c%s%c %d wrong %d\n", l, gr->get_pos().get_str(), own, ends[0], text.c_str(), ends[1], (int)multi, wrong );
		}
	}
}


/// exchanges a road sign in place for one that does the same: direction and owner stay, no money moves
static void cmd_swapsign(const koord3d &pos, const char *from, const char *to)
{
	grund_t *gr = W->lookup( pos );
	weg_t *w = gr ? gr->get_weg( road_wt ) : NULL;
	roadsign_t *rs = gr ? gr->find<roadsign_t>() : NULL;
	const roadsign_desc_t *d = roadsign_t::find_desc( to );
	const char *why = !w  ||  !rs ? "no road sign there" : strcmp( rs->get_desc()->get_name(), from ) ? "another sign there" : !d ? "no such sign" :
		d->get_wtyp()!=road_wt  ||  ((d->get_flags() ^ rs->get_desc()->get_flags()) & ~roadsign_desc_t::FACES_EXIT)  ||  d->get_min_speed()!=rs->get_desc()->get_min_speed()  ||  d->get_count()!=rs->get_desc()->get_count() ? "the new sign does something else" : NULL;
	if(  why  ) {
		logf( "ERROR swapsign %s %s -> %s: %s\n", pos.get_str(), from, to, why );
		failures++;
		return;
	}
	const ribi_t::ribi dir = rs->get_dir(), ways = w->get_ribi();
	player_t *owner = rs->get_owner();
	delete rs;
	rs = new roadsign_t( owner, pos, dir, d );
	gr->obj_add( rs );
	rs->finish_rd();
	if(  w->get_ribi()!=ways  ) {
		logf( "ERROR swapsign %s: ways %d before, %d after\n", pos.get_str(), (int)ways, (int)w->get_ribi() );
		failures++;
	}
}


/// which picture of its object a road sign shows: i0-i3 (N, S, W, E), p0-p7 the parts of a combined sign, - none
static std::string sign_picture(const roadsign_desc_t *d, image_id id)
{
	char buf[16] = "-";
	if(  id!=IMG_EMPTY  ) {
		strcpy( buf, "?" );
		for(  int i=0;  i<4;  i++  ) if(  d->get_image_id( (ribi_t::dir)i )==id  ) sprintf( buf, "i%d", i );
		for(  int i=0;  i<8  &&  d->has_parts();  i++  ) if(  d->get_part_image_id( i )==id  ) sprintf( buf, "p%d", i );
	}
	return buf;
}

/// expect_signface X Y BACK FRONT: the pictures of the road sign there, behind and in front of the vehicles
static void cmd_expect_signface(int x, int y, const char *back, const char *front)
{
	const grund_t *gr = W->lookup_kartenboden( koord( x, y ) );
	const roadsign_t *rs = gr ? gr->find<roadsign_t>() : NULL;
	const std::string b = rs ? sign_picture( rs->get_desc(), rs->get_image() ) : "none", f = rs ? sign_picture( rs->get_desc(), rs->get_front_image() ) : "none";
	const bool ok = back  &&  front  &&  b==back  &&  f==front;
	logf( "%s expect_signface %d,%d %s %s: %s %s\n", ok ? "ok  " : "FAIL", x, y, back ? back : "", front ? front : "", b.c_str(), f.c_str() );
	if(  !ok  ) failures++;
}


/// one-way, no-entry and combined signs on straight tiles, bends and junctions
static void cmd_signbends()
{
	const koord size = W->get_size();
	int n[3][4] = {};
	for(  sint16 y=0;  y<size.y;  y++  ) for(  sint16 x=0;  x<size.x;  x++  ) {
		const planquadrat_t *pl = W->access( koord( x, y ) );
		for(  uint8 b=0;  pl  &&  b<pl->get_boden_count();  b++  ) {
			const grund_t *gr = pl->get_boden_bei( b );
			ribi_t::ribi d = 0;
			const char l = street_letter( gr, d );
			const int k = l=='O' ? 0 : l=='N' ? 1 : l=='C' ? 2 : -1;
			if(  k<0  ) continue;
			const ribi_t::ribi r = gr->get_weg_ribi_unmasked( road_wt );
			n[k][ ribi_t::is_threeway( r ) ? 2 : ribi_t::is_straight( r ) ? 0 : ribi_t::is_bend( r ) ? 1 : 3 ]++;
		}
	}
	for(  int k=0;  k<3;  k++  ) logf( "BENDS %c straight %d bend %d junction %d other %d\n", "ONC"[k], n[k][0], n[k][1], n[k][2], n[k][3] );
}


static void cmd_list(const char *what)
{
	if(  !strcmp(what, "signs")  ) {
		FOR(vector_tpl<const roadsign_desc_t*>, d, roadsign_t::get_available_signs(track_wt)) {
			logf("sign %-40s flags %04x count %d signal %d choose %d eoc %d P %d LT %d\n", d->get_name(), d->get_flags(), d->get_count(),
				d->is_signal_type(), d->is_choose_sign(), d->is_end_choose_signal(), IS_P(d), IS_LT(d));
		}
	}
	else if(  !strcmp(what, "stations")  ) {
		FOR(vector_tpl<const building_desc_t*>, d, *hausbauer_t::get_list(building_desc_t::generic_stop)) {
			if(  d->get_extra()==track_wt  ) {
				logf("station %-40s enables %d size %dx%d level %d\n", d->get_name(), d->get_enabled(), d->get_x(), d->get_y(), d->get_level());
			}
		}
	}
	else if(  !strcmp(what, "villagehalls")  ) {
		FOR(vector_tpl<const building_desc_t*>, d, hausbauer_t::get_village_halls()) {
			logf("villagehall %-40s intro %d layouts %d\n", d->get_name(), d->get_intro_year_month() / 12, d->get_all_layouts());
		}
	}
	else if(  !strcmp(what, "depots")  ) {
		FOR(vector_tpl<const building_desc_t*>, d, *hausbauer_t::get_list(building_desc_t::depot)) {
			if(  d->get_extra()==track_wt  ) {
				logf("depot %s\n", d->get_name());
			}
		}
	}
	else if(  !strcmp(what, "vehicles")  ) {
		FOR(slist_tpl<vehicle_desc_t const*>, d, vehicle_builder_t::get_info(track_wt)) {
			logf("vehicle %-40s power %5d cap %4d goods %-12s speed %3d engine %d len %d\n", d->get_name(), d->get_power(), d->get_capacity(),
				d->get_freight_type() ? d->get_freight_type()->get_name() : "-", d->get_topspeed(), (int)d->get_engine_type(), d->get_length());
		}
	}
	else if(  !strcmp(what, "tram")  ) {
		FOR(slist_tpl<vehicle_desc_t const*>, d, vehicle_builder_t::get_info(tram_wt)) {
			logf("tramvehicle %-40s power %5d cap %4d speed %3d len %d\n", d->get_name(), d->get_power(), d->get_capacity(), d->get_topspeed(), d->get_length());
		}
		FOR(vector_tpl<const building_desc_t*>, d, *hausbauer_t::get_list(building_desc_t::generic_stop)) {
			if(  d->get_extra()==tram_wt  ) logf("tramstop %s enables %d\n", d->get_name(), d->get_enabled());
		}
		FOR(vector_tpl<const building_desc_t*>, d, *hausbauer_t::get_list(building_desc_t::depot)) {
			if(  d->get_extra()==tram_wt  ) logf("tramdepot %s\n", d->get_name());
		}
		FOR(vector_tpl<const roadsign_desc_t*>, d, roadsign_t::get_available_signs(tram_wt)) {
			logf("tramsign %-40s flags %04x count %d\n", d->get_name(), d->get_flags(), d->get_count());
		}
	}
	else if(  !strcmp(what, "road")  ) {
		FOR(slist_tpl<vehicle_desc_t const*>, d, vehicle_builder_t::get_info(road_wt)) {
			logf("roadvehicle %-40s power %5d cap %4d goods %-12s speed %3d len %d\n", d->get_name(), d->get_power(), d->get_capacity(),
				d->get_freight_type() ? d->get_freight_type()->get_name() : "-", d->get_topspeed(), d->get_length());
		}
		FOR(vector_tpl<const building_desc_t*>, d, *hausbauer_t::get_list(building_desc_t::generic_stop)) {
			if(  d->get_extra()==road_wt  ) logf("roadstop %s enables %d size %dx%d\n", d->get_name(), d->get_enabled(), d->get_x(), d->get_y());
		}
		FOR(vector_tpl<const building_desc_t*>, d, *hausbauer_t::get_list(building_desc_t::depot)) {
			if(  d->get_extra()==road_wt  ) logf("roaddepot %s\n", d->get_name());
		}
		FOR(vector_tpl<const way_desc_t *>, d, way_builder_t::get_way_list(road_wt, type_flat)) {
			logf("road %-40s speed %d\n", d->get_name(), d->get_topspeed());
		}
	}
	else if(  !strcmp(what, "ways")  ) {
		FOR(vector_tpl<const way_desc_t *>, d, way_builder_t::get_way_list(track_wt, type_flat)) {
			logf("way %-40s speed %d\n", d->get_name(), d->get_topspeed());
		}
		FOR(vector_tpl<const way_desc_t *>, d, way_builder_t::get_way_list(track_wt, type_tram)) {
			logf("tramway %-40s speed %d\n", d->get_name(), d->get_topspeed());
		}
	}
}

static void cmd_track(int x1, int y1, int x2, int y2)
{
	grund_t *a = ground(x1, y1), *b = ground(x2, y2);
	if(  !a  ||  !b  ) {
		return;
	}
	way_builder_t bau( PL );
	bau.init_builder( track_desc->get_wtyp()==road_wt ? way_builder_t::strasse : track_desc->get_styp()==type_tram ? way_builder_t::schiene_tram : way_builder_t::schiene, track_desc );
	if(  x1==x2  ||  y1==y2  ) {
		bau.calc_straight_route( a->get_pos(), b->get_pos() );
	}
	else {
		bau.calc_route( a->get_pos(), b->get_pos() );
	}
	if(  bau.get_count() < 2  ) {
		logf("ERROR no track route %d,%d -> %d,%d\n", x1, y1, x2, y2);
		failures++;
		return;
	}
	bau.build();
}

static void cmd_wire(const char *wt, int x1, int y1, int x2, int y2)
{
	const way_obj_desc_t *d = wayobj_t::get_overhead_line( !strcmp(wt, "tram") ? tram_wt : track_wt, 0 );
	grund_t *a = ground(x1, y1), *b = ground(x2, y2);
	if(  !d  ||  !a  ||  !b  ) {
		logf("ERROR no overhead line for %s\n", wt);
		failures++;
		return;
	}
	const char *err = NULL;
	for(  int y=min(y1,y2);  y<=max(y1,y2);  y++  ) {
		for(  int x=min(x1,x2);  x<=max(x1,x2);  x++  ) {
			grund_t *gr = ground(x, y);
			if(  gr  &&  gr->get_weg(track_wt)  &&  !gr->get_depot()  ) {
				const char *e = use_tool( TOOL_BUILD_WAYOBJ, d->get_name(), gr->get_pos(), gr->get_pos() );
				if(  e  &&  *e  ) err = e;
			}
		}
	}
	if(  err  &&  *err  ) {
		logf("ERROR wire %s: %s\n", d->get_name(), translator::translate(err));
		failures++;
	}
}

static void cmd_station(const char *name, int x, int y)
{
	grund_t *gr = ground(x, y);
	if(  !gr  ) return;
	const char *err = use_tool( TOOL_BUILD_STATION, name, gr->get_pos() );
	if(  err  &&  *err  ) {
		logf("ERROR station %s at %d,%d: %s\n", name, x, y, translator::translate(err));
		failures++;
	}
}

static roadsign_t *find_sign(grund_t *gr)
{
	if(  signal_t *s = gr->find<signal_t>()  ) {
		return s;
	}
	return gr->find<roadsign_t>();
}

// aspect watch: station boundaries and choose signals placed by 'sign'
struct aspect_watch_t { koord3d pos; int last; };
static vector_tpl<aspect_watch_t> aspect_watch;
static const char *aspect_name(int s) { return s==0 ? "red" : s==1 ? "green" : s==2 ? "yellow" : "?"; }

// DIR: travel direction the object applies to (N/S/E/W), or B for both
static void cmd_sign(const char *name, int x, int y, const char *d)
{
	grund_t *gr = ground(x, y);
	if(  !gr  ) return;
	const ribi_t::ribi want = dir_of(d);
	for(  int click=0;  click<4;  click++  ) {
		roadsign_t *rs = find_sign(gr);
		if(  rs  &&  !gr->hat_weg(track_wt)  &&  gr->hat_weg(road_wt)  &&  want!=ribi_t::none  ) {
			// a road one-way sign: only that way through the tile (its ribi mask blocks the other)
			const ribi_t::ribi mask = gr->get_weg(road_wt)->get_ribi_maske();
			if(  (mask & want)==0  &&  (mask & ribi_t::backward(want))!=0  ) {
				return;
			}
		}
		else if(  rs  ) {
			bool ok;
			if(  want==ribi_t::none  ) {
				ok = ribi_t::is_twoway( rs->get_dir() )  ||  rs->get_dir()==gr->get_weg_ribi_unmasked(track_wt);
			}
			else {
				// the other way through the tile: backward on a straight tile, the other leg on a curve
				const ribi_t::ribi tr = gr->get_weg_ribi_unmasked(track_wt);
				const ribi_t::ribi other = ribi_t::is_bend(tr)  &&  (tr & want) ? (ribi_t::ribi)(tr & ~want) : ribi_t::backward(want);
				ok = sign_applies( rs, want )  &&  !sign_applies( rs, other );
			}
			if(  ok  ) {
				if(  rs->get_desc()->is_station_boundary()  ||  rs->get_desc()->is_choose_sign()  ) {
					aspect_watch_t a;
					a.pos = gr->get_pos();
					a.last = rs->get_state();
					aspect_watch.append( a );
				}
				return;
			}
		}
		const char *err = use_tool( TOOL_BUILD_ROADSIGN, name, gr->get_pos() );
		if(  err  &&  *err  ) {
			logf("ERROR sign %s at %d,%d: %s\n", name, x, y, translator::translate(err));
			failures++;
			return;
		}
	}
	logf("ERROR sign %s at %d,%d could not be turned to %s\n", name, x, y, d);
	failures++;
}

static void cmd_depot(const char *name, int x, int y)
{
	grund_t *gr = ground(x, y);
	if(  !gr  ) return;
	const char *err = use_tool( TOOL_BUILD_DEPOT, name, gr->get_pos() );
	if(  err  &&  *err  ) {
		logf("ERROR depot %s at %d,%d: %s\n", name, x, y, translator::translate(err));
		failures++;
	}
}

static uint8 stop_type_of(const char *t)
{
	switch(  t ? t[0] : 'R'  ) {
		case 'T': return schedule_entry_t::terminal;
		case 'A': return schedule_entry_t::all_off;
		case 'L': return schedule_entry_t::only_load;
		case 'U': return schedule_entry_t::only_unload;
		case 'H': return schedule_entry_t::hold;
	}
	return schedule_entry_t::regular;
}

static void cmd_stop(int x, int y, int minload, int waitmin, const char *type)
{
	grund_t *gr = ground(x, y);
	if(  !gr  ||  !cur_sched  ) return;
	cur_sched->append( gr, minload, 0 );
	schedule_entry_t &e = cur_sched->entries.back();
	e.waiting_time = waitmin;
	e.stop_type = stop_type_of(type);
}

static void cmd_couple(const char *linename, int wait)
{
	if(  !cur_sched  ||  cur_sched->empty()  ||  lines.find(linename)==lines.end()  ) {
		logf("ERROR couple %s\n", linename ? linename : "-");
		failures++;
		return;
	}
	schedule_entry_t &e = cur_sched->entries.back();
	e.couple_line_id = lines[linename].get_id();
	e.couple_max_wait = wait;
}

static void cmd_endline()
{
	if(  !cur_sched  ) return;
	cur_sched->set_current_stop(0);
	cur_sched->finish_editing();
	linehandle_t l = PL->simlinemgmt.create_line( cur_line_bus ? simline_t::truckline : cur_line_tram ? simline_t::tramline : simline_t::trainline, PL, cur_sched );
	l->set_name( cur_line_name.c_str() );
	lines[cur_line_name] = l;
	delete cur_sched;
	cur_sched = NULL;
}

static void cmd_convoy(int dx, int dy, const char *linename, int count)
{
	grund_t *gr = ground(dx, dy);
	depot_t *dep = gr ? gr->get_depot() : NULL;
	if(  !dep  ) {
		logf("ERROR no depot at %d,%d\n", dx, dy);
		failures++;
		return;
	}
	if(  lines.find(linename)==lines.end()  ) {
		logf("ERROR no line %s\n", linename);
		failures++;
		return;
	}
	for(  int n=0;  n<count;  n++  ) {
		convoihandle_t cnv = dep->add_convoi( true );
		FOR(std::vector<const vehicle_desc_t *>, d, vehicles) {
			vehicle_t *v = dep->buy_vehicle( d );
			dep->append_vehicle( cnv, v, false, true );
		}
		cnv->set_line( lines[linename] );
		char buf[128];
		static std::map<std::string, int> cnv_count;
		sprintf( buf, "%s#%d", linename, ++cnv_count[linename] );
		cnv->set_name( buf );
		const bool complete = cnv->get_sum_power()>0  &&  cnv->pruefe_alle();
		const koord3d target = cnv->get_schedule()->get_current_entry().pos;
		route_t probe;
		const bool routable = cnv->get_vehicle_count()>0  &&  cnv->front()->calc_route( dep->get_pos(), target, cnv->get_min_top_speed(), &probe );
		if(  !dep->start_convoi( cnv, true )  ) {
			logf("  convoy %s: vehicles %d power %d complete %d route to %s %d\n", buf, (int)cnv->get_vehicle_count(), (int)cnv->get_sum_power(), (int)complete, target.get_str(), (int)routable);
			logf("ERROR cannot start convoy %s\n", buf);
			failures++;
		}
	}
}

static void check(bool verbose);
static void poll_aspects();
static std::map<std::string, schedule_t *> pending_edit;

// a convoy by part of its name, or by its id as id:ID (names in real saves have spaces)
static convoihandle_t find_cnv(const char *name)
{
	if(  name==NULL  ) {
		logf("ERROR no convoy named\n");
		failures++;
		return convoihandle_t();
	}
	const bool by_id = !strncmp( name, "id:", 3 );
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		if(  by_id ? atoi(name+3)==(int)cnv.get_id() : strstr(cnv->get_name(), name)!=NULL  ) {
			return cnv;
		}
	}
	logf("ERROR no convoy %s\n", name);
	failures++;
	return convoihandle_t();
}

// lineedit LINE insert IDX X Y | remove IDX | wait IDX MIN : edit the line's schedule like the line tool ('g') does
static void cmd_lineedit(const char *linename, const char *op, int idx, int a1, int a2, const char *z = NULL)
{
	if(  lines.find(linename)==lines.end()  ) {
		logf("ERROR no line %s\n", linename);
		failures++;
		return;
	}
	linehandle_t line = lines[linename];
	const bool batch = pending_edit.find(linename)!=pending_edit.end();
	schedule_t *s = batch ? pending_edit[linename] : line->get_schedule()->copy();
	if(  !strcmp(op, "insert")  ) {
		// insert X Y [Z]: Z for a stop above or below the ground (an elevated or underground station)
		grund_t *gr = z ? W->lookup( koord3d( a1, a2, atoi(z) ) ) : ground(a1, a2);
		if(  !gr  ) { logf("ERROR no ground at %d,%d,%s\n", a1, a2, z ? z : "-"); failures++; return; }
		s->set_current_stop( idx );
		s->insert( gr, 0, 0 );
	}
	else if(  !strcmp(op, "remove")  ) {
		s->set_current_stop( idx );
		s->remove();
	}
	else if(  !strcmp(op, "wait")  ) {
		s->entries[idx].waiting_time = a1;
	}
	else if(  !strcmp(op, "offset")  ) {
		s->entries[idx].departure_offset = a1;
	}
	else if(  !strcmp(op, "interval")  ) {
		// a timetable on an entry of a loaded line (0: none)
		s->entries[idx].departure_interval = a1;
		s->entries[idx].departure_offset = a2;
		s->entries[idx].set_extra_offsets( NULL, 0 );
	}
	else if(  !strcmp(op, "type")  &&  z  ) {
		// type IDX 0 0 TYPE: the stop type (R, T, A, L, U, H), also within linebegin / linecommit
		s->entries[idx].stop_type = stop_type_of( z );
	}
	else if(  !strcmp(op, "offsets")  &&  z  ) {
		// offsets IDX INTERVAL OFFSET ALSO[,ALSO...]: a timetable with "Also at" times
		uint16 also[schedule_entry_t::MAX_EXTRA_OFFSETS];
		uint8 n = 0;
		for(  const char *t = z;  t  &&  *t  &&  n<schedule_entry_t::MAX_EXTRA_OFFSETS;  t = strchr( t, ',' ) ? strchr( t, ',' )+1 : NULL  ) also[n++] = atoi( t );
		s->entries[idx].departure_interval = a1;
		s->entries[idx].departure_offset = a2;
		s->entries[idx].set_extra_offsets( also, n );
	}
	else if(  !strcmp(op, "window")  ) {
		// "Leave up to": a slot stays open that many minutes
		s->entries[idx].departure_window = a1;
	}
	else if(  !strcmp(op, "couple")  &&  z  &&  lines.find(z)!=lines.end()  ) {
		// couple IDX WAIT 0 LINE: "Couple with LINE, wait up to WAIT min" on an entry (WAIT 0: no longer)
		s->entries[idx].couple_line_id = a1>0 ? lines[z].get_id() : 0;
		s->entries[idx].couple_max_wait = a1;
	}
	logf("  [%lld] LINEEDIT %s %s %d -> %d entries%s\n", (long long)W->get_calendar_minutes(), linename, op, idx, (int)s->get_count(), batch ? " (pending)" : "");
	if(  !batch  ) {
		s->finish_editing();
		line->set_schedule( s );
		line->get_owner()->simlinemgmt.update_line( line );
	}
}

// copyline LINE NEW: a new line with a copy of that line's schedule, no trains (as "Copy" in the line window)
static void cmd_copyline(const char *from, const char *to)
{
	if(  lines.find(from)==lines.end()  ) {
		logf("ERROR no line %s\n", from);
		failures++;
		return;
	}
	const linehandle_t src = lines[from];
	schedule_t *s = src->get_schedule()->copy();
	s->set_current_stop( 0 );
	s->finish_editing();
	linehandle_t l = src->get_owner()->simlinemgmt.create_line( src->get_linetype(), src->get_owner(), s );
	l->set_name( to );
	lines[to] = l;
	delete s;
	logf("copyline %s -> %s id %d, %d entries\n", from, to, (int)l.get_id(), (int)l->get_schedule()->get_count());
}

// linebegin LINE / linecommit LINE: several lineedits applied as one change
static void cmd_linebegin(const char *linename)
{
	pending_edit[linename] = lines[linename]->get_schedule()->copy();
}

static void cmd_linecommit(const char *linename)
{
	schedule_t *s = pending_edit[linename];
	pending_edit.erase(linename);
	linehandle_t line = lines[linename];
	s->finish_editing();
	line->set_schedule( s );
	line->get_owner()->simlinemgmt.update_line( line );
	logf("  [%lld] LINECOMMIT %s -> %d entries\n", (long long)W->get_calendar_minutes(), linename, (int)s->get_count());
}

// desync CONVOY IDX : points a convoy's schedule at entry IDX (what a bad match after a line edit does)
static void cmd_desync(const char *name, int idx)
{
	convoihandle_t cnv = find_cnv(name);
	if(  !cnv.is_bound()  ) return;
	cnv->get_schedule()->set_current_stop( idx );
	logf("  [%lld] DESYNC %s -> entry %d state %s\n", (long long)W->get_calendar_minutes(), cnv->get_name(), idx, state_name(cnv->get_state()));
}

// cnvsched CONVOY IDX : applies the convoy's own schedule with current stop IDX (convoy tool 'g')
static void cmd_cnvsched(const char *name, int idx)
{
	convoihandle_t cnv = find_cnv(name);
	if(  !cnv.is_bound()  ) return;
	schedule_t *s = cnv->get_schedule()->copy();
	s->finish_editing();
	s->set_current_stop( idx );
	const int before = cnv->get_state();
	cnv->set_schedule( s );
	logf("  [%lld] CNVSCHED %s -> entry %d state %s -> %s line %d\n", (long long)W->get_calendar_minutes(), cnv->get_name(), idx, state_name(before), state_name(cnv->get_state()), (int)cnv->get_line().is_bound());
}

// entries: current stop of every convoy (the joined one too)
static void cmd_entries()
{
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		if(  cnv->get_schedule()  ) {
			logf("  [%lld] ENTRY %-10s %-14s stop %d/%d %s wait_lock %d editing_finished %d pending %d\n", (long long)W->get_calendar_minutes(), cnv->get_name(), state_name(cnv->get_state()),
				cnv->get_schedule()->get_current_stop(), cnv->get_schedule()->get_count(), cnv->get_schedule()->get_current_entry().pos.get_str(),
				0, (int)cnv->get_schedule()->is_editing_finished(), 0);
		}
	}
}

// run_until CONVOY STATE MAXMIN : run until the convoy is in that state (by name)
static void cmd_run_until(const char *name, const char *state, int maxmin, int stop_idx)
{
	const sint64 end = W->get_calendar_minutes() + maxmin;
	while(  W->get_calendar_minutes() < end  ) {
		W->sync_step( 100, true, false );
		set_random_mode( STEP_RANDOM );
		W->step();
		clear_random_mode( STEP_RANDOM );
		poll_aspects();
		check( false );
		FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
			if(  strstr(cnv->get_name(), name)  &&  !strcmp(state_name(cnv->get_state()), state)  &&  (stop_idx<0  ||  cnv->get_schedule()->get_current_stop()==stop_idx)  ) {
				logf("  [%lld] REACHED %s %s stop %d at %s\n", (long long)W->get_calendar_minutes(), cnv->get_name(), state, cnv->get_schedule()->get_current_stop(), cnv->front()->get_pos().get_str());
				return;
			}
		}
	}
	logf("ERROR %s never %s within %d min\n", name, state, maxmin);
	failures++;
}

// --- running and checking -----------------------------------------------------------------------

struct watch_t {
	koord3d pos;
	sint64 since;       // calendar minute the convoy stopped at pos (outside a station)
	bool reported;
	int stops_done;
	uint8 last_stop;
	sint64 max_off_station;
	uint16 last_hold;
	int last_state;
	int couplings;
	koord3d last_claim;
	int holds;
	int claims;
	koord3d last_sec;
	sint64 sw_since;
	sint64 sw_max;
	int sw_max_kind;
	int follows;
	sint64 progress_at;
	std::string last_wait;
	int parks;          // times it pulled into a bay of a bus layover (baywatch on)
	bool parked;
	int stands;         // times it pulled into a stand bay (baywatch on)
	int waits;          // times it pulled into a waiting bay of a stand tile (baywatch on)
	int lanes;          // times it loaded in the lane at a stand tile (taken, or the other side; baywatch on)
	bool in_lane;
	int queues;         // times it waited queued in front of a layover, no bay free (baywatch on)
	bool in_queue;
	int standwaits;     // times it waited in its stand bay for a free layover bay (baywatch on)
	bool in_standwait;
	sint64 max_delay;   // the largest departure delay seen, minutes (buses: baywatch on, others: stops on)
};
static bool log_wait = false;
static bool log_events = true;
static bool log_stops = false;
static bool log_traffic = false;   // traffic on: a line per arrival (ARR), departure (DEP), coupling (CPL) and parting (PRT) of every convoy, with its id and line
static std::vector<int> stop_lines; // only these lines in the STOP log (empty: all)
static std::string watch_filter;
static bool watched(convoihandle_t c) { return watch_filter.empty()  ||  strstr(c->get_name(), watch_filter.c_str())!=NULL; }
// the STOP log: the lines of stopline and the convoys of watchonly
static bool stop_line_ok(convoihandle_t c) { if(  !watched( c )  ) return false; if(  stop_lines.empty()  ) return true; for(  size_t i=0;  i<stop_lines.size();  i++  ) if(  c->get_line().is_bound()  &&  c->get_line().get_id()==stop_lines[i]  ) return true; return false; }
static std::map<uint16, watch_t> watch;
static int report_after = 3; // calendar minutes standing outside a station before it is logged

static bool on_station(const koord3d &p)
{
	const grund_t *gr = W->lookup(p);
	if(  gr  &&  gr->get_halt().is_bound()  ) {
		return true;
	}
	// waiting at a platform signal right after the platform counts as in the station
	const signal_t *s = gr ? gr->find<signal_t>() : NULL;
	return s  &&  IS_P(s->get_desc());
}

static void cmd_res(int x0, int y0, int x1, int y1)
{
	for(  int y=y0;  y<=y1;  y++  ) {
		char row[1024];
		int n = sprintf(row, "%4d ", y);
		for(  int x=x0;  x<=x1  &&  n<1000;  x++  ) {
			const grund_t *gr = W->lookup_kartenboden(koord(x, y));
			const schiene_t *sch = gr ? (const schiene_t *)gr->get_weg(track_wt) : NULL;
			char c = ' ';
			if(  sch  ) {
				const convoihandle_t r = sch->get_reserved_convoi();
				c = r.is_bound() ? (char)('0' + r.get_id() % 10) : '.';
			}
			row[n++] = c;
		}
		row[n] = 0;
		logf("%s\n", row);
	}
}

// watchpassed X Y: the autoblock there; expect_passed X Y green|yellow OP N: how often it turned red from that
// aspect since (the head of a train went past it)
struct passed_watch_t { koord3d pos; int last; int count[3]; };
static vector_tpl<passed_watch_t> passed_watch;

static void cmd_watchpassed(int x, int y)
{
	grund_t *gr = ground( x, y );
	roadsign_t *rs = gr ? find_sign( gr ) : NULL;
	if(  !rs  ) {
		logf( "ERROR watchpassed %d,%d: no signal\n", x, y );
		failures++;
		return;
	}
	passed_watch_t w = { gr->get_pos(), rs->get_state(), { 0, 0, 0 } };
	FOR( vector_tpl<passed_watch_t>, &p, passed_watch ) {
		if(  p.pos==w.pos  ) {
			p = w;
			return;
		}
	}
	passed_watch.append( w );
}

static void cmd_expect_passed(int x, int y, const char *aspect, const char *op, int want)
{
	FOR( vector_tpl<passed_watch_t>, const &p, passed_watch ) {
		if(  p.pos.x==x  &&  p.pos.y==y  ) {
			const int got = p.count[ strcmp( aspect, "yellow" )==0 ? roadsign_t::naechste_rot : roadsign_t::gruen ];
			const bool ok = !strcmp( op, "==" ) ? got==want : !strcmp( op, ">=" ) ? got>=want : !strcmp( op, "<=" ) ? got<=want : false;
			logf( "%s expect_passed %d,%d %s %s %d: %d (green %d, yellow %d)\n", ok ? "ok" : "FAIL", x, y, aspect, op, want, got, p.count[roadsign_t::gruen], p.count[roadsign_t::naechste_rot] );
			failures += !ok;
			return;
		}
	}
	logf( "ERROR expect_passed %d,%d is not watched\n", x, y );
	failures++;
}

static void poll_aspects()
{
	FOR( vector_tpl<passed_watch_t>, &p, passed_watch ) {
		grund_t *gr = W->lookup( p.pos );
		roadsign_t *rs = gr ? find_sign( gr ) : NULL;
		if(  rs  &&  rs->get_state()!=p.last  ) {
			if(  rs->get_state()==roadsign_t::rot  ) {
				p.count[p.last]++;
			}
			p.last = rs->get_state();
		}
	}
	const sint64 now = W->get_calendar_minutes();
	FOR(vector_tpl<aspect_watch_t>, &a, aspect_watch) {
		grund_t *gr = W->lookup( a.pos );
		roadsign_t *rs = gr ? find_sign( gr ) : NULL;
		if(  rs  &&  rs->get_state()!=a.last  ) {
			const schiene_t *sch = (const schiene_t *)gr->get_weg( track_wt );
			convoihandle_t res = sch ? sch->get_reserved_convoi() : convoihandle_t();
			logf("  [%lld] ASPECT %s %s: %s -> %s (tile reserved by %s)\n", (long long)now, a.pos.get_2d().get_str(), rs->get_desc()->get_name(),
				aspect_name(a.last), aspect_name(rs->get_state()), res.is_bound() ? res->get_name() : "-");
			if(  res.is_bound()  ) {
				logf("      to %s\n", res->get_route()->back().get_str()); if(  res->get_line().is_bound()  ) logf("      line entry %s\n", res->get_line()->get_schedule()->entries[res->get_schedule()->get_current_stop()].pos.get_str());
			}
			a.last = rs->get_state();
		}
	}
}

// standwatch on: train minutes standing (not loading) per front tile, for standreport (where a change makes
// trains wait, on a real save)
static bool stand_watch = false;
static std::map<std::string, std::pair<int,int> > stand_minutes; // by tile: minutes, times a train began to stand there
static std::map<std::string, std::map<std::string, int> > stand_texts; // by tile: the wait texts trains began to stand with
static std::map<int, koord3d> stand_at;

static void stand_poll(convoihandle_t cnv, const koord3d &p, int st)
{
	if(  cnv->front()->get_waytype()!=track_wt  ) {
		return;
	}
	if(  cnv->get_akt_speed()==0  &&  st!=convoi_t::LOADING  &&  st!=convoi_t::COUPLED  &&  st!=convoi_t::UNCOUPLING  ) {
		std::pair<int,int> &m = stand_minutes[p.get_str()];
		m.first++;
		if(  stand_at.count( cnv.get_id() )==0  ||  stand_at[cnv.get_id()]!=p  ) {
			m.second++;
			cbuffer_t wb;
			cnv->append_wait_reason( wb );
			stand_texts[p.get_str()][wb.len() ? (const char *)wb : "-"]++;
		}
		stand_at[cnv.get_id()] = p;
	}
	else {
		stand_at.erase( cnv.get_id() );
	}
}

// standreport: every tile trains stood at (STAND x,y,z minutes times), then the totals and the stops done
static void cmd_stand_report()
{
	long long total = 0;
	for(  std::map<std::string, std::pair<int,int> >::const_iterator i=stand_minutes.begin();  i!=stand_minutes.end();  ++i  ) {
		std::string texts;
		const std::map<std::string, int> &t = stand_texts[i->first];
		for(  std::map<std::string, int>::const_iterator k=t.begin();  k!=t.end();  ++k  ) {
			char n[16];
			sprintf( n, " %dx ", k->second );
			texts += (texts.empty() ? "" : " |") + std::string( n ) + k->first;
		}
		logf("STAND %s %d %d%s%s\n", i->first.c_str(), i->second.first, i->second.second, texts.empty() ? "" : " :", texts.c_str());
		total += i->second.first;
	}
	long long rail_stops = 0, other_stops = 0;
	FOR(vector_tpl<convoihandle_t>, const c, W->convoys()) {
		if(  c->get_vehicle_count()>0  &&  watch.count( c.get_id() )  ) {
			(c->front()->get_waytype()==track_wt ? rail_stops : other_stops) += watch[c.get_id()].stops_done;
		}
	}
	logf("standreport: %lld train minutes standing on %d tiles; stops done: rail %lld, other %lld\n", total, (int)stand_minutes.size(), rail_stops, other_stops);
}

static void check(bool verbose)
{
	const sint64 now = W->get_calendar_minutes();
	poll_aspects();
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		if(  cnv->get_vehicle_count()==0  ||  cnv->in_depot()  ||  !watched(cnv)  ) continue;
		watch_t &w = watch[cnv.get_id()];
		const int st = cnv->get_state();
		if(  (st==convoi_t::COUPLED  ||  st==convoi_t::UNCOUPLING)  !=  (w.last_state==convoi_t::COUPLED  ||  w.last_state==convoi_t::UNCOUPLING)  ||  (st!=w.last_state  &&  (st==convoi_t::COUPLED  ||  st==convoi_t::UNCOUPLING))  ) {
			if(  st==convoi_t::COUPLED  ) w.couplings++;
			if(  log_events  ) logf("  [%lld] STATE %s %s -> %s at %s\n", (long long)now, cnv->get_name(), state_name(w.last_state), state_name(st), cnv->get_vehicle_count() ? cnv->front()->get_pos().get_str() : "-");
		}
		if(  log_traffic  &&  cnv->get_schedule()  &&  cnv->get_schedule()->get_count()>0  ) {
			static std::map<uint16, std::pair<int, koord3d> > was;   // entry, last station tile
			const bool joined = st==convoi_t::COUPLED;
			const convoihandle_t head = joined ? cnv->get_coupled_convoi() : cnv;
			const koord3d at = head.is_bound()  &&  head->get_vehicle_count() ? head->front()->get_pos() : cnv->front()->get_pos();
			const int entry = cnv->get_schedule()->get_current_stop();
			const int line = cnv->get_line().is_bound() ? (int)cnv->get_line().get_id() : -1;
			const bool before = was.count( cnv.get_id() )!=0;
			if(  joined  !=  (w.last_state==convoi_t::COUPLED)  ) logf("%s %lld id %d line %d entry %d at %s with %d\n", joined ? "CPL" : "PRT", (long long)now, (int)cnv.get_id(), line, entry, at.get_str(), joined  &&  head.is_bound() ? (int)head.get_id() : -1);
			if(  !joined  &&  st==convoi_t::LOADING  &&  w.last_state!=convoi_t::LOADING  &&  w.last_state!=convoi_t::COUPLED  ) logf("ARR %lld id %d line %d entry %d at %s\n", (long long)now, (int)cnv.get_id(), line, entry, at.get_str());
			if(  before  &&  was[cnv.get_id()].first!=entry  ) logf("DEP %lld id %d line %d entry %d at %s delay %d%s\n", (long long)now, (int)cnv.get_id(), line, was[cnv.get_id()].first, was[cnv.get_id()].second.get_str(), (int)cnv->get_departure_delay(), joined ? " joined" : "");
			was[cnv.get_id()] = std::make_pair( entry, at );
		}
		w.last_state = st;
		if(  st==convoi_t::COUPLED  ||  st==convoi_t::UNCOUPLING  ) {
			if(  cnv->get_schedule()  &&  w.last_stop!=cnv->get_schedule()->get_current_stop()  ) {
				w.last_stop = cnv->get_schedule()->get_current_stop();
				char at[32];
				strcpy( at, cnv->get_coupled_convoi().is_bound()  &&  cnv->get_coupled_convoi()->get_vehicle_count() ? cnv->get_coupled_convoi()->front()->get_pos().get_str() : "-" );
				if(  log_stops  &&  stop_line_ok(cnv)  ) logf("  [%lld] STOP (joined) %s, pair at %s -> entry %d%s\n", (long long)W->get_calendar_minutes(), cnv->get_name(), at, (int)w.last_stop, cnv->is_waypoint( cnv->get_schedule()->get_current_entry().pos ) ? " (waypoint)" : "");
			}
			continue;
		}
		const koord3d p = cnv->front()->get_pos();
		if(  stand_watch  ) {
			stand_poll( cnv, p, st );
		}
		{ static std::map<int,int> ms; const int m = cnv->has_missed_slot() ? 1 : 0; if(  ms[cnv.get_id()] != m  ) { ms[cnv.get_id()] = m; logf("  [%lld] MISSED %s %s entry %d delay=%d ahead=%d\n", (long long)now, cnv->get_name(), m ? "on" : "off", cnv->get_schedule() ? (int)cnv->get_schedule()->get_current_stop() : -1, (int)cnv->get_departure_delay(), cnv->get_line().is_bound() ? (int)cnv->get_line()->count_earlier_waiting( cnv ) : -1); } }
		if(  log_wait  ) {
			cbuffer_t wb;
			cnv->append_wait_reason( wb );
			std::string wt = (const char *)wb;
			if(  wt!=w.last_wait  ) {
				halthandle_t hh = haltestelle_t::get_halt( p, PL );
				logf("  [%lld] WAITTXT %s %s at %s (%s) loading %d%%: %s\n", (long long)now, cnv->get_name(), state_name(st), p.get_str(), hh.is_bound() ? hh->get_name() : "-", cnv->get_loading_level(), wt.empty() ? "(none)" : wt.c_str());
				w.last_wait = wt;
			}
		}
		if(  cnv->get_schedule()  &&  w.last_stop!=cnv->get_schedule()->get_current_stop()  ) {
			w.last_stop = cnv->get_schedule()->get_current_stop();
			w.stops_done++;
			w.progress_at = now;
			if(  log_stops  &&  cnv->front()->get_waytype()!=road_wt  &&  cnv->get_departure_delay() > w.max_delay  ) {
				// (buses: with baywatch)
				w.max_delay = cnv->get_departure_delay();
			}
			if(  log_stops  &&  stop_line_ok(cnv)  ) logf("  [%lld] STOP %s at %s -> entry %d%s delay=%d\n", (long long)now, cnv->get_name(), p.get_str(), (int)w.last_stop, cnv->is_waypoint( cnv->get_schedule()->get_current_entry().pos ) ? " (waypoint)" : "", (int)cnv->get_departure_delay());
		}
		// PR #1 waiting for a passing train, and PR #4 claims
		const convoihandle_t hold = cnv->get_passing_hold_for();
		if(  hold.get_id()!=w.last_hold  ) {
			if(  hold.is_bound()  ) {
				w.holds++;
				if(  log_events  ) logf("  [%lld] HOLD %s at %s waits for %s to pass\n", (long long)now, cnv->get_name(), p.get_str(), hold->get_name());
			}
			w.last_hold = hold.get_id();
		}
		const koord3d claim = HAS_CLAIM(cnv) ? CLAIM_B(cnv) : koord3d::invalid;
		if(  claim!=w.last_claim  ) {
			if(  claim!=koord3d::invalid  &&  w.last_claim==koord3d::invalid  ) {
				w.claims++;
				if(  log_events  ) logf("  [%lld] CLAIM %s at %s\n", (long long)now, cnv->get_name(), p.get_str());
			}
			w.last_claim = claim;
		}
		if(  SWAIT(cnv)!=0  &&  cnv->get_akt_speed()==0  ) {
			if(  w.sw_since<=0  ) w.sw_since = now;
			if(  now-w.sw_since > w.sw_max  ) { w.sw_max = now-w.sw_since; w.sw_max_kind = SWAIT(cnv); }
		}
		else w.sw_since = 0;
		// block posts: entering a single-track section, and with whom
		if(  cnv->get_section_to()!=w.last_sec  ) {
			if(  cnv->in_section()  ) {
				char others[512] = "";
				int same = 0;
				FOR(vector_tpl<convoihandle_t>, const o, W->convoys()) {
					if(  o!=cnv  &&  o->in_section()  &&  (o->get_section_to()==cnv->get_section_to()  ||  o->get_section_from()==cnv->get_section_to())  ) {
						if(  strlen(others)<400  ) { strcat( others, " " ); strcat( others, o->get_name() ); strcat( others, o->get_section_to()==cnv->get_section_to() ? "(same)" : "(opp)" ); }
						same += o->get_section_to()==cnv->get_section_to()  &&  o->get_section_from()==cnv->get_section_from();
					}
				}
				if(  same>0  ) w.follows++;
				if(  log_events  ) { char f[32], t[32]; strcpy( f, cnv->get_section_from().get_str() ); strcpy( t, cnv->get_section_to().get_str() ); logf("  [%lld] SECTION %s %s -> %s%s%s\n", (long long)now, cnv->get_name(), f, t, others[0] ? " with" : "", others); }
			}
			w.last_sec = cnv->get_section_to();
		}
		const bool standing = cnv->get_akt_speed()==0;
		if(  standing  &&  !on_station(p)  &&  st!=convoi_t::LOADING  ) {
			if(  w.pos!=p  ) {
				w.pos = p;
				w.since = now;
				w.reported = false;
			}
			const sint64 stood = now - w.since;
			if(  stood > w.max_off_station  ) {
				w.max_off_station = stood;
			}
			if(  stood >= report_after  &&  !w.reported  ) {
				w.reported = true;
				logf("  [%lld] OFF-STATION %s stands at %s state %s section_wait %d\n", (long long)now, cnv->get_name(), p.get_str(), state_name(st), SWAIT(cnv));
			}
		}
		else {
			w.pos = koord3d::invalid;
		}
		if(  verbose  ) {
			char to[32], entry[32];
			strcpy( to, cnv->get_route()->empty() ? "-" : cnv->get_route()->back().get_str() );
			strcpy( entry, cnv->get_schedule() ? cnv->get_schedule()->get_current_entry().pos.get_str() : "-" );
			logf("  [%lld] %-24s %-14s at %-12s %3d km/h stop %d/%d entry %-12s route->%-12s claim %s sw %d since %lld\n", (long long)now, cnv->get_name(), state_name(st), p.get_str(),
				speed_to_kmh(cnv->get_akt_speed()), cnv->get_schedule() ? cnv->get_schedule()->get_current_stop() : -1,
				cnv->get_schedule() ? cnv->get_schedule()->get_count() : 0, entry, to,
				HAS_CLAIM(cnv) ? CLAIM_B(cnv).get_str() : "-", SWAIT(cnv), (long long)(SWAIT(cnv) ? (sint64)(W->get_ticks()-cnv->get_section_wait_since())*W->get_settings().get_minutes_per_month()/W->ticks_per_world_month : -1));
		}
	}
}

// bus layover trace: one line per change of a road convoy's state, position or bay
static bool bay_watch = false;
static int bay_errors = 0;
static std::map<int, std::string> bay_last;
static std::string bay_sig(convoihandle_t cnv)
{
	char b[256];
	const char *ph = cnv->is_parked_in_bay() ? "PARKED" : cnv->is_queued_for_bay() ? "QUEUED" : cnv->get_layover_pos()!=koord3d::invalid ? "APPROACH" : "-";
	sprintf( b, "%s pos=%d,%d dir=%d entry=%d bay=%s", state_name(cnv->get_state()), cnv->front()->get_pos().x, cnv->front()->get_pos().y, (int)cnv->front()->get_direction(),
		cnv->get_schedule() ? (int)cnv->get_schedule()->get_current_stop() : -1, ph );
	std::string s = b;
	if(  cnv->get_layover_pos()!=koord3d::invalid  ) {
		sprintf( b, "@%d,%d#%d", cnv->get_layover_pos().x, cnv->get_layover_pos().y, (int)cnv->get_layover_bay() );
		s += b;
		if(  cnv->get_layover_tiles().get_count()>1  ) {
			// a bay of several tiles in a row (a bus longer than a tile)
			sprintf( b, "+%d", (int)cnv->get_layover_tiles().get_count()-1 );
			s += b;
		}
	}
	if(  cnv->is_parked_in_bay()  ) {
		// where its vehicles stand
		s += " veh=";
		for(  uint8 i=0;  i<cnv->get_vehicle_count();  i++  ) {
			sprintf( b, "%s%d,%d", i ? ";" : "", cnv->get_vehikel(i)->get_pos().x, cnv->get_vehikel(i)->get_pos().y );
			s += b;
		}
	}
	return s;
}
// parks per convoy and front tile ("x,y"), for expect_parkedat
static std::map<int, std::map<std::string, int> > bay_parked_at;
// the bay each convoy was last seen parked in (stand bays: one count per park)
static std::map<int, std::string> bay_last_role;
static void bay_poll()
{
	std::map<std::string, int> parked;
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		if(  cnv->get_vehicle_count()==0  ||  cnv->front()->get_waytype()!=road_wt  ||  !watched(cnv)  ) continue;   // watchonly: only those
		const std::string s = bay_sig(cnv);
		if(  bay_last[cnv.get_id()] != s  ) {
			bay_last[cnv.get_id()] = s;
			logf("  [%lld] BAY %s %s\n", (long long)W->get_calendar_minutes(), cnv->get_name(), s.c_str());
		}
		watch_t &w = watch[cnv.get_id()];
		if(  cnv->is_parked_in_bay()  &&  !w.parked  ) {
			w.parks++;
			char k[32];
			sprintf( k, "%d,%d", cnv->get_layover_pos().x, cnv->get_layover_pos().y );
			bay_parked_at[cnv.get_id()][k]++;
		}
		w.parked = cnv->is_parked_in_bay();
		// fork, stand bays: which bay, and whether it is the right one
		{
			const grund_t *at = W->lookup( cnv->front()->get_pos() );
			const bool stand_tile = convoi_t::has_stand_bay( at );
			if(  cnv->is_parked_in_bay()  &&  convoi_t::get_layover_kind( at )  ) {
				const uint8 role = convoi_t::get_bay_role( W->lookup( cnv->get_layover_pos() ), cnv->get_layover_bay() );
				uint8 need = cnv->get_needed_bay_role( cnv->front()->get_pos() );
				{
					// parked and already done with its stop (loaded and left within one poll): the stop is the entry before
					const schedule_t *sc = cnv->get_schedule();
					if(  sc  &&  sc->get_count()  &&  sc->get_current_entry().pos!=cnv->get_layover_pos()  ) {
						const schedule_entry_t &pe = sc->entries[ (sc->get_current_stop() + sc->get_count() - 1) % sc->get_count() ];
						if(  pe.pos==cnv->get_layover_pos()  &&  convoi_t::has_stand_bay( at )  ) {
							need = pe.stop_type==schedule_entry_t::hold ? (uint8)convoi_t::BAY_WAIT : (uint8)convoi_t::BAY_STAND;
						}
					}
				}
				char k[64];
				sprintf( k, "%d,%d#%d", cnv->get_layover_pos().x, cnv->get_layover_pos().y, (int)cnv->get_layover_bay() );
				if(  bay_last_role[cnv.get_id()] != k  ) {
					bay_last_role[cnv.get_id()] = k;
					if(  role==convoi_t::BAY_STAND  ) w.stands++;
					else if(  stand_tile  ) w.waits++;
					if(  role!=need  ) { logf("  [%lld] BAY-ERROR %s in a %s bay at %s for a %s entry\n", (long long)W->get_calendar_minutes(), cnv->get_name(), role==convoi_t::BAY_STAND ? "stand" : "waiting", k, need==convoi_t::BAY_STAND ? "stand" : "Hold"); bay_errors++; failures++; }
					if(  role==convoi_t::BAY_STAND  &&  convoi_t::get_stand_bay( at, cnv->front()->get_direction() )!=(sint8)cnv->get_layover_bay()  ) { logf("  [%lld] BAY-ERROR %s in the stand bay of the other side at %s\n", (long long)W->get_calendar_minutes(), cnv->get_name(), k); bay_errors++; failures++; }
					const schedule_t *sch = cnv->get_schedule();
					const uint8 prev = sch  &&  sch->get_count() ? (uint8)((sch->get_current_stop() + sch->get_count() - 1) % sch->get_count()) : 0;
					// (its stop: the current entry, or the one before when it loaded and is about to leave)
					if(  role==convoi_t::BAY_STAND  &&  sch  &&  sch->get_current_entry().pos!=cnv->get_layover_pos()  &&  sch->entries[prev].pos!=cnv->get_layover_pos()  ) { logf("  [%lld] BAY-ERROR %s in a stand bay at %s, not at its stop\n", (long long)W->get_calendar_minutes(), cnv->get_name(), k); bay_errors++; failures++; }
				}
			}
			else {
				bay_last_role[cnv.get_id()] = "";
			}
			const bool lane = cnv->get_state()==convoi_t::LOADING  &&  !cnv->is_parked_in_bay()  &&  stand_tile  &&  cnv->get_needed_bay_role( cnv->front()->get_pos() )==convoi_t::BAY_STAND;
			if(  lane  &&  !w.in_lane  ) {
				w.lanes++;
				logf("  [%lld] BAY-LANE %s loads in the lane at %d,%d\n", (long long)W->get_calendar_minutes(), cnv->get_name(), cnv->front()->get_pos().x, cnv->front()->get_pos().y);
			}
			w.in_lane = lane;
			const bool queued = cnv->is_queued_for_bay()  &&  cnv->is_waiting();
			if(  queued  &&  !w.in_queue  ) {
				w.queues++;
				logf("  [%lld] BAY-QUEUE %s waits in front of the layover at %d,%d\n", (long long)W->get_calendar_minutes(), cnv->get_name(), cnv->front()->get_pos().x, cnv->front()->get_pos().y);
			}
			w.in_queue = queued;
			const bool standwait = cnv->is_waiting_in_stand()  &&  cnv->is_waiting();
			if(  standwait  &&  !w.in_standwait  ) {
				w.standwaits++;
				logf("  [%lld] BAY-STANDWAIT %s waits in its stand at %d,%d for a layover bay\n", (long long)W->get_calendar_minutes(), cnv->get_name(), cnv->front()->get_pos().x, cnv->front()->get_pos().y);
			}
			w.in_standwait = standwait;
			if(  cnv->get_departure_delay() > w.max_delay  ) {
				w.max_delay = cnv->get_departure_delay();
			}
		}
		if(  cnv->is_parked_in_bay()  ) {
			// every tile of its bay (several for a bus longer than a tile)
			vector_tpl<koord3d> tiles( cnv->get_layover_tiles() );
			tiles.append_unique( cnv->get_layover_pos() );
			FOR(vector_tpl<koord3d>, const p, tiles) {
				char k[64];
				sprintf( k, "%d,%d,%d#%d", p.x, p.y, p.z, (int)cnv->get_layover_bay() );
				if(  parked.count(k)  ) { logf("  [%lld] BAY-ERROR two convoys parked in bay %s\n", (long long)W->get_calendar_minutes(), k); bay_errors++; failures++; }
				parked[k] = 1;
			}
			if(  cnv->front()->get_pos()!=cnv->get_layover_pos()  ) { logf("  [%lld] BAY-ERROR %s parked away from its bay\n", (long long)W->get_calendar_minutes(), cnv->get_name()); bay_errors++; failures++; }
			// a bus longer than a tile stands on the tiles of its bay only (a shorter one heading north or west
			// may have its rear on the tile before, as since the bays came)
			for(  uint8 i=0;  tiles.get_count()>1  &&  i<cnv->get_vehicle_count();  i++  ) {
				if(  !tiles.is_contained( cnv->get_vehikel(i)->get_pos() )  ) {
					logf("  [%lld] BAY-ERROR %s vehicle %d at %s is off its bay\n", (long long)W->get_calendar_minutes(), cnv->get_name(), (int)i, cnv->get_vehikel(i)->get_pos().get_str());
					bay_errors++;
					failures++;
				}
			}
		}
	}
}

static void cmd_bays()
{
	logf("bays at %lld:\n", (long long)W->get_calendar_minutes());
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		if(  cnv->get_vehicle_count()==0  ||  cnv->front()->get_waytype()!=road_wt  ) continue;
		cbuffer_t wb;
		cnv->append_wait_reason( wb );
		logf("  %-20s %s %s\n", cnv->get_name(), bay_sig(cnv).c_str(), wb.get_str());
	}
	logf("  bay errors so far: %d\n", bay_errors);
}

// jumpwatch on: rail trains that move other than by driving while they keep their direction (turning back they are
// laid out anew). Ahead: the front three tiles or more on in one step. Back: behind where it was.
// Hole: a tile between two vehicles that the train has not reserved (another train could take it).
struct jump_watch_t { koord3d pos; uint8 steps; ribi_t::ribi dir; bool in_depot; };
static bool jump_watch = false;
static std::map<uint16, jump_watch_t> jump_last;
static std::map<uint16, int> jump_hole;
static int jumps_ahead = 0, jumps_back = 0, jumps_hole = 0;

static void jump_poll()
{
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		if(  cnv->get_vehicle_count()==0  ||  cnv->is_coupled()  ||  cnv->front()->get_waytype()!=track_wt  ) {
			continue;
		}
		const vehicle_t *v = cnv->front();
		const jump_watch_t now = { v->get_pos(), v->get_steps(), v->get_direction(), cnv->in_depot()  ||  cnv->get_state()==convoi_t::LEAVING_DEPOT };
		std::map<uint16, jump_watch_t>::iterator i = jump_last.find( cnv.get_id() );
		if(  i!=jump_last.end()  &&  !now.in_depot  &&  !i->second.in_depot  &&  (ribi_t::backward( i->second.dir ) & now.dir)==0  ) {
			const jump_watch_t &old = i->second;
			const int dx = now.pos.x-old.pos.x, dy = now.pos.y-old.pos.y;
			int ahead = 0;
			if(  old.dir & ribi_t::east  ) ahead += dx;
			if(  old.dir & ribi_t::west  ) ahead -= dx;
			if(  old.dir & ribi_t::south  ) ahead += dy;
			if(  old.dir & ribi_t::north  ) ahead -= dy;
			const bool back = ahead < 0  ||  (now.pos==old.pos  &&  now.dir==old.dir  &&  now.steps<old.steps);
			if(  back  ||  abs( dx )+abs( dy ) >= 3  ) {
				(back ? jumps_back : jumps_ahead)++;
				const std::string from = old.pos.get_str();
				logf( "  [%lld] JUMP %s %s: %s step %d -> %s step %d (%s)\n", (long long)W->get_calendar_minutes(), back ? "back" : "ahead", cnv->get_name(),
					from.c_str(), (int)old.steps, now.pos.get_str(), (int)now.steps, state_name( cnv->get_state() ) );
			}
		}
		jump_last[cnv.get_id()] = now;
		// the tiles the route has between the vehicles
		bool hole = false;
		const route_t *r = cnv->get_route();
		for(  uint8 k=0;  !now.in_depot  &&  !hole  &&  k+1<cnv->get_vehicle_count();  k++  ) {
			const uint32 a = cnv->get_vehikel( k )->get_route_index(), b = cnv->get_vehikel( k+1 )->get_route_index();
			if(  b>0  &&  a>b  &&  a<=r->get_count()  &&  r->at(a-1)==cnv->get_vehikel( k )->get_pos()  &&  r->at(b-1)==cnv->get_vehikel( k+1 )->get_pos()  ) {
				for(  uint32 t=b;  t+1<a  &&  !hole;  t++  ) {
					const grund_t *gr = W->lookup( r->at(t) );
					const schiene_t *sch = gr ? (const schiene_t *)gr->get_weg( track_wt ) : NULL;
					hole = sch  &&  sch->get_reserved_convoi()!=cnv;
				}
			}
		}
		if(  hole  &&  !jump_hole[cnv.get_id()]  ) {
			jumps_hole++;
			logf( "  [%lld] JUMP hole %s at %s (%s)\n", (long long)W->get_calendar_minutes(), cnv->get_name(), now.pos.get_str(), state_name( cnv->get_state() ) );
		}
		jump_hole[cnv.get_id()] = hole;
	}
}

static bool compare(sint64 value, const char *op, sint64 limit);

static void cmd_expect_jumps(const char *kind, const char *op, int want)
{
	const int got = !strcmp( kind, "ahead" ) ? jumps_ahead : !strcmp( kind, "back" ) ? jumps_back : jumps_hole;
	const bool ok = compare( got, op, want );
	logf( "%s expect_jumps %s %s %d: %d\n", ok ? "ok" : "FAIL", kind, op, want, got );
	if(  !ok  ) {
		failures++;
	}
}

static void cmd_run(int minutes, int verbose_every)
{
	const sint64 start = W->get_calendar_minutes();
	sint64 last = start, last_verbose = start;
	const sint64 end = start + minutes;
	while(  W->get_calendar_minutes() < end  ) {
		W->sync_step( 100, true, false );
		set_random_mode( STEP_RANDOM );
		W->step();
		clear_random_mode( STEP_RANDOM );
		poll_aspects();
		if(  bay_watch  ) bay_poll();
		if(  jump_watch  ) jump_poll();
		const sint64 now = W->get_calendar_minutes();
		if(  now != last  ) {
			last = now;
			const bool verbose = verbose_every > 0  &&  now - last_verbose >= verbose_every;
			if(  verbose  ) {
				last_verbose = now;
			}
			check( verbose );
		}
	}
	logf("run %d min done at calendar minute %lld\n", minutes, (long long)W->get_calendar_minutes());
}

static void diag_tile(const koord3d &pos, char *buf)
{
	grund_t *gr = W->lookup(pos);
	buf[0] = 0;
	if(  !gr  ) { strcpy(buf, "NOGROUND"); return; }
	const schiene_t *sch = (const schiene_t *)gr->get_weg(track_wt);
	if(  sch  ) {
		convoihandle_t r = sch->get_reserved_convoi();
		if(  r.is_bound()  ) sprintf(buf+strlen(buf), " res=%d", r->self.get_id());
		sprintf(buf+strlen(buf), " ribi=%d mask=%d", sch->get_ribi_unmasked(), sch->get_ribi_maske());
	}
	if(  gr->get_halt().is_bound()  ) sprintf(buf+strlen(buf), " halt=%s", gr->get_halt()->get_name());
	roadsign_t *rs = gr->find<signal_t>();
	if(  !rs  ) rs = gr->find<roadsign_t>();
	if(  rs  ) {
		char d[8] = "";
		if(  sign_applies(rs, ribi_t::north)  ) strcat(d, "N");
		if(  sign_applies(rs, ribi_t::south)  ) strcat(d, "S");
		if(  sign_applies(rs, ribi_t::east)  ) strcat(d, "E");
		if(  sign_applies(rs, ribi_t::west)  ) strcat(d, "W");
		sprintf(buf+strlen(buf), " SIGN %s applies %s dir %d blockpost %d", rs->get_desc()->get_name(), d, rs->get_dir(), (int)IS_H(rs->get_desc()));
	}
}

static void cmd_diag(const char *name)
{
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		if(  (!strstr(cnv->get_name(), name)  &&  atoi(name)!=(int)cnv.get_id())  ||  cnv->get_vehicle_count()==0  ) continue;
		char a[32], b[32], c[32], d[32], e[32];
		strcpy(a, cnv->get_section_from().get_str()); strcpy(b, cnv->get_section_to().get_str());
		strcpy(c, cnv->get_section_wait_boundary().get_str()); strcpy(d, cnv->get_section_wait_from().get_str()); strcpy(e, cnv->get_section_wait_tile().get_str());
		logf("DIAG %s id %d state %s front %s rear %s\n", cnv->get_name(), cnv.get_id(), state_name(cnv->get_state()), cnv->front()->get_pos().get_str(), cnv->back()->get_pos().get_str());
		{ cbuffer_t wb; cnv->append_wait_reason( wb ); logf("  waittext: %s\n", (const char *)wb); }
		logf("  section %s -> %s ; wait %d boundary %s from %s tile %s ; since %u now %u\n", a, b, (int)cnv->get_section_wait(), c, d, e, cnv->get_section_wait_since(), W->get_ticks());
		logf("  claim %s stops %d ; claim path:", cnv->has_claim() ? cnv->get_claim_boundary().get_str() : "-", (int)cnv->get_claim_stops());
		FOR(vector_tpl<koord3d>, const &k, cnv->get_claim_path()) logf(" %s", k.get_str());
		logf("\n");
		if(  cnv->get_schedule()  ) {
			const schedule_t *sch = cnv->get_schedule();
			logf("  schedule current %d:", sch->get_current_stop());
			for(  uint8 i=0;  i<sch->get_count();  i++  ) {
				halthandle_t h = haltestelle_t::get_halt(sch->entries[i].pos, cnv->get_owner());
				logf(" [%d %s %s]", i, sch->entries[i].pos.get_str(), h.is_bound() ? h->get_name() : "wp");
			}
			logf("\n");
		}
		const route_t *r = cnv->get_route();
		logf("  route %d tiles, next_stop_index %d\n", (int)r->get_count(), (int)cnv->get_next_stop_index());
		for(  uint32 i=0;  i<r->get_count();  i++  ) {
			char buf[512];
			diag_tile(r->at(i), buf);
			logf("   %4d %s%s\n", (int)i, r->at(i).get_str(), buf);
		}
	}
}

static void cmd_tiles(int x0, int y0, int x1, int y1)
{
	for(  int y=y0;  y<=y1;  y++  ) for(  int x=x0;  x<=x1;  x++  ) {
		const planquadrat_t *pl = W->access(koord(x, y));
		if(  !pl  ) continue;
		for(  uint8 bi=0;  bi<pl->get_boden_count();  bi++  ) {
			grund_t *gr = pl->get_boden_bei(bi);
			if(  !gr  ||  !gr->get_weg(track_wt)  ) continue;
			char buf[512];
			diag_tile(gr->get_pos(), buf);
			logf("  %s%s\n", gr->get_pos().get_str(), buf);
		}
	}
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		for(  uint8 i=0;  i<cnv->get_vehicle_count();  i++  ) {
			koord3d p = cnv->get_vehikel(i)->get_pos();
			if(  p.x>=x0 && p.x<=x1 && p.y>=y0 && p.y<=y1  ) {
				char nm[16]; sprintf(nm, "%d", cnv.get_id());
				logf("NEAR convoy %d vehicles %d\n", cnv.get_id(), cnv->get_vehicle_count());
				cmd_diag(nm);
				break;
			}
		}
	}
}

// rail convoys whose front has not moved since the previous call (first call only records)
static int last_stuck = -1; // count of the last call, for expect_stuck_max
static void cmd_stuck()
{
	static std::map<int,std::string> last;
	std::map<int,std::string> now;
	int n = 0;
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		if(  cnv->get_vehicle_count()==0  ||  cnv->front()->get_waytype()!=track_wt  ||  cnv->in_depot()  ||  !watched(cnv)  ) continue;
		const grund_t *gr = W->lookup( cnv->front()->get_pos() );
		const char *sign = "";
		if(  gr  &&  gr->find<signal_t>()  ) sign = gr->find<signal_t>()->get_desc()->is_choose_sign() ? " ON-CHOOSE" : " on-signal";
		char buf[256];
		sprintf( buf, "%s %s%s", cnv->front()->get_pos().get_str(), state_name(cnv->get_state()), sign );
		now[cnv.get_id()] = buf;
		if(  last.count(cnv.get_id())  &&  last[cnv.get_id()]==now[cnv.get_id()]  &&  cnv->get_state()!=convoi_t::LOADING  ) {
			logf("STUCK %d %s : %s\n", cnv.get_id(), buf, cnv->get_name());
			n++;
		}
	}
	logf("stuck: %d\n", n);
	last_stuck = n;
	last = now;
}

static void cmd_route(const char *name)
{
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		if(  strstr(cnv->get_name(), name)  ) {
			const route_t *r = cnv->get_route();
			logf("route of %s (%d tiles):", cnv->get_name(), (int)r->get_count());
			for(  uint32 i=0;  i<r->get_count();  i++  ) {
				logf(" %d,%d", r->at(i).x, r->at(i).y);
			}
			logf("\n");
		}
	}
}

static void cmd_run_until_claim(int maxmin)
{
	const sint64 end = W->get_calendar_minutes() + maxmin;
	while(  W->get_calendar_minutes() < end  ) {
		W->sync_step( 100, true, false );
		set_random_mode( STEP_RANDOM );
		W->step();
		clear_random_mode( STEP_RANDOM );
		poll_aspects();
		FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
			if(  cnv->get_vehicle_count()>0  &&  HAS_CLAIM(cnv)  &&  cnv->get_state()==convoi_t::DRIVING  &&  !on_station(cnv->front()->get_pos())  ) {
				logf("claim held mid-section by %s at %s, calendar minute %lld\n", cnv->get_name(), cnv->front()->get_pos().get_str(), (long long)W->get_calendar_minutes());
				return;
			}
		}
	}
	logf("ERROR no claim mid-section within %d min\n", maxmin);
	failures++;
}

static void cmd_summary()
{
	logf("summary:\n");
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		if(  !watched(cnv)  ) continue;
		watch_t &w = watch[cnv.get_id()];
		logf("  %-24s state %-14s stops passed %4d longest stand outside a station %lld min, held %d, claims %d, coupled %d, follows %d, last stop %lld min ago, longest section wait %lld (kind %d)\n", cnv->get_name(), state_name(cnv->get_state()), w.stops_done, (long long)w.max_off_station, w.holds, w.claims, w.couplings, w.follows, (long long)(W->get_calendar_minutes()-w.progress_at), (long long)w.sw_max, w.sw_max_kind);
	}
}

// roads X0 Y0 X1 Y1: every road tile in the box (height, connections N E S W, stop, bridge or tunnel, sign), then
// the stops, town buildings and markers in it; a grid with '#' road, '=' road stop, 'o' dead end, 'H' town building
static void cmd_roads(int x0, int y0, int x1, int y1)
{
	logf("roads %d,%d - %d,%d\n", x0, y0, x1, y1);
	logf("     ");
	for(  int x=x0;  x<=x1;  x++  ) logf("%d", (x % 10 + 10) % 10);
	logf("\n");
	for(  int y=y0;  y<=y1;  y++  ) {
		char row[1024];
		int n = sprintf(row, "%4d ", y);
		for(  int x=x0;  x<=x1  &&  n<1000;  x++  ) {
			const grund_t *gr = W->lookup_kartenboden(koord(x, y));
			char c = ' ';
			if(  gr  ) {
				const weg_t *w = gr->get_weg(road_wt);
				const gebaeude_t *gb = gr->find<gebaeude_t>();
				if(  w  ) {
					const ribi_t::ribi r = w->get_ribi_unmasked();
					c = gr->get_halt().is_bound() ? '=' : ribi_t::is_single(r)  ||  r == 0 ? 'o' : '#';
				}
				else if(  gr->get_halt().is_bound()  ) c = '=';
				else if(  gb  &&  gb->get_stadt()  ) c = 'H';
				else if(  gb  ) c = 'b';
				else if(  gr->get_weg(track_wt)  ) c = 'r';
				else if(  gr->get_typ()==grund_t::wasser  ) c = '~';
				else c = '.';
			}
			row[n++] = c;
		}
		row[n] = 0;
		logf("%s\n", row);
	}
	for(  int y=y0;  y<=y1;  y++  ) for(  int x=x0;  x<=x1;  x++  ) {
		const planquadrat_t *pl = W->access(koord(x, y));
		if(  !pl  ) continue;
		for(  uint8 bi=0;  bi<pl->get_boden_count();  bi++  ) {
			const grund_t *gr = pl->get_boden_bei(bi);
			const weg_t *w = gr ? gr->get_weg(road_wt) : NULL;
			if(  !w  ) continue;
			const ribi_t::ribi r = w->get_ribi_unmasked();
			char dirs[8] = "";
			if(  r & ribi_t::north  ) strcat(dirs, "N");
			if(  r & ribi_t::east  ) strcat(dirs, "E");
			if(  r & ribi_t::south  ) strcat(dirs, "S");
			if(  r & ribi_t::west  ) strcat(dirs, "W");
			std::string extra;
			if(  gr->get_halt().is_bound()  ) extra += std::string(" stop ") + std::to_string(gr->get_halt().get_id()) + " \"" + gr->get_halt()->get_name() + "\"";
			if(  gr->ist_bruecke()  ) extra += " bridge";
			if(  gr->ist_tunnel()  ) extra += " tunnel";
			if(  gr->get_weg_hang()  ) extra += " slope";
			if(  const roadsign_t *rs = gr->find<roadsign_t>()  ) extra += std::string(" sign ") + rs->get_desc()->get_name();
			if(  w->get_ribi_maske()  ) {
				// a one-way or no-entry sign: the masked directions (weg_t::get_ribi_maske)
				extra += " mask ";
				const ribi_t::ribi m = w->get_ribi_maske();
				if(  m & ribi_t::north  ) extra += "N";
				if(  m & ribi_t::east  ) extra += "E";
				if(  m & ribi_t::south  ) extra += "S";
				if(  m & ribi_t::west  ) extra += "W";
			}
			if(  gr->get_text()  &&  !gr->get_halt().is_bound()  ) extra += std::string(" text \"") + gr->get_text() + "\"";
			logf("  road %d,%d,%d %s%s%s owner %d %s\n", x, y, gr->get_hoehe(), dirs[0] ? dirs : "-", ribi_t::is_single(r) ? " (dead end)" : "", extra.c_str(),
				w->get_owner() ? w->get_owner()->get_player_nr() : -1, w->get_desc()->get_name());
		}
	}
	vector_tpl<halthandle_t> seen;
	vector_tpl<const stadt_t*> towns;
	for(  int y=y0;  y<=y1;  y++  ) for(  int x=x0;  x<=x1;  x++  ) {
		const grund_t *gr = W->lookup_kartenboden(koord(x, y));
		if(  !gr  ) continue;
		const halthandle_t h = gr->get_halt();
		if(  h.is_bound()  &&  !seen.is_contained( h )  ) {
			seen.append( h );
			logf("  stop %d \"%s\" basis %s tiles %u\n", h.get_id(), h->get_name(), h->get_basis_pos().get_str(), h->get_tiles().get_count());
		}
		const gebaeude_t *gb = gr->find<gebaeude_t>();
		if(  gb  &&  gb->get_stadt()  &&  gb->get_tile()->get_offset() == koord(0, 0)  ) {
			logf("  building %d,%d %s of %s%s%s (%s)\n", x, y, gb->is_village_hall() ? "village hall" : gb->is_townhall() ? "town hall" : "house",
				gb->get_stadt()->get_name(), gb->get_village() ? ", village " : "", gb->get_village() ? gb->get_stadt()->get_village_display_name( gb->get_village() ) : "",
				gb->get_tile()->get_desc()->get_name());
			towns.append_unique( gb->get_stadt() );
		}
		else if(  gb  &&  gb->get_tile()->get_offset() == koord(0, 0)  &&  !h.is_bound()  ) {
			logf("  building %d,%d %s (no town)\n", x, y, gb->get_tile()->get_desc()->get_name());
		}
		if(  const label_t *l = gr->find<label_t>()  ) {
			(void)l;
			logf("  marker %d,%d \"%s\"\n", x, y, gr->get_text() ? gr->get_text() : "");
		}
	}
	FOR(weighted_vector_tpl<stadt_t*>, const s, W->get_cities()) {
		const koord p = s->get_pos();
		if(  p.x >= x0 - 40  &&  p.x <= x1 + 40  &&  p.y >= y0 - 40  &&  p.y <= y1 + 40  ) {
			logf("  town nearby: %s town hall %s, limits %s - %s\n", s->get_name(), p.get_str(), s->get_linksoben().get_str(), s->get_rechtsunten().get_str());
		}
	}
}

// roadsjson X0 Y0 X1 Y1 FILE: every road tile in the box as JSON (x, y, z, ribi and its letters, way name, max speed,
// owner, stop id and name, bridge/tunnel, tile text)
static void json_str(FILE *f, const char *t)
{
	// game texts are UTF-8; pak object names are raw 8-bit bytes: a byte that does not start a valid UTF-8 sequence is
	// written as the Latin-1 character of that byte
	fputc( '"', f );
	const unsigned char *c = (const unsigned char *)(t ? t : "");
	while(  *c  ) {
		if(  *c == '"'  ||  *c == '\\'  ) { fputc( '\\', f ); fputc( *c++, f ); continue; }
		if(  *c < 0x20  ) { fprintf( f, "\\u%04x", *c++ ); continue; }
		if(  *c < 0x80  ) { fputc( *c++, f ); continue; }
		const int len = (*c & 0xE0) == 0xC0 ? 2 : (*c & 0xF0) == 0xE0 ? 3 : (*c & 0xF8) == 0xF0 ? 4 : 0;
		bool valid = len > 0;
		for(  int i = 1;  valid  &&  i < len;  i++  ) {
			valid = (c[i] & 0xC0) == 0x80;
		}
		if(  valid  ) { fwrite( c, 1, len, f ); c += len; }
		else { fprintf( f, "\\u%04x", *c++ ); }
	}
	fputc( '"', f );
}

static void cmd_roadsjson(int x0, int y0, int x1, int y1, const char *file)
{
	FILE *f = fopen( file, "w" );
	if(  !f  ) { logf("ERROR roadsjson: cannot write %s\n", file); failures++; return; }
	fprintf( f, "{\"box\": {\"x0\": %d, \"y0\": %d, \"x1\": %d, \"y1\": %d},\n \"ticks\": %u,\n \"tiles\": [", x0, y0, x1, y1, W->get_ticks() );
	int n = 0;
	for(  int y=y0;  y<=y1;  y++  ) for(  int x=x0;  x<=x1;  x++  ) {
		const planquadrat_t *pl = W->access(koord(x, y));
		if(  !pl  ) continue;
		for(  uint8 bi=0;  bi<pl->get_boden_count();  bi++  ) {
			const grund_t *gr = pl->get_boden_bei(bi);
			const weg_t *w = gr ? gr->get_weg(road_wt) : NULL;
			if(  !w  ) continue;
			const ribi_t::ribi r = w->get_ribi_unmasked();
			char dirs[8] = "";
			if(  r & ribi_t::north  ) strcat(dirs, "N");
			if(  r & ribi_t::east  ) strcat(dirs, "E");
			if(  r & ribi_t::south  ) strcat(dirs, "S");
			if(  r & ribi_t::west  ) strcat(dirs, "W");
			fprintf( f, "%s\n  {\"x\": %d, \"y\": %d, \"z\": %d, \"ribi\": %d, \"dirs\": \"%s\", \"dead_end\": %s, \"way\": ", n++ ? "," : "", x, y, gr->get_hoehe(), (int)r, dirs, ribi_t::is_single(r) ? "true" : "false" );
			json_str( f, w->get_desc()->get_name() );
			fprintf( f, ", \"max_speed\": %d, \"owner\": %d", w->get_max_speed(), w->get_owner() ? w->get_owner()->get_player_nr() : -1 );
			if(  gr->get_halt().is_bound()  ) {
				fprintf( f, ", \"stop_id\": %d, \"stop\": ", gr->get_halt().get_id() );
				json_str( f, gr->get_halt()->get_name() );
			}
			if(  w->get_ribi_maske()  ) fprintf( f, ", \"mask\": %d", (int)w->get_ribi_maske() );
			if(  gr->ist_bruecke()  ) fprintf( f, ", \"bridge\": true" );
			if(  gr->ist_tunnel()  ) fprintf( f, ", \"tunnel\": true" );
			if(  gr->get_weg_hang()  ) fprintf( f, ", \"slope\": %d", (int)gr->get_weg_hang() );
			if(  gr->get_text()  &&  !gr->get_halt().is_bound()  ) {
				fprintf( f, ", \"text\": " );
				json_str( f, gr->get_text() );
			}
			fprintf( f, "}" );
		}
	}
	fprintf( f, "\n ]}\n" );
	fclose( f );
	logf("roadsjson %d,%d - %d,%d: %d road tiles -> %s\n", x0, y0, x1, y1, n, file);
}

// railsjson: what a signal or sign is and the exits of its tile it applies to (roadsign_t::applies_to: a train leaving
// the tile that way obeys it), as PREFIX_kind and PREFIX_for ("N" for northbound trains, "NS" for both)
static void railsjson_sign_info(FILE *f, const char *prefix, const roadsign_t *rs, ribi_t::ribi exits)
{
	const roadsign_desc_t *d = rs->get_desc();
	const char *kind = d->is_station_boundary() ? "station_boundary" : d->is_platform_signal() ? "platform" : d->is_block_post() ? "block_post"
		: d->is_choose_sign() ? "choose" : d->is_end_choose_signal() ? "end_of_choose" : d->is_pre_signal() ? "pre_signal"
		: d->is_priority_signal() ? "priority" : d->is_longblock_signal() ? "longblock" : d->is_platform_display() ? "platform_display"
		: d->is_track_sign() ? "track_sign" : d->is_simple_signal() ? "signal" : d->is_signal_type() ? "signal_other" : d->is_single_way() ? "one_way" : "sign";
	char dirs[8] = "";
	for(  int i=0;  i<4;  i++  ) {
		if(  (exits & ribi_t::nsew[i])  &&  rs->applies_to( ribi_t::nsew[i] )  ) {
			strcat( dirs, i==0 ? "N" : i==1 ? "S" : i==2 ? "E" : "W" );
		}
	}
	fprintf( f, ", \"%s_kind\": \"%s\", \"%s_for\": \"%s\"", prefix, kind, prefix, dirs );
	if(  d->is_autoblock()  ) fprintf( f, ", \"%s_autoblock\": true", prefix );
}

// railsjson X0 Y0 X1 Y1 FILE: every track tile in the box (rail, tram, narrow gauge, monorail, maglev) as JSON,
// in the format of roadsjson plus the traction, electrification, signals, signs, stops, depots and level crossings
static void cmd_railsjson(int x0, int y0, int x1, int y1, const char *file)
{
	FILE *f = fopen( file, "w" );
	if(  !f  ) { logf("ERROR railsjson: cannot write %s\n", file); failures++; return; }
	fprintf( f, "{\"box\": {\"x0\": %d, \"y0\": %d, \"x1\": %d, \"y1\": %d},\n \"ticks\": %u,\n \"tiles\": [", x0, y0, x1, y1, W->get_ticks() );
	static const waytype_t wts[] = { track_wt, narrowgauge_wt, monorail_wt, maglev_wt };
	int n = 0, trams = 0;
	for(  int y=y0;  y<=y1;  y++  ) for(  int x=x0;  x<=x1;  x++  ) {
		const planquadrat_t *pl = W->access(koord(x, y));
		if(  !pl  ) continue;
		for(  uint8 bi=0;  bi<pl->get_boden_count();  bi++  ) {
			const grund_t *gr = pl->get_boden_bei(bi);
			if(  !gr  ) continue;
			for(  size_t wi=0;  wi<lengthof(wts);  wi++  ) {
				const weg_t *w = gr->get_weg( wts[wi] );
				if(  !w  ) continue;
				const ribi_t::ribi r = w->get_ribi_unmasked();
				char dirs[8] = "";
				if(  r & ribi_t::north  ) strcat(dirs, "N");
				if(  r & ribi_t::east  ) strcat(dirs, "E");
				if(  r & ribi_t::south  ) strcat(dirs, "S");
				if(  r & ribi_t::west  ) strcat(dirs, "W");
				const bool tram = w->get_desc()->is_tram();
				trams += tram;
				const char *kind = tram ? "tram" : wts[wi]==track_wt ? "rail" : wts[wi]==narrowgauge_wt ? "narrowgauge" : wts[wi]==monorail_wt ? "monorail" : "maglev";
				fprintf( f, "%s\n  {\"x\": %d, \"y\": %d, \"z\": %d, \"kind\": \"%s\", \"ribi\": %d, \"dirs\": \"%s\", \"dead_end\": %s, \"way\": ",
					n++ ? "," : "", x, y, gr->get_hoehe(), kind, (int)r, dirs, ribi_t::is_single(r) ? "true" : "false" );
				json_str( f, w->get_desc()->get_name() );
				fprintf( f, ", \"max_speed\": %d, \"owner\": %d, \"electrified\": %s", w->get_max_speed(), w->get_owner() ? w->get_owner()->get_player_nr() : -1, w->is_electrified() ? "true" : "false" );
				if(  gr->get_halt().is_bound()  ) {
					fprintf( f, ", \"stop_id\": %d, \"stop\": ", gr->get_halt().get_id() );
					json_str( f, gr->get_halt()->get_name() );
				}
				if(  const depot_t *dp = gr->get_depot()  ) {
					fprintf( f, ", \"depot\": " );
					json_str( f, dp->get_tile()->get_desc()->get_name() );
				}
				if(  const signal_t *sig = gr->find<signal_t>()  ) {
					fprintf( f, ", \"signal\": " );
					json_str( f, sig->get_desc()->get_name() );
					fprintf( f, ", \"signal_dir\": %d", (int)sig->get_dir() );
					railsjson_sign_info( f, "signal", sig, r );
				}
				if(  const roadsign_t *rs = gr->find<roadsign_t>()  ) {
					fprintf( f, ", \"sign\": " );
					json_str( f, rs->get_desc()->get_name() );
					fprintf( f, ", \"sign_dir\": %d", (int)rs->get_dir() );
					railsjson_sign_info( f, "sign", rs, r );
				}
				if(  gr->get_weg(road_wt)  ) fprintf( f, tram ? ", \"on_road\": true" : ", \"crossing\": true" );
				if(  w->get_ribi_maske()  ) fprintf( f, ", \"mask\": %d", (int)w->get_ribi_maske() );
				if(  gr->ist_bruecke()  ) fprintf( f, ", \"bridge\": true" );
				if(  gr->ist_tunnel()  ) fprintf( f, ", \"tunnel\": true" );
				if(  gr->get_weg_hang()  ) fprintf( f, ", \"slope\": %d", (int)gr->get_weg_hang() );
				fprintf( f, "}" );
			}
		}
	}
	fprintf( f, "\n ]}\n" );
	fclose( f );
	logf("railsjson %d,%d - %d,%d: %d track tiles (%d tram) -> %s\n", x0, y0, x1, y1, n, trams, file);
}

static void cmd_dump(int x0, int y0, int x1, int y1)
{
	for(  int y=y0;  y<=y1;  y++  ) {
		char row[1024];
		int n = 0;
		n += sprintf(row, "%4d ", y);
		for(  int x=x0;  x<=x1  &&  n<1000;  x++  ) {
			const grund_t *gr = W->lookup_kartenboden(koord(x, y));
			char c = ' ';
			if(  gr  ) {
				const weg_t *w = gr->get_weg(track_wt);
				if(  gr->get_depot()  ) c = 'D';
				else if(  w  ) {
					const ribi_t::ribi r = w->get_ribi_unmasked();
					c = ribi_t::is_threeway(r) ? '+' : (r==ribi_t::northsouth || r==ribi_t::north || r==ribi_t::south) ? '|' : (r==ribi_t::eastwest || r==ribi_t::east || r==ribi_t::west) ? '-' : '/';
					if(  gr->get_halt().is_bound()  ) c = '=';
					if(  const signal_t *s = gr->find<signal_t>()  ) {
						c = IS_P(s->get_desc()) ? 'P' : IS_H(s->get_desc()) ? 'H' : s->get_desc()->is_choose_sign() ? 'C' : 'S';
					}
					else if(  const roadsign_t *rs = gr->find<roadsign_t>()  ) {
						c = IS_LT(rs->get_desc()) ? 'L' : rs->get_desc()->is_end_choose_signal() ? 'E' : 's';
					}
				}
				else if(  gr->get_typ()==grund_t::wasser  ) c = '~';
				else c = '.';
			}
			row[n++] = c;
		}
		row[n] = 0;
		logf("%s\n", row);
	}
}

static void cmd_signs()
{
	// all fork objects with the direction they apply to
	for(  int y=0;  y<W->get_size().y;  y++  ) {
		for(  int x=0;  x<W->get_size().x;  x++  ) {
			const grund_t *gr = W->lookup_kartenboden(koord(x, y));
			const weg_t *w = gr ? gr->get_weg(track_wt) : NULL;
			if(  !w  ||  (!w->has_sign()  &&  !w->has_signal())  ) continue;
			const roadsign_t *rs = gr->find<signal_t>();
			if(  !rs  ) rs = gr->find<roadsign_t>();
			if(  !rs  ) continue;
			char d[8] = "";
			if(  sign_applies(rs, ribi_t::north)  ) strcat(d, "N");
			if(  sign_applies(rs, ribi_t::south)  ) strcat(d, "S");
			if(  sign_applies(rs, ribi_t::east)  ) strcat(d, "E");
			if(  sign_applies(rs, ribi_t::west)  ) strcat(d, "W");
			logf("  %3d,%3d %-28s applies %-4s way ribi %d mask %d\n", x, y, rs->get_desc()->get_name(), d, w->get_ribi_unmasked(), w->get_ribi_maske());
		}
	}
}

// ltentries: every signal (no platform signal or block post) behind which a way, on any branch, leaves
// through a station boundary that applies the other way before any signal or boundary that applies: there a
// single-track section starts, so it acts as a platform signal (is_signal_clear). One line per signal and
// direction with the first such boundary; a train that stops at a halt before it is not affected
static void cmd_lt_entries()
{
	static const char *dname[] = { "N", "E", "S", "W" };
	int n = 0;
	for(  int y=0;  y<W->get_size().y;  y++  ) for(  int x=0;  x<W->get_size().x;  x++  ) {
		const planquadrat_t *pl = W->access(koord(x, y));
		for(  uint8 b=0;  pl  &&  b<pl->get_boden_count();  b++  ) {
			grund_t *gr = pl->get_boden_bei(b);
			const weg_t *w = gr->get_weg(track_wt);
			const signal_t *sig = w  &&  w->has_signal() ? gr->find<signal_t>() : NULL;
			if(  !sig  ||  IS_P(sig->get_desc())  ||  IS_H(sig->get_desc())  ) continue;
			for(  int r=0;  r<4;  r++  ) {
				const ribi_t::ribi d = ribi_t::nsew[r];
				grund_t *to;
				if(  !(w->get_ribi_unmasked() & d)  ||  !sig->applies_to(d)  ||  !gr->get_neighbour(to, track_wt, d)  ) continue;
				vector_tpl<koord3d> seen;
				vector_tpl<grund_t *> todo;
				vector_tpl<ribi_t::ribi> todo_dir;
				todo.append( to );
				todo_dir.append( d );
				koord3d found = koord3d::invalid;
				while(  !todo.empty()  &&  found==koord3d::invalid  &&  seen.get_count()<512  ) {
					grund_t *g = todo.pop_back();
					const ribi_t::ribi from = todo_dir.pop_back();
					const weg_t *gw = g->get_weg(track_wt);
					if(  !gw  ||  seen.is_contained( g->get_pos() )  ) continue;
					seen.append( g->get_pos() );
					const roadsign_t *lt = rail_vehicle_t::get_station_boundary( g );
					const signal_t *s2 = gw->has_signal() ? g->find<signal_t>() : NULL;
					const ribi_t::ribi out = gw->get_ribi_unmasked() & ~ribi_t::backward( from );
					for(  int q=0;  q<4;  q++  ) {
						const ribi_t::ribi nd = ribi_t::nsew[q];
						grund_t *nx;
						if(  !(out & nd)  ) continue;
						if(  lt  ) {
							if(  !lt->applies_to( nd )  ) found = g->get_pos();
							continue;
						}
						if(  s2  &&  s2->applies_to( nd )  ) continue;
						if(  g->get_neighbour( nx, track_wt, nd )  ) {
							todo.append( nx );
							todo_dir.append( nd );
						}
					}
				}
				if(  found!=koord3d::invalid  ) {
					char a[32];
					strcpy( a, gr->get_pos().get_str() );
					logf("LTENTRY %s %s heading %s -> leaves through the boundary at %s\n", a, sig->get_desc()->get_name(), dname[r], found.get_str());
					n++;
				}
			}
		}
	}
	logf("ltentries: %d\n", n);
}

// render the main view centred on x,y at zoom level z (0 = closest) into FILE (png)
// run until the sign at x,y shows aspect state (0 red, 1 green, 2 yellow)
static void cmd_run_until_aspect(int x, int y, int state, int maxmin)
{
	const sint64 end = W->get_calendar_minutes() + maxmin;
	grund_t *gr = W->lookup_kartenboden(koord(x, y));
	while(  W->get_calendar_minutes() < end  ) {
		W->sync_step( 100, true, false );
		set_random_mode( STEP_RANDOM );
		W->step();
		clear_random_mode( STEP_RANDOM );
		poll_aspects();
		roadsign_t *rs = gr ? find_sign( gr ) : NULL;
		if(  rs  &&  rs->get_state()==state  ) {
			logf("  [%lld] REACHED aspect %d at %d,%d\n", (long long)W->get_calendar_minutes(), state, x, y);
			return;
		}
	}
	logf("ERROR aspect %d at %d,%d not within %d min\n", state, x, y, maxmin);
	failures++;
}

// zoom levels as the scenarios number them: 0 is 2/1, 3 normal, 9 is 1/8, and -1 is 3/1, which was added later
static void set_zoom(int z)
{
	extern void set_zoom_factor(int z);
	set_zoom_factor( z + 1 );
	W->get_viewport()->metrics_updated();
}

// double_picture: two images registered as from a pak, a green 8x8 square at 60,60 with and without a picture at double size
// (16x16, left half red, right half blue, with a see-through row on top), drawn at every zoom. Zoomed in the one that has it
// must show red and blue and no green at the same place and size, at normal zoom and zoomed out green alone as the other.
static image_t *square_image(int x, int y, int size, PIXVAL left, PIXVAL right, bool soft_top)
{
	image_t *img = new image_t( (size + 3) * size );
	img->x = x;
	img->y = y;
	img->w = img->h = size;
	img->zoomable = 1;
	img->imageid = IMG_EMPTY;
	PIXVAL *d = img->get_data();
	for(  int j = 0;  j < size;  j++  ) {
		const bool soft = soft_top  &&  j == 0;
		*d++ = 0;
		*d++ = size | (soft ? 0x8000 : 0);
		for(  int i = 0;  i < size;  i++  ) {
			*d++ = soft ? 0x8020 + 31*31 + 0x380*31 + 15 : i < size/2 ? left : right;
		}
		*d++ = 0;
	}
	return img;
}

static void cmd_double_picture()
{
	static const char *const zoom_name[] = { "3/1", "2/1", "3/2", "4/3", "1/1", "3/4", "5/8", "1/2", "3/8", "1/4", "1/8" };
	static const int num[] = { 3, 2, 3, 4, 1, 3, 5, 1, 3, 1, 1 }, den[] = { 1, 1, 2, 3, 1, 4, 8, 2, 8, 4, 8 };
	const PIXVAL green = 0x1F << 5, red = 0x1F << 10, blue = 0x1F;
	image_t *plain = square_image( 60, 60, 8, green, green, false );
	image_t *sharp = square_image( 60, 60, 8, green, green, false );
	image_t *twice = square_image( 120, 120, 16, red, blue, true );
	register_image( plain );
	register_image( sharp );
	register_image_double( sharp->get_id(), twice );
	const int n = 288;
	PIXVAL *buffer = (PIXVAL *)malloc( n * n * sizeof(PIXVAL) );
	for(  int z = 0;  z < 11;  z++  ) {
		set_zoom( z - 1 );
		const int zoomed_in = num[z] > den[z];
		for(  int k = 0;  k < 2;  k++  ) {
			memset( buffer, 0, n * n * sizeof(PIXVAL) );
			display_begin_offscreen( buffer, n, n );
			display_color_img( k ? sharp->get_id() : plain->get_id(), 0, 0, 0, false, false );
			display_end_offscreen();
			int count[3] = { 0, 0, 0 }, faint = 0, x0 = n, x1 = -1, y0 = n, y1 = -1;
			for(  int i = 0;  i < n * n;  i++  ) {
				if(  buffer[i]  ) {
					const int r = buffer[i] >> 11, g = (buffer[i] >> 6) & 0x1F, b = buffer[i] & 0x1F;
					count[ r > g  &&  r >= b ? 0 : b > g ? 2 : 1 ]++;
					x0 = min( x0, i % n );
					x1 = max( x1, i % n );
					y0 = min( y0, i / n );
					y1 = max( y1, i / n );
				}
			}
			const int at = 60 * num[z] / den[z], size = 8 * num[z] / den[z];
			// inside the outermost pixels the black ground must not shine through
			// (at 3/1 the see-through row of the picture at double size is one and a half pixels high)
			for(  int y = y0 + (z == 0 ? 2 : 1);  y < y1;  y++  ) {
				for(  int x = x0 + 1;  x < x1;  x++  ) {
					const PIXVAL p = buffer[y * n + x];
					if(  (p >> 11) + ((p >> 6) & 0x1F) + (p & 0x1F) < 29  ) {
						faint++;
					}
				}
			}
			const bool solid = faint == 0;
			const bool place = abs( x0 - at ) <= 1  &&  abs( y0 - at ) <= 1  &&  abs( x1 + 1 - x0 - size ) <= 1  &&  abs( y1 + 1 - y0 - size ) <= 1;
			const bool colour = k  &&  zoomed_in ? count[0] > 0  &&  count[2] > 0  &&  count[1] == 0 : count[0] == 0  &&  count[2] == 0  &&  count[1] > 0;
			logf( "  zoom %s %s: red %d green %d blue %d faint %d at %d,%d..%d,%d\n", zoom_name[z], k ? "with picture at double size" : "plain", count[0], count[1], count[2], faint, x0, y0, x1, y1 );
			if(  !place  ||  !colour  ||  !solid  ) {
				logf( "FAIL double_picture zoom %s %s: %s\n", zoom_name[z], k ? "sharp" : "plain", !colour ? "wrong picture" : !solid ? "see-through where it should be solid" : "wrong place or size" );
				failures++;
			}
		}
	}
	free( buffer );
	set_zoom( 3 );
}

// expect_nozoomgaps X Y: the view on that tile at each zoom from normal to 3/1, drawn over a screen filled with a colour
// that no picture has; none of it may be left between the tiles
static void cmd_expect_nozoomgaps(int x, int y)
{
	const int w = display_get_width(), h = display_get_height();
	const PIXVAL mark = 0xF81F;
	PIXVAL *buffer = (PIXVAL *)malloc( w * h * sizeof(PIXVAL) );
	grund_t *gr = W->lookup_kartenboden(koord(x, y));
	for(  int z = 3;  z >= -1;  z--  ) {
		set_zoom( z );
		W->get_viewport()->change_world_position( gr->get_pos() );
		W->get_view()->display( true );
		for(  int i = 0;  i < w * h;  i++  ) {
			buffer[i] = mark;
		}
		display_begin_offscreen( buffer, w, h );
		W->get_view()->display( true );
		display_end_offscreen();
		// without the menu above and the status bar below
		int left = 0, first = -1;
		for(  int i = w * 100;  i < w * (h - 60);  i++  ) {
			if(  buffer[i] == mark  ) {
				left++;
				if(  first < 0  ) first = i;
			}
		}
		logf( "  zoom %d, tiles %d wide: %d pixels not drawn\n", z, get_tile_raster_width(), left );
		if(  left  ) {
			logf( "FAIL expect_nozoomgaps %d,%d zoom %d: %d pixels not drawn, the first at %d,%d\n", x, y, z, left, first % w, first / w );
			failures++;
		}
	}
	free( buffer );
	set_zoom( 3 );
}

static void cmd_snap(int x, int y, int z, const char *file)
{
	set_zoom( z );
	grund_t *gr = W->lookup_kartenboden(koord(x, y));
	W->get_viewport()->change_world_position( gr ? gr->get_pos() : koord3d(x, y, 0) );
	W->get_view()->display( true );
	dr_screenshot( file, 0, 0, display_get_width(), display_get_height() );
	const scr_coord sc = W->get_viewport()->get_screen_coord( gr ? gr->get_pos() : koord3d(x, y, 0) );
	logf("snap %d,%d zoom %d -> %s (%dx%d) tile at %d,%d width %d\n", x, y, z, file, display_get_width(), display_get_height(), sc.x, sc.y, get_tile_raster_width());
}

// hoverscan X Y ZOOM: with the view on that tile, the mouse on each card in turn (centre and four points near its
// corners), four frames each: the card under the mouse is drawn in full, which must not move it away from the mouse
// (it blinked: full, not under the mouse, small, under it again). Counts every point where the hovered card changed
// between frames with the mouse still.
static void cmd_hoverscan(int x, int y, int z)
{
	set_zoom( z );
	grund_t *gr = W->lookup_kartenboden( koord(x, y) );
	W->get_viewport()->change_world_position( gr ? gr->get_pos() : koord3d(x, y, 0) );
	sys_event.mx = sys_event.my = -100;
	W->get_view()->display( true );
	W->get_view()->display( true );
	vector_tpl<scr_rect> rects;
	vector_tpl<halthandle_t> halts;
	vector_tpl<sint32> plats;
	platform_cards_t::get_drawn_cards( rects, halts, plats );
	int blinking = 0, points = 0;
	for(  uint32 c = 0;  c < rects.get_count();  c++  ) {
		const scr_rect r = rects[c];
		if(  r.x < 0  ||  r.y < 0  ||  r.x + r.w > display_get_width()  ||  r.y + r.h > display_get_height()  ) {
			continue;
		}
		const scr_coord pts[5] = { scr_coord( r.x + r.w/2, r.y + r.h/2 ), scr_coord( r.x + 2, r.y + 2 ), scr_coord( r.x + r.w - 3, r.y + 2 ),
		                           scr_coord( r.x + 2, r.y + r.h - 3 ), scr_coord( r.x + r.w - 3, r.y + r.h - 3 ) };
		for(  int k = 0;  k < 5;  k++  ) {
			// start from nothing hovered, then the mouse rests on the point
			sys_event.mx = sys_event.my = -100;
			W->get_view()->display( true );
			W->get_view()->display( true );
			sys_event.mx = pts[k].x;
			sys_event.my = pts[k].y;
			std::string seq;
			sint32 prev = -2;
			int changes = 0;
			for(  int f = 0;  f < 6;  f++  ) {
				W->get_view()->display( true );
				const sint32 h = platform_cards_t::get_hover_platform( halts[c] );
				seq += (f ? "," : "") + std::to_string( h );
				if(  f >= 2  &&  h != prev  ) {
					changes++;
				}
				prev = h;
			}
			points++;
			if(  changes  ) {
				blinking++;
				logf("  blinking: %s platform %d, mouse %d,%d: hovered %s\n", halts[c]->get_name(), plats[c], pts[k].x, pts[k].y, seq.c_str());
			}
		}
	}
	sys_event.mx = sys_event.my = -100;
	logf("hoverscan %d,%d: %d cards, %d points, %d blinking\n", x, y, rects.get_count(), points, blinking);
	if(  blinking  ) {
		failures++;
	}
}

// --- script ------------------------------------------------------------------------------------

// ---- linelayout NAME: the layout along every leg of a line's schedule ----

struct ll_less { bool operator()(const koord3d &a, const koord3d &b) const { return a.x!=b.x ? a.x<b.x : a.y!=b.y ? a.y<b.y : a.z<b.z; } };

static const ribi_t::ribi ll_nesw[4] = { ribi_t::north, ribi_t::east, ribi_t::south, ribi_t::west };

static const char *ll_sign_kind(const roadsign_desc_t *d)
{
	if(  d->is_station_boundary()  ) return "LT station boundary";
	if(  d->is_platform_signal()  ) return "P platform signal";
	if(  d->is_block_post()  ) return "block post";
	if(  d->is_autoblock()  ) return "autoblock signal";
	if(  d->is_end_choose_signal()  ) return "end of choose";
	if(  d->is_choose_sign()  ) return "choose signal";
	if(  d->is_pre_signal()  ) return "presignal";
	if(  d->is_priority_signal()  ) return "priority signal";
	if(  d->is_longblock_signal()  ) return "long block signal";
	if(  d->is_signal_type()  ) return "signal";
	if(  d->is_single_way()  ) return "one-way sign";
	return "sign";
}

static const char *ll_dir(ribi_t::ribi d)
{
	switch(  d  ) {
		case ribi_t::north: return "N";
		case ribi_t::south: return "S";
		case ribi_t::east: return "E";
		case ribi_t::west: return "W";
		default: return "?";
	}
}

static void ll_dirs(ribi_t::ribi r, char *out)
{
	out[0] = 0;
	if(  r & ribi_t::north  ) strcat(out, "N");
	if(  r & ribi_t::east  ) strcat(out, "E");
	if(  r & ribi_t::south  ) strcat(out, "S");
	if(  r & ribi_t::west  ) strcat(out, "W");
}

// sign on this tile, described for a train leaving it towards exit_dir (0 = no direction known)
static bool ll_sign(const grund_t *gr, ribi_t::ribi exit_dir, char *out)
{
	out[0] = 0;
	const roadsign_t *rs = gr->find<signal_t>();
	if(  !rs  ) rs = gr->find<roadsign_t>();
	if(  !rs  ) return false;
	char ap[8] = "";
	if(  rs->applies_to(ribi_t::north)  ) strcat(ap, "N");
	if(  rs->applies_to(ribi_t::east)  ) strcat(ap, "E");
	if(  rs->applies_to(ribi_t::south)  ) strcat(ap, "S");
	if(  rs->applies_to(ribi_t::west)  ) strcat(ap, "W");
	const char *rel = "";
	if(  exit_dir  ) rel = rs->applies_to(exit_dir) ? " -> FOR US" : " -> other direction only";
	sprintf(out, "%s '%s' (applies to trains leaving %s)%s", ll_sign_kind(rs->get_desc()), rs->get_desc()->get_name(), ap[0] ? ap : "-", rel);
	return true;
}

static void ll_way(const grund_t *gr, char *out)
{
	const schiene_t *sch = (const schiene_t *)gr->get_weg(track_wt);
	out[0] = 0;
	if(  !sch  ) { strcpy(out, "no track"); return; }
	sprintf(out, "%s %dkm/h%s%s%s", sch->get_desc()->get_name(), sch->get_max_speed(), sch->is_electrified() ? " wired" : " unwired",
		gr->ist_bruecke() ? " bridge" : "", gr->ist_tunnel() ? " tunnel" : "");
}

struct ll_branch_t {
	int tiles;
	int rejoin_min, rejoin_max;   // route indices reached
	bool dead_end, depot, too_far;
	std::vector<std::string> halts, signs, notes;
	std::vector<int> sign_dist, note_dist;
	std::vector<int> halt_dist;
};

// walk a branch from tile 'from' in direction d, over track not on the route, up to max tiles
static void ll_walk_branch(const grund_t *from, ribi_t::ribi d, const std::map<koord3d,int,ll_less> &on_route, ll_branch_t &b, int max)
{
	b.tiles = 0; b.rejoin_min = -1; b.rejoin_max = -1; b.dead_end = b.depot = b.too_far = false;
	std::map<koord3d,int,ll_less> seen;
	std::vector<std::pair<const grund_t *, ribi_t::ribi> > todo;   // tile, direction we entered it with
	std::map<koord3d,int,ll_less> dist;
	grund_t *to;
	if(  !from->get_neighbour(to, track_wt, d)  ) { b.notes.push_back("no connected track"); return; }
	todo.push_back( std::make_pair((const grund_t *)to, d) );
	dist[to->get_pos()] = 1;
	std::map<std::string,int> halt_tiles, halt_d;
	std::vector<std::string> halt_order;
	while(  !todo.empty()  ) {
		const grund_t *gr = todo.front().first;
		const ribi_t::ribi came = todo.front().second;
		todo.erase( todo.begin() );
		const int dd = dist[gr->get_pos()];
		if(  seen.count(gr->get_pos())  ) continue;
		std::map<koord3d,int,ll_less>::const_iterator it = on_route.find(gr->get_pos());
		if(  it!=on_route.end()  ) {
			if(  b.rejoin_min<0  ||  it->second<b.rejoin_min  ) b.rejoin_min = it->second;
			if(  it->second>b.rejoin_max  ) b.rejoin_max = it->second;
			continue;
		}
		seen[gr->get_pos()] = 1;
		if(  (int)seen.size()>max  ) { b.too_far = true; break; }
		b.tiles++;
		if(  gr->get_halt().is_bound()  ) {
			std::string n = gr->get_halt()->get_name();
			if(  !halt_tiles.count(n)  ) { halt_order.push_back(n); halt_d[n] = dd; }
			halt_tiles[n]++;
		}
		if(  gr->get_depot()  ) { b.depot = true; char s[96]; sprintf(s, "depot at %s", gr->get_pos().get_str()); b.notes.push_back(s); b.note_dist.push_back(dd); }
		char sg[256];
		if(  ll_sign(gr, came, sg)  ) {
			char s[320]; sprintf(s, "%s %s (walking %s)", gr->get_pos().get_str(), sg, ll_dir(came));
			b.signs.push_back(s); b.sign_dist.push_back(dd);
		}
		const schiene_t *sch = (const schiene_t *)gr->get_weg(track_wt);
		if(  !sch  ) continue;
		ribi_t::ribi r = sch->get_ribi_unmasked() & ~ribi_t::backward(came);
		if(  r==0  &&  !gr->get_depot()  ) {
			b.dead_end = true;
			char s[96]; sprintf(s, "buffer stop at %s", gr->get_pos().get_str()); b.notes.push_back(s); b.note_dist.push_back(dd);
		}
		if(  ribi_t::is_threeway(sch->get_ribi_unmasked())  ) {
			char s[96]; sprintf(s, "switch at %s", gr->get_pos().get_str()); b.notes.push_back(s); b.note_dist.push_back(dd);
		}
		for(  int i=0;  i<4;  i++  ) {
			const ribi_t::ribi nd = ll_nesw[i];
			if(  (r & nd)  &&  gr->get_neighbour(to, track_wt, nd)  &&  !dist.count(to->get_pos())  ) { dist[to->get_pos()] = dd+1; todo.push_back( std::make_pair((const grund_t *)to, nd) ); }
		}
	}
	for(  size_t i=0;  i<halt_order.size();  i++  ) {
		char s[256]; sprintf(s, "%s (%d tiles, first after %d)", halt_order[i].c_str(), halt_tiles[halt_order[i]], halt_d[halt_order[i]]);
		b.halts.push_back(s); b.halt_dist.push_back(halt_d[halt_order[i]]);
	}
}

static void cmd_linelayout(const char *name, int branch_max)
{
	if(  branch_max<=0  ) branch_max = 150;
	vector_tpl<linehandle_t> lines;
	for(  int p=0;  p<MAX_PLAYER_COUNT;  p++  ) {
		player_t *pl = W->get_player(p);
		if(  !pl  ) continue;
		vector_tpl<linehandle_t> l;
		pl->simlinemgmt.get_lines(simline_t::line, &l);
		FOR(vector_tpl<linehandle_t>, const line, l) if(  strstr(line->get_name(), name)  ) lines.append(line);
	}
	logf("LINES matching '%s': %d\n", name, (int)lines.get_count());
	FOR(vector_tpl<linehandle_t>, const line, lines) logf("  line %d '%s' type %d, %d convoys\n", line.get_id(), line->get_name(), (int)line->get_linetype(), (int)line->count_convoys());
	FOR(vector_tpl<linehandle_t>, const line, lines) {
		if(  line->get_linetype()!=simline_t::trainline  ) continue;
		const schedule_t *sch = line->get_schedule();
		player_t *owner = line->get_owner();
		logf("\n================ LINE %d '%s' (owner %s) ================\n", line.get_id(), line->get_name(), owner->get_name());
		logf("schedule flags: no_standing %d no_overcrowding %d; hold marker %d\n", (int)sch->is_no_standing(), (int)sch->is_no_overcrowding(), (int)line->get_hold_marker());
		logf("\nSCHEDULE (%d entries):\n", (int)sch->get_count());
		for(  uint8 i=0;  i<sch->get_count();  i++  ) {
			const schedule_entry_t &e = sch->entries[i];
			halthandle_t h = haltestelle_t::get_halt(e.pos, owner);
			const grund_t *gr = W->lookup(e.pos);
			const char *what = h.is_bound() ? h->get_name() : (gr && gr->get_depot() ? "DEPOT" : "waypoint");
			logf("  [%2d] %-16s %s", i, e.pos.get_str(), what);
			if(  h.is_bound()  ) logf(" | %s", schedule_entry_t::get_stop_type_name(e.stop_type));
			if(  e.minimum_loading  ) logf(" | min load %d%%", e.minimum_loading);
			if(  e.waiting_time  ) logf(" | max wait %d min", e.waiting_time);
			else if(  e.waiting_time_shift  ) logf(" | wait shift %d", e.waiting_time_shift);
			if(  e.departure_interval  ) {
				uint16 offs[16];
				const uint8 n = e.get_departure_offsets(offs);
				logf(" | every %d min at", e.departure_interval);
				for(  uint8 k=0;  k<n;  k++  ) logf(" +%d", offs[k]);
				if(  e.departure_window!=schedule_entry_t::WINDOW_AUTO  ) logf(" window %d", e.departure_window);
			}
			if(  e.couple_line_id  ) {
				linehandle_t cl; cl.set_id(e.couple_line_id);
				logf(" | couple with line %d '%s' max wait %d", e.couple_line_id, cl.is_bound() ? cl->get_name() : "?", e.couple_max_wait);
			}
			logf("\n");
		}
		convoihandle_t drv;
		logf("\nCONVOYS (%d):\n", (int)line->count_convoys());
		for(  uint32 c=0;  c<line->count_convoys();  c++  ) {
			convoihandle_t cnv = line->get_convoy(c);
			if(  cnv->get_vehicle_count()==0  ) continue;
			if(  !drv.is_bound()  &&  !cnv->in_depot()  ) drv = cnv;
			cbuffer_t wb; cnv->append_wait_reason( wb );
			logf("  %d '%s' state %s, %d vehicles, %d tiles long, max %d km/h, needs wire %d; front %s rear %s; going to entry %d; %s\n",
				cnv.get_id(), cnv->get_name(), state_name(cnv->get_state()), (int)cnv->get_vehicle_count(), (int)cnv->get_tile_length(),
				speed_to_kmh(cnv->get_min_top_speed()), (int)cnv->needs_electrification(), cnv->front()->get_pos().get_str(), cnv->back()->get_pos().get_str(),
				(int)cnv->get_schedule()->get_current_stop(), (const char *)wb);
		}
		{
			char key[32] = ""; sscanf(line->get_name(), "%31s", key);
			FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
				if(  cnv->get_vehicle_count()==0  ||  cnv->front()->get_waytype()!=track_wt  ) continue;
				const schedule_t *cs = cnv->get_schedule();
				bool shares = false;
				if(  cs  ) for(  uint8 i=0;  i<cs->get_count()  &&  !shares;  i++  ) for(  uint8 j=0;  j<sch->get_count();  j++  ) if(  cs->entries[i].pos==sch->entries[j].pos  ) { shares = true; break; }
				if(  strstr(cnv->get_name(), name)  ||  (key[0]  &&  strstr(cnv->get_name(), key))  ||  shares  ) {
					cbuffer_t wb; cnv->append_wait_reason( wb );
					linehandle_t cl = cnv->get_line();
					logf("  related convoy %d '%s' line '%s' state %s, %d vehicles, %d tiles, %d km/h, needs wire %d, front %s%s\n", cnv.get_id(), cnv->get_name(), cl.is_bound() ? cl->get_name() : "-",
						state_name(cnv->get_state()), (int)cnv->get_vehicle_count(), (int)cnv->get_tile_length(), speed_to_kmh(cnv->get_min_top_speed()), (int)cnv->needs_electrification(), cnv->front()->get_pos().get_str(), cnv->in_depot() ? " (in depot)" : "");
				}
				if(  !drv.is_bound()  &&  !cnv->needs_electrification()  &&  !cnv->in_depot()  &&  cnv->get_owner()==owner  ) drv = cnv;
			}
		}
		if(  !drv.is_bound()  ) { logf("no convoy outside a depot to route with\n"); continue; }

		// the whole cycle as one route, legs remembered
		route_t full;
		std::vector<int> leg_start;
		std::vector<int> leg_entry;
		for(  uint8 i=0;  i<sch->get_count();  i++  ) {
			const uint8 j = (i+1) % sch->get_count();
			route_t leg;
			const koord3d from = full.get_count()>0 ? full.back() : sch->entries[i].pos;
			if(  leg.calc_route( W, from, sch->entries[j].pos, drv->front(), speed_to_kmh(drv->get_min_top_speed()), 8888 )==route_t::no_route  ) {
				logf("NO ROUTE from entry %d to %d\n", i, j);
				continue;
			}
			leg_start.push_back( (int)full.get_count() );
			leg_entry.push_back( i );
			for(  uint32 k=(full.get_count()>0  &&  full.back()==leg.at(0)) ? 1 : 0;  k<leg.get_count();  k++  ) full.append( leg.at(k) );
		}
		std::map<koord3d,int,ll_less> on_route;
		for(  uint32 k=0;  k<full.get_count();  k++  ) if(  !on_route.count(full.at(k))  ) on_route[full.at(k)] = (int)k;
		{
			logf("\nOTHER TRAINS whose current route or position uses this line's tracks (tiles shared):\n");
			FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
				if(  cnv->get_vehicle_count()==0  ||  cnv->front()->get_waytype()!=track_wt  ) continue;
				int shared = 0, on = 0;
				const route_t *r = cnv->get_route();
				for(  uint32 k=0;  k<r->get_count();  k++  ) if(  on_route.count(r->at(k))  ) shared++;
				for(  uint8 v=0;  v<cnv->get_vehicle_count();  v++  ) if(  on_route.count(cnv->get_vehikel(v)->get_pos())  ) on++;
				if(  shared<5  &&  on==0  ) continue;
				linehandle_t cl = cnv->get_line();
				cbuffer_t wb; cnv->append_wait_reason( wb );
				logf("  %d '%s' line '%s': %d route tiles shared, %d vehicles on it now; state %s front %s; %s\n", cnv.get_id(), cnv->get_name(), cl.is_bound() ? cl->get_name() : "-",
					shared, on, state_name(cnv->get_state()), cnv->front()->get_pos().get_str(), (const char *)wb);
			}
		}
		logf("\nROUTE: %d tiles for the whole cycle (as routed now, ignoring reservations, by convoy %d)\n", (int)full.get_count(), drv.get_id());

		size_t leg = 0;
		std::string cur_halt;
		int halt_from = -1, plain = 0;
		std::string last_way;
		for(  uint32 k=0;  k<full.get_count();  k++  ) {
			if(  leg<leg_start.size()  &&  (int)k==leg_start[leg]  ) {
				if(  plain  ) { logf("        ... %d plain track tiles\n", plain); plain = 0; }
				const uint8 i = leg_entry[leg], j = (i+1) % sch->get_count();
				halthandle_t a = haltestelle_t::get_halt(sch->entries[i].pos, owner), b = haltestelle_t::get_halt(sch->entries[j].pos, owner);
				logf("\n---- LEG entry %d %s -> entry %d %s ----\n", i, a.is_bound() ? a->get_name() : "(waypoint)", j, b.is_bound() ? b->get_name() : "(waypoint)");
				leg++;
			}
			const grund_t *gr = W->lookup(full.at(k));
			if(  !gr  ) { logf("  #%d %s NO GROUND\n", k, full.at(k).get_str()); continue; }
			ribi_t::ribi in = k>0 ? ribi_type(full.at(k-1), full.at(k)) : 0;
			ribi_t::ribi out = k+1<full.get_count() ? ribi_type(full.at(k), full.at(k+1)) : 0;
			if(  k+1<full.get_count()  &&  full.at(k+1)==full.at(k)  ) out = 0;
			std::vector<std::string> notes;
			// halt runs
			std::string hn = gr->get_halt().is_bound() ? gr->get_halt()->get_name() : "";
			if(  hn!=cur_halt  ) {
				if(  !cur_halt.empty()  ) { char s[300]; sprintf(s, "end of platform '%s' (%d tiles from #%d)", cur_halt.c_str(), (int)k-halt_from, halt_from); notes.push_back(s); }
				if(  !hn.empty()  ) { char s[300]; sprintf(s, "PLATFORM '%s' starts", hn.c_str()); notes.push_back(s); halt_from = (int)k; }
				cur_halt = hn;
			}
			for(  uint8 i=0;  i<sch->get_count();  i++  ) if(  sch->entries[i].pos==full.at(k)  ) { char s[64]; sprintf(s, "SCHEDULE ENTRY %d tile", i); notes.push_back(s); }
			char sg[300];
			if(  ll_sign(gr, out ? out : in, sg)  ) notes.push_back( std::string("SIGN ")+sg );
			if(  gr->get_depot()  ) notes.push_back("depot");
			if(  gr->has_two_ways()  ) notes.push_back("crossing");
			char wd[160]; ll_way(gr, wd);
			if(  last_way!=wd  ) { notes.push_back( std::string("way: ")+wd ); last_way = wd; }
			const schiene_t *sch_w = (const schiene_t *)gr->get_weg(track_wt);
			const ribi_t::ribi rb = sch_w ? sch_w->get_ribi_unmasked() : 0;
			if(  sch_w  &&  sch_w->get_ribi_maske()  ) { char m[8]; ll_dirs(sch_w->get_ribi_maske(), m); notes.push_back( std::string("one-way mask ")+m ); }
			const ribi_t::ribi other = rb & ~(out|ribi_t::backward(in));
			std::vector<std::string> branch_lines;
			if(  in  &&  out  &&  in==ribi_t::backward(out)  ) notes.push_back("REVERSES here");
			for(  int q=0;  q<4;  q++  ) {
				const ribi_t::ribi d = ll_nesw[q];
				if(  !(other & d)  ) continue;
				ll_branch_t b;
				ll_walk_branch(gr, d, on_route, b, branch_max);
				char s[600];
				if(  b.tiles==0  ) sprintf(s, "SWITCH: branch %s: crossover, straight onto the route", ll_dir(d));
				else sprintf(s, "SWITCH: branch %s: %d tiles", ll_dir(d), b.tiles);
				std::string t = s;
				if(  b.rejoin_min>=0  ) {
					if(  b.rejoin_min==b.rejoin_max  ) sprintf(s, ", rejoins route at #%d %s", b.rejoin_min, full.at(b.rejoin_min).get_str());
					else sprintf(s, ", rejoins route at #%d..#%d", b.rejoin_min, b.rejoin_max);
					t += s;
					if(  b.rejoin_max<(int)k  &&  b.rejoin_min<(int)k  ) t += " (loop seen from its other end)";
				}
				if(  b.too_far  ) { sprintf(s, ", goes on beyond %d tiles (other line)", branch_max); t += s; }
				if(  b.dead_end  ) t += ", has buffer stop(s)";
				branch_lines.push_back(t);
				if(  b.rejoin_max<(int)k  &&  b.rejoin_min>=0  &&  !b.too_far  ) continue;   // already listed at the first end
				const int lim = b.too_far ? 30 : 100000;
				if(  b.too_far  ) branch_lines.push_back( "    (first 30 tiles of it:)" );
				for(  size_t z=0;  z<b.halts.size();  z++  ) if(  b.halt_dist[z]<=lim  ) branch_lines.push_back( "    halt "+b.halts[z] );
				for(  size_t z=0;  z<b.signs.size();  z++  ) if(  b.sign_dist[z]<=lim  ) branch_lines.push_back( "    sign "+b.signs[z] );
				for(  size_t z=0;  z<b.notes.size();  z++  ) if(  b.note_dist[z]<=lim  ) branch_lines.push_back( "    "+b.notes[z] );
			}
			if(  notes.empty()  &&  branch_lines.empty()  ) { plain++; continue; }
			if(  plain  ) { logf("        ... %d plain track tiles\n", plain); plain = 0; }
			char ds[8]; ll_dirs(rb, ds);
			logf("  #%-5d %-16s %s->%s track %s", k, full.at(k).get_str(), in ? ll_dir(ribi_t::backward(in)) : "-", out ? ll_dir(out) : "-", ds);
			for(  size_t z=0;  z<notes.size();  z++  ) logf(" | %s", notes[z].c_str());
			logf("\n");
			for(  size_t z=0;  z<branch_lines.size();  z++  ) logf("          %s\n", branch_lines[z].c_str());
		}
		if(  plain  ) logf("        ... %d plain track tiles\n", plain);
	}
}

// ---- stationmaps NAME MARGIN: ASCII maps of each station area of a line ----

static const char *ll_track_glyph(ribi_t::ribi r, bool platform)
{
	if(  platform  ) {
		if(  r==ribi_t::east  ||  r==ribi_t::west  ||  r==(ribi_t::east|ribi_t::west)  ) return "\xe2\x95\x90";   // ═
		if(  r==ribi_t::north  ||  r==ribi_t::south  ||  r==(ribi_t::north|ribi_t::south)  ) return "\xe2\x95\x91";   // ║
	}
	switch(  r  ) {
		case ribi_t::north|ribi_t::south: return "\xe2\x94\x82";   // │
		case ribi_t::east|ribi_t::west: return "\xe2\x94\x80";   // ─
		case ribi_t::north|ribi_t::east: return "\xe2\x94\x94";   // └
		case ribi_t::north|ribi_t::west: return "\xe2\x94\x98";   // ┘
		case ribi_t::south|ribi_t::east: return "\xe2\x94\x8c";   // ┌
		case ribi_t::south|ribi_t::west: return "\xe2\x94\x90";   // ┐
		case ribi_t::north|ribi_t::south|ribi_t::east: return "\xe2\x94\x9c";   // ├
		case ribi_t::north|ribi_t::south|ribi_t::west: return "\xe2\x94\xa4";   // ┤
		case ribi_t::east|ribi_t::west|ribi_t::south: return "\xe2\x94\xac";   // ┬
		case ribi_t::east|ribi_t::west|ribi_t::north: return "\xe2\x94\xb4";   // ┴
		case ribi_t::all: return "\xe2\x94\xbc";   // ┼
		case ribi_t::north: return "\xe2\x95\xb5";   // ╵
		case ribi_t::south: return "\xe2\x95\xb7";   // ╷
		case ribi_t::east: return "\xe2\x95\xb6";   // ╶
		case ribi_t::west: return "\xe2\x95\xb4";   // ╴
		default: return "?";
	}
}

static char ll_sign_letter(const roadsign_desc_t *d)
{
	if(  d->is_station_boundary()  ) return 'L';
	if(  d->is_platform_signal()  ) return 'P';
	if(  d->is_block_post()  ) return 'B';
	if(  d->is_autoblock()  ) return 'A';
	if(  d->is_end_choose_signal()  ) return 'E';
	if(  d->is_choose_sign()  ) return 'C';
	if(  d->is_pre_signal()  ) return 'V';
	if(  d->is_priority_signal()  ) return 'R';
	if(  d->is_longblock_signal()  ) return 'G';
	if(  d->is_signal_type()  ) return 'S';
	if(  d->is_single_way()  ) return 'O';
	return 'X';
}

// ---- road jam diagnosis (session 570822f1) ----

static void describe_obj(const obj_t *o, char *buf)
{
	buf[0] = 0;
	if(  !o  ) { strcpy(buf, "-"); return; }
	if(  const road_vehicle_t *v = obj_cast<road_vehicle_t>(o)  ) {
		const convoi_t *c = v->get_convoi();
		sprintf(buf, "BUS %d %s dir %d", c ? c->self.get_id() : -1, c ? state_name(c->get_state()) : "?", (int)v->get_direction());
	}
	else if(  const private_car_t *car = obj_cast<private_car_t>(o)  ) {
		sprintf(buf, "CAR %p speed %d dir %d", (const void *)car, (int)car->get_current_speed(), (int)car->get_direction());
	}
	else sprintf(buf, "OBJ typ %d", (int)o->get_typ());
}

static void road_tile_info(const koord3d &pos, char *buf)
{
	buf[0] = 0;
	const grund_t *gr = W->lookup(pos);
	if(  !gr  ) { strcpy(buf, " NOGROUND"); return; }
	const strasse_t *str = (const strasse_t *)gr->get_weg(road_wt);
	if(  !str  ) { strcpy(buf, " NOROAD"); return; }
	sprintf(buf+strlen(buf), " ribi %d/%d", (int)str->get_ribi_unmasked(), (int)str->get_ribi());
	if(  gr->ist_uebergang()  ) strcat(buf, " CROSSING");
	if(  gr->get_halt().is_bound()  ) {
		const halthandle_t h = gr->get_halt();
		sprintf(buf+strlen(buf), " HALT[%s]%s", h->get_name(), "");
	}
	if(  const roadsign_t *rs = gr->find<roadsign_t>()  ) {
		const roadsign_desc_t *d = rs->get_desc();
		sprintf(buf+strlen(buf), " SIGN %s%s%s%s dir %d state %d", d->get_name(), d->is_traffic_light() ? " TL" : "", d->is_choose_sign() ? " CHOOSE" : "", d->is_single_way() ? " ONEWAY" : "", (int)rs->get_dir(), (int)rs->get_state());
	}
	for(  uint8 k=0;  k<gr->get_top();  k++  ) {
		const obj_t *o = gr->obj_bei(k);
		if(  o->get_typ()==obj_t::road_vehicle  ||  o->get_typ()==obj_t::road_user  ) {
			char d[128]; describe_obj(o, d);
			sprintf(buf+strlen(buf), " {%s}", d);
		}
	}
}

static void cmd_roadjam(int x0, int y0, int x1, int y1)
{
	logf("ROADJAM %d,%d - %d,%d at tick %u calmin %lld\n", x0, y0, x1, y1, W->get_ticks(), (long long)W->get_calendar_minutes());
	// tiles
	for(  int y=y0;  y<=y1;  y++  ) for(  int x=x0;  x<=x1;  x++  ) {
		const planquadrat_t *pl = W->access(koord(x, y));
		if(  !pl  ) continue;
		for(  uint8 bi=0;  bi<pl->get_boden_count();  bi++  ) {
			grund_t *gr = pl->get_boden_bei(bi);
			if(  !gr  ||  !gr->get_weg(road_wt)  ) continue;
			char buf[2048];
			road_tile_info(gr->get_pos(), buf);
			logf("  T %s%s\n", gr->get_pos().get_str(), buf);
		}
	}
	// convoys
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		if(  cnv->get_vehicle_count()==0  ||  cnv->front()->get_waytype()!=road_wt  ) continue;
		const koord3d p = cnv->front()->get_pos();
		if(  p.x<x0 || p.x>x1 || p.y<y0 || p.y>y1  ) continue;
		char b[256]; describe_obj(cnv->get_blocked_by(), b);
		const vehicle_t *f = cnv->front();
		const route_t *r = cnv->get_route();
		halthandle_t tgt = cnv->get_schedule() ? haltestelle_t::get_halt(cnv->get_schedule()->get_current_entry().pos, cnv->get_owner()) : halthandle_t();
		char bp[32]; strcpy(bp, cnv->get_blocked_by_pos().get_str());
		logf("C %d [%s] %s front %s dir %d speed %d len %d ridx %d/%d target %s blocked_by %s at %s overtaking %d waiting %d\n",
			cnv.get_id(), cnv->get_name(), state_name(cnv->get_state()), p.get_str(), (int)f->get_direction(), (int)cnv->get_akt_speed(), (int)cnv->get_tile_length(),
			(int)f->get_route_index(), (int)r->get_count(), tgt.is_bound() ? tgt->get_name() : "-", b, bp, (int)cnv->is_overtaking(), (int)cnv->is_waiting());
		for(  uint32 i=f->get_route_index() > 0 ? f->get_route_index()-1 : 0;  i<r->get_count()  &&  i<f->get_route_index()+6u;  i++  ) {
			char buf[2048];
			road_tile_info(r->at(i), buf);
			logf("    %s %s%s\n", i==f->get_route_index() ? ">" : " ", r->at(i).get_str(), buf);
		}
		if(  r->get_count()>0  ) logf("    route end %s\n", r->back().get_str());
	}
}
// ---- end road jam ----

static void cmd_stationmaps(const char *name, int margin)
{
	if(  margin<=0  ) margin = 6;
	linehandle_t line;
	for(  int p=0;  p<MAX_PLAYER_COUNT  &&  !line.is_bound();  p++  ) {
		player_t *pl = W->get_player(p);
		if(  !pl  ) continue;
		vector_tpl<linehandle_t> l;
		pl->simlinemgmt.get_lines(simline_t::trainline, &l);
		FOR(vector_tpl<linehandle_t>, const ln, l) if(  strstr(ln->get_name(), name)  ) { line = ln; break; }
	}
	if(  !line.is_bound()  ) { logf("no train line '%s'\n", name); return; }
	const schedule_t *sch = line->get_schedule();
	player_t *owner = line->get_owner();
	std::map<koord3d,int,ll_less> stops;
	for(  uint8 i=0;  i<sch->get_count();  i++  ) stops[sch->entries[i].pos] = i;
	vector_tpl<halthandle_t> halts;
	for(  uint8 i=0;  i<sch->get_count();  i++  ) {
		halthandle_t h = haltestelle_t::get_halt(sch->entries[i].pos, owner);
		if(  h.is_bound()  ) halts.append_unique(h);
	}
	logf("Legend: one cell = one tile, two characters: track, then a sign letter or '*' where a line stop entry lies.\n");
	logf("  track: ─ │ └ ┘ ┌ ┐ straight and curves, ├ ┤ ┬ ┴ ┼ switches, ╴╵╶╷ buffer stop/end, ═ ║ platform tile of a station,\n");
	logf("         ≡ platform tile of another halt, D depot, # more than one track level on this square\n");
	logf("  signs: P platform signal, L station boundary (LT), C choose signal, E end of choose, A autoblock, S plain signal,\n");
	logf("         B block post, V presignal, R priority signal, G long block, O one-way sign. Directions are listed under each map.\n");
	logf("  north is up, x grows to the right, y grows downwards.\n");
	FOR(vector_tpl<halthandle_t>, const h, halts) {
		sint16 x0 = 32000, y0 = 32000, x1 = -1, y1 = -1;
		int rail_tiles = 0;
		FOR(slist_tpl<haltestelle_t::tile_t>, const &t, h->get_tiles()) {
			const grund_t *gr = t.grund;
			if(  !gr->get_weg(track_wt)  ) continue;
			rail_tiles++;
			const koord k = gr->get_pos().get_2d();
			x0 = min(x0, k.x); y0 = min(y0, k.y); x1 = max(x1, k.x); y1 = max(y1, k.y);
		}
		if(  !rail_tiles  ) continue;
		x0 -= margin; y0 -= margin; x1 += margin; y1 += margin;
		if(  x1-x0>110  ) { const int c = (x0+x1)/2; x0 = c-55; x1 = c+55; }
		if(  y1-y0>70  ) { const int c = (y0+y1)/2; y0 = c-35; y1 = c+35; }
		logf("\n==== %s  (%d rail tiles, map x %d..%d, y %d..%d) ====\n", h->get_name(), rail_tiles, x0, x1, y0, y1);
		// ruler
		logf("      ");
		for(  int x=x0;  x<=x1;  x++  ) logf("%s", x%10==0 ? "| " : "  ");
		logf("\n      ");
		for(  int x=x0;  x<=x1;  x++  ) { if(  x%10==0  ) { char b[8]; sprintf(b, "%d", x); logf("%-20s", b); x += 9; } else logf("  "); }
		logf("\n");
		std::vector<std::string> legend;
		for(  int y=y0;  y<=y1;  y++  ) {
			std::string row;
			bool any = false;
			for(  int x=x0;  x<=x1;  x++  ) {
				const planquadrat_t *pl = W->access(koord(x, y));
				const grund_t *gr = NULL;
				int levels = 0;
				if(  pl  ) for(  uint8 bi=0;  bi<pl->get_boden_count();  bi++  ) {
					grund_t *g = pl->get_boden_bei(bi);
					if(  g  &&  g->get_weg(track_wt)  ) { levels++; if(  !gr  ||  g->get_halt()==h  ) gr = g; }
				}
				if(  !gr  ) { row += "  "; continue; }
				any = true;
				const schiene_t *sw = (const schiene_t *)gr->get_weg(track_wt);
				const ribi_t::ribi r = sw->get_ribi_unmasked();
				if(  gr->get_depot()  ) row += "D";
				else if(  levels>1  ) row += "#";
				else if(  gr->get_halt().is_bound()  &&  gr->get_halt()!=h  ) row += "\xe2\x89\xa1";   // ≡
				else row += ll_track_glyph(r, gr->get_halt()==h);
				const roadsign_t *rs = gr->find<signal_t>();
				if(  !rs  ) rs = gr->find<roadsign_t>();
				if(  rs  ) {
					row += ll_sign_letter(rs->get_desc());
					char ap[8] = "";
					if(  rs->applies_to(ribi_t::north)  ) strcat(ap, "N");
					if(  rs->applies_to(ribi_t::east)  ) strcat(ap, "E");
					if(  rs->applies_to(ribi_t::south)  ) strcat(ap, "S");
					if(  rs->applies_to(ribi_t::west)  ) strcat(ap, "W");
					char s[256]; sprintf(s, "  %c at %d,%d: %s '%s', applies to trains leaving %s", ll_sign_letter(rs->get_desc()), x, y, ll_sign_kind(rs->get_desc()), rs->get_desc()->get_name(), ap[0] ? ap : "-");
					legend.push_back(s);
				}
				else if(  stops.count(gr->get_pos())  ) row += "*";
				else row += " ";
				if(  sw->get_ribi_maske()  ) { char m[8]; ll_dirs(sw->get_ribi_maske(), m); char s[96]; sprintf(s, "  one-way mask %s at %d,%d", m, x, y); legend.push_back(s); }
				if(  levels>1  ) { char s[96]; sprintf(s, "  # at %d,%d: %d track levels (bridge/tunnel)", x, y, levels); legend.push_back(s); }
			}
			if(  any  ) { while(  !row.empty()  &&  row[row.size()-1]==' '  ) row.erase(row.size()-1); logf("%5d %s\n", y, row.c_str()); }
		}
		for(  size_t i=0;  i<legend.size();  i++  ) logf("%s\n", legend[i].c_str());
		logf("  lines serving this stop:");
		FOR(vector_tpl<linehandle_t>, const rl, h->registered_lines) logf(" '%s' (%d trains)", rl->get_name(), (int)rl->count_convoys());
		logf("\n");
		// stop entries of the line here
		for(  uint8 i=0;  i<sch->get_count();  i++  ) if(  haltestelle_t::get_halt(sch->entries[i].pos, owner)==h  ) logf("  * schedule entry %d at %s\n", i, sch->entries[i].pos.get_str());
	}
}


static void cmd_mergehalt(int x1, int y1, int x2, int y2)
{
	halthandle_t a = haltestelle_t::get_halt( ground(x1,y1)->get_pos(), PL );
	halthandle_t b = haltestelle_t::get_halt( ground(x2,y2)->get_pos(), PL );
	if(  !a.is_bound()  ||  !b.is_bound()  ) { logf("ERROR mergehalt: no halt\n"); failures++; return; }
	if(  a!=b  ) a->merge_halt( b );
	logf("mergehalt %s <- %d,%d\n", a->get_name(), x2, y2);
}

static void cmd_halts()
{
	FOR(vector_tpl<halthandle_t>, h, haltestelle_t::get_alle_haltestellen()) {
		const koord3d p = h->get_basis_pos3d();
		logf("HALT %d '%s' tiles %d at %s\n", h.get_id(), h->get_name(), (int)h->get_tiles().get_count(), p.get_str());
	}
}

// --- line 062 test helpers ---
static void cmd_useline(int id, const char *name)
{
	for(  int i=0;  i<MAX_PLAYER_COUNT;  i++  ) {
		player_t *pl = W->get_player(i);
		if(  !pl  ) continue;
		vector_tpl<linehandle_t> all;
		pl->simlinemgmt.get_lines( simline_t::line, &all );
		FOR(vector_tpl<linehandle_t>, l, all) {
			if(  l.get_id()==id  ) {
				lines[name] = l;
				PL = pl;
				logf("useline %d '%s' as %s, %d convoys, %d entries\n", id, l->get_name(), name, (int)l->count_convoys(), (int)l->get_schedule()->get_count());
				return;
			}
		}
	}
	logf("ERROR no line %d\n", id);
	failures++;
}

static void cmd_cnvveh(const char *pat)
{
	int n = 0;
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		const char *ln = cnv->get_line().is_bound() ? cnv->get_line()->get_name() : "";
		if(  cnv->get_vehicle_count()==0  ||  cnv->front()->get_waytype()!=track_wt  ) continue;
		if(  !strstr(cnv->get_name(), pat)  &&  !strstr(ln, pat)  ) continue;
		logf("CNV %d '%s' line '%s' len %d tiles %d power %d speed %d electric-only %d:", cnv.get_id(), cnv->get_name(), ln, (int)cnv->get_length(), (int)cnv->get_tile_length(), (int)cnv->get_sum_power(), speed_to_kmh(cnv->get_min_top_speed()), (int)cnv->needs_electrification());
		for(  uint8 i=0;  i<cnv->get_vehicle_count();  i++  ) logf(" %s", cnv->get_vehikel(i)->get_desc()->get_name());
		logf("\n");
		if(  ++n>=60  ) break;
	}
}

static void cmd_copyveh(int id)
{
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		if(  cnv.get_id()==id  ) {
			vehicles.clear();
			for(  uint8 i=0;  i<cnv->get_vehicle_count();  i++  ) vehicles.push_back( cnv->get_vehikel(i)->get_desc() );
			logf("copyveh %d: %d vehicles, length %d (%d tiles)\n", id, (int)vehicles.size(), (int)cnv->get_length(), (int)cnv->get_tile_length());
			return;
		}
	}
	logf("ERROR no convoy %d\n", id);
	failures++;
}

// --- assertions: a failed one is logged as FAIL and counts as a failure ------------------------

// pattern: * for every convoy, else part of the convoy's name or the whole name of its line
static bool cnv_matches(convoihandle_t cnv, const char *pat)
{
	if(  pat==NULL  ) {
		return false;
	}
	if(  !strcmp( pat, "*" )  ) {
		return true;
	}
	return strstr( cnv->get_name(), pat )!=NULL  ||  (cnv->get_line().is_bound()  &&  !strcmp( cnv->get_line()->get_name(), pat ));
}

static bool compare(sint64 value, const char *op, sint64 limit)
{
	if(  !strcmp( op, ">=" )  ) return value >= limit;
	if(  !strcmp( op, "<=" )  ) return value <= limit;
	if(  !strcmp( op, "==" )  ) return value == limit;
	if(  !strcmp( op, ">" )  ) return value > limit;
	if(  !strcmp( op, "<" )  ) return value < limit;
	logf("ERROR unknown comparison %s\n", op);
	failures++;
	return false;
}

// a counter of the run so far (see check): stops, couplings, claims, holds, follows, parks add up over the
// convoys, offstation (longest stand outside a station, minutes) and sectionwait (longest wait at a
// platform signal or station boundary, minutes) take the largest
static bool watch_value(const watch_t &w, const char *field, sint64 &value, bool &sum)
{
	sum = true;
	if(  !strcmp( field, "stops" )  ) value = w.stops_done;
	else if(  !strcmp( field, "couplings" )  ) value = w.couplings;
	else if(  !strcmp( field, "claims" )  ) value = w.claims;
	else if(  !strcmp( field, "holds" )  ) value = w.holds;
	else if(  !strcmp( field, "follows" )  ) value = w.follows;
	else if(  !strcmp( field, "parks" )  ) value = w.parks;
	else if(  !strcmp( field, "stands" )  ) value = w.stands;
	else if(  !strcmp( field, "waits" )  ) value = w.waits;
	else if(  !strcmp( field, "lanes" )  ) value = w.lanes;
	else if(  !strcmp( field, "queues" )  ) value = w.queues;
	else if(  !strcmp( field, "standwaits" )  ) value = w.standwaits;
	else {
		sum = false;
		if(  !strcmp( field, "maxdelay" )  ) value = w.max_delay;
		else if(  !strcmp( field, "offstation" )  ) value = w.max_off_station;
		else if(  !strcmp( field, "sectionwait" )  ) value = w.sw_max;
		else return false;
	}
	return true;
}

// expect PAT FIELD OP N: the convoys matching PAT together; expect_each: every one of them
static void cmd_expect(const char *pat, const char *field, const char *op, int limit, bool each)
{
	if(  pat==NULL  ||  field==NULL  ||  op==NULL  ) {
		logf("ERROR expect needs PATTERN FIELD OP NUMBER\n");
		failures++;
		return;
	}
	int n = 0;
	sint64 total = 0;
	bool sum = true;
	std::string bad;
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		if(  cnv->get_vehicle_count()==0  ||  !cnv_matches( cnv, pat )  ) continue;
		sint64 v = 0;
		if(  !watch_value( watch[cnv.get_id()], field, v, sum )  ) {
			logf("ERROR unknown expect field %s\n", field);
			failures++;
			return;
		}
		n++;
		total = sum ? total + v : (v > total ? v : total);
		if(  each  &&  !compare( v, op, limit )  ) {
			char b[64];
			sprintf( b, " %s=%lld", cnv->get_name(), (long long)v );
			bad += b;
		}
	}
	const bool ok = n>0  &&  (each ? bad.empty() : compare( total, op, limit ));
	if(  ok  ) {
		logf("ok   expect%s %s %s %s %d (%s %lld over %d convoys)\n", each ? "_each" : "", pat, field, op, limit, sum ? "sum" : "max", (long long)total, n);
	}
	else {
		if(  n==0  ) {
			logf("FAIL expect%s %s %s %s %d: no convoy matches\n", each ? "_each" : "", pat, field, op, limit);
		}
		else if(  each  ) {
			logf("FAIL expect_each %s %s %s %d:%s\n", pat, field, op, limit, bad.c_str());
		}
		else {
			logf("FAIL expect %s %s %s %d: %s %lld over %d convoys\n", pat, field, op, limit, sum ? "sum" : "max", (long long)total, n);
		}
		failures++;
	}
}

// expect_parkedat PATTERN X Y OP N: how often the matching convoys parked in a layover bay with their front
// at X,Y (baywatch on)
static void cmd_expect_parkedat(const char *pat, int x, int y, const char *op, int limit)
{
	if(  pat==NULL  ||  op==NULL  ) {
		logf("ERROR expect_parkedat needs PATTERN X Y OP NUMBER\n");
		failures++;
		return;
	}
	char k[32];
	sprintf( k, "%d,%d", x, y );
	int n = 0, total = 0;
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		if(  cnv->get_vehicle_count()==0  ||  !cnv_matches( cnv, pat )  ) continue;
		n++;
		std::map<std::string, int> &m = bay_parked_at[cnv.get_id()];
		if(  m.count(k)  ) total += m[k];
	}
	if(  n>0  &&  compare( total, op, limit )  ) {
		logf("ok   expect_parkedat %s %s %s %d (%d over %d convoys)\n", pat, k, op, limit, total, n);
	}
	else {
		logf("FAIL expect_parkedat %s %s %s %d: %d over %d convoys\n", pat, k, op, limit, total, n);
		failures++;
	}
}

// expect_stuck OP N: the count of the last stuck command
static void cmd_expect_stuck(const char *op, int limit)
{
	if(  last_stuck<0  ) {
		logf("FAIL expect_stuck: no stuck count yet (call stuck twice)\n");
		failures++;
	}
	else if(  op==NULL  ||  !compare( last_stuck, op, limit )  ) {
		logf("FAIL expect_stuck %s %d: %d stuck\n", op ? op : "?", limit, last_stuck);
		failures++;
	}
	else {
		logf("ok   expect_stuck %s %d (%d)\n", op, limit, last_stuck);
	}
}

// expect_tracks X Y OP N: the tracks the single-track and keep-a-track rules count for trains at the halt
// on that tile (get_station_tracks)
static void cmd_expect_tracks(int x, int y, const char *op, int limit)
{
	grund_t *gr = ground(x, y);
	const halthandle_t halt = gr ? gr->get_halt() : halthandle_t();
	if(  !halt.is_bound()  ||  op==NULL  ) {
		logf("ERROR expect_tracks needs a halt at X Y, and OP N\n");
		failures++;
		return;
	}
	const int n = rail_vehicle_t::count_station_tracks( halt, track_wt, track_wt );
	if(  compare( n, op, limit )  ) {
		logf("ok   expect_tracks %d,%d %s %d (%d at %s)\n", x, y, op, limit, n, halt->get_name());
	}
	else {
		logf("FAIL expect_tracks %d,%d %s %d: %d tracks at %s\n", x, y, op, limit, n, halt->get_name());
		failures++;
	}
}

// ---- platforms (simplatform.h) ----

// the lines of a platform as one text: "Ex1,RJ>Olomouc hl.n.|S3>Bělotín" (+arr:79), next stop names as the board shows them
static std::string platform_lines_text(const platform_t *p)
{
	std::string t;
	vector_tpl<platform_run_t> runs;
	FOR( vector_tpl<platform_group_t *>, const g, p->groups ) {
		if(  !t.empty()  ) t += "|";
		platforms_t::get_runs( g->members, false, runs );
		for(  uint32 k = 0;  k < runs[0].chips.get_count();  k++  ) {
			if(  k  ) t += ",";
			t += runs[0].chips[k]->number;
		}
		t += ">";
		t += g->next_name;
	}
	if(  !p->arrivals.empty()  ) {
		if(  !t.empty()  ) t += "|";
		t += "arr:";
		platforms_t::get_runs( p->arrivals, false, runs );
		for(  uint32 k = 0;  k < runs[0].chips.get_count();  k++  ) {
			if(  k  ) t += ",";
			t += runs[0].chips[k]->number;
		}
	}
	return t;
}

static halthandle_t halt_at(int x, int y)
{
	// numbers of stops built since the last step come with the next world step (platforms_t::step)
	platforms_t::step();
	grund_t *gr = W->lookup_kartenboden( koord(x, y) );
	if(  gr  &&  gr->get_halt().is_bound()  ) {
		return gr->get_halt();
	}
	if(  const planquadrat_t *pl = W->access( x, y )  ) {
		for(  uint8 i = 0;  i < pl->get_boden_count();  i++  ) {
			if(  pl->get_boden_bei(i)->get_halt().is_bound()  ) {
				return pl->get_boden_bei(i)->get_halt();
			}
		}
	}
	return halthandle_t();
}

// the platform of a stop with tile x,y (a stand: the one of travel direction d, N/E/S/W, "-" any)
static const platform_t *platform_at(int x, int y, const char *d, halthandle_t &halt)
{
	halt = halt_at( x, y );
	if(  !halt.is_bound()  ) {
		return NULL;
	}
	const vector_tpl<platform_t *> &list = halt->get_platforms();
	for(  uint32 i = 0;  i < list.get_count();  i++  ) {
		const platform_t *p = list[i];
		bool here = false;
		FOR( vector_tpl<koord3d>, const &k, p->tiles ) {
			here |= k.x == x  &&  k.y == y;
		}
		if(  here  &&  (d == NULL  ||  d[0] == '-'  ||  p->kind != platform_t::STAND  ||  p->dir == dir_of( d ))  ) {
			return p;
		}
	}
	return NULL;
}

// platforms X Y: every platform of the stop with that tile, its number, tiles and lines
static void cmd_platforms(int x, int y)
{
	const halthandle_t halt = halt_at( x, y );
	if(  !halt.is_bound()  ) {
		logf("ERROR platforms: no stop at %d,%d\n", x, y);
		failures++;
		return;
	}
	const vector_tpl<platform_t *> &list = halt->get_platforms();
	logf("platforms of %s: %d\n", halt->get_name(), (int)list.get_count());
	FOR( vector_tpl<platform_t *>, const p, list ) {
		char ax[8];
		ll_dirs( p->axis, ax );
		logf("  %-5s %-4s %d,%d..%d,%d axis %s dir %s%s: %s\n", p->kind == platform_t::TRACK ? "track" : p->kind == platform_t::STAND ? "stand" : "other",
			p->number, p->tiles[0].x, p->tiles[0].y, p->tiles.back().x, p->tiles.back().y, ax, p->dir ? ll_dir( p->dir ) : "-", p->dead_end ? " dead end" : "",
			platform_lines_text( p ).c_str());
		FOR( vector_tpl<platform_group_t *>, const g, p->groups ) {
			logf("      > %s%s%s%s out %s:", g->next_name, g->has_heading() ? " heading " : "", g->has_heading() ? g->heading_name : "", g->name_shown ? "" : " (not named)", g->out ? ll_dir( g->out ) : "?");
			vector_tpl<platform_run_t> runs;
			platforms_t::get_runs( g->members, true, runs );
			FOR( vector_tpl<platform_run_t>, const &r, runs ) {
				logf(" [");
				for(  uint32 k = 0;  k < r.chips.get_count();  k++  ) logf("%s%s%s", k ? "," : "", r.chips[k]->number, r.chips[k]->starts ? "*" : "");
				logf(" %s]", r.destination);
			}
			logf("\n");
		}
	}
}

// expect_platform X Y D NUMBER: the platform with tile X,Y (stand: travel direction D, "-" for tracks) has that number ("-" none)
static void cmd_expect_platform(int x, int y, const char *d, const char *number)
{
	halthandle_t halt;
	const platform_t *p = platform_at( x, y, d, halt );
	const char *want = number  &&  strcmp( number, "-" ) ? number : "";
	if(  p  &&  !strcmp( p->number, want )  ) {
		logf("ok   expect_platform %d,%d %s %s\n", x, y, d, number);
	}
	else {
		logf("FAIL expect_platform %d,%d %s %s: %s\n", x, y, d, number, p ? p->number : "no platform");
		failures++;
	}
}

// expect_lines X Y D TEXT...: the lines of that platform as platform_lines_text gives them
static void cmd_expect_lines(int x, int y, const char *d, const std::string &want)
{
	halthandle_t halt;
	const platform_t *p = platform_at( x, y, d, halt );
	const std::string have = p ? platform_lines_text( p ) : std::string("no platform");
	if(  have == want  ) {
		logf("ok   expect_lines %d,%d %s %s\n", x, y, d, want.c_str());
	}
	else {
		logf("FAIL expect_lines %d,%d %s: want '%s', have '%s'\n", x, y, d, want.c_str(), have.c_str());
		failures++;
	}
}

// expect_display X Y D TEXT: the platform display (and platform window) of that platform shows TEXT in "line destination"
// (get_next_platform_departure; "-" for nothing)
static void cmd_expect_display(int x, int y, const char *d, const std::string &want)
{
	halthandle_t halt;
	const platform_t *p = platform_at( x, y, d, halt );
	gui_departure_board_view_t::platform_departure_t dep;
	std::string have = "-";
	if(  p  &&  gui_departure_board_view_t::get_next_platform_departure( halt, p, dep )  ) {
		have = std::string(dep.line_number) + " " + dep.destination;
	}
	const bool ok = want == "-" ? have == "-" : have.find( want ) != std::string::npos;
	logf("%s expect_display %d,%d %s %s (shows '%s %s')\n", ok ? "ok  " : "FAIL", x, y, d, want.c_str(), dep.time, have.c_str());
	if(  !ok  ) failures++;
}

// expect_card X Y D [dest] TEXT: what the card of that platform says at the normal zoom (platform_cards_t::get_card_text),
// "dest" with destinations
static void cmd_expect_card(int x, int y, const char *d, bool with_destinations, const std::string &want)
{
	halthandle_t halt;
	const platform_t *p = platform_at( x, y, d, halt );
	cbuffer_t buf;
	if(  p  ) {
		platform_cards_t::get_card_text( buf, p, with_destinations );
	}
	const std::string have = p ? std::string( buf.get_str() ) : std::string("no platform");
	if(  have == want  ) {
		logf("ok   expect_card %d,%d %s %s\n", x, y, d, want.c_str());
	}
	else {
		logf("FAIL expect_card %d,%d %s: want '%s', have '%s'\n", x, y, d, want.c_str(), have.c_str());
		failures++;
	}
}

// expect_heading X Y D TEXT: the groups of the platform as "next>heading|next>heading" (heading: what the cards call
// the group, the next stop unless a clearly more important stop lies ahead of all its lines)
static void cmd_expect_heading(int x, int y, const char *d, const std::string &want)
{
	halthandle_t halt;
	const platform_t *p = platform_at( x, y, d, halt );
	std::string have = p ? "" : "no platform";
	if(  p  ) {
		FOR( vector_tpl<platform_group_t *>, const g, p->groups ) {
			if(  !have.empty()  ) have += "|";
			have += std::string( g->next_name ) + ">" + g->heading_name;
		}
	}
	if(  have == want  ) {
		logf("ok   expect_heading %d,%d %s %s\n", x, y, d, want.c_str());
	}
	else {
		logf("FAIL expect_heading %d,%d %s: want '%s', have '%s'\n", x, y, d, want.c_str(), have.c_str());
		failures++;
	}
}

// expect_sign PAT TEXT: some convoy matching PAT shows TEXT in the destination of its sign (convoy_sign_t, as over the
// vehicle and in the convoy window), "-" for none ("Not in service")
static void cmd_expect_sign(const char *pat, const std::string &text)
{
	std::string seen;
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		if(  cnv->get_vehicle_count()==0  ||  !cnv_matches( cnv, pat )  ) continue;
		convoy_sign_t sign;
		const bool has = sign.update( cnv );
		const char *dest = has ? sign.destination : "";
		seen += std::string(" ") + cnv->get_name() + ":" + (dest[0] ? dest : "-");
		if(  text=="-" ? dest[0]==0 : strstr( dest, text.c_str() )!=NULL  ) {
			logf("ok   expect_sign %s %s\n", pat, text.c_str());
			return;
		}
	}
	logf("FAIL expect_sign %s %s:%s\n", pat, text.c_str(), seen.c_str());
	failures++;
}

// expect_board X Y trains|others has|lacks TEXT: a row of that board of the stop on the tile shows TEXT ("_" for a space)
// in "number | train | destination | via" (lacks: none does); TEXT "-" with has: the board has no rows; show: list them
static void cmd_expect_board(int x, int y, const char *kind_name, const char *mode, const char *text_in)
{
	const halthandle_t h = halt_at( x, y );
	if(  !h.is_bound()  ||  !kind_name  ||  !mode  ||  !text_in  ) {
		logf("ERROR expect_board %d %d\n", x, y);
		failures++;
		return;
	}
	std::string text = text_in;
	for(  size_t i=0;  i<text.size();  i++  ) if(  text[i]=='_'  ) text[i] = ' ';
	gui_departure_board_view_t board;
	board.set_kind( !strcmp( kind_name, "trains" ) ? gui_departure_board_view_t::KIND_TRAINS : gui_departure_board_view_t::KIND_OTHERS );
	board.set_halt( h );
	std::string seen;
	bool found = false;
	for(  uint32 i=0;  i<board.get_row_count();  i++  ) {
		const gui_departure_board_view_t::row_t &r = board.get_row( i );
		uint8 entry;
		const char *number, *dest, *via;
		board.get_row_texts( r, entry, number, dest, via );
		const std::string row = std::string(number) + " | " + r.train + " | " + dest + " | " + via;
		seen += "\n    " + row + "   [line " + (r.line.is_bound() ? r.line->get_name() : "-") + ", convoy " + (r.cnv.is_bound() ? r.cnv->get_name() : "-") + "]";
		found |= row.find( text ) != std::string::npos;
	}
	if(  !strcmp( mode, "show" )  ) {   // expect_board X Y KIND show -: only list the rows
		logf("board %s %s (%u rows)%s\n", h->get_name(), kind_name, board.get_row_count(), seen.c_str());
		return;
	}
	const bool want = !strcmp( mode, "has" );
	const bool ok = text=="-" ? board.get_row_count()==0 : found==want;
	logf("%s expect_board %d %d %s %s %s (%u rows)%s\n", ok ? "ok  " : "FAIL", x, y, kind_name, mode, text.c_str(), board.get_row_count(), ok ? "" : seen.c_str());
	if(  !ok  ) failures++;
}

// expect_platform_state PAT STATE NUMBER: some convoy matching PAT leaves its current stop from the platform with that
// number (* any), as the boards show it: planned (the schedule's track), confirmed (standing there or reserved into it) or
// changed (confirmed, not the planned one)
static void cmd_expect_platform_state(const char *pat, const char *state, const char *number)
{
	std::string seen;
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		if(  cnv->get_vehicle_count()==0  ||  !cnv_matches( cnv, pat )  ||  cnv->get_schedule()==NULL  ) continue;
		const schedule_t *sch = cnv->get_schedule();
		halthandle_t halt = haltestelle_t::get_halt( sch->get_current_entry().pos, cnv->get_owner() );
		if(  !halt.is_bound()  ) continue;
		sint32 planned = -1, now = -1;
		platforms_t::get_platforms_of( halt, sch, sch->get_current_stop(), cnv->get_line(), cnv.get_rep(), planned, now );
		const vector_tpl<platform_t *> &list = halt->get_platforms();
		const sint32 at = now >= 0 ? now : planned;
		const char *st = now < 0 ? "planned" : (planned >= 0  &&  strcmp( list[now]->number, list[planned]->number ) ? "changed" : "confirmed");
		const char *num = at >= 0 ? list[at]->number : "-";
		seen += std::string(" ") + cnv->get_name() + ":" + st + "/" + num;
		if(  !strcmp( st, state )  &&  (!strcmp( num, number )  ||  !strcmp( number, "*" ))  ) {
			logf("ok   expect_platform_state %s %s %s\n", pat, state, number);
			return;
		}
	}
	logf("FAIL expect_platform_state %s %s %s:%s\n", pat, state, number, seen.c_str());
	failures++;
}

// platformsign NAME X Y DIRS [ctrl]: a platform display or track sign (pak object) on that stop tile, turned until it
// serves DIRS (e.g. E, W or EW for both kerbs; - leaves it as built); with ctrl: Ctrl+click, one on every track or
// stand of the stop
static void cmd_platform_sign(const char *name, int x, int y, const char *d, bool ctrl)
{
	grund_t *gr = ground( x, y );
	if(  gr == NULL  ) {
		return;
	}
	ribi_t::ribi want = 0;
	for(  const char *c = d;  c  &&  *c;  c++  ) {
		want |= dir_of( c );
	}
	for(  int click = 0;  click < 4;  click++  ) {
		const roadsign_t *rs = gr->find<roadsign_t>();
		if(  rs  &&  !ctrl  &&  (want == 0  ||  rs->get_dir() == want)  ) {
			logf("platformsign %s %d,%d dir %d\n", name, x, y, (int)rs->get_dir());
			return;
		}
		tool_t *t = tool_t::general_tool[TOOL_BUILD_ROADSIGN];
		t->set_default_param( keepstr(name) );
		t->flags = 0;
		t->init( PL );
		t->flags = ctrl ? tool_t::WFL_CTRL : 0;
		const char *err = t->work( PL, gr->get_pos() );
		t->exit( PL );
		t->flags = 0;
		if(  err  &&  *err  ) {
			logf("ERROR platformsign %s at %d,%d: %s\n", name, x, y, translator::translate(err));
			failures++;
			return;
		}
		if(  ctrl  ) {
			logf("platformsign %s %d,%d on every platform\n", name, x, y);
			return;
		}
	}
	logf("ERROR platformsign %s at %d,%d could not be turned to %s\n", name, x, y, d);
	failures++;
}

// platformnumber X Y D TEXT: give the platform that number ("-": none), as the Platforms tab does
static void cmd_platform_number(int x, int y, const char *d, const char *text)
{
	halthandle_t halt;
	const platform_t *p = platform_at( x, y, d, halt );
	if(  p == NULL  ) {
		logf("ERROR platformnumber: no platform at %d,%d %s\n", x, y, d);
		failures++;
		return;
	}
	halt->set_platform_number( p->get_anchor(), p->kind == platform_t::STAND ? p->dir : 0, strcmp( text, "-" ) ? text : "" );
	logf("platformnumber %d,%d %s %s\n", x, y, d, text);
}

// numberstands X Y digits|letters [empty] [all]: "Stands 1, 2, 3" / "A, B, C" of the Platforms tab for the stop on that
// tile, through the platform tool as the button sends it (s,HALT,LETTERS,EMPTY,ALL); empty: also the stands no line uses;
// all: every stand anew (Shift+click), else only stands without a number get the next free one
static void cmd_number_stands(int x, int y, const char *kind, bool empty, bool all)
{
	const grund_t *gr = W->lookup_kartenboden( koord( x, y ) );
	const halthandle_t halt = gr ? gr->get_halt() : halthandle_t();
	if(  !halt.is_bound()  ) {
		logf("ERROR numberstands: no stop at %d,%d\n", x, y);
		failures++;
		return;
	}
	char param[64];
	sprintf( param, "s,%u,%d,%d,%d", halt.get_id(), strcmp( kind, "letters" ) == 0 ? 1 : 0, empty ? 1 : 0, all ? 1 : 0 );
	tool_t *tool = create_tool( TOOL_CHANGE_PLATFORMS | SIMPLE_TOOL );
	tool->set_default_param( param );
	tool->init( W->get_active_player() );
	delete tool;
	logf("numberstands %d,%d %s%s%s\n", x, y, kind, empty ? " empty" : "", all ? " all" : "");
}

// expect_state PAT STATE: some convoy matching PAT is in that state now (state_name)
// expect_wait PAT TEXT...: the wait text of some convoy matching PAT (convoy window) contains TEXT
static void cmd_expect_now(const char *pat, const std::string &what, bool wait_text)
{
	int n = 0;
	std::string seen;
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		if(  cnv->get_vehicle_count()==0  ||  !cnv_matches( cnv, pat )  ) continue;
		n++;
		std::string have;
		if(  wait_text  ) {
			cbuffer_t wb;
			cnv->append_wait_reason( wb );
			have = (const char *)wb;
		}
		else {
			have = state_name( cnv->get_state() );
		}
		if(  wait_text ? have.find( what )!=std::string::npos : have==what  ) {
			logf("ok   expect_%s %s %s (%s)\n", wait_text ? "wait" : "state", pat, what.c_str(), cnv->get_name());
			return;
		}
		if(  seen.size()<400  ) seen += std::string(" ") + cnv->get_name() + ": " + (have.empty() ? "-" : have) + ";";
	}
	logf("FAIL expect_%s %s %s:%s\n", wait_text ? "wait" : "state", pat ? pat : "?", what.c_str(), n==0 ? " no convoy matches" : seen.c_str());
	failures++;
}

// expect_front PATTERN X Y: some matching convoy has its front vehicle on tile X,Y now
static void cmd_expect_front(const char *pat, int x, int y)
{
	std::string seen;
	FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
		if(  cnv->get_vehicle_count()==0  ||  !cnv_matches( cnv, pat )  ) continue;
		const koord3d p = cnv->front()->get_pos();
		if(  p.x==x  &&  p.y==y  ) {
			logf("ok   expect_front %s %d,%d (%s)\n", pat, x, y, cnv->get_name());
			return;
		}
		if(  seen.size()<400  ) seen += std::string(" ") + cnv->get_name() + ": " + p.get_str() + ";";
	}
	logf("FAIL expect_front %s %d,%d:%s\n", pat ? pat : "?", x, y, seen.empty() ? " no convoy matches" : seen.c_str());
	failures++;
}

// --- regions (documentation/fork-regions-plan.md) ---------------------------------------------

static stadt_t *find_town(const char *name)
{
	FOR(weighted_vector_tpl<stadt_t*>, const s, W->get_cities()) {
		if(  name  &&  (!strcmp( s->get_full_name(), name )  ||  !strcmp( s->get_name(), name ))  ) return s;
	}
	logf("ERROR no town %s\n", name ? name : "?");
	failures++;
	return NULL;
}

// town NAME X Y CITIZENS: found a town (as the Found new city tool) and name it
static void cmd_town(const char *name, int x, int y, int citizens)
{
	stadt_t *s = new stadt_t( W->get_public_player(), koord(x, y), citizens );
	if(  s->get_buildings() == 0  ) {
		delete s;
		logf("ERROR town %s at %d,%d: unsuitable ground\n", name, x, y);
		failures++;
		return;
	}
	W->add_city( s );
	s->finish_rd();
	s->set_name( name );
	logf("town %s at %d,%d: %d buildings, %d citizens, region %s\n", name, s->get_pos().x, s->get_pos().y,
		(int)s->get_buildings(), (int)s->get_einwohner(), region_manager_t::get_name( s->get_region() ));
}

// the ring of town o as seen from town s (as stadt_t::recalc_rings counts it), -1 for s itself
static int ring_of(const stadt_t *s, const stadt_t *o)
{
	if(  s == o  ) return -1;
	uint16 a[region_manager_t::MAX_DEPTH], b[region_manager_t::MAX_DEPTH];
	const uint8 da = region_manager_t::get_path( s->get_region(), a );
	const uint8 db = region_manager_t::get_path( o->get_region(), b );
	uint8 c = 0;
	while(  c < da  &&  c < db  &&  a[c] == b[c]  ) c++;
	return da - c;
}

// destshares NAME: in town and per ring (per mille of all trips), the towns of each ring with their citizens
static void cmd_destshares(const char *name)
{
	stadt_t *s = find_town( name );
	if(  !s  ) return;
	uint32 sh[region_manager_t::MAX_DEPTH + 2];
	const uint8 rings = s->get_destination_shares( sh );
	cbuffer_t buf;
	region_manager_t::append_path( buf, s->get_region(), "/" );
	logf("destshares %s (%s, %d citizens): in town %u", name, buf.get_str(), (int)s->get_einwohner(), (sh[0] * 1000) >> 16);
	for(  uint8 r = 0;  r < max( rings, (uint8)1 );  r++  ) {
		logf(" | ring %d %u:", r, (sh[1 + r] * 1000) >> 16);
		FOR(weighted_vector_tpl<stadt_t*>, const o, W->get_cities()) {
			if(  rings > 0 ? ring_of( s, o ) == r : o != s  ) logf(" %s(%d)", o->get_name(), (int)o->get_einwohner());
		}
	}
	logf("\n");
}

// the rule of the plan, written again with doubles: the share of the out-of-town trips per ring
static uint8 reference_rings(stadt_t *s, double out_share[region_manager_t::MAX_DEPTH + 1])
{
	uint16 path[region_manager_t::MAX_DEPTH];
	const uint8 depth = region_manager_t::get_path( s->get_region(), path );
	if(  depth == 0  ||  W->get_settings().get_region_share() == 0  ) return 0;
	const double share = W->get_settings().get_region_share() / 100.0;
	double pop[region_manager_t::MAX_DEPTH + 1];
	int count[region_manager_t::MAX_DEPTH + 1];
	for(  int r = 0;  r <= depth;  r++  ) { pop[r] = 0; count[r] = 0; out_share[r] = 0; }
	FOR(weighted_vector_tpl<stadt_t*>, const o, W->get_cities()) {
		const int r = ring_of( s, o );
		if(  r >= 0  ) { pop[r] += o->get_einwohner() > 0 ? o->get_einwohner() : 0; count[r]++; }
	}
	const double own = s->get_einwohner() > 1 ? s->get_einwohner() : 1;
	int last = -1;
	for(  int r = 0;  r <= depth;  r++  ) if(  count[r]  ) last = r;
	double left = 1.0;
	for(  int r = 0;  r <= last;  r++  ) {
		if(  r == last  ) { out_share[r] += left; break; }
		int to = r;
		if(  !count[r]  ) {
			to = -1;
			for(  int j = r - 1;  j >= 0;  j--  ) if(  count[j]  ) { to = j; break; }
			if(  to < 0  ) continue;
		}
		const double ratio = pop[to] / own;   // not min(): simtypes' min takes int
		const double take = left * share * ( ratio < 1.0 ? ratio : 1.0 );
		out_share[to] += take;
		left -= take;
	}
	return depth + 1;
}

// expect_destrule NAME: the town's ring shares are the plan's rule (within 1 per mille of the out-of-town trips)
// expect_destring NAME RING OP PERMILLE: the share of the out-of-town trips that goes to that ring
static void cmd_expect_destring(const char *name, int ring, const char *op, int permille)
{
	stadt_t *s = find_town( name );
	if(  !s  ) return;
	uint32 sh[region_manager_t::MAX_DEPTH + 2];
	const uint8 rings = s->get_destination_shares( sh );
	const uint32 out = (1 << 16) - sh[0];
	int have = -1;
	if(  ring < 0  ) have = rings;   // ring -1: the number of rings
	else if(  ring < rings  &&  out > 0  ) have = (int)( ((uint64)sh[1 + ring] * 1000 + out / 2) / out );
	const bool ok = !strcmp(op, ">=") ? have >= permille : !strcmp(op, "<=") ? have <= permille : !strcmp(op, ">") ? have > permille :
		!strcmp(op, "<") ? have < permille : have == permille;
	logf("%s expect_destring %s %d %s %d: %d\n", ok ? "ok  " : "FAIL", name, ring, op, permille, have);
	if(  !ok  ) failures++;
}

static void cmd_expect_destrule(const char *name)
{
	stadt_t *s = find_town( name );
	if(  !s  ) return;
	uint32 sh[region_manager_t::MAX_DEPTH + 2];
	const uint8 rings = s->get_destination_shares( sh );
	double ref[region_manager_t::MAX_DEPTH + 1];
	const uint8 ref_rings = reference_rings( s, ref );
	bool ok = rings == ref_rings;
	const uint32 out = (1 << 16) - sh[0];
	cbuffer_t buf;
	for(  uint8 r = 0;  ok  &&  r < rings;  r++  ) {
		const double have = out ? (double)sh[1 + r] / out : 0;
		buf.printf( " %d: %.3f/%.3f", r, have, ref[r] );
		ok = fabs( have - ref[r] ) <= 0.001;
	}
	logf("%s expect_destrule %s: rings %d/%d%s\n", ok ? "ok  " : "FAIL", name, rings, ref_rings, buf.get_str());
	if(  !ok  ) failures++;
}

// destsample NAME N TOL: draw N destinations of the town (passengers, no factories) and check that the share of
// each ring is the computed one within TOL per mille of the out-of-town trips
static void cmd_destsample(const char *name, int n, int tol)
{
	stadt_t *s = find_town( name );
	if(  !s  ) return;
	stadt_t::factory_set_t none;
	int in_town = 0, count[region_manager_t::MAX_DEPTH + 2] = { 0 };
	for(  int i = 0;  i < n;  i++  ) {
		stadt_t::pax_return_type ret;
		stadt_t::factory_entry_t *fe = NULL;
		stadt_t *dest = NULL;
		s->find_destination( none, 0, &ret, fe, dest );
		const int r = dest ? ring_of( s, dest ) : -1;
		if(  r < 0  ) in_town++;
		else count[r]++;
	}
	uint32 sh[region_manager_t::MAX_DEPTH + 2];
	const uint8 rings = s->get_destination_shares( sh );
	const int out = n - in_town;
	const uint32 out16 = (1 << 16) - sh[0];
	bool ok = true;
	logf("destsample %s %d: in town %d", name, n, in_town);
	for(  uint8 r = 0;  r < rings;  r++  ) {
		const int have = out ? count[r] * 1000 / out : 0;
		const int want = out16 ? (int)( (uint64)sh[1 + r] * 1000 / out16 ) : 0;
		logf(" | ring %d %d (%d/1000, computed %d)", r, count[r], have, want);
		ok &= abs( have - want ) <= tol;
	}
	logf("\n%s destsample %s\n", ok ? "ok  " : "FAIL", name);
	if(  !ok  ) failures++;
}

// expect_regionat X Y NAME|none: the leaf region of the tile
static void cmd_expect_regionat(int x, int y, const char *name)
{
	const char *have = region_manager_t::get_at( koord(x, y) ) ? region_manager_t::get_name( region_manager_t::get_at( koord(x, y) ) ) : "none";
	const bool ok = name  &&  !strcmp( have, name );
	logf("%s expect_regionat %d,%d %s: %s\n", ok ? "ok  " : "FAIL", x, y, name ? name : "?", have);
	if(  !ok  ) failures++;
}

// expect_nogaps X0 Y0 X1 Y1 [HX0 HY0 HX1 HY1]: every tile of the box has a region (but those of the hole box)
static void cmd_expect_nogaps(int x0, int y0, int x1, int y1, int hx0, int hy0, int hx1, int hy1, bool hole)
{
	int gaps = 0;
	koord first = koord::invalid;
	for(  int y = y0;  y <= y1;  y++  ) {
		for(  int x = x0;  x <= x1;  x++  ) {
			if(  hole  &&  x >= hx0  &&  x <= hx1  &&  y >= hy0  &&  y <= hy1  ) continue;
			if(  region_manager_t::get_at( koord(x, y) ) == 0  ) {
				if(  gaps++ == 0  ) first = koord(x, y);
			}
		}
	}
	logf("%s expect_nogaps %d,%d-%d,%d: %d tiles without a region%s\n", gaps ? "FAIL" : "ok  ", x0, y0, x1, y1, gaps,
		gaps ? (std::string(", first ") + first.get_str()).c_str() : "");
	if(  gaps  ) failures++;
}

// regiongaps [X0 Y0 X1 Y1]: tiles of no region with regions on all four sides within 4 tiles (gaps between regions)
static void cmd_regiongaps(int x0, int y0, int x1, int y1)
{
	const koord size = W->get_size();
	if(  x1 <= x0  ) { x0 = 0; y0 = 0; x1 = size.x - 1; y1 = size.y - 1; }
	int gaps = 0;
	std::string first;
	for(  int y = y0;  y <= y1;  y++  ) {
		for(  int x = x0;  x <= x1;  x++  ) {
			if(  region_manager_t::get_at( koord(x, y) )  ) continue;
			bool n = false, s_ = false, e = false, w = false;
			for(  int d = 1;  d <= 4;  d++  ) {
				n |= region_manager_t::get_at( koord(x, y - d) ) != 0;
				s_ |= region_manager_t::get_at( koord(x, y + d) ) != 0;
				w |= region_manager_t::get_at( koord(x - d, y) ) != 0;
				e |= region_manager_t::get_at( koord(x + d, y) ) != 0;
			}
			if(  n  &&  s_  &&  e  &&  w  ) {
				if(  gaps++ < 8  ) first += std::string(" ") + koord(x, y).get_str();
			}
		}
	}
	logf("regiongaps: %d tiles%s\n", gaps, first.c_str());
}

// citysnap NAME FILE [TAB]: the town's window (on that tab of its charts: 2 the villages) over the map at its town
// hall, screenshot of the whole display
static void cmd_citysnap(const char *name, const char *file, int tab)
{
	stadt_t *s = find_town( name );
	if(  !s  ) return;
	destroy_all_win( true );
	grund_t *gr = W->lookup_kartenboden( s->get_pos() );
	W->get_viewport()->change_world_position( gr ? gr->get_pos() : koord3d( s->get_pos(), 0 ) );
	city_info_t *ci = new city_info_t( s );
	create_win( 20, 40, ci, w_info, (ptrdiff_t)s );
	if(  tab > 0  ) {
		ci->show_tab( tab );
	}
	for(  int i = 0;  i < 3;  i++  ) {
		W->get_view()->display( true );
		win_display_flush( 0.0 );
	}
	dr_screenshot( file, 0, 0, display_get_width(), display_get_height() );
	logf("citysnap %s -> %s\n", name, file);
}

// mapsnap FILE: the map window with the regions background, screenshot of the whole display
static void cmd_mapsnap(const char *file)
{
	destroy_all_win( true );
	env_t::default_mapmode = (env_t::default_mapmode & ~minimap_t::MAP_CLIMATES) | minimap_t::MAP_REGIONS;
	create_win( 10, 30, new map_frame_t(), w_info, magic_reliefmap );
	minimap_t::get_instance()->set_display_mode( (minimap_t::MAP_DISPLAY_MODE)env_t::default_mapmode );
	minimap_t::get_instance()->calc_map();
	for(  int i = 0;  i < 3;  i++  ) {
		W->get_view()->display( true );
		win_display_flush( 0.0 );
	}
	dr_screenshot( file, 0, 0, display_get_width(), display_get_height() );
	logf("mapsnap -> %s\n", file);
}

// minisnap X Y IN OUT FILE: the map window in town mode at zoom IN:OUT, centred on X,Y, filling the display;
// screenshot of the whole display
static void cmd_minisnap(int x, int y, int zin, int zout, const char *file)
{
	destroy_all_win( true );
	minimap_t *mm = minimap_t::get_instance();
	for(  int i = 0;  i < 40;  i++  ) {
		sint16 o, n;
		mm->get_zoom_factors( o, n );
		if(  n == zin  &&  o == zout  ) break;
		// magnify while the target is larger
		const bool magnify = zin * o > n * zout;
		if(  !mm->change_zoom_factor( magnify )  ) break;
	}
	grund_t *gr = W->lookup_kartenboden( koord(x, y) );
	W->get_viewport()->change_world_position( gr ? gr->get_pos() : koord3d(x, y, 0) );
	env_t::default_mapmode = minimap_t::MAP_TOWN;
	map_frame_t *f = new map_frame_t();
	create_win( 0, 0, f, w_info, magic_reliefmap );
	f->set_windowsize( scr_size( display_get_width(), display_get_height() - 16 ) );
	mm->set_display_mode( minimap_t::MAP_TOWN );
	mm->calc_map();
	for(  int i = 0;  i < 3;  i++  ) {
		W->get_view()->display( true );
		win_display_flush( 0.0 );
	}
	dr_screenshot( file, 0, 0, display_get_width(), display_get_height() );
	sint16 o, n;
	mm->get_zoom_factors( o, n );
	logf("minisnap %d,%d %d:%d -> %s\n", x, y, n, o, file);
}

// framesnap citylist|regions|halt:ID FILE: that window (a stop's on its departure board tab), screenshot of the whole display
static void cmd_framesnap(const char *what, const char *file)
{
	destroy_all_win( true );
	if(  what  &&  !strcmp( what, "regions" )  ) {
		create_win( 10, 30, new regions_frame_t(), w_info, magic_regions_frame );
	}
	else if(  what  &&  !strncmp( what, "walk:", 5 )  ) {
		// a stop's window on its Walking tab: walk:X:Y
		int x = 0, y = 0;
		sscanf( what + 5, "%d:%d", &x, &y );
		grund_t *gr = ground( x, y );
		halt_info_t::show_walking( gr ? gr->get_halt() : halthandle_t() );
	}
	else if(  what  &&  !strncmp( what, "halt:", 5 )  ) {
		// a stop's window on its departure board tab
		halthandle_t h;
		h.set_id( (uint16)atoi( what + 5 ) );
		halt_info_t::show_departure_board( h );
	}
	else {
		create_win( 10, 30, new citylist_frame_t(), w_info, magic_citylist_frame_t );
	}
	for(  int i = 0;  i < 3;  i++  ) {
		W->get_view()->display( true );
		win_display_flush( 0.0 );
	}
	dr_screenshot( file, 0, 0, display_get_width(), display_get_height() );
	logf("framesnap %s -> %s\n", what ? what : "?", file);
}

// openline NAME: that line's schedule window; openlist NAME: the line management window at that line
static void cmd_openline(const char *name, bool list)
{
	if(  !name  ||  lines.find(name)==lines.end()  ) {
		logf("ERROR no line %s\n", name ? name : "-");
		failures++;
		return;
	}
	linehandle_t l = lines[name];
	if(  list  ) {
		schedule_list_gui_t *f = new schedule_list_gui_t( PL );
		create_win( 10, 30, f, w_info, magic_line_management_t + PL->get_player_nr() );
		f->show_lineinfo( l );
	}
	else {
		create_win( 10, 30, new line_management_gui_t( l, PL ), w_info, (ptrdiff_t)l.get_rep() );
	}
}

// winclick X Y: a left click on the windows at that point of the display; returns after the release
static void cmd_winclick(int x, int y)
{
	sys_event.mx = x;
	sys_event.my = y;
	for(  int k = 0;  k < 2;  k++  ) {
		event_t ev( k==0 ? EVENT_CLICK : EVENT_RELEASE );
		ev.ev_code = MOUSE_LEFTBUTTON;
		ev.mx = ev.cx = x;
		ev.my = ev.cy = y;
		ev.button_state = k==0 ? 1 : 0;
		check_pos_win( &ev );
	}
	for(  int i = 0;  i < 2;  i++  ) {
		// (a window that closes itself while it is drawn is gone in the next frame)
		W->get_view()->display( true );
		win_display_flush( 0.0 );
	}
	logf("winclick %d,%d\n", x, y);
}

// winkey CODE: that key to the top window (13 Enter, 27 Escape closes it as in the game)
static void cmd_winkey(int code)
{
	event_t ev( EVENT_KEYBOARD );
	ev.ev_code = code;
	if(  !check_pos_win( &ev )  &&  code == SIM_KEY_ESCAPE  ) {
		destroy_win( win_get_top() );
	}
	for(  int i = 0;  i < 2;  i++  ) {
		// (a window that closes itself while it is drawn is gone in the next frame)
		W->get_view()->display( true );
		win_display_flush( 0.0 );
	}
	logf("winkey %d\n", code);
}

static void cmd_winsnap(const char *file)
{
	for(  int i = 0;  i < 3;  i++  ) {
		W->get_view()->display( true );
		win_display_flush( 0.0 );
	}
	dr_screenshot( file, 0, 0, display_get_width(), display_get_height() );
	logf("winsnap %s, %d windows\n", file, win_get_open_count());
}

static uint16 region_arg(const char *name);

// regionsnap X Y ZOOM REGION brush|outline|towns|merge|none HX HY FILE: the view on X,Y, the Regions window at the
// region with that tool selected, the mouse on HX,HY; screenshot of the whole display
static void cmd_regionsnap(int x, int y, int z, const char *region, const char *mode, int hx, int hy, const char *file)
{
	destroy_all_win( true );
	set_zoom( z );
	grund_t *gr = W->lookup_kartenboden( koord(x, y) );
	W->get_viewport()->change_world_position( gr ? gr->get_pos() : koord3d(x, y, 0) );
	regions_frame_t *f = new regions_frame_t();
	create_win( display_get_width() - f->get_windowsize().w - 10, 30, f, w_info, magic_regions_frame );
	const uint16 id = region_arg( region );
	f->select_region( id );
	if(  mode  &&  strcmp( mode, "none" )  ) {
		if(  !strcmp( mode, "merge" )  ) {
			// as the Merge into... button
			tool_edit_region_t::start( tool_edit_region_t::PICK, 0, f );
		}
		else {
			tool_edit_region_t::start( !strcmp( mode, "outline" ) ? tool_edit_region_t::OUTLINE : !strcmp( mode, "towns" ) ? tool_edit_region_t::TOWNS : tool_edit_region_t::BRUSH, id );
		}
	}
	if(  grund_t *h = W->lookup_kartenboden( koord(hx, hy) )  ) {
		W->get_zeiger()->change_pos( h->get_pos() );
		W->get_tool( W->get_active_player_nr() )->check_pos( PL, h->get_pos() );
	}
	for(  int i = 0;  i < 3;  i++  ) {
		W->get_view()->display( true );
		win_display_flush( 0.0 );
	}
	dr_screenshot( file, 0, 0, display_get_width(), display_get_height() );
	logf("regionsnap %d,%d %s %s -> %s\n", x, y, region, mode, file);
}

// --- villages (documentation/fork-features/villages.md) ----------------------------------------

// placeholder X Y NAME...: the owner's village centre: a road piece with no connection and a public service marker
static void cmd_placeholder(int x, int y, const std::string &name)
{
	// the nearest free flat tile to x,y that touches no road (a placeholder has no connection)
	grund_t *gr = NULL;
	for(  int r = 0;  r <= 12  &&  !gr;  r++  ) {
		for(  int dy = -r;  dy <= r  &&  !gr;  dy++  ) {
			for(  int dx = -r;  dx <= r  &&  !gr;  dx++  ) {
				if(  max( abs(dx), abs(dy) ) != r  ) continue;
				grund_t *g = W->lookup_kartenboden( koord(x + dx, y + dy) );
				if(  !g  ||  g->hat_wege()  ||  g->obj_count()  ||  g->get_grund_hang()  ||  !g->ist_natur()  ||  g->is_water()  ) continue;
				gr = g;
			}
		}
	}
	if(  !gr  ) { logf("ERROR placeholder near %d,%d: no free tile\n", x, y); failures++; return; }
	x = gr->get_pos().x;
	y = gr->get_pos().y;
	weg_t *w = weg_t::alloc( road_wt );
	w->set_desc( W->get_city_road() ? W->get_city_road() : way_builder_t::weg_search( road_wt, 50, 0, type_flat ) );
	gr->neuen_weg_bauen( w, ribi_t::none, W->get_public_player() );
	gr->obj_add( new label_t( gr->get_pos(), W->get_public_player(), name.c_str() ) );
	logf("placeholder %d,%d %s\n", x, y, name.c_str());
}

// the town building on a tile (any level)
static gebaeude_t *building_at(int x, int y)
{
	const grund_t *gr = W->lookup_kartenboden( koord(x, y) );
	return gr ? gr->find<gebaeude_t>() : NULL;
}

// expect_village X Y NAME...: the building on the tile belongs to the village NAME (or its town's core: the town)
static void cmd_expect_village(int x, int y, const std::string &name)
{
	gebaeude_t *gb = building_at( x, y );
	const char *have = gb  &&  gb->get_stadt() ? gb->get_stadt()->get_village_name( gb->get_village() ) : "(no town building)";
	const bool ok = name == have;
	logf("%s expect_village %d,%d %s: %s\n", ok ? "ok  " : "FAIL", x, y, name.c_str(), have);
	if(  !ok  ) failures++;
}

// expect_villages TOWN N: the town has N villages
static void cmd_expect_villages(const char *town, int n)
{
	stadt_t *s = find_town( town );
	if(  !s  ) return;
	const int have = s->get_villages().get_count();
	logf("%s expect_villages %s %d: %d\n", have == n ? "ok  " : "FAIL", town, n, have);
	if(  have != n  ) failures++;
}

// villageinfo TOWN: its villages with their halls, buildings and the hall's level; the town's limits
static void cmd_villageinfo(const char *town)
{
	stadt_t *s = find_town( town );
	if(  !s  ) return;
	// koord::get_str uses one static buffer: one call per printf
	const std::string lo = s->get_linksoben().get_str(), ur = s->get_rechtsunten().get_str();
	logf("villageinfo %s: %d buildings, %d citizens, limits %s-%s, core %u buildings, hall level %d\n", town, (int)s->get_buildings(),
		(int)s->get_einwohner(), lo.c_str(), ur.c_str(), s->count_village_buildings( 0 ), (int)s->get_village_hall_level());
	FOR( vector_tpl<stadt_t::village_t>, const &v, s->get_villages() ) {
		gebaeude_t *gb = building_at( v.hall.x, v.hall.y );
		logf("  village %u %s at %s: %u buildings, hall %s level %d layout %d\n", v.id, v.name.c_str(), v.hall.get_str(), s->count_village_buildings( v.id ),
			gb ? gb->get_tile()->get_desc()->get_name() : "MISSING", gb ? (int)stadt_t::get_building_level( gb ) : -1, gb ? (int)gb->get_tile()->get_layout() : -1);
	}
}

// expect_hall X Y: a village hall stands there, counts half its town hall (passengers and weight) and is a customer of
// the station far reach
static void cmd_expect_hall(int x, int y)
{
	gebaeude_t *gb = building_at( x, y );
	stadt_t *s = gb ? gb->get_stadt() : NULL;
	bool ok = gb  &&  gb->is_village_hall()  &&  s;
	sint32 level = -1, want = -1;
	if(  ok  ) {
		level = stadt_t::get_building_level( gb );
		const grund_t *th = W->lookup_kartenboden( s->get_pos() );
		const gebaeude_t *tgb = th ? th->find<gebaeude_t>() : NULL;
		want = tgb  &&  tgb->is_townhall() ? max( tgb->get_tile()->get_desc()->get_level() / 2, 1 ) : 1;
		ok = level == want  &&  station_reach_t::is_customer( koord(x, y) );
	}
	logf("%s expect_hall %d,%d: %s, level %d (half the town hall: %d), customer %d\n", ok ? "ok  " : "FAIL", x, y,
		gb ? gb->get_tile()->get_desc()->get_name() : "nothing", (int)level, (int)want, (int)station_reach_t::is_customer( koord(x, y) ));
	if(  !ok  ) failures++;
}

// the village of that name in any town
static const stadt_t::village_t *village_named(const std::string &name, stadt_t **town)
{
	FOR(weighted_vector_tpl<stadt_t*>, const st, W->get_cities()) {
		FOR( vector_tpl<stadt_t::village_t>, const &v, st->get_villages() ) {
			if(  name == v.name.c_str()  ) { if(  town  ) *town = st; return &v; }
		}
	}
	return NULL;
}

// expect_hallnamed NAME...: the village exists and its hall stands at its place (expect_hall there)
static void cmd_expect_hallnamed(const std::string &name)
{
	const stadt_t::village_t *v = village_named( name, NULL );
	if(  !v  ) { logf("FAIL expect_hallnamed %s: no such village\n", name.c_str()); failures++; return; }
	logf("     hall of %s at %s\n", name.c_str(), v->hall.get_str());
	cmd_expect_hall( v->hall.x, v->hall.y );
}

// expect_nearest TOWN: every building of the town belongs to the village whose hall is nearest (halls to their own)
static void cmd_expect_nearest(const char *town)
{
	stadt_t *s = find_town( town );
	if(  !s  ) return;
	int bad = 0, n = 0;
	std::string first;
	for(  int y = 0;  y < W->get_size().y;  y++  ) for(  int x = 0;  x < W->get_size().x;  x++  ) {
		gebaeude_t *gb = building_at( x, y );
		if(  !gb  ||  gb->get_stadt() != s  ||  gb->get_tile()->get_offset() != koord(0, 0)  ) continue;
		n++;
		const uint16 want = gb->is_village_hall() ? gb->get_village() : s->nearest_village( koord(x, y) );
		if(  gb->get_village() != want  ) { if(  bad++ == 0  ) first = koord(x, y).get_str(); }
	}
	logf("%s expect_nearest %s: %d of %d buildings with another village%s%s\n", bad ? "FAIL" : "ok  ", town, bad, n, bad ? ", first " : "", first.c_str());
	if(  bad  ) failures++;
}

// marklimits TOWN / expect_limits TOWN: the town's limits are what they were at marklimits
static koord marked_lo, marked_ur;
static void cmd_expect_limits(const char *town, bool mark)
{
	stadt_t *s = find_town( town );
	if(  !s  ) return;
	const std::string lo = s->get_linksoben().get_str(), ur = s->get_rechtsunten().get_str();
	if(  mark  ) { marked_lo = s->get_linksoben(); marked_ur = s->get_rechtsunten(); logf("marklimits %s: %s-%s\n", town, lo.c_str(), ur.c_str()); return; }
	const bool ok = s->get_linksoben() == marked_lo  &&  s->get_rechtsunten() == marked_ur;
	const std::string mlo = marked_lo.get_str(), mur = marked_ur.get_str();
	logf("%s expect_limits %s: %s-%s (marked %s-%s)\n", ok ? "ok  " : "FAIL", town, lo.c_str(), ur.c_str(), mlo.c_str(), mur.c_str());
	if(  !ok  ) failures++;
}

// expect_placeholders N: N placeholders on the map
static void cmd_expect_placeholders(int n)
{
	int have = 0;
	FOR( slist_tpl<koord>, const &k, W->get_label_list() ) {
		const char *why;
		if(  village_tools_t::is_placeholder( W, W->lookup_kartenboden( k ), &why )  ) have++;
	}
	logf("%s expect_placeholders %d: %d\n", have == n ? "ok  " : "FAIL", n, have);
	if(  have != n  ) failures++;
}

// the nearest free flat tile to x,y (none: invalid)
static koord free_tile_near(int x, int y)
{
	for(  int r = 0;  r <= 12;  r++  ) {
		for(  int dy = -r;  dy <= r;  dy++  ) for(  int dx = -r;  dx <= r;  dx++  ) {
			if(  max( abs(dx), abs(dy) ) != r  ) continue;
			grund_t *g = W->lookup_kartenboden( koord(x + dx, y + dy) );
			if(  g  &&  !g->hat_wege()  &&  !g->obj_count()  &&  !g->get_grund_hang()  &&  g->ist_natur()  &&  !g->is_water()  ) return koord(x + dx, y + dy);
		}
	}
	return koord::invalid;
}

// movehall X Y NX NY: the village hall moves (village_tools_t::move_hall); its village keeps its id, name and buildings,
// the old tile is empty. With refused, the move must be refused and nothing change.
static void cmd_movehall(int x, int y, int nx, int ny, bool refused)
{
	gebaeude_t *gb = building_at( x, y );
	stadt_t *st = gb  &&  gb->is_village_hall() ? gb->get_stadt() : NULL;
	const uint16 id = st ? gb->get_village() : 0;
	const uint32 before = st ? st->count_village_buildings( id ) : 0;
	const std::string name = st ? st->get_village_name( id ) : "";
	const char *err = village_tools_t::move_hall( W, koord( x, y ), koord( nx, ny ) );
	const koord at = refused ? koord( x, y ) : koord( nx, ny );
	const gebaeude_t *now = building_at( at.x, at.y );
	const uint32 after = st ? st->count_village_buildings( id ) : 0;
	const grund_t *gr = W->lookup_kartenboden( at );
	bool ok = (err != NULL) == refused  &&  now  &&  now->is_village_hall()  &&  now->get_village() == id  &&  now->get_stadt() == st  &&  before == after
		&&  st->get_village( id )  &&  st->get_village( id )->hall == at  &&  gr  &&  gr->get_text()  &&  !strcmp( gr->get_text(), st->get_village_display_name( id ) );
	if(  !refused  ) {
		const grund_t *old = W->lookup_kartenboden( koord( x, y ) );
		ok = ok  &&  !building_at( x, y )  &&  old  &&  !old->get_text();
	}
	logf("%s movehall %d,%d -> %d,%d: %s, village %s (id %u), %u buildings before, %u after, layout %d\n", ok ? "ok  " : "FAIL", x, y, nx, ny,
		err ? err : "moved", name.c_str(), (unsigned)id, (unsigned)before, (unsigned)after, now ? (int)now->get_tile()->get_layout() : -1);
	if(  !ok  ) failures++;
}

// newvillage_tree TOWN X Y: a tree planted on the nearest free flat tile, then the New village tool there; the hall
// must stand and the tree be gone (until 3 Dec 2026 any object on the tile refused it: "No suitable ground!")
static void cmd_newvillage_tree(const char *town, int x, int y)
{
	stadt_t *s = find_town( town );
	if(  !s  ) return;
	const koord k = free_tile_near( x, y );
	if(  k == koord::invalid  ) { logf("ERROR newvillage_tree: no free tile near %d,%d\n", x, y); failures++; return; }
	if(  !baum_t::plant_tree_on_coordinate( k, 1, 1 )  ||  !ground( k.x, k.y )->find<baum_t>()  ) {
		logf("ERROR newvillage_tree: no tree planted at %s\n", k.get_str()); failures++; return;
	}
	char param[16];
	sprintf( param, "%u", W->get_cities().index_of( s ) );
	const char *err = use_tool( TOOL_BUILD_VILLAGE_HALL, param, ground( k.x, k.y )->get_pos() );
	const gebaeude_t *gb = building_at( k.x, k.y );
	const bool ok = !(err  &&  *err)  &&  gb  &&  gb->is_village_hall()  &&  !ground( k.x, k.y )->find<baum_t>();
	logf("%s newvillage_tree %s at %s: %s\n", ok ? "ok  " : "FAIL", town, k.get_str(), err && *err ? err : (ok ? "hall built, tree gone" : "no hall or tree left"));
	if(  !ok  ) failures++;
}

// villagereassign TOWN VILLAGE...|core X0 Y0 X1 Y1: the reassign tool of the village window (the core: of the town in
// the village mode with id 0) dragged over the box; townreassign TOWN X0 Y0 X1 Y1: the town window's
static void cmd_villagereassign(const char *town, const std::string &village, int x0, int y0, int x1, int y1)
{
	stadt_t *s = find_town( town );
	if(  !s  ) return;
	char param[32];
	if(  village.empty()  ) {
		sprintf( param, "%u", W->get_cities().index_of( s ) );
	}
	else {
		uint16 id = 0;
		if(  village != "core"  ) {
			const stadt_t::village_t *v = village_named( village, NULL );
			if(  !v  ) { logf("ERROR no village %s\n", village.c_str()); failures++; return; }
			id = v->id;
		}
		sprintf( param, "%u,%u", W->get_cities().index_of( s ), (unsigned)id );
	}
	const char *err = use_tool( TOOL_REASSIGN_CITY, param, ground( x0, y0 )->get_pos(), ground( x1, y1 )->get_pos() );
	logf("reassign %s %s %d,%d-%d,%d: %s\n", town, village.empty() ? "(town)" : village.c_str(), x0, y0, x1, y1, err && *err ? err : "done");
}

// newvillage TOWN X Y: the town window's New village tool on the nearest free flat tile; its name is "New village"
// --- real borders (village_tools_t::apply_plan, documentation/fork-features/villages.md "Real borders") ---------
// a plan token: @TOWN is the town hall's "x<tab>y", %VILLAGE the hall's "x<tab>y", h%VILLAGE "h:x,y"; else as it is
static std::string plan_token(const std::string &t)
{
	char buf[64];
	if(  t.size() > 1  &&  t[0] == '@'  ) {
		stadt_t *s = find_town( t.c_str() + 1 );
		if(  s  ) { sprintf( buf, "%d\t%d", s->get_pos().x, s->get_pos().y ); return buf; }
	}
	const bool ref = t.size() > 2  &&  t[0] == 'h'  &&  t[1] == '%';
	if(  ref  ||  (t.size() > 1  &&  t[0] == '%')  ) {
		const stadt_t::village_t *v = village_named( t.substr( ref ? 2 : 1 ), NULL );
		if(  !v  ) { logf("ERROR plan: no village %s\n", t.c_str()); failures++; return t; }
		sprintf( buf, ref ? "h:%d,%d" : "%d\t%d", v->hall.x, v->hall.y );
		return buf;
	}
	return t;
}

// expect_corelimits TOWN: the limits are the box of the core's houses (and the town hall), 2 more when sparse
static void cmd_expect_corelimits(const char *town)
{
	stadt_t *s = find_town( town );
	if(  !s  ) return;
	koord lo = s->get_pos(), ur = s->get_pos();
	int core = 0, village = 0, out = 0;
	FOR( weighted_vector_tpl<gebaeude_t*>, const gb, s->get_city_buildings() ) {
		if(  gb->is_village_hall()  ) continue;
		const koord k = gb->get_pos().get_2d();
		if(  gb->get_village()  ) {
			village++;
			if(  k.x < s->get_linksoben().x  ||  k.y < s->get_linksoben().y  ||  k.x > s->get_rechtsunten().x  ||  k.y > s->get_rechtsunten().y  ) out++;
			continue;
		}
		core++;
		lo.clip_max( k ); ur.clip_min( k );
	}
	const koord l = s->get_linksoben(), u = s->get_rechtsunten();
	const bool exact = l == lo  &&  u == ur;
	const bool wide = l == lo - koord( 2, 2 )  &&  u == ur + koord( 2, 2 );
	const bool ok = exact  ||  wide;
	const std::string a = l.get_str(), b = u.get_str(), c = lo.get_str(), d = ur.get_str();
	logf("%s expect_corelimits %s: %s-%s, core box %s-%s (%d core tiles, %d village tiles, %d of them outside)\n", ok ? "ok  " : "FAIL", town, a.c_str(), b.c_str(), c.c_str(), d.c_str(), core, village, out);
	if(  !ok  ) failures++;
}

static void cmd_newvillage(const char *town, int x, int y)
{
	stadt_t *s = find_town( town );
	if(  !s  ) return;
	const koord k = free_tile_near( x, y );
	if(  k == koord::invalid  ) { logf("ERROR newvillage: no free tile near %d,%d\n", x, y); failures++; return; }
	char param[16];
	sprintf( param, "%u", W->get_cities().index_of( s ) );
	const char *err = use_tool( TOOL_BUILD_VILLAGE_HALL, param, ground( k.x, k.y )->get_pos() );
	logf("newvillage %s at %s: %s\n", town, k.get_str(), err && *err ? err : "done");
	if(  err  &&  *err  ) failures++;
}

// villagetool L|X|N VILLAGE... [= NEWNAME...]: the village window's Other look, Remove village, rename (the tool)
static void cmd_villagetool(char what, const std::string &village, const std::string &newname)
{
	const stadt_t::village_t *v = village_named( village, NULL );
	if(  !v  ) { logf("ERROR no village %s\n", village.c_str()); failures++; return; }
	char param[300];
	if(  what == 'N'  ) sprintf( param, "N%hi,%hi,%s", v->hall.x, v->hall.y, newname.c_str() );
	else sprintf( param, "%c%hi,%hi", what, v->hall.x, v->hall.y );
	const koord hall = v->hall;
	const gebaeude_t *before = building_at( hall.x, hall.y );
	const char *old_desc = before ? before->get_tile()->get_desc()->get_name() : "-";
	tool_t *t = tool_t::simple_tool[TOOL_CHANGE_CITY];
	t->set_default_param( keepstr( param ) );
	t->init( W->get_public_player() );
	const gebaeude_t *after = building_at( hall.x, hall.y );
	logf("villagetool %c %s: hall %s -> %s\n", what, village.c_str(), old_desc, after ? after->get_tile()->get_desc()->get_name() : "-");
	if(  what == 'L'  &&  (!after  ||  !strcmp( old_desc, after->get_tile()->get_desc()->get_name() ))  ) {
		logf("FAIL villagetool L: the look did not change\n");
		failures++;
	}
}

// expect_shown VILLAGE... = TEXT...: the village's shown name (and the text on its hall's tile) is TEXT
static void cmd_expect_shown(const std::string &village, const std::string &text)
{
	stadt_t *town = NULL;
	const stadt_t::village_t *v = village_named( village, &town );
	const char *have = v ? town->get_village_display_name( v->id ) : "(no village)";
	const grund_t *gr = v ? W->lookup_kartenboden( v->hall ) : NULL;
	const char *ground_text = gr  &&  gr->get_text() ? gr->get_text() : "";
	const bool ok = text == have  &&  text == ground_text;
	logf("%s expect_shown %s = %s: %s (tile %s)\n", ok ? "ok  " : "FAIL", village.c_str(), text.c_str(), have, ground_text);
	if(  !ok  ) failures++;
}

// renametown TOWN... = NAME...: renames the town as its window does (the rename tool)
static void cmd_renametown(const std::string &town, const std::string &name)
{
	stadt_t *s = find_town( town.c_str() );
	if(  !s  ) return;
	cbuffer_t buf;
	buf.printf( "t%u,%s", W->get_cities().index_of( s ), name.c_str() );
	tool_t *t = create_tool( TOOL_RENAME | SIMPLE_TOOL );
	t->set_default_param( buf );
	W->set_tool( t, W->get_public_player() );
	delete t;
	logf("renametown %s: %s\n", town.c_str(), s->get_full_name());
}

// expect_townshown TOWN... = TEXT...: the town's shown name (and the text on its town hall's tile) is TEXT
static void cmd_expect_townshown(const std::string &town, const std::string &text)
{
	stadt_t *s = find_town( town.c_str() );
	if(  !s  ) return;
	const grund_t *gr = W->lookup_kartenboden( s->get_pos() );
	const char *ground_text = gr  &&  gr->get_text() ? gr->get_text() : "";
	const bool ok = text == s->get_name()  &&  text == ground_text;
	logf("%s expect_townshown %s = %s: %s (full %s, tile %s)\n", ok ? "ok  " : "FAIL", town.c_str(), text.c_str(), s->get_name(), s->get_full_name(), ground_text);
	if(  !ok  ) failures++;
}

// stopin X0 Y0 X1 Y1 STOPDESC: a stop on the first road tile in the box (from its centre out) that takes one; logs the
// stop's default name
static std::string last_stop_name;
static void cmd_stopin(int x0, int y0, int x1, int y1, const std::string &desc)
{
	const koord centre( (x0 + x1) / 2, (y0 + y1) / 2 );
	const std::string village = std::string( "box " ) + centre.get_str();
	for(  int r = 0;  r <= max( x1 - x0, y1 - y0 );  r++  ) {
		for(  int dy = -r;  dy <= r;  dy++  ) for(  int dx = -r;  dx <= r;  dx++  ) {
			if(  max( abs(dx), abs(dy) ) != r  ) continue;
			const koord k = centre + koord(dx, dy);
			if(  k.x < x0  ||  k.x > x1  ||  k.y < y0  ||  k.y > y1  ) continue;
			grund_t *g = W->lookup_kartenboden( k );
			if(  !g  ||  !g->get_weg( road_wt )  ||  g->is_halt()  ||  g->get_weg( road_wt )->get_ribi_unmasked() == 0  ) continue;
			const char *err = use_tool( TOOL_BUILD_STATION, desc.c_str(), g->get_pos() );
			halthandle_t h = g->get_halt();
			if(  !h.is_bound()  ) continue;   // not a tile for a stop (a junction): the next one
			last_stop_name = h->get_name();
			logf("stopin %s at %d,%d: %s, name %s\n", village.c_str(), g->get_pos().x, g->get_pos().y, err && *err ? err : "built", last_stop_name.c_str());
			return;
		}
	}
	logf("ERROR stopin %s: no road takes a stop\n", village.c_str());
	failures++;
}

// expect_boxvillage X0 Y0 X1 Y1 VILLAGE...: every town building in the box (not town or village halls) belongs to the
// village of that name (or "core TOWN": to that town's core)
static void cmd_expect_boxvillage(int x0, int y0, int x1, int y1, const std::string &village)
{
	int n = 0, bad = 0;
	std::string first;
	for(  int y = y0;  y <= y1;  y++  ) for(  int x = x0;  x <= x1;  x++  ) {
		gebaeude_t *gb = building_at( x, y );
		if(  !gb  ||  !gb->get_stadt()  ||  gb->is_townhall()  ||  gb->is_village_hall()  ) continue;
		n++;
		const std::string have = gb->get_village() ? gb->get_stadt()->get_village_name( gb->get_village() ) : std::string( "core " ) + gb->get_stadt()->get_name();
		if(  have != village  ) { if(  bad++ == 0  ) first = std::string( koord(x, y).get_str() ) + " " + have; }
	}
	const bool ok = n > 0  &&  bad == 0;
	logf("%s expect_boxvillage %d,%d-%d,%d %s: %d of %d elsewhere%s%s\n", ok ? "ok  " : "FAIL", x0, y0, x1, y1, village.c_str(), bad, n, bad ? ", first " : "", first.c_str());
	if(  !ok  ) failures++;
}

// villagestats: all villages: halls on a slope, served for passengers by a stop in the Reach, only by the far reach,
// or by none
static void cmd_villagestats()
{
	int halls = 0, sloped = 0, reach = 0, far = 0, none = 0;
	FOR(weighted_vector_tpl<stadt_t*>, const st, W->get_cities()) {
		FOR( vector_tpl<stadt_t::village_t>, const &v, st->get_villages() ) {
			halls++;
			const grund_t *gr = W->lookup_kartenboden( v.hall );
			if(  gr  &&  gr->get_grund_hang()  ) sloped++;
			const planquadrat_t *pl = W->access( v.hall );
			bool in_reach = false, in_far = false;
			const uint8 n = pl->get_haltlist_count(), stock = n - pl->get_far_count();
			for(  uint8 i = 0;  i < n;  i++  ) {
				if(  pl->is_serving( i, goods_manager_t::INDEX_PAS )  ) { if(  i < stock  ) in_reach = true; else in_far = true; }
			}
			if(  in_reach  ) reach++; else if(  in_far  ) far++; else none++;
		}
	}
	logf("villagestats: %d halls, %d on a slope; passengers: %d in the Reach of a stop, %d by the far reach only, %d not served\n", halls, sloped, reach, far, none);
}

// expect_placeholder X Y 0|1: a placeholder (road piece and public marker) is there
static void cmd_expect_placeholder(int x, int y, int want)
{
	const char *why;
	const bool have = village_tools_t::is_placeholder( W, W->lookup_kartenboden( koord(x, y) ), &why );
	logf("%s expect_placeholder %d,%d %d: %d\n", have == (want != 0) ? "ok  " : "FAIL", x, y, want, have);
	if(  have != (want != 0)  ) failures++;
}


// --- region editing (documentation/fork-features/regions.md) ---------------------------------
static uint16 region_arg(const char *name)
{
	if(  !name  ||  !strcmp( name, "-" )  ) return 0;
	const uint16 id = region_manager_t::find( name );
	if(  !id  ) logf("ERROR no region %s\n", name);
	return id;
}

// a region edit's result: an error text is a refusal, expected with a ! after the command
static void region_result(const char *what, const char *err, bool want_refusal)
{
	const bool refused = err != NULL;
	const bool ok = refused == want_refusal;
	logf("%s %s: %s\n", ok ? (want_refusal ? "ok  " : "ok  ") : "FAIL", what, refused ? (*err ? err : "refused") : "done");
	if(  !ok  ) failures++;
	if(  !refused  ) region_manager_t::after_change( W );
}

static int count_region_tiles(uint16 id)
{
	int n = 0;
	for(  sint16 y = 0;  y < W->get_size().y;  y++  ) {
		for(  sint16 x = 0;  x < W->get_size().x;  x++  ) {
			n += region_manager_t::get_at( koord(x, y) ) == id;
		}
	}
	return n;
}

static void tool_at(tool_t *t, int x, int y, uint8 flags, int what)   // what: 0 check_pos, 1 move, 2 work
{
	const grund_t *gr = W->lookup_kartenboden( koord(x, y) );
	if(  !gr  ) { logf("ERROR no ground at %d,%d\n", x, y); failures++; return; }
	t->flags = flags | tool_t::WFL_LOCAL;
	const char *err = what == 0 ? t->check_pos( PL, gr->get_pos() ) : what == 1 ? t->move( PL, 1, gr->get_pos() ) : t->work( PL, gr->get_pos() );
	t->flags = 0;
	if(  err  &&  *err  ) logf("tool at %d,%d: %s\n", x, y, err);
}

// expect_townregion NAME REGION|none: the town's region, and the tile of its town hall lies in it
static void cmd_expect_townregion(const char *name, const char *region)
{
	stadt_t *s = find_town( name );
	if(  !s  ) return;
	const char *have = s->get_region() ? region_manager_t::get_name( s->get_region() ) : "none";
	const uint16 tile = region_manager_t::get_at( s->get_pos() );
	const bool ok = region  &&  !strcmp( have, region )  &&  tile == s->get_region();
	logf("%s expect_townregion %s %s: %s (tile %s)\n", ok ? "ok  " : "FAIL", name, region ? region : "?", have, tile ? region_manager_t::get_name( tile ) : "none");
	if(  !ok  ) failures++;
}

// --- the script ------------------------------------------------------------------------------

static void run_script(const std::string &path);
static std::vector<std::string> script_dirs; // the directory of each script being read (include)

// paxr X Y DX DY N: N passengers at the stop on X,Y for the stop on DX,DY, routed by the planner
static void cmd_paxr(int x, int y, int dx, int dy, int n)
{
	halthandle_t h = haltestelle_t::get_halt( ground(x,y)->get_pos(), PL );
	halthandle_t d = haltestelle_t::get_halt( ground(dx,dy)->get_pos(), PL );
	if(  !h.is_bound()  ||  !d.is_bound()  ) { logf("ERROR paxr: no halt\n"); failures++; return; }
	ware_t w( goods_manager_t::passengers );
	w.menge = n;
	w.set_zielpos( d->get_basis_pos() );
	if(  haltestelle_t::search_route( &h, 1u, false, w ) != haltestelle_t::ROUTE_OK  ) {
		logf("  paxr %d at %s for %s: no route\n", n, h->get_name(), d->get_name());
		return;
	}
	h->starte_mit_route( w );
	logf("  paxr %d at %s for %s via %s\n", n, h->get_name(), d->get_name(), w.get_zwischenziel().is_bound() ? w.get_zwischenziel()->get_name() : "-");
}
// expect_route X Y DX DY yes|no: does the planner find a route from the stop on X,Y to the one on DX,DY?
static void cmd_expect_route(int x, int y, int dx, int dy, const char *want)
{
	halthandle_t h = haltestelle_t::get_halt( ground(x,y)->get_pos(), PL );
	halthandle_t d = haltestelle_t::get_halt( ground(dx,dy)->get_pos(), PL );
	ware_t w( goods_manager_t::passengers );
	w.menge = 1;
	w.set_zielpos( d.is_bound() ? d->get_basis_pos() : koord(dx,dy) );
	const bool found = h.is_bound()  &&  haltestelle_t::search_route( &h, 1u, false, w ) == haltestelle_t::ROUTE_OK;
	const bool ok = found == (want  &&  strcmp( want, "yes" )==0);
	logf("%s expect_route %s -> %s %s (%s%s%s)\n", ok ? "ok  " : "FAIL", h.is_bound() ? h->get_name() : "?", d.is_bound() ? d->get_name() : "?", want ? want : "?", found ? "via " : "no route", found  &&  w.get_zwischenziel().is_bound() ? w.get_zwischenziel()->get_name() : "", "");
	if(  !ok  ) failures++;
}
// expect_via X Y DX DY VX VY OP N: passengers waiting at the stop on X,Y for the one on DX,DY whose next stop is the one on VX,VY
static void cmd_expect_via(int x, int y, int dx, int dy, int vx, int vy, const char *op, int limit)
{
	halthandle_t h = haltestelle_t::get_halt( ground(x,y)->get_pos(), PL );
	halthandle_t d = haltestelle_t::get_halt( ground(dx,dy)->get_pos(), PL );
	halthandle_t v = haltestelle_t::get_halt( ground(vx,vy)->get_pos(), PL );
	sint64 n = 0;
	const vector_tpl<ware_t> *wa = h.is_bound() ? h->get_waiting( goods_manager_t::passengers->get_catg_index() ) : NULL;
	if(  wa  ) {
		FOR(vector_tpl<ware_t>, const &w, *wa) {
			if(  w.get_ziel()==d  &&  w.get_zwischenziel()==v  ) n += w.menge;
		}
	}
	const bool ok = compare( n, op, limit );
	logf("%s expect_via %s -> %s via %s %s %d (%lld)\n", ok ? "ok  " : "FAIL", h.is_bound() ? h->get_name() : "?", d.is_bound() ? d->get_name() : "?", v.is_bound() ? v->get_name() : "?", op, limit, (long long)n);
	if(  !ok  ) failures++;
}
// expect_aboard NAME VX VY OP N: passengers aboard the convoy whose next stop is the one on VX,VY
// expect_through NAME OP N: passengers aboard riding on past their planned change (ware_t::planned_via)
static void cmd_expect_aboard(const char *name, halthandle_t via, bool through, const char *op, int limit)
{
	convoihandle_t cnv = find_cnv( name );
	sint64 n = 0;
	if(  cnv.is_bound()  ) {
		for(  uint8 i=0;  i<cnv->get_vehicle_count();  i++  ) {
			FOR(slist_tpl<ware_t>, const &w, cnv->get_vehikel(i)->get_cargo()) {
				if(  through ? w.planned_via.is_bound() : w.get_zwischenziel()==via  ) n += w.menge;
			}
		}
	}
	const bool ok = cnv.is_bound()  &&  compare( n, op, limit );
	logf("%s expect_%s %s %s%s %s %d (%lld)\n", ok ? "ok  " : "FAIL", through ? "through" : "aboard", name, through ? "" : "via ", through ? "" : (via.is_bound() ? via->get_name() : "?"), op, limit, (long long)n);
	if(  !ok  ) failures++;
}
// expect_entry NAME IDX CHANGEPOINT PX PY EXTRA: the line's entry IDX has that change point flag and passes the stop on
// PX,PY (-1 -1: none); the line is an extra service (0/1)
static void cmd_expect_entry(const char *name, int idx, int cp, int px, int py, int extra)
{
	if(  lines.find(name)==lines.end()  ) { logf("FAIL expect_entry: no line %s\n", name); failures++; return; }
	const schedule_t *s = lines[name]->get_schedule();
	if(  idx < 0  ||  idx >= s->get_count()  ) { logf("FAIL expect_entry %s %d: %d entries\n", name, idx, s->get_count()); failures++; return; }
	const schedule_entry_t &e = s->entries[idx];
	const bool passes_ok = px < 0 ? !e.has_passes() : (e.has_passes()  &&  e.passes.x == px  &&  e.passes.y == py);
	const bool ok = (e.is_change_point() ? 1 : 0) == cp  &&  passes_ok  &&  (s->is_extra() ? 1 : 0) == extra;
	logf("%s expect_entry %s %d: change point %d, passes %s, extra %d\n", ok ? "ok  " : "FAIL", name, idx, e.change_point, e.has_passes() ? e.passes.get_str() : "-", s->is_extra());
	if(  !ok  ) failures++;
}
// setextra LINEID [0|1]: a line of a loaded game (by id) and its convoys become an extra service (or not)
// linerides LINEID: what the line's convoys carry: aboard, riding past their planned change, where they stand
static linehandle_t line_by_id(int id)
{
	for(  int i=0;  i<MAX_PLAYER_COUNT;  i++  ) {
		if(  player_t *pl = W->get_player(i)  ) {
			vector_tpl<linehandle_t> all;
			pl->simlinemgmt.get_lines( simline_t::line, &all );
			FOR(vector_tpl<linehandle_t>, l, all) {
				if(  l.get_id()==id  ) {
					PL = pl;
					return l;
				}
			}
		}
	}
	logf("ERROR no line %d\n", id);
	failures++;
	return linehandle_t();
}
static void cmd_setextra(int id, bool on)
{
	linehandle_t l = line_by_id( id );
	if(  !l.is_bound()  ) return;
	l->get_schedule()->set_extra( on );
	for(  uint32 k=0;  k<l->count_convoys();  k++  ) {
		l->get_convoy(k)->get_schedule()->set_extra( on );
	}
	W->set_schedule_counter();
	logf("setextra %s %d (%u convoys)\n", l->get_name(), on, l->count_convoys());
}
// findlines TEXT: lines with convoys that stop at a stop whose name contains TEXT ("_" for a space)
static void cmd_findlines(const char *pat)
{
	std::string p = pat ? pat : "";
	for(  size_t i=0;  i<p.size();  i++  ) if(  p[i]=='_'  ) p[i] = ' ';
	for(  int i=0;  i<MAX_PLAYER_COUNT;  i++  ) {
		player_t *pl = W->get_player(i);
		if(  !pl  ) continue;
		vector_tpl<linehandle_t> all;
		pl->simlinemgmt.get_lines( simline_t::line, &all );
		FOR(vector_tpl<linehandle_t>, l, all) {
			const schedule_t *s = l->get_schedule();
			int at = -1;
			for(  uint8 k=0;  k<s->get_count();  k++  ) {
				const halthandle_t h = haltestelle_t::get_halt( s->entries[k].pos, pl );
				if(  h.is_bound()  &&  strstr( h->get_name(), p.c_str() )  ) { at = k; break; }
			}
			if(  at >= 0  &&  l->count_convoys() > 0  ) {
				logf("LINE %d type %d convoys %u entries %u at entry %d: %s\n", l.get_id(), (int)l->get_linetype(), l->count_convoys(), s->get_count(), at, l->get_name());
			}
		}
	}
}
// linesnamed TEXT: the lines whose name contains TEXT (_ for a space), with their stops
static void cmd_linesnamed(const char *pat)
{
	std::string p = pat ? pat : "";
	for(  size_t i=0;  i<p.size();  i++  ) if(  p[i]=='_'  ) p[i] = ' ';
	for(  int i=0;  i<MAX_PLAYER_COUNT;  i++  ) {
		player_t *pl = W->get_player(i);
		if(  !pl  ) continue;
		vector_tpl<linehandle_t> all;
		pl->simlinemgmt.get_lines( simline_t::line, &all );
		FOR(vector_tpl<linehandle_t>, l, all) {
			if(  !strstr( l->get_name(), p.c_str() )  ) continue;
			const schedule_t *s = l->get_schedule();
			logf("LINE %d type %d convoys %u entries %u extra %d: %s\n", l.get_id(), (int)l->get_linetype(), l->count_convoys(), s->get_count(), s->is_extra(), l->get_name());
			for(  uint8 k=0;  k<s->get_count();  k++  ) {
				const halthandle_t h = haltestelle_t::get_halt( s->entries[k].pos, pl );
				if(  !h.is_bound()  ) continue;
				uint32 ordinary = 0, extra = 0;
				FOR(vector_tpl<linehandle_t>, o, h->registered_lines) {
					if(  o->get_schedule()->is_extra()  ) extra++; else ordinary++;
				}
				logf("  %2u %s: lines %u ordinary, %u extra, convoys %u, walks %u, group %u, extra only %d, waiting %u, departed %lld\n", k, h->get_name(), ordinary, extra, h->registered_convoys.get_count(), h->get_walks().get_count(), h->get_walk_group().get_count(), (int)h->is_extra_only( goods_manager_t::INDEX_PAS ), h->get_ware_summe( goods_manager_t::passengers ), (long long)h->get_finance_history( 0, HALT_DEPARTED ));
			}
		}
	}
}
// extraonly: the lines and lineless convoys marked extra, and the stops where only extra services carry passengers
// or mail (haltestelle_t::is_extra_only: planned there as ordinary ones), with the time the flags take
static void cmd_extraonly()
{
	for(  int i=0;  i<MAX_PLAYER_COUNT;  i++  ) {
		player_t *pl = W->get_player(i);
		if(  !pl  ) continue;
		vector_tpl<linehandle_t> all;
		pl->simlinemgmt.get_lines( simline_t::line, &all );
		FOR(vector_tpl<linehandle_t>, l, all) {
			if(  l->get_schedule()->is_extra()  ) {
				logf("EXTRA LINE %d convoys %u entries %u: %s\n", l.get_id(), l->count_convoys(), l->get_schedule()->get_count(), l->get_name());
			}
		}
	}
	FOR(vector_tpl<convoihandle_t>, cnv, W->convoys()) {
		if(  !cnv->get_line().is_bound()  &&  cnv->get_schedule()  &&  cnv->get_schedule()->is_extra()  ) {
			logf("EXTRA CONVOY %d: %s\n", cnv.get_id(), cnv->get_name());
		}
	}
	const uint32 t0 = dr_time();
	haltestelle_t::rebuild_extra_only();
	const uint32 t1 = dr_time();
	int n = 0;
	FOR(vector_tpl<halthandle_t>, h, haltestelle_t::get_alle_haltestellen()) {
		const bool pax = h->is_extra_only( goods_manager_t::INDEX_PAS ), mail = h->is_extra_only( goods_manager_t::INDEX_MAIL );
		if(  pax  ||  mail  ) {
			logf("EXTRA ONLY %s%s %d,%d: %s\n", pax ? "pax" : "", mail ? " mail" : "", h->get_basis_pos().x, h->get_basis_pos().y, h->get_name());
			n++;
		}
	}
	logf("extraonly: %d stops of %u, %u ms\n", n, haltestelle_t::get_alle_haltestellen().get_count(), t1 - t0);
}
// setchangepoint LINEID TEXT: every entry of the line at a stop whose name contains TEXT becomes a change point
static void cmd_setchangepoint(int id, const char *pat)
{
	linehandle_t l = line_by_id( id );
	if(  !l.is_bound()  ) return;
	std::string p = pat ? pat : "";
	for(  size_t i=0;  i<p.size();  i++  ) if(  p[i]=='_'  ) p[i] = ' ';
	int n = 0;
	for(  int c=-1;  c<(int)l->count_convoys();  c++  ) {
		schedule_t *s = c<0 ? l->get_schedule() : l->get_convoy(c)->get_schedule();
		for(  uint8 k=0;  k<s->get_count();  k++  ) {
			const halthandle_t h = haltestelle_t::get_halt( s->entries[k].pos, l->get_owner() );
			if(  h.is_bound()  &&  strstr( h->get_name(), p.c_str() )  ) { s->entries[k].change_point = 1; if(  c<0  ) n++; }
		}
	}
	W->set_schedule_counter();
	logf("setchangepoint %s: %d entries\n", l->get_name(), n);
}
// ridescan LINEID: for every loading stop of the line, how many waiting passengers would ride through and what one
// scan costs (fresh choices, as when a train arrives after the routes changed)
static void cmd_ridescan(int id)
{
	linehandle_t l = line_by_id( id );
	if(  !l.is_bound()  ) return;
	const schedule_t *s = l->get_schedule();
	const uint8 n = s->get_count();
	double total_ms = 0;
	for(  uint8 e=0;  e<n;  e++  ) {
		const halthandle_t h = haltestelle_t::get_halt( s->entries[e].pos, l->get_owner() );
		if(  !h.is_bound()  ||  !s->entries[e].loads()  ) continue;
		vector_tpl<halthandle_t> stops;
		ride_rules_t rules;
		for(  uint8 k=1;  k<n;  k++  ) {
			const schedule_entry_t &en = s->entries[(e+k)%n];
			const halthandle_t ph = haltestelle_t::get_halt( en.pos, l->get_owner() );
			if(  !ph.is_bound()  ) continue;
			if(  ph==h  ) break;
			if(  en.unloads()  ) stops.append( ph );
			if(  !en.rides_through()  ) break;
			if(  en.is_change_point()  ) rules.cuts.append( ride_cut_t( ph, stops.get_count() ) );
		}
		if(  rules.cuts.empty()  ) continue;
		rules.prepare( h, stops );
		const vector_tpl<ware_t> *wa = h->get_waiting( goods_manager_t::passengers->get_catg_index() );
		if(  !wa  ) continue;
		long waiting = 0, rides = 0;
		const auto t0 = std::chrono::steady_clock::now();
		FOR(vector_tpl<ware_t>, const &w, *wa) {
			if(  !w.menge  ||  !w.get_zwischenziel().is_bound()  ||  w.get_ziel()==w.get_zwischenziel()  ) { waiting += w.menge; continue; }
			waiting += w.menge;
			if(  haltestelle_t::find_ride_through( w, w.get_zwischenziel(), stops, rules ).is_bound()  ) rides += w.menge;
		}
		const double ms = std::chrono::duration_cast<std::chrono::microseconds>( std::chrono::steady_clock::now() - t0 ).count() / 1000.0;
		total_ms += ms;
		logf("  at %s: waiting %ld, would ride through %ld (%.2f ms, %u packets)\n", h->get_name(), waiting, rides, ms, wa->get_count());
	}
	logf("RIDESCAN %s total %.2f ms\n", l->get_name(), total_ms);
}
static void cmd_linerides(int id)
{
	linehandle_t l = line_by_id( id );
	if(  !l.is_bound()  ) return;
	for(  uint32 k=0;  k<l->count_convoys();  k++  ) {
		convoihandle_t cnv = l->get_convoy(k);
		sint64 aboard = 0, through = 0;
		for(  uint8 i=0;  i<cnv->get_vehicle_count();  i++  ) {
			FOR(slist_tpl<ware_t>, const &w, cnv->get_vehikel(i)->get_cargo()) {
				aboard += w.menge;
				if(  w.planned_via.is_bound()  ) through += w.menge;
			}
		}
		const halthandle_t at = haltestelle_t::get_halt( cnv->front()->get_pos(), cnv->get_owner() );
		logf("  %s %s at %s: aboard %lld, past their planned change %lld, transported %lld\n", cnv->get_name(), state_name(cnv->get_state()), at.is_bound() ? at->get_name() : "-", (long long)aboard, (long long)through, (long long)cnv->get_finance_history(0, convoi_t::CONVOI_TRANSPORTED_GOODS));
	}
}
// expect_waiting X Y OP N: passengers waiting at the stop on X,Y
static void cmd_expect_waiting(int x, int y, const char *op, int limit)
{
	halthandle_t h = haltestelle_t::get_halt( ground(x,y)->get_pos(), PL );
	const sint64 n = h.is_bound() ? (sint64)h->get_ware_summe( goods_manager_t::passengers ) : -1;
	const bool ok = compare( n, op, limit );
	logf("%s expect_waiting %s %s %d (%lld)\n", ok ? "ok  " : "FAIL", h.is_bound() ? h->get_name() : "?", op, limit, (long long)n);
	if(  !ok  ) failures++;
}


// --- fork, Build window ---------------------------------------------------------------------------
#include "../gui/build_catalog.h"
#include "../gui/build_window.h"
#include "../gui/tool_selector.h"

/// the rest of a command's words as one text
static std::string rest_of(const std::vector<char *> &a, size_t from)
{
	std::string n;
	for(  size_t i=from;  i<a.size();  i++  ) n += std::string( i>from ? " " : "" ) + a[i];
	return n;
}

// expect_catalog [MIN_OBJECTS]: every tool of the toolbars is on exactly one card, no two versions of a card are alike
static void cmd_expect_catalog(int min_objects)
{
	tool_t::update_toolbars();
	const vector_tpl<build_card_t *> &cards = build_catalog_t::get_cards();
	std::map<const void *, int> objects;
	int versions = 0, borrowed = 0, twins = 0;
	FOR(vector_tpl<build_card_t *>, const c, cards) {
		for(  uint32 i=0;  i<c->versions.get_count();  i++  ) {
			const build_version_t &v = c->versions[i];
			if(  v.borrowed  ) { borrowed++; continue; }
			versions++;
			if(  v.desc  ) objects[v.desc]++;
			for(  uint32 k=0;  k<i;  k++  ) {
				const build_version_t &o = c->versions[k];
				if(  !o.borrowed  &&  o.switch_count==v.switch_count  &&  o.count_equal( v )==v.switch_count  ) {
					twins++;
					logf("  alike: %s and %s on card %s\n", o.name, v.name, c->key);
				}
			}
		}
	}
	int tools = 0, missing = 0, twice = 0;
	FOR(vector_tpl<toolbar_t *>, const bar, tool_t::toolbar_tool) {
		const char *title = bar->get_default_param();
		if(  bar==tool_t::toolbar_tool[0]  ||  !title  ||  !strcmp( title, "LISTTOOLS" )  ||  bar==toolbar_last_used_t::last_used_tools  ||  !bar->get_tool_selector()  ) continue;
		for(  uint32 i=0;  i<bar->get_tool_selector()->get_tool_count();  i++  ) {
			const tool_t *t = bar->get_tool_selector()->get_tool( i );
			if(  t==tool_t::dummy  ) continue;
			tools++;
			uint32 card, version;
			// an object in two toolbars has one card, found by its name
			const char *par = t->get_default_param( W->get_active_player() );
			if(  !build_catalog_t::find( t, NULL, card, version )  &&  !(par  &&  build_catalog_t::find_object( par, card, version ))  ) {
				missing++;
				logf("  no card: toolbar %s tool %d %s\n", title, t->get_id(), par ? par : "");
			}
		}
	}
	for(  std::map<const void *, int>::iterator i=objects.begin();  i!=objects.end();  ++i  ) twice += i->second > 1;
	const bool ok = missing==0  &&  twice==0  &&  twins==0  &&  (int)objects.size() >= min_objects;
	logf("%s expect_catalog %d: %d tools in the toolbars, %d objects and %d other tools on %d cards, %d borrowed, missing %d, twice %d, alike %d\n",
		ok ? "ok  " : "FAIL", min_objects, tools, (int)objects.size(), versions - (int)objects.size(), (int)cards.get_count(), borrowed, missing, twice, twins);
	if(  !ok  ) failures++;
}

// catalog: the sections with their numbers of cards and versions
static void cmd_catalog()
{
	const vector_tpl<build_card_t *> &cards = build_catalog_t::get_cards();
	for(  uint8 t=0;  t<build_catalog_t::MAX_TABS;  t++  ) for(  uint8 s=0;  s<build_catalog_t::MAX_SECTIONS;  s++  ) {
		int n = 0, v = 0;
		FOR(vector_tpl<build_card_t *>, const c, cards) if(  c->tab==t  &&  c->section==s  ) { n++; v += c->get_own_count(); }
		if(  n  ) logf("catalog %-10s %-18s %3d cards %4d versions\n", build_catalog_t::get_tab_name( t ), build_catalog_t::get_section_name( s ), n, v);
	}
}

// expect_buildcard OBJECT TAB/SECTION CARD NAME...: the object is on that card ("_" for a space in the section)
static void cmd_expect_buildcard(const char *object, const char *where, const std::string &name)
{
	uint32 card, version;
	std::string have = "no card", at = "-";
	if(  build_catalog_t::find_object( object, card, version )  ) {
		const build_card_t &c = *build_catalog_t::get_cards()[card];
		have = c.key;
		at = std::string( build_catalog_t::get_tab_name( c.tab ) ) + "/" + build_catalog_t::get_section_name( c.section );
		for(  size_t i=0;  i<at.size();  i++  ) if(  at[i]==' '  ) at[i] = '_';
	}
	const bool ok = have==name  &&  at==where;
	logf("%s expect_buildcard %s: %s on \"%s\"\n", ok ? "ok  " : "FAIL", object, at.c_str(), have.c_str());
	if(  !ok  ) failures++;
}

// expect_hand OBJECT|-: the tool in hand builds that object
static void cmd_expect_hand(const std::string &object)
{
	uint32 card, version;
	const char *have = "-";
	if(  build_window_t::get_in_hand( card, version )  ) have = build_catalog_t::get_cards()[card]->versions[version].name;
	const bool ok = object==have;
	logf("%s expect_hand %s: %s\n", ok ? "ok  " : "FAIL", object.c_str(), have);
	if(  !ok  ) failures++;
}

static int count_found()
{
	int n = 0;
	if(  build_window_t *w = build_window_t::get_window()  ) {
		FOR(vector_tpl<build_item_t>, const &i, w->get_list_items()) n += i.type==build_item_t::CARD  ||  i.type==build_item_t::CELL;
	}
	return n;
}

// buildwindow TAB SECTION|- [SEARCH...]: the window at that tab and section, or with search results
static void cmd_buildwindow(const char *tab, const char *section, const std::string &search)
{
	uint8 t = 0, s = 0xFF;
	for(  uint8 i=0;  i<build_catalog_t::MAX_TABS;  i++  ) if(  !strcmp( build_catalog_t::get_tab_name( i ), tab )  ) t = i;
	std::string wanted = section ? section : "-";
	for(  size_t i=0;  i<wanted.size();  i++  ) if(  wanted[i]=='_'  ) wanted[i] = ' ';
	for(  uint8 i=0;  i<build_catalog_t::MAX_SECTIONS;  i++  ) if(  wanted==build_catalog_t::get_section_name( i )  ) s = i;
	if(  !build_counts_t::is_complete()  ) build_counts_t::count_all();
	build_window_t::open( t );
	build_window_t::get_window()->show( s, search.c_str() );
	logf("buildwindow %s %s '%s': %d cards\n", tab, wanted.c_str(), search.c_str(), count_found());
}

static void cmd_expect_found(const char *op, int limit)
{
	const int n = count_found();
	const bool ok = compare( n, op, limit );
	logf("%s expect_found %s %d (%d)\n", ok ? "ok  " : "FAIL", op, limit, n);
	if(  !ok  ) failures++;
}

// sidebymouse X Y above|below: the mouse on that half of the tile while a stop follows it
static void cmd_sidebymouse(int x, int y, const char *half)
{
	const koord3d p = ground( x, y )->get_pos();
	W->get_viewport()->change_world_position( p );
	const scr_coord t = W->get_viewport()->get_screen_coord( p );
	const scr_coord_val r = get_tile_raster_width();
	build_window_t::set_side_by_mouse( true );
	build_window_t::follow_mouse( scr_coord( t.x + r / 2, t.y + r * 3 / 4 + (half  &&  !strcmp( half, "above" ) ? -r / 8 : r / 8) ), p );
	build_window_t::set_side_by_mouse( false );
}


// key CHAR|CODE|TAB|F1..F12 [X Y]: a key pressed as the player does it, through the top window and then the map; the cursor on X,Y
static void cmd_key(const char *key, bool on_tile, int x, int y)
{
	int code = key[1]==0 ? key[0] : key[0]=='F' ? SIM_KEY_F1 + atoi( key + 1 ) - 1 : !strcmp( key, "TAB" ) ? SIM_KEY_TAB : atoi( key );
	if(  on_tile  ) {
		W->get_zeiger()->change_pos( ground( x, y )->get_pos() );
	}
	event_t *ev = new event_t( EVENT_KEYBOARD );
	ev->ev_code = code;
	queue_event( ev );
	interaction_t().check_events();
	logf("key %s (%d)\n", key, code);
}

// wheel up|down N [left]: N wheel steps with the mouse over the list of the open Build window (left: over its sections)
static void cmd_wheel(const char *dir, int n, bool left)
{
	build_window_t *w = build_window_t::get_window();
	if(  !w  ) { logf("ERROR wheel: no Build window\n"); failures++; return; }
	W->get_view()->display( true );
	win_display_flush( 0.0 );
	const sint32 before = w->get_list_seen();
	const scr_coord p = win_get_pos( w ) + scr_coord( left ? 20 : w->get_list_pos().x + 60, w->get_windowsize().h / 2 );
	for(  int i=0;  i<n;  i++  ) {
		event_t *ev = new event_t( EVENT_CLICK );
		ev->ev_code = !strcmp( dir, "up" ) ? MOUSE_WHEELUP : MOUSE_WHEELDOWN;
		ev->mx = ev->cx = p.x;
		ev->my = ev->cy = p.y;
		queue_event( ev );
		interaction_t().check_events();
		W->get_view()->display( true );
		win_display_flush( 0.0 );
	}
	logf("wheel %s %d: seen to %d, now to %d of %d\n", dir, n, before, w->get_list_seen(), w->get_list_height());
}

// expect_listend yes|no: the end of the Build window's list can be seen
static void cmd_expect_listend(const char *want)
{
	const build_window_t *w = build_window_t::get_window();
	const bool end = w  &&  w->get_list_seen() >= w->get_list_height();
	const bool ok = end == !strcmp( want, "yes" );
	logf("%s expect_listend %s: seen to %d of %d\n", ok ? "ok  " : "FAIL", want, w ? w->get_list_seen() : 0, w ? w->get_list_height() : 0);
	if(  !ok  ) failures++;
}

// clickcard OBJECT...|-: a click on that object's card or cell (-: the last one of the list) in the open Build window, at its
// place on the screen; fails if that place cannot be seen or the click does not take the card
static void cmd_clickcard(const std::string &object)
{
	build_window_t *w = build_window_t::get_window();
	uint32 card = 0, version = 0;
	if(  w  &&  object=="-"  ) {
		FOR(vector_tpl<build_item_t>, const &i, w->get_list_items()) if(  i.type==build_item_t::CARD  ||  i.type==build_item_t::CELL  ) card = i.card;
	}
	else if(  !w  ||  !build_catalog_t::find_object( object.c_str(), card, version )  ) { logf("ERROR clickcard %s\n", object.c_str()); failures++; return; }
	W->get_view()->display( true );
	win_display_flush( 0.0 );
	FOR(vector_tpl<build_item_t>, const &i, w->get_list_items()) {
		if(  (i.type==build_item_t::CARD  ||  i.type==build_item_t::CELL)  &&  i.card==card  ) {
			const scr_coord p = win_get_pos( w ) + w->get_list_pos() + i.r.get_pos() + scr_coord( i.r.w / 2, i.r.h / 2 );
			for(  int up=0;  up<2;  up++  ) {
				event_t *ev = new event_t( up ? EVENT_RELEASE : EVENT_CLICK );
				ev->ev_code = MOUSE_LEFTBUTTON;
				ev->mx = ev->cx = p.x;
				ev->my = ev->cy = p.y;
				queue_event( ev );
				interaction_t().check_events();
			}
			uint32 hand, v;
			const bool seen = i.r.y + i.r.h / 2 < w->get_list_seen()  &&  p.y > win_get_pos( w ).y + w->get_list_pos().y;
			const bool ok = seen  &&  build_window_t::get_in_hand( hand, v )  &&  hand == card;
			logf("%s clickcard %s at %d,%d: %s\n", ok ? "ok  " : "FAIL", object.c_str(), p.x, p.y, seen ? "seen" : "out of view");
			if(  !ok  ) failures++;
			return;
		}
	}
	logf("ERROR clickcard %s: not in the list\n", object.c_str());
	failures++;
}

static void run_command(std::vector<char *> &a)
{
	const std::string c = a[0];
	#define I(n) (a.size()>(n) ? atoi(a[n]) : 0)
	#define S(n) (a.size()>(n) ? a[n] : NULL)
	if(  c=="include"  ) {
		if(  !S(1)  ) { logf("ERROR include needs a file\n"); failures++; return; }
		std::string p = S(1);
		const bool absolute = p[0]=='/'  ||  p[0]=='\\'  ||  (p.size()>1  &&  p[1]==':');
		run_script( absolute  ||  script_dirs.empty() ? p : script_dirs.back() + p );
	}
	else if(  c=="expect"  ) cmd_expect( S(1), S(2), S(3), I(4), false );
	else if(  c=="expect_each"  ) cmd_expect( S(1), S(2), S(3), I(4), true );
	else if(  c=="expect_stuck"  ) cmd_expect_stuck( S(1), I(2) );
	else if(  c=="expect_messages"  ) {   // expect_messages TEXT OP N: news messages containing TEXT (one word, _ for a space)
		std::string t = S(1);
		for(  size_t i=0;  i<t.size();  i++  ) if(  t[i]=='_'  ) t[i] = ' ';
		int n = 0;
		FOR( slist_tpl<message_t::node *>, const m, W->get_message()->get_list() ) {
			if(  strstr( m->msg, t.c_str() )  ) {
				n++;
			}
		}
		if(  !compare( n, S(2), I(3) )  ) { logf("FAIL expect_messages %s %s %d: %d\n", S(1), S(2), I(3), n); failures++; }
		else { logf("ok   expect_messages %s %s %d (%d)\n", S(1), S(2), I(3), n); }
	}
	else if(  c=="expect_parkedat"  ) cmd_expect_parkedat( S(1), I(2), I(3), S(4), I(5) );
	else if(  c=="expect_tracks"  ) cmd_expect_tracks( I(1), I(2), S(3), I(4) );
	else if(  c=="platforms"  ) cmd_platforms( I(1), I(2) );
	else if(  c=="cardview"  ) { env_t::platform_cards = (uint8)I(1); logf("cardview %d\n", I(1)); }   // platform cards: 0 off, 1 chosen stops, 2 all stops
	else if(  c=="expect_platform"  ) cmd_expect_platform( I(1), I(2), S(3), S(4) );
	else if(  c=="platformnumber"  ) cmd_platform_number( I(1), I(2), S(3), S(4) );
	else if(  c=="platformsign"  ) cmd_platform_sign( S(1), I(2), I(3), S(4), a.size()>5  &&  !strcmp( S(5), "ctrl" ) );
	else if(  c=="expect_platform_state"  ) cmd_expect_platform_state( S(1), S(2), S(3) );
	else if(  c=="numberstands"  ) {
		bool empty = false, all = false;
		for(  size_t i=4;  i<a.size();  i++  ) { empty |= !strcmp( a[i], "empty" ); all |= !strcmp( a[i], "all" ); }
		cmd_number_stands( I(1), I(2), S(3), empty, all );
	}
	else if(  c=="expect_board"  ) cmd_expect_board( I(1), I(2), S(3), S(4), S(5) );
	else if(  c=="cityboard"  ) {   // cityboard NAME 0|1: every line whose name starts with NAME ("_" for a space; also after a load) and its convoys on the city board
		std::string n = S(1) ? S(1) : "";
		for(  size_t i=0;  i<n.size();  i++  ) if(  n[i]=='_'  ) n[i] = ' ';
		vector_tpl<linehandle_t> all;
		PL->simlinemgmt.get_lines( simline_t::line, &all );
		int found = 0;
		FOR( vector_tpl<linehandle_t>, l, all ) {
			if(  strncmp( l->get_name(), n.c_str(), n.size() )  ) continue;
			l->get_schedule()->set_city_board( I(2)!=0 );
			for(  uint32 k=0;  k<l->count_convoys();  k++  ) l->get_convoy(k)->get_schedule()->set_city_board( I(2)!=0 );
			logf("cityboard %s %d\n", l->get_name(), I(2));
			found++;
		}
		if(  !found  ) { logf("ERROR cityboard: no line %s\n", n.c_str()); failures++; }
	}
	else if(  c=="linename"  ) {   // linename LINE NAME...: the line made as LINE gets that name (with spaces)
		std::string n; for(  size_t i=2;  i<a.size();  i++  ) n += std::string(i>2 ? " " : "") + a[i];
		if(  lines.find(S(1))==lines.end()  ) { logf("ERROR no line %s\n", S(1)); failures++; }
		else { lines[S(1)]->set_name( n.c_str() ); logf("linename %s %s\n", S(1), n.c_str()); }
	}
	else if(  c=="expect_sign"  ) {
		std::string what;
		for(  size_t i=2;  i<a.size();  i++  ) what += std::string(i>2 ? " " : "") + a[i];
		cmd_expect_sign( S(1), what );
	}
	else if(  c=="signs"  ) {   // signs PATTERN [MINUTES]: every minute for MINUTES (default 0: once) the destination signs of the matching convoys with their next stop
		const int mins = a.size()>2 ? I(2) : 0;
		for(  int m=0;  m<=mins;  m++  ) {
			if(  m > 0  ) cmd_run( 1, 0 );
			FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) {
				if(  cnv->get_vehicle_count()==0  ||  !cnv_matches( cnv, S(1) )  ||  !cnv->get_schedule()  ) continue;
				convoy_sign_t sign;
				const bool has = sign.update( cnv );
				const schedule_t *sch = cnv->get_schedule();
				const halthandle_t next = haltestelle_t::get_halt( sch->get_current_entry().pos, cnv->get_owner() );
				logf("  [%lld] SIGN %s entry %d next %s: %s\n", (long long)W->get_calendar_minutes(), cnv->get_name(), (int)sch->get_current_stop(), next.is_bound() ? next->get_name() : "-", has ? sign.destination : "-");
			}
		}
	}
	else if(  c=="expect_lines"  ) {
		std::string what;
		for(  size_t i=4;  i<a.size();  i++  ) what += std::string(i>4 ? " " : "") + a[i];
		cmd_expect_lines( I(1), I(2), S(3), what );
	}
	else if(  c=="platformflags"  ) {   // platformflags X Y FLAGS: the card forms of the stop on that tile (haltestelle_t::PLATFORMS_*)
		const halthandle_t h = halt_at( I(1), I(2) );
		if(  h.is_bound()  ) { h->set_platform_flags( (uint8)I(3) ); logf("platformflags %s %d\n", h->get_name(), I(3)); }
		else { logf("ERROR platformflags: no stop at %d,%d\n", I(1), I(2)); failures++; }
	}
	else if(  c=="expect_card"  ) {
		const bool dest = a.size() > 4  &&  !strcmp( a[4], "dest" );
		std::string what;
		for(  size_t i=dest ? 5 : 4;  i<a.size();  i++  ) what += std::string(i>(dest ? 5u : 4u) ? " " : "") + a[i];
		cmd_expect_card( I(1), I(2), S(3), dest, what );
	}
	else if(  c=="expect_display"  ) {
		std::string what;
		for(  size_t i=4;  i<a.size();  i++  ) what += std::string(i>4 ? " " : "") + a[i];
		cmd_expect_display( I(1), I(2), S(3), what );
	}
	else if(  c=="expect_heading"  ) {
		std::string what;
		for(  size_t i=4;  i<a.size();  i++  ) what += std::string(i>4 ? " " : "") + a[i];
		cmd_expect_heading( I(1), I(2), S(3), what );
	}
	else if(  c=="expect_front"  ) cmd_expect_front( S(1), I(2), I(3) );
	else if(  c=="expect_state"  ||  c=="expect_wait"  ) {
		std::string what;
		for(  size_t i=2;  i<a.size();  i++  ) what += std::string(i>2 ? " " : "") + a[i];
		cmd_expect_now( S(1), what, c=="expect_wait" );
	}
	else if(  c=="newworld"  ) cmd_newworld( I(1), I(2) );
	else if(  c=="list"  ) cmd_list( S(1) );
	else if(  c=="waydesc"  ) {
		track_desc = way_builder_t::get_desc( S(1) );
		if(  !track_desc  ) { logf("ERROR no way %s\n", S(1)); failures++; }
	}
	else if(  c=="track"  ) cmd_track( I(1), I(2), I(3), I(4) );
	else if(  c=="wire"  ) cmd_wire( S(1), I(2), I(3), I(4), I(5) );
	else if(  c=="station"  ) cmd_station( S(1), I(2), I(3) );
	else if(  c=="stations"  ) { for(  int x=I(2);  x<=I(3);  x++  ) cmd_station( S(1), x, I(4) ); }       // stations NAME x0 x1 y
	else if(  c=="vstations"  ) { for(  int y=I(3);  y<=I(4);  y++  ) cmd_station( S(1), I(2), y ); }      // vstations NAME x y0 y1
	else if(  c=="sign"  ) cmd_sign( S(1), I(2), I(3), S(4) ? S(4) : "B" );
	else if(  c=="depot"  ) cmd_depot( S(1), I(2), I(3) );
	else if(  c=="vehicles"  ) {
		vehicles.clear();
		for(  size_t i=1;  i<a.size();  i++  ) {
			const vehicle_desc_t *d = vehicle_builder_t::get_info( a[i] );
			if(  d  ) vehicles.push_back(d);
			else { logf("ERROR no vehicle %s\n", a[i]); failures++; }
		}
	}
	else if(  c=="line"  ) { cur_sched = new train_schedule_t(); cur_line_name = S(1); cur_line_tram = false; cur_line_bus = false; }
	else if(  c=="tramline"  ) { cur_sched = new tram_schedule_t(); cur_line_name = S(1); cur_line_tram = true; cur_line_bus = false; }
	else if(  c=="busline"  ) { cur_sched = new truck_schedule_t(); cur_line_name = S(1); cur_line_tram = false; cur_line_bus = true; }
	else if(  c=="stop"  ) cmd_stop( I(1), I(2), I(3), I(4), S(5) );
	else if(  c=="couple"  ) cmd_couple( S(1), I(2) );
	else if(  c=="missed"  ) { lines[S(1)]->add_missed_coupling( I(2), I(3) ); logf("  missed coupling %s entry %d slot %d added\n", S(1), I(2), I(3)); }
	else if(  c=="takemissed"  ) { sint64 sl = -1; const bool ok = lines[S(1)]->take_missed_coupling( I(2), sl ); logf("  take missed coupling %s entry %d: %s slot %lld\n", S(1), I(2), ok ? "found" : "none", (long long)sl); }
	else if(  c=="holdline"  ) { lines[S(1)]->set_hold_marker( I(2)!=0 ); logf("holdline %s %d\n", S(1), I(2)); }
	else if(  c=="vstates"  ) env_t::show_vehicle_states = I(1);
	else if(  c=="timetable"  ) { cur_sched->entries.back().departure_interval = I(1); cur_sched->entries.back().departure_offset = I(2); if(  S(3)  ) cur_sched->entries.back().departure_window = I(3); }   /* timetable INTERVAL OFFSET [WINDOW] */
	else if(  c=="boardline"  ) {   // boardline TEXT|auto: the line number boards show from the last stop added on
		schedule_entry_t &e = cur_sched->entries.back();
		if(  strcmp( S(1), "auto" ) == 0  ) e.board_auto |= 1 << schedule_entry_t::BOARD_LINE;
		else e.board_text[schedule_entry_t::BOARD_LINE] = S(1);
	}
	else if(  c=="endline"  ) cmd_endline();
	else if(  c=="convoy"  ) cmd_convoy( I(1), I(2), S(3), a.size()>4 ? I(4) : 1 );
	else if(  c=="run"  ) cmd_run( I(1), I(2) );
	else if(  c=="report_after"  ) report_after = I(1);
	else if(  c=="events"  ) log_events = S(1) && !strcmp(S(1), "on");
	else if(  c=="stopline"  ) { for(  size_t i=1;  i<a.size();  i++  ) stop_lines.push_back( atoi(a[i]) ); }
	else if(  c=="waits"  ) log_wait = S(1) && !strcmp(S(1), "on");
	else if(  c=="stops"  ) log_stops = S(1) && !strcmp(S(1), "on");
	else if(  c=="summary"  ) cmd_summary();
	else if(  c=="status"  ) check( true );
	else if(  c=="run_until_claim"  ) cmd_run_until_claim( I(1) );
	else if(  c=="route"  ) cmd_route( S(1) );
	else if(  c=="dump"  ) cmd_dump( I(1), I(2), I(3), I(4) );
	else if(  c=="roads"  ) cmd_roads( I(1), I(2), I(3), I(4) );
	else if(  c=="roadsjson"  ) cmd_roadsjson( I(1), I(2), I(3), I(4), S(5) );
	else if(  c=="railsjson"  ) cmd_railsjson( I(1), I(2), I(3), I(4), S(5) );
	else if(  c=="signs"  ) cmd_signs();
	else if(  c=="town"  ) cmd_town( S(1), I(2), I(3), I(4) );
	else if(  c=="placeholder"  ) { std::string n; for(size_t i=3;i<a.size();i++) n += std::string(i>3?" ":"")+a[i]; cmd_placeholder( I(1), I(2), n ); }
	else if(  c=="villages"  ) {   // villages convert|dry|revert
		if(  S(1)  &&  !strcmp( S(1), "revert" )  ) logf("villages revert: %u\n", village_tools_t::revert( W ));
		else logf("villages %s: %u\n", S(1) ? S(1) : "?", village_tools_t::convert( W, "villages.tsv", S(1)  &&  !strcmp( S(1), "dry" ) ));
	}
	else if(  c=="expect_village"  ) { std::string n; for(size_t i=3;i<a.size();i++) n += std::string(i>3?" ":"")+a[i]; cmd_expect_village( I(1), I(2), n ); }
	else if(  c=="expect_villages"  ) cmd_expect_villages( S(1), I(2) );
	else if(  c=="villageinfo"  ) cmd_villageinfo( S(1) );
	else if(  c=="expect_hall"  ) cmd_expect_hall( I(1), I(2) );
	else if(  c=="expect_placeholder"  ) cmd_expect_placeholder( I(1), I(2), I(3) );
	else if(  c=="villagestats"  ) cmd_villagestats();
	else if(  c=="villagereassign"  ||  c=="townreassign"  ) {
		// villagereassign TOWN VILLAGE... X0 Y0 X1 Y1 (the last four are numbers)
		std::string v;
		const size_t last = a.size() - 4;
		if(  c=="villagereassign"  ) for(size_t i=2;i<last;i++) v += std::string(i>2?" ":"")+a[i];
		cmd_villagereassign( S(1), v, atoi(a[last]), atoi(a[last+1]), atoi(a[last+2]), atoi(a[last+3]) );
	}
	else if(  c=="newvillage"  ) cmd_newvillage( S(1), I(2), I(3) );
	else if(  c=="newvillage_tree"  ) cmd_newvillage_tree( S(1), I(2), I(3) );
	else if(  c=="villagetool"  ) {
		std::string v, n; bool second = false;
		for(size_t i=2;i<a.size();i++) { if(  !strcmp(a[i], "=")  ) { second = true; continue; } std::string &t = second ? n : v; t += std::string(t.empty()?"":" ")+a[i]; }
		cmd_villagetool( S(1) ? S(1)[0] : '?', v, n );
	}
	else if(  c=="renametown"  ||  c=="expect_townshown"  ) {
		std::string v, n; bool second = false;
		for(size_t i=1;i<a.size();i++) { if(  !strcmp(a[i], "=")  ) { second = true; continue; } std::string &t = second ? n : v; t += std::string(t.empty()?"":" ")+a[i]; }
		if(  c=="renametown"  ) cmd_renametown( v, n ); else cmd_expect_townshown( v, n );
	}
	else if(  c=="expect_shown"  ) {
		std::string v, n; bool second = false;
		for(size_t i=1;i<a.size();i++) { if(  !strcmp(a[i], "=")  ) { second = true; continue; } std::string &t = second ? n : v; t += std::string(t.empty()?"":" ")+a[i]; }
		cmd_expect_shown( v, n );
	}
	else if(  c=="stopin"  ) cmd_stopin( I(1), I(2), I(3), I(4), S(5) ? S(5) : "" );
	else if(  c=="expect_boxvillage"  ) { std::string n; for(size_t i=5;i<a.size();i++) n += std::string(i>5?" ":"")+a[i]; cmd_expect_boxvillage( I(1), I(2), I(3), I(4), n ); }
	else if(  c=="expect_stopname"  ) {   // expect_stopname TEXT...: the last stopnear's name starts with TEXT
		std::string n; for(size_t i=1;i<a.size();i++) n += std::string(i>1?" ":"")+a[i];
		const bool ok = last_stop_name.compare( 0, n.size(), n ) == 0;
		logf("%s expect_stopname %s: %s\n", ok ? "ok  " : "FAIL", n.c_str(), last_stop_name.c_str());
		if(  !ok  ) failures++;
	}
	else if(  c=="expect_hallnamed"  ) { std::string n; for(size_t i=1;i<a.size();i++) n += std::string(i>1?" ":"")+a[i]; cmd_expect_hallnamed( n ); }
	else if(  c=="expect_nearest"  ) cmd_expect_nearest( S(1) );
	else if(  c=="marklimits"  ) cmd_expect_limits( S(1), true );
	else if(  c=="expect_limits"  ) cmd_expect_limits( S(1), false );
	else if(  c=="expect_placeholders"  ) cmd_expect_placeholders( I(1) );
	else if(  c=="removehallnamed"  ) {   // removehallnamed NAME...: tear the village's hall down
		std::string n; for(size_t i=1;i<a.size();i++) n += std::string(i>1?" ":"")+a[i];
		const stadt_t::village_t *v = village_named( n, NULL );
		gebaeude_t *gb = v ? building_at( v->hall.x, v->hall.y ) : NULL;
		if(  gb  &&  gb->is_village_hall()  ) { hausbauer_t::remove( W->get_public_player(), gb ); logf("removed the hall of %s\n", n.c_str()); }
		else { logf("ERROR no hall of %s\n", n.c_str()); failures++; }
	}

	else if(  c=="movehall"  ) cmd_movehall( I(1), I(2), I(3), I(4), false );   // movehall X Y NX NY
	else if(  c=="movehallnamed"  ) {   // movehallnamed VILLAGE... = NX NY [exact|refused]: to the nearest free tile (exact: that tile)
		std::string n; size_t i = 1;
		for(  ;  i < a.size()  &&  strcmp( a[i], "=" ) != 0;  i++  ) n += std::string(i>1?" ":"")+a[i];
		const stadt_t::village_t *v = village_named( n, NULL );
		if(  !v  ||  i + 2 >= a.size()  ) { logf("ERROR movehallnamed %s: no such village or no target\n", n.c_str()); failures++; }
		else {
			const std::string how = i + 3 < a.size() ? std::string( a[i + 3] ) : std::string();
			koord to( atoi( a[i + 1] ), atoi( a[i + 2] ) );
			if(  how.empty()  ) to = free_tile_near( to.x, to.y );
			cmd_movehall( v->hall.x, v->hall.y, to.x, to.y, how == "refused" );
		}
	}
	else if(  c=="removehall"  ) {   // removehall X Y: tear the hall down (as the public service)
		gebaeude_t *gb = building_at( I(1), I(2) );
		if(  gb  &&  gb->is_village_hall()  ) { hausbauer_t::remove( W->get_public_player(), gb ); logf("removed the hall at %d,%d\n", I(1), I(2)); }
		else { logf("ERROR no hall at %d,%d\n", I(1), I(2)); failures++; }
	}

	else if(  c=="regions"  ) {   // regions FILE: import a regions file (path from the work dir, e.g. layouts/x.tsv)
		const char *err = region_manager_t::import_file( W, S(1), NULL );
		if(  err  ) { logf("ERROR regions %s: %s\n", S(1), err); failures++; }
		else logf("regions %s: %d regions, depth %d\n", S(1), (int)region_manager_t::get_count() - 1, (int)region_manager_t::get_max_depth());
	}
	else if(  c=="regionborders"  ) {   // regionborders DEPTH: borders and names on the map down to that level (0 off)
		env_t::region_borders = (uint8)I(1);
		W->set_dirty();
		logf("region_borders %d\n", I(1));
	}
	else if(  c=="addregion"  ||  c=="addregion!"  ) {   // addregion NAME PARENT|- [CODE]: a new region (the first child of a region takes its land)
		uint16 id = 0;
		const char *err = region_manager_t::add_region( S(1), region_arg( S(2) ), S(3) ? S(3) : "", id );
		region_result( (std::string("addregion ") + S(1)).c_str(), err, c[c.size()-1] == '!' );
	}
	else if(  c=="moveregion"  ||  c=="moveregion!"  ) {   // moveregion NAME PARENT|-: under another parent
		const char *err = region_manager_t::move_region( region_arg( S(1) ), region_arg( S(2) ) );
		region_result( (std::string("moveregion ") + S(1) + " " + S(2)).c_str(), err, c[c.size()-1] == '!' );
	}
	else if(  c=="mergeregion"  ||  c=="mergeregion!"  ) {   // mergeregion NAME TARGET: NAME disappears into TARGET
		const char *err = region_manager_t::merge_region( region_arg( S(1) ), region_arg( S(2) ) );
		region_result( (std::string("mergeregion ") + S(1) + " " + S(2)).c_str(), err, c[c.size()-1] == '!' );
	}
	else if(  c=="renameregion"  ) {   // renameregion NAME NEWNAME
		region_manager_t::rename( region_arg( S(1) ), S(2) );
		region_manager_t::after_change( W );
		logf("renameregion %s %s\n", S(1), S(2));
	}
	else if(  c=="expect_haslabel"  ) {   // expect_haslabel NAME: the region has a name point inside its land
		const uint16 id = region_arg( S(1) );
		const region_t *r = region_manager_t::get( id );
		const bool ok = r  &&  r->label != koord::invalid  &&  region_manager_t::get_at( r->label, r->depth ) == id;
		logf("%s expect_haslabel %s: %d,%d\n", ok ? "ok  " : "FAIL", S(1), r ? r->label.x : -1, r ? r->label.y : -1);
		if(  !ok  ) failures++;
	}
	else if(  c=="expect_parent"  ) {   // expect_parent NAME PARENT|-
		const uint16 id = region_arg( S(1) );
		const uint16 p = region_manager_t::get_parent( id );
		const char *have = p ? region_manager_t::get_name( p ) : "-";
		const bool ok = id  &&  S(2)  &&  !strcmp( have, S(2) );
		logf("%s expect_parent %s %s: %s (depth %d)\n", ok ? "ok  " : "FAIL", S(1), S(2), have, (int)region_manager_t::get_depth( id ));
		if(  !ok  ) failures++;
	}
	else if(  c=="expect_regiontiles"  ) {   // expect_regiontiles NAME OP N: tiles of the region in the map
		const uint16 id = region_arg( S(1) );
		const int n = id ? count_region_tiles( id ) : -1;
		const int v = I(3);
		const char *op = S(2);
		const bool ok = id  &&  op  &&  ((!strcmp(op, "=") && n == v)  ||  (!strcmp(op, ">") && n > v)  ||  (!strcmp(op, "<") && n < v));
		logf("%s expect_regiontiles %s %s %d: %d\n", ok ? "ok  " : "FAIL", S(1), op ? op : "?", v, n);
		if(  !ok  ) failures++;
	}
	else if(  c=="landsnapshot"  ) {   // landsnapshot: the land as it is now (the Regions window opening)
		region_manager_t::take_snapshot();
		logf("landsnapshot\n");
	}
	else if(  c=="regiontool"  ) {   // regiontool brush|outline REGION [SIZE]: the editor's tool selected
		const tool_edit_region_t::mode_t m = S(1)  &&  !strcmp( S(1), "outline" ) ? tool_edit_region_t::OUTLINE : tool_edit_region_t::BRUSH;
		tool_edit_region_t::set_brush_size( a.size() > 3 ? (uint8)I(3) : 1 );
		const bool ok = tool_edit_region_t::start( m, region_arg( S(2) ) )  &&  tool_edit_region_t::is_active();
		logf("%s regiontool %s %s: %s\n", ok ? "ok  " : "FAIL", S(1), S(2), ok ? "active" : "not selected");
		if(  !ok  ) failures++;
	}
	else if(  c=="toolclick"  ) {   // toolclick X Y [ctrl|shift]: a click with the selected tool
		tool_t *t = W->get_tool( W->get_active_player_nr() );
		const uint8 f = S(3) ? (!strcmp( S(3), "ctrl" ) ? tool_t::WFL_CTRL : !strcmp( S(3), "shift" ) ? tool_t::WFL_SHIFT : 0) : 0;
		tool_at( t, I(1), I(2), f, 0 );
		tool_at( t, I(1), I(2), f, 2 );
		logf("toolclick %d,%d %s\n", I(1), I(2), S(3) ? S(3) : "");
	}
	else if(  c=="tooldrag"  ) {   // tooldrag X0 Y0 X1 Y1 [shift]: the mouse pressed at the first tile, moved to the second, released
		tool_t *t = W->get_tool( W->get_active_player_nr() );
		const uint8 f = S(5)  &&  !strcmp( S(5), "shift" ) ? tool_t::WFL_SHIFT : 0;
		tool_at( t, I(1), I(2), f, 0 );
		sys_event.mb = 1;
		// the mouse moves in jumps of up to 5 tiles (a fast drag); as siminteraction, the first move checks the new
		// tile, then the press tile again (the drag starts), then moves
		int x = I(1), y = I(2);
		bool first = true;
		while(  x != I(3)  ||  y != I(4)  ) {
			x += max( -5, min( 5, I(3) - x ) );
			y += max( -5, min( 5, I(4) - y ) );
			tool_at( t, x, y, f, 0 );
			if(  first  ) {
				tool_at( t, I(1), I(2), f, 0 );
				first = false;
			}
			tool_at( t, x, y, f, 1 );
		}
		sys_event.mb = 0;
		tool_at( t, x, y, f, 2 );
		logf("tooldrag %d,%d-%d,%d %s\n", I(1), I(2), I(3), I(4), S(5) ? S(5) : "");
	}
	else if(  c=="manyregions"  ) {   // manyregions N X Y REFUSED: N top regions with a tile each from X,Y eastwards; REFUSED of them may not own land
		int refused = 0;
		for(  int i = 0;  i < I(1);  i++  ) {
			char name[32];
			sprintf( name, "Many%d", i );
			uint16 id = 0;
			region_manager_t::add_region( name, 0, "", id );
			vector_tpl<koord> t;
			t.append( koord( I(2) + i % 100, I(3) + i / 100 ) );
			refused += region_manager_t::paint( t, id, false, false ) != NULL;
		}
		region_manager_t::after_change( W );
		const bool ok = refused == I(4);
		logf("%s manyregions %d: %d refused\n", ok ? "ok  " : "FAIL", I(1), refused);
		if(  !ok  ) failures++;
	}
	else if(  c=="citybadge"  ) {   // citybadge NAME: the town window open, its region badge clicked (pick on the map)
		stadt_t *st = find_town( S(1) );
		if(  st  ) {
			st->open_info_window();
			city_info_t *w = dynamic_cast<city_info_t*>( win_get_magic( (ptrdiff_t)st ) );
			const bool ok = w  &&  tool_edit_region_t::start( tool_edit_region_t::PICK, 0, w );
			logf("%s citybadge %s: %s\n", ok ? "ok  " : "FAIL", S(1), ok ? "picking" : "no window");
			if(  !ok  ) failures++;
		}
	}
	else if(  c=="tileobjs"  ) {   // tileobjs X Y: every ground of the tile with its objects (type, town of a building)
		const planquadrat_t *pl = W->access( koord( I(1), I(2) ) );
		for(  uint8 i = 0;  pl  &&  i < pl->get_boden_count();  i++  ) {
			const grund_t *gr = pl->get_boden_bei( i );
			logf("tileobjs %d,%d ground %u z %d typ %d kartenboden %d objs %u\n", I(1), I(2), i, gr->get_pos().z, gr->get_typ(), gr->ist_karten_boden(), gr->obj_count());
			for(  uint8 j = 0;  j < gr->obj_count();  j++  ) {
				const obj_t *o = gr->obj_bei( j );
				const gebaeude_t *gb = obj_cast<gebaeude_t>( o );
				logf("  obj %u typ %d %s%s\n", j, o->get_typ(), gb ? gb->get_tile()->get_desc()->get_name() : "", gb  &&  gb->get_stadt() ? " (town)" : "");
			}
		}
	}
	else if(  c=="planreset"  ) {   // planreset FILE: an empty plan
		FILE *f = fopen( S(1), "w" ); if(  f  ) fclose( f );
		logf("planreset %s\n", S(1));
	}
	else if(  c=="planline"  ) {   // planline FILE OP TOKENS...: one line of a plan (plan_token)
		std::string line;
		for(  size_t i = 2;  i < a.size();  i++  ) line += std::string( i > 2 ? "\t" : "" ) + plan_token( a[i] );
		FILE *f = fopen( S(1), "a" ); if(  f  ) { fprintf( f, "%s\n", line.c_str() ); fclose( f ); }
		logf("planline %s\n", line.c_str());
	}
	else if(  c=="planbox"  ) {   // planbox FILE TOWN X0 Y0 X1 Y1 TOTOWN REF: a house line for each house of TOWN in the box
		stadt_t *s = find_town( S(2) );
		stadt_t *to = find_town( S(7) );
		const std::string ref = plan_token( S(8) ? S(8) : "core" );
		int n = 0;
		FILE *f = fopen( S(1), "a" );
		for(  int y = I(4);  f  &&  s  &&  to  &&  y <= I(6);  y++  ) for(  int x = I(3);  x <= I(5);  x++  ) {
			gebaeude_t *gb = building_at( x, y );
			if(  !gb  ||  gb->get_stadt() != s  ||  gb->is_townhall()  ||  gb->is_village_hall()  ||  gb->get_first_tile() != gb  ) continue;
			fprintf( f, "house\t%d\t%d\t%d\t%d\t%s\n", x, y, to->get_pos().x, to->get_pos().y, ref.c_str() );
			n++;
		}
		if(  f  ) fclose( f );
		logf("planbox %s %s: %d houses to %s %s\n", S(1), S(2), n, S(7), ref.c_str());
	}
	else if(  c=="borders"  ) {   // borders FILE [dry] [N]: apply a plan (a dry run changes nothing); N: lines that must apply
		const bool dry = S(2)  &&  !strcmp( S(2), "dry" );
		const char *want = dry ? S(3) : S(2);
		std::string report = std::string( S(1) ) + ".report.tsv";
		const uint32 n = village_tools_t::apply_plan( W, S(1), report.c_str(), dry );
		const bool ok = !want  ||  n == (uint32)atoi( want );
		logf("%s borders %s%s: %u lines\n", ok ? "ok  " : "FAIL", S(1), dry ? " dry" : "", n);
		if(  !ok  ) failures++;
	}
	else if(  c=="expect_corelimits"  ) cmd_expect_corelimits( S(1) );
	else if(  c=="buildingdump"  ) {   // buildingdump FILE: every town building tile (x y town village hall first level desc), for tools/borders
		FILE *f = fopen( S(1) ? S(1) : "buildings.tsv", "w" );
		int n = 0;
		if(  f  ) {
			fprintf( f, "x\ty\ttown\ttown_x\ttown_y\tvillage\thall\tfirst_x\tfirst_y\tlevel\tdesc\tvillage_x\tvillage_y\tvillage_name\n" );
			FOR( weighted_vector_tpl<stadt_t*>, const st, W->get_cities() ) {
				FOR( weighted_vector_tpl<gebaeude_t*>, const gb, st->get_city_buildings() ) {
					const koord p = gb->get_pos().get_2d();
					const koord f0 = gb->get_first_tile()->get_pos().get_2d();
					const stadt_t::village_t *v = gb->get_village() ? st->get_village( gb->get_village() ) : NULL;
					fprintf( f, "%d\t%d\t%s\t%d\t%d\t%u\t%d\t%d\t%d\t%d\t%s\t%d\t%d\t%s\n", p.x, p.y, st->get_full_name(), st->get_pos().x, st->get_pos().y,
						gb->get_village(), gb->is_village_hall() ? 1 : 0, f0.x, f0.y, gb->get_tile()->get_desc()->get_level(), gb->get_tile()->get_desc()->get_name(),
						v ? v->hall.x : -1, v ? v->hall.y : -1, st->get_village_name( gb->get_village() ) );
					n++;
				}
			}
			fclose( f );
		}
		logf("buildingdump: %d tiles\n", n);
	}
	else if(  c=="townregions"  ) {   // townregions: every town with its town hall and region path
		FOR( weighted_vector_tpl<stadt_t*>, const st, W->get_cities() ) {
			cbuffer_t buf;
			region_manager_t::append_path( buf, st->get_region(), "/" );
			logf("townregion\t%s\t%d\t%d\t%s\n", st->get_name(), st->get_pos().x, st->get_pos().y, buf.get_str());
		}
	}
	else if(  c=="querytool"  ) {   // querytool: the editor's tool put away
		W->set_tool( tool_t::general_tool[TOOL_QUERY], PL );
		logf("querytool\n");
	}
	else if(  c=="forcetownregion"  ) {   // forcetownregion NAME REGION: the region alone, as a save before 122.22 could have it
		stadt_t *st = find_town( S(1) );
		if(  st  ) {
			st->set_region( region_manager_t::find( S(2) ) );
			st->set_region_source_legacy( region_manager_t::FROM_USER );
			logf("forcetownregion %s %s\n", S(1), S(2));
		}
	}
	else if(  c=="undoregion"  ) {   // undoregion: undoes the last stroke (the brush, a town moved)
		region_manager_t::undo_stroke();
		region_manager_t::after_change( W );
		logf("undoregion\n");
	}
	else if(  c=="townground"  ) {   // townground NAME: the tiles that move with the town, and their regions now
		stadt_t *st = find_town( S(1) );
		if(  st  ) {
			vector_tpl<koord> g;
			region_manager_t::get_town_ground( st, g );
			int other = 0;
			FOR( vector_tpl<koord>, const &k, g ) {
				other += region_manager_t::get_at( k ) != st->get_region();
			}
			logf("townground %s: %u tiles, %d not in %s\n", S(1), g.get_count(), other, region_manager_t::get_name( st->get_region() ));
		}
	}
	else if(  c=="settownregion"  ) {   // settownregion NAME REGION: the town moves there with its ground (the tool)
		stadt_t *st = find_town( S(1) );
		if(  st  ) {
			const uint16 id = region_manager_t::find( S(2) );
			static char param[64];
			sprintf( param, "r%hi,%hi,%u", st->get_pos().x, st->get_pos().y, (unsigned)id );
			tool_t *t = tool_t::simple_tool[TOOL_CHANGE_CITY];
			t->set_default_param( param );
			t->init( W->get_public_player() );
			logf("settownregion %s %s: %s\n", S(1), S(2), region_manager_t::get_name( st->get_region() ));
		}
	}
	else if(  c=="regionshare"  ) {   // regionshare PERCENT: the setting, then every town rebuilds its rings
		W->get_settings().set_region_share( (uint8)I(1) );
		region_manager_t::refresh_cities( W );
		logf("region_share %d\n", I(1));
	}
	else if(  c=="destshares"  ) cmd_destshares( S(1) );
	else if(  c=="destsample"  ) cmd_destsample( S(1), I(2), I(3) );
	else if(  c=="expect_destrule"  ) cmd_expect_destrule( S(1) );
	else if(  c=="expect_destring"  ) cmd_expect_destring( S(1), I(2), S(3), I(4) );
	else if(  c=="expect_regionat"  ) cmd_expect_regionat( I(1), I(2), S(3) );
	else if(  c=="expect_townregion"  ) cmd_expect_townregion( S(1), S(2) );
	else if(  c=="citysnap"  ) cmd_citysnap( S(1), S(2), I(3) );
	else if(  c=="villagesnap"  ) {   // villagesnap FILE VILLAGE...: the village's window over its hall
		std::string n; for(size_t i=2;i<a.size();i++) n += std::string(i>2?" ":"")+a[i];
		stadt_t *town = NULL;
		const stadt_t::village_t *v = village_named( n, &town );
		if(  !v  ) { logf("ERROR no village %s\n", n.c_str()); failures++; }
		else {
			destroy_all_win( true );
			W->get_viewport()->change_world_position( ground( v->hall.x, v->hall.y )->get_pos() );
			village_info_t::open( town, v->id );
			for(  int i = 0;  i < 3;  i++  ) { W->get_view()->display( true ); win_display_flush( 0.0 ); }
			dr_screenshot( S(1), 0, 0, display_get_width(), display_get_height() );
			logf("villagesnap %s -> %s\n", n.c_str(), S(1));
		}
	}
	else if(  c=="mapsnap"  ) cmd_mapsnap( S(1) );
	else if(  c=="framesnap"  ) cmd_framesnap( S(1), S(2) );
	else if(  c=="openline"  ||  c=="openlist"  ) cmd_openline( S(1), c=="openlist" );
	else if(  c=="winclick"  ) cmd_winclick( I(1), I(2) );
	else if(  c=="winkey"  ) cmd_winkey( I(1) );
	else if(  c=="expect_catalog"  ) cmd_expect_catalog( I(1) );
	else if(  c=="catalog"  ) cmd_catalog();
	else if(  c=="expect_buildcard"  ) cmd_expect_buildcard( S(1), S(2), rest_of( a, 3 ) );
	else if(  c=="readcards"  ) {   // readcards FILE: only this card file, not the pakset's
		build_catalog_t::clear_entries();
		const bool ok = build_catalog_t::read_cards( S(1) );
		logf("%s readcards %s\n", ok ? "ok  " : "FAIL", S(1));
		if(  !ok  ) failures++;
	}
	else if(  c=="nocards"  ) build_catalog_t::clear_entries();   // nocards: as with a pakset without card files
	else if(  c=="buildwindow"  ) cmd_buildwindow( S(1), S(2), rest_of( a, 3 ) );
	else if(  c=="expect_found"  ) cmd_expect_found( S(1), I(2) );
	else if(  c=="take"  ) {   // take OBJECT: its tool from the Build window
		uint32 card, version;
		if(  build_catalog_t::find_object( rest_of( a, 1 ).c_str(), card, version )  ) build_window_t::take( card, version, true );
		else { logf("ERROR take: no %s\n", rest_of( a, 1 ).c_str()); failures++; }
	}
	else if(  c=="pick"  ) { const bool ok = build_window_t::pick( ground( I(1), I(2) )->get_pos() ); logf("pick %d,%d: %s\n", I(1), I(2), ok ? "found" : "nothing"); }
	else if(  c=="nextversion"  ) build_window_t::next_version();
	else if(  c=="switch"  ) {   // switch NAME VALUE...: another version of what is in hand
		const std::string v = rest_of( a, 2 );
		logf("switch %s = %s: %s\n", S(1), v.c_str(), build_window_t::set_switch( S(1), v.c_str() ) ? "ok" : "no such version");
	}
	else if(  c=="expect_hand"  ) cmd_expect_hand( rest_of( a, 1 ) );
	else if(  c=="sidebymouse"  ) cmd_sidebymouse( I(1), I(2), S(3) );
	else if(  c=="quickbar"  ) build_quickbar_t::open();
	else if(  c=="key"  ) cmd_key( S(1), a.size()>3, I(2), I(3) );
	else if(  c=="frames"  ) {   // frames N: draws N frames with the open windows and logs the time of one
		const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
		for(  int n=0;  n<I(1);  n++  ) { W->get_view()->display( true ); win_display_flush( 0.0 ); }
		logf("frames %d: %.2f ms each, %d windows\n", I(1), std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - t0 ).count() / max( 1, I(1) ), win_get_open_count());
	}
	else if(  c=="wheel"  ) cmd_wheel( S(1), I(2), S(3)!=NULL );
	else if(  c=="expect_listend"  ) cmd_expect_listend( S(1) );
	else if(  c=="clickcard"  ) cmd_clickcard( rest_of( a, 1 ) );
	else if(  c=="setslot"  ) build_catalog_t::set_slot( I(1) - 1, rest_of( a, 2 ).c_str() );   // setslot 1..8 OBJECT
	else if(  c=="signbends"  ) cmd_signbends();
	else if(  c=="streets"  ) cmd_streets();
	else if(  c=="expect_convoys"  ) {   // expect_convoys OP N: vehicles on the map or in a depot
		const int n = (int)W->convoys().get_count();
		const bool ok = compare( n, S(1), I(2) );
		logf( "%s expect_convoys %s %d: %d\n", ok ? "ok  " : "FAIL", S(1), I(2), n );
		if(  !ok  ) failures++;
	}
	else if(  c=="expect_signface"  ) cmd_expect_signface( I(1), I(2), S(3), S(4) );
	else if(  c=="mksign"  ) {   // mksign NAME X Y DIR: a road sign with that direction, NS for both ends
		grund_t *g = W->lookup_kartenboden( koord( I(2), I(3) ) );
		const roadsign_desc_t *d = roadsign_t::find_desc( S(1) );
		if(  g  &&  d  &&  g->get_weg( road_wt )  ) {
			if(  roadsign_t *old = g->find<roadsign_t>()  ) delete old;
			ribi_t::ribi from = ribi_t::none;
			for(  const char *q=S(4);  q  &&  *q;  q++  ) from |= dir_of( q );
			roadsign_t *r = new roadsign_t( PL, g->get_pos(), from, d );
			g->obj_add( r );
			r->finish_rd();
		}
		else { logf( "ERROR mksign %s at %d,%d\n", S(1), I(2), I(3) ); failures++; }
	}
	else if(  c=="swapsign"  ) cmd_swapsign( koord3d( I(1), I(2), I(3) ), S(4), S(5) );
	else if(  c=="countsigns"  ) cmd_countsigns();
	else if(  c=="winsnap"  ) cmd_winsnap( S(1) );
	else if(  c=="expect_windows"  ) {
		if(  win_get_open_count() != I(1)  ) { logf("ERROR %d windows open, not %d\n", win_get_open_count(), I(1)); failures++; }
		else logf("OK %d windows\n", I(1));
	}
	else if(  c=="expect_lineentries"  ) {   // expect_lineentries NAME N: the line's schedule has N entries
		const int n = lines.find( S(1) )!=lines.end() ? lines[S(1)]->get_schedule()->get_count() : -1;
		if(  n != I(2)  ) { logf("ERROR line %s has %d entries, not %d\n", S(1), n, I(2)); failures++; }
		else logf("OK line %s %d entries\n", S(1), n);
	}
	else if(  c=="minisnap"  ) cmd_minisnap( I(1), I(2), I(3), I(4), S(5) );
	else if(  c=="regionsnap"  ) cmd_regionsnap( I(1), I(2), I(3), S(4), S(5), I(6), I(7), S(8) );
	else if(  c=="regiongaps"  ) cmd_regiongaps( I(1), I(2), I(3), I(4) );   // regiongaps [X0 Y0 X1 Y1]
	else if(  c=="expect_nogaps"  ) cmd_expect_nogaps( I(1), I(2), I(3), I(4), I(5), I(6), I(7), I(8), S(8) != NULL );
	else if(  c=="ltentries"  ) cmd_lt_entries();
	else if(  c=="standwatch"  ) stand_watch = S(1)  &&  !strcmp(S(1), "on");
	else if(  c=="standreport"  ) cmd_stand_report();
	else if(  c=="res"  ) cmd_res( I(1), I(2), I(3), I(4) );
	else if(  c=="save"  ) { W->save( S(1), false, env_t::savegame_version_str, true ); logf("saved %s\n", S(1)); }
	else if(  c=="saveas"  ) { W->save( S(1), false, S(2), true ); logf("saved %s as %s\n", S(1), S(2)); }
	// fork: a deleted town back from an older save (tests/fork_town_restore.cc); the name may have spaces
	else if(  c=="towncapture"  ) { std::string n; for(  size_t i=2;  i<a.size();  i++  ) n += std::string(i>2 ? " " : "") + a[i]; if(  !town_capture( S(1), n.c_str(), logf )  ) failures++; }
	else if(  c=="townrestore"  ) { if(  !town_restore( S(1), S(2)  &&  !strcmp( S(2), "apply" ), logf )  ) failures++; }
	else if(  c=="townverify"  ) { if(  !town_verify( S(1), logf )  ) failures++; }
	else if(  c=="load"  ) { if(  W->load( S(1) )  ) { PL = W->get_active_player(); watch.clear(); logf("loaded %s\n", S(1));  if(  jump_watch  ) jump_poll(); } else { logf("ERROR load %s\n", S(1)); failures++; } }
	else if(  c=="raise"  ) {   // raise x0 y0 x1 y1: raise every grid point in the box once
		for(  int y=I(2);  y<=I(4);  y++  ) for(  int x=I(1);  x<=I(3);  x++  ) {
			grund_t *gr = W->lookup_kartenboden(koord(x, y));
			const char *err = use_tool( TOOL_RAISE_LAND, "", koord3d(x, y, gr ? gr->get_hoehe() : 0) );
			if(  err  &&  *err  ) logf("raise %d,%d: %s\n", x, y, translator::translate(err));
		}
	}
	else if(  c=="heights"  ) {
		for(  int y=I(2);  y<=I(4);  y++  ) { for(  int x=I(1);  x<=I(3);  x++  ) { grund_t *gr = W->lookup_kartenboden(koord(x, y)); logf("%c", gr->get_grund_hang() ? '/' : '0'+gr->get_hoehe()%10); } logf("\n"); }
	}
	else if(  c=="double_picture"  ) cmd_double_picture();
	else if(  c=="freeplay"  ) W->get_settings().set_freeplay( true );   // building costs need no money
	else if(  c=="expect_nozoomgaps"  ) cmd_expect_nozoomgaps( I(1), I(2) );
	else if(  c=="night"  ) { env_t::night_shift = false; env_t::daynight_level = I(1); }   // night 0..8: how dark the pictures are
	else if(  c=="watchpassed"  ) cmd_watchpassed( I(1), I(2) );
	else if(  c=="expect_passed"  ) cmd_expect_passed( I(1), I(2), S(3), S(4), I(5) );
	else if(  c=="seed"  ) setsimrand( I(1), 0xFFFFFFFFu );
	else if(  c=="snap"  ) cmd_snap( I(1), I(2), I(3), S(4) );
	else if(  c=="hoverscan"  ) cmd_hoverscan( I(1), I(2), I(3) );
	else if(  c=="haltname"  ) {   /* haltname X Y NAME...: rename the stop on that tile */ std::string n; for(size_t i=3;i<a.size();i++) n += std::string(i>3?" ":"")+a[i]; halthandle_t h = haltestelle_t::get_halt( ground(I(1),I(2))->get_pos(), PL ); if(h.is_bound()) h->set_name(n.c_str()); logf("haltname %s\n", n.c_str()); }
	else if(  c=="run_until_aspect"  ) cmd_run_until_aspect( I(1), I(2), I(3), I(4) );
	else if(  c=="pax"  ) cmd_pax( I(1), I(2), I(3), I(4), I(5) );
	else if(  c=="paxr"  ) cmd_paxr( I(1), I(2), I(3), I(4), I(5) );
	else if(  c=="changepoint"  ) { cur_sched->entries.back().change_point = 1; }   /* changepoint: the last stop added is a change point (through trains) */
	else if(  c=="passes"  ) { cur_sched->entries.back().passes = ground( I(1), I(2) )->get_pos(); }   /* passes X Y: after the last stop added the train passes the stop on X,Y */
	else if(  c=="extra"  ) { cur_sched->set_extra( true ); }   /* extra: the line being made is an extra service */
	else if(  c=="expect_route"  ) cmd_expect_route( I(1), I(2), I(3), I(4), S(5) );
	else if(  c=="expect_via"  ) cmd_expect_via( I(1), I(2), I(3), I(4), I(5), I(6), S(7), I(8) );
	else if(  c=="expect_aboard"  ) cmd_expect_aboard( S(1), haltestelle_t::get_halt( ground(I(2),I(3))->get_pos(), PL ), false, S(4), I(5) );
	else if(  c=="expect_through"  ) cmd_expect_aboard( S(1), halthandle_t(), true, S(2), I(3) );
	else if(  c=="expect_waiting"  ) cmd_expect_waiting( I(1), I(2), S(3), I(4) );
	else if(  c=="setextra"  ) cmd_setextra( I(1), a.size()>2 ? I(2)!=0 : true );
	else if(  c=="linerides"  ) cmd_linerides( I(1) );
	else if(  c=="findlines"  ) cmd_findlines( S(1) );
	else if(  c=="extraonly"  ) cmd_extraonly();
	else if(  c=="linesnamed"  ) cmd_linesnamed( S(1) );
	else if(  c=="setchangepoint"  ) cmd_setchangepoint( I(1), S(2) );
	else if(  c=="ridescan"  ) cmd_ridescan( I(1) );
	else if(  c=="expect_entry"  ) cmd_expect_entry( S(1), I(2), I(3), I(4), I(5), I(6) );
	else if(  c=="walklink"  ) cmd_walklink( I(1), I(2), I(3), I(4), S(5) );
	else if(  c=="expect_walkpick"  ) {   // expect_walkpick X Y 0|1: the stop window's "Link to stop" tool works for the stop on that tile
		grund_t *g = ground( I(1), I(2) );
		const bool on = tool_walk_link_t::is_picking_for( g ? g->get_halt() : halthandle_t() );
		if(  on != (I(3) != 0)  ) { logf("FAIL walk pick tool %s\n", on ? "on" : "off"); failures++; }
		else logf("OK walk pick tool %s\n", on ? "on" : "off");
	}
	else if(  c=="walktool"  ) {   // walktool pick X1 Y1 X2 Y2 COST | split X Y X2 Y2: the stop window's tool (TOOL_WALK_LINK) on the stop of X1 Y1, clicking X2 Y2
		grund_t *g1 = ground( I(2), I(3) ), *g2 = ground( I(4), I(5) );
		halthandle_t h = g1 ? g1->get_halt() : halthandle_t();
		char param[32];
		if(  !strcmp( S(1), "pick" )  ) sprintf( param, "p%u,%d", h.get_id(), I(6) ); else sprintf( param, "x%u", h.get_id() );
		const char *err = g2 ? use_tool( TOOL_WALK_LINK, param, g2->get_pos() ) : "no tile";
		if(  err  &&  *err  ) { logf("ERROR walktool: %s\n", translator::translate( err )); failures++; }
		else logf("walktool %s %s\n", S(1), param);
	}
	else if(  c=="paxroute"  ||  c=="expect_paxroute"  ||  c=="paxreroute"  ||  c=="expect_paxreroute"  ) {
		std::string t; for(size_t i=5;i<a.size();i++) t += std::string(i>5?" ":"")+a[i];
		cmd_route( c.compare( 0, 7, "expect_" ) == 0, c.find( "reroute" ) != std::string::npos, I(1), I(2), I(3), I(4), t );
	}
	else if(  c=="paxto"  ) cmd_paxto( I(1), I(2), I(3), I(4), I(5) );
	else if(  c=="expect_paxleft"  ) {   // expect_paxleft OP N: passengers waiting at stops and aboard
		const sint64 n = pax_in_network();
		if(  !compare( n, S(1), I(2) )  ) { logf("FAIL %lld passengers left, not %s %d\n", (long long)n, S(1), I(2)); failures++; }
		else logf("OK %lld passengers left\n", (long long)n);
	}
	else if(  c=="expect_transported"  ) {   // expect_transported LINE OP N: what the line carried this month
		if(  lines.find( S(1) )==lines.end()  ) { logf("ERROR no line %s\n", S(1)); failures++; }
		else {
			const sint64 n = lines[S(1)]->get_finance_history( 0, LINE_TRANSPORTED_GOODS );
			if(  !compare( n, S(2), I(3) )  ) { logf("FAIL line %s carried %lld, not %s %d\n", S(1), (long long)n, S(2), I(3)); failures++; }
			else logf("OK line %s carried %lld\n", S(1), (long long)n);
		}
	}
	else if(  c=="waiting"  ) {   // waiting: the passengers at each stop
		FOR(vector_tpl<halthandle_t>, h, haltestelle_t::get_alle_haltestellen()) logf("  waiting %s %u\n", h->get_name(), (unsigned)h->get_ware_summe( goods_manager_t::passengers ));
	}
	else if(  c=="split"  ) {   // split X Y [X Y]...: the stop on the first tile gives that tile (and its touching tiles of its kind) to a new stop, then the other tiles to the same one (the Split off tool)
		grund_t *g0 = ground( I(1), I(2) );
		halthandle_t from = g0 ? g0->get_halt() : halthandle_t();
		halthandle_t into;
		for(  size_t i=1;  i+1<a.size();  i+=2  ) {
			grund_t *gr = ground( atoi( a[i] ), atoi( a[i+1] ) );
			const char *err = NULL;
			into = haltestelle_t::split_off( from, into, gr, err );
			if(  err  ) { logf("ERROR split %s,%s: %s\n", a[i], a[i+1], translator::translate( err )); failures++; break; }
		}
		if(  into.is_bound()  ) logf("split: '%s' (%d tiles) and '%s' (%d tiles)\n", from->get_name(), (int)from->get_tiles().get_count(), into->get_name(), (int)into->get_tiles().get_count());
	}
	else if(  c=="expect_haltname"  ) {   // expect_haltname X Y TEXT...: the name of the stop on that tile
		std::string n; for(size_t i=3;i<a.size();i++) n += std::string(i>3?" ":"")+a[i];
		const halthandle_t h = walk_halt_at( I(1), I(2) );
		const std::string got = h.is_bound() ? h->get_name() : "-";
		if(  got != n  ) { logf("FAIL stop at %d,%d is '%s', not '%s'\n", I(1), I(2), got.c_str(), n.c_str()); failures++; }
		else logf("OK stop at %d,%d '%s'\n", I(1), I(2), got.c_str());
	}
	else if(  c=="routebench"  ) cmd_routebench( I(1), I(2), I(3), a.size()>4 ? S(4) : NULL, a.size()>7 ? I(5) : 0, a.size()>7 ? I(6) : 0, a.size()>7 ? I(7) : 0 );
	else if(  c=="routefile"  ) cmd_routefile( S(1), S(2) );
	else if(  c=="checkresumable"  ) {   // checkresumable N: for N stops with walks, routes to the stops within 60 tiles: the next stop must leave from the boarding stop
		int checked = 0, bad = 0, n = 0;
		FOR(vector_tpl<halthandle_t>, h, haltestelle_t::get_alle_haltestellen()) {
			if(  h->get_walks().empty()  ||  n >= I(1)  ) continue;
			n++;
			const koord ph = h->get_basis_pos();
			FOR(vector_tpl<halthandle_t>, d, haltestelle_t::get_alle_haltestellen()) {
				const koord pd = d->get_basis_pos();
				if(  d == h  ||  abs(pd.x-ph.x)+abs(pd.y-ph.y) > 60  ) continue;
				ware_t w( goods_manager_t::passengers );
				w.menge = 1;
				w.set_zielpos( pd );
				const halthandle_t board = h->search_route_resumable( w );
				if(  !w.get_ziel().is_bound()  ||  !w.get_zwischenziel().is_bound()  ) continue;
				checked++;
				if(  !board->can_leave_for( w )  ) {
					if(  bad < 8  ) logf("  BAD from %s (id %d) to %s: board %s next %s\n", h->get_name(), h.get_id(), d->get_name(), board->get_name(), w.get_zwischenziel()->get_name());
					bad++;
				}
			}
		}
		logf("checkresumable: %d stops, %d routes, %d bad\n", n, checked, bad);
		if(  bad  ) failures++;
	}
	else if(  c=="checkstatic"  ) {   // checkstatic N: as checkresumable with search_route (new passengers), from the stops on each stop's tiles
		int checked = 0, bad = 0, n = 0;
		FOR(vector_tpl<halthandle_t>, h, haltestelle_t::get_alle_haltestellen()) {
			if(  h->get_walks().empty()  ||  n >= I(1)  ) continue;
			n++;
			const koord ph = h->get_basis_pos();
			const planquadrat_t *pl = W->access( ph );
			vector_tpl<halthandle_t> starts;
			for(  uint32 i=0;  i<pl->get_haltlist_count();  i++  ) starts.append( pl->get_haltlist()[i] );
			FOR(vector_tpl<halthandle_t>, d, haltestelle_t::get_alle_haltestellen()) {
				const koord pd = d->get_basis_pos();
				if(  d == h  ||  abs(pd.x-ph.x)+abs(pd.y-ph.y) > 60  ) continue;
				ware_t w( goods_manager_t::passengers );
				w.menge = 1;
				w.set_zielpos( pd );
				ware_t ret( goods_manager_t::passengers );
				halthandle_t board;
				const int r = haltestelle_t::search_route( &starts[0], starts.get_count(), false, w, &ret, &board );
				if(  r != haltestelle_t::ROUTE_OK  ) continue;
				checked++;
				if(  board != ret.get_ziel()  ||  !board->can_leave_for( w )  ) {
					if(  bad < 8  ) logf("  BAD from %s (%d starts) to %s: board %s ret %s next %s\n", h->get_name(), starts.get_count(), d->get_name(), board->get_name(), ret.get_ziel()->get_name(), w.get_zwischenziel()->get_name());
					bad++;
				}
			}
		}
		logf("checkstatic: %d stops, %d routes, %d bad\n", n, checked, bad);
		if(  bad  ) failures++;
	}
	else if(  c=="checkwaiting"  ) {   // checkwaiting: packets waiting at a stop whose next stop is none of its connections (they would wait for ever)
		int stranded = 0, packets = 0;
		FOR(vector_tpl<halthandle_t>, h, haltestelle_t::get_alle_haltestellen()) {
			for(  uint8 catg=0;  catg<goods_manager_t::get_max_catg_index();  catg++  ) {
				const vector_tpl<ware_t> *wa = h->get_waiting( catg );
				if(  !wa  ) continue;
				FOR( vector_tpl<ware_t>, const &w, *wa ) {
					if(  w.menge == 0  ) continue;
					packets++;
					if(  w.get_zwischenziel().is_bound()  &&  !h->can_leave_for( w )  ) {
						if(  stranded < 10  ) {
							logf("  stranded %d %s at %s (id %d) next %s (id %d) ziel %s missed %d boarded %d\n", w.menge, w.get_name(), h->get_name(), h.get_id(), w.get_zwischenziel()->get_name(), w.get_zwischenziel().get_id(), w.get_ziel().is_bound() ? w.get_ziel()->get_name() : "-", w.missed_connection, w.boarded_here);
							FOR( vector_tpl<haltestelle_t::walk_link_t>, const &l, h->get_walks() ) {
								if(  l.halt.is_bound()  ) logf("    walk %d to %s (id %d): leaves for it %d\n", l.cost, l.halt->get_name(), l.halt.get_id(), l.halt->can_leave_for( w ));
							}
							FOR( vector_tpl<halthandle_t>, const m, h->get_walk_group() ) {
								if(  m.is_bound()  ) logf("    group %s (id %d): leaves for it %d\n", m->get_name(), m.get_id(), m->can_leave_for( w ));
							}
						}
						stranded++;
					}
				}
			}
		}
		logf("checkwaiting: %d packets, %d stranded\n", packets, stranded);
		if(  a.size()>1  &&  stranded > I(1)  ) { logf("FAIL more than %d stranded\n", I(1)); failures++; }
	}
	else if(  c=="reconnect"  ) {   // reconnect: every stop's connections, walks and components now
		const uint32 t0 = dr_time();
		haltestelle_t::reconnect_all_now();
		logf("reconnect %u ms\n", (unsigned)(dr_time() - t0));
	}
	else if(  c=="maxhops"  ) { W->get_settings().set_max_hops( I(1) ); logf("max_hops %d\n", I(1)); }
	else if(  c=="walkdist"  ) {   // walkdist N: the setting of the automatic links (tiles)
		W->get_settings().set_walk_link_distance( (sint16)I(1) );
		logf("walk_link_distance %d\n", I(1));
	}
	else if(  c=="loads"  ) cmd_loads( S(1) );
	else if(  c=="lineedit"  ) cmd_lineedit( S(1), S(2), I(3), I(4), I(5), a.size()>6 ? S(6) : NULL );
	else if(  c=="copyline"  ) cmd_copyline( S(1), S(2) );
	else if(  c=="traffic"  ) log_traffic = S(1) && !strcmp(S(1), "on");
	else if(  c=="linebegin"  ) cmd_linebegin( S(1) );
	else if(  c=="linecommit"  ) cmd_linecommit( S(1) );
	else if(  c=="desync"  ) cmd_desync( S(1), I(2) );
	else if(  c=="cnvsched"  ) cmd_cnvsched( S(1), I(2) );
	else if(  c=="entries"  ) cmd_entries();
	else if(  c=="run_until"  ) cmd_run_until( S(1), S(2), I(3), a.size()>4 ? I(4) : -1 );
	else if(  c=="diag"  ) cmd_diag( S(1) );
	else if(  c=="expect_waitstation"  ) {   // expect_waitstation PATTERN NAME: the station a waiting train is named after ("Letting a train from X through")
		convoihandle_t cv = find_cnv( S(1) );
		std::string want;
		for(  size_t i=2;  i<a.size();  i++  ) want += std::string(i>2 ? " " : "") + a[i];
		const halthandle_t h = cv.is_bound() ? rail_vehicle_t::get_waiting_station( cv.get_rep() ) : halthandle_t();
		const char *got = h.is_bound() ? h->get_name() : "?";
		const bool ok = cv.is_bound()  &&  strstr( got, want.c_str() )!=NULL;
		logf( "%s expect_waitstation %s %s: %s\n", ok ? "ok  " : "FAIL", S(1), want.c_str(), got );
		if(  !ok  ) failures++;
	}
	else if(  c=="stationmaps"  ) cmd_stationmaps( S(1), a.size()>2 ? I(2) : 0 );
	else if(  c=="linelayout"  ) cmd_linelayout( S(1), a.size()>2 ? I(2) : 0 );
	else if(  c=="tiles"  ) cmd_tiles( I(1), I(2), I(3), I(4) );
	else if(  c=="stuck"  ) cmd_stuck();
	else if(  c=="delays"  ) { FOR(vector_tpl<convoihandle_t>, const cnv, W->convoys()) { logf("  [%lld] DELAY %s delay=%d state=%d entry=%d\n", (long long)W->get_calendar_minutes(), cnv->get_name(), (int)cnv->get_departure_delay(), (int)cnv->get_state(), cnv->get_schedule() ? (int)cnv->get_schedule()->get_current_stop() : -1); } }
	else if(  c=="mergehalt"  ) cmd_mergehalt( I(1), I(2), I(3), I(4) );
	else if(  c=="halts"  ) cmd_halts();
	else if(  c=="useline"  ) cmd_useline( I(1), S(2) );
	else if(  c=="freshline"  ) {   /* freshline NAME: the line counts as just made, as by the line tool or the depot (simline_t::fresh_slots) */ if(  lines.find(S(1))==lines.end()  ) { logf("ERROR no line %s\n", S(1)); failures++; } else { lines[S(1)]->fresh_slots(); logf("freshline %s\n", S(1)); } }
	else if(  c=="cnvveh"  ) cmd_cnvveh( S(1) );
	else if(  c=="copyveh"  ) cmd_copyveh( I(1) );
	else if(  c=="watchonly"  ) watch_filter = S(1) ? S(1) : "";
	else if(  c=="roadjam"  ) cmd_roadjam( I(1), I(2), I(3), I(4) );
	else if(  c=="rotate"  ) { W->rotate90(); W->update_map(); logf("rotated the map\n"); }   // as the tool does
	else if(  c=="delcnv"  ) { convoihandle_t cv = find_cnv( S(1) ); if(  cv.is_bound()  ) { cv->self_destruct(); logf("  [%lld] DELETE %s\n", (long long)W->get_calendar_minutes(), S(1)); } else { logf("ERROR no convoy %s\n", S(1)); failures++; } }
	// killcnv NAME|id:N: the convoy destroys itself (to take a train out of a locked save)
	else if(  c=="offroute"  ) {   // offroute NAME: its next route starts a tile ahead of it (the crash of 2026-12-04, convoi_t::can_go_alte_richtung)
		convoihandle_t cv = find_cnv( S(1) );
		if(  cv.is_bound()  ) { cv->test_route_off_front(); logf("  [%lld] OFFROUTE %s at %s\n", (long long)W->get_calendar_minutes(), cv->get_name(), cv->front()->get_pos().get_str()); }
		else { logf("ERROR no convoy %s\n", S(1)); failures++; }
	}
	else if(  c=="killcnv"  ) { convoihandle_t cv = find_cnv( S(1) ); if(  cv.is_bound()  ) { logf("  KILL %s\n", cv->get_name()); cv->self_destruct(); W->sync_step( 100, true, false ); W->step(); } }
	else if(  c=="todepot"  ) { convoihandle_t cv = find_cnv( S(1) ); if(  cv.is_bound()  ) { const char *m = cv->send_to_depot( true ); logf("  [%lld] TODEPOT %s: %s\n", (long long)W->get_calendar_minutes(), S(1), m ? translator::translate(m) : "-"); } else { logf("ERROR no convoy %s\n", S(1)); failures++; } }
	else if(  c=="gotoentry"  ) {   // gotoentry NAME IDX: the convoy goes to that entry of its schedule now (as a click on it in its schedule window)
		convoihandle_t cv = find_cnv( S(1) );
		if(  cv.is_bound()  &&  cv->get_schedule()  &&  I(2) < cv->get_schedule()->get_count()  ) {
			schedule_t *s = cv->get_schedule()->copy();
			s->set_current_stop( I(2) );
			s->finish_editing();
			cv->set_schedule( s );
			logf( "  [%lld] GOTOENTRY %s: %d\n", (long long)W->get_calendar_minutes(), cv->get_name(), I(2) );
		}
		else { logf( "ERROR no convoy or entry %s\n", S(1) ); failures++; }
	}
	else if(  c=="intodepot"  ) {   // intodepot NAME [start]: the convoy straight into its home depot from wherever it stands (a train left on a road tile, 8 Dec 2026), started again with start
		convoihandle_t cv = find_cnv( S(1) );
		const grund_t *gr = cv.is_bound() ? W->lookup( cv->get_home_depot() ) : NULL;
		depot_t *dep = gr ? gr->get_depot() : NULL;
		if(  !cv.is_bound()  ) { }
		else if(  dep==NULL  ||  dep->get_waytype()!=cv->front()->get_waytype()  ||  dep->get_owner()!=cv->get_owner()  ) { logf("ERROR %s: no depot of its own at its home depot %s\n", S(1), cv->get_home_depot().get_str()); failures++; }
		else {
			const std::string from = cv->front()->get_pos().get_str();
			cv->betrete_depot( dep );
			const bool started = a.size()>2  &&  !strcmp( S(2), "start" )  &&  dep->start_convoi( cv, true );
			logf("  [%lld] INTODEPOT %s from %s into %s%s, state %d, at %s\n", (long long)W->get_calendar_minutes(), cv->get_name(), from.c_str(), dep->get_pos().get_str(), started ? ", started" : "", (int)cv->get_state(), cv->front()->get_pos().get_str());
		}
	}
	else if(  c=="stoptype"  ) {   // stoptype LINE IDX TYPE: change the stop type of a line entry
		linehandle_t l = lines[S(1)];
		schedule_t *s = l->get_schedule()->copy();
		s->entries[I(2)].stop_type = stop_type_of( S(3) );
		s->finish_editing();
		l->set_schedule( s );
		l->get_owner()->simlinemgmt.update_line( l );
		logf("  [%lld] STOPTYPE %s %d %s\n", (long long)W->get_calendar_minutes(), S(1), I(2), S(3));
	}
	else if(  c=="retarget"  ) {   // retarget LINE IDX X Y: move a line entry to another tile
		linehandle_t l = lines[S(1)];
		schedule_t *s = l->get_schedule()->copy();
		grund_t *g = ground( I(3), I(4) );
		s->entries[I(2)].pos = g->get_pos();
		s->finish_editing();
		l->set_schedule( s );
		l->get_owner()->simlinemgmt.update_line( l );
		logf("  [%lld] RETARGET %s %d -> %d,%d\n", (long long)W->get_calendar_minutes(), S(1), I(2), I(3), I(4));
	}
	else if(  c=="offs"  ) {
		FOR(vector_tpl<convoihandle_t>, const cv, W->convoys()) {
			if(  cv->get_vehicle_count()==0  ||  cv->front()->get_waytype()!=road_wt  ||  !cv->is_parked_in_bay()  ) continue;
			vehicle_t *v = cv->front();
			int x1=0, y1=0, x0=0, y0=0;
			v->get_screen_offset( x1, y1, 256 );
			v->vehicle_base_t::get_screen_offset( x0, y0, 256 );
			logf("  OFFS %s dir=%d steps=%d full=(%d,%d) base=(%d,%d) diff=(%d,%d)\n", cv->get_name(), (int)v->get_direction(), (int)v->get_steps(), x1, y1, x0, y0, x1-x0, y1-y0);
		}
	}
	else if(  c=="roadstat"  ) {
		static std::map<int, koord3d> rs_last;
		int n = 0, unmoved = 0, waiting = 0, loading = 0, parked = 0, queued = 0;
		FOR(vector_tpl<convoihandle_t>, const cv, W->convoys()) {
			if(  cv->get_vehicle_count()==0  ||  cv->front()->get_waytype()!=road_wt  ||  cv->in_depot()  ) continue;
			n++;
			const koord3d p = cv->front()->get_pos();
			if(  rs_last.count(cv.get_id())  &&  rs_last[cv.get_id()]==p  ) unmoved++;
			rs_last[cv.get_id()] = p;
			if(  cv->is_waiting()  ) waiting++;
			if(  cv->get_state()==convoi_t::LOADING  ) loading++;
			if(  cv->is_parked_in_bay()  ) parked++;
			if(  cv->is_queued_for_bay()  ) queued++;
		}
		logf("  [%lld] ROADSTAT road convoys %d unmoved since last %d waiting %d loading %d parked %d queued %d\n", (long long)W->get_calendar_minutes(), n, unmoved, waiting, loading, parked, queued);
	}
	else if(  c=="remove"  ) {   // remove X Y: the remover tool on that tile
		grund_t *g = ground( I(1), I(2) );
		const char *err = g ? use_tool( TOOL_REMOVER, "", g->get_pos() ) : "no ground";
		logf("  [%lld] REMOVE %d,%d: %s\n", (long long)W->get_calendar_minutes(), I(1), I(2), err ? translator::translate(err) : "done");
	}
	else if(  c=="trybuild"  ) {   // trybuild NAME X Y: like station, but an error is expected
		grund_t *g = ground( I(2), I(3) );
		const char *err = g ? use_tool( TOOL_BUILD_STATION, S(1), g->get_pos() ) : "no ground";
		logf("  [%lld] BUILD %s %d,%d: %s\n", (long long)W->get_calendar_minutes(), S(1), I(2), I(3), err && *err ? translator::translate(err) : "done");
	}
	else if(  c=="layovers"  ) {   // layovers X0 Y0 X1 Y1: the bus layover tiles in the box (kind, layout, road, stop)
		for(  int y=I(2);  y<=I(4);  y++  ) for(  int x=I(1);  x<=I(3);  x++  ) {
			const planquadrat_t *pl = W->access( koord(x, y) );
			for(  uint8 bi=0;  pl  &&  bi<pl->get_boden_count();  bi++  ) {
				const grund_t *g = pl->get_boden_bei( bi );
				const uint8 kind = convoi_t::get_layover_kind( g );
				if(  !kind  ) continue;
				const gebaeude_t *gb = g->find<gebaeude_t>();
				const halthandle_t h = g->get_halt();
				const weg_t *w = g->get_weg( road_wt );
				logf("  LAYOVER %d,%d,%d kind %d layout %d ribi %d stop '%s' building %s%s\n", x, y, g->get_pos().z, (int)kind, (int)gb->get_tile()->get_layout(),
					w ? (int)w->get_ribi_unmasked() : -1, h.is_bound() ? h->get_name() : "-", gb->get_tile()->get_desc()->get_name(),
					convoi_t::is_bay_occupied( g->get_pos() ) ? " (a bus parked)" : "");
			}
		}
	}
	else if(  c=="view"  ) {   // view X Y: centre the view on that tile (kept in a save, to look at it in the game window)
		grund_t *g = ground( I(1), I(2) );
		if(  g  ) { W->get_viewport()->change_world_position( g->get_pos() ); logf("view %d,%d\n", I(1), I(2)); }
		else { logf("ERROR view: no ground at %d,%d\n", I(1), I(2)); failures++; }
	}
	else if(  c=="jumpwatch"  ) { jump_watch = S(1) && !strcmp(S(1), "on"); jump_last.clear(); }
	else if(  c=="expect_jumps"  ) cmd_expect_jumps( S(1), S(2), I(3) );
	else if(  c=="baywatch"  ) bay_watch = S(1) && !strcmp(S(1), "on");
	else if(  c=="bays"  ) cmd_bays();
	else if(  c=="echo"  ) { for(  size_t i=1;  i<a.size();  i++  ) logf("%s ", a[i]); logf("\n"); }
	else { logf("ERROR unknown command %s\n", c.c_str()); failures++; }
	#undef I
	#undef S
}

static void run_script(const std::string &path)
{
	if(  script_dirs.size()>16  ) {
		logf("ERROR include nested too deep at %s\n", path.c_str());
		failures++;
		return;
	}
	FILE *f = fopen( path.c_str(), "r" );
	if(  !f  ) {
		logf("ERROR cannot open %s\n", path.c_str());
		failures++;
		return;
	}
	const size_t slash = path.find_last_of( "/\\" );
	script_dirs.push_back( slash==std::string::npos ? std::string() : path.substr( 0, slash+1 ) );
	char line[1024];
	while(  fgets(line, sizeof(line), f)  ) {
		char *hash = strchr(line, '#');
		if(  hash  ) *hash = 0;
		std::vector<char *> a;
		for(  char *t = strtok(line, " \t\r\n");  t;  t = strtok(NULL, " \t\r\n")  ) a.push_back(t);
		if(  !a.empty()  ) {
			run_command( a );
		}
	}
	fclose(f);
	script_dirs.pop_back();
}

int fork_test_run(karte_t *welt, const char *script)
{
	W = welt;
	PL = W->get_active_player();
	std::string logname = std::string(script) + ".log";
	LOG = fopen( logname.c_str(), "w" );
	if(  !LOG  ) {
		dbg->error( "fork_test_run()", "cannot write %s", logname.c_str() );
		return 1;
	}
	run_script( script );
	logf("failures: %d\n", failures);
	logf("RESULT %s\n", failures ? "FAIL" : "PASS");
	fclose(LOG);
	return failures;
}
