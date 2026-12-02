/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_REGIONS_FRAME_H
#define GUI_REGIONS_FRAME_H


#include "gui_frame.h"
#include "components/gui_label.h"
#include "components/gui_scrolled_list.h"
#include "components/gui_aligned_container.h"


/**
 * Fork, regions (documentation/fork-features/regions.md): the tree of regions with their towns and inhabitants;
 * the button of a row moves the view to the region's name on the map.
 */
class regions_frame_t : public gui_frame_t
{
	gui_label_buf_t summary;
	gui_scrolled_list_t list;
	uint32 change_count;
	uint32 city_count;

	void fill();

public:
	regions_frame_t();

	const char *get_help_filename() const OVERRIDE { return NULL; }
	void draw( scr_coord pos, scr_size size ) OVERRIDE;
	bool has_min_sizer() const OVERRIDE { return true; }
};

#endif
