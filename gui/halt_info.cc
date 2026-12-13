/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <algorithm>

#include "halt_info.h"
#include "platform_cards.h"
#include "components/gui_button_to_chart.h"
#include "components/gui_numberinput.h"

#include "../simworld.h"
#include "../simware.h"
#include "../simcolor.h"
#include "../simconvoi.h"
#include "../simfab.h"
#include "../simintr.h"
#include "../display/simgraph.h"
#include "../display/viewport.h"
#include "../simmenu.h"
#include "../simtool.h"
#include "../simskin.h"
#include "../simline.h"

#include "../freight_list_sorter.h"

#include "../dataobj/schedule.h"
#include "../dataobj/environment.h"
#include "../dataobj/translator.h"
#include "../dataobj/loadsave.h"

#include "../player/simplay.h"

#include "../vehicle/simvehicle.h"

#include "../utils/simstring.h"
#include "../utils/cbuffer_t.h"
#include "../network/live_server.h"
#include "../sys/simsys.h"

#include "../descriptor/skin_desc.h"


#define CHART_HEIGHT (100)

/**
 * Window with destination information for a stop
 */
class gui_departure_board_t : public gui_aligned_container_t
{
	// helper class to compute departure board
	class dest_info_t {
	public:
		bool compare( const dest_info_t &other ) const;
		halthandle_t halt;
		sint32 delta_ticks;
		convoihandle_t cnv;

		dest_info_t() : delta_ticks(0) {}
		dest_info_t( halthandle_t h, sint32 d_t, convoihandle_t c) : halt(h), delta_ticks(d_t), cnv(c) {}
		bool operator == (const dest_info_t &other) const { return ( this->cnv==other.cnv ); }
	};

	static bool compare_hi(const dest_info_t &a, const dest_info_t &b) { return a.delta_ticks <= b.delta_ticks; }
	static karte_ptr_t welt;

	vector_tpl<dest_info_t> destinations;
	vector_tpl<dest_info_t> origins;

	uint32 calc_ticks_until_arrival( convoihandle_t cnv );

	// fork, coupling: adds the stop the train coupled behind cnv goes to, if it differs from next_halt
	void add_coupled_destination( halthandle_t halt, convoihandle_t cnv, halthandle_t next_halt, sint32 delta_ticks );

	// fork: adds cnv if it is held at the platform of halt by its exit signal
	void add_held_departure( halthandle_t halt, convoihandle_t cnv );

	void insert_image(convoihandle_t cnv);

public:

	// if nothing changed, this is the next refresh to recalculate the content of the departure board
	sint8 next_refresh;

	gui_departure_board_t() : gui_aligned_container_t()
	{
		next_refresh = -1;
		set_table_layout(3,0);
	}

	void update_departures(halthandle_t halt);

	scr_size get_max_size() const OVERRIDE { return get_min_size(); }
};

// all connections
class gui_halt_detail_t : public gui_aligned_container_t
{
	/**
	 * Button to open line window
	 */
	class gui_line_button_t : public button_t, public action_listener_t
	{
		static karte_ptr_t welt;
		linehandle_t line;
	public:
		gui_line_button_t(linehandle_t line) : button_t()
		{
			this->line = line;
			init(button_t::posbutton, NULL);
			add_listener(this);
		}

		bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE
		{
			player_t *player = welt->get_active_player();
			if(  player == line->get_owner()  ) {
				player->simlinemgmt.show_lineinfo(player, line);
			}
			return true;
		}

		void draw(scr_coord offset) OVERRIDE
		{
			if (line->get_owner() == welt->get_active_player()) {
				button_t::draw(offset);
			}
		}
	};

	/**
	 * Button to open convoi window
	 */
	class gui_convoi_button_t : public button_t, public action_listener_t
	{
		convoihandle_t convoi;
	public:
		gui_convoi_button_t(convoihandle_t convoi) : button_t() {
			this->convoi = convoi;
			init(button_t::posbutton, NULL);
			add_listener(this);
		}

		bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE {
			convoi->open_info_window();
			return true;
		}
	};

private:
	static bool compare_connection(haltestelle_t::connection_t const& a, haltestelle_t::connection_t const& b)
	{
		return strcmp(a.halt->get_name(), b.halt->get_name()) <=0;
	}

	static bool compare_line (linehandle_t a, linehandle_t b)
	{
		return a->get_linetype() == b->get_linetype() ?
			strcmp(a->get_name(), b->get_name()) <= 0
			: strcmp(a->get_linetype_name(a->get_linetype()), b->get_linetype_name(b->get_linetype())) <= 0;
	}

	uint32 cached_line_count;
	uint32 cached_convoy_count;

	void insert_empty_row() {
		new_component<gui_label_t>("     ");
		new_component<gui_empty_t>();
	}

	void insert_show_nothing() {
		new_component<gui_empty_t>();
		new_component<gui_label_t>("keine");
	}

public:
	uint8 destination_counter; // last destination counter of the halt; if mismatch to current, then redraw destinations

	gui_halt_detail_t(halthandle_t h) : gui_aligned_container_t()
	{
		destination_counter = 0xFF;
		cached_line_count = 0xFFFFFFFFul;
		cached_convoy_count = 0xFFFFFFFFul;
		update_connections(h);
	}

	// will update if schedule or connection changed
	void update_connections(halthandle_t h);

	scr_size get_max_size() const OVERRIDE { return get_min_size(); }
};

/**
 * Fork, walking links: the Walking tab of the stop window (documentation/fork-features/walking-links.md). The links by
 * hand with their cost (0-8, or No walk), the automatic ones, and "Link to stop" to pick another stop on the map.
 */
class gui_walk_links_t : public gui_aligned_container_t, private action_listener_t
{
	static karte_ptr_t welt;
	halthandle_t halt;
	button_t pick;
	button_t split;
	gui_numberinput_t new_cost;
	uint32 signature;
	vector_tpl<halthandle_t> row_halt;
	vector_tpl<gui_numberinput_t *> row_cost;
	vector_tpl<button_t *> row_button;
	vector_tpl<bool> row_by_hand;

	uint32 make_signature() const
	{
		uint32 s = 0x811C9DC5u;
		FOR( vector_tpl<haltestelle_t::walk_link_t>, const& l, halt->get_hand_links() ) {
			s = (s ^ (l.halt.get_id() * 31u + l.cost)) * 16777619u;
		}
		s = (s ^ 0xABCDu) * 16777619u;
		FOR( vector_tpl<haltestelle_t::walk_link_t>, const& l, halt->get_walks() ) {
			if(  !l.by_hand  ) {
				s = (s ^ (l.halt.get_id() * 31u + l.cost)) * 16777619u;
			}
		}
		return s;
	}

	static void run_tool( const char *param )
	{
		tool_t *tool = create_tool( TOOL_WALK_LINK | GENERAL_TOOL );
		tool->set_default_param( param );
		welt->set_tool( tool, welt->get_active_player() );
		// init does the work and returns false, so it is safe to delete at once
		delete tool;
	}

	void add_row( halthandle_t other, uint8 cost, bool by_hand )
	{
		button_t *b = new_component<button_t>();
		b->init( button_t::posbutton_automatic, NULL );
		b->set_targetpos3d( other->get_basis_pos3d() );
		new_component<gui_label_t>( other->get_name() );
		gui_label_buf_t *d = new_component<gui_label_buf_t>();
		d->buf().printf( translator::translate( "%u tiles" ), (unsigned)haltestelle_t::get_tile_distance( halt, other ) );
		d->update();
		new_component<gui_label_t>( by_hand ? "by hand" : "automatic" );
		gui_numberinput_t *n = NULL;
		if(  by_hand  &&  cost != haltestelle_t::WALK_BLOCKED  ) {
			n = new_component<gui_numberinput_t>();
			n->init( cost, 0, haltestelle_t::WALK_COST_MAX, 1, false, 2 );
			n->add_listener( this );
		}
		else {
			new_component<gui_label_t>( cost == haltestelle_t::WALK_BLOCKED ? "No walk" : "8" );
		}
		button_t *r = new_component<button_t>();
		r->init( button_t::roundbox, by_hand ? "Remove link" : "No walk" );
		r->set_tooltip( translator::translate( by_hand ? "Remove this link" : "Block this automatic link" ) );
		r->add_listener( this );
		row_halt.append( other );
		row_cost.append( n );
		row_button.append( r );
		row_by_hand.append( by_hand );
	}

	void rebuild()
	{
		remove_all();
		row_halt.clear();
		row_cost.clear();
		row_button.clear();
		row_by_hand.clear();
		set_table_layout( 1, 0 );

		add_table( 4, 1 );
		{
			add_component( &split );
			add_component( &pick );
			new_component<gui_label_t>( "Walk of a new link" );
			add_component( &new_cost );
		}
		end_table();
		new_component<gui_label_t>( "Walk 0: one place with this stop; 8: as one more change" );

		add_table( 6, 0 );
		FOR( vector_tpl<haltestelle_t::walk_link_t>, const& l, halt->get_hand_links() ) {
			if(  l.halt.is_bound()  ) {
				add_row( l.halt, l.cost, true );
			}
		}
		FOR( vector_tpl<haltestelle_t::walk_link_t>, const& l, halt->get_walks() ) {
			if(  !l.by_hand  &&  l.halt.is_bound()  ) {
				add_row( l.halt, l.cost, false );
			}
		}
		end_table();
		if(  row_halt.empty()  ) {
			new_component<gui_label_t>( "No walking links." );
		}
		signature = make_signature();
		set_size( get_min_size() );
	}

public:
	gui_walk_links_t() : gui_aligned_container_t(), signature(0)
	{
		new_cost.init( 0, 0, haltestelle_t::WALK_COST_MAX, 1, false, 2 );
		split.init( button_t::roundbox_state, "Split off" );
		split.set_tooltip( translator::translate( "Click tiles of this stop on the map to make them a stop of their own, joined to this one by a walk of 0" ) );
		split.add_listener( this );
		pick.init( button_t::roundbox_state, "Link to stop" );
		pick.set_tooltip( translator::translate( "Click another stop on the map to link this one to it on foot" ) );
		pick.add_listener( this );
	}

	void set_halt( halthandle_t h )
	{
		halt = h;
		rebuild();
	}

	bool action_triggered( gui_action_creator_t *comp, value_t ) OVERRIDE
	{
		if(  !halt.is_bound()  ) {
			return true;
		}
		static char param[64];
		if(  comp == &split  ) {
			if(  tool_walk_link_t::is_picking_for( halt, 'x' )  ) {
				welt->set_tool( tool_t::general_tool[TOOL_QUERY], welt->get_active_player() );
			}
			else {
				// the tool keeps the pointer to this text
				static char split_param[16];
				sprintf( split_param, "x%u", halt.get_id() );
				tool_t *tool = tool_t::general_tool[TOOL_WALK_LINK];
				tool->set_default_param( split_param );
				welt->set_tool( tool, welt->get_active_player() );
			}
			return true;
		}
		if(  comp == &pick  ) {
			if(  tool_walk_link_t::is_picking_for( halt )  ) {
				welt->set_tool( tool_t::general_tool[TOOL_QUERY], welt->get_active_player() );
			}
			else {
				// the tool keeps the pointer to this text
				static char pick_param[32];
				sprintf( pick_param, "p%u,%d", halt.get_id(), (int)new_cost.get_value() );
				tool_t *tool = tool_t::general_tool[TOOL_WALK_LINK];
				tool->set_default_param( pick_param );
				welt->set_tool( tool, welt->get_active_player() );
			}
			return true;
		}
		for(  uint32 i=0;  i<row_halt.get_count();  i++  ) {
			if(  row_halt[i].is_bound()  &&  comp == row_cost[i]  ) {
				sprintf( param, "s%u,%u,%d", halt.get_id(), row_halt[i].get_id(), (int)row_cost[i]->get_value() );
				run_tool( param );
				return true;
			}
			if(  row_halt[i].is_bound()  &&  comp == row_button[i]  ) {
				if(  row_by_hand[i]  ) {
					sprintf( param, "r%u,%u", halt.get_id(), row_halt[i].get_id() );
				}
				else {
					sprintf( param, "s%u,%u,%d", halt.get_id(), row_halt[i].get_id(), (int)haltestelle_t::WALK_BLOCKED );
				}
				run_tool( param );
				return true;
			}
		}
		return true;
	}

	void draw( scr_coord offset ) OVERRIDE
	{
		if(  halt.is_bound()  &&  make_signature() != signature  ) {
			rebuild();
		}
		pick.pressed = tool_walk_link_t::is_picking_for( halt );
		split.pressed = tool_walk_link_t::is_picking_for( halt, 'x' );
		gui_aligned_container_t::draw( offset );
	}

	scr_size get_max_size() const OVERRIDE { return get_min_size(); }
};

karte_ptr_t gui_walk_links_t::welt;

karte_ptr_t gui_departure_board_t::welt;
karte_ptr_t gui_halt_detail_t::gui_line_button_t::welt;


// fork: this board lists freight only; passengers have their own boards (gui_departure_board_view_t)
static bool is_freight(convoihandle_t cnv)
{
	return gui_departure_board_view_t::get_kind( cnv ) == gui_departure_board_view_t::KIND_FREIGHT;
}


static const char *sort_text[4] = {
	"Zielort",
	"via",
	"via Menge",
	"Menge"
};

const char cost_type[MAX_HALT_COST][64] =
{
	"Happy",
	"Unhappy",
	"No Route",
	"hl_btn_sort_waiting",
	"Arrived",
	"Departed",
	"Convoys",
	"Walked"
};

const uint8 index_of_haltinfo[MAX_HALT_COST] = {
	HALT_HAPPY,
	HALT_UNHAPPY,
	HALT_NOROUTE,
	HALT_WAITING,
	HALT_ARRIVED,
	HALT_DEPARTED,
	HALT_CONVOIS_ARRIVED,
	HALT_WALKED
};

const uint8 cost_type_color[MAX_HALT_COST] =
{
	COL_HAPPY,
	COL_UNHAPPY,
	COL_NO_ROUTE,
	COL_WAITING,
	COL_ARRIVED,
	COL_DEPARTED,
	COL_CONVOI_COUNT,
	COL_LILAC
};

struct type_symbol_t {
	haltestelle_t::stationtyp type;
	const skin_desc_t **desc;
};

const type_symbol_t symbols[] = {
	{ haltestelle_t::railstation, &skinverwaltung_t::zughaltsymbol },
	{ haltestelle_t::loadingbay, &skinverwaltung_t::autohaltsymbol },
	{ haltestelle_t::busstop, &skinverwaltung_t::bushaltsymbol },
	{ haltestelle_t::dock, &skinverwaltung_t::schiffshaltsymbol },
	{ haltestelle_t::airstop, &skinverwaltung_t::airhaltsymbol },
	{ haltestelle_t::monorailstop, &skinverwaltung_t::monorailhaltsymbol },
	{ haltestelle_t::tramstop, &skinverwaltung_t::tramhaltsymbol },
	{ haltestelle_t::maglevstop, &skinverwaltung_t::maglevhaltsymbol },
	{ haltestelle_t::narrowgaugestop, &skinverwaltung_t::narrowgaugehaltsymbol }
};


// helper class
gui_halt_type_images_t::gui_halt_type_images_t(halthandle_t h)
{
	halt = h;
	set_table_layout(lengthof(symbols), 1);
	set_alignment(ALIGN_LEFT | ALIGN_CENTER_V);
	assert( lengthof(img_transport) == lengthof(symbols) );
	// indicator for supplied transport modes
	haltestelle_t::stationtyp const halttype = halt->get_station_type();
	for(uint i=0; i < lengthof(symbols); i++) {
		if ( *symbols[i].desc ) {
			add_component(img_transport + i);
			img_transport[i].set_image( (*symbols[i].desc)->get_image_id(0));
			img_transport[i].enable_offset_removal(true);
			img_transport[i].set_visible( (halttype & symbols[i].type) != 0);
		}
	}
}

void gui_halt_type_images_t::draw(scr_coord offset)
{
	haltestelle_t::stationtyp const halttype = halt->get_station_type();
	for(uint i=0; i < lengthof(symbols); i++) {
		img_transport[i].set_visible( (halttype & symbols[i].type) != 0);
	}
	gui_aligned_container_t::draw(offset);
}

// main class
halt_info_t::halt_info_t(halthandle_t halt) :
		gui_frame_t("", NULL),
		departure_board( new gui_departure_board_t()),
		halt_detail( new gui_halt_detail_t(halt)),
		text_freight(&freight_info),
		scrolly_freight(&container_freight, true, true),
		scrolly_departure(&board_view, true, true),
		scrolly_details(halt_detail, true, true),
		scrolly_platforms(&platforms_tab, true, true),
		walk_links( new gui_walk_links_t() ),
		scrolly_walk( walk_links, true, true ),
		scrolly_freight_departure(departure_board, true, true),
		view(koord3d::invalid, scr_size(max(64, get_base_tile_raster_width()), max(56, get_base_tile_raster_width() * 7 / 8)))
{
	board_kinds = 0xFF;
	board_shown = gui_departure_board_view_t::KIND_TRAINS;
	if (halt.is_bound()) {
		init(halt);
	}
}

void halt_info_t::init(halthandle_t halt)
{
	this->halt = halt;
	set_name(halt->get_name());
	set_owner(halt->get_owner() );

	halt->set_sortby( env_t::default_sortmode );

	set_table_layout(1,0);

	// top part
	add_table(2,1)->set_alignment(ALIGN_CENTER_H);
	{

		container_top = add_table(1,0);
		{
			// input name
			tstrncpy(edit_name, halt->get_name(), lengthof(edit_name));
			input.set_text(edit_name, lengthof(edit_name));
			input.add_listener(this);
			add_table(2,1);
			{
				add_component(&input);
				// fork: the name on another tile of the stop
				move_name.init( button_t::roundbox_state, "Move name" );
				move_name.set_tooltip( translator::translate( "Click a tile of this stop on the map to show its name there" ) );
				move_name.add_listener( this );
				add_component( &move_name );
			}
			end_table();

			// status images
			add_table(5,1)->set_alignment(ALIGN_CENTER_V);
			{
				add_component(&indicator_color);
				// indicator for enabled freight type
				img_enable[0].set_image(skinverwaltung_t::passengers->get_image_id(0));
				img_enable[1].set_image(skinverwaltung_t::mail->get_image_id(0));
				img_enable[2].set_image(skinverwaltung_t::goods->get_image_id(0));

				for(uint i=0; i<3; i++) {
					add_component(img_enable + i);
					img_enable[i].enable_offset_removal(true);
				}
				img_types = new_component<gui_halt_type_images_t>(halt);
			}
			end_table();
			// capacities
			add_table(6,1);
			{
				add_component(&lb_capacity[0]);
				if (welt->get_settings().is_separate_halt_capacities()) {
					new_component<gui_image_t>(skinverwaltung_t::passengers->get_image_id(0), 0, ALIGN_NONE, true);
					add_component(&lb_capacity[1]);
					new_component<gui_image_t>(skinverwaltung_t::mail->get_image_id(0), 0, ALIGN_NONE, true);
					add_component(&lb_capacity[2]);
					new_component<gui_image_t>(skinverwaltung_t::goods->get_image_id(0), 0, ALIGN_NONE, true);
				}
			}
			end_table();
			// happy / unhappy / no route
			add_table(6,1);
			{
				add_component(&lb_happy[0]);
				if (skinverwaltung_t::happy && skinverwaltung_t::unhappy && skinverwaltung_t::no_route) {
					new_component<gui_image_t>(skinverwaltung_t::happy->get_image_id(0), 0, ALIGN_NONE, true);
					add_component(&lb_happy[1]);
					new_component<gui_image_t>(skinverwaltung_t::unhappy->get_image_id(0), 0, ALIGN_NONE, true);
					add_component(&lb_happy[2]);
					new_component<gui_image_t>(skinverwaltung_t::no_route->get_image_id(0), 0, ALIGN_NONE, true);
				}
			}
			end_table();
		}
		end_table();

		add_component(&view);
		view.set_location(halt->get_basis_pos3d());
	}
	end_table();


	// tabs: waiting, departure, chart

	add_component(&switch_mode);
	switch_mode.add_listener(this);
	switch_mode.add_tab(&scrolly_freight, translator::translate("Hier warten/lagern:"));

	// list of waiting cargo
	// sort mode
	container_freight.set_table_layout(1,0);
	container_freight.add_table(2,1);
	container_freight.new_component<gui_label_t>("Sort waiting list by");

	// added sort_button
	sort_button.init(button_t::roundbox, sort_text[env_t::default_sortmode]);
	sort_button.set_tooltip("Sort waiting list by");
	sort_button.add_listener(this);
	container_freight.add_component(&sort_button);
	container_freight.end_table();

	container_freight.add_component(&text_freight);

	// departure board (fork: passenger trains, other passenger vehicles and freight on their own boards)
	container_departure.set_table_layout(1,0);
	container_departure.add_table(3,1);
	{
		container_departure.add_component(&board_tabs);
		container_departure.new_component<gui_fill_t>();
		// fork: the same boards in the browser, for a second screen (the live viewer's #board page)
		open_board.init( button_t::roundbox, "In browser" );
		open_board.set_tooltip( translator::translate( "Opens this stop's departure boards in the web browser, large and live, for a second screen" ) );
		open_board.add_listener( this );
		container_departure.add_component( &open_board );
	}
	container_departure.end_table();
	container_departure.add_component(&scrolly_departure);
	container_departure.add_component(&scrolly_freight_departure);
	board_tabs.add_listener(this);
	board_view.set_halt(halt);
	update_board_tabs();
	switch_mode.add_tab(&container_departure, translator::translate("Departure board"));
	departure_board->update_departures(halt);
	departure_board->set_size( departure_board->get_min_size() );

	// fork, platforms: tracks and stands with their numbers and lines
	platforms_tab.set_halt( halt );
	switch_mode.add_tab( &scrolly_platforms, translator::translate( "Platforms" ) );
	platform_cards_t::window_opened( halt );

	// fork, walking links
	walk_links->set_halt( halt );
	switch_mode.add_tab( &scrolly_walk, translator::translate( "Walking" ) );

	// connection info
	switch_mode.add_tab(&scrolly_details, translator::translate("Connections"));
	halt_detail->update_connections(halt);
	halt_detail->set_size( halt_detail->get_min_size() );

	// chart
	switch_mode.add_tab(&container_chart, translator::translate("Chart"));
	container_chart.set_table_layout(1,0);

	chart.set_min_size(scr_size(0, CHART_HEIGHT));
	chart.set_dimension(12, 10000);
	chart.set_background(SYSCOL_CHART_BACKGROUND);
	container_chart.add_component(&chart);

	container_chart.add_table(4,2);
	for (int cost = 0; cost<MAX_HALT_COST; cost++) {
		uint16 curve = chart.add_curve(color_idx_to_rgb(cost_type_color[cost]), halt->get_finance_history(), MAX_HALT_COST, index_of_haltinfo[cost], MAX_MONTHS, 0, false, true, 0);

		button_t *b = container_chart.new_component<button_t>();
		b->init(button_t::box_state_automatic | button_t::flexible, cost_type[cost]);
		b->background_color = color_idx_to_rgb(cost_type_color[cost]);
		b->pressed = false;

		button_to_chart.append(b, &chart, curve);
	}
	container_chart.end_table();

	update_components();
	set_resizemode(diagonal_resize);
	reset_min_windowsize();
	set_windowsize(get_min_windowsize());
}


halt_info_t::~halt_info_t()
{
	if(  halt.is_bound()  &&  strcmp(halt->get_name(),edit_name)  &&  edit_name[0]  ) {
		// text changed => call tool
		cbuffer_t buf;
		buf.printf( "h%u,%s", halt.get_id(), edit_name );
		tool_t *tool = create_tool( TOOL_RENAME | SIMPLE_TOOL );
		tool->set_default_param( buf );
		welt->set_tool( tool, halt->get_owner() );
		// since init always returns false, it is safe to delete immediately
		delete tool;
	}
	// fork, platforms
	if(  halt.is_bound()  ) {
		platform_cards_t::window_closed( halt );
	}
	delete departure_board;
	delete halt_detail;
	delete walk_links;
}


koord3d halt_info_t::get_weltpos(bool)
{
	return halt->get_basis_pos3d();
}


bool halt_info_t::is_weltpos()
{
	return ( welt->get_viewport()->is_on_center(get_weltpos(false)));
}


void halt_info_t::update_components()
{
	indicator_color.set_color(halt->get_status_farbe());

	lb_capacity[0].buf().printf("%s: %u", translator::translate("Storage capacity"), halt->get_capacity(0));
	lb_capacity[0].update();
	lb_capacity[1].buf().printf("  %u", halt->get_capacity(1));
	lb_capacity[1].update();
	lb_capacity[2].buf().printf("  %u", halt->get_capacity(2));
	lb_capacity[2].update();

	if (skinverwaltung_t::happy && skinverwaltung_t::unhappy && skinverwaltung_t::no_route) {
		lb_happy[0].buf().printf("%s: %u", translator::translate("Passagiere"), halt->get_pax_happy());
		lb_happy[0].update();
		lb_happy[1].buf().printf("  %u", halt->get_pax_unhappy());
		lb_happy[1].update();
		lb_happy[2].buf().printf("  %u", halt->get_pax_no_route());
		lb_happy[2].update();
	}
	else {
		if(  has_character( 0x263A )  ) {
			utf8 happy[4], unhappy[4];
			happy[ utf16_to_utf8( 0x263A, happy ) ] = 0;
			unhappy[ utf16_to_utf8( 0x2639, unhappy ) ] = 0;
			lb_happy[0].buf().printf(translator::translate("Passengers %d %s, %d %s, %d no route"), halt->get_pax_happy(), happy, halt->get_pax_unhappy(), unhappy, halt->get_pax_no_route());
		}
		else if(  has_character( 0x30 )  ) {
			lb_happy[0].buf().printf(translator::translate("Passengers %d %c, %d %c, %d no route"), halt->get_pax_happy(), 30, halt->get_pax_unhappy(), 31, halt->get_pax_no_route());
		}
		else {
			lb_happy[0].buf().printf(translator::translate("Passengers %d %c, %d %c, %d no route"), halt->get_pax_happy(), '+', halt->get_pax_unhappy(), '-', halt->get_pax_no_route());
		}
		lb_happy[0].update();
	}

	img_enable[0].set_visible(halt->get_pax_enabled());
	img_enable[1].set_visible(halt->get_mail_enabled());
	img_enable[2].set_visible(halt->get_ware_enabled());
	container_top->set_size( container_top->get_size());

	// buffer update now only when needed by halt itself => dedicated buffer for this
	int old_len = freight_info.len();
	halt->get_freight_info(freight_info);
	if(  old_len != freight_info.len()  ) {
		text_freight.recalc_size();
		container_freight.set_size(container_freight.get_min_size());
	}

	if (switch_mode.get_aktives_tab() == &container_departure) {
		update_board_tabs();
		if(  board_shown == gui_departure_board_view_t::KIND_FREIGHT  ) {
			departure_board->update_departures(halt);
		}
		else {
			board_view.update();
		}
	}
	if (switch_mode.get_aktives_tab() == &scrolly_details) {
		halt_detail->update_connections(halt);
	}
	set_dirty();
}


// fork: one tab per kind of departures served here (trains, other passenger vehicles, freight), none
// if there is only one kind; the kind shown stays if it is still served
void halt_info_t::update_board_tabs()
{
	const uint8 kinds = gui_departure_board_view_t::get_kinds_at( halt );
	// a metro (rail on the city board) stops here: the other tab says so (bit 7, so that the name follows the setting)
	bool metro = false;
	FOR( vector_tpl<linehandle_t>, line, halt->registered_lines ) {
		metro |= line.is_bound()  &&  line->get_schedule()->is_rail()  &&  gui_departure_board_view_t::get_kind( line ) == gui_departure_board_view_t::KIND_OTHERS;
	}
	FOR( vector_tpl<convoihandle_t>, cnv, halt->registered_convoys ) {
		metro |= cnv.is_bound()  &&  cnv->get_schedule()  &&  cnv->get_schedule()->is_rail()  &&  gui_departure_board_view_t::get_kind( cnv ) == gui_departure_board_view_t::KIND_OTHERS;
	}
	if(  (kinds | (metro ? 0x80 : 0)) == board_kinds  ) {
		return;
	}
	board_kinds = kinds | (metro ? 0x80 : 0);
	static const char *tab_names[gui_departure_board_view_t::MAX_KINDS] = { "Trains", "Buses & trams", "Freight" };
	const char *others_name = metro ? "City transport" : tab_names[gui_departure_board_view_t::KIND_OTHERS];
	board_tabs.clear();
	int count = 0, shown = -1;
	for(  uint8 k = 0;  k < gui_departure_board_view_t::MAX_KINDS;  k++  ) {
		if(  kinds & (1 << k)  ) {
			board_tab_kind[count] = k;
			if(  k == board_shown  ) {
				shown = count;
			}
			board_tabs.add_tab( board_tab_body + count, translator::translate( k == gui_departure_board_view_t::KIND_OTHERS ? others_name : tab_names[k] ) );
			count++;
		}
	}
	if(  count == 0  ) {
		// nothing served: an empty passenger board (the tab panel needs a tab even when hidden)
		board_tab_kind[count] = gui_departure_board_view_t::KIND_TRAINS;
		board_tabs.add_tab( board_tab_body + count, translator::translate( tab_names[0] ) );
		count++;
	}
	board_tabs.set_visible( count > 1 );
	if(  shown < 0  ) {
		shown = 0;
	}
	board_tabs.set_active_tab_index( shown );
	show_board_kind( board_tab_kind[shown] );
}


void halt_info_t::show_board_kind(uint8 kind)
{
	board_shown = kind;
	const bool freight = kind == gui_departure_board_view_t::KIND_FREIGHT;
	if(  !freight  ) {
		board_view.set_kind( (gui_departure_board_view_t::kind_t)kind );
	}
	else {
		departure_board->next_refresh = -1;
		departure_board->update_departures( halt );
	}
	scrolly_departure.set_visible( !freight );
	scrolly_freight_departure.set_visible( freight );
	open_board.set_visible( !freight );
	container_departure.set_size( container_departure.get_size() );
}


/**
 * Draw new component. The values to be passed refer to the window
 * i.e. It's the screen coordinates of the window where the
 * component is displayed.
 */
void halt_info_t::draw(scr_coord pos, scr_size size)
{
	assert(halt.is_bound());

	update_components();
	update_move_name_button();
	// fork: off in network games, with live_viewer_port = 0, or when another game has the port
	open_board.enable( *live_server_t::get_url() != 0 );

	gui_frame_t::draw(pos, size);
}


void halt_info_t::update_move_name_button()
{
	move_name.pressed = tool_move_halt_name_t::is_working_for( halt );
	// as renaming: in network games only the owner
	move_name.enable( !env_t::networkmode  ||  player_t::check_owner( halt->get_owner(), welt->get_active_player() ) );
}


void gui_halt_detail_t::update_connections( halthandle_t halt )
{
	if(  !halt.is_bound()  ) {
		// first call, or invalid handle
		remove_all();
		return;
	}

	if(  halt->get_reconnect_counter()==destination_counter  &&
		 halt->registered_lines.get_count()==cached_line_count  &&  halt->registered_convoys.get_count()==cached_convoy_count  ) {
		// all current, so do nothing
		return;
	}

	// update connections from here
	remove_all();

	const slist_tpl<fabrik_t *> & fab_list = halt->get_fab_list();
	slist_tpl<const goods_desc_t *> nimmt_an;

	set_table_layout(2,0);
	new_component_span<gui_label_t>("Fabrikanschluss", 2);

	if (!fab_list.empty()) {
		FOR(slist_tpl<fabrik_t*>, const fab, fab_list) {
			const koord3d pos = fab->get_pos();

			// target button ...
			button_t *pb = new_component<button_t>();
			pb->init( button_t::posbutton_automatic, NULL);
			pb->set_targetpos3d( pos );

			// .. name
			gui_label_buf_t *lb = new_component<gui_label_buf_t>();
			lb->buf().printf("%s (%d, %d)\n", translator::translate(fab->get_name()), pos.x, pos.y);
			lb->update();

			FOR(array_tpl<ware_production_t>, const& i, fab->get_input()) {
				goods_desc_t const* const ware = i.get_typ();
				if(!nimmt_an.is_contained(ware)) {
					nimmt_an.append(ware);
				}
			}
		}
	}
	else {
		insert_show_nothing();
	}

	insert_empty_row();
	new_component_span<gui_label_t>("Angenommene Waren", 2);

	if (!nimmt_an.empty()  &&  halt->get_ware_enabled()) {
		for(uint32 i=0; i<goods_manager_t::get_count(); i++) {
			const goods_desc_t *ware = goods_manager_t::get_info(i);
			if(nimmt_an.is_contained(ware)) {

				new_component<gui_empty_t>();
				new_component<gui_label_t>(ware->get_name());
			}
		}
	}
	else {
		insert_show_nothing();
	}

	insert_empty_row();
	// add lines that serve this stop
	new_component_span<gui_label_t>("Lines serving this stop", 2);

	if(  !halt->registered_lines.empty()  ) {
		simline_t::linetype previous_linetype = simline_t::MAX_LINE_TYPE;

		vector_tpl<linehandle_t> sorted_lines;
		FOR(vector_tpl<linehandle_t>, l, halt->registered_lines) {
			if(  l.is_bound()  ) {
				sorted_lines.insert_unique_ordered( l, gui_halt_detail_t::compare_line );
			}
		}

		FOR(vector_tpl<linehandle_t>, line, sorted_lines) {

			// Linetype if it is the first
			if(  line->get_linetype() != previous_linetype  ) {
				previous_linetype = line->get_linetype();
				new_component_span<gui_label_t>(simline_t::get_linetype_name(previous_linetype),2);
			}

			new_component<gui_line_button_t>(line);

			// Line labels with color of player
			gui_label_buf_t *lb = new_component<gui_label_buf_t>(PLAYER_FLAG | color_idx_to_rgb(line->get_owner()->get_player_color1()+env_t::gui_player_color_dark) );
			lb->buf().append( line->get_name() );
			lb->update();
		}
	}
	else {
		insert_show_nothing();
	}

	insert_empty_row();
	// add lineless convoys which serve this stop
	new_component_span<gui_label_t>("Lineless convoys serving this stop", 2);
	if(  !halt->registered_convoys.empty()  ) {
		for(  uint32 i=0;  i<halt->registered_convoys.get_count();  ++i  ) {

			convoihandle_t cnv = halt->registered_convoys[i];
			// Convoy buttons
			new_component<gui_convoi_button_t>(cnv);

			// Line labels with color of player
			gui_label_buf_t *lb = new_component<gui_label_buf_t>(PLAYER_FLAG | color_idx_to_rgb(cnv->get_owner()->get_player_color1()+env_t::gui_player_color_dark) );
			lb->buf().append( cnv->get_name() );
			lb->update();
		}
	}
	else {
		insert_show_nothing();
	}

	insert_empty_row();
	new_component_span<gui_label_t>("Direkt erreichbare Haltestellen", 2);

	bool has_stops = false;

	for (uint i=0; i<goods_manager_t::get_max_catg_index(); i++){
		vector_tpl<haltestelle_t::connection_t> const& connections = halt->get_connections(i);
		if(  !connections.empty()  ) {

			gui_label_buf_t *lb = new_component_span<gui_label_buf_t>(2);
			lb->buf().append(" \xC2\xB7");
			const goods_desc_t* info = goods_manager_t::get_info_catg_index(i);
			// If it is a special freight, we display the name of the good, otherwise the name of the category.
			lb->buf().append(translator::translate(info->get_catg()==0 ? info->get_name() : info->get_catg_name() ) );
#if MSG_LEVEL>=4
			if(  halt->is_transfer(i)  ) {
				lb->buf().append("*");
			}
#endif
			lb->buf().append(":\n");
			lb->update();

			vector_tpl<haltestelle_t::connection_t> sorted;
			FOR(vector_tpl<haltestelle_t::connection_t>, const& conn, connections) {
				if(  conn.halt.is_bound()  ) {
					sorted.insert_unique_ordered(conn, gui_halt_detail_t::compare_connection);
				}
			}
			FOR(vector_tpl<haltestelle_t::connection_t>, const& conn, sorted) {

				has_stops = true;

				button_t *pb = new_component<button_t>();
				pb->init( button_t::posbutton_automatic, NULL);
				pb->set_targetpos3d( conn.halt->get_basis_pos3d() );

				gui_label_buf_t *lb = new_component<gui_label_buf_t>();
				lb->buf().printf("%s <%u>", conn.halt->get_name(), conn.weight);
				lb->update();
			}
		}
	}

	if (!has_stops) {
		insert_show_nothing();
	}

	// ok, we have now this counter for pending updates
	destination_counter = halt->get_reconnect_counter();
	cached_line_count = halt->registered_lines.get_count();
	cached_convoy_count = halt->registered_convoys.get_count();

	set_size( get_min_size() );
}


// a sophisticated guess of a convois arrival time, taking into account the braking too and the current convoi state
uint32 gui_departure_board_t::calc_ticks_until_arrival( convoihandle_t cnv )
{
	/* calculate the time needed:
	 *   tiles << (8+12) / (kmh_to_speed(max_kmh) = ticks
	 */
	uint32 delta_t = 0;
	sint32 delta_tiles = cnv->get_route()->get_count() - cnv->front()->get_route_index();
	uint32 kmh_average = (cnv->get_average_kmh()*900 ) / 1024u;

	// last braking tile
	if(  delta_tiles > 1  &&  kmh_average > 25  ) {
		delta_tiles --;
		delta_t += 3276; // ( (1 << (8+12)) / kmh_to_speed(25) );
	}
	// second last braking tile
	if(  delta_tiles > 1  &&  kmh_average > 50  ) {
		delta_tiles --;
		delta_t += 1638; // ( (1 << (8+12)) / kmh_to_speed(50) );
	}
	// third last braking tile
	if(  delta_tiles > 1  &&  kmh_average > 100  ) {
		delta_tiles --;
		delta_t += 819; // ( (1 << (8+12)) / kmh_to_speed(100) );
	}
	// waiting at signal?
	if(  cnv->get_state() != convoi_t::DRIVING  ) {
		// extra time for acceleration
		delta_t += kmh_average * 25;
	}
	delta_t += ( ((sint64)delta_tiles << (8+12) ) / kmh_to_speed( kmh_average ) );
	return delta_t;
}


// fork, coupling: the train running behind a primary leaves with it, maybe for another stop
void gui_departure_board_t::add_coupled_destination(halthandle_t halt, convoihandle_t cnv, halthandle_t next_halt, sint32 delta_ticks)
{
	if(  !cnv->is_coupled_primary()  ) {
		return;
	}
	const convoihandle_t joined = cnv->get_coupled_convoi();
	const halthandle_t joined_next = joined->get_schedule()->get_next_halt( joined->get_owner(), halt );
	if(  joined_next.is_bound()  &&  joined_next != next_halt  ) {
		dest_info_t next( joined_next, delta_ticks, joined );
		if(  delta_ticks  ) {
			destinations.insert_ordered( next, compare_hi );
		}
		else {
			destinations.append_unique( next );
		}
	}
}


// fork: a train held at the platform by its exit signal leaves for the first stop of its schedule
// that is not this one (its schedule points past this stop already)
void gui_departure_board_t::add_held_departure(halthandle_t halt, convoihandle_t cnv)
{
	if(  !cnv.is_bound()  ||  !is_freight( cnv )  ||  !cnv->is_platform_held()  ||  cnv->get_leaving_halt() != halt  ) {
		return;
	}
	const schedule_t *sched = cnv->get_schedule();
	for(  uint8 i = 0;  i < sched->get_count();  i++  ) {
		const halthandle_t next_halt = haltestelle_t::get_halt( sched->entries[ (sched->get_current_stop()+i) % sched->get_count() ].pos, cnv->get_owner() );
		if(  next_halt.is_bound()  &&  next_halt != halt  ) {
			// (a coupled pair left together, so the joined train goes there too)
			destinations.append_unique( dest_info_t( next_halt, 0, cnv ) );
			return;
		}
	}
}


// refreshes the departure string
void gui_departure_board_t::update_departures(halthandle_t halt)
{
	if (!halt.is_bound()) {
		return;
	}

	if (--next_refresh >= 0) {
		return;
	}

	vector_tpl<dest_info_t> old_origins(origins);

	destinations.clear();
	origins.clear();

	const uint32 cur_ticks = welt->get_ticks() % welt->ticks_per_world_month;
	static uint32 last_ticks = 0;

	if(  last_ticks > cur_ticks  ) {
		// new month has started => invalidate average buffer
		old_origins.clear();
	}
	last_ticks = cur_ticks;

	// iterate over all convoys stopping here
	FOR(  slist_tpl<convoihandle_t>, cnv, halt->get_loading_convois() ) {
		if( !cnv.is_bound()  ||  !is_freight( cnv )) {
			continue;
		}
		halthandle_t next_halt = cnv->get_schedule()->get_next_halt(cnv->get_owner(),halt);
		if(  next_halt.is_bound()  ) {
			// fork: a waiting convoy leaves in its timetable slot or at the end of its wait, not right now
			sint64 slot;
			bool latest;
			sint32 dep_ticks = 0;
			if(  cnv->get_planned_departure( slot, latest )  ) {
				const sint64 wait_ticks = welt->calendar_minutes_to_ticks( slot - welt->get_calendar_minutes() );
				dep_ticks = cur_ticks + (sint32)max( wait_ticks, 0 );
				dest_info_t next( next_halt, dep_ticks, cnv );
				destinations.insert_ordered( next, compare_hi );
			}
			else {
				dest_info_t next( next_halt, 0, cnv );
				destinations.append_unique( next );
			}
			add_coupled_destination( halt, cnv, next_halt, dep_ticks );
			if(  grund_t *gr = welt->lookup( cnv->get_vehikel(0)->last_stop_pos )  ) {
				if(  gr->get_halt().is_bound()  &&  gr->get_halt() != halt  ) {
					dest_info_t prev( gr->get_halt(), 0, cnv );
					origins.append_unique( prev );
				}
			}
		}
	}

	// fork: trains held at the platform by their exit signal have left the stop by their schedule (it
	// points to the next stop already), but they still stand here and board
	FOR(  vector_tpl<linehandle_t>, line, halt->registered_lines ) {
		for(  uint j = 0;  j < line->count_convoys();  j++  ) {
			add_held_departure( halt, line->get_convoy(j) );
		}
	}
	FOR( vector_tpl<convoihandle_t>, cnv, halt->registered_convoys ) {
		add_held_departure( halt, cnv );
	}

	// now exactly the same for convoys en route; the only change is that we estimate their arrival time too
	FOR(  vector_tpl<linehandle_t>, line, halt->registered_lines ) {
		for(  uint j = 0;  j < line->count_convoys();  j++  ) {
			convoihandle_t cnv = line->get_convoy(j);
			if(  cnv.is_bound()  &&  is_freight( cnv )  &&  ( cnv->get_state() == convoi_t::DRIVING  ||  cnv->is_waiting() )  &&  haltestelle_t::get_halt( cnv->get_schedule()->get_current_entry().pos, cnv->get_owner() ) == halt  ) {
				halthandle_t prev_halt = haltestelle_t::get_halt( cnv->front()->last_stop_pos, cnv->get_owner() );
				sint32 delta_t = cur_ticks + calc_ticks_until_arrival( cnv );
				if(  prev_halt.is_bound()  ) {
					dest_info_t prev( prev_halt, delta_t, cnv );
					// smooth times a little
					FOR( vector_tpl<dest_info_t>, &elem, old_origins ) {
						if(  elem.cnv == cnv ) {
							delta_t = ( delta_t + 3*elem.delta_ticks ) / 4;
							prev.delta_ticks = delta_t;
							break;
						}
					}
					origins.insert_ordered( prev, compare_hi );
				}
				halthandle_t next_halt = cnv->get_schedule()->get_next_halt(cnv->get_owner(),halt);
				if(  next_halt.is_bound()  ) {
					dest_info_t next( next_halt, delta_t+2000, cnv );
					destinations.insert_ordered( next, compare_hi );
					add_coupled_destination( halt, cnv, next_halt, delta_t+2000 );
				}
			}
		}
	}

	FOR( vector_tpl<convoihandle_t>, cnv, halt->registered_convoys ) {
		if(  cnv.is_bound()  &&  is_freight( cnv )  &&  ( cnv->get_state() == convoi_t::DRIVING  ||  cnv->is_waiting() )  &&  haltestelle_t::get_halt( cnv->get_schedule()->get_current_entry().pos, cnv->get_owner() ) == halt  ) {
			halthandle_t prev_halt = haltestelle_t::get_halt( cnv->front()->last_stop_pos, cnv->get_owner() );
			sint32 delta_t = cur_ticks + calc_ticks_until_arrival( cnv );
			if(  prev_halt.is_bound()  ) {
				dest_info_t prev( prev_halt, delta_t, cnv );
				// smooth times a little
				FOR( vector_tpl<dest_info_t>, &elem, old_origins ) {
					if(  elem.cnv == cnv ) {
						delta_t = ( delta_t + 3*elem.delta_ticks ) / 4;
						prev.delta_ticks = delta_t;
						break;
					}
				}
				origins.insert_ordered( prev, compare_hi );
			}
			halthandle_t next_halt = cnv->get_schedule()->get_next_halt(cnv->get_owner(),halt);
			if(  next_halt.is_bound()  ) {
				dest_info_t next( next_halt, delta_t+2000, cnv );
				destinations.insert_ordered( next, compare_hi );
			}
		}
	}

	// fill the board
	remove_all();
	slist_tpl<halthandle_t> exclude;
	if(  destinations.get_count()>0  ) {
		new_component_span<gui_label_t>("Departures to\n", 3);

		FOR( vector_tpl<dest_info_t>, hi, destinations ) {
			if(  freight_list_sorter_t::by_via_sum != env_t::default_sortmode  ||  !exclude.is_contained( hi.halt )  ) {
				gui_label_buf_t *lb = new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::right);
				lb->buf().printf("%s", tick_to_string( hi.delta_ticks, false ) );
				lb->update();

				insert_image(hi.cnv);

				// timetable (fork): mark departures that run on a timetable from here
				// stop types (fork): mark departures nobody may board
				const schedule_entry_t &entry = hi.cnv->get_schedule()->get_current_entry();
				const bool entry_here = haltestelle_t::get_halt( entry.pos, hi.cnv->get_owner() ) == halt;
				const bool timetable_here = entry_here  &&  entry.has_timetable()  &&  welt->has_calendar()  &&  hi.cnv->get_line().is_bound();
				const bool no_boarding = entry_here  &&  !entry.loads();
				// fork: still at the platform, its exit signal red
				const bool held_here = hi.cnv->is_platform_held()  &&  hi.cnv->get_leaving_halt() == halt;
				if(  timetable_here  ||  no_boarding  ||  held_here  ) {
					gui_label_buf_t *name = new_component<gui_label_buf_t>();
					name->buf().printf( "%s  ", hi.halt->get_name() );
					if(  timetable_here  ) {
						schedule_t::append_timetable( name->buf(), entry );
					}
					if(  no_boarding  ) {
						name->buf().printf( "(%s)", translator::translate("no boarding") );
					}
					if(  held_here  ) {
						name->buf().printf( "(%s)", translator::translate("held at the platform") );
					}
					name->update();
				}
				else {
					new_component<gui_label_t>(hi.halt->get_name() );
				}
				exclude.append( hi.halt );
			}
		}
	}
	exclude.clear();
	if(  origins.get_count()>0  ) {
		new_component_span<gui_label_t>("Arrivals from\n", 3);

		FOR( vector_tpl<dest_info_t>, hi, origins ) {
			if(  freight_list_sorter_t::by_via_sum != env_t::default_sortmode  ||  !exclude.is_contained( hi.halt )  ) {
				gui_label_buf_t *lb = new_component<gui_label_buf_t>(SYSCOL_TEXT, gui_label_t::right);
				lb->buf().printf("%s", tick_to_string( hi.delta_ticks, false ) );
				lb->update();

				insert_image(hi.cnv);

				new_component<gui_label_t>(hi.halt->get_name() );
				exclude.append( hi.halt );
			}
		}
	}

	set_size( get_min_size() );
	next_refresh = 5;
}


void gui_departure_board_t::insert_image(convoihandle_t cnv)
{
	gui_image_t *im = NULL;
	switch(cnv->front()->get_waytype()) {
		case road_wt:
		{
			if (cnv->front()->get_cargo_type() == goods_manager_t::passengers) {
				im = new_component<gui_image_t>(skinverwaltung_t::bushaltsymbol->get_image_id(0));
			}
			else {
				im = new_component<gui_image_t>(skinverwaltung_t::autohaltsymbol->get_image_id(0));
			}
			break;
		}
		case track_wt: {
			if (cnv->front()->get_desc()->get_waytype() == tram_wt) {
				im = new_component<gui_image_t>(skinverwaltung_t::tramhaltsymbol->get_image_id(0));
			}
			else {
				im = new_component<gui_image_t>(skinverwaltung_t::zughaltsymbol->get_image_id(0));
			}
			break;
		}
		case water_wt:       im = new_component<gui_image_t>(skinverwaltung_t::schiffshaltsymbol->get_image_id(0)); break;
		case air_wt:         im = new_component<gui_image_t>(skinverwaltung_t::airhaltsymbol->get_image_id(0)); break;
		case monorail_wt:    im = new_component<gui_image_t>(skinverwaltung_t::monorailhaltsymbol->get_image_id(0)); break;
		case maglev_wt:      im = new_component<gui_image_t>(skinverwaltung_t::maglevhaltsymbol->get_image_id(0)); break;
		case narrowgauge_wt: im = new_component<gui_image_t>(skinverwaltung_t::narrowgaugehaltsymbol->get_image_id(0)); break;
		default:             new_component<gui_empty_t>(); break;
	}
	if (im) {
		im->enable_offset_removal(true);
	}
}


/**
 * This method is called if an action is triggered
 */
bool halt_info_t::action_triggered( gui_action_creator_t *comp,value_t /* */)
{
	if (comp == &sort_button) {
		env_t::default_sortmode = ((int)(halt->get_sortby())+1)%4;
		halt->set_sortby((freight_list_sorter_t::sort_mode_t) env_t::default_sortmode);
		sort_button.set_text(sort_text[env_t::default_sortmode]);
	}
	else if(  comp == &input  ) {
		if(  strcmp(halt->get_name(),edit_name)  ) {
			// text changed => call tool
			cbuffer_t buf;
			buf.printf( "h%u,%s", halt.get_id(), edit_name );
			tool_t *tool = create_tool( TOOL_RENAME | SIMPLE_TOOL );
			tool->set_default_param( buf );
			welt->set_tool( tool, halt->get_owner() );
			// since init always returns false, it is safe to delete immediately
			delete tool;
		}
	}
	else if(  comp == &move_name  ) {
		if(  tool_move_halt_name_t::is_working_for( halt )  ) {
			welt->set_tool( tool_t::general_tool[TOOL_QUERY], welt->get_active_player() );
		}
		else {
			// the tool names the stop by its id (it keeps the pointer to this text)
			static char move_name_param[16];
			sprintf( move_name_param, "%u", halt.get_id() );
			tool_t *tool = tool_t::general_tool[TOOL_MOVE_HALT_NAME];
			tool->set_default_param( move_name_param );
			welt->set_tool( tool, welt->get_active_player() );
		}
		update_move_name_button();
	}
	else if (comp == &switch_mode) {
		departure_board->next_refresh = -1;
		board_view.update( true );
	}
	else if(  comp == &board_tabs  ) {
		show_board_kind( board_tab_kind[board_tabs.get_active_tab_index()] );
	}
	else if(  comp == &open_board  ) {
		const char *url = live_server_t::get_url();
		if(  *url  ) {
			cbuffer_t buf;
			buf.printf( "%s#board/%u", url, (unsigned)halt.get_id() );
			dr_open_url( buf.get_str() );
		}
	}

	return true;
}


void halt_info_t::map_rotate90( sint16 new_ysize )
{
	view.map_rotate90(new_ysize);
}


void halt_info_t::rdwr(loadsave_t *file)
{
	// window size
	scr_size size = get_windowsize();
	size.rdwr( file );
	// halt
	koord3d halt_pos;
	if(  file->is_saving()  ) {
		halt_pos = halt->get_basis_pos3d();
	}
	halt_pos.rdwr( file );
	if(  file->is_loading()  ) {
		halt = welt->lookup( halt_pos )->get_halt();
		if (halt.is_bound()) {
			init(halt);
			win_set_magic(this, magic_halt_info+halt.get_id());
			reset_min_windowsize();
			set_windowsize(size);
		}
	}
	// sort
	file->rdwr_byte( env_t::default_sortmode );

	scrolly_freight.rdwr(file);
	scrolly_departure.rdwr(file);
	switch_mode.rdwr(file);

	// button-to-chart array
	button_to_chart.rdwr(file);

	if (!halt.is_bound()) {
		destroy_win( this );
	}
}


void halt_info_t::show_walking(halthandle_t halt)
{
	if(  !halt.is_bound()  ) {
		return;
	}
	halt->open_info_window();
	halt_info_t *info = dynamic_cast<halt_info_t *>( win_get_magic( magic_halt_info + halt.get_id() ) );
	if(  info == NULL  ) {
		return;
	}
	top_win( info );
	// the tabs: waiting, departure board, platforms, walking, connections, chart
	info->switch_mode.set_active_tab_index( 3 );
	value_t v;
	v.i = 3;
	info->action_triggered( &info->switch_mode, v );
}


void halt_info_t::show_departure_board(halthandle_t halt)
{
	if(  !halt.is_bound()  ) {
		return;
	}
	halt->open_info_window();
	halt_info_t *info = dynamic_cast<halt_info_t *>( win_get_magic( magic_halt_info + halt.get_id() ) );
	if(  info == NULL  ) {
		return;
	}
	top_win( info );
	info->switch_mode.set_active_tab_index( 1 );
	value_t v;
	v.i = 1;
	info->action_triggered( &info->switch_mode, v );
}


void halt_info_t::focus_platform(halthandle_t halt, koord3d anchor, uint8 dir)
{
	if(  !halt.is_bound()  ) {
		return;
	}
	halt_info_t *info = dynamic_cast<halt_info_t *>( win_get_magic( magic_halt_info + halt.get_id() ) );
	if(  info == NULL  ) {
		halt->open_info_window();
		info = dynamic_cast<halt_info_t *>( win_get_magic( magic_halt_info + halt.get_id() ) );
	}
	if(  info == NULL  ) {
		return;
	}
	top_win( info );
	info->switch_mode.set_active_tab_index( 2 );
	value_t v;
	v.i = 2;
	info->action_triggered( &info->switch_mode, v );
	info->platforms_tab.focus_platform( anchor, dir );
	info->set_focus( &info->switch_mode );
}
