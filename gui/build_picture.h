/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_BUILD_PICTURE_H
#define GUI_BUILD_PICTURE_H


#include "../simtypes.h"
#include "../display/scr_coord.h"


struct build_version_t;


/**
 * Fork: pictures of what the Build window offers, drawn from the pakset's images the way they stand on the map: grass,
 * the road or track, then the object. Every picture is drawn once off the screen and kept (the last few hundred), so an
 * open window costs one copy per card and frame. Small things (stop posts, signs, signals) are found by comparing with the
 * empty road and shown at double size.
 */
class build_picture_t
{
public:
	enum style_t {
		CARD,   ///< small things at double size, centred
		CELL,   ///< cell of the signal table: double size, from the top of the signal down
		LARGE   ///< the whole tile at double size
	};

	/// draws the picture of that version into the rectangle (clipped to the current clipping rectangle)
	static void draw(const build_version_t &version, scr_rect r, style_t style);

	/// forgets all pictures (another pakset, other player colours)
	static void clear();
};

#endif
