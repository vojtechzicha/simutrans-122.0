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
#include "../utils/cbuffer_t.h"
#include "../utils/simstring.h"
#include "loadsave.h"


vector_tpl<region_t> region_manager_t::regions;
vector_tpl<plainstring> region_manager_t::level_names;
vector_tpl<region_manager_t::ring_t*> region_manager_t::rings;
uint8 *region_manager_t::raster = NULL;
uint16 region_manager_t::leaf_ids[256];
sint16 region_manager_t::raster_w = 0;
sint16 region_manager_t::raster_h = 0;
uint32 region_manager_t::change_count = 0;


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
		d = max( d, regions[i].depth );
	}
	return d;
}


const char *region_manager_t::get_level_name( uint8 depth )
{
	return depth >= 1  &&  depth <= level_names.get_count()  &&  level_names[depth - 1].c_str() ? level_names[depth - 1].c_str() : "";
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
		if(  regions[i].name.c_str()  &&  !strcmp( regions[i].name.c_str(), name )  &&  (parent == 0xFFFF  ||  regions[i].parent == parent)  ) {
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
			if(  regions[i].parent == parent  &&  n  &&  strlen( n ) == len  &&  !strncmp( n, p, len )  ) {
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


void region_manager_t::rename( uint16 id, const char *name )
{
	if(  id > 0  &&  id < regions.get_count()  ) {
		regions[id].name = name;
		change_count++;
	}
}


void region_manager_t::set_code( uint16 id, const char *code )
{
	if(  id > 0  &&  id < regions.get_count()  ) {
		regions[id].code = code;
		change_count++;
	}
}


void region_manager_t::clear()
{
	regions.clear();
	level_names.clear();
	clear_ptr_vector( rings );
	delete [] raster;
	raster = NULL;
	raster_w = raster_h = 0;
	change_count++;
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
	}

	uint32 ring_count = rings.get_count();
	file->rdwr_long( ring_count );
	for(  uint32 i = 0;  i < ring_count;  i++  ) {
		if(  file->is_loading()  ) {
			rings.append( new ring_t() );
		}
		ring_t &ring = *rings[i];
		file->rdwr_short( ring.region );
		uint32 n = ring.points.get_count();
		file->rdwr_long( n );
		if(  file->is_loading()  ) {
			ring.points.resize( n );
		}
		for(  uint32 j = 0;  j < n;  j++  ) {
			koord k = file->is_loading() ? koord() : ring.points[j];
			file->rdwr_short( k.x );
			file->rdwr_short( k.y );
			if(  file->is_loading()  ) {
				ring.points.append( k );
			}
		}
	}

	if(  file->is_loading()  ) {
		compute_depths();
	}
}


void region_manager_t::rasterize( sint16 w, sint16 h )
{
	delete [] raster;
	raster = NULL;
	raster_w = raster_h = 0;
	change_count++;
	if(  rings.empty()  ||  w <= 0  ||  h <= 0  ) {
		return;
	}
	// a byte per tile: the index of its leaf region (39 M tiles on the owner's map)
	vector_tpl<uint16> ids;
	FOR( vector_tpl<ring_t*>, const ring, rings ) {
		ids.append_unique( ring->region );
	}
	if(  ids.get_count() > 255  ) {
		dbg->error( "region_manager_t::rasterize()", "%u regions with territory, only the first 255 are drawn", ids.get_count() );
	}
	memset( leaf_ids, 0, sizeof(leaf_ids) );
	for(  uint32 i = 0;  i < ids.get_count()  &&  i < 255;  i++  ) {
		leaf_ids[i + 1] = ids[i];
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
		const sint32 idx = ids.index_of( ring->region ) + 1;
		if(  idx <= 0  ||  idx > 255  ) {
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
				c.index = (uint8)idx;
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


void region_manager_t::rotate90( sint16 old_h )
{
	// a tile (x, y) goes to (old_h - 1 - y, x), so a tile corner (x, y) goes to (old_h - y, x)
	FOR( vector_tpl<ring_t*>, const ring, rings ) {
		FOR( vector_tpl<koord>, &p, ring->points ) {
			p = koord( old_h - p.y, p.x );
		}
	}
	for(  uint32 i = 1;  i < regions.get_count();  i++  ) {
		if(  regions[i].label != koord::invalid  ) {
			regions[i].label.rotate90( old_h - 1 );
		}
	}
	// the raster is rebuilt by the caller for the new size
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
	vector_tpl<city_entry_t> by_hand;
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
			by_hand.append( c );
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

	// the regions the owner chose in town windows, by their path, to find them in the new tree
	vector_tpl<stadt_t*> user_towns;
	vector_tpl<plainstring> user_paths;
	FOR( weighted_vector_tpl<stadt_t*>, const s, welt->get_cities() ) {
		if(  s->get_region_source() == FROM_USER  &&  s->get_region()  ) {
			cbuffer_t buf;
			append_path( buf, s->get_region(), "\t" );
			user_towns.append( s );
			user_paths.append( plainstring( buf.get_str() ) );
		}
	}

	regions.clear();
	FOR( vector_tpl<region_t>, const &r, new_regions ) {
		regions.append( r );
	}
	level_names.clear();
	FOR( vector_tpl<plainstring>, const &s, new_levels ) {
		level_names.append( s );
	}
	clear_ptr_vector( rings );
	FOR( vector_tpl<ring_t*>, const r, new_rings ) {
		rings.append( r );
	}
	compute_depths();
	rasterize( welt->get_size().x, welt->get_size().y );

	// the file's city lines, then everybody else by the town hall's tile; the owner's own choices stay
	FOR( weighted_vector_tpl<stadt_t*>, const s, welt->get_cities() ) {
		s->set_region( 0, FROM_MAP );
	}
	FOR( vector_tpl<city_entry_t>, const &c, by_hand ) {
		FOR( weighted_vector_tpl<stadt_t*>, const s, welt->get_cities() ) {
			if(  s->get_pos() == c.pos  &&  c.id < regions.get_count()  ) {
				s->set_region( c.id, FROM_FILE );
			}
		}
	}
	for(  uint32 i = 0;  i < user_towns.get_count();  i++  ) {
		const uint16 id = find_path( user_paths[i].c_str() );
		if(  id  ) {
			user_towns[i]->set_region( id, FROM_USER );
		}
		else {
			dbg->warning( "region_manager_t::import_file()", "%s: its region %s is gone, it takes the region of its tile", user_towns[i]->get_name(), user_paths[i].c_str() );
		}
	}
	assign_cities( welt );
	// the okres codes of repeated village names
	stadt_t::refresh_village_texts();

	if(  report_path  ) {
		if(  FILE *r = fopen( report_path, "w" )  ) {
			fprintf( r, "city\tx\ty\tsource\tregion\ttile_region\n" );
			FOR( weighted_vector_tpl<stadt_t*>, const s, welt->get_cities() ) {
				cbuffer_t buf, tile;
				append_path( buf, s->get_region(), "/" );
				append_path( tile, get_at( s->get_pos() ), "/" );
				static const char *const source[] = { "map", "file", "town window" };
				fprintf( r, "%s\t%d\t%d\t%s\t%s\t%s\n", s->get_name(), s->get_pos().x, s->get_pos().y, source[ min( (int)s->get_region_source(), 2 ) ], buf.get_str(), tile.get_str() );
			}
			fclose( r );
		}
	}
	dbg->message( "region_manager_t::import_file()", "%u regions, %u rings, %u levels from %s",
		regions.get_count() - 1, rings.get_count(), level_names.get_count(), path );
	return NULL;
}


void region_manager_t::assign_cities( karte_t *welt )
{
	FOR( weighted_vector_tpl<stadt_t*>, const s, welt->get_cities() ) {
		if(  s->get_region_source() == FROM_MAP  ) {
			s->set_region( get_at( s->get_pos() ), FROM_MAP );
		}
	}
	refresh_cities( welt );
}


void region_manager_t::refresh_cities( karte_t *welt )
{
	change_count++;
	FOR( weighted_vector_tpl<stadt_t*>, const s, welt->get_cities() ) {
		s->recalc_target_cities();
	}
}
