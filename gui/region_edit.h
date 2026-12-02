/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_REGION_EDIT_H
#define GUI_REGION_EDIT_H


#include "../simmenu.h"
#include "gui_theme.h"
#include "components/gui_component.h"
#include "../tpl/vector_tpl.h"
#include "../dataobj/koord.h"

class stadt_t;
class cbuffer_t;


/// a square in a region's colour, as big as a button (the badges of the town window and the city list)
class gui_region_swatch_t : public gui_component_t
{
	PIXVAL color;
public:
	gui_region_swatch_t() : color(0) {}
	void set_color( PIXVAL c ) { color = c; }
	scr_size get_min_size() const OVERRIDE { return scr_size( D_BUTTON_HEIGHT, D_BUTTON_HEIGHT ); }
	scr_size get_max_size() const OVERRIDE { return get_min_size(); }
	void draw( scr_coord offset ) OVERRIDE;
};


/// who wants a region picked on the map (the town window's badge, the city list's filter, the Regions window)
class region_pick_listener_t
{
public:
	virtual ~region_pick_listener_t() {}
	/// the region at the picked tile (at the listener's depth); true: done, the tool goes back to the query tool
	virtual bool region_picked( uint16 id, koord k ) = 0;
	/// what a click there does, under the mouse (with the region's name already in @p buf)
	virtual void append_pick_hint( cbuffer_t &buf, uint16 id ) = 0;
	/// the level picked (0: the bottom region of the tile)
	virtual uint8 get_pick_depth() const { return 0; }
};


/**
 * Fork, regions (documentation/fork-features/regions.md): the region editor's map tool. One general tool in four
 * modes, set by the Regions window, the town window and the city list:
 * - brush: a click or a drag gives the tiles under the square to the region; Shift gives them back to whoever had
 *   them when editing started (the dashed old border); Ctrl+click moves the whole town under the mouse (its ground).
 * - outline: clicks set corners, a click on the first corner closes it; tiles of no region inside join the region.
 * - towns: a click on a town moves it whole (as Ctrl+click with the brush).
 * - pick: a click names a region to the listener (choosing a town's region, a filter, a merge target).
 * Single player only: a local change of the land would split a network game.
 */
class tool_edit_region_t : public tool_t
{
public:
	enum mode_t { BRUSH, OUTLINE, PICK, TOWNS };

private:
	static mode_t mode;
	static uint16 region;
	static uint8 brush_size;
	static region_pick_listener_t *listener;
	static vector_tpl<koord> corners;   ///< the outline so far (tiles; a corner is the tile's north corner)
	static koord hover, prev_hover;
	static bool stroking;
	static uint32 stroke_tiles;

	static void square_at( koord k, vector_tpl<koord> &tiles );
	static void paint_line( koord from, koord to, bool give_back );
	static stadt_t *town_at( koord k );

public:
	tool_edit_region_t() : tool_t( TOOL_EDIT_REGION | GENERAL_TOOL ) {}

	/// selects the tool in a mode (returns false and shows why, in a network game)
	static bool start( mode_t m, uint16 region_id, region_pick_listener_t *l = NULL );
	/// the listener goes away (its window closes): the tool stops picking for it
	static void forget_listener( region_pick_listener_t *l );
	static bool is_active();
	static mode_t get_mode() { return mode; }
	static uint16 get_region() { return region; }
	static uint8 get_brush_size() { return brush_size; }
	static void set_brush_size( uint8 s ) { brush_size = s < 1 ? 1 : (s > 31 ? 31 : s); }
	static region_pick_listener_t *get_listener() { return listener; }
	static const vector_tpl<koord> &get_corners() { return corners; }

	/// the minimap was clicked in pick mode: as a click on the map there; true if it was used
	static bool pick_from_minimap( koord k );

	/// the text under the mouse (after the region names), empty if none
	static void get_hint( cbuffer_t &buf, koord k );

	char const *get_tooltip( player_t const * ) const OVERRIDE;
	bool init( player_t * ) OVERRIDE;
	bool exit( player_t * ) OVERRIDE;
	const char *check_pos( player_t *, koord3d ) OVERRIDE;
	const char *move( player_t *, uint16 buttonstate, koord3d ) OVERRIDE;
	const char *work( player_t *, koord3d ) OVERRIDE;
	/// every mode: the interaction then calls check_pos on each hover, which the tint and the hint follow
	bool move_has_effects() const OVERRIDE { return true; }
	bool is_init_network_safe() const OVERRIDE { return true; }
	bool is_move_network_save( player_t * ) const OVERRIDE { return false; }
	bool is_work_network_safe() const OVERRIDE { return true; }
};

#endif
