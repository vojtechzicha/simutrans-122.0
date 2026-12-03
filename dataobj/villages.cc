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
