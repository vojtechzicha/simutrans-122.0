/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <string.h>

#include "../simdebug.h"
#include "../simworld.h"
#include "../display/viewport.h"
#include "jump_frame.h"
#include "components/gui_divider.h"

#include "../dataobj/translator.h"


jump_frame_t::jump_frame_t() :
	gui_frame_t( translator::translate("Jump to") )
{
	set_table_layout(1,0);

	// Input box for the coordinates, filled with the view's centre and selected, so a paste replaces it
	sprintf(buf, "%i, %i", welt->get_viewport()->get_world_position().x, welt->get_viewport()->get_world_position().y );
	input.set_text(buf, 62);
	input.add_listener(this);
	add_component(&input);

	new_component<gui_divider_t>();

	jumpbutton.init( button_t::roundbox, "Jump to");
	jumpbutton.add_listener(this);
	add_component(&jumpbutton);

	set_focus(&input);

	reset_min_windowsize();
	set_windowsize(get_min_windowsize());
}



/**
 * The first two numbers of the text are x and y, whatever stands around them:
 * "1234, 567" (the map's Copy X, Y), "1234,567", "(1234,567,3)" (the status bar), "x 1234 y 567".
 */
bool jump_frame_t::parse_position( const char *text, koord &pos )
{
	sint32 v[2];
	int n = 0;
	const char *p = text;
	while(  *p  &&  n < 2  ) {
		if(  *p >= '0'  &&  *p <= '9'  ) {
			sint32 value = 0;
			while(  *p >= '0'  &&  *p <= '9'  ) {
				if(  value < 0x7FFF  ) {
					value = value * 10 + (*p - '0');
				}
				p++;
			}
			v[n++] = value;
		}
		else {
			p++;
		}
	}
	if(  n < 2  ||  v[0] > 0x7FFF  ||  v[1] > 0x7FFF  ) {
		return false;
	}
	pos = koord( (sint16)v[0], (sint16)v[1] );
	return true;
}


/**
 * This method is called if an action is triggered
 */
bool jump_frame_t::action_triggered( gui_action_creator_t *comp,value_t /* */)
{
	if(comp == &input || comp == &jumpbutton) {
		// OK- Button or Enter-Key pressed
		//---------------------------------------
		koord my_pos;
		if(  parse_position( buf, my_pos )  &&  welt->is_within_limits(my_pos)  ) {
			welt->get_viewport()->change_world_position(koord3d(my_pos,welt->min_hgt(my_pos)));
		}
	}
	return true;
}
