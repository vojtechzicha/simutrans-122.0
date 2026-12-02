/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_REGION_OVERLAY_H
#define GUI_REGION_OVERLAY_H


#include "../simtypes.h"
#include "../display/simgraph.h"

class grund_t;
class viewport_t;


/**
 * Fork, regions (documentation/fork-features/regions.md): the region borders and names on the map, shown down to the
 * depth env_t::region_borders (0 off). Borders are lines along the tile edges where the region changes, drawn in the
 * overlay pass of the main view; each tile draws its north and west edges.
 */
class region_overlay_t
{
public:
	/// the colour of a region (for borders, name boxes and the minimap), stable per region
	static PIXVAL get_color( uint16 region );

	/// the border edges of one ground tile; @p ypos is the screen y of the tile's image at height 0
	static void display_tile( const grund_t *gr, scr_coord_val xpos, scr_coord_val ypos );

	/// the names of the regions at their label points (after all tiles)
	static void display_names();

	/// the editor's outline in progress and the hint by the mouse
	static void display_edit( viewport_t *vp );

	/// next view: off, then each level down to the deepest (the tool and the Display settings)
	static void cycle();

	/// "Region borders: Area" for the tool's tooltip and the settings
	static const char *get_level_label( uint8 depth );
};

#endif
