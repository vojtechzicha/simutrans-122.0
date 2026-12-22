/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "build_picture.h"

#include <stdlib.h>
#include <string.h>

#include "build_catalog.h"

#include "../bauer/wegbauer.h"
#include "../descriptor/bridge_desc.h"
#include "../descriptor/building_desc.h"
#include "../descriptor/ground_desc.h"
#include "../descriptor/roadsign_desc.h"
#include "../descriptor/tunnel_desc.h"
#include "../descriptor/way_desc.h"
#include "../descriptor/way_obj_desc.h"
#include "../dataobj/environment.h"
#include "../dataobj/ribi.h"
#include "../display/simgraph.h"
#include "../player/simplay.h"
#include "../simcolor.h"
#include "../simconst.h"
#include "../simmenu.h"
#include "../simworld.h"
#include "../tpl/vector_tpl.h"


/// one kept picture
struct picture_t
{
	const obj_desc_timelined_t *desc;
	const tool_t *tool;
	scr_coord_val w, h;
	uint8 style;
	uint32 used;
	PIXVAL *pixels;
};

static vector_tpl<picture_t> pictures;
static uint32 use_counter = 0;

enum { MAX_PICTURES = 400 };


/// the scene around the tile 0,0; x to the south east, y to the south west as on the map, z in height steps
class scene_t
{
	scr_coord_val raster;

public:
	scr_coord_val w, h;
	PIXVAL *pixels;

	scene_t()
	{
		raster = get_base_tile_raster_width();
		w = raster * 3 / 2;
		h = raster * 9 / 8;
		pixels = (PIXVAL *)malloc( w * h * sizeof(PIXVAL) );
	}

	~scene_t() { free( pixels ); }

	scr_coord_val get_raster() const { return raster; }

	/// left upper corner of that tile's images
	scr_coord get_tile_pos(int x, int y, int z) const
	{
		return scr_coord( (w - raster) / 2 + (x - y) * raster / 2, raster / 16 + (x + y) * raster / 4 - tile_raster_scale_y( z * TILE_HEIGHT_STEP, raster ) );
	}

	void image(image_id id, int x, int y, int z, int pixel_up = 0) const
	{
		if(  id != IMG_EMPTY  ) {
			const scr_coord p = get_tile_pos( x, y, z );
			display_base_img( id, p.x, p.y - pixel_up, world()->get_active_player_nr(), false, false );
		}
	}
};


static const way_desc_t *get_base_way(waytype_t wt)
{
	// the usual way of this kind: not the slowest, so that it looks like a real line
	const systemtype_t st = wt == tram_wt ? type_tram : type_flat;
	const waytype_t w = wt == tram_wt ? track_wt : wt;
	const sint32 speed = wt == track_wt ? 120 : wt == road_wt ? 50 : wt == tram_wt ? 50 : 1;
	const way_desc_t *d = way_builder_t::weg_search( w, speed, 0, st );
	return d ? d : way_builder_t::weg_search( w, 1, 0, st );
}


static void draw_way(const scene_t &s, const way_desc_t *way, int x, int y, int z, ribi_t::ribi ribi)
{
	if(  way  ) {
		s.image( way->get_image_id( ribi, 0 ), x, y, z );
		s.image( way->get_image_id( ribi, 0, true ), x, y, z );
	}
}


static void draw_building(const scene_t &s, const building_desc_t *b, uint8 layout, int x, int y, bool front)
{
	for(  int j = 0;  j < b->get_y( layout );  j++  ) {
		for(  int i = 0;  i < b->get_x( layout );  i++  ) {
			const building_tile_desc_t *t = b->get_tile( layout, i, j );
			if(  !t  ) {
				continue;
			}
			if(  front  ) {
				s.image( t->get_foreground( 0, 0 ), x + i, y + j, 0 );
			}
			else {
				for(  uint8 height = 0;  height < 16;  height++  ) {
					const image_id id = t->get_background( 0, height, 0 );
					if(  id == IMG_EMPTY  ) {
						break;
					}
					s.image( id, x + i, y + j, 0, height * s.get_raster() );
				}
			}
		}
	}
}


/// layout of a stop on a north-south way: alone, or the northern, middle or southern tile of a platform
static uint8 get_stop_layout(const building_desc_t *b, bool row, int y)
{
	if(  b->get_all_layouts() < 8  ) {
		return 0;
	}
	// 2: no neighbour in the south, 4: none in the north (hausbauer_t::build_station_extension_depot)
	return !row ? 6 : y < 0 ? 4 : y > 0 ? 2 : 0;
}


/// a road sign has a front and a back: the image of the two directions with more colour is the front
static uint8 get_front_image(const roadsign_desc_t *r)
{
	const scr_coord_val raster = get_base_tile_raster_width();
	const int n = raster * raster;
	PIXVAL *pixels = (PIXVAL *)malloc( n * sizeof(PIXVAL) );
	int colourful[2] = { 0, 0 };
	for(  int i = 0;  i < 2;  i++  ) {
		memset( pixels, 0, n * sizeof(PIXVAL) );
		display_begin_offscreen( pixels, raster, raster );
		if(  r->get_image_id( i ) != IMG_EMPTY  ) {
			display_base_img( r->get_image_id( i ), 0, 0, 0, false, false );
		}
		display_end_offscreen();
		for(  int k = 0;  k < n;  k++  ) {
#ifdef RGB555
			const int red = (pixels[k] >> 7) & 0xF8, green = (pixels[k] >> 2) & 0xF8, blue = (pixels[k] << 3) & 0xF8;
#else
			const int red = (pixels[k] >> 8) & 0xF8, green = (pixels[k] >> 3) & 0xFC, blue = (pixels[k] << 3) & 0xF8;
#endif
			colourful[i] += max( red, max( green, blue ) ) - min( red, min( green, blue ) ) > 70;
		}
	}
	free( pixels );
	return colourful[1] > colourful[0];
}


/// everything of the scene; without the object it is what the object is compared with
static void draw_scene(const scene_t &s, const build_version_t &v, bool with_object, uint8 front)
{
	const uint8 clearance = world()->get_settings().get_way_height_clearance();
	const image_id grass = ground_desc_t::get_climate_tile( temperate_climate, slope_t::flat );
	const ribi_t::ribi ns = ribi_t::northsouth;

	if(  v.kind == build_version_t::TUNNEL  ) {
		// a ridge from west to east: flat ground in front, the portal in its slope, its top behind
		const tunnel_desc_t *t = static_cast<const tunnel_desc_t *>( v.desc );
		const slope_t::type slope = clearance > 1 ? slope_t::type( slope_t::south * 2 ) : slope_t::type( slope_t::south );   // high in the north
		const int top = clearance > 1 ? 2 : 1;
		for(  int d = -6;  d <= 6;  d++  ) {
			for(  int y = -4;  y <= 4;  y++  ) {
				const int x = d - y;
				if(  x < -4  ||  x > 4  ) {
					continue;
				}
				if(  y > 0  ) {
					s.image( grass, x, y, 0 );
				}
				else if(  y < 0  ) {
					s.image( grass, x, y, top );
				}
				else if(  x != 0  ||  !with_object  ) {
					s.image( ground_desc_t::get_climate_tile( temperate_climate, slope ), x, y, 0 );
				}
				else {
					s.image( ground_desc_t::get_climate_tile( temperate_climate, slope ), x, y, 0 );
					s.image( t->get_background_id( slope, 0, 0 ), x, y, 0 );
					s.image( t->get_foreground_id( slope, 0, 0 ), x, y, 0 );
				}
			}
		}
		return;
	}

	for(  int y = -4;  y <= 4;  y++  ) {
		for(  int x = -4;  x <= 4;  x++  ) {
			s.image( grass, x, y, 0 );
		}
	}

	switch(  v.kind  ) {
		case build_version_t::WAY: {
			const way_desc_t *way = static_cast<const way_desc_t *>( v.desc );
			const bool tram = way->get_wtyp() == track_wt  &&  way->get_styp() == type_tram;
			const int z = way->get_styp() == type_elevated  &&  way->get_wtyp() != air_wt ? clearance : 0;
			const way_desc_t *road = tram ? get_base_way( road_wt ) : NULL;
			for(  int y = -3;  y <= 3;  y++  ) {
				draw_way( s, road, 0, y, 0, ns );
				if(  with_object  ) {
					draw_way( s, way, 0, y, z, ns );
				}
			}
			break;
		}
		case build_version_t::BRIDGE: {
			const bridge_desc_t *b = static_cast<const bridge_desc_t *>( v.desc );
			for(  int y = -3;  y <= 3  &&  with_object;  y++  ) {
				if(  b->get_pillar() > 0  &&  y % b->get_pillar() == 0  ) {
					s.image( b->get_background( bridge_desc_t::NS_Pillar, 0 ), 0, y, 0 );
				}
				s.image( b->get_background( bridge_desc_t::NS_Segment, 0 ), 0, y, clearance );
				s.image( b->get_foreground( bridge_desc_t::NS_Segment, 0 ), 0, y, clearance );
			}
			break;
		}
		case build_version_t::WAYOBJ: {
			const way_obj_desc_t *o = static_cast<const way_obj_desc_t *>( v.desc );
			const way_desc_t *way = get_base_way( o->get_wtyp() );
			const way_desc_t *road = o->get_wtyp() == tram_wt ? get_base_way( road_wt ) : NULL;
			for(  int y = -3;  y <= 3;  y++  ) {
				draw_way( s, road, 0, y, 0, ns );
				draw_way( s, way, 0, y, 0, ns );
				if(  with_object  ) {
					s.image( o->get_back_image_id( ns ), 0, y, 0 );
					s.image( o->get_front_image_id( ns ), 0, y, 0 );
				}
			}
			break;
		}
		case build_version_t::SIGN: {
			const roadsign_desc_t *r = static_cast<const roadsign_desc_t *>( v.desc );
			const way_desc_t *way = get_base_way( r->get_wtyp() );
			const way_desc_t *road = r->get_wtyp() == tram_wt ? get_base_way( road_wt ) : NULL;
			const bool crossing = r->is_traffic_light()  &&  !r->is_signal_type()  &&  r->get_wtyp() == road_wt;
			for(  int y = -3;  y <= 3;  y++  ) {
				draw_way( s, road, 0, y, 0, ns );
				if(  crossing  &&  y == 0  ) {
					for(  int x = -3;  x <= 3;  x++  ) {
						draw_way( s, way, x, 0, 0, x == 0 ? ribi_t::all : ribi_t::eastwest );
					}
				}
				else {
					draw_way( s, way, 0, y, 0, ns );
				}
				if(  y == 0  &&  with_object  ) {
					if(  crossing  ) {
						s.image( r->get_image_id( 0 ), 0, 0, 0 );
						s.image( r->get_image_id( 1 ), 0, 0, 0 );
					}
					else if(  r->is_private_way()  ) {
						s.image( r->get_image_id( 1 ), 0, 0, 0 );
					}
					else {
						// for trains going north: the side that faces the player; road signs may stand the other way round
						s.image( r->get_image_id( front ), 0, 0, 0 );
					}
				}
			}
			break;
		}
		case build_version_t::STOP: {
			const building_desc_t *b = static_cast<const building_desc_t *>( v.desc );
			const waytype_t wt = (waytype_t)b->get_extra();
			const way_desc_t *way = b->get_type() == building_desc_t::generic_stop ? get_base_way( wt ) : NULL;
			const way_desc_t *road = wt == tram_wt ? get_base_way( road_wt ) : NULL;
			const bool terminal = b->get_all_layouts() == 4  &&  b->get_layover_kind() != building_desc_t::LAYOVER_ONE_SIDE  &&  b->get_standbay() != building_desc_t::STANDBAY_MIXED;
			const bool row = wt == track_wt  &&  !terminal;
			for(  int y = -3;  y <= 3;  y++  ) {
				if(  !terminal  ||  y >= 0  ) {
					const ribi_t::ribi ribi = terminal  &&  y == 0 ? (ribi_t::ribi)ribi_t::south : ns;
					draw_way( s, road, 0, y, 0, ribi );
					draw_way( s, way, 0, y, 0, ribi );
				}
				if(  with_object  &&  (y == 0  ||  (row  &&  abs( y ) == 1))  ) {
					const uint8 layout = get_stop_layout( b, row, y );
					draw_building( s, b, layout, 0, y, false );
					draw_building( s, b, layout, 0, y, true );
				}
			}
			break;
		}
		case build_version_t::DEPOT: {
			const building_desc_t *b = static_cast<const building_desc_t *>( v.desc );
			const way_desc_t *way = get_base_way( (waytype_t)b->get_extra() );
			draw_way( s, way, 0, 0, 0, ribi_t::south );
			if(  with_object  ) {
				draw_building( s, b, 0, 0, 0, false );
				draw_building( s, b, 0, 0, 0, true );
			}
			for(  int y = 1;  y <= 3;  y++  ) {
				draw_way( s, way, 0, y, 0, ns );
			}
			break;
		}
		case build_version_t::BUILDING: {
			const building_desc_t *b = static_cast<const building_desc_t *>( v.desc );
			if(  with_object  ) {
				draw_building( s, b, 0, 1 - b->get_x(), 1 - b->get_y(), false );
				draw_building( s, b, 0, 1 - b->get_x(), 1 - b->get_y(), true );
			}
			break;
		}
		default:
			break;
	}
}


static inline bool is_yellow(PIXVAL c)
{
#ifdef RGB555
	return ((c >> 7) & 0xF8) > 150  &&  ((c >> 2) & 0xF8) > 110  &&  ((c << 3) & 0xF8) < 90;
#else
	return ((c >> 8) & 0xF8) > 150  &&  ((c >> 3) & 0xFC) > 110  &&  ((c << 3) & 0xF8) < 90;
#endif
}


/**
 * The rectangle of what the object changed. Of a stop only what stands beside the road counts: the post and the shelter,
 * with everything connected to them, not the markings on the asphalt.
 */
static bool find_object(const scene_t &with, const scene_t &without, bool beside_road, scr_rect &found)
{
	const int n = with.w * with.h;
	uint8 *changed = (uint8 *)calloc( n, 1 );   // 1: changed, 2: reached from beside the road
	sint32 *stack = (sint32 *)malloc( n * sizeof(sint32) );
	int left = with.w, right = -1, upper = with.h, lower = -1;
	for(  int i = 0;  i < n;  i++  ) {
		changed[i] = with.pixels[i] != without.pixels[i];
	}
	// distance from the middle of the north-south road, in pixels straight up
	const int middle_x = with.w / 2, middle_y = with.get_raster() * 13 / 16;
	const int road = with.get_raster() * 21 / 128;
	int best_far = 0;
	for(  int pass = 0;  pass < (beside_road ? 2 : 1)  &&  right < 0;  pass++  ) {
		for(  int start = 0;  start < n;  start++  ) {
			if(  changed[start] != 1  ) {
				continue;
			}
			// one connected piece
			int count = 0, off = 0, yellow = 0, far = 0;
			int l = with.w, r = -1, u = with.h, d = -1;
			int top = 0;
			stack[top++] = start;
			changed[start] = 2;
			while(  top > 0  ) {
				const int i = stack[--top], x = i % with.w, y = i / with.w;
				count++;
				const int t = (y - middle_y) + (x - middle_x) / 2;
				if(  abs( t ) >= road  ) {
					off++;
					far += t < 0;
				}
				yellow += is_yellow( with.pixels[i] );
				l = min( l, x ); r = max( r, x ); u = min( u, y ); d = max( d, y );
				for(  int dy = -1;  dy <= 1;  dy++  ) {
					for(  int dx = -1;  dx <= 1;  dx++  ) {
						const int xx = x + dx, yy = y + dy;
						if(  xx >= 0  &&  yy >= 0  &&  xx < with.w  &&  yy < with.h  &&  changed[yy * with.w + xx] == 1  ) {
							changed[yy * with.w + xx] = 2;
							stack[top++] = yy * with.w + xx;
						}
					}
				}
			}
			if(  beside_road  &&  pass == 0  ) {
				if(  count < 8  ||  off < 4  ||  (count > 250  &&  yellow * 4 > count * 3)  ) {
					continue;
				}
				// with a post on either side of the road the far one is shown: its front looks at the player
				const bool is_far = far * 2 > off;
				if(  best_far  &&  !is_far  ) {
					continue;
				}
				if(  is_far  &&  !best_far  ) {
					best_far = 1;
					left = with.w; right = -1; upper = with.h; lower = -1;
				}
			}
			left = min( left, l ); right = max( right, r ); upper = min( upper, u ); lower = max( lower, d );
		}
		if(  right < 0  ) {
			for(  int i = 0;  i < n;  i++  ) {
				changed[i] = changed[i] != 0;
			}
		}
	}
	free( stack );
	free( changed );
	if(  right < 0  ) {
		return false;
	}
	found = scr_rect( left, upper, right - left + 1, lower - upper + 1 );
	return true;
}


static PIXVAL *make_picture(const build_version_t &v, scr_coord_val w, scr_coord_val h, build_picture_t::style_t style)
{
	PIXVAL *out = (PIXVAL *)malloc( w * h * sizeof(PIXVAL) );

	if(  !v.desc  ||  ((v.kind == build_version_t::STOP)  &&  static_cast<const building_desc_t *>( v.desc )->get_type() != building_desc_t::generic_stop)  ) {
		// a tool without an object, or a dock: its icon, twice as large
		const image_id id = v.tool->get_icon( world()->get_active_player() );
		const scr_coord_val iw = env_t::iconsize.w, ih = env_t::iconsize.h;
		PIXVAL *icon = (PIXVAL *)malloc( iw * ih * sizeof(PIXVAL) );
		const PIXVAL grey = color_idx_to_rgb( MN_GREY2 );
		for(  int i = 0;  i < iw * ih;  i++  ) {
			icon[i] = grey;
		}
		display_begin_offscreen( icon, iw, ih );
		if(  id != IMG_EMPTY  ) {
			display_base_img( id, 0, 0, world()->get_active_player_nr(), false, false );
		}
		display_end_offscreen();
		const int zoom = w >= iw * 4  &&  h >= ih * 4 ? 3 : w >= iw * 2  &&  h >= ih * 2 ? 2 : 1;
		const int x0 = (w - iw * zoom) / 2, y0 = (h - ih * zoom) / 2;
		for(  int y = 0;  y < h;  y++  ) {
			for(  int x = 0;  x < w;  x++  ) {
				const int ix = x - x0, iy = y - y0;
				out[y * w + x] = ix >= 0  &&  iy >= 0  &&  ix < iw * zoom  &&  iy < ih * zoom ? icon[(iy / zoom) * iw + ix / zoom] : grey;
			}
		}
		free( icon );
		return out;
	}

	uint8 front = 0;
	if(  v.kind == build_version_t::SIGN  ) {
		const roadsign_desc_t *r = static_cast<const roadsign_desc_t *>( v.desc );
		front = r->get_wtyp() == road_wt  &&  !r->is_traffic_light()  &&  !r->is_private_way() ? get_front_image( r ) : 0;
	}
	scene_t with, without;
	display_begin_offscreen( with.pixels, with.w, with.h );
	draw_scene( with, v, true, front );
	display_end_offscreen();

	const scr_coord_val raster = with.get_raster();
	int zoom = 1;
	int cx = with.w / 2, cy = raster * 19 / 32;   // centre of the part that is shown
	const bool small = v.kind == build_version_t::SIGN  ||  (v.kind == build_version_t::STOP  &&  static_cast<const building_desc_t *>( v.desc )->get_extra() != track_wt);
	if(  style == build_picture_t::LARGE  ) {
		zoom = 2;
		if(  small  ) {
			cy = raster * 11 / 16;
		}
	}
	else if(  small  ) {
		display_begin_offscreen( without.pixels, without.w, without.h );
		draw_scene( without, v, false, front );
		display_end_offscreen();
		scr_rect r;
		const bool beside = v.kind == build_version_t::STOP;
		if(  find_object( with, without, beside, r )  &&  (style == build_picture_t::CELL  ||  (r.w <= raster * 25 / 32  &&  r.h <= raster * 9 / 16))  ) {
			zoom = 2;
			cx = r.x + r.w / 2;
			cy = style == build_picture_t::CELL ? r.y - raster / 40 + h / 4 : r.y + r.h / 2 + raster / 32;
		}
	}
	while(  zoom < 2  &&  (w > with.w * zoom  ||  h > with.h * zoom)  ) {
		zoom++;
	}
	const int vw = (w + zoom - 1) / zoom, vh = (h + zoom - 1) / zoom;
	const int left = max( 0, min( with.w - vw, cx - vw / 2 ) ), upper = max( 0, min( with.h - vh, cy - vh / 2 ) );
	for(  int y = 0;  y < h;  y++  ) {
		const PIXVAL *line = with.pixels + min( with.h - 1, upper + y / zoom ) * with.w;
		for(  int x = 0;  x < w;  x++  ) {
			out[y * w + x] = line[min( with.w - 1, left + x / zoom )];
		}
	}
	return out;
}


void build_picture_t::draw(const build_version_t &version, scr_rect r, style_t style)
{
	if(  r.w <= 0  ||  r.h <= 0  ) {
		return;
	}
	const clip_dimension clip = display_get_clip_wh();
	if(  r.x >= clip.xx  ||  r.y >= clip.yy  ||  r.x + r.w <= clip.x  ||  r.y + r.h <= clip.y  ) {
		return;
	}
	// stations and depots are painted in the player's colours
	static uint8 painted_for = 0xFF;
	if(  painted_for != world()->get_active_player_nr()  ) {
		clear();
		painted_for = world()->get_active_player_nr();
	}
	picture_t *found = NULL;
	uint32 oldest = 0;
	for(  uint32 i = 0;  i < pictures.get_count();  i++  ) {
		picture_t &p = pictures[i];
		if(  p.desc == version.desc  &&  (p.desc  ||  p.tool == version.tool)  &&  p.style == style  &&  p.w == r.w  &&  p.h == r.h  ) {
			found = &p;
			break;
		}
		if(  p.used < pictures[oldest].used  ) {
			oldest = i;
		}
	}
	if(  !found  ) {
		if(  pictures.get_count() >= MAX_PICTURES  ) {
			free( pictures[oldest].pixels );
			pictures.remove_at( oldest );
		}
		picture_t p;
		p.desc = version.desc;
		p.tool = version.tool;
		p.w = r.w;
		p.h = r.h;
		p.style = style;
		p.used = 0;
		p.pixels = make_picture( version, r.w, r.h, style );
		pictures.append( p );
		found = &pictures.back();
	}
	found->used = ++use_counter;
	display_array_wh( r.x, r.y, r.w, r.h, found->pixels );
}


void build_picture_t::clear()
{
	FOR(vector_tpl<picture_t>, const &p, pictures) {
		free( p.pixels );
	}
	pictures.clear();
}
