/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "../simworld.h"
#include "../display/simgraph.h"

#include "../simskin.h"
#include "../descriptor/skin_desc.h"

#include "../dataobj/translator.h"
#include "../simevent.h"
#include "messagebox.h"
#include "simwin.h"


news_window::news_window(const char* text, FLAGGED_PIXVAL title_color) :
	base_infowin_t( translator::translate("Meldung" ) ),
	color(title_color)
{
	buf.clear();
	buf.append(translator::translate(text));

	// adjust positions, sizes, and window-size
	recalc_size();
}


fatal_news::fatal_news(const char* text) :
	news_window(text, env_t::default_window_title_color)
{
	textarea.set_width(display_get_width()/2);
	recalc_size();
}


news_img::news_img(const char* text) :
	news_window(text, env_t::default_window_title_color),
	image()
{
	init(skinverwaltung_t::meldungsymbol->get_image_id(0));
}


news_img::news_img(const char* text, image_id id, FLAGGED_PIXVAL color) :
	news_window(text, color),
	image()
{
	init(id);
}


/**
 * just puts the image in top-right corner
 * only cembedded.d from constructor
 * @param id id of image
 */
void news_img::init(image_id id)
{
	if(  id!=IMG_EMPTY  ) {
		image.set_image(id, true);
		image.enable_offset_removal(true);
		image.set_size(image.get_min_size());
		set_embedded(&image);
	}
}


news_loc::news_loc(const char* text, koord k, FLAGGED_PIXVAL color) :
	news_window(text, color),
	view(welt->lookup_kartenboden(k)->get_pos(), scr_size( max(64, get_base_tile_raster_width()), max(56, (get_base_tile_raster_width()*7)/8) ))
{
	set_embedded(&view);
}


// returns position of the location shown in the subwindow
koord3d news_loc::get_weltpos(bool)
{
	return view.get_location();
}


void news_loc::map_rotate90( sint16 new_ysize )
{
	view.map_rotate90(new_ysize);
}


confirm_frame_t *confirm_frame_t::current = NULL;


confirm_frame_t::confirm_frame_t(action_listener_t *owner_, gui_action_creator_t *comp_, const char *question_, const char *yes_text) :
	gui_frame_t( translator::translate("Please confirm") ),
	owner(owner_),
	comp(comp_)
{
	question.buf().append( question_ );
	question.update();

	set_table_layout(1,0);
	add_component( &question );

	add_table(3,1);
	new_component<gui_fill_t>();
	bt_yes.init( button_t::roundbox, yes_text );
	bt_yes.add_listener( this );
	add_component( &bt_yes );
	bt_cancel.init( button_t::roundbox, "Cancel" );
	bt_cancel.add_listener( this );
	add_component( &bt_cancel );
	end_table();

	reset_min_windowsize();
	set_windowsize( get_min_windowsize() );
}


confirm_frame_t::~confirm_frame_t()
{
	if(  current == this  ) {
		current = NULL;
	}
}


void confirm_frame_t::ask(action_listener_t *owner, gui_action_creator_t *comp, const char *question, const char *yes_text)
{
	// create_win would only bring an older question to the front
	destroy_win( magic_confirm );

	confirm_frame_t *win = new confirm_frame_t( owner, comp, question, yes_text );
	current = win;

	// beside the mouse, never under it: a hasty second click must not answer
	const scr_size size = win->get_windowsize();
	const scr_coord_val x = max( 0, min( get_mouse_x() - size.w/2, display_get_width() - size.w ) );
	scr_coord_val y = get_mouse_y() - size.h - D_BUTTON_HEIGHT;
	if(  y < env_t::iconsize.h  ) {
		y = get_mouse_y() + D_BUTTON_HEIGHT;
	}
	create_win( x, y, win, w_info, magic_confirm );
}


void confirm_frame_t::owner_closed(const action_listener_t *owner)
{
	// only forgets it, the dialog closes itself at its next draw: the list of windows may be in use now
	if(  current  &&  current->owner == owner  ) {
		current->owner = NULL;
	}
}


void confirm_frame_t::confirm()
{
	action_listener_t *const to = owner;
	owner = NULL;
	destroy_win( this );
	if(  to  ) {
		to->action_triggered( comp, CONFIRMED );
	}
}


bool confirm_frame_t::infowin_event(const event_t *ev)
{
	if(  ev->ev_class == EVENT_KEYBOARD  &&  ev->ev_code == SIM_KEY_ENTER  ) {
		confirm();
		return true;
	}
	return gui_frame_t::infowin_event( ev );
}


void confirm_frame_t::draw(scr_coord pos, scr_size size)
{
	if(  owner == NULL  ) {
		destroy_win( this );
		return;
	}
	gui_frame_t::draw( pos, size );
}


bool confirm_frame_t::action_triggered(gui_action_creator_t *c, value_t)
{
	if(  c == &bt_yes  ) {
		confirm();
	}
	else if(  c == &bt_cancel  ) {
		destroy_win( this );
	}
	return true;
}
