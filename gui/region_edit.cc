/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "region_edit.h"

#include "../simworld.h"
#include "../simcity.h"
#include "../boden/grund.h"
#include "../obj/gebaeude.h"
#include "../obj/zeiger.h"
#include "../dataobj/regions.h"
#include "../dataobj/environment.h"
#include "../dataobj/translator.h"
#include "../utils/cbuffer_t.h"
#include "simwin.h"
#include "messagebox.h"
#include "minimap.h"
#include "../display/simgraph.h"
#include "../sys/simsys.h"


void gui_region_swatch_t::draw( scr_coord offset )
{
	offset += pos;
	display_ddd_box_clip_rgb( offset.x, offset.y, size.w, size.h, color_idx_to_rgb( MN_GREY0 ), color_idx_to_rgb( MN_GREY4 ) );
	display_fillbox_wh_clip_rgb( offset.x + 1, offset.y + 1, size.w - 2, size.h - 2, color, true );
}


tool_edit_region_t::mode_t tool_edit_region_t::mode = tool_edit_region_t::BRUSH;
uint16 tool_edit_region_t::region = 0;
uint8 tool_edit_region_t::brush_size = 3;
region_pick_listener_t *tool_edit_region_t::listener = NULL;
vector_tpl<koord> tool_edit_region_t::corners;
koord tool_edit_region_t::hover = koord::invalid;
koord tool_edit_region_t::prev_hover = koord::invalid;
bool tool_edit_region_t::stroking = false;
uint32 tool_edit_region_t::stroke_tiles = 0;


static void tell( const char *text )
{
	if(  text  &&  *text  ) {
		create_win( new news_img( translator::translate( text ) ), w_time_delete, magic_none );
	}
}


bool tool_edit_region_t::start( mode_t m, uint16 region_id, region_pick_listener_t *l )
{
	if(  env_t::networkmode  ) {
		tell( "Regions can only be edited in a single player game." );
		return false;
	}
	karte_t *welt = world();
	tool_t *t = tool_t::general_tool[TOOL_EDIT_REGION];
	// leave the old mode first (an outline in progress, a stroke)
	if(  welt->get_tool( welt->get_active_player_nr() ) == t  ) {
		welt->set_tool( tool_t::general_tool[TOOL_QUERY], welt->get_active_player() );
	}
	mode = m;
	region = region_id;
	listener = l;
	welt->set_tool( t, welt->get_active_player() );
	return true;
}


void tool_edit_region_t::forget_listener( region_pick_listener_t *l )
{
	if(  listener == l  ) {
		listener = NULL;
		if(  is_active()  &&  mode == PICK  ) {
			world()->set_tool( tool_t::general_tool[TOOL_QUERY], world()->get_active_player() );
		}
	}
}


bool tool_edit_region_t::is_active()
{
	karte_t *welt = world();
	return welt  &&  welt->get_tool( welt->get_active_player_nr() ) == tool_t::general_tool[TOOL_EDIT_REGION];
}


char const *tool_edit_region_t::get_tooltip( player_t const * ) const
{
	switch(  mode  ) {
		case BRUSH:   return translator::translate( "Paint the region's land" );
		case OUTLINE: return translator::translate( "Outline land of no region" );
		case TOWNS:   return translator::translate( "Click towns to move them into the region" );
		default:      return translator::translate( "Pick a region on the map" );
	}
}


bool tool_edit_region_t::init( player_t * )
{
	if(  env_t::networkmode  ) {
		tell( "Regions can only be edited in a single player game." );
		return false;
	}
	if(  mode != PICK  &&  !region_manager_t::is_bottom( region )  ) {
		return false;
	}
	corners.clear();
	stroking = false;
	hover = prev_hover = koord::invalid;
	cursor_area = mode == BRUSH ? koord( brush_size, brush_size ) : koord( 1, 1 );
	cursor_centered = mode == BRUSH;
	cursor_offset = koord( 0, 0 );
	welt->set_dirty();
	return true;
}


bool tool_edit_region_t::exit( player_t * )
{
	if(  stroking  ) {
		stroking = false;
		region_manager_t::after_change( welt );
	}
	corners.clear();
	welt->set_dirty();
	return true;
}


const char *tool_edit_region_t::check_pos( player_t *player, koord3d pos )
{
	const koord k = pos.get_2d();
	if(  stroking  &&  !(sys_event.mb & 1)  ) {
		// the button was let go over a window: the stroke ends there
		stroking = false;
		region_manager_t::after_change( welt );
	}
	if(  k != hover  ) {
		prev_hover = hover;
		hover = k;
		welt->set_dirty();   // the tint and the hint follow the mouse
	}
	return tool_t::check_pos( player, pos );
}


void tool_edit_region_t::square_at( koord k, vector_tpl<koord> &tiles )
{
	const sint16 lo = -(sint16)((brush_size - 1) / 2);
	for(  sint16 dy = 0;  dy < brush_size;  dy++  ) {
		for(  sint16 dx = 0;  dx < brush_size;  dx++  ) {
			tiles.append( k + koord( lo + dx, lo + dy ) );
		}
	}
}


void tool_edit_region_t::paint_line( koord from, koord to, bool give_back )
{
	if(  from == koord::invalid  ) {
		from = to;
	}
	// every tile on the way, so a fast drag leaves no holes
	const sint32 dx = to.x - from.x, dy = to.y - from.y;
	const sint32 steps = max( abs( dx ), abs( dy ) );
	vector_tpl<koord> tiles;
	for(  sint32 i = 0;  i <= steps;  i++  ) {
		const koord c( (sint16)(from.x + (steps ? dx * i / steps : 0)), (sint16)(from.y + (steps ? dy * i / steps : 0)) );
		square_at( c, tiles );
	}
	uint32 n = 0;
	if(  give_back  ) {
		region_manager_t::give_back( tiles, &n );
	}
	else {
		const char *err = region_manager_t::paint( tiles, region, false, true, &n );
		if(  err  ) {
			tell( err );
			return;
		}
	}
	stroke_tiles += n;
	if(  n  ) {
		if(  minimap_t *mm = minimap_t::get_instance()  ) {
			FOR( vector_tpl<koord>, const &k, tiles ) {
				if(  welt->is_within_limits( k )  ) {
					mm->calc_map_pixel( k );
				}
			}
			mm->region_land_seen = region_manager_t::get_land_count();
		}
		welt->set_dirty();
	}
}


stadt_t *tool_edit_region_t::town_at( koord k )
{
	const grund_t *gr = welt->lookup_kartenboden( k );
	const gebaeude_t *gb = gr ? gr->find<gebaeude_t>() : NULL;
	// a town's building (its limits overlap other towns' too much to tell by them)
	return gb  &&  gb->get_stadt()  &&  !gb->is_village_hall() ? gb->get_stadt() : NULL;
}


const char *tool_edit_region_t::move( player_t *, uint16 buttonstate, koord3d pos )
{
	if(  mode != BRUSH  ||  !buttonstate  ||  is_ctrl_pressed()  ) {
		// pick, towns and outline work by clicks
		return NULL;
	}
	if(  !region_manager_t::is_bottom( region )  ) {
		return "";
	}
	const koord k = pos.get_2d();
	if(  !stroking  ) {
		// the drag starts where the mouse was pressed: the tile hovered before this one (the interaction checks the
		// press tile again when a drag starts, which swaps the two)
		const koord start = hover != k  &&  hover != koord::invalid ? hover : prev_hover;
		region_manager_t::begin_stroke();
		stroking = true;
		stroke_tiles = 0;
		paint_line( start != koord::invalid ? start : k, k, is_shift_pressed() );
	}
	else {
		paint_line( prev_hover, k, is_shift_pressed() );
	}
	return NULL;
}


const char *tool_edit_region_t::work( player_t *, koord3d pos )
{
	const koord k = pos.get_2d();
	if(  mode == PICK  ) {
		return pick_from_minimap( k ) ? NULL : "";
	}
	if(  !region_manager_t::is_bottom( region )  ) {
		return "";
	}
	if(  mode == BRUSH  ||  mode == TOWNS  ) {
		if(  stroking  ) {
			// the end of a drag: the towns follow once
			stroking = false;
			region_manager_t::after_change( welt );
			return NULL;
		}
		region_manager_t::begin_stroke();
		if(  is_ctrl_pressed()  ||  mode == TOWNS  ) {
			// the whole town under the mouse moves (its ground)
			stadt_t *s = town_at( k );
			if(  !s  ) {
				return mode == TOWNS ? "Click on a building of a town to move the town into the region." : "Ctrl+click on a building of a town to move the town into the region.";
			}
			region_manager_t::move_town( s, region, true );
		}
		else {
			stroke_tiles = 0;
			paint_line( k, k, is_shift_pressed() );
		}
		region_manager_t::after_change( welt );
		return NULL;
	}
	// outline: a click on the first corner closes it
	if(  corners.get_count() >= 3  &&  koord_distance( corners[0], k ) <= 1  ) {
		vector_tpl<koord> tiles;
		region_manager_t::get_outline_tiles( corners, tiles );
		region_manager_t::begin_stroke();
		uint32 n = 0;
		const char *err = region_manager_t::paint( tiles, region, true, true, &n );
		corners.clear();
		region_manager_t::after_change( welt );
		if(  err  ) {
			return err;
		}
		if(  n == 0  ) {
			return "The outline holds no land without a region.";
		}
		return NULL;
	}
	corners.append( k );
	welt->set_dirty();
	return NULL;
}


bool tool_edit_region_t::pick_from_minimap( koord k )
{
	if(  mode != PICK  ||  !listener  ||  !is_active()  ) {
		return false;
	}
	const uint16 id = region_manager_t::get_at( k, listener->get_pick_depth() ? listener->get_pick_depth() : region_manager_t::MAX_DEPTH );
	if(  !id  ) {
		return false;
	}
	if(  listener->region_picked( id, k )  ) {
		listener = NULL;
		world()->set_tool( tool_t::general_tool[TOOL_QUERY], world()->get_active_player() );
	}
	return true;
}


void tool_edit_region_t::get_hint( cbuffer_t &buf, koord k )
{
	if(  !is_active()  ||  !world()->is_within_limits( k )  ) {
		return;
	}
	if(  mode == PICK  ) {
		if(  !listener  ) {
			return;
		}
		const uint16 id = region_manager_t::get_at( k, listener->get_pick_depth() ? listener->get_pick_depth() : region_manager_t::MAX_DEPTH );
		if(  id  ) {
			buf.append( region_manager_t::get_name( id ) );
			listener->append_pick_hint( buf, id );
		}
		return;
	}
	const uint16 here = region_manager_t::get_at( k );
	buf.append( here ? region_manager_t::get_name( here ) : translator::translate( "no region" ) );
	if(  mode == BRUSH  ||  mode == TOWNS  ) {
		if(  stadt_t *s = town_at( k )  ) {
			if(  s->get_region() != region  ) {
				buf.printf( translator::translate( mode == TOWNS ? " - click: %s moves to %s" : " - Ctrl+click: %s moves to %s" ), s->get_name(), region_manager_t::get_name( region ) );
			}
			else {
				buf.printf( translator::translate( " - %s is in it" ), s->get_name() );
			}
		}
		if(  mode == BRUSH  ) {
			buf.append( translator::translate( " - Shift: give back" ) );
		}
	}
	else if(  corners.get_count() >= 3  &&  koord_distance( corners[0], k ) <= 1  ) {
		buf.append( translator::translate( " - click: close the outline" ) );
	}
}
