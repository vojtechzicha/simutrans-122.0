/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_VILLAGE_INFO_H
#define GUI_VILLAGE_INFO_H


#include "gui_frame.h"
#include "components/action_listener.h"
#include "components/gui_button.h"
#include "components/gui_label.h"
#include "components/gui_textinput.h"

class stadt_t;


/**
 * Fork, villages (documentation/fork-features/villages.md): the window of a village (opened from its hall or the town
 * window's Villages tab). The name, its town, region and buildings; reassigning buildings to it, another look for the
 * hall, removing the village. Changes go through tools, so network games follow.
 */
class village_info_t : public gui_frame_t, private action_listener_t
{
	stadt_t *city;
	uint16 village;
	char name[256], old_name[256];
	char title[256];   ///< the window's title: the frame keeps a pointer, the shown names are rebuilt on changes

	gui_textinput_t name_input;
	button_t town_button, reassign, look, remove;
	gui_label_buf_t lb_region, lb_buildings;

	void rename();
	void update_labels();
	koord get_hall() const;

public:
	village_info_t( stadt_t *city, uint16 village );

	/// opens the window of the village (or brings it to the front)
	static void open( stadt_t *city, uint16 village );

	const char *get_help_filename() const OVERRIDE { return NULL; }
	koord3d get_weltpos( bool ) OVERRIDE;
	bool is_weltpos() OVERRIDE;
	void draw( scr_coord pos, scr_size size ) OVERRIDE;
	bool action_triggered( gui_action_creator_t *, value_t ) OVERRIDE;
};

#endif
