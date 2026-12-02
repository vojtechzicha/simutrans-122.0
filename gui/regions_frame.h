/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_REGIONS_FRAME_H
#define GUI_REGIONS_FRAME_H


#include "gui_frame.h"
#include "region_edit.h"
#include "components/action_listener.h"
#include "components/gui_button.h"
#include "components/gui_label.h"
#include "components/gui_numberinput.h"
#include "components/gui_scrolled_list.h"
#include "components/gui_textinput.h"
#include "components/gui_aligned_container.h"
#include "../utils/plainstring.h"


/**
 * Fork, regions (documentation/fork-features/regions.md): the region editor. The tree with towns and inhabitants;
 * the card of the chosen region: name and code, its land (paint, outline land of no region, add whole towns, undo)
 * and its place in the tree (a new sub-region, merge into a region picked on the map, move under one, a new top
 * region). While the window is open the map shows the borders as they were when it opened, dashed.
 */
class regions_frame_t : public gui_frame_t, private action_listener_t, public region_pick_listener_t
{
	enum pick_t { PICK_NONE, PICK_MERGE, PICK_MOVE };

	gui_label_buf_t summary;
	gui_scrolled_list_t list;
	vector_tpl<plainstring> texts;
	vector_tpl<uint16> ids;

	// the card
	gui_aligned_container_t card;
	char name[128], code[16];
	gui_textinput_t name_input, code_input;
	gui_label_buf_t lb_path, lb_stats, lb_hint;
	button_t paint, outline, towns, undo, add_child, merge, move, add_top, jump;
	gui_numberinput_t brush;

	uint16 selected;
	uint16 card_region;   ///< the region whose name and code the inputs hold
	pick_t picking;
	uint32 change_count, city_count, land_count;
	uint32 last_count_time;

	void fill();
	void update_card();
	void update_stats();
	void select( uint16 id );

public:
	regions_frame_t();
	~regions_frame_t();

	/// chooses the region in the list (tests, and other windows opening the editor at a region)
	void select_region( uint16 id ) { select( id ); }

	const char *get_help_filename() const OVERRIDE { return NULL; }
	void draw( scr_coord pos, scr_size size ) OVERRIDE;
	bool has_min_sizer() const OVERRIDE { return true; }
	bool action_triggered( gui_action_creator_t *, value_t ) OVERRIDE;

	bool region_picked( uint16 id, koord k ) OVERRIDE;
	void append_pick_hint( cbuffer_t &buf, uint16 id ) OVERRIDE;
	uint8 get_pick_depth() const OVERRIDE;
};

#endif
