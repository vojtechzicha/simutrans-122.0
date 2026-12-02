/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "citylist_frame_t.h"
#include "regions_frame.h"
#include "region_overlay.h"
#include "simwin.h"
#include "../dataobj/regions.h"
#include "../utils/cbuffer_t.h"
#include "citylist_stats_t.h"


#include "../player/simplay.h"
#include "../dataobj/translator.h"
#include "../simcolor.h"
#include "../dataobj/environment.h"
#include "../utils/cbuffer_t.h"
#include "components/gui_button_to_chart.h"
#include "components/gui_scrolled_list.h"


/**
 * This variable defines the sort order (ascending or descending)
 * Values: 1 = ascending, 2 = descending)
 */
bool citylist_frame_t::sortreverse = false;

const char *citylist_frame_t::sort_text[citylist_stats_t::SORT_MODES] = {
	"Name",
	"citicens",
	"Growth"
};

const char citylist_frame_t::hist_type[karte_t::MAX_WORLD_COST][20] =
{
	"citicens",
	"Growth",
	"Towns",
	"Factories",
	"Convoys",
	"Verkehrsteilnehmer",
	"ratio_pax",
	"Passagiere",
	"sended",
	"Post",
	"Arrived",
	"Goods"
};

const uint8 citylist_frame_t::hist_type_color[karte_t::MAX_WORLD_COST] =
{
	COL_WHITE,
	COL_DARK_GREEN,
	COL_LIGHT_PURPLE,
	71,
	COL_TURQUOISE,
	COL_OPS_PROFIT,
	COL_LIGHT_BLUE,
	COL_SOFT_BLUE,
	COL_LIGHT_YELLOW,
	COL_YELLOW,
	COL_LIGHT_BROWN,
	COL_BROWN
};

const uint8 citylist_frame_t::hist_type_type[karte_t::MAX_WORLD_COST] =
{
	STANDARD,
	STANDARD,
	STANDARD,
	STANDARD,
	STANDARD,
	STANDARD,
	PERCENT,
	STANDARD,
	PERCENT,
	STANDARD,
	PERCENT,
	STANDARD
};

class playername_const_scroll_item_t : public gui_scrolled_list_t::const_text_scrollitem_t {
public:
	const uint8 player_nr;

	playername_const_scroll_item_t( player_t *pl ) : gui_scrolled_list_t::const_text_scrollitem_t( pl->get_name(), color_idx_to_rgb(pl->get_player_color1()+env_t::gui_player_color_dark) ), player_nr(pl->get_player_nr()) { }
};


citylist_frame_t::citylist_frame_t() :
	gui_frame_t(translator::translate("City list")),
	scrolly(gui_scrolled_list_t::windowskin, citylist_stats_t::compare)
{
	old_city_count = 0;

	set_table_layout(1,0);

	add_component(&citizens);

	add_component(&main);
	main.add_tab( &list, translator::translate("City list") );

	list.set_table_layout(1,0);
	list.new_component<gui_label_t>("hl_txt_sort");

	list.add_table(4,0);
	sortedby.init(button_t::roundbox, sort_text[citylist_stats_t::sort_mode & 0x1F]);
	sortedby.add_listener(this);
	list.add_component(&sortedby);

	sorteddir.init(button_t::roundbox, citylist_stats_t::sort_mode > citylist_stats_t::SORT_MODES ? "hl_btn_sort_desc" : "hl_btn_sort_asc");
	sorteddir.add_listener(this);
	list.add_component(&sorteddir);

	filter_by_owner.init( button_t::square_automatic, "Served by" );
	filter_by_owner.add_listener(this);
	filter_by_owner.set_tooltip( "At least one stop is connected to the town" );
	list.add_component(&filter_by_owner);

	for( int i = 0; i < MAX_PLAYER_COUNT; i++ ) {
		if( player_t *pl=welt->get_player(i) ) {
			filterowner.new_component<playername_const_scroll_item_t>(pl);
			if( pl == welt->get_active_player() ) {
				filterowner.set_selection( filterowner.count_elements()-1 );
			}
		}
	}
	filterowner.add_listener(this);
	list.add_component(&filterowner);

	// fork, regions: the towns of one region, and the window with all regions
	region_change_count = 0xFFFFFFFFu;
	filter_region = 0;
	region_filter_row.set_table_layout( 5, 1 );
	region_filter_row.new_component<gui_label_t>( "Region:" );
	region_filter_row.add_component( &filter_color );
	filter_badge.init( button_t::roundbox_state | button_t::flexible, NULL );
	filter_badge.set_tooltip( translator::translate( "Click, then click a region on the map or the minimap: only its towns" ) );
	filter_badge.add_listener( this );
	region_filter_row.add_component( &filter_badge );
	filter_up.set_typ( button_t::arrowup );
	filter_up.set_tooltip( translator::translate( "The region above" ) );
	filter_up.add_listener( this );
	region_filter_row.add_component( &filter_up );
	filter_all.init( button_t::roundbox, "All" );
	filter_all.add_listener( this );
	region_filter_row.add_component( &filter_all );
	list.add_component( &region_filter_row, 3 );
	show_regions.init( button_t::roundbox, "Regions" );
	show_regions.set_tooltip( translator::translate( "The regions and their editor" ) );
	show_regions.add_listener( this );
	list.add_component( &show_regions, 1 );
	update_region_filter();

	list.end_table();
	list.add_component(&scrolly);
	fill_list();

	main.add_tab( &statistics, translator::translate("Chart") );

	statistics.set_table_layout(1,0);
	statistics.add_component(&year_month_tabs);

	year_month_tabs.add_tab(&container_year, translator::translate("Years"));
	year_month_tabs.add_tab(&container_month, translator::translate("Months"));
	// .. put the same buttons in both containers
	button_t* buttons[karte_t::MAX_WORLD_COST];

	container_year.set_table_layout(1,0);
	container_year.add_component(&chart);
	chart.set_dimension(12, karte_t::MAX_WORLD_COST*MAX_WORLD_HISTORY_YEARS);
	chart.set_background(SYSCOL_CHART_BACKGROUND);
	chart.set_min_size(scr_size(0, 8*LINESPACE));

	container_year.add_table(4,3);
	for (int i = 0; i<karte_t::MAX_WORLD_COST; i++) {
		sint16 curve = chart.add_curve(color_idx_to_rgb(hist_type_color[i]), welt->get_finance_history_year(), karte_t::MAX_WORLD_COST, i, MAX_WORLD_HISTORY_YEARS, hist_type_type[i], false, true, (i==1) ? 1 : 0 );
		// add button
		buttons[i] = container_year.new_component<button_t>();
		buttons[i]->init(button_t::box_state_automatic | button_t::flexible, hist_type[i]);
		buttons[i]->background_color = color_idx_to_rgb(hist_type_color[i]);
		buttons[i]->pressed = false;

		button_to_chart.append(buttons[i], &chart, curve);
	}
	container_year.end_table();

	container_month.set_table_layout(1,0);
	container_month.add_component(&mchart);
	mchart.set_dimension(12, karte_t::MAX_WORLD_COST*MAX_WORLD_HISTORY_MONTHS);
	mchart.set_background(SYSCOL_CHART_BACKGROUND);
	mchart.set_min_size(scr_size(0, 8*LINESPACE));

	container_month.add_table(4,3);
	for (int i = 0; i<karte_t::MAX_WORLD_COST; i++) {
		sint16 curve = mchart.add_curve(color_idx_to_rgb(hist_type_color[i]), welt->get_finance_history_month(), karte_t::MAX_WORLD_COST, i, MAX_WORLD_HISTORY_MONTHS, hist_type_type[i], false, true, (i==1) ? 1 : 0 );

		// add button
		container_month.add_component(buttons[i]);
		button_to_chart.append(buttons[i], &mchart, curve);
	}
	container_month.end_table();

	update_label();

	set_resizemode(diagonal_resize);
	scrolly.set_maximize(true);
	reset_min_windowsize();
}


void citylist_frame_t::update_label()
{
	citizens.buf().append( translator::translate("Total inhabitants:") );
	citizens.buf().append( welt->get_finance_history_month()[0], 0 );
	citizens.update();
}


citylist_frame_t::~citylist_frame_t()
{
	tool_edit_region_t::forget_listener( this );
}


void citylist_frame_t::update_region_filter()
{
	region_change_count = region_manager_t::get_change_count();
	if(  filter_region  &&  !region_manager_t::get( filter_region )  ) {
		filter_region = 0;   // merged away
	}
	region_filter_row.set_visible( !region_manager_t::is_empty() );
	filter_color.set_color( filter_region ? region_overlay_t::get_color( filter_region ) : color_idx_to_rgb( COL_GREY3 ) );
	filter_badge.set_text( filter_region ? region_manager_t::get_name( filter_region ) : "All regions" );
	filter_badge.pressed = tool_edit_region_t::is_active()  &&  tool_edit_region_t::get_listener() == this;
	filter_up.enable( region_manager_t::get_parent( filter_region ) != 0 );
	filter_all.enable( filter_region != 0 );
	if(  get_windowsize().w > 0  ) {
		set_windowsize( get_windowsize() );
	}
}


bool citylist_frame_t::region_picked( uint16 id, koord )
{
	filter_region = id;
	update_region_filter();
	fill_list();
	return true;
}


void citylist_frame_t::append_pick_hint( cbuffer_t &buf, uint16 )
{
	buf.append( translator::translate( " - click: show its towns" ) );
}


void citylist_frame_t::fill_list()
{
	old_city_count = world()->get_cities().get_count();
	scrolly.clear_elements();
	player_t *pl = (filter_by_owner.pressed  &&  filterowner.get_selection()>0) ? world()->get_player(filterowner.get_selection()) : NULL;
	const uint16 region = region_manager_t::get( filter_region ) ? filter_region : 0;
	FOR( const weighted_vector_tpl<stadt_t *>, city, world()->get_cities() ) {
		// fork, regions: the town lies in the chosen region (or below it)
		if(  region  &&  region_manager_t::get_ancestor( city->get_region(), region_manager_t::get_depth( region ) ) != region  ) {
			continue;
		}
		if( pl == NULL || city->is_within_players_network( pl ) ) {
			scrolly.new_component<citylist_stats_t>( city );
		}
	}
	scrolly.sort(0);
	scrolly.set_size( scrolly.get_size());
}


bool citylist_frame_t::action_triggered( gui_action_creator_t *comp, value_t)
{
	if(comp == &sortedby) {
		int i = citylist_stats_t::sort_mode & ~citylist_stats_t::SORT_REVERSE;
		i = (i + 1) % citylist_stats_t::SORT_MODES;
		sortedby.set_text(sort_text[i]);
		citylist_stats_t::sort_mode = (citylist_stats_t::sort_mode_t)(i | (citylist_stats_t::sort_mode & citylist_stats_t::SORT_REVERSE));
		scrolly.sort(0);
	}
	else if(comp == &sorteddir) {
		bool reverse = citylist_stats_t::sort_mode <= citylist_stats_t::SORT_MODES;
		sorteddir.set_text(reverse ? "hl_btn_sort_desc" : "hl_btn_sort_asc");
		citylist_stats_t::sort_mode = (citylist_stats_t::sort_mode_t)((citylist_stats_t::sort_mode & ~citylist_stats_t::SORT_REVERSE) + (reverse*citylist_stats_t::SORT_REVERSE) );
		scrolly.sort(0);
	}
	else if(comp == &filterowner) {
		if(  filter_by_owner.pressed ) {
			fill_list();
		}
	}
	else if( comp == &filter_by_owner ) {
		fill_list();
	}
	else if(  comp == &filter_badge  ) {
		if(  tool_edit_region_t::is_active()  &&  tool_edit_region_t::get_listener() == this  ) {
			tool_edit_region_t::forget_listener( this );
		}
		else {
			tool_edit_region_t::start( tool_edit_region_t::PICK, 0, this );
		}
		update_region_filter();
	}
	else if(  comp == &filter_up  ||  comp == &filter_all  ) {
		filter_region = comp == &filter_up ? region_manager_t::get_parent( filter_region ) : 0;
		update_region_filter();
		fill_list();
	}
	else if(  comp == &show_regions  ) {
		create_win( new regions_frame_t(), w_info, magic_regions_frame );
	}
	return true;
}


void citylist_frame_t::draw(scr_coord pos, scr_size size)
{
	welt->update_history();

	if(  region_change_count != region_manager_t::get_change_count()  ||  filter_badge.pressed != (tool_edit_region_t::is_active()  &&  tool_edit_region_t::get_listener() == this)  ) {
		update_region_filter();
		fill_list();
	}
	if(  world()->get_cities().get_count() != old_city_count  ) {
		fill_list();
	}
	update_label();

	gui_frame_t::draw(pos, size);
}
