/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "regions_frame.h"

#include "../simworld.h"
#include "../simcity.h"
#include "../dataobj/regions.h"
#include "../dataobj/translator.h"
#include "../dataobj/environment.h"
#include "../display/viewport.h"
#include "../sys/simsys.h"
#include "../utils/cbuffer_t.h"
#include "../utils/simstring.h"
#include "region_overlay.h"
#include "simwin.h"
#include "messagebox.h"


regions_frame_t::regions_frame_t() :
	gui_frame_t( translator::translate( "Regions" ) ),
	list( gui_scrolled_list_t::listskin, NULL )
{
	selected = 0;
	card_region = 0xFFFF;
	picking = PICK_NONE;
	change_count = city_count = land_count = 0;
	last_count_time = 0;
	name[0] = code[0] = 0;

	set_table_layout( 1, 0 );
	add_component( &summary );
	list.add_listener( this );
	add_component( &list );

	// the card of the chosen region
	card.set_table_layout( 1, 0 );
	card.add_table( 4, 1 );
	card.new_component<gui_label_t>( "Name:" );
	name_input.set_text( name, sizeof( name ) );
	name_input.add_listener( this );
	card.add_component( &name_input );
	card.new_component<gui_label_t>( "Code:" );
	code_input.set_text( code, sizeof( code ) );
	code_input.add_listener( this );
	card.add_component( &code_input );
	card.end_table();
	card.add_table( 2, 1 );
	jump.set_typ( button_t::posbutton_automatic );
	card.add_component( &jump );
	card.add_component( &lb_path );
	card.end_table();
	card.add_component( &lb_stats );

	card.add_table( 6, 1 );
	paint.init( button_t::roundbox_state | button_t::flexible, "Paint land" );
	paint.set_tooltip( translator::translate( "Drag over the map to give land to this region; Shift gives it back, Ctrl+click moves a whole town" ) );
	paint.add_listener( this );
	card.add_component( &paint );
	outline.init( button_t::roundbox_state | button_t::flexible, "Outline" );
	outline.set_tooltip( translator::translate( "Click corners on the map, then the first one again: the land of no region inside joins" ) );
	outline.add_listener( this );
	card.add_component( &outline );
	towns.init( button_t::roundbox_state | button_t::flexible, "Add towns" );
	towns.set_tooltip( translator::translate( "Click towns on the map: each moves into this region with its ground" ) );
	towns.add_listener( this );
	card.add_component( &towns );
	undo.init( button_t::roundbox | button_t::flexible, "Undo" );
	undo.set_tooltip( translator::translate( "Takes the last stroke, outline or town back" ) );
	undo.add_listener( this );
	card.add_component( &undo );
	card.new_component<gui_label_t>( "Brush:" );
	brush.init( tool_edit_region_t::get_brush_size(), 1, 31, 2, false, 2 );
	brush.add_listener( this );
	card.add_component( &brush );
	card.end_table();
	card.add_component( &lb_hint );

	card.add_table( 4, 1 );
	add_child.init( button_t::roundbox | button_t::flexible, "New sub-region" );
	add_child.set_tooltip( translator::translate( "The first sub-region takes all the land and towns of this one" ) );
	add_child.add_listener( this );
	card.add_component( &add_child );
	merge.init( button_t::roundbox_state | button_t::flexible, "Merge into..." );
	merge.set_tooltip( translator::translate( "Click a region on the map: this one disappears into it" ) );
	merge.add_listener( this );
	card.add_component( &merge );
	move.init( button_t::roundbox_state | button_t::flexible, "Move under..." );
	move.set_tooltip( translator::translate( "Click a region of the level above on the map: this one goes under it" ) );
	move.add_listener( this );
	card.add_component( &move );
	add_top.init( button_t::roundbox | button_t::flexible, "New top region" );
	add_top.add_listener( this );
	card.add_component( &add_top );
	card.end_table();
	add_component( &card );

	// the borders as they are now, dashed while editing
	region_manager_t::take_snapshot();
	fill();
	update_card();
	set_resizemode( diagonal_resize );
	reset_min_windowsize();
	set_windowsize( scr_size( max( get_min_windowsize().w, (scr_coord_val)(D_DEFAULT_WIDTH * 3 / 2) ), D_DEFAULT_HEIGHT * 3 / 2 ) );
}


regions_frame_t::~regions_frame_t()
{
	tool_edit_region_t::forget_listener( this );
	if(  tool_edit_region_t::is_active()  ) {
		welt->set_tool( tool_t::general_tool[TOOL_QUERY], welt->get_active_player() );
	}
	region_manager_t::drop_snapshot();
	welt->set_dirty();
}


void regions_frame_t::fill()
{
	change_count = region_manager_t::get_change_count();
	city_count = welt->get_cities().get_count();
	const uint16 n = region_manager_t::get_count();
	vector_tpl<uint32> town_count( n );
	vector_tpl<sint64> inhabitants( n );
	for(  uint16 i = 0;  i < n;  i++  ) {
		town_count.append( 0 );
		inhabitants.append( 0 );
	}
	FOR( weighted_vector_tpl<stadt_t*>, const s, welt->get_cities() ) {
		for(  uint16 id = s->get_region();  id != 0;  id = region_manager_t::get_parent( id )  ) {
			town_count[id]++;
			inhabitants[id] += s->get_einwohner();
		}
	}
	// the texts first (the items point to them), depth first, children in id order
	texts.clear();
	ids.clear();
	vector_tpl<uint16> stack, children;
	region_manager_t::get_children( 0, children );
	for(  sint32 i = children.get_count() - 1;  i >= 0;  i--  ) {
		stack.append( children[i] );
	}
	uint16 live = 0;
	while(  !stack.empty()  ) {
		const uint16 id = stack.pop_back();
		const region_t *r = region_manager_t::get( id );
		live++;
		cbuffer_t buf;
		for(  uint8 d = 1;  d < r->depth;  d++  ) {
			buf.append( "    " );
		}
		buf.append( r->name.c_str() );
		if(  r->code.c_str()  &&  *r->code.c_str()  ) {
			buf.printf( " [%s]", r->code.c_str() );
		}
		buf.printf( "   %u ", town_count[id] );
		buf.append( translator::translate( town_count[id] == 1 ? "town" : "towns" ) );
		buf.append( ", " );
		buf.append( (double)inhabitants[id], 0 );
		texts.append( plainstring( buf.get_str() ) );
		ids.append( id );
		region_manager_t::get_children( id, children );
		for(  sint32 i = children.get_count() - 1;  i >= 0;  i--  ) {
			stack.append( children[i] );
		}
	}
	list.clear_elements();
	sint32 sel = -1;
	for(  uint32 i = 0;  i < texts.get_count();  i++  ) {
		list.new_component<gui_scrolled_list_t::const_text_scrollitem_t>( texts[i].c_str(), region_overlay_t::get_color( ids[i] ) );
		if(  ids[i] == selected  ) {
			sel = i;
		}
	}
	list.set_selection( sel );
	if(  sel < 0  ) {
		selected = 0;
	}
	summary.buf().clear();
	if(  live == 0  ) {
		summary.buf().append( translator::translate( "No regions yet: start with New top region." ) );
	}
	else {
		summary.buf().printf( "%u %s, %u %s", live, translator::translate( "regions" ), city_count, translator::translate( "towns" ) );
	}
	summary.update();
	list.set_size( list.get_size() );
}


void regions_frame_t::select( uint16 id )
{
	if(  picking != PICK_NONE  ) {
		picking = PICK_NONE;
		tool_edit_region_t::forget_listener( this );
	}
	// a land tool follows the chosen region, if it can own land
	if(  tool_edit_region_t::is_active()  &&  tool_edit_region_t::get_mode() != tool_edit_region_t::PICK  ) {
		if(  region_manager_t::is_bottom( id )  ) {
			tool_edit_region_t::start( tool_edit_region_t::get_mode(), id );
		}
		else {
			welt->set_tool( tool_t::general_tool[TOOL_QUERY], welt->get_active_player() );
		}
	}
	selected = id;
	for(  uint32 i = 0;  i < ids.get_count();  i++  ) {
		if(  ids[i] == id  ) {
			list.set_selection( i );
			list.show_selection( i );
		}
	}
	update_card();
}


void regions_frame_t::update_stats()
{
	last_count_time = dr_time();
	land_count = region_manager_t::get_land_count();
	lb_stats.buf().clear();
	if(  selected  ) {
		uint32 n_towns = 0;
		sint64 people = 0;
		FOR( weighted_vector_tpl<stadt_t*>, const s, welt->get_cities() ) {
			for(  uint16 id = s->get_region();  id != 0;  id = region_manager_t::get_parent( id )  ) {
				if(  id == selected  ) {
					n_towns++;
					people += s->get_einwohner();
					break;
				}
			}
		}
		lb_stats.buf().printf( "%u %s, ", n_towns, translator::translate( n_towns == 1 ? "town" : "towns" ) );
		lb_stats.buf().append( (double)people, 0 );
		lb_stats.buf().printf( " %s, ", translator::translate( "inhabitants" ) );
		lb_stats.buf().append( (double)region_manager_t::count_tiles( selected ), 0 );
		lb_stats.buf().printf( " %s", translator::translate( "tiles" ) );
	}
	lb_stats.update();
	if(  get_windowsize().w > 0  ) {
		set_windowsize( get_windowsize() );
	}
}


void regions_frame_t::update_card()
{
	const region_t *r = region_manager_t::get( selected );
	const bool may = !env_t::networkmode;
	if(  r  ) {
		if(  card_region != selected  ) {
			// the texts only when another region is chosen, so typing is not overwritten
			card_region = selected;
			tstrncpy( name, r->name.c_str(), sizeof( name ) );
			name_input.set_text( name, sizeof( name ) );
			tstrncpy( code, r->code.c_str() ? r->code.c_str() : "", sizeof( code ) );
			code_input.set_text( code, sizeof( code ) );
		}
		lb_path.buf().clear();
		const uint16 parent = r->parent;
		if(  parent  ) {
			region_manager_t::append_path( lb_path.buf(), parent, " > " );
			lb_path.buf().append( " > " );
		}
		lb_path.buf().append( r->name.c_str() );
		const char *level = region_manager_t::get_level_name( r->depth );
		if(  *level  ) {
			lb_path.buf().printf( " (%s)", level );
		}
		jump.set_targetpos( r->label != koord::invalid ? r->label : koord::invalid );
		jump.enable( r->label != koord::invalid );
	}
	else {
		card_region = 0;
		name[0] = code[0] = 0;
		name_input.set_text( name, sizeof( name ) );
		code_input.set_text( code, sizeof( code ) );
		lb_path.buf().clear();
		lb_path.buf().append( translator::translate( "Choose a region in the list." ) );
		jump.enable( false );
	}
	lb_path.update();
	name_input.set_visible( r != NULL );
	code_input.set_visible( r != NULL );

	const bool bottom = r  &&  region_manager_t::is_bottom( selected );
	const bool tool = tool_edit_region_t::is_active()  &&  tool_edit_region_t::get_region() == selected;
	paint.enable( bottom  &&  may );
	outline.enable( bottom  &&  may );
	towns.enable( bottom  &&  may );
	paint.pressed = tool  &&  tool_edit_region_t::get_mode() == tool_edit_region_t::BRUSH;
	outline.pressed = tool  &&  tool_edit_region_t::get_mode() == tool_edit_region_t::OUTLINE;
	towns.pressed = tool  &&  tool_edit_region_t::get_mode() == tool_edit_region_t::TOWNS;
	undo.enable( region_manager_t::can_undo()  &&  may );
	add_child.enable( r  &&  r->depth < region_manager_t::MAX_DEPTH  &&  may );
	merge.enable( r != NULL  &&  may );
	move.enable( r != NULL  &&  may );
	add_top.enable( may );
	const bool picking_now = tool_edit_region_t::is_active()  &&  tool_edit_region_t::get_listener() == this;
	if(  !picking_now  ) {
		picking = PICK_NONE;
	}
	merge.pressed = picking == PICK_MERGE;
	move.pressed = picking == PICK_MOVE;

	lb_hint.buf().clear();
	if(  !may  ) {
		lb_hint.buf().append( translator::translate( "Regions can only be edited in a single player game." ) );
	}
	else if(  r  &&  !bottom  ) {
		lb_hint.buf().append( translator::translate( "The land belongs to the sub-regions: choose one to paint." ) );
	}
	else if(  picking == PICK_MERGE  ) {
		lb_hint.buf().printf( translator::translate( "Click the region %s merges into, on the map or the minimap." ), r ? r->name.c_str() : "" );
	}
	else if(  picking == PICK_MOVE  ) {
		lb_hint.buf().printf( translator::translate( "Click the region %s goes under, on the map or the minimap." ), r ? r->name.c_str() : "" );
	}
	else if(  region_manager_t::has_snapshot()  ) {
		lb_hint.buf().append( translator::translate( "Dashed: the borders when this window opened." ) );
	}
	lb_hint.update();
	update_stats();
	// labels and inputs changed size or came into view: lay the window out again
	if(  get_windowsize().w > 0  ) {
		set_windowsize( get_windowsize() );
	}
}


void regions_frame_t::draw( scr_coord pos, scr_size size )
{
	if(  change_count != region_manager_t::get_change_count()  ||  city_count != welt->get_cities().get_count()  ) {
		fill();
		update_card();
	}
	else if(  land_count != region_manager_t::get_land_count()  &&  dr_time() - last_count_time > 1000  ) {
		update_stats();
	}
	// the buttons follow the tool (it may have been put away on the map)
	const bool tool = tool_edit_region_t::is_active();
	if(  paint.pressed != (tool  &&  tool_edit_region_t::get_mode() == tool_edit_region_t::BRUSH  &&  tool_edit_region_t::get_region() == selected)
		||  outline.pressed != (tool  &&  tool_edit_region_t::get_mode() == tool_edit_region_t::OUTLINE  &&  tool_edit_region_t::get_region() == selected)
		||  towns.pressed != (tool  &&  tool_edit_region_t::get_mode() == tool_edit_region_t::TOWNS  &&  tool_edit_region_t::get_region() == selected)
		||  (picking != PICK_NONE  &&  !(tool  &&  tool_edit_region_t::get_listener() == this))
		||  undo.enabled() != (region_manager_t::can_undo()  &&  !env_t::networkmode)  ) {
		update_card();
	}
	gui_frame_t::draw( pos, size );
}


bool regions_frame_t::action_triggered( gui_action_creator_t *comp, value_t v )
{
	if(  comp == &list  ) {
		const sint32 i = v.i;
		if(  i >= 0  &&  (uint32)i < ids.get_count()  ) {
			select( ids[i] );
		}
		return true;
	}
	if(  env_t::networkmode  ) {
		return true;
	}
	if(  comp == &add_top  ||  comp == &add_child  ) {
		uint16 id = 0;
		const char *err = region_manager_t::add_region( translator::translate( "New region" ), comp == &add_top ? 0 : selected, "", id );
		if(  err  ) {
			create_win( new news_img( translator::translate( err ) ), w_time_delete, magic_none );
			return true;
		}
		region_manager_t::after_change( welt );
		fill();
		select( id );
		set_focus( &name_input );
		return true;
	}
	if(  comp == &undo  ) {
		region_manager_t::undo_stroke();
		region_manager_t::after_change( welt );
		update_card();
		return true;
	}
	if(  comp == &brush  ) {
		tool_edit_region_t::set_brush_size( (uint8)brush.get_value() );
		if(  tool_edit_region_t::is_active()  &&  tool_edit_region_t::get_mode() == tool_edit_region_t::BRUSH  ) {
			tool_edit_region_t::start( tool_edit_region_t::BRUSH, selected );
		}
		return true;
	}
	if(  !region_manager_t::get( selected )  ) {
		return true;
	}
	if(  comp == &name_input  ) {
		if(  name[0]  &&  strcmp( name, region_manager_t::get_name( selected ) )  ) {
			region_manager_t::rename( selected, name );
			region_manager_t::after_change( welt );
		}
	}
	else if(  comp == &code_input  ) {
		const region_t *r = region_manager_t::get( selected );
		if(  strcmp( code, r->code.c_str() ? r->code.c_str() : "" )  ) {
			region_manager_t::set_code( selected, code );
			region_manager_t::after_change( welt );
		}
	}
	else if(  comp == &paint  ||  comp == &outline  ||  comp == &towns  ) {
		const tool_edit_region_t::mode_t m = comp == &paint ? tool_edit_region_t::BRUSH : comp == &outline ? tool_edit_region_t::OUTLINE : tool_edit_region_t::TOWNS;
		if(  tool_edit_region_t::is_active()  &&  tool_edit_region_t::get_mode() == m  &&  tool_edit_region_t::get_region() == selected  ) {
			welt->set_tool( tool_t::general_tool[TOOL_QUERY], welt->get_active_player() );
		}
		else {
			picking = PICK_NONE;
			tool_edit_region_t::start( m, selected );
		}
		update_card();
	}
	else if(  comp == &merge  ||  comp == &move  ) {
		const pick_t p = comp == &merge ? PICK_MERGE : PICK_MOVE;
		if(  picking == p  ) {
			picking = PICK_NONE;
			tool_edit_region_t::forget_listener( this );
		}
		else if(  tool_edit_region_t::start( tool_edit_region_t::PICK, 0, this )  ) {
			picking = p;
		}
		update_card();
	}
	return true;
}


uint8 regions_frame_t::get_pick_depth() const
{
	const uint8 d = region_manager_t::get_depth( selected );
	if(  picking == PICK_MOVE  ) {
		return d > 1 ? d - 1 : 1;
	}
	return d ? d : 1;
}


void regions_frame_t::append_pick_hint( cbuffer_t &buf, uint16 id )
{
	if(  id == selected  ) {
		buf.append( translator::translate( " - this region" ) );
	}
	else if(  picking == PICK_MERGE  ) {
		buf.printf( translator::translate( " - click: %s merges into it" ), region_manager_t::get_name( selected ) );
	}
	else if(  picking == PICK_MOVE  ) {
		buf.printf( translator::translate( " - click: %s goes under it" ), region_manager_t::get_name( selected ) );
	}
}


bool regions_frame_t::region_picked( uint16 id, koord )
{
	if(  id == selected  ||  !region_manager_t::get( selected )  ) {
		return false;   // keep picking
	}
	const char *err = picking == PICK_MERGE ? region_manager_t::merge_region( selected, id ) : region_manager_t::move_region( selected, id );
	if(  err  ) {
		create_win( new news_img( translator::translate( err ) ), w_time_delete, magic_none );
		return false;
	}
	const uint16 keep = picking == PICK_MERGE ? id : selected;
	picking = PICK_NONE;
	region_manager_t::after_change( welt );
	fill();
	selected = keep;
	fill();
	update_card();
	return true;
}
