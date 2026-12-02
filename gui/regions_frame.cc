/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "regions_frame.h"

#include "../simworld.h"
#include "../simcity.h"
#include "../dataobj/regions.h"
#include "../dataobj/translator.h"
#include "../utils/cbuffer_t.h"
#include "components/gui_button.h"
#include "region_overlay.h"


/// one region: a button to its name on the map, then the name with its towns and inhabitants, indented by depth
class region_row_t : public gui_aligned_container_t, public gui_scrolled_list_t::scrollitem_t
{
	gui_label_buf_t label;
	plainstring text;
public:
	region_row_t( uint16 id, uint32 towns, sint64 inhabitants )
	{
		set_table_layout( 3, 1 );
		const region_t *r = region_manager_t::get( id );
		button_t *b = new_component<button_t>();
		b->set_typ( button_t::posbutton_automatic );
		b->set_targetpos( r->label != koord::invalid ? r->label : koord( 0, 0 ) );
		b->enable( r->label != koord::invalid );
		cbuffer_t &buf = label.buf();
		for(  uint8 d = 1;  d < r->depth;  d++  ) {
			buf.append( "    " );
		}
		buf.append( r->name.c_str() );
		if(  r->code.c_str()  &&  *r->code.c_str()  ) {
			buf.printf( " [%s]", r->code.c_str() );
		}
		text = buf.get_str();
		buf.printf( ": %u ", towns );
		buf.append( translator::translate( towns == 1 ? "town" : "towns" ) );
		buf.append( ", " );
		buf.append( (double)inhabitants, 0 );
		buf.printf( " %s", translator::translate( "inhabitants" ) );
		label.set_color( region_overlay_t::get_color( id ) );
		label.update();
		add_component( &label );
		new_component<gui_fill_t>();
	}
	char const* get_text() const OVERRIDE { return text.c_str(); }
};


regions_frame_t::regions_frame_t() :
	gui_frame_t( translator::translate( "Regions" ) ),
	list( gui_scrolled_list_t::windowskin, NULL )
{
	set_table_layout( 1, 0 );
	add_component( &summary );
	add_component( &list );
	change_count = 0;
	city_count = 0;
	fill();
	set_resizemode( diagonal_resize );
	list.set_maximize( true );
	reset_min_windowsize();
	set_windowsize( scr_size( D_DEFAULT_WIDTH, D_DEFAULT_HEIGHT ) );
}


void regions_frame_t::fill()
{
	change_count = region_manager_t::get_change_count();
	city_count = world()->get_cities().get_count();
	list.clear_elements();
	const uint16 n = region_manager_t::get_count();
	vector_tpl<uint32> towns( n );
	vector_tpl<sint64> inhabitants( n );
	for(  uint16 i = 0;  i < n;  i++  ) {
		towns.append( 0 );
		inhabitants.append( 0 );
	}
	FOR( weighted_vector_tpl<stadt_t*>, const s, world()->get_cities() ) {
		for(  uint16 id = s->get_region();  id != 0;  id = region_manager_t::get( id )->parent  ) {
			towns[id]++;
			inhabitants[id] += s->get_einwohner();
		}
	}
	// depth first, children in the order of the file
	vector_tpl<uint16> stack;
	for(  sint32 id = n - 1;  id >= 1;  id--  ) {
		if(  region_manager_t::get( id )->parent == 0  ) {
			stack.append( id );
		}
	}
	while(  !stack.empty()  ) {
		const uint16 id = stack.pop_back();
		list.new_component<region_row_t>( id, towns[id], inhabitants[id] );
		for(  sint32 c = n - 1;  c >= 1;  c--  ) {
			if(  region_manager_t::get( c )->parent == id  ) {
				stack.append( c );
			}
		}
	}
	summary.buf().printf( "%u %s", (unsigned)(n > 0 ? n - 1 : 0), translator::translate( "regions" ) );
	if(  region_manager_t::is_empty()  ) {
		summary.buf().clear();
		summary.buf().append( translator::translate( "This game has no regions (simutrans -regions FILE)." ) );
	}
	summary.update();
	list.set_size( list.get_size() );
}


void regions_frame_t::draw( scr_coord pos, scr_size size )
{
	if(  change_count != region_manager_t::get_change_count()  ||  city_count != world()->get_cities().get_count()  ) {
		fill();
	}
	gui_frame_t::draw( pos, size );
}
