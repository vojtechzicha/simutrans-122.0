/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_BUILD_WINDOW_H
#define GUI_BUILD_WINDOW_H


#include "gui_frame.h"
#include "build_catalog.h"
#include "components/action_listener.h"
#include "components/gui_combobox.h"
#include "components/gui_component.h"
#include "components/gui_scrollpane.h"
#include "components/gui_textinput.h"

#include "../dataobj/koord3d.h"
#include "../tpl/vector_tpl.h"


class build_window_t;
class tool_t;


/// something in one of the window's parts that can be clicked
struct build_item_t
{
	enum type_t { HEADING, PLACE, CARD, CELL, STYLE, ROW, SWITCH, SIDE_BY_MOUSE, SLOT_BUTTON, RENAME_BUTTON, TAB, SECTION, TEXT };

	uint8 type;
	scr_rect r;
	uint32 card, version;   ///< CARD, CELL
	uint32 count;           ///< versions behind a CELL, cards under a HEADING
	const char *text;       ///< HEADING, PLACE, SWITCH (its name), SECTION ...
	const char *value;      ///< SWITCH
};


/// a part of the window that draws a list of items and hands clicks on them to the window
class build_part_t : public gui_component_t
{
protected:
	build_window_t *window;
	vector_tpl<build_item_t> items;

	const build_item_t *get_item_at(scr_coord p) const;
	/// the item under the mouse; offset: where this part is drawn
	const build_item_t *get_hovered(scr_coord offset) const;

public:
	build_part_t(build_window_t *w) : window(w) {}
	bool infowin_event(event_t const *) OVERRIDE;
	const vector_tpl<build_item_t> &get_items() const { return items; }
};


class build_tabs_t : public build_part_t
{
public:
	build_tabs_t(build_window_t *w) : build_part_t(w) {}
	void layout();
	void draw(scr_coord offset) OVERRIDE;
	static scr_coord_val get_height();
};


class build_sections_t : public build_part_t
{
public:
	build_sections_t(build_window_t *w) : build_part_t(w) {}
	void layout();
	void draw(scr_coord offset) OVERRIDE;
	/// 0xFF or the first section of the tab, if the chosen one is not there
	uint8 get_first() const;
};


class build_list_t : public build_part_t
{
	void add_cards(const vector_tpl<uint32> &found, const vector_tpl<uint32> *versions, scr_coord_val &y);
	void add_heading(const char *text, uint32 count, scr_coord_val &y);
	void add_signal_table(scr_coord_val &y);

	scr_size content;   ///< of the last layout()

public:
	build_list_t(build_window_t *w) : build_part_t(w) {}
	// the scroll pane gives its component a size between these two: all of the list, or it could not be scrolled
	scr_size get_min_size() const OVERRIDE { return content; }
	scr_size get_max_size() const OVERRIDE { return content; }
	/// new contents; the size follows from them and the width
	void layout(scr_coord_val width);
	void draw(scr_coord offset) OVERRIDE;
};


class build_detail_t : public build_part_t
{
public:
	build_detail_t(build_window_t *w) : build_part_t(w) {}
	void layout();
	void draw(scr_coord offset) OVERRIDE;
	static scr_coord_val get_height();
	static scr_coord_val get_picture_width();
};


/**
 * Fork: the Build window (documentation/fork-features/build-window.md): all tools of the toolbars as picture cards by tab
 * and section, with a switch for the versions of one design, a search, and the chosen one in detail. A click takes the
 * tool. It stands at the left edge until it is moved.
 */
class build_window_t : public gui_frame_t, private action_listener_t
{
	friend class build_part_t;
	friend class build_tabs_t;
	friend class build_sections_t;
	friend class build_list_t;
	friend class build_detail_t;

	char search[128];
	char rename_text[256];
	gui_textinput_t input;
	gui_textinput_t rename_input;
	gui_combobox_t order;
	build_tabs_t tabs;
	build_sections_t sections;
	build_list_t list;
	gui_scrollpane_t scroll;
	build_detail_t detail;

	uint32 seen_generation, seen_counts;
	koord seen_center;
	bool seen_complete;
	const tool_t *seen_tool;
	bool relayout, redraw;
	scr_coord last_mouse;
	enum { FOCUS_KEEP, FOCUS_NONE, FOCUS_RENAME };
	uint8 new_focus;                    // applied after the event
	sint32 last_scroll;

	/// the window's state, kept while the program runs
	static uint8 tab, section;
	static uint8 sorting;               // 0 nearest first, 1 most used, 2 by name
	static const char *place;           // "" all, else only this place
	static bool side_by_mouse;
	static const char *selected;        // object name of the chosen version, "" none
	static const tool_t *selected_tool; // chosen tool without an object

	void place_parts();
	void update_lists();
	void click(const build_item_t &item, bool right);
	void apply_focus();
	static int compare_cards(uint32 a, uint32 b);

protected:
	void set_windowsize(scr_size size) OVERRIDE;

public:
	build_window_t();

	const char *get_help_filename() const OVERRIDE { return "build_window.txt"; }
	bool infowin_event(event_t const *) OVERRIDE;
	bool action_triggered(gui_action_creator_t *, value_t) OVERRIDE;
	void draw(scr_coord pos, scr_size size) OVERRIDE;

	/// opens the window (or brings it to the front) at that tab
	static void open(uint8 tab);
	static void close();
	static build_window_t *get_window();
	static uint8 get_tab() { return tab; }

	/// the tab that replaces a toolbar, TAB_HERE if none does (or simuconf build_window = 0)
	static uint8 get_tab_of_toolbar(const char *title);

	/// the card and version in the player's hand; false if the tool is not from the catalogue
	static bool get_in_hand(uint32 &card, uint32 &version);

	/// takes that version's tool; show: also turns the window to its card
	static void take(uint32 card, uint32 version, bool show);

	/// takes the tool that builds what stands on this tile; again: what is under that
	static bool pick(koord3d pos);

	/// the next version of the card in hand (sides first); false if there is none
	static bool next_version();

	/// the version in hand with this value of the switch, the others kept as far as possible
	static bool set_switch(const char *name, const char *value);

	/// with "By the mouse" a stop changes its side with the half of the road under the mouse
	static void follow_mouse(scr_coord mouse, koord3d pos);
	static void set_side_by_mouse(bool on) { side_by_mouse = on; }

	/// tests: shows this section, or the results of a search
	void show(uint8 section, const char *search_text);
	const vector_tpl<build_item_t> &get_list_items() const { return list.get_items(); }
	/// tests: the lowest pixel of the list that can be seen now, and its full height
	sint32 get_list_seen() const { return scroll.get_scroll_y() + scroll.get_size().h; }
	sint32 get_list_height() const { return list.get_size().h; }
	/// where the list's first pixel is in the window
	scr_coord get_list_pos() const { return scr_coord( scroll.get_pos().x, D_TITLEBAR_HEIGHT + scroll.get_pos().y - scroll.get_scroll_y() ); }
};


/// Fork: the quick bar, eight slots with tools of the Build window (F2 to F9), a small window of its own
class build_quickbar_t : public gui_frame_t
{
	uint8 get_slot_at(scr_coord p) const;

public:
	build_quickbar_t();

	bool infowin_event(event_t const *) OVERRIDE;
	void draw(scr_coord pos, scr_size size) OVERRIDE;

	static void open();
	/// takes the tool of that slot
	static void use(uint8 slot);
};

#endif
