/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef DATAOBJ_REGIONS_H
#define DATAOBJ_REGIONS_H


#include "../simtypes.h"
#include "../tpl/vector_tpl.h"
#include "../utils/plainstring.h"
#include "koord.h"

class loadsave_t;
class karte_t;
class stadt_t;
class cbuffer_t;


/**
 * Fork: regions (documentation/fork-regions-plan.md). A tree of named regions above the cities, in the owner's game
 * Country > kraj > okres. Each leaf region has territory: polygons in tile corner coordinates, saved with the game
 * (savegame 122.19) and rasterized into a region id per tile when loaded. A city belongs to one region (stadt_t),
 * by default the leaf region of its town hall's tile. Where passengers go depends on it (stadt_t::recalc_rings).
 */
class region_t
{
public:
	uint16 parent;       ///< 0: a top region
	plainstring name;
	plainstring code;    ///< short code (BN, PZ), added to village names that occur more than once
	koord label;         ///< where the name is drawn, koord::invalid if nowhere
	uint8 depth;         ///< 1 for a top region (computed)

	region_t() : parent(0), label(koord::invalid), depth(1) {}
};


class region_manager_t
{
public:
	enum { MAX_DEPTH = 8 };

	/// where a town's region came from: its town hall's tile, a city line of the import file, the town window
	enum source_t { FROM_MAP = 0, FROM_FILE = 1, FROM_USER = 2 };

	struct ring_t {
		uint16 region;
		vector_tpl<koord> points;    ///< tile corners (0..size), closed implicitly
	};

private:
	static vector_tpl<region_t> regions;        ///< index = id; entry 0 is unused (no region)
	static vector_tpl<plainstring> level_names; ///< index depth-1
	static vector_tpl<ring_t*> rings;
	static uint8 *raster;                       ///< leaf index per tile (x + y * raster_w), 0 none
	static uint16 leaf_ids[256];                ///< leaf index -> region id (at most 255 leaf regions)
	static sint16 raster_w, raster_h;
	static uint32 change_count;                 ///< bumped on every change, for windows that cache

	static void compute_depths();

public:
	/// no regions at all: a new or older game
	static bool is_empty() { return regions.get_count() <= 1; }

	static uint16 get_count() { return (uint16)regions.get_count(); }
	static const region_t *get( uint16 id ) { return id > 0  &&  id < regions.get_count() ? &regions[id] : NULL; }
	static const char *get_name( uint16 id ) { const region_t *r = get( id ); return r ? r->name.c_str() : ""; }
	static uint8 get_depth( uint16 id ) { const region_t *r = get( id ); return r ? r->depth : 0; }
	static uint8 get_max_depth();
	static const char *get_level_name( uint8 depth );
	static uint32 get_change_count() { return change_count; }

	/// the region of @p id at @p depth (itself or an ancestor), 0 if @p id is not that deep
	static uint16 get_ancestor( uint16 id, uint8 depth );

	/// the path of @p id from the top: path[0] is the top region; returns the depth
	static uint8 get_path( uint16 id, uint16 path[MAX_DEPTH] );

	/// "Česko › Středočeský kraj › Benešov" (or only the last @p levels entries)
	static void append_path( cbuffer_t &buf, uint16 id, const char *separator = " > " );

	/// the leaf region of the tile, 0 if none
	static uint16 get_at( koord k ) {
		return raster  &&  k.x >= 0  &&  k.y >= 0  &&  k.x < raster_w  &&  k.y < raster_h ? leaf_ids[ raster[ k.x + (sint32)k.y * raster_w ] ] : 0;
	}

	/// the region at that depth for the tile (leaf if deeper than the tree), 0 if none
	static uint16 get_at( koord k, uint8 depth ) {
		const uint16 leaf = get_at( k );
		return get_depth( leaf ) > depth ? get_ancestor( leaf, depth ) : leaf;
	}

	/// first region with this name (and this parent if not 0xFFFF), 0 if none
	static uint16 find( const char *name, uint16 parent = 0xFFFF );

	/// the region with this path (names from the top, separated by tabs), 0 if none
	static uint16 find_path( const char *path );

	/// sets the name of a region (the Regions window); bumps the change count
	static void rename( uint16 id, const char *name );
	static void set_code( uint16 id, const char *code );

	static void clear();
	static void rdwr( loadsave_t *file );

	/// builds the tile raster for a map of this size from the rings (after load, import, rotation, enlarge)
	static void rasterize( sint16 w, sint16 h );

	/// turns the polygons and label points with the map; @p old_h is the map's y size before the turn
	static void rotate90( sint16 old_h );

	/**
	 * Replaces the tree and the territory with the contents of a regions file and assigns every city that was not
	 * set by hand to the region of its town hall's tile. The report (if @p report_path) lists every city and its
	 * region. Returns NULL on success, else an error text. The format:
	 *   level DEPTH NAME
	 *   region ID PARENT CODE LABEL_X LABEL_Y NAME     (ids from 1, parents before children, - for no code or label)
	 *   ring ID X,Y X,Y ...                            (tile corners; rings of one region combine even-odd)
	 *   city X Y ID                                    (optional: the city whose town hall is at X,Y)
	 * A region chosen in a town window (FROM_USER) stays: it is found again by its path (names from the top) in
	 * the new tree, else the town goes back to its tile's region.
	 * Fields are separated by tabs; lines starting with # are comments.
	 */
	static const char *import_file( karte_t *welt, const char *path, const char *report_path );

	/// sets every city's region from its town hall's tile (cities set by hand keep theirs) and refreshes destinations
	static void assign_cities( karte_t *welt );

	/// all cities rebuild their destination rings (after any change of regions or of a city's region)
	static void refresh_cities( karte_t *welt );

	/// the rings of a region (for drawing them in the minimap or tests)
	static const vector_tpl<ring_t*> &get_rings() { return rings; }
};

#endif
