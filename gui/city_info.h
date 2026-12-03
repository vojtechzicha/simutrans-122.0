/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_CITY_INFO_H
#define GUI_CITY_INFO_H


#include "../simcity.h"
#include "simwin.h"

#include "gui_frame.h"
#include "components/gui_chart.h"
#include "components/gui_textinput.h"
#include "components/action_listener.h"
#include "components/gui_label.h"
#include "components/gui_button.h"
#include "components/gui_button_to_chart.h"
#include "components/gui_combobox.h"
#include "../tpl/vector_tpl.h"
#include "../utils/plainstring.h"
#include "components/gui_tab_panel.h"
#include "components/gui_colorbox.h"
#include "region_edit.h"

class stadt_t;
template <class T> class sparse_tpl;
class gui_city_minimap_t;

/**
 * Window containing information about a city.
 */
class city_info_t : public gui_frame_t, private action_listener_t, public region_pick_listener_t
{
private:
	char name[256], old_name[256]; ///< Name and old name of the city.
	char title[256];   ///< fork: the shown name (without a code in brackets at its end), the edited name has it

	stadt_t *city;                 ///< City for which the information is displayed

	gui_textinput_t name_input;    ///< Input field where the name of the city can be changed
	button_t allow_growth;         ///< Checkbox to enable/disable city growth
	button_t reassign;             ///< fork: selects the tool that makes buildings on the map part of this city
	gui_label_buf_t lb_size, lb_buildings, lb_border, lb_unemployed, lb_homeless;

	/// fork, regions: the town's region as a badge in its colour (a click picks another on the map) and the
	/// Destinations tab (where its passengers go, per ring)
	gui_aligned_container_t region_row;
	gui_region_swatch_t region_color;
	button_t region_badge;
	gui_aligned_container_t container_destinations;
	uint32 region_change_count, destinations_time;
	void update_region_badge();
	void fill_destinations();

	gui_tab_panel_t year_month_tabs;
	gui_aligned_container_t container_year, container_month;

	/// fork, villages: the town's villages (a tab beside the charts) and a button for a new one
	gui_aligned_container_t container_villages;
	button_t new_village;
	uint32 village_change_count;
	vector_tpl<button_t*> village_buttons;
	vector_tpl<uint16> village_ids;
	void fill_villages();
	gui_chart_t chart, mchart;                ///< Year and month history charts

	gui_city_minimap_t *pax_map;

	gui_button_to_chart_array_t button_to_chart;

	/// Renames the city to the name given in the text input field
	void rename_city();

	/// Resets the value of the text input field to the name of the city,
	/// e.g. when losing focus
	void reset_city_name();

	void update_labels();

	/// fork: pressed while the reassign tool works for this city
	void update_reassign_button();

	void init();
public:
	city_info_t(stadt_t *city = NULL);

	virtual ~city_info_t();

	const char *get_help_filename() const OVERRIDE { return "citywindow.txt"; }

	koord3d get_weltpos(bool) OVERRIDE;

	bool is_weltpos() OVERRIDE;

	void draw(scr_coord pos, scr_size size) OVERRIDE;

	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;

	void map_rotate90( sint16 ) OVERRIDE;

	// since we need to update the city pointer when topped
	bool infowin_event(event_t const*) OVERRIDE;

	void update_data();

	bool region_picked( uint16 id, koord k ) OVERRIDE;
	void append_pick_hint( cbuffer_t &buf, uint16 id ) OVERRIDE;

	/// fork: shows that tab of the charts (2: the villages, 3: the destinations), for tests
	void show_tab( int i ) { year_month_tabs.set_active_tab_index( i ); }

	/**
	 * Does this window need a min size button in the title bar?
	 * @return true if such a button is needed
	 */
	bool has_min_sizer() const OVERRIDE {return true;}

	void rdwr(loadsave_t *file) OVERRIDE;

	uint32 get_rdwr_id() OVERRIDE { return magic_city_info_t; }
};

#endif
