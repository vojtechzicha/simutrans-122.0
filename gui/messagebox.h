/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_MESSAGEBOX_H
#define GUI_MESSAGEBOX_H


#include "base_info.h"
#include "components/action_listener.h"
#include "components/gui_button.h"
#include "components/gui_label.h"
#include "components/gui_location_view_t.h"
#include "components/gui_image.h"
#include "../simcolor.h"
#include "../dataobj/environment.h"

/**
 * A class for Message/news window.
 */
class news_window : public base_infowin_t
{
public:
	FLAGGED_PIXVAL get_titlecolor() const OVERRIDE { return color; }

protected:
	news_window(const char* text, FLAGGED_PIXVAL color);

private:
	FLAGGED_PIXVAL color;
};

/**
 * Displays fatal error message.
 */
class fatal_news : public news_window
{
public:
	fatal_news(const char* text);
};


/**
 * Shows a news window with an image
 */
class news_img : public news_window
{
public:
	news_img(const char* text);
	news_img(const char* text, image_id image, FLAGGED_PIXVAL color = env_t::default_window_title_color);

private:
	void init(image_id image);
	gui_image_t image;
};


/**
 * Shows a news window with a view on some location
 */
class news_loc : public news_window
{
public:
	news_loc(const char* text, koord k, FLAGGED_PIXVAL color = env_t::default_window_title_color);

	void map_rotate90( sint16 new_ysize ) OVERRIDE;

	koord3d get_weltpos(bool) OVERRIDE;

private:
	location_view_t view;
};


/**
 * Fork: asks before a button does its work. The window that owns the button calls ask() from its
 * action_triggered(); on yes the dialog calls that again for the same button, with CONFIRMED as the value.
 * Only one question is open at a time.
 */
class confirm_frame_t : public gui_frame_t, private action_listener_t
{
public:
	/// the value of the second action_triggered() call (a click of the button itself gives 0)
	static const long CONFIRMED = 0x59E5;

	/// the question is already translated, the text of the yes button is not
	static void ask(action_listener_t *owner, gui_action_creator_t *comp, const char *question, const char *yes_text);

	/// to be called in the owner's destructor: its question closes without an answer
	static void owner_closed(const action_listener_t *owner);

	bool has_sticky() const OVERRIDE { return false; }

	bool infowin_event(event_t const*) OVERRIDE;

	void draw(scr_coord pos, scr_size size) OVERRIDE;

	bool action_triggered(gui_action_creator_t*, value_t) OVERRIDE;

	~confirm_frame_t();

private:
	confirm_frame_t(action_listener_t *owner, gui_action_creator_t *comp, const char *question, const char *yes_text);

	void confirm();

	static confirm_frame_t *current;

	action_listener_t *owner; ///< NULL when it is gone or the question is answered
	gui_action_creator_t *comp;
	gui_label_buf_t question;
	button_t bt_yes, bt_cancel;
};

#endif
