/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "region_overlay.h"

#include "../simworld.h"
#include "../boden/grund.h"
#include "../dataobj/regions.h"
#include "../dataobj/environment.h"
#include "../dataobj/translator.h"
#include "../dataobj/ribi.h"
#include "../display/viewport.h"
#include "../utils/cbuffer_t.h"
#include "../utils/simstring.h"
#include "../simconst.h"
#include "../sys/simsys.h"
#include "../unicode.h"


/// upper case for Latin letters with diacritics (Czech and its neighbours), others unchanged
static utf32 upper( utf32 c )
{
	if(  (c >= 'a'  &&  c <= 'z')  ||  (c >= 0xE0  &&  c <= 0xFE  &&  c != 0xF7)  ) {
		return c - 0x20;
	}
	if(  c >= 0x100  &&  c <= 0x17F  &&  (c & 1)  &&  c != 0x131  &&  c != 0x138  &&  !(c >= 0x139  &&  c <= 0x148)  &&  c != 0x149  &&  !(c >= 0x179  &&  c <= 0x17E)  ) {
		return c - 1;
	}
	if(  ((c >= 0x139  &&  c <= 0x148)  ||  (c >= 0x179  &&  c <= 0x17E))  &&  !(c & 1)  ) {
		return c - 1;   // in these two runs the upper case letters are the odd ones
	}
	return c;
}


static PIXVAL rgb(uint32 c) { return get_system_color( c >> 16, (c >> 8) & 0xFF, c & 0xFF ); }

// a palette that tells neighbours apart on the map and the minimap
static const uint32 palette[] = {
	0xD9534F, 0x5B8DEF, 0x4CAF50, 0xF0A030, 0x9C6ADE, 0x26A69A, 0xE0607E, 0x8D9E2C,
	0x3F7FBF, 0xC77C48, 0x7E57C2, 0x2E9E5B, 0xD4A017, 0x5C6BC0, 0xB55D9C, 0x6D8F8F
};

// border style by the depth of the regions it separates: country, region (kraj), area (okres), deeper
static const uint32 border_color[] = { 0xE02020, 0xB030C0, 0xF4F4F4, 0xC8C8C8 };
static const uint8 border_width[] = { 3, 2, 1, 1 };


PIXVAL region_overlay_t::get_color( uint16 region )
{
	// neighbours usually have neighbouring ids (children of one parent in a row), so step through the palette
	return rgb( palette[ (region * 7) % (sizeof(palette) / sizeof(palette[0])) ] );
}


const char *region_overlay_t::get_level_label( uint8 depth )
{
	static cbuffer_t buf;
	buf.clear();
	if(  depth == 0  ) {
		buf.append( translator::translate( "Region borders: off" ) );
	}
	else {
		const char *level = region_manager_t::get_level_name( depth );
		buf.printf( translator::translate( "Region borders: %s" ), *level ? level : "?" );
	}
	return buf;
}


void region_overlay_t::cycle()
{
	const uint8 deepest = region_manager_t::get_max_depth();
	env_t::region_borders = env_t::region_borders >= deepest ? 0 : env_t::region_borders + 1;
	world()->set_dirty();
}


// the screen y offset of a tile corner of height h
static scr_coord_val corner_y( sint8 h, scr_coord_val raster )
{
	return tile_raster_scale_y( h * TILE_HEIGHT_STEP, raster );
}


static void draw_edge( scr_coord_val x0, scr_coord_val y0, scr_coord_val x1, scr_coord_val y1, uint8 style )
{
	const PIXVAL col = rgb( border_color[style] );
	const PIXVAL shadow = rgb( 0x202020 );
	const uint8 w = border_width[style];
	display_direct_line_rgb( x0, y0 + w, x1, y1 + w, shadow );
	for(  uint8 i = 0;  i < w;  i++  ) {
		display_direct_line_rgb( x0, y0 + i, x1, y1 + i, col );
	}
}


void region_overlay_t::display_tile( const grund_t *gr, scr_coord_val xpos, scr_coord_val ypos )
{
	if(  env_t::region_borders == 0  ||  region_manager_t::is_empty()  ||  grund_t::underground_mode != grund_t::ugm_none  ) {
		return;
	}
	const koord k = gr->get_pos().get_2d();
	const uint16 here = region_manager_t::get_at( k );
	const scr_coord_val R = get_tile_raster_width();
	const sint8 h = gr->get_disp_height();
	const slope_t::type sl = gr->get_disp_slope();
	// the corners of the tile: nw top, ne right, sw left
	const scr_coord_val nw_x = xpos + R / 2, nw_y = ypos + R / 2 - corner_y( h + corner_nw( sl ), R );
	const scr_coord_val ne_x = xpos + R,     ne_y = ypos + (R * 3) / 4 - corner_y( h + corner_ne( sl ), R );
	const scr_coord_val sw_x = xpos,         sw_y = ypos + (R * 3) / 4 - corner_y( h + corner_sw( sl ), R );

	static const koord neighbour[2] = { koord( 0, -1 ), koord( -1, 0 ) };  // north edge, west edge
	for(  int e = 0;  e < 2;  e++  ) {
		const koord n = k + neighbour[e];
		if(  !world()->is_within_limits( n )  ) {
			continue;
		}
		const uint16 there = region_manager_t::get_at( n );
		if(  there == here  ) {
			continue;
		}
		// the shallowest level at which they differ, if it is shown
		uint8 style = 0xFF;
		for(  uint8 d = 1;  d <= env_t::region_borders;  d++  ) {
			if(  region_manager_t::get_at( k, d ) != region_manager_t::get_at( n, d )  ) {
				style = d - 1;
				break;
			}
		}
		if(  style == 0xFF  ) {
			continue;
		}
		style = min( style, (uint8)3 );
		if(  e == 0  ) {
			draw_edge( nw_x, nw_y, ne_x, ne_y, style );
		}
		else {
			draw_edge( sw_x, sw_y, nw_x, nw_y, style );
		}
	}
}


/// the label point is near enough to the view: get_screen_coord gives 16 bits, so far tiles wrap round
static bool near_view( koord pos )
{
	const koord c = world()->get_viewport()->get_world_position();
	const sint32 dx = (sint32)pos.x - c.x, dy = (sint32)pos.y - c.y;
	const sint32 R = get_tile_raster_width();
	const sint32 x = (dx - dy) * (R / 2);
	const sint32 y = (dx + dy) * (R / 4);
	const sint32 w = display_get_width(), h = display_get_height();
	return x > -2 * w  &&  x < 2 * w  &&  y > -2 * h  &&  y < 2 * h;
}


void region_overlay_t::display_names()
{
	if(  env_t::region_borders == 0  ||  region_manager_t::is_empty()  ||  grund_t::underground_mode != grund_t::ugm_none  ) {
		return;
	}
	viewport_t *vp = world()->get_viewport();
	for(  uint16 id = 1;  id < region_manager_t::get_count();  id++  ) {
		const region_t *r = region_manager_t::get( id );
		if(  r->depth > env_t::region_borders  ||  r->label == koord::invalid  ||  !near_view( r->label )  ) {
			continue;
		}
		const grund_t *gr = world()->lookup_kartenboden( r->label );
		if(  !gr  ) {
			continue;
		}
		const scr_coord s = vp->get_screen_coord( gr->get_pos() );
		const bool top_level = r->depth < env_t::region_borders;
		cbuffer_t buf;
		if(  top_level  ) {
			// the upper levels in capitals, so a kraj stands out among its okresy
			utf8 const *p = (utf8 const *)r->name.c_str();
			while(  *p  ) {
				utf8 out[8];
				const int n = utf16_to_utf8( (utf16)upper( utf8_decoder_t::decode( p ) ), out );
				out[n] = 0;
				buf.append( (const char *)out );
			}
		}
		else {
			buf.append( r->name.c_str() );
		}
		// a bigger box than the stop names around, the text bold (drawn twice), so the name stands out on a busy map
		const scr_coord_val w = proportional_string_width( buf ) + 13;
		const scr_coord_val hgt = LINESPACE + 8;
		const scr_coord_val x = s.x + get_tile_raster_width() / 2 - w / 2;
		const scr_coord_val y = s.y + get_tile_raster_width() / 2 - hgt / 2;
		const PIXVAL col = top_level ? rgb( border_color[ min( r->depth - 1, 3 ) ] ) : get_color( id );
		display_fillbox_wh_clip_rgb( x - 2, y - 2, w + 4, hgt + 4, rgb( 0x101010 ), false );
		display_fillbox_wh_clip_rgb( x, y, w, hgt, col, false );
		display_fillbox_wh_clip_rgb( x + 1, y + 1, w - 2, 1, rgb( 0xFFFFFF ), false );
		display_proportional_clip_rgb( x + 6, y + 4, buf, ALIGN_LEFT, rgb( 0xFFFFFF ), false );
		display_proportional_clip_rgb( x + 7, y + 4, buf, ALIGN_LEFT, rgb( 0xFFFFFF ), false );
	}
}
