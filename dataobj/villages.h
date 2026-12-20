/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef DATAOBJ_VILLAGES_H
#define DATAOBJ_VILLAGES_H


#include "../simtypes.h"
#include "koord.h"

class karte_t;
class stadt_t;
class grund_t;


/**
 * Fork, villages (documentation/fork-features/villages.md): turning the owner's placeholder village centres (a
 * public service marker on a road piece with no connection) into village halls, and back for older versions.
 */
class village_tools_t
{
public:
	/// the town a village at k belongs to: the town of the nearest town building within 64 tiles, else the nearest town
	static stadt_t *town_for( karte_t *welt, koord k );

	/// the layout that faces the first neighbour with a road: south (0), east (1), north (2), west (3); else 0
	static uint8 layout_facing_road( karte_t *welt, koord k );

	/// why a village hall cannot stand on k (flat free land; trees, bushes, smoke and power lines may stay), or NULL
	static const char *hall_tile_error( karte_t *welt, koord k );

	/// moves the village hall on @p from to @p to (the same hall, facing a road there); its village keeps its id, name
	/// and buildings. Returns NULL or why not.
	static const char *move_hall( karte_t *welt, koord from, koord to );

	/// is this tile a placeholder? (if not and @p why, why not, for the report)
	static bool is_placeholder( karte_t *welt, const grund_t *gr, const char **why );

	/**
	 * Every placeholder becomes a village hall on the same tile, named from its marker, of the town of the nearest
	 * town building; then every building of those towns goes to its nearest hall. Placeholders whose marker is not a
	 * plain name (a colon or a comma) or whose tile holds more than the road and the marker stay, with the reason in
	 * the report. @p dry_run only writes the report. Returns the number converted (or that would be).
	 */
	static uint32 convert( karte_t *welt, const char *report_path, bool dry_run );

	/// every village back to a placeholder (for a save in a version without villages); returns the number
	static uint32 revert( karte_t *welt );

	/**
	 * Applies a plan of towns and villages worked out from the real borders (tools/borders, documentation/fork-
	 * features/villages.md "Real borders"). Tab-separated lines, in this order of effect whatever their order in
	 * the file: "rename HX HY NAME" (the village whose hall is at HX,HY), "delete HX HY" (the hall is torn down),
	 * "move HX HY TX TY" (the village goes to the town whose town hall is at TX,TY), "new KEY X Y TX TY NAME" (a hall
	 * on the nearest free flat tile to X,Y, a road beside it if there is one within 12 tiles), "house X Y TX TY V"
	 * (the building whose first tile is X,Y goes to that town, into V: "core", "h:HX,HY" or "n:KEY"). Every line's
	 * result goes to the report. @p dry_run changes nothing. Returns the number of lines that would apply or did.
	 */
	static uint32 apply_plan( karte_t *welt, const char *plan_path, const char *report_path, bool dry_run );
};

#endif
