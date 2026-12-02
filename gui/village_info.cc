/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <string.h>

#include "village_info.h"
#include "simwin.h"

#include "../simcity.h"
#include "../simmenu.h"
#include "../simtool.h"
#include "../simworld.h"
#include "../boden/grund.h"
#include "../dataobj/environment.h"
#include "../dataobj/regions.h"
#include "../dataobj/translator.h"
#include "../display/viewport.h"
#include "../obj/gebaeude.h"
#include "../player/simplay.h"
#include "../utils/cbuffer_t.h"
#include "../utils/simstring.h"
#include "../display/simgraph.h"


/// one window per village: the magic is the town's address plus the village id
static ptrdiff_t village_magic( const stadt_t *city, uint16 village )
{
	return (ptrdiff_t)city + 1 + village;
}


void village_info_t::open( stadt_t *city, uint16 village )
{
	if(  !city  ||  !city->get_village( village )  ) {
		return;
	}
	const ptrdiff_t magic = village_magic( city, village );
	if(  gui_frame_t *win = win_get_magic( magic )  ) {
		top_win( win );
		return;
	}
	create_win( new village_info_t( city, village ), w_info, magic );
}


village_info_t::village_info_t( stadt_t *c, uint16 v ) :
	gui_frame_t( translator::translate( "Village" ) ),
	city( c ),
	village( v )
{
	set_table_layout( 1, 0 );
	title[0] = 0;

	const char *n = city->get_village_name( village );
	tstrncpy( name, n, sizeof( name ) );
	tstrncpy( old_name, n, sizeof( old_name ) );
	name_input.set_text( name, sizeof( name ) );
	name_input.add_listener( this );
	add_component( &name_input );

	add_table( 2, 0 );
	new_component<gui_label_t>( "Town:" );
	town_button.init( button_t::roundbox | button_t::flexible, city->get_name() );
	town_button.add_listener( this );
	add_component( &town_button );
	end_table();

	add_component( &lb_region );
	add_component( &lb_buildings );

	add_table( 3, 1 );
	reassign.init( button_t::roundbox_state | button_t::flexible, "Reassign buildings" );
	reassign.set_tooltip( translator::translate( "Click buildings or drag an area on the map to move them to this village" ) );
	reassign.add_listener( this );
	add_component( &reassign );
	look.init( button_t::roundbox | button_t::flexible, "Other look" );
	look.set_tooltip( translator::translate( "The next village hall of those this year and climate have" ) );
	look.add_listener( this );
	add_component( &look );
	remove.init( button_t::roundbox | button_t::flexible, "Remove village" );
	remove.set_tooltip( translator::translate( "Tears the hall down; its buildings go to the nearest other hall" ) );
	remove.add_listener( this );
	add_component( &remove );
	end_table();

	update_labels();
	reset_min_windowsize();
	// wide enough for the three buttons' texts
	set_windowsize( scr_size( max( get_min_windowsize().w, (scr_coord_val)(proportional_string_width( translator::translate( "Reassign buildings" ) ) + proportional_string_width( translator::translate( "Other look" ) ) + proportional_string_width( translator::translate( "Remove village" ) ) + 6 * D_H_SPACE + D_MARGIN_LEFT + D_MARGIN_RIGHT + 24) ), get_min_windowsize().h ) );
}


koord village_info_t::get_hall() const
{
	const stadt_t::village_t *v = welt->get_cities().is_contained( city ) ? city->get_village( village ) : NULL;
	return v ? v->hall : koord::invalid;
}


void village_info_t::update_labels()
{
	const koord hall = get_hall();
	lb_region.buf().clear();
	if(  const uint16 r = hall != koord::invalid ? region_manager_t::get_at( hall ) : 0  ) {
		region_manager_t::append_path( lb_region.buf(), r, " > " );
	}
	lb_region.update();
	lb_buildings.buf().printf( translator::translate( "%u buildings" ), city->count_village_buildings( village ) );
	lb_buildings.update();
	if(  strcmp( title, city->get_village_display_name( village ) )  ) {
		tstrncpy( title, city->get_village_display_name( village ), sizeof( title ) );
		set_name( title );
	}
	const bool may = !env_t::networkmode  ||  welt->get_active_player()->is_public_service();
	reassign.pressed = tool_reassign_city_t::is_working_for( city, village );
	reassign.enable( may );
	look.enable( may );
	remove.enable( may );
}


void village_info_t::rename()
{
	const koord hall = get_hall();
	const char *t = name_input.get_text();
	if(  hall != koord::invalid  &&  t  &&  t[0]  &&  strcmp( t, city->get_village_name( village ) )  &&  !strcmp( old_name, city->get_village_name( village ) )  ) {
		cbuffer_t buf;
		buf.printf( "N%hi,%hi,%s", hall.x, hall.y, t );
		tool_t *tool = tool_t::simple_tool[TOOL_CHANGE_CITY];
		tool->set_default_param( buf );
		welt->set_tool( tool, welt->get_public_player() );
		tstrncpy( old_name, t, sizeof( old_name ) );
	}
}


bool village_info_t::action_triggered( gui_action_creator_t *comp, value_t )
{
	static char param[64];
	const koord hall = get_hall();
	if(  hall == koord::invalid  ) {
		return true;
	}
	if(  comp == &name_input  ) {
		rename();
	}
	else if(  comp == &town_button  ) {
		city->open_info_window();
	}
	else if(  comp == &reassign  ) {
		if(  tool_reassign_city_t::is_working_for( city, village )  ) {
			welt->set_tool( tool_t::general_tool[TOOL_QUERY], welt->get_active_player() );
		}
		else {
			static char reassign_param[32];
			sprintf( reassign_param, "%u,%u", welt->get_cities().index_of( city ), (unsigned)village );
			tool_t *tool = tool_t::general_tool[TOOL_REASSIGN_CITY];
			tool->set_default_param( reassign_param );
			welt->set_tool( tool, welt->get_active_player() );
		}
	}
	else if(  comp == &look  ||  comp == &remove  ) {
		sprintf( param, "%c%hi,%hi", comp == &look ? 'L' : 'X', hall.x, hall.y );
		tool_t *tool = tool_t::simple_tool[TOOL_CHANGE_CITY];
		tool->set_default_param( param );
		welt->set_tool( tool, welt->get_public_player() );
	}
	return true;
}


koord3d village_info_t::get_weltpos( bool )
{
	const koord hall = get_hall();
	const grund_t *gr = hall != koord::invalid ? welt->lookup_kartenboden( hall ) : NULL;
	return gr ? gr->get_pos() : koord3d::invalid;
}


bool village_info_t::is_weltpos()
{
	return welt->get_viewport()->is_on_center( get_weltpos( false ) );
}


void village_info_t::draw( scr_coord pos, scr_size size )
{
	if(  get_hall() == koord::invalid  ) {
		// the village is gone (its hall torn down, its town removed)
		destroy_win( this );
		return;
	}
	update_labels();
	gui_frame_t::draw( pos, size );
}
