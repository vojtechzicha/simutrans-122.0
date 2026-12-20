/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "villages.h"

#include <stdio.h>
#include <string.h>

#include "../simworld.h"
#include "../simcity.h"
#include "../simdebug.h"
#include "../boden/grund.h"
#include "../boden/wege/weg.h"
#include "../bauer/hausbauer.h"
#include "../bauer/wegbauer.h"
#include "../descriptor/building_desc.h"
#include "../obj/gebaeude.h"
#include "../obj/label.h"
#include "../player/simplay.h"
#include "../tpl/vector_tpl.h"
#include "../tpl/inthashtable_tpl.h"
#include "../utils/plainstring.h"
#include "../utils/cbuffer_t.h"
#include "regions.h"


stadt_t *village_tools_t::town_for( karte_t *welt, koord k )
{
	// rings around k: the first town building found decides (ties: the first found)
	for(  sint16 r = 0;  r <= 64;  r++  ) {
		for(  sint16 dy = -r;  dy <= r;  dy++  ) {
			for(  sint16 dx = -r;  dx <= r;  dx++  ) {
				if(  max( abs( dx ), abs( dy ) ) != r  ) {
					continue;
				}
				const grund_t *gr = welt->lookup_kartenboden( k + koord( dx, dy ) );
				const gebaeude_t *gb = gr ? gr->find<gebaeude_t>() : NULL;
				if(  gb  &&  gb->get_stadt()  &&  !gb->is_village_hall()  ) {
					return gb->get_stadt();
				}
			}
		}
	}
	return welt->find_nearest_city( k );
}


uint8 village_tools_t::layout_facing_road( karte_t *welt, koord k )
{
	static const koord side[4] = { koord( 0, 1 ), koord( 1, 0 ), koord( 0, -1 ), koord( -1, 0 ) };
	for(  uint8 i = 0;  i < 4;  i++  ) {
		const grund_t *gr = welt->lookup_kartenboden( k + side[i] );
		if(  gr  &&  gr->get_weg( road_wt )  ) {
			return i;
		}
	}
	return 0;
}


const char *village_tools_t::hall_tile_error( karte_t *welt, koord k )
{
	const grund_t *gr = welt->lookup_kartenboden( k );
	if(  !gr  ||  gr->is_water()  ) {
		return "No suitable ground!";
	}
	if(  gr->get_grund_hang() != slope_t::flat  ) {
		return "A village hall needs a flat tile.";
	}
	if(  gr->get_typ() != grund_t::boden  ||  !gr->ist_natur()  ) {
		return "A village hall needs a free tile: no building, road, track or stop.";
	}
	// trees, bushes and smoke go when the hall is built (hausbauer_t::build), a power line stays
	for(  uint8 i = 0;  i < gr->obj_count();  i++  ) {
		switch(  gr->obj_bei( i )->get_typ()  ) {
			case obj_t::baum:
			case obj_t::groundobj:
			case obj_t::wolke:
			case obj_t::leitung:
			case obj_t::zeiger:
				break;
			default:
				return "A village hall needs a free tile: no building, road, track or stop.";
		}
	}
	return NULL;
}


namespace {
	gebaeude_t *hall_at( karte_t *welt, koord k );
}

const char *village_tools_t::move_hall( karte_t *welt, koord from, koord to )
{
	gebaeude_t *hall = hall_at( welt, from );
	if(  !hall  ) {
		return "No village hall there.";
	}
	if(  const char *err = hall_tile_error( welt, to )  ) {
		return err;
	}
	if(  !hall->get_stadt()->move_village_hall( hall->get_village(), to, layout_facing_road( welt, to ) )  ) {
		return "No suitable ground!";
	}
	return NULL;
}


bool village_tools_t::is_placeholder( karte_t *welt, const grund_t *gr, const char **why )
{
	const label_t *lb = gr ? gr->find<label_t>() : NULL;
	const weg_t *road = gr ? gr->get_weg( road_wt ) : NULL;
	const char *text = gr ? gr->get_text() : NULL;
	*why = NULL;
	if(  !lb  ||  lb->get_owner() != welt->get_public_player()  ||  !road  ||  road->get_ribi_unmasked() != 0  ||  !text  ||  !*text  ) {
		return false;   // not a placeholder at all: no report line
	}
	if(  strchr( text, ':' )  ||  strchr( text, ',' )  ) {
		*why = "not a plain name";
	}
	else if(  gr->ist_bruecke()  ||  gr->ist_tunnel()  ||  !gr->ist_karten_boden()  ) {
		*why = "bridge or tunnel";
	}
	else if(  gr->obj_count() > 2  ||  gr->get_weg_nr( 1 )  ) {
		*why = "more than the road and the marker on the tile";
	}
	else if(  gr->is_halt()  ) {
		*why = "part of a stop";
	}
	return true;
}


uint32 village_tools_t::convert( karte_t *welt, const char *report_path, bool dry_run )
{
	FILE *report = report_path ? fopen( report_path, "w" ) : NULL;
	if(  report  ) {
		fprintf( report, "x\ty\tname\ttown\tresult\n" );
	}
	if(  hausbauer_t::get_village_halls().empty()  ) {
		dbg->error( "village_tools_t::convert()", "the pakset has no village hall (type=villagehall)" );
		if(  report  ) {
			fclose( report );
		}
		return 0;
	}
	// first decide every placeholder's town, before any hall changes which buildings are near
	struct todo_t { koord k; stadt_t *town; plainstring name; };
	vector_tpl<todo_t> todo;
	uint32 kept = 0;
	vector_tpl<koord> labels;
	FOR( slist_tpl<koord>, const &k, welt->get_label_list() ) {
		labels.append( k );
	}
	FOR( vector_tpl<koord>, const &k, labels ) {
		const grund_t *gr = welt->lookup_kartenboden( k );
		const char *why = NULL;
		if(  !is_placeholder( welt, gr, &why )  ) {
			continue;
		}
		stadt_t *town = town_for( welt, k );
		if(  why  ||  !town  ) {
			kept++;
			if(  report  ) {
				fprintf( report, "%d\t%d\t%s\t%s\tkept: %s\n", k.x, k.y, gr->get_text(), town ? town->get_name() : "-", why ? why : "no town" );
			}
			continue;
		}
		todo_t t;
		t.k = k;
		t.town = town;
		t.name = gr->get_text();
		todo.append( t );
	}
	uint32 done = 0;
	vector_tpl<stadt_t*> towns;
	struct new_village_t { stadt_t *town; uint16 id; };
	vector_tpl<new_village_t> new_ids;   // the new villages, so that buildings moved by hand before stay where they are
	vector_tpl<koord> new_halls;
	FOR( vector_tpl<todo_t>, const &t, todo ) {
		const char *result = dry_run ? "would be a village" : "village";
		if(  !dry_run  ) {
			grund_t *gr = welt->lookup_kartenboden( t.k );
			if(  label_t *lb = gr->find<label_t>()  ) {
				delete lb;
			}
			gr->weg_entfernen( road_wt, true );
			gr = welt->lookup_kartenboden( t.k );
			const building_desc_t *desc = hausbauer_t::get_village_hall( welt->get_timeline_year_month(), welt->get_climate( t.k ), (uint32)t.k.x * 7919u + (uint32)t.k.y * 104729u );
			gebaeude_t *hall = t.town->add_village( t.k, t.name.c_str(), desc, layout_facing_road( welt, t.k ) );
			if(  !hall  ) {
				result = "failed: the hall could not be built";
			}
			else {
				towns.append_unique( t.town );
				new_village_t nv = { t.town, hall->get_village() };
				new_ids.append( nv );
				new_halls.append( t.k );
			}
		}
		done++;
		if(  report  ) {
			fprintf( report, "%d\t%d\t%s\t%s\t%s\n", t.k.x, t.k.y, t.name.c_str(), t.town->get_name(), result );
		}
	}
	FOR( vector_tpl<stadt_t*>, const s, towns ) {
		// ids are per town: only this town's new villages
		vector_tpl<uint16> mine;
		FOR( vector_tpl<new_village_t>, const &nv, new_ids ) {
			if(  nv.town == s  ) {
				mine.append( nv.id );
			}
		}
		s->assign_villages_by_distance( &mine );
	}
	// the new halls whose name the map has more than once get the code of their okres in it (savegames before
	// 122.23 showed it without writing it); it refreshes the texts
	stadt_t::write_village_codes( &new_halls );
	if(  !towns.empty()  ) {
		// the halls' inhabitants count in the rings of every town
		region_manager_t::refresh_cities( welt );
	}
	if(  report  ) {
		fclose( report );
	}
	dbg->message( "village_tools_t::convert()", "%u placeholders %s, %u kept", done, dry_run ? "would be villages" : "became villages", kept );
	return done;
}


uint32 village_tools_t::revert( karte_t *welt )
{
	const way_desc_t *road = welt->get_city_road();
	if(  !road  ) {
		road = way_builder_t::weg_search( road_wt, 50, 0, type_flat );
	}
	uint32 n = 0;
	FOR( weighted_vector_tpl<stadt_t*>, const s, welt->get_cities() ) {
		// copied: removing a hall removes its village from the list
		vector_tpl<stadt_t::village_t> villages;
		FOR( vector_tpl<stadt_t::village_t>, const &v, s->get_villages() ) {
			villages.append( v );
		}
		FOR( vector_tpl<stadt_t::village_t>, const &v, villages ) {
			grund_t *gr = welt->lookup_kartenboden( v.hall );
			gebaeude_t *gb = gr ? gr->find<gebaeude_t>() : NULL;
			if(  gb  &&  gb->is_village_hall()  ) {
				hausbauer_t::remove( welt->get_public_player(), gb );
			}
			gr = welt->lookup_kartenboden( v.hall );
			if(  gr  &&  road  &&  !gr->hat_wege()  ) {
				weg_t *w = weg_t::alloc( road_wt );
				w->set_desc( road );
				gr->neuen_weg_bauen( w, ribi_t::none, welt->get_public_player() );
				gr->obj_add( new label_t( gr->get_pos(), welt->get_public_player(), v.name.c_str() ) );
				n++;
			}
		}
	}
	return n;
}


// --- real borders: applying a plan (tools/borders) ------------------------------------------------------------------

namespace {

/// every tile of the building gb belongs to (as stadt_t::add_gebaeude_to_stadt finds them)
void building_tiles( karte_t *welt, const gebaeude_t *gb, vector_tpl<gebaeude_t *> &tiles )
{
	const building_tile_desc_t *tile = gb->get_tile();
	const koord size = tile->get_desc()->get_size( tile->get_layout() );
	const koord origin = gb->get_pos().get_2d() - tile->get_offset();
	koord k;
	for(  k.y = 0;  k.y < size.y;  k.y++  ) {
		for(  k.x = 0;  k.x < size.x;  k.x++  ) {
			if(  const grund_t *gr = welt->lookup_kartenboden( origin + k )  ) {
				gebaeude_t *t = gr->find<gebaeude_t>();
				if(  t  &&  gb->is_same_building( t )  ) {
					tiles.append( t );
				}
			}
		}
	}
}

/// the village hall standing at k, or NULL
gebaeude_t *hall_at( karte_t *welt, koord k )
{
	const grund_t *gr = welt->lookup_kartenboden( k );
	gebaeude_t *gb = gr ? gr->find<gebaeude_t>() : NULL;
	return gb  &&  gb->is_village_hall()  &&  gb->get_stadt() ? gb : NULL;
}

/// can a village hall go on this tile? (as tool_build_village_hall_t: flat, free but for trees, bushes, smoke, power)
bool hall_fits( karte_t *welt, koord k )
{
	return village_tools_t::hall_tile_error( welt, k ) == NULL;
}

bool road_beside( karte_t *welt, koord k )
{
	static const koord side[4] = { koord( 0, 1 ), koord( 1, 0 ), koord( 0, -1 ), koord( -1, 0 ) };
	for(  uint8 i = 0;  i < 4;  i++  ) {
		const grund_t *gr = welt->lookup_kartenboden( k + side[i] );
		if(  gr  &&  gr->get_weg( road_wt )  ) {
			return true;
		}
	}
	return false;
}

/// the nearest tile to k (rings of growing size) where a hall fits, first with a road beside it, then without
bool find_hall_tile( karte_t *welt, koord k, koord &found, const vector_tpl<koord> &taken )
{
	for(  int pass = 0;  pass < 2;  pass++  ) {
		for(  sint16 r = 0;  r <= 12;  r++  ) {
			for(  sint16 dy = -r;  dy <= r;  dy++  ) {
				for(  sint16 dx = -r;  dx <= r;  dx++  ) {
					if(  max( abs( dx ), abs( dy ) ) != r  ) {
						continue;
					}
					const koord c = k + koord( dx, dy );
					if(  !taken.is_contained( c )  &&  hall_fits( welt, c )  &&  (pass == 1  ||  road_beside( welt, c ))  ) {
						found = c;
						return true;
					}
				}
			}
		}
	}
	return false;
}

/// splits a line at tabs (in place)
uint32 split_tabs( char *line, char **cols, uint32 max_cols )
{
	uint32 n = 0;
	char *p = line;
	while(  n < max_cols  ) {
		cols[n++] = p;
		char *tab = strchr( p, '\t' );
		if(  !tab  ) {
			break;
		}
		*tab = 0;
		p = tab + 1;
	}
	return n;
}

bool parse_xy( const char *s, koord &k )
{
	int x, y;
	if(  sscanf( s, "%d,%d", &x, &y ) != 2  ) {
		return false;
	}
	k = koord( x, y );
	return true;
}

}


uint32 village_tools_t::apply_plan( karte_t *welt, const char *plan_path, const char *report_path, bool dry_run )
{
	FILE *in = fopen( plan_path, "r" );
	if(  !in  ) {
		dbg->error( "village_tools_t::apply_plan()", "cannot read %s", plan_path );
		return 0;
	}
	FILE *report = report_path ? fopen( report_path, "w" ) : NULL;
	if(  report  ) {
		fprintf( report, "op\tx\ty\tresult\n" );
	}
	// the towns by their town hall's position
	inthashtable_tpl<uint32, stadt_t *> towns;
	FOR( weighted_vector_tpl<stadt_t *>, const s, welt->get_cities() ) {
		towns.set( ((uint32)s->get_pos().x << 16) | (uint32)s->get_pos().y, s );
	}
	struct line_t { plainstring op, a, b, c, d, e, f; };
	vector_tpl<line_t> lines;
	char buf[1024];
	while(  fgets( buf, sizeof( buf ), in )  ) {
		size_t len = strlen( buf );
		while(  len > 0  &&  (buf[len - 1] == '\n'  ||  buf[len - 1] == '\r')  ) {
			buf[--len] = 0;
		}
		if(  len == 0  ||  buf[0] == '#'  ) {
			continue;
		}
		char *cols[7] = { NULL };
		split_tabs( buf, cols, 7 );
		line_t l;
		l.op = cols[0]; l.a = cols[1]; l.b = cols[2]; l.c = cols[3]; l.d = cols[4]; l.e = cols[5]; l.f = cols[6];
		lines.append( l );
	}
	fclose( in );
	#define TOWN_AT( X, Y ) towns.get( ((uint32)atoi( X ) << 16) | (uint32)atoi( Y ) )
	uint32 done = 0, failed = 0;
	vector_tpl<stadt_t *> changed;
	vector_tpl<koord> new_halls;
	const char *ops[] = { "rename", "delete", "move", "new", "house" };
	// new villages by key: the town and the village id (0xFFFF in a dry run: would be built)
	struct made_t { plainstring key; stadt_t *town; uint16 id; };
	vector_tpl<made_t> made;
	for(  uint32 pass = 0;  pass < 5;  pass++  ) {
		FOR( vector_tpl<line_t>, const &l, lines ) {
			if(  strcmp( l.op.c_str(), ops[pass] )  ) {
				if(  pass == 0  &&  strcmp( l.op.c_str(), "rename" )  &&  strcmp( l.op.c_str(), "delete" )  &&  strcmp( l.op.c_str(), "move" )  &&  strcmp( l.op.c_str(), "new" )  &&  strcmp( l.op.c_str(), "house" )  ) {
					failed++;
					if(  report  ) {
						fprintf( report, "%s\t\t\tfailed: unknown line\n", l.op.c_str() );
					}
				}
				continue;
			}
			const char *result = dry_run ? "would apply" : "done";
			const char *x = l.a.c_str() ? l.a.c_str() : "", *y = l.b.c_str() ? l.b.c_str() : "";
			if(  pass == 0  ) {   // rename HX HY NAME
				gebaeude_t *h = hall_at( welt, koord( atoi( x ), atoi( y ) ) );
				if(  !h  ||  !l.c.c_str()  ||  !*l.c.c_str()  ) {
					result = "failed: no village hall there";
				}
				else if(  !dry_run  ) {
					h->get_stadt()->rename_village( h->get_village(), l.c.c_str() );
				}
			}
			else if(  pass == 1  ) {   // delete HX HY
				gebaeude_t *h = hall_at( welt, koord( atoi( x ), atoi( y ) ) );
				if(  !h  ) {
					result = "failed: no village hall there";
				}
				else if(  !dry_run  ) {
					changed.append_unique( h->get_stadt() );
					// the hall's destructor removes the village (stadt_t::remove_village), its houses go to the nearest
					// hall; the plan's house lines say where they really go
					hausbauer_t::remove( welt->get_public_player(), h );
				}
			}
			else if(  pass == 2  ) {   // move HX HY TX TY
				gebaeude_t *h = hall_at( welt, koord( atoi( x ), atoi( y ) ) );
				stadt_t *to = l.c.c_str()  &&  l.d.c_str() ? TOWN_AT( l.c.c_str(), l.d.c_str() ) : NULL;
				if(  !h  ||  !to  ) {
					result = !h ? "failed: no village hall there" : "failed: no town hall there";
				}
				else if(  h->get_stadt() == to  ) {
					result = "already there";
				}
				else if(  !dry_run  ) {
					changed.append_unique( h->get_stadt() );
					changed.append_unique( to );
					h->get_stadt()->move_village_to( h->get_village(), to );
				}
			}
			else if(  pass == 3  ) {   // new KEY X Y TX TY NAME
				x = l.b.c_str() ? l.b.c_str() : "";
				y = l.c.c_str() ? l.c.c_str() : "";
				stadt_t *to = l.d.c_str()  &&  l.e.c_str() ? TOWN_AT( l.d.c_str(), l.e.c_str() ) : NULL;
				koord at;
				if(  !to  ||  !l.f.c_str()  ||  !*l.f.c_str()  ) {
					result = "failed: no town hall there or no name";
				}
				else if(  !find_hall_tile( welt, koord( atoi( x ), atoi( y ) ), at, new_halls )  ) {
					result = "failed: no free flat tile within 12 tiles";
				}
				else {
					made_t m;
					m.key = l.a.c_str();
					m.town = to;
					m.id = 0xFFFF;
					if(  !dry_run  ) {
						const building_desc_t *desc = hausbauer_t::get_village_hall( welt->get_timeline_year_month(), welt->get_climate( at ), (uint32)at.x * 7919u + (uint32)at.y * 104729u );
						gebaeude_t *gb = desc ? to->add_village( at, l.f.c_str(), desc, layout_facing_road( welt, at ) ) : NULL;
						if(  !gb  ) {
							result = "failed: the hall could not be built";
						}
						else {
							m.id = gb->get_village();
							changed.append_unique( to );
						}
					}
					if(  dry_run  ||  m.id != 0xFFFF  ) {
						made.append( m );
						new_halls.append( at );
					}
					if(  report  &&  strncmp( result, "failed", 6 )  ) {
						fprintf( report, "new\t%d\t%d\t%s %s at %d,%d\n", atoi( x ), atoi( y ), result, l.f.c_str(), at.x, at.y );
						done++;
						continue;
					}
				}
			}
			else {   // house X Y TX TY VILLAGE
				// the town's building on the tile (another building may share it, e.g. a stop's)
				const grund_t *gr = welt->lookup_kartenboden( koord( atoi( x ), atoi( y ) ) );
				gebaeude_t *gb = NULL;
				for(  uint8 i = 0;  gr  &&  i < gr->obj_count();  i++  ) {
					gebaeude_t *g = obj_cast<gebaeude_t>( gr->obj_bei( i ) );
					if(  g  &&  g->get_stadt()  ) {
						gb = g;
						break;
					}
				}
				stadt_t *to = l.c.c_str()  &&  l.d.c_str() ? TOWN_AT( l.c.c_str(), l.d.c_str() ) : NULL;
				const char *v = l.e.c_str() ? l.e.c_str() : "";
				uint16 village = 0xFFFE;
				koord hk;
				if(  !strcmp( v, "core" )  ) {
					village = 0;
				}
				else if(  !strncmp( v, "h:", 2 )  &&  parse_xy( v + 2, hk )  ) {
					gebaeude_t *h = hall_at( welt, hk );
					if(  h  &&  h->get_stadt() == to  ) {
						village = h->get_village();
					}
					else if(  dry_run  &&  h  ) {
						village = 1;   // the hall may move to that town in this plan
					}
				}
				else if(  !strncmp( v, "n:", 2 )  ) {
					FOR( vector_tpl<made_t>, const &m, made ) {
						if(  !strcmp( m.key.c_str(), v + 2 )  &&  m.town == to  ) {
							village = m.id;
						}
					}
					if(  village == 0xFFFE  &&  to  &&  gb  ) {
						// its new village could not be built: the nearest village of the town
						village = to->nearest_village( gb->get_pos().get_2d() );
						result = dry_run ? "would apply (nearest village: its new one fails)" : "done (nearest village: its new one failed)";
					}
				}
				if(  !gb  ||  !gb->get_stadt()  ||  gb->is_village_hall()  ||  gb->get_tile()->get_desc()->is_townhall()  ) {
					result = "failed: no house of a town there";
				}
				else if(  !to  ) {
					result = "failed: no town hall there";
				}
				else if(  village == 0xFFFE  ) {
					result = "failed: no such village in that town";
				}
				else if(  !dry_run  ) {
					gb = gb->get_first_tile();
					vector_tpl<gebaeude_t *> tiles;
					building_tiles( welt, gb, tiles );
					stadt_t *from = gb->get_stadt();
					if(  from != to  ) {
						changed.append_unique( from );
						changed.append_unique( to );
						FOR( vector_tpl<gebaeude_t *>, const t, tiles ) {
							from->remove_gebaeude_from_stadt( t );
						}
						to->add_gebaeude_to_stadt( gb );
					}
					FOR( vector_tpl<gebaeude_t *>, const t, tiles ) {
						t->set_village( village );
					}
				}
			}
			if(  !strncmp( result, "failed", 6 )  ) {
				failed++;
			}
			else {
				done++;
			}
			// the house lines that apply are many and say nothing: only their failures are reported
			if(  report  &&  (pass != 4  ||  strcmp( result, dry_run ? "would apply" : "done" ))  ) {
				fprintf( report, "%s\t%s\t%s\t%s%s%s\n", l.op.c_str(), x, y, result, pass == 0  ||  pass == 3 ? " " : "", pass == 0 ? l.c.c_str() : pass == 3 ? l.f.c_str() : "" );
			}
		}
	}
	#undef TOWN_AT
	if(  !dry_run  ) {
		// only the core makes the limits; the houses moved between villages changed them
		FOR( weighted_vector_tpl<stadt_t *>, const s, welt->get_cities() ) {
			s->refresh_limits();
		}
		if(  !changed.empty()  ) {
			stadt_t::update_targets_after_reassign( changed );
		}
		// new halls whose name the map has more than once get the code of their okres; refreshes the texts
		stadt_t::write_village_codes( &new_halls );
		region_manager_t::refresh_cities( welt );
	}
	if(  report  ) {
		fclose( report );
	}
	dbg->message( "village_tools_t::apply_plan()", "%s: %u lines %s, %u failed", plan_path, done, dry_run ? "would apply" : "applied", failed );
	return done;
}
