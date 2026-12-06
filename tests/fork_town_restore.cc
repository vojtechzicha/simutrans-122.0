/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

/*
 * Fork, test harness: puts a deleted town back from an older save of the same game.
 *
 *   towncapture FILE NAME...   (old save loaded) writes the town, every tile of its buildings (building, tile, age,
 *                              owner, village, the ground under it) and the factories that send it workers to FILE
 *   townrestore FILE [apply]   (new save loaded) checks every tile against the current map and lists what is in the
 *                              way; with apply it builds the town back (only when nothing is in the way)
 *   townverify FILE            compares the town on the loaded map with FILE, tile by tile
 *
 * The town itself goes through stadt_t::rdwr (history, limits, villages, growth, target factories), the buildings are
 * made anew as the loader makes them (add_gebaeude_to_stadt ordered, then stadt_t::finish_rd).
 */

#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

#include "fork_town_restore.h"
#include "../simworld.h"
#include "../simcity.h"
#include "../simfab.h"
#include "../simhalt.h"
#include "../player/simplay.h"
#include "../bauer/hausbauer.h"
#include "../boden/grund.h"
#include "../boden/boden.h"
#include "../boden/fundament.h"
#include "../boden/wasser.h"
#include "../obj/gebaeude.h"
#include "../obj/baum.h"
#include "../obj/groundobj.h"
#include "../obj/leitung2.h"
#include "../obj/pillar.h"
#include "../obj/zeiger.h"
#include "../descriptor/building_desc.h"
#include "../dataobj/loadsave.h"
#include "../dataobj/environment.h"
#include "../dataobj/regions.h"
#include "../dataobj/station_reach.h"
#include "../gui/minimap.h"


static const char *MAGIC = "fork-town-restore-1";

struct restore_tile_t {
	koord3d pos;            // the building's tile
	std::string desc;       // building_desc_t name
	sint16 idx;             // building_tile_desc_t index
	uint32 insta_zeit;
	sint32 owner;           // player number, -1 none
	uint16 village;
	bool origin;            // offset 0,0
	uint8 ground_typ;       // grund_t::typ
	uint8 ground_slope;     // grund_hang
	sint8 grid_hgt;
	std::string text;       // text on the ground ("" none)
};

struct restore_file_t {
	std::string name;
	uint32 ticks;
	uint8 rotation;
	koord size;
	std::vector<restore_tile_t> tiles;
	std::vector<koord3d> factories;
};


static std::string str(koord k) { return k.get_str(); }
static std::string str(koord3d k) { return k.get_str(); }


static stadt_t *find_town(const char *name)
{
	FOR( weighted_vector_tpl<stadt_t*>, const s, world()->get_cities() ) {
		if(  !strcmp( s->get_name(), name )  ||  !strcmp( s->get_full_name(), name )  ) {
			return s;
		}
	}
	return NULL;
}


static void rdwr_string(loadsave_t *file, std::string &s)
{
	plainstring p;
	if(  file->is_saving()  ) {
		p = s.c_str();
	}
	file->rdwr_str( p );
	if(  file->is_loading()  ) {
		s = p.c_str() ? p.c_str() : "";
	}
}


// the header and the tiles; the town itself sits between them (stadt_t::rdwr)
static void rdwr_head(loadsave_t *file, restore_file_t &r)
{
	std::string magic = MAGIC;
	rdwr_string( file, magic );
	rdwr_string( file, r.name );
	file->rdwr_long( r.ticks );
	file->rdwr_byte( r.rotation );
	r.size.rdwr( file );
}


static void rdwr_tiles(loadsave_t *file, restore_file_t &r)
{
	uint32 n = r.tiles.size();
	file->rdwr_long( n );
	r.tiles.resize( n );
	for(  uint32 i = 0;  i < n;  i++  ) {
		restore_tile_t &t = r.tiles[i];
		t.pos.rdwr( file );
		rdwr_string( file, t.desc );
		file->rdwr_short( t.idx );
		file->rdwr_long( t.insta_zeit );
		file->rdwr_long( t.owner );
		file->rdwr_short( t.village );
		file->rdwr_bool( t.origin );
		file->rdwr_byte( t.ground_typ );
		file->rdwr_byte( t.ground_slope );
		file->rdwr_byte( t.grid_hgt );
		rdwr_string( file, t.text );
	}
	n = r.factories.size();
	file->rdwr_long( n );
	r.factories.resize( n );
	for(  uint32 i = 0;  i < n;  i++  ) {
		r.factories[i].rdwr( file );
	}
}


bool town_capture(const char *file_name, const char *town_name, void (*log)(const char *, ...))
{
	karte_t *welt = world();
	stadt_t *s = find_town( town_name );
	if(  !s  ) {
		log( "towncapture: no town %s\n", town_name );
		return false;
	}
	restore_file_t r;
	r.name = s->get_full_name();
	r.ticks = welt->get_ticks();
	r.rotation = welt->get_settings().get_rotation();
	r.size = welt->get_size();

	// every tile of every building of the town (the town keeps no list one can read, so the whole map is searched)
	uint32 villages = 0, halls = 0, townhalls = 0, hq = 0, attractions = 0;
	for(  sint16 y = 0;  y < r.size.y;  y++  ) {
		for(  sint16 x = 0;  x < r.size.x;  x++  ) {
			const planquadrat_t *plan = welt->access( koord(x, y) );
			for(  uint8 g = 0;  g < plan->get_boden_count();  g++  ) {
				grund_t *gr = plan->get_boden_bei( g );
				gebaeude_t *gb = gr->find<gebaeude_t>();
				if(  !gb  ||  gb->get_stadt() != s  ||  gb->get_fabrik()  ) {
					continue;
				}
				restore_tile_t t;
				t.pos = gb->get_pos();
				t.desc = gb->get_tile()->get_desc()->get_name();
				t.idx = gb->get_tile()->get_index();
				t.insta_zeit = gb->get_insta_zeit();
				t.owner = gb->get_owner() ? welt->sp2num( gb->get_owner() ) : -1;
				t.village = gb->get_village();
				t.origin = gb->get_tile()->get_offset() == koord(0, 0);
				t.ground_typ = gr->get_typ();
				t.ground_slope = gr->get_grund_hang();
				t.grid_hgt = welt->lookup_hgt( koord(x, y) );
				t.text = gr->get_text() ? gr->get_text() : "";
				if(  g != 0  ) {
					log( "towncapture: building %s at %s is not on the map ground\n", t.desc.c_str(), t.pos.get_str() );
				}
				if(  t.origin  ) {
					const building_desc_t *d = gb->get_tile()->get_desc();
					townhalls += d->is_townhall();
					halls += d->is_village_hall();
					hq += d->is_headquarters();
					attractions += d->is_attraction();
				}
				// other things on the tile (they stay where they are, only reported)
				for(  uint8 i = 0;  i < gr->obj_count();  i++  ) {
					obj_t *o = gr->obj_bei( i );
					if(  o != gb  ) {
						log( "towncapture: also on %s: %s\n", t.pos.get_str(), o->get_name() );
					}
				}
				r.tiles.push_back( t );
			}
		}
	}
	villages = s->get_villages().get_count();

	FOR( slist_tpl<fabrik_t*>, const f, welt->get_fab_list() ) {
		if(  f->get_target_cities().is_contained( s )  ) {
			r.factories.push_back( f->get_pos() );
		}
	}

	loadsave_t file;
	if(  !file.wr_open( file_name, loadsave_t::binary, 0, env_t::objfilename.c_str(), env_t::savegame_version_str )  ) {
		log( "towncapture: cannot write %s\n", file_name );
		return false;
	}
	rdwr_head( &file, r );
	s->rdwr( &file );
	rdwr_tiles( &file, r );
	file.close();

	log( "towncapture %s: pos %s, %d citizens, %u buildings in its list, %u tiles written (%u town hall, %u village halls, %u villages, %u headquarters, %u attractions), %u factories send it workers, ticks %u, rotation %u -> %s\n",
		r.name.c_str(), s->get_pos().get_str(), s->get_einwohner(), s->get_buildings(), (unsigned)r.tiles.size(), townhalls, halls, villages, hq, attractions,
		(unsigned)r.factories.size(), r.ticks, r.rotation, file_name );
	return true;
}


static bool read_file(const char *file_name, restore_file_t &r, stadt_t **town, void (*log)(const char *, ...))
{
	loadsave_t file;
	if(  !file.rd_open( file_name )  ) {
		log( "town file: cannot read %s\n", file_name );
		return false;
	}
	rdwr_head( &file, r );
	*town = new stadt_t( &file );
	rdwr_tiles( &file, r );
	file.close();
	return true;
}


// what is in the way of building tile t now; NULL when the tile is free
static const char *in_the_way(const restore_tile_t &t, std::string &what)
{
	karte_t *welt = world();
	grund_t *gr = welt->lookup_kartenboden( t.pos.get_2d() );
	if(  !gr  ) {
		return "no ground";
	}
	if(  gebaeude_t *gb = gr->find<gebaeude_t>()  ) {
		what = gb->get_tile()->get_desc()->get_name();
		if(  gb->get_stadt()  ) {
			what += std::string(" of ") + gb->get_stadt()->get_name();
		}
		return "building";
	}
	if(  gr->get_typ() != grund_t::boden  &&  gr->get_typ() != grund_t::wasser  ) {
		return "bridge, tunnel or foundation";
	}
	if(  gr->hat_wege()  ) {
		return "way";
	}
	if(  gr->is_halt()  ||  gr->get_depot()  ) {
		return "stop or depot";
	}
	// a village hall leaves its name on the ground when it goes: that one is no obstacle
	if(  gr->get_text()  &&  t.text != gr->get_text()  ) {
		what = gr->get_text();
		return "marker or text";
	}
	for(  uint8 i = 0;  i < gr->obj_count();  i++  ) {
		obj_t *o = gr->obj_bei( i );
		switch(  o->get_typ()  ) {
			case obj_t::baum:
			case obj_t::groundobj:
			case obj_t::zeiger:
			case obj_t::leitung:
			case obj_t::pillar:
			case obj_t::wolke:
				break;   // trees and bushes go as when a house is built, power lines stay
			default:
				what = o->get_name();
				return "object";
		}
	}
	// a ground above or below at the height the house had
	if(  grund_t *other = welt->lookup( t.pos )  ) {
		if(  other != gr  ) {
			return "other ground at that height";
		}
	}
	return NULL;
}


bool town_restore(const char *file_name, bool apply, void (*log)(const char *, ...))
{
	karte_t *welt = world();
	restore_file_t r;
	stadt_t *s = NULL;
	if(  !read_file( file_name, r, &s, log )  ) {
		return false;
	}
	bool ok = true;
	if(  find_town( r.name.c_str() )  ) {
		log( "townrestore: there is a town %s already\n", r.name.c_str() );
		ok = false;
	}
	if(  r.rotation != welt->get_settings().get_rotation()  ||  r.size != welt->get_size()  ) {
		log( "townrestore: the map is turned or sized otherwise (rotation %u, size %s; file %u, %s)\n",
			welt->get_settings().get_rotation(), str(welt->get_size()).c_str(), r.rotation, str(r.size).c_str() );
		ok = false;
	}

	// what stands there now
	uint32 blocked = 0, missing_desc = 0, height_changed = 0, slope_changed = 0, water = 0, trees = 0;
	for(  size_t i = 0;  i < r.tiles.size();  i++  ) {
		const restore_tile_t &t = r.tiles[i];
		if(  !hausbauer_t::find_tile( t.desc.c_str(), t.idx )  ) {
			log( "townrestore: building %s tile %d not in the pakset\n", t.desc.c_str(), t.idx );
			missing_desc++;
		}
		std::string what;
		if(  const char *why = in_the_way( t, what )  ) {
			log( "townrestore: %s (%s) at %s: %s %s\n", t.desc.c_str(), t.origin ? "origin" : "part", t.pos.get_str(), why, what.c_str() );
			blocked++;
			continue;
		}
		grund_t *gr = welt->lookup_kartenboden( t.pos.get_2d() );
		height_changed += gr->get_hoehe() != t.pos.z;
		slope_changed += gr->get_grund_hang() != t.ground_slope;
		water += gr->is_water();
		trees += gr->find<baum_t>() != NULL  ||  gr->find<groundobj_t>() != NULL;
	}
	log( "townrestore %s: %u tiles, %u in the way, %u buildings not in the pakset; ground now: %u at another height, %u another slope, %u water, %u with trees or bushes; %u factories\n",
		r.name.c_str(), (unsigned)r.tiles.size(), blocked, missing_desc, height_changed, slope_changed, water, trees, (unsigned)r.factories.size() );
	if(  blocked  ||  missing_desc  ) {
		ok = false;
	}
	if(  !apply  ||  !ok  ) {
		log( "townrestore: %s\n", ok ? "dry run, nothing changed" : "nothing changed" );
		// the town read from the file is not in the world: take it apart without touching the map
		// (its destructor would remove buildings and the label at its position; it has none and the label goes back)
		{
			grund_t *gr = welt->lookup_kartenboden( s->get_pos() );
			std::string keep = gr  &&  gr->get_text() ? gr->get_text() : "";
			delete s;
			if(  gr  &&  !keep.empty()  ) {
				gr->set_text( keep.c_str() );
			}
		}
		return false;
	}

	// the town first, as the loader has it before the tiles
	welt->add_city( s );
	player_t *public_player = welt->get_public_player();

	// the ground and the buildings
	std::vector<gebaeude_t*> built;
	for(  size_t i = 0;  i < r.tiles.size();  i++  ) {
		const restore_tile_t &t = r.tiles[i];
		const koord k = t.pos.get_2d();
		grund_t *gr = welt->lookup_kartenboden( k );
		const bool was_water = gr->is_water();

		// trees and bushes go, power lines and pillars stay (as hausbauer_t::build)
		vector_tpl<obj_t *> kept;
		for(  uint8 j = 0;  j < gr->obj_count();  j++  ) {
			obj_t *o = gr->obj_bei( j );
			if(  o->get_typ() == obj_t::leitung  ||  o->get_typ() == obj_t::pillar  ) {
				kept.append( o );
			}
		}
		FOR( vector_tpl<obj_t*>, o, kept ) {
			gr->obj_remove( o );
		}
		gr->obj_loesche_alle( public_player );
		// the text is kept by position: off before the ground changes, the old one back on the building
		gr->set_text( NULL );

		grund_t *ng;
		if(  t.ground_typ == grund_t::fundament  ) {
			ng = new fundament_t( t.pos, t.ground_slope );
		}
		else if(  t.ground_typ == grund_t::wasser  ) {
			ng = new wasser_t( t.pos );
		}
		else {
			ng = new boden_t( t.pos, t.ground_slope );
		}
		welt->access( k )->boden_ersetzen( gr, ng );
		gr = ng;
		welt->set_grid_hgt( k, t.grid_hgt );
		FOR( vector_tpl<obj_t*>, o, kept ) {
			gr->obj_add( o );
		}

		const building_tile_desc_t *tile = hausbauer_t::find_tile( t.desc.c_str(), t.idx );
		player_t *owner = t.owner >= 0 ? welt->get_player( t.owner ) : NULL;
		gebaeude_t *gb = new gebaeude_t( t.pos, owner, tile );
		gb->set_tile( tile, false );   // no construction pit
		gb->set_insta_zeit( t.insta_zeit );
		gr->obj_add( gb );
		gb->set_pos( gr->get_pos() );
		gb->set_village( t.village );
		if(  tile->get_desc()->is_attraction()  &&  t.origin  ) {
			welt->add_attraction( gb );
		}
		if(  tile->get_desc()->get_type() == building_desc_t::monument  ) {
			hausbauer_t::monument_erected( tile->get_desc() );
		}
		if(  !t.text.empty()  ) {
			gr->set_text( t.text.c_str() );
		}
		if(  was_water  ) {
			welt->calc_climate( k, true );
		}
		built.push_back( gb );
	}
	// images of the tiles and their neighbours (heights and foundation walls)
	for(  size_t i = 0;  i < r.tiles.size();  i++  ) {
		const koord k = r.tiles[i].pos.get_2d();
		for(  sint16 dy = -1;  dy <= 1;  dy++  ) {
			for(  sint16 dx = -1;  dx <= 1;  dx++  ) {
				if(  grund_t *gr = welt->lookup_kartenboden( k + koord(dx, dy) )  ) {
					gr->calc_image();
					if(  wasser_t *sea = dynamic_cast<wasser_t*>(gr)  ) {
						sea->recalc_water_neighbours();
					}
				}
			}
		}
		minimap_t::get_instance()->calc_map_pixel( k );
	}

	// into the town, by the first tile of each building, as the loader does it (keeps villages and limits)
	for(  size_t i = 0;  i < built.size();  i++  ) {
		if(  r.tiles[i].origin  ) {
			s->add_gebaeude_to_stadt( built[i], true );
		}
	}
	s->finish_rd();
	s->recalc_target_cities();
	s->recalc_target_attractions();

	// its label (the destructor took it) and the village labels
	if(  grund_t *gr = welt->lookup_kartenboden( s->get_pos() )  ) {
		gr->set_text( s->get_name() );
	}
	stadt_t::refresh_village_texts();

	// the factories that sent it workers
	uint32 fab_found = 0;
	for(  size_t i = 0;  i < r.factories.size();  i++  ) {
		if(  fabrik_t *f = fabrik_t::get_fab( r.factories[i].get_2d() )  ) {
			f->add_target_city( s );
			fab_found++;
		}
		else {
			log( "townrestore: factory at %s is gone\n", r.factories[i].get_str() );
		}
	}

	// regions: the town in the region of its town hall's tile, every town's passenger targets anew
	region_manager_t::assign_cities( welt );
	region_manager_t::refresh_cities( welt );

	log( "townrestore %s: built %u tiles, the town has %u buildings, %d citizens, %u villages, region %u, %u of %u factories linked\n",
		s->get_name(), (unsigned)built.size(), s->get_buildings(), s->get_einwohner(), s->get_villages().get_count(), s->get_region(),
		fab_found, (unsigned)r.factories.size() );
	return true;
}


bool town_verify(const char *file_name, void (*log)(const char *, ...))
{
	karte_t *welt = world();
	restore_file_t r;
	stadt_t *ref = NULL;
	if(  !read_file( file_name, r, &ref, log )  ) {
		return false;
	}
	stadt_t *s = find_town( r.name.c_str() );
	uint32 bad = 0;
	if(  !s  ) {
		log( "townverify: no town %s\n", r.name.c_str() );
		bad++;
	}
	for(  size_t i = 0;  s  &&  i < r.tiles.size();  i++  ) {
		const restore_tile_t &t = r.tiles[i];
		grund_t *gr = welt->lookup( t.pos );
		gebaeude_t *gb = gr ? gr->find<gebaeude_t>() : NULL;
		const char *why = NULL;
		if(  !gb  ) why = "no building";
		else if(  gr != welt->lookup_kartenboden( t.pos.get_2d() )  ) why = "not on the map ground";
		else if(  t.desc != gb->get_tile()->get_desc()->get_name()  ||  t.idx != gb->get_tile()->get_index()  ) why = "another building";
		else if(  gb->get_stadt() != s  ) why = "another town";
		else if(  gb->get_village() != t.village  ) why = "another village";
		else if(  gb->get_insta_zeit() != t.insta_zeit  ) why = "another age";
		else if(  (gb->get_owner() ? welt->sp2num( gb->get_owner() ) : -1) != t.owner  ) why = "another owner";
		else if(  gr->get_typ() != t.ground_typ  ||  gr->get_grund_hang() != t.ground_slope  ) why = "other ground";
		else if(  welt->lookup_hgt( t.pos.get_2d() ) != t.grid_hgt  ) why = "another grid height";
		else if(  t.text != (gr->get_text() ? gr->get_text() : "")  ) why = "another text";
		if(  why  ) {
			log( "townverify: %s at %s: %s\n", t.desc.c_str(), t.pos.get_str(), why );
			bad++;
		}
	}
	if(  s  ) {
		// the town as saved: name, position, limits, citizens, villages
		if(  s->get_pos() != ref->get_pos()  ) { log( "townverify: town at %s, file %s\n", str(s->get_pos()).c_str(), str(ref->get_pos()).c_str() ); bad++; }
		if(  s->get_villages().get_count() != ref->get_villages().get_count()  ) { log( "townverify: %u villages, file %u\n", s->get_villages().get_count(), ref->get_villages().get_count() ); bad++; }
		for(  uint32 v = 0;  v < s->get_villages().get_count()  &&  v < ref->get_villages().get_count();  v++  ) {
			const stadt_t::village_t &a = s->get_villages()[v], &b = ref->get_villages()[v];
			if(  a.id != b.id  ||  a.hall != b.hall  ||  strcmp( a.name.c_str() ? a.name.c_str() : "", b.name.c_str() ? b.name.c_str() : "" )  ) {
				log( "townverify: village %u differs\n", v );
				bad++;
			}
		}
		if(  s->get_buildings() != r.tiles.size()  ) { log( "townverify: town lists %u tiles, file %u\n", s->get_buildings(), (unsigned)r.tiles.size() ); bad++; }
		uint32 fabs = 0;
		FOR( slist_tpl<fabrik_t*>, const f, welt->get_fab_list() ) {
			fabs += f->get_target_cities().is_contained( s );
		}
		log( "townverify %s: %u tiles checked, %u differences; town at %s, %d citizens (file %d), %u buildings, %u villages, limits %s-%s (file %s-%s), region %u, %u factories send it workers (file %u)\n",
			r.name.c_str(), (unsigned)r.tiles.size(), bad, str(s->get_pos()).c_str(), s->get_einwohner(), ref->get_einwohner(), s->get_buildings(),
			s->get_villages().get_count(), str(s->get_linksoben()).c_str(), str(s->get_rechtsunten()).c_str(), str(ref->get_linksoben()).c_str(),
			str(ref->get_rechtsunten()).c_str(), s->get_region(), fabs, (unsigned)r.factories.size() );
	}
	// ref is not in the world; it has no buildings, so its destructor only clears the label at its position
	{
		grund_t *gr = welt->lookup_kartenboden( ref->get_pos() );
		std::string keep = gr  &&  gr->get_text() ? gr->get_text() : "";
		delete ref;
		if(  gr  &&  !keep.empty()  ) {
			gr->set_text( keep.c_str() );
		}
	}
	return bad == 0;
}
