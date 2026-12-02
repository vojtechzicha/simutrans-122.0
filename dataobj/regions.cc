/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "regions.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../simworld.h"
#include "../simcity.h"
#include "../simdebug.h"
#include "../boden/grund.h"
#include "../obj/gebaeude.h"
#include "../utils/cbuffer_t.h"
#include "loadsave.h"
#include "translator.h"
#include "../simmesg.h"
#include "../simcolor.h"
#include "../display/simgraph.h"


vector_tpl<region_t> region_manager_t::regions;
vector_tpl<plainstring> region_manager_t::level_names;
vector_tpl<region_manager_t::ring_t*> region_manager_t::legacy_rings;
uint8 *region_manager_t::raster = NULL;
uint16 region_manager_t::leaf_ids[256];
sint16 region_manager_t::raster_w = 0;
sint16 region_manager_t::raster_h = 0;
uint32 region_manager_t::change_count = 0;
uint32 region_manager_t::land_count = 0;
uint8 *region_manager_t::snapshot = NULL;
uint16 region_manager_t::snapshot_ids[256];
vector_tpl<region_manager_t::change_t> region_manager_t::last_stroke;
uint16 region_manager_t::last_stroke_ids[256];


void region_manager_t::get_outline_tiles( const vector_tpl<koord> &corners, vector_tpl<koord> &tiles )
{
	tiles.clear();
	const uint32 n = corners.get_count();
	if(  n < 3  ) {
		return;
	}
	sint32 y0 = corners[0].y, y1 = corners[0].y;
	FOR( vector_tpl<koord>, const &c, corners ) {
		y0 = min( y0, (sint32)c.y );
		y1 = max( y1, (sint32)c.y );
	}
	vector_tpl<sint32> xs;
	for(  sint32 y = max( y0, (sint32)0 );  y < y1;  y++  ) {
		// even-odd crossings of the row's centre line (as rasterize)
		xs.clear();
		const sint32 cy2 = 2 * y + 1;
		for(  uint32 j = 0;  j < n;  j++  ) {
			koord p = corners[j], q = corners[ (j + 1) % n ];
			if(  p.y == q.y  ) {
				continue;
			}
			if(  p.y > q.y  ) {
				const koord t = p;
				p = q;
				q = t;
			}
			if(  cy2 < 2 * p.y  ||  cy2 >= 2 * q.y  ) {
				continue;
			}
			const sint64 num = (sint64)(2 * q.x - 2 * p.x) * (cy2 - 2 * p.y);
			const sint32 x2 = 2 * p.x + (sint32)( num / (2 * q.y - 2 * p.y) );
			uint32 i = xs.get_count();
			xs.append( x2 );
			while(  i > 0  &&  xs[i - 1] > x2  ) {
				xs[i] = xs[i - 1];
				i--;
			}
			xs[i] = x2;
		}
		for(  uint32 i = 0;  i + 1 < xs.get_count();  i += 2  ) {
			sint32 from = xs[i] <= 0 ? 0 : xs[i] / 2;
			if(  2 * from + 1 < xs[i]  ) {
				from++;
			}
			for(  sint32 x = from;  2 * x + 1 < xs[i + 1];  x++  ) {
				tiles.append( koord( (sint16)x, (sint16)y ) );
			}
		}
	}
}


void region_manager_t::compute_depths()
{
	for(  uint32 i = 1;  i < regions.get_count();  i++  ) {
		uint8 d = 1;
		uint16 p = regions[i].parent;
		while(  p != 0  &&  p < regions.get_count()  &&  d < MAX_DEPTH  ) {
			d++;
			p = regions[p].parent;
		}
		regions[i].depth = d;
	}
	change_count++;
}


uint8 region_manager_t::get_max_depth()
{
	uint8 d = 0;
	for(  uint32 i = 1;  i < regions.get_count();  i++  ) {
		if(  !regions[i].removed  ) {
			d = max( d, regions[i].depth );
		}
	}
	return d;
}


const char *region_manager_t::get_level_name( uint8 depth )
{
	return depth >= 1  &&  depth <= level_names.get_count()  &&  level_names[depth - 1].c_str() ? level_names[depth - 1].c_str() : "";
}


void region_manager_t::set_level_name( uint8 depth, const char *name )
{
	if(  depth < 1  ||  depth > MAX_DEPTH  ) {
		return;
	}
	while(  level_names.get_count() < depth  ) {
		level_names.append( plainstring() );
	}
	level_names[depth - 1] = name;
	change_count++;
}


uint16 region_manager_t::get_ancestor( uint16 id, uint8 depth )
{
	while(  id != 0  &&  get_depth( id ) > depth  ) {
		id = regions[id].parent;
	}
	return get_depth( id ) == depth ? id : 0;
}


uint8 region_manager_t::get_path( uint16 id, uint16 path[MAX_DEPTH] )
{
	const uint8 d = get_depth( id );
	for(  int i = d - 1;  i >= 0  &&  id != 0;  i--  ) {
		path[i] = id;
		id = regions[id].parent;
	}
	return d;
}


void region_manager_t::append_path( cbuffer_t &buf, uint16 id, const char *separator )
{
	uint16 path[MAX_DEPTH];
	const uint8 d = get_path( id, path );
	for(  uint8 i = 0;  i < d;  i++  ) {
		if(  i > 0  ) {
			buf.append( separator );
		}
		buf.append( regions[path[i]].name.c_str() );
	}
}


uint16 region_manager_t::find( const char *name, uint16 parent )
{
	for(  uint32 i = 1;  i < regions.get_count();  i++  ) {
		if(  !regions[i].removed  &&  regions[i].name.c_str()  &&  !strcmp( regions[i].name.c_str(), name )  &&  (parent == 0xFFFF  ||  regions[i].parent == parent)  ) {
			return (uint16)i;
		}
	}
	return 0;
}


uint16 region_manager_t::find_path( const char *path )
{
	// names from the top, separated by tabs
	uint16 parent = 0;
	const char *p = path;
	while(  *p  ) {
		const char *end = strchr( p, '\t' );
		const size_t len = end ? (size_t)(end - p) : strlen( p );
		uint16 found = 0;
		for(  uint32 i = 1;  i < regions.get_count()  &&  !found;  i++  ) {
			const char *n = regions[i].name.c_str();
			if(  !regions[i].removed  &&  regions[i].parent == parent  &&  n  &&  strlen( n ) == len  &&  !strncmp( n, p, len )  ) {
				found = (uint16)i;
			}
		}
		if(  !found  ) {
			return 0;
		}
		parent = found;
		p = end ? end + 1 : p + len;
	}
	return parent;
}


void region_manager_t::get_children( uint16 id, vector_tpl<uint16> &children )
{
	children.clear();
	for(  uint32 i = 1;  i < regions.get_count();  i++  ) {
		if(  !regions[i].removed  &&  regions[i].parent == id  ) {
			children.append( (uint16)i );
		}
	}
}


bool region_manager_t::has_children( uint16 id )
{
	for(  uint32 i = 1;  i < regions.get_count();  i++  ) {
		if(  !regions[i].removed  &&  regions[i].parent == id  ) {
			return true;
		}
	}
	return false;
}


uint32 region_manager_t::count_tiles( uint16 id )
{
	if(  !raster  ||  !get( id )  ) {
		return 0;
	}
	bool in[256];
	for(  int i = 0;  i < 256;  i++  ) {
		uint16 r = leaf_ids[i];
		while(  r  &&  r != id  ) {
			r = get_parent( r );
		}
		in[i] = i > 0  &&  r == id;
	}
	uint32 n = 0;
	const sint32 size = (sint32)raster_w * raster_h;
	for(  sint32 i = 0;  i < size;  i++  ) {
		n += in[ raster[i] ];
	}
	return n;
}


uint8 region_manager_t::index_of_land( uint16 id )
{
	if(  id == 0  ) {
		return 0;
	}
	for(  int i = 1;  i < 256;  i++  ) {
		if(  leaf_ids[i] == id  ) {
			return (uint8)i;
		}
	}
	return 0;
}


uint8 region_manager_t::make_index( uint16 id )
{
	const uint8 have = index_of_land( id );
	if(  have  ) {
		return have;
	}
	for(  int i = 1;  i <= MAX_LAND_REGIONS;  i++  ) {
		if(  leaf_ids[i] == 0  ) {
			leaf_ids[i] = id;
			return (uint8)i;
		}
	}
	return 0;
}


void region_manager_t::rename( uint16 id, const char *name )
{
	if(  get( id )  &&  name  &&  *name  ) {
		regions[id].name = name;
		change_count++;
	}
}


void region_manager_t::set_code( uint16 id, const char *code )
{
	if(  get( id )  ) {
		regions[id].code = code;
		change_count++;
	}
}


void region_manager_t::ensure_raster()
{
	if(  raster  ) {
		return;
	}
	raster_w = world()->get_size().x;
	raster_h = world()->get_size().y;
	raster = new uint8[ (sint32)raster_w * raster_h ];
	memset( raster, 0, (size_t)raster_w * raster_h );
	memset( leaf_ids, 0, sizeof(leaf_ids) );
	land_count++;
}


const char *region_manager_t::add_region( const char *name, uint16 parent, const char *code, uint16 &new_id )
{
	new_id = 0;
	if(  parent  &&  !get( parent )  ) {
		return "";
	}
	ensure_raster();
	if(  parent  &&  get_depth( parent ) >= MAX_DEPTH  ) {
		return "Regions go at most 8 levels deep.";
	}
	const bool inherits = parent  &&  !has_children( parent )  &&  owns_land( parent );
	region_t r;
	r.parent = parent;
	r.name = name;
	r.code = code ? code : "";
	r.label = inherits ? regions[parent].label : koord::invalid;
	regions.append( r );
	new_id = (uint16)(regions.get_count() - 1);
	if(  inherits  ) {
		// the first sub-region of a region with land takes all of it (only bottom regions own land)
		leaf_ids[ index_of_land( parent ) ] = new_id;
		last_stroke.clear();
	}
	compute_depths();
	return NULL;
}


/// the levels below @p id, itself counted
static uint8 subtree_height( uint16 id, const vector_tpl<region_t> &regions )
{
	uint8 h = 1;
	for(  uint32 i = 1;  i < regions.get_count();  i++  ) {
		if(  !regions[i].removed  &&  regions[i].parent == id  ) {
			h = max( h, (uint8)(1 + subtree_height( (uint16)i, regions )) );
		}
	}
	return h;
}


const char *region_manager_t::move_region( uint16 id, uint16 new_parent )
{
	if(  !get( id )  ||  (new_parent  &&  !get( new_parent ))  ) {
		return "";
	}
	if(  regions[id].parent == new_parent  ) {
		return NULL;
	}
	for(  uint16 p = new_parent;  p != 0;  p = regions[p].parent  ) {
		if(  p == id  ) {
			return "A region cannot go under itself or its own sub-region.";
		}
	}
	if(  new_parent  &&  is_bottom( new_parent )  &&  owns_land( new_parent )  ) {
		return "That region owns land: give it a sub-region first, then move this one under it.";
	}
	if(  (new_parent ? get_depth( new_parent ) : 0) + subtree_height( id, regions ) > MAX_DEPTH  ) {
		return "Regions go at most 8 levels deep.";
	}
	regions[id].parent = new_parent;
	compute_depths();
	return NULL;
}


const char *region_manager_t::merge_region( uint16 id, uint16 target )
{
	if(  !get( id )  ||  !get( target )  ||  id == target  ) {
		return "";
	}
	for(  uint16 p = target;  p != 0;  p = regions[p].parent  ) {
		if(  p == id  ) {
			return "A region cannot be merged into its own sub-region.";
		}
	}
	if(  is_bottom( id )  ) {
		if(  !is_bottom( target )  ) {
			return "That region has sub-regions: merge into one of them.";
		}
		const uint8 from = index_of_land( id );
		if(  from  ) {
			const uint8 to = index_of_land( target );
			if(  !to  ) {
				leaf_ids[from] = target;
			}
			else {
				const sint32 n = (sint32)raster_w * raster_h;
				for(  sint32 i = 0;  i < n;  i++  ) {
					if(  raster[i] == from  ) {
						raster[i] = to;
					}
				}
				leaf_ids[from] = 0;
			}
		}
	}
	else {
		if(  is_bottom( target )  &&  owns_land( target )  ) {
			return "That region owns land: its sub-regions cannot go under it.";
		}
		if(  get_depth( target ) + subtree_height( id, regions ) - 1 > MAX_DEPTH  ) {
			return "Regions go at most 8 levels deep.";
		}
		vector_tpl<uint16> children;
		get_children( id, children );
		FOR( vector_tpl<uint16>, const c, children ) {
			regions[c].parent = target;
		}
	}
	regions[id].removed = true;
	last_stroke.clear();
	land_count++;
	compute_depths();
	return NULL;
}


void region_manager_t::begin_stroke()
{
	last_stroke.clear();
	memcpy( last_stroke_ids, leaf_ids, sizeof(leaf_ids) );
}


const char *region_manager_t::paint( const vector_tpl<koord> &tiles, uint16 id, bool only_free, bool stroke, uint32 *painted )
{
	if(  painted  ) {
		*painted = 0;
	}
	if(  !raster  ) {
		return "";
	}
	if(  !is_bottom( id )  ) {
		return "Only a region without sub-regions owns land: pick the bottom region.";
	}
	const uint8 idx = make_index( id );
	if(  !idx  ) {
		return "255 regions own land already.";
	}
	uint32 n = 0;
	FOR( vector_tpl<koord>, const &k, tiles ) {
		if(  k.x < 0  ||  k.y < 0  ||  k.x >= raster_w  ||  k.y >= raster_h  ) {
			continue;
		}
		const uint32 off = k.x + (uint32)k.y * raster_w;
		const uint8 old = raster[off];
		if(  old == idx  ||  (only_free  &&  old != 0)  ) {
			continue;
		}
		if(  stroke  ) {
			change_t c = { off, old };
			last_stroke.append( c );
		}
		raster[off] = idx;
		n++;
	}
	if(  painted  ) {
		*painted = n;
	}
	land_count++;
	return NULL;
}


void region_manager_t::give_back( const vector_tpl<koord> &tiles, uint32 *changed )
{
	uint32 n = 0;
	if(  raster  &&  snapshot  ) {
		FOR( vector_tpl<koord>, const &k, tiles ) {
			if(  k.x < 0  ||  k.y < 0  ||  k.x >= raster_w  ||  k.y >= raster_h  ) {
				continue;
			}
			const uint32 off = k.x + (uint32)k.y * raster_w;
			const uint16 was = snapshot_ids[ snapshot[off] ];
			if(  was  &&  !is_bottom( was )  ) {
				continue;   // its old owner was merged or got sub-regions since: the tile stays as it is
			}
			const uint8 idx = was ? make_index( was ) : 0;
			if(  raster[off] == idx  ||  (was  &&  !idx)  ) {
				continue;
			}
			change_t c = { off, raster[off] };
			last_stroke.append( c );
			raster[off] = idx;
			n++;
		}
		land_count++;
	}
	if(  changed  ) {
		*changed = n;
	}
}


void region_manager_t::undo_stroke()
{
	for(  sint32 i = (sint32)last_stroke.get_count() - 1;  i >= 0;  i--  ) {
		raster[ last_stroke[i].offset ] = last_stroke[i].old_index;
	}
	last_stroke.clear();
	land_count++;
}


void region_manager_t::take_snapshot()
{
	if(  snapshot  ||  !raster  ) {
		return;
	}
	snapshot = new uint8[ (sint32)raster_w * raster_h ];
	memcpy( snapshot, raster, (size_t)raster_w * raster_h );
	memcpy( snapshot_ids, leaf_ids, sizeof(leaf_ids) );
}


void region_manager_t::drop_snapshot()
{
	delete [] snapshot;
	snapshot = NULL;
	land_count++;
}


void region_manager_t::get_town_ground( const stadt_t *town, vector_tpl<koord> &tiles )
{
	tiles.clear();
	karte_t *welt = world();
	const koord lo = town->get_linksoben() - koord( 3, 3 ), ur = town->get_rechtsunten() + koord( 3, 3 );
	for(  sint16 y = lo.y;  y <= ur.y;  y++  ) {
		for(  sint16 x = lo.x;  x <= ur.x;  x++  ) {
			bool near_own = false, other = false;
			for(  int dy = -2;  dy <= 2  &&  !other;  dy++  ) {
				for(  int dx = -2;  dx <= 2;  dx++  ) {
					const grund_t *gr = welt->lookup_kartenboden( koord( x + dx, y + dy ) );
					const gebaeude_t *gb = gr ? gr->find<gebaeude_t>() : NULL;
					if(  !gb  ||  !gb->get_stadt()  ||  gb->is_village_hall()  ) {
						continue;
					}
					if(  gb->get_stadt() == town  ) {
						near_own = true;
					}
					else if(  dx == 0  &&  dy == 0  ) {
						other = true;   // another town's building stays where it is
						break;
					}
				}
			}
			if(  near_own  &&  !other  ) {
				tiles.append( koord( x, y ) );
			}
		}
	}
	// the town hall's tile in any case (a town hall standing alone)
	tiles.append_unique( town->get_pos() );
}


const char *region_manager_t::move_town( stadt_t *town, uint16 id, bool stroke )
{
	if(  !town  ) {
		return "";
	}
	vector_tpl<koord> ground;
	get_town_ground( town, ground );
	return paint( ground, id, false, stroke );
}


bool region_manager_t::assign_cities( karte_t *welt )
{
	bool changed = false;
	FOR( weighted_vector_tpl<stadt_t*>, const s, welt->get_cities() ) {
		const uint16 r = get_at( s->get_pos() );
		if(  r != s->get_region()  ) {
			s->set_region( r );
			changed = true;
		}
	}
	if(  changed  ) {
		refresh_cities( welt );
	}
	return changed;
}


void region_manager_t::refresh_cities( karte_t *welt )
{
	change_count++;
	FOR( weighted_vector_tpl<stadt_t*>, const s, welt->get_cities() ) {
		s->recalc_target_cities();
	}
}


void region_manager_t::place_missing_labels()
{
	if(  !raster  ) {
		return;
	}
	bool any = false;
	for(  uint32 i = 1;  i < regions.get_count();  i++  ) {
		any |= !regions[i].removed  &&  regions[i].label == koord::invalid;
	}
	if(  !any  ) {
		return;
	}
	// the centre of each land index's tiles, summed up the tree
	sint64 sx[256] = { 0 }, sy[256] = { 0 }, n[256] = { 0 };
	koord first[256];
	for(  int i = 0;  i < 256;  i++  ) {
		first[i] = koord::invalid;
	}
	for(  sint32 y = 0;  y < raster_h;  y++  ) {
		const uint8 *row = raster + y * (sint32)raster_w;
		for(  sint32 x = 0;  x < raster_w;  x++  ) {
			const uint8 idx = row[x];
			if(  idx  ) {
				sx[idx] += x;
				sy[idx] += y;
				if(  n[idx]++ == 0  ) {
					first[idx] = koord( (sint16)x, (sint16)y );
				}
			}
		}
	}
	for(  uint32 id = 1;  id < regions.get_count();  id++  ) {
		region_t &r = regions[id];
		if(  r.removed  ||  r.label != koord::invalid  ) {
			continue;
		}
		sint64 tx = 0, ty = 0, tn = 0;
		koord any_tile = koord::invalid;
		for(  int i = 1;  i < 256;  i++  ) {
			uint16 a = leaf_ids[i];
			while(  a  &&  a != id  ) {
				a = get_parent( a );
			}
			if(  a == id  &&  n[i]  ) {
				tx += sx[i];
				ty += sy[i];
				tn += n[i];
				any_tile = first[i];
			}
		}
		if(  tn == 0  ) {
			continue;
		}
		// the centre if it lies in the region, else the nearest tile of it around the centre, else any of its tiles
		const koord c( (sint16)(tx / tn), (sint16)(ty / tn) );
		koord found = koord::invalid;
		for(  sint16 rad = 0;  rad <= 64  &&  found == koord::invalid;  rad++  ) {
			for(  sint16 dy = -rad;  dy <= rad  &&  found == koord::invalid;  dy++  ) {
				for(  sint16 dx = -rad;  dx <= rad;  dx++  ) {
					if(  max( abs( dx ), abs( dy ) ) == rad  &&  get_at( c + koord( dx, dy ), r.depth ) == id  ) {
						found = c + koord( dx, dy );
						break;
					}
				}
			}
		}
		r.label = found != koord::invalid ? found : any_tile;
	}
}


void region_manager_t::after_change( karte_t *welt )
{
	// the towns follow their town hall's tile; a town that changed region says so (a stroke may cross a town hall)
	FOR( weighted_vector_tpl<stadt_t*>, const s, welt->get_cities() ) {
		const uint16 r = get_at( s->get_pos() );
		if(  r != s->get_region()  ) {
			s->set_region( r );
			cbuffer_t buf;
			if(  r  ) {
				buf.printf( translator::translate( "%s now belongs to %s." ), s->get_name(), get_name( r ) );
			}
			else {
				buf.printf( translator::translate( "%s now belongs to no region." ), s->get_name() );
			}
			welt->get_message()->add_message( buf, s->get_pos(), message_t::city, color_idx_to_rgb( COL_ORANGE ) );
		}
	}
	// every town's rings: the tree may have changed too (a region moved or merged), not only a town's region
	refresh_cities( welt );
	place_missing_labels();
	stadt_t::refresh_village_texts();
	change_count++;
	land_count++;
	welt->set_dirty();
}


void region_manager_t::clear()
{
	regions.clear();
	level_names.clear();
	clear_ptr_vector( legacy_rings );
	delete [] raster;
	raster = NULL;
	raster_w = raster_h = 0;
	memset( leaf_ids, 0, sizeof(leaf_ids) );
	delete [] snapshot;
	snapshot = NULL;
	last_stroke.clear();
	change_count++;
	land_count++;
}


void region_manager_t::rdwr( loadsave_t *file )
{
	xml_tag_t t( file, "regions_t" );
	if(  file->is_loading()  ) {
		clear();
	}

	uint8 levels = (uint8)level_names.get_count();
	file->rdwr_byte( levels );
	for(  uint8 i = 0;  i < levels;  i++  ) {
		if(  file->is_loading()  ) {
			level_names.append( plainstring() );
		}
		file->rdwr_str( level_names[i] );
	}

	uint16 count = (uint16)regions.get_count();
	file->rdwr_short( count );
	for(  uint16 i = 0;  i < count;  i++  ) {
		if(  file->is_loading()  ) {
			regions.append( region_t() );
		}
		region_t &r = regions[i];
		file->rdwr_short( r.parent );
		file->rdwr_str( r.name );
		file->rdwr_str( r.code );
		r.label.rdwr( file );
		if(  file->is_version_atleast(122, 22)  ) {
			file->rdwr_bool( r.removed );
		}
	}
	if(  file->is_loading()  ) {
		compute_depths();
	}

	if(  file->is_version_atleast(122, 22)  ) {
		// the land: per row, runs of (region id, length)
		sint16 w = raster_w, h = raster_h;
		file->rdwr_short( w );
		file->rdwr_short( h );
		if(  file->is_loading()  ) {
			raster_w = w;
			raster_h = h;
			raster = w > 0  &&  h > 0 ? new uint8[ (sint32)w * h ] : NULL;
			if(  raster  ) {
				memset( raster, 0, (size_t)w * h );
			}
		}
		for(  sint32 y = 0;  y < h;  y++  ) {
			if(  file->is_saving()  ) {
				const uint8 *row = raster + y * (sint32)w;
				vector_tpl<uint16> ids, lens;
				for(  sint32 x = 0;  x < w;  ) {
					sint32 e = x;
					while(  e < w  &&  row[e] == row[x]  ) {
						e++;
					}
					ids.append( leaf_ids[ row[x] ] );
					lens.append( (uint16)(e - x) );
					x = e;
				}
				uint16 runs = (uint16)ids.get_count();
				file->rdwr_short( runs );
				for(  uint16 i = 0;  i < runs;  i++  ) {
					file->rdwr_short( ids[i] );
					file->rdwr_short( lens[i] );
				}
			}
			else {
				uint16 runs = 0;
				file->rdwr_short( runs );
				sint32 x = 0;
				for(  uint16 i = 0;  i < runs;  i++  ) {
					uint16 id = 0, len = 0;
					file->rdwr_short( id );
					file->rdwr_short( len );
					const uint8 idx = id  &&  id < regions.get_count() ? make_index( id ) : 0;
					for(  uint16 j = 0;  j < len  &&  x < w;  j++  ) {
						raster[ y * (sint32)w + x++ ] = idx;
					}
				}
			}
		}
	}
	else {
		// 122.19 to 122.21: the land as outlines; saved as such, each run of a row is a rectangle
		if(  file->is_saving()  ) {
			uint32 ring_count = 0;
			for(  sint32 pass = 0;  pass < 2;  pass++  ) {
				if(  pass == 1  ) {
					file->rdwr_long( ring_count );
				}
				for(  sint32 y = 0;  y < raster_h;  y++  ) {
					const uint8 *row = raster + y * (sint32)raster_w;
					for(  sint32 x = 0;  x < raster_w;  ) {
						sint32 e = x;
						while(  e < raster_w  &&  row[e] == row[x]  ) {
							e++;
						}
						if(  row[x]  &&  leaf_ids[ row[x] ]  ) {
							if(  pass == 0  ) {
								ring_count++;
							}
							else {
								uint16 id = leaf_ids[ row[x] ];
								uint32 n = 4;
								file->rdwr_short( id );
								file->rdwr_long( n );
								const sint16 xs[4] = { (sint16)x, (sint16)e, (sint16)e, (sint16)x };
								const sint16 ys[4] = { (sint16)y, (sint16)y, (sint16)(y + 1), (sint16)(y + 1) };
								for(  int j = 0;  j < 4;  j++  ) {
									sint16 px = xs[j], py = ys[j];
									file->rdwr_short( px );
									file->rdwr_short( py );
								}
							}
						}
						x = e;
					}
				}
			}
			return;
		}
		uint32 ring_count = 0;
		file->rdwr_long( ring_count );
		for(  uint32 i = 0;  i < ring_count;  i++  ) {
			ring_t *ring = new ring_t();
			legacy_rings.append( ring );
			file->rdwr_short( ring->region );
			uint32 n = 0;
			file->rdwr_long( n );
			ring->points.resize( n );
			for(  uint32 j = 0;  j < n;  j++  ) {
				koord k;
				file->rdwr_short( k.x );
				file->rdwr_short( k.y );
				ring->points.append( k );
			}
		}
	}
}


void region_manager_t::finish_load( sint16 w, sint16 h )
{
	if(  !legacy_rings.empty()  ) {
		rasterize( legacy_rings, w, h );
		clear_ptr_vector( legacy_rings );
	}
	else if(  raster  &&  (raster_w != w  ||  raster_h != h)  ) {
		resize( w, h );
	}
	change_count++;
	land_count++;
}


void region_manager_t::migrate_towns( karte_t *welt )
{
	uint32 moved = 0;
	FOR( weighted_vector_tpl<stadt_t*>, const s, welt->get_cities() ) {
		const uint16 saved = s->get_region();
		if(  s->get_region_source() != FROM_MAP  &&  saved  &&  is_bottom( saved )  &&  get_at( s->get_pos() ) != saved  ) {
			cbuffer_t from, to;
			append_path( from, get_at( s->get_pos() ), "/" );
			append_path( to, saved, "/" );
			dbg->message( "region_manager_t::migrate_towns()", "%s: its ground moves from %s to %s", s->get_name(), from.get_str(), to.get_str() );
			move_town( s, saved, false );
			moved++;
		}
	}
	if(  moved  ) {
		dbg->message( "region_manager_t::migrate_towns()", "%u towns stood outside their region: their ground joined it", moved );
	}
	assign_cities( welt );
}


void region_manager_t::rotate90( sint16 old_h )
{
	for(  uint32 i = 1;  i < regions.get_count();  i++  ) {
		if(  regions[i].label != koord::invalid  ) {
			regions[i].label.rotate90( old_h - 1 );
		}
	}
	// a tile (x, y) goes to (old_h - 1 - y, x): the new width is the old height
	uint8 *grids[2] = { raster, snapshot };
	const sint16 ow = raster_w, oh = raster_h;
	for(  int g = 0;  g < 2;  g++  ) {
		if(  !grids[g]  ) {
			continue;
		}
		uint8 *turned = new uint8[ (sint32)ow * oh ];
		for(  sint32 y = 0;  y < oh;  y++  ) {
			for(  sint32 x = 0;  x < ow;  x++  ) {
				turned[ (oh - 1 - y) + x * (sint32)oh ] = grids[g][ x + y * (sint32)ow ];
			}
		}
		delete [] grids[g];
		if(  g == 0  ) {
			raster = turned;
		}
		else {
			snapshot = turned;
		}
	}
	if(  raster  ) {
		raster_w = oh;
		raster_h = ow;
	}
	last_stroke.clear();
	change_count++;
	land_count++;
}


void region_manager_t::resize( sint16 w, sint16 h )
{
	if(  !raster  ) {
		return;
	}
	uint8 *grown = new uint8[ (sint32)w * h ];
	memset( grown, 0, (size_t)w * h );
	for(  sint32 y = 0;  y < min( h, raster_h );  y++  ) {
		memcpy( grown + y * (sint32)w, raster + y * (sint32)raster_w, min( w, raster_w ) );
	}
	delete [] raster;
	raster = grown;
	raster_w = w;
	raster_h = h;
	drop_snapshot();
	last_stroke.clear();
	change_count++;
	land_count++;
}


void region_manager_t::rasterize( const vector_tpl<ring_t*> &rings, sint16 w, sint16 h )
{
	delete [] raster;
	raster = NULL;
	raster_w = raster_h = 0;
	memset( leaf_ids, 0, sizeof(leaf_ids) );
	change_count++;
	land_count++;
	if(  rings.empty()  ||  w <= 0  ||  h <= 0  ) {
		return;
	}
	raster_w = w;
	raster_h = h;
	raster = new uint8[ (sint32)w * h ];
	memset( raster, 0, (size_t)w * h );

	// even-odd per region: the crossings of the region's edges with each row's centre line (y + 0.5), collected per
	// row, sorted, enclose the region's tiles in pairs. An edge is stored from its upper end, so the two regions
	// sharing it (which run it in opposite directions) compute the very same crossings and no tile falls between them.
	struct crossing_t { sint32 x2; uint8 index; };
	vector_tpl<crossing_t> *rows = new vector_tpl<crossing_t>[h];
	FOR( vector_tpl<ring_t*>, const ring, rings ) {
		const uint8 idx = make_index( ring->region );
		if(  idx == 0  ) {
			dbg->error( "region_manager_t::rasterize()", "more than %d regions with land: %s left out", MAX_LAND_REGIONS, get_name( ring->region ) );
			continue;
		}
		const uint32 n = ring->points.get_count();
		for(  uint32 j = 0;  j < n;  j++  ) {
			koord p = ring->points[j];
			koord q = ring->points[ (j + 1) % n ];
			if(  p.y == q.y  ) {
				continue;
			}
			if(  p.y > q.y  ) {
				const koord t = p;
				p = q;
				q = t;
			}
			// rows whose centre 2y + 1 lies in [2 p.y, 2 q.y)
			for(  sint32 y = max( (sint32)p.y, (sint32)0 );  y < q.y  &&  y < h;  y++  ) {
				const sint32 cy2 = 2 * y + 1;
				const sint64 num = (sint64)(2 * q.x - 2 * p.x) * (cy2 - 2 * p.y);
				crossing_t c;
				c.x2 = 2 * p.x + (sint32)( num / (2 * q.y - 2 * p.y) );
				c.index = idx;
				rows[y].append( c );
			}
		}
	}
	for(  sint32 y = 0;  y < h;  y++  ) {
		vector_tpl<crossing_t> &xs = rows[y];
		// insertion sort by region, then x
		for(  uint32 i = 1;  i < xs.get_count();  i++  ) {
			const crossing_t v = xs[i];
			uint32 j = i;
			while(  j > 0  &&  (xs[j - 1].index > v.index  ||  (xs[j - 1].index == v.index  &&  xs[j - 1].x2 > v.x2))  ) {
				xs[j] = xs[j - 1];
				j--;
			}
			xs[j] = v;
		}
		uint8 *row = raster + y * (sint32)w;
		for(  uint32 i = 0;  i + 1 < xs.get_count();  ) {
			if(  xs[i + 1].index != xs[i].index  ) {
				i++;   // an odd crossing (a broken ring): skip it
				continue;
			}
			// tiles whose centre 2x + 1 lies in [xs[i], xs[i+1])
			sint32 from = xs[i].x2 <= 0 ? 0 : xs[i].x2 / 2;
			if(  2 * from + 1 < xs[i].x2  ) {
				from++;
			}
			for(  sint32 x = from;  x < w  &&  2 * x + 1 < xs[i + 1].x2;  x++  ) {
				row[x] = xs[i].index;
			}
			i += 2;
		}
		xs.clear();
	}
	delete [] rows;
}


/// splits a line at tabs (in place)
static uint32 split_tabs( char *line, char *fields[], uint32 max_fields )
{
	uint32 n = 0;
	char *p = line;
	while(  n < max_fields  ) {
		fields[n++] = p;
		char *tab = strchr( p, '\t' );
		if(  !tab  ) {
			break;
		}
		*tab = 0;
		p = tab + 1;
	}
	return n;
}


const char *region_manager_t::import_file( karte_t *welt, const char *path, const char *report_path )
{
	FILE *f = fopen( path, "r" );
	if(  !f  ) {
		return "cannot open the regions file";
	}
	vector_tpl<region_t> new_regions;
	vector_tpl<plainstring> new_levels;
	vector_tpl<ring_t*> new_rings;
	struct city_entry_t { koord pos; uint16 id; };
	vector_tpl<city_entry_t> city_lines;
	new_regions.append( region_t() );

	static char line[1 << 20];
	static char err[256];
	int line_nr = 0;
	const char *error = NULL;
	while(  !error  &&  fgets( line, sizeof(line), f )  ) {
		line_nr++;
		size_t len = strlen( line );
		while(  len > 0  &&  (line[len - 1] == '\n'  ||  line[len - 1] == '\r')  ) {
			line[--len] = 0;
		}
		if(  len == 0  ||  line[0] == '#'  ) {
			continue;
		}
		char *fields[8];
		const uint32 n = split_tabs( line, fields, 8 );
		if(  !strcmp( fields[0], "level" )  &&  n >= 3  ) {
			const int d = atoi( fields[1] );
			if(  d < 1  ||  d > MAX_DEPTH  ) {
				sprintf( err, "line %d: level %d out of range", line_nr, d );
				error = err;
				break;
			}
			while(  new_levels.get_count() < (uint32)d  ) {
				new_levels.append( plainstring() );
			}
			new_levels[d - 1] = fields[2];
		}
		else if(  !strcmp( fields[0], "region" )  &&  n >= 7  ) {
			const int id = atoi( fields[1] );
			const int parent = atoi( fields[2] );
			if(  id != (int)new_regions.get_count()  ||  parent < 0  ||  parent >= id  ) {
				sprintf( err, "line %d: region ids must count up from 1 and parents come first", line_nr );
				error = err;
				break;
			}
			region_t r;
			r.parent = (uint16)parent;
			r.code = strcmp( fields[3], "-" ) ? fields[3] : "";
			r.label = strcmp( fields[4], "-" ) ? koord( atoi( fields[4] ), atoi( fields[5] ) ) : koord::invalid;
			r.name = fields[6];
			new_regions.append( r );
		}
		else if(  !strcmp( fields[0], "ring" )  &&  n >= 3  ) {
			ring_t *ring = new ring_t();
			new_rings.append( ring );
			ring->region = (uint16)atoi( fields[1] );
			if(  ring->region == 0  ||  ring->region >= new_regions.get_count()  ) {
				sprintf( err, "line %d: ring of an unknown region", line_nr );
				error = err;
				break;
			}
			// the points are separated by spaces (and maybe by further tabs)
			for(  uint32 k = 2;  k < n;  k++  ) {
				char *p = fields[k];
				while(  *p  ) {
					while(  *p == ' '  ) {
						p++;
					}
					if(  !*p  ) {
						break;
					}
					char *end;
					const long x = strtol( p, &end, 10 );
					if(  *end != ','  ) {
						break;
					}
					const long y = strtol( end + 1, &end, 10 );
					ring->points.append( koord( (sint16)x, (sint16)y ) );
					p = end;
				}
			}
			if(  ring->points.get_count() < 3  ) {
				new_rings.remove( ring );
				delete ring;
			}
		}
		else if(  !strcmp( fields[0], "city" )  &&  n >= 4  ) {
			city_entry_t c;
			c.pos = koord( atoi( fields[1] ), atoi( fields[2] ) );
			c.id = (uint16)atoi( fields[3] );
			city_lines.append( c );
		}
		else {
			sprintf( err, "line %d: unknown entry '%s'", line_nr, fields[0] );
			error = err;
		}
	}
	fclose( f );
	if(  error  ) {
		clear_ptr_vector( new_rings );
		return error;
	}

	clear();
	FOR( vector_tpl<region_t>, const &r, new_regions ) {
		regions.append( r );
	}
	FOR( vector_tpl<plainstring>, const &s, new_levels ) {
		level_names.append( s );
	}
	compute_depths();
	rasterize( new_rings, welt->get_size().x, welt->get_size().y );
	clear_ptr_vector( new_rings );

	// a city line puts the town's ground into its region (the town follows its town hall's tile from then on)
	FOR( vector_tpl<city_entry_t>, const &c, city_lines ) {
		FOR( weighted_vector_tpl<stadt_t*>, const s, welt->get_cities() ) {
			if(  s->get_pos() == c.pos  &&  get_at( c.pos ) != c.id  ) {
				move_town( s, c.id, false );
			}
		}
	}
	FOR( weighted_vector_tpl<stadt_t*>, const s, welt->get_cities() ) {
		s->set_region( 0 );
	}
	assign_cities( welt );
	refresh_cities( welt );
	// the okres codes of repeated village names
	stadt_t::refresh_village_texts();

	if(  report_path  ) {
		if(  FILE *r = fopen( report_path, "w" )  ) {
			fprintf( r, "city\tx\ty\tregion\n" );
			FOR( weighted_vector_tpl<stadt_t*>, const s, welt->get_cities() ) {
				cbuffer_t buf;
				append_path( buf, s->get_region(), "/" );
				fprintf( r, "%s\t%d\t%d\t%s\n", s->get_name(), s->get_pos().x, s->get_pos().y, buf.get_str() );
			}
			fclose( r );
		}
	}
	dbg->message( "region_manager_t::import_file()", "%u regions, %u levels, %u city lines from %s",
		regions.get_count() - 1, level_names.get_count(), city_lines.get_count(), path );
	return NULL;
}
