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
 * Fork: regions (documentation/fork-features/regions.md). A tree of named regions above the towns, in the owner's
 * game Country > kraj > okres. The bottom regions own land: a region id per tile (a byte raster indexing up to 255
 * regions), saved with the game. A town belongs to the region of its town hall's tile; moving a town means giving its
 * ground to the other region. Where passengers go depends on it (stadt_t::recalc_rings).
 */
class region_t
{
public:
	uint16 parent;       ///< 0: a top region
	plainstring name;
	plainstring code;    ///< short code (BN, PZ), added to village names that occur more than once
	koord label;         ///< where the name is drawn, koord::invalid if nowhere
	uint8 depth;         ///< 1 for a top region (computed)
	bool removed;        ///< merged into another region; the id stays unused so that no id shifts

	region_t() : parent(0), label(koord::invalid), depth(1), removed(false) {}
};


class region_manager_t
{
public:
	enum { MAX_DEPTH = 8, MAX_LAND_REGIONS = 255 };

	/// where a town's region came from (saved by 122.20 and 122.21; since 122.22 always the town hall's tile)
	enum source_t { FROM_MAP = 0, FROM_FILE = 1, FROM_USER = 2 };

	/// an outline in tile corners (0..size), closed implicitly; for the import and saves before 122.22
	struct ring_t {
		uint16 region;
		vector_tpl<koord> points;
	};

	/// one tile's change, to undo a stroke
	struct change_t {
		uint32 offset;
		uint8 old_index;
	};

private:
	static vector_tpl<region_t> regions;        ///< index = id; entry 0 is unused (no region)
	static vector_tpl<plainstring> level_names; ///< index depth-1
	static vector_tpl<ring_t*> legacy_rings;    ///< read from a save before 122.22, turned into tiles by finish_load
	static uint8 *raster;                       ///< land index per tile (x + y * raster_w), 0 none
	static uint16 leaf_ids[256];                ///< land index -> region id
	static sint16 raster_w, raster_h;
	static uint32 change_count;                 ///< bumped on every change of the tree or the towns, for windows
	static uint32 land_count;                   ///< bumped on every change of the land (map, minimap)
	static uint8 *snapshot;                     ///< the raster when editing started (the dashed old border), or NULL
	static uint16 snapshot_ids[256];
	static vector_tpl<change_t> last_stroke;    ///< the tiles the last stroke changed (undo)
	static uint16 last_stroke_ids[256];

	static void compute_depths();
	static uint8 index_of_land( uint16 id );    ///< 0 if the region owns no land index
	static uint8 make_index( uint16 id );       ///< the land index of the region, a new one if needed (0: full)
	static void rasterize( const vector_tpl<ring_t*> &rings, sint16 w, sint16 h );
	static void ensure_raster();               ///< land of no region for the map, if there is none yet
	static void place_missing_labels();        ///< a name point for every region with land and none yet

public:
	/// no regions at all: a new or older game
	static bool is_empty() { return regions.get_count() <= 1; }

	static uint16 get_count() { return (uint16)regions.get_count(); }
	/// the region, NULL for 0, an unknown or a removed one
	static const region_t *get( uint16 id ) { return id > 0  &&  id < regions.get_count()  &&  !regions[id].removed ? &regions[id] : NULL; }
	static const char *get_name( uint16 id ) { const region_t *r = get( id ); return r ? r->name.c_str() : ""; }
	static uint8 get_depth( uint16 id ) { const region_t *r = get( id ); return r ? r->depth : 0; }
	/// the parent of a live region, 0 for a top, unknown or removed one
	static uint16 get_parent( uint16 id ) { const region_t *r = get( id ); return r ? r->parent : 0; }
	static uint8 get_max_depth();
	static const char *get_level_name( uint8 depth );
	static void set_level_name( uint8 depth, const char *name );
	static uint32 get_change_count() { return change_count; }
	static uint32 get_land_count() { return land_count; }

	/// the region of @p id at @p depth (itself or an ancestor), 0 if @p id is not that deep
	static uint16 get_ancestor( uint16 id, uint8 depth );

	/// the path of @p id from the top: path[0] is the top region; returns the depth
	static uint8 get_path( uint16 id, uint16 path[MAX_DEPTH] );

	/// "Česko › Středočeský kraj › Benešov"
	static void append_path( cbuffer_t &buf, uint16 id, const char *separator = " > " );

	/// the bottom region of the tile, 0 if none
	static uint16 get_at( koord k ) {
		return raster  &&  k.x >= 0  &&  k.y >= 0  &&  k.x < raster_w  &&  k.y < raster_h ? leaf_ids[ raster[ k.x + (sint32)k.y * raster_w ] ] : 0;
	}

	/// the region at that depth for the tile (the bottom one if the tree is not that deep there), 0 if none
	static uint16 get_at( koord k, uint8 depth ) {
		const uint16 leaf = get_at( k );
		return get_depth( leaf ) > depth ? get_ancestor( leaf, depth ) : leaf;
	}

	/// the tile's bottom region when editing started (for the dashed old border), its current one if not editing
	static uint16 get_snapshot_at( koord k ) {
		return snapshot  &&  k.x >= 0  &&  k.y >= 0  &&  k.x < raster_w  &&  k.y < raster_h ? snapshot_ids[ snapshot[ k.x + (sint32)k.y * raster_w ] ] : get_at( k );
	}
	static bool has_snapshot() { return snapshot != NULL; }
	/// keeps the land as it is now, to draw where the borders were (the Regions window, while editing)
	static void take_snapshot();
	static void drop_snapshot();

	/// first live region with this name (and this parent if not 0xFFFF), 0 if none
	static uint16 find( const char *name, uint16 parent = 0xFFFF );
	/// the region with this path (names from the top, separated by tabs), 0 if none
	static uint16 find_path( const char *path );

	/// live sub-regions of @p id (0: the top regions), in id order
	static void get_children( uint16 id, vector_tpl<uint16> &children );
	static bool has_children( uint16 id );
	/// a bottom region: no live sub-regions (only these own land)
	static bool is_bottom( uint16 id ) { return get( id )  &&  !has_children( id ); }
	/// the tiles of the region and its sub-regions (a pass over the map)
	static uint32 count_tiles( uint16 id );
	/// the region owns land (has tiles, or a land index at least)
	static bool owns_land( uint16 id ) { return index_of_land( id ) != 0; }

	// --- editing (the Regions window and the region tool; single player). Each returns NULL or an error text. ---

	static void rename( uint16 id, const char *name );
	static void set_code( uint16 id, const char *code );

	/// a new region under @p parent (0: a top region); the first sub-region of a bottom region takes all its land
	static const char *add_region( const char *name, uint16 parent, const char *code, uint16 &new_id );

	/// @p id with its sub-regions under @p new_parent (0: a top region)
	static const char *move_region( uint16 id, uint16 new_parent );

	/// @p id disappears into @p target: its land (bottom regions) or its sub-regions go to @p target
	static const char *merge_region( uint16 id, uint16 target );

	/**
	 * Gives the tiles to the bottom region @p id (with @p only_free, only tiles of no region). When @p stroke, the
	 * changes are added to the last stroke (undo_stroke undoes them). Returns NULL or an error text.
	 */
	static const char *paint( const vector_tpl<koord> &tiles, uint16 id, bool only_free, bool stroke, uint32 *painted = NULL );
	/// the tiles whose centre lies inside the outline of tile corners @p corners
	static void get_outline_tiles( const vector_tpl<koord> &corners, vector_tpl<koord> &tiles );
	/// gives the tiles back to the region that had them in the snapshot (no region if none); part of the stroke
	static void give_back( const vector_tpl<koord> &tiles, uint32 *changed = NULL );
	/// starts a new stroke (forgets the last one)
	static void begin_stroke();
	static bool can_undo() { return !last_stroke.empty(); }
	static void undo_stroke();

	/// the town's own ground: the tiles of its buildings (not its village halls) and those up to 2 tiles from them that
	/// are no other town's building, within its limits and 3 more
	static void get_town_ground( const stadt_t *town, vector_tpl<koord> &tiles );

	/// the town moves to the bottom region @p id: its ground goes there
	static const char *move_town( stadt_t *town, uint16 id, bool stroke );

	/// every town's region from its town hall's tile; returns true if one changed (then the rings are rebuilt)
	static bool assign_cities( karte_t *welt );

	/// all towns rebuild their destination rings (after any change of regions or of a town's region)
	static void refresh_cities( karte_t *welt );

	/// after a territory change: towns, their rings, the villages' codes, windows
	static void after_change( karte_t *welt );

	// --- saving ---

	static void clear();
	static void rdwr( loadsave_t *file );
	/// after loading: the land of a save before 122.22 from its outlines, the raster for the map size
	static void finish_load( sint16 w, sint16 h );
	/// a save before 122.22 put towns by hand or by name: each town whose saved region is not its tile's gets its ground
	static void migrate_towns( karte_t *welt );

	/// turns the land and label points with the map; @p old_h is the map's y size before the turn
	static void rotate90( sint16 old_h );
	/// the map was enlarged: new tiles belong to no region
	static void resize( sint16 w, sint16 h );

	/**
	 * Seeds the tree and the land from a regions file (the first time, from real borders): replaces both. The towns
	 * named by city lines get their ground in that region; every town then takes its town hall's tile's region. The
	 * report (if @p report_path) lists every town and its region. Returns NULL on success, else an error text.
	 *   level DEPTH NAME
	 *   region ID PARENT CODE LABEL_X LABEL_Y NAME     (ids from 1, parents before children, - for no code or label)
	 *   ring ID X,Y X,Y ...                            (tile corners; rings of one region combine even-odd)
	 *   city X Y ID                                    (optional: the town whose town hall is at X,Y goes to ID)
	 * Fields are separated by tabs; lines starting with # are comments.
	 */
	static const char *import_file( karte_t *welt, const char *path, const char *report_path );
};

#endif
