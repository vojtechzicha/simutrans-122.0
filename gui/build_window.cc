/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "build_window.h"

#include <algorithm>
#include <stdio.h>
#include <string.h>
#include <string>

#include "build_picture.h"
#include "simwin.h"
#include "tool_selector.h"
#include "components/gui_scrolled_list.h"

#include "../simdebug.h"
#include "../simevent.h"
#include "../simmenu.h"
#include "../simtool.h"
#include "../simworld.h"
#include "../boden/grund.h"
#include "../boden/wege/weg.h"
#include "../dataobj/environment.h"
#include "../dataobj/translator.h"
#include "../descriptor/building_desc.h"
#include "../display/simgraph.h"
#include "../display/viewport.h"
#include "../player/simplay.h"
#include "../utils/simstring.h"


uint8 build_window_t::tab = build_catalog_t::TAB_HERE;
uint8 build_window_t::section = 0xFF;
uint8 build_window_t::sorting = 0;
const char *build_window_t::place = "";
bool build_window_t::side_by_mouse = false;
const char *build_window_t::selected = "";
const tool_t *build_window_t::selected_tool = NULL;


// sizes follow the pakset's tile width (128: pictures of 148 x 98 and so on)
#define PIXELS(n) (get_base_tile_raster_width() * (n) / 128)
#define CARD_WIDTH PIXELS(148)
#define CARD_PICTURE PIXELS(98)
#define CELL_WIDTH PIXELS(47)
#define CELL_HEIGHT PIXELS(74)
#define GAP D_H_SPACE


static void draw_text(scr_rect r, const char *text, PIXVAL color, int align = ALIGN_LEFT)
{
	if(  r.w > 0  ) {
		display_proportional_ellipsis_rgb( r, text, align | DT_CLIP, color, false );
	}
}


/// chosen buttons and rows: the theme's highlight colour with a text that can be read on it
static PIXVAL get_chosen_text()
{
#ifdef RGB555
	const int light = ((SYSCOL_TEXT_HIGHLIGHT >> 7) & 0xF8) * 3 + ((SYSCOL_TEXT_HIGHLIGHT >> 2) & 0xF8) * 6 + ((SYSCOL_TEXT_HIGHLIGHT << 3) & 0xF8);
#else
	const int light = ((SYSCOL_TEXT_HIGHLIGHT >> 8) & 0xF8) * 3 + ((SYSCOL_TEXT_HIGHLIGHT >> 3) & 0xFC) * 6 + ((SYSCOL_TEXT_HIGHLIGHT << 3) & 0xF8);
#endif
	return color_idx_to_rgb( light > 1500 ? COL_BLACK : COL_WHITE );
}


static void draw_box(scr_rect r, PIXVAL fill, PIXVAL edge)
{
	display_fillbox_wh_clip_rgb( r.x, r.y, r.w, r.h, fill, false );
	display_ddd_box_clip_rgb( r.x, r.y, r.w, r.h, edge, edge );
}


/// words of the text on several lines; returns the height
static scr_coord_val draw_wrapped(scr_rect r, const char *text, PIXVAL color, bool visible)
{
	scr_coord_val y = 0;
	std::string line;
	const char *p = text;
	while(  *p  ) {
		const size_t len = strcspn( p, " " );
		const std::string word( p, len );
		const std::string longer = line.empty() ? word : line + " " + word;
		if(  !line.empty()  &&  proportional_string_width( longer.c_str() ) > r.w  ) {
			if(  visible  ) {
				draw_text( scr_rect( r.x, r.y + y, r.w, LINESPACE ), line.c_str(), color );
			}
			y += LINESPACE;
			line = word;
		}
		else {
			line = longer;
		}
		p += len;
		while(  *p == ' '  ) {
			p++;
		}
	}
	if(  !line.empty()  ) {
		if(  visible  ) {
			draw_text( scr_rect( r.x, r.y + y, r.w, LINESPACE ), line.c_str(), color );
		}
		y += LINESPACE;
	}
	return y;
}


static const char *get_count_text(uint32 near_view, uint32 built, char *buf, size_t max)
{
	char number[32];
	number_to_string( number, near_view ? near_view : built, 0 );
	if(  near_view  ) {
		snprintf( buf, max, translator::translate( "%s near" ), number );
	}
	else if(  built  ) {
		snprintf( buf, max, translator::translate( "%s built" ), number );
	}
	else {
		tstrncpy( buf, translator::translate( build_counts_t::is_complete() ? "not built yet" : "counting ..." ), max );
	}
	return buf;
}


// --- parts ----------------------------------------------------------------------------------------

const build_item_t *build_part_t::get_item_at(scr_coord p) const
{
	for(  uint32 i = 0;  i < items.get_count();  i++  ) {
		const scr_rect &r = items[i].r;
		if(  p.x >= r.x  &&  p.y >= r.y  &&  p.x < r.x + r.w  &&  p.y < r.y + r.h  &&  items[i].type != build_item_t::HEADING  &&  items[i].type != build_item_t::TEXT  &&  items[i].type != build_item_t::ROW  &&  items[i].type != build_item_t::STYLE  ) {
			return &items[i];
		}
	}
	return NULL;
}


const build_item_t *build_part_t::get_hovered(scr_coord offset) const
{
	const scr_coord mouse( get_mouse_x(), get_mouse_y() );
	const clip_dimension c = display_get_clip_wh();
	if(  mouse.x < c.x  ||  mouse.y < c.y  ||  mouse.x >= c.xx  ||  mouse.y >= c.yy  ||  win_get_top() != window  ) {
		return NULL;
	}
	return get_item_at( mouse - offset );
}


bool build_part_t::infowin_event(const event_t *ev)
{
	if(  IS_LEFTRELEASE( ev )  ||  IS_RIGHTRELEASE( ev )  ) {
		build_catalog_t::get_cards();
		if(  window->seen_generation != build_catalog_t::get_generation()  ) {
			return false;   // the tools have just changed: the next frame has a new list
		}
		const scr_coord p( ev->mx, ev->my ), c( ev->cx, ev->cy );
		const build_item_t *item = get_item_at( p );
		if(  item  &&  item == get_item_at( c )  ) {
			const build_item_t clicked = *item;   // the click may make a new list
			window->click( clicked, IS_RIGHTRELEASE( ev ) );
			return true;
		}
	}
	return false;
}


// --- tabs

scr_coord_val build_tabs_t::get_height() { return env_t::iconsize.h + LINESPACE + 2 * D_V_SPACE; }


void build_tabs_t::layout()
{
	items.clear();
	for(  uint8 t = 0;  t < build_catalog_t::MAX_TABS;  t++  ) {
		build_item_t i;
		i.type = build_item_t::TAB;
		i.card = t;
		i.version = i.count = 0;
		i.text = build_catalog_t::get_tab_name( t );
		i.value = NULL;
		const scr_coord_val x0 = size.w * t / build_catalog_t::MAX_TABS, x1 = size.w * (t + 1) / build_catalog_t::MAX_TABS;
		i.r = scr_rect( x0, 0, x1 - x0 - 1, size.h );
		items.append( i );
	}
}


static image_id get_tab_icon(uint8 t)
{
	static const char *const bars[build_catalog_t::MAX_TABS] = { NULL, "RAILTOOLS", "ROADTOOLS", "TRAMTOOLS", "SHIPTOOLS", "AIRTOOLS", "SPECIALTOOLS", "SLOPETOOLS", "NGTOOLS" };
	player_t *player = world()->get_active_player();
	if(  t == build_catalog_t::TAB_HERE  ) {
		return tool_t::dialog_tool[DIALOG_MINIMAP]->get_icon( player );
	}
	FOR(vector_tpl<toolbar_t *>, const b, tool_t::toolbar_tool) {
		if(  b->get_default_param()  &&  !strcmp( b->get_default_param(), bars[t] )  ) {
			return b->get_icon( player );
		}
	}
	return IMG_EMPTY;
}


void build_tabs_t::draw(scr_coord offset)
{
	offset += pos;
	const build_item_t *hovered = get_hovered( offset );
	FOR(vector_tpl<build_item_t>, const &i, items) {
		const scr_rect r( offset + i.r.get_pos(), i.r.get_size() );
		const bool on = i.card == window->tab  &&  !*window->search;
		draw_box( r, on ? color_idx_to_rgb( COL_WHITE ) : SYSCOL_LIST_BACKGROUND_SELECTED_NF, SYSCOL_SHADOW );
		const image_id icon = get_tab_icon( i.card );
		if(  icon != IMG_EMPTY  ) {
			display_base_img( icon, r.x + (r.w - env_t::iconsize.w) / 2, r.y + D_V_SPACE, world()->get_active_player_nr(), false, false );
		}
		draw_text( scr_rect( r.x + 1, r.y + env_t::iconsize.h + D_V_SPACE + D_V_SPACE / 2, r.w - 2, LINESPACE ), build_catalog_t::get_tab_text( i.card ), on ? SYSCOL_TEXT : SYSCOL_LIST_TEXT_SELECTED_NOFOCUS, ALIGN_CENTER_H );
		if(  hovered == &i  ) {
			display_ddd_box_clip_rgb( r.x + 1, r.y + 1, r.w - 2, r.h - 2, SYSCOL_TEXT_HIGHLIGHT, SYSCOL_TEXT_HIGHLIGHT );
			win_set_tooltip( get_mouse_x() + TOOLTIP_MOUSE_OFFSET_X, r.y + r.h + TOOLTIP_MOUSE_OFFSET_Y, i.card == build_catalog_t::TAB_HERE ? translator::translate( "What stands around the view" ) : translator::translate( "Right click: the old toolbar" ), &i, this );
		}
	}
}


// --- sections

void build_sections_t::layout()
{
	items.clear();
	const vector_tpl<build_card_t *> &cards = build_catalog_t::get_cards();
	uint32 number[build_catalog_t::MAX_SECTIONS + build_catalog_t::MAX_TABS];
	MEMZERO( number );
	uint32 all = 0;
	const bool here = window->tab == build_catalog_t::TAB_HERE;
	FOR(vector_tpl<build_card_t *>, const c, cards) {
		if(  here  ) {
			// "Here" is divided by tab
			if(  c->get_near()  ) {
				number[build_catalog_t::MAX_SECTIONS + c->tab]++;
				all++;
			}
		}
		else if(  c->tab == window->tab  ) {
			number[c->section]++;
		}
		else if(  window->tab == build_catalog_t::TAB_TRAM  &&  c->section == build_catalog_t::SEC_SIGNALS  ) {
			number[c->section]++;   // trams use rail signals
		}
	}
	scr_coord_val y = D_V_SPACE;
	const scr_coord_val h = LINESPACE + 2 * D_V_SPACE;
	for(  uint32 s = 0;  s <= lengthof(number);  s++  ) {
		// s == 0: everything here, else section or tab s-1
		if(  s == 0 ? !here : !number[s - 1]  ) {
			continue;
		}
		build_item_t i;
		i.type = build_item_t::SECTION;
		i.card = s == 0 ? 0xFF : s - 1;
		i.version = 0;
		i.count = s == 0 ? all : number[s - 1];
		i.text = s == 0 ? "Everything" : s - 1 < build_catalog_t::MAX_SECTIONS ? build_catalog_t::get_section_name( s - 1 ) : build_catalog_t::get_tab_name( s - 1 - build_catalog_t::MAX_SECTIONS );
		i.value = NULL;
		i.r = scr_rect( 0, y, size.w, h );
		items.append( i );
		y += h;
	}
}


uint8 build_sections_t::get_first() const
{
	FOR(vector_tpl<build_item_t>, const &i, items) {
		if(  i.card == window->section  ) {
			return window->section;
		}
	}
	return items.empty() ? 0xFF : items[0].card;
}


void build_sections_t::draw(scr_coord offset)
{
	offset += pos;
	const build_item_t *hovered = get_hovered( offset );
	FOR(vector_tpl<build_item_t>, const &i, items) {
		const scr_rect r( offset + i.r.get_pos(), i.r.get_size() );
		const bool on = i.card == window->section  &&  !*window->search;
		if(  on  ||  hovered == &i  ) {
			display_fillbox_wh_clip_rgb( r.x, r.y, r.w, r.h, on ? SYSCOL_TEXT_HIGHLIGHT : SYSCOL_LIST_BACKGROUND_SELECTED_NF, false );
		}
		const PIXVAL color = on ? get_chosen_text() : hovered == &i ? SYSCOL_LIST_TEXT_SELECTED_NOFOCUS : SYSCOL_TEXT;
		char number[16];
		sprintf( number, "%u", i.count );
		const scr_coord_val w = proportional_string_width( number );
		const scr_coord_val ty = r.y + (r.h - LINESPACE) / 2;
		const char *text = i.card == 0xFF ? translator::translate( i.text ) : i.card < build_catalog_t::MAX_SECTIONS ? build_catalog_t::get_section_text( i.card ) : build_catalog_t::get_tab_text( i.card - build_catalog_t::MAX_SECTIONS );
		draw_text( scr_rect( r.x + D_H_SPACE, ty, r.w - w - 3 * D_H_SPACE, LINESPACE ), text, color );
		draw_text( scr_rect( r.x + r.w - w - D_H_SPACE, ty, w + 1, LINESPACE ), number, color );
	}
}


// --- list

/// near first, then built, then the order of the toolbars
struct card_order_t
{
	uint8 sorting;
	bool by_speed;
	bool operator()(uint32 a, uint32 b) const
	{
		const vector_tpl<build_card_t *> &cards = build_catalog_t::get_cards();
		const build_card_t &x = *cards[a], &y = *cards[b];
		if(  sorting == 2  ) {
			const int c = STRNICMP( build_catalog_t::get_card_name( x ), build_catalog_t::get_card_name( y ), 256 );
			return c ? c < 0 : a < b;
		}
		if(  by_speed  &&  x.versions[0].speed != y.versions[0].speed  ) {
			return x.versions[0].speed < y.versions[0].speed;
		}
		if(  sorting == 0  &&  !by_speed  &&  x.get_near() != y.get_near()  ) {
			return x.get_near() > y.get_near();
		}
		if(  !by_speed  &&  x.get_built() != y.get_built()  ) {
			return x.get_built() > y.get_built();
		}
		return a < b;
	}
};


static void sort_cards(vector_tpl<uint32> &list, uint8 sorting, bool by_speed)
{
	card_order_t compare = { sorting, by_speed };
	std::sort( list.begin(), list.end(), compare );
}


void build_list_t::add_heading(const char *text, uint32 count, scr_coord_val &y)
{
	build_item_t i;
	i.type = build_item_t::HEADING;
	i.card = i.version = 0;
	i.count = count;
	i.text = text;
	i.value = NULL;
	i.r = scr_rect( GAP, y, size.w - 2 * GAP, LINESPACE + D_V_SPACE );
	items.append( i );
	y += i.r.h + D_V_SPACE;
}


void build_list_t::add_cards(const vector_tpl<uint32> &found, const vector_tpl<uint32> *versions, scr_coord_val &y)
{
	const vector_tpl<build_card_t *> &cards = build_catalog_t::get_cards();
	const scr_coord_val w = CARD_WIDTH + 2, h = CARD_PICTURE + 2 + 2 * LINESPACE + D_V_SPACE;
	const int columns = max( 1, (size.w - GAP) / (w + GAP) );
	for(  uint32 n = 0;  n < found.get_count();  n++  ) {
		build_item_t i;
		i.type = build_item_t::CARD;
		i.card = found[n];
		i.version = versions ? (*versions)[n] : cards[found[n]]->get_best_version();
		i.count = 0;
		i.text = i.value = NULL;
		i.r = scr_rect( GAP + (n % columns) * (w + GAP), y + (n / columns) * (h + GAP), w, h );
		items.append( i );
	}
	y += ((found.get_count() + columns - 1) / columns) * (h + GAP);
}


void build_list_t::add_signal_table(scr_coord_val &y)
{
	const vector_tpl<build_card_t *> &cards = build_catalog_t::get_cards();
	const bool tram = window->tab == build_catalog_t::TAB_TRAM;
	// columns: the styles of these signals; rows: what they do
	vector_tpl<const char *> styles;
	vector_tpl<uint32> rows;
	for(  int pass = 0;  pass < 2;  pass++  ) {
		// the pakset's own styles last
		for(  uint32 c = 0;  c < cards.get_count();  c++  ) {
			if(  cards[c]->section != build_catalog_t::SEC_SIGNALS  ||  (cards[c]->tab != window->tab  &&  !tram)  ) {
				continue;
			}
			bool used = false;
			FOR(vector_tpl<build_version_t>, const &v, cards[c]->versions) {
				const char *style = v.get_switch( "Style" );
				if(  tram  &&  cards[c]->tab != build_catalog_t::TAB_TRAM  &&  strcmp( style, "Tram" )  ) {
					continue;
				}
				used = true;
				if(  (strncmp( style, "Pakset", 6 ) == 0) == (pass == 1)  ) {
					styles.append_unique( style );
				}
			}
			if(  used  ) {
				rows.append_unique( c );
			}
		}
	}
	// the styles built most stand first
	vector_tpl<uint32> used_styles;
	FOR(vector_tpl<const char *>, const style, styles) {
		uint32 n = 0;
		FOR(vector_tpl<uint32>, const c, rows) {
			FOR(vector_tpl<build_version_t>, const &v, cards[c]->versions) {
				n += v.get_switch( "Style" ) == style ? v.get_built() : 0;
			}
		}
		used_styles.append( n );
	}
	for(  uint32 a = 1;  a < styles.get_count();  a++  ) {
		for(  uint32 b = a;  b > 0  &&  used_styles[b] > used_styles[b-1];  b--  ) {
			std::swap( used_styles[b], used_styles[b-1] );
			std::swap( styles[b], styles[b-1] );
		}
	}
	for(  uint32 a = 1;  a < rows.get_count();  a++  ) {
		for(  uint32 b = a;  b > 0  &&  cards[rows[b]]->function < cards[rows[b-1]]->function;  b--  ) {
			std::swap( rows[b], rows[b-1] );
		}
	}
	const scr_coord_val cell = CELL_WIDTH + 2 + D_H_SPACE / 2;
	const scr_coord_val label = max( PIXELS(96), size.w - GAP - (scr_coord_val)styles.get_count() * cell - GAP );
	for(  uint32 s = 0;  s < styles.get_count();  s++  ) {
		build_item_t i;
		i.type = build_item_t::STYLE;
		i.card = i.version = i.count = 0;
		i.text = styles[s];
		i.value = NULL;
		i.r = scr_rect( GAP + label + s * cell, y, CELL_WIDTH + 2, 2 * LINESPACE );
		items.append( i );
	}
	y += 2 * LINESPACE + D_V_SPACE;
	FOR(vector_tpl<uint32>, const c, rows) {
		build_item_t row;
		row.type = build_item_t::ROW;
		row.card = c;
		row.version = row.count = 0;
		row.text = row.value = NULL;
		const scr_coord_val text_h = draw_wrapped( scr_rect( 0, 0, label - GAP, 0 ), build_catalog_t::get_card_name( *cards[c] ), 0, false ) + draw_wrapped( scr_rect( 0, 0, label - GAP, 0 ), translator::translate( build_catalog_t::get_function_text( cards[c]->function ) ), 0, false );
		const scr_coord_val h = max( CELL_HEIGHT + 2, text_h );
		row.r = scr_rect( GAP, y, label - GAP, h );
		items.append( row );
		for(  uint32 s = 0;  s < styles.get_count();  s++  ) {
			// all versions of this style share the cell; the one in hand or the most built one shows
			sint32 best = -1;
			uint32 count = 0;
			for(  uint32 k = 0;  k < cards[c]->versions.get_count();  k++  ) {
				const build_version_t &v = cards[c]->versions[k];
				if(  v.get_switch( "Style" ) != styles[s]  ||  (tram  &&  cards[c]->tab != build_catalog_t::TAB_TRAM  &&  strcmp( styles[s], "Tram" ))  ) {
					continue;
				}
				count++;
				if(  best < 0  ||  v.get_near() > cards[c]->versions[best].get_near()  ||  (v.get_near() == cards[c]->versions[best].get_near()  &&  v.get_built() > cards[c]->versions[best].get_built())  ) {
					best = k;
				}
			}
			if(  best >= 0  ) {
				build_item_t i;
				i.type = build_item_t::CELL;
				i.card = c;
				i.version = best;
				i.count = count;
				i.text = styles[s];
				i.value = NULL;
				i.r = scr_rect( GAP + label + s * cell, y, CELL_WIDTH + 2, CELL_HEIGHT + 2 );
				items.append( i );
			}
		}
		y += h + D_V_SPACE;
	}
}


void build_list_t::layout(scr_coord_val width)
{
	size.w = width;
	items.clear();
	const vector_tpl<build_card_t *> &cards = build_catalog_t::get_cards();
	scr_coord_val y = D_V_SPACE;
	vector_tpl<uint32> found, versions, rest;

	char words[256];
	build_catalog_t::normalise( window->search, words, sizeof(words) );
	if(  *words  &&  strcmp( words, " " )  ) {
		// search: the best version that has all the words, by tab and section
		vector_tpl<uint32> all;
		for(  uint32 c = 0;  c < cards.get_count();  c++  ) {
			all.append( c );
		}
		sort_cards( all, window->sorting, false );
		uint32 total = 0;
		for(  uint32 t = 0;  t < build_catalog_t::MAX_TABS;  t++  ) {
			for(  uint32 s = 0;  s < build_catalog_t::MAX_SECTIONS;  s++  ) {
				found.clear();
				versions.clear();
				FOR(vector_tpl<uint32>, const c, all) {
					if(  cards[c]->tab != t  ||  cards[c]->section != s  ) {
						continue;
					}
					const uint32 usual = cards[c]->get_best_version();
					sint32 best = build_catalog_t::matches( *cards[c], cards[c]->versions[usual], words )  &&  !cards[c]->versions[usual].borrowed ? (sint32)usual : -1;
					for(  uint32 k = 0;  k < cards[c]->versions.get_count();  k++  ) {
						const build_version_t &v = cards[c]->versions[k];
						if(  !v.borrowed  &&  build_catalog_t::matches( *cards[c], v, words )  &&  (best < 0  ||  v.get_near() > cards[c]->versions[best].get_near()  ||  (v.get_near() == cards[c]->versions[best].get_near()  &&  v.get_built() > cards[c]->versions[best].get_built()))  ) {
							best = k;
						}
					}
					if(  best >= 0  ) {
						found.append( c );
						versions.append( best );
					}
				}
				if(  !found.empty()  ) {
					add_heading( build_catalog_t::get_section_text( s ), found.get_count(), y );
					items.back().value = build_catalog_t::get_tab_text( t );
					add_cards( found, &versions, y );
					total += found.get_count();
				}
			}
		}
		if(  total == 0  ) {
			add_heading( "Nothing found. Try fewer or shorter words.", 0, y );
		}
	}
	else if(  window->tab == build_catalog_t::TAB_HERE  ) {
		// what stands around the view, stops and platforms first
		static const uint8 order[] = {
			build_catalog_t::SEC_STOPS, build_catalog_t::SEC_PLATFORMS, build_catalog_t::SEC_BUS_STATIONS, build_catalog_t::SEC_SIGNALS, build_catalog_t::SEC_SIGNS,
			build_catalog_t::SEC_TRACK, build_catalog_t::SEC_ROADS, build_catalog_t::SEC_WIRES, build_catalog_t::SEC_LIGHTS, build_catalog_t::SEC_GOODS, build_catalog_t::SEC_BUILDINGS,
			build_catalog_t::SEC_DEPOTS
		};
		for(  uint32 o = 0;  o < lengthof(order) + build_catalog_t::MAX_SECTIONS;  o++  ) {
			const uint8 s = o < lengthof(order) ? order[o] : o - lengthof(order);
			bool done = false;
			for(  uint32 k = 0;  k < lengthof(order)  &&  o >= lengthof(order);  k++  ) {
				done |= order[k] == s;
			}
			for(  uint32 t = 0;  t < build_catalog_t::MAX_TABS  &&  !done;  t++  ) {
				if(  window->section != 0xFF  &&  window->section != build_catalog_t::MAX_SECTIONS + t  ) {
					continue;
				}
				found.clear();
				for(  uint32 c = 0;  c < cards.get_count();  c++  ) {
					if(  cards[c]->tab == t  &&  cards[c]->section == s  &&  cards[c]->get_near()  ) {
						found.append( c );
					}
				}
				if(  !found.empty()  ) {
					sort_cards( found, window->sorting, false );
					add_heading( build_catalog_t::get_section_text( s ), found.get_count(), y );
					items.back().value = build_catalog_t::get_tab_text( t );
					add_cards( found, NULL, y );
				}
			}
		}
		if(  items.empty()  ) {
			add_heading( "Nothing is built around the view.", 0, y );
		}
	}
	else if(  window->section == build_catalog_t::SEC_SIGNALS  ) {
		add_signal_table( y );
	}
	else {
		// the places of this section
		vector_tpl<const char *> places;
		bool others = false;
		for(  uint32 c = 0;  c < cards.get_count();  c++  ) {
			if(  cards[c]->tab == window->tab  &&  cards[c]->section == window->section  ) {
				if(  *cards[c]->place  ) {
					places.append_unique( cards[c]->place );
				}
				else {
					others = true;
				}
				rest.append( c );
			}
		}
		if(  !places.empty()  &&  (others  ||  places.get_count() > 1)  ) {
			scr_coord_val x = GAP;
			for(  uint32 n = 0;  n < places.get_count() + 2;  n++  ) {
				if(  n == places.get_count() + 1  &&  !others  ) {
					continue;
				}
				build_item_t i;
				i.type = build_item_t::PLACE;
				i.card = i.version = i.count = 0;
				i.text = n == 0 ? "" : n <= places.get_count() ? places[n - 1] : "-";
				i.value = NULL;
				const char *shown = n == 0 ? translator::translate( "All places" ) : n <= places.get_count() ? places[n - 1] : translator::translate( "Not tied to a place" );
				const scr_coord_val w = proportional_string_width( shown ) + 2 * D_H_SPACE;
				if(  x + w > size.w - GAP  &&  x > GAP  ) {
					x = GAP;
					y += LINESPACE + D_V_SPACE + D_V_SPACE;
				}
				i.value = shown;
				i.r = scr_rect( x, y, w, LINESPACE + D_V_SPACE );
				items.append( i );
				x += w + D_H_SPACE;
			}
			y += LINESPACE + 3 * D_V_SPACE;
		}
		FOR(vector_tpl<uint32>, const c, rest) {
			if(  !*window->place  ||  (*window->place == '-' ? !*cards[c]->place : cards[c]->place == window->place)  ) {
				found.append( c );
			}
		}
		rest.clear();
		sort_cards( found, window->sorting, window->section == build_catalog_t::SEC_TRACK  ||  window->section == build_catalog_t::SEC_ROADS );
		vector_tpl<uint32> built;
		FOR(vector_tpl<uint32>, const c, found) {
			// tools without an object and, before the count is complete, everything stand in the first part
			if(  cards[c]->get_built()  ||  cards[c]->get_near()  ||  !cards[c]->versions[0].desc  ||  !build_counts_t::is_complete()  ) {
				built.append( c );
			}
			else {
				rest.append( c );
			}
		}
		add_cards( built, NULL, y );
		if(  !rest.empty()  ) {
			add_heading( "Not built on this map yet", rest.get_count(), y );
			add_cards( rest, NULL, y );
		}
	}
	content = scr_size( width, y + D_V_SPACE );
	set_size( content );
}


/// a round speed limit sign in the corner of ways and wires
static void draw_speed(scr_coord p, sint32 speed)
{
	char text[16];
	sprintf( text, "%d", speed );
	const scr_coord_val r = max( LINESPACE, proportional_string_width( text ) ) / 2 + 5;
	display_filled_circle_rgb( p.x + r, p.y + r, r, color_idx_to_rgb( COL_RED ) );
	display_filled_circle_rgb( p.x + r, p.y + r, r - 3, color_idx_to_rgb( COL_WHITE ) );
	display_proportional_clip_rgb( p.x + r - proportional_string_width( text ) / 2, p.y + r - LINESPACE / 2 + 1, text, ALIGN_LEFT, color_idx_to_rgb( COL_BLACK ), false );
}


void build_list_t::draw(scr_coord offset)
{
	offset += pos;
	const vector_tpl<build_card_t *> &cards = build_catalog_t::get_cards();
	const clip_dimension clip = display_get_clip_wh();
	const build_item_t *hovered = get_hovered( offset );
	uint32 hand_card = 0, hand_version = 0;
	const bool in_hand = build_window_t::get_in_hand( hand_card, hand_version );
	const PIXVAL white = color_idx_to_rgb( COL_WHITE ), yellow = color_idx_to_rgb( COL_YELLOW );
	char buf[256];

	FOR(vector_tpl<build_item_t>, const &i, items) {
		const scr_rect r( offset + i.r.get_pos(), i.r.get_size() );
		if(  r.y >= clip.yy  ||  r.y + r.h <= clip.y  ) {
			continue;
		}
		switch(  i.type  ) {
			case build_item_t::HEADING: {
				if(  i.value  ) {
					snprintf( buf, sizeof(buf), "%s, %s", i.value, i.text );
				}
				else {
					tstrncpy( buf, translator::translate( i.text ), sizeof(buf) );
				}
				draw_text( scr_rect( r.x, r.y, r.w, LINESPACE ), buf, SYSCOL_TEXT_HIGHLIGHT );
				if(  i.count  ) {
					sprintf( buf, "%u", i.count );
					draw_text( scr_rect( r.x, r.y, r.w, LINESPACE ), buf, SYSCOL_TEXT_HIGHLIGHT, ALIGN_RIGHT );
				}
				display_fillbox_wh_clip_rgb( r.x, r.y + r.h - 1, r.w, 1, SYSCOL_SHADOW, false );
				break;
			}

			case build_item_t::PLACE: {
				const bool on = !strcmp( i.text, window->place );
				draw_box( r, on ? SYSCOL_TEXT_HIGHLIGHT : hovered == &i ? SYSCOL_LIST_BACKGROUND_SELECTED_NF : white, SYSCOL_SHADOW );
				draw_text( scr_rect( r.x + D_H_SPACE, r.y + (r.h - LINESPACE) / 2, r.w - D_H_SPACE, LINESPACE ), i.value, on ? get_chosen_text() : SYSCOL_TEXT );
				break;
			}

			case build_item_t::CARD: {
				const build_card_t &c = *cards[i.card];
				const bool on = in_hand  &&  hand_card == i.card;
				const uint32 version = on ? hand_version : i.version;
				const build_version_t &v = c.versions[version];
				if(  on  ) {
					display_fillbox_wh_clip_rgb( r.x - 3, r.y - 3, r.w + 6, r.h + 6, yellow, false );
				}
				draw_box( r, white, on  ||  hovered == &i ? color_idx_to_rgb( COL_BLACK ) : SYSCOL_SHADOW );
				build_picture_t::draw( v, scr_rect( r.x + 1, r.y + 1, CARD_WIDTH, CARD_PICTURE ), build_picture_t::CARD );
				if(  v.speed > 0  ) {
					draw_speed( scr_coord( r.x + 4, r.y + 4 ), v.speed );
				}
				const scr_coord_val ty = r.y + CARD_PICTURE + 2 + D_V_SPACE / 2;
				draw_text( scr_rect( r.x + 4, ty, r.w - 6, LINESPACE ), build_catalog_t::get_card_name( c ), color_idx_to_rgb( COL_BLACK ) );
				if(  v.desc  ) {
					get_count_text( c.get_near(), c.get_built(), buf, sizeof(buf) );
					if(  c.get_own_count() > 1  ) {
						const size_t n = strlen( buf );
						snprintf( buf + n, sizeof(buf) - n, translator::translate( ", %u kinds" ), c.get_own_count() );
					}
				}
				else {
					// what the tooltip says after the name: the price
					const char *tip = v.tool->get_tooltip( world()->get_active_player() );
					const char *price = strrchr( tip, ',' );
					while(  price  &&  price > tip + 1  &&  price[1] >= '0'  &&  price[1] <= '9'  ) {
						// a comma inside the number
						const char *p = price - 1;
						while(  p > tip  &&  *p != ','  ) {
							p--;
						}
						price = *p == ',' ? p : NULL;
					}
					tstrncpy( buf, price  &&  price[1] == ' ' ? price + 2 : "", sizeof(buf) );
				}
				draw_text( scr_rect( r.x + 4, ty + LINESPACE, r.w - 6, LINESPACE ), buf, color_idx_to_rgb( MN_GREY0 ) );
				if(  hovered == &i  ) {
					tstrncpy( buf, v.desc ? build_catalog_t::get_text( v.desc->get_name() ) : build_catalog_t::get_card_name( c ), sizeof(buf) );
					win_set_tooltip( get_mouse_x() + TOOLTIP_MOUSE_OFFSET_X, get_mouse_y() + TOOLTIP_MOUSE_OFFSET_Y, buf, &i, this );
				}
				break;
			}

			case build_item_t::STYLE:
				draw_wrapped( r, build_catalog_t::get_text( i.text ), SYSCOL_TEXT_HIGHLIGHT, true );
				break;

			case build_item_t::ROW:
				draw_wrapped( scr_rect( r.x, r.y + draw_wrapped( r, build_catalog_t::get_card_name( *cards[i.card] ), SYSCOL_TEXT_HIGHLIGHT, true ), r.w, r.h ), translator::translate( build_catalog_t::get_function_text( cards[i.card]->function ) ), SYSCOL_TEXT, true );
				break;

			case build_item_t::CELL: {
				const build_card_t &c = *cards[i.card];
				const bool on = in_hand  &&  hand_card == i.card  &&  c.versions[hand_version].get_switch( "Style" ) == i.text;
				const build_version_t &v = c.versions[on ? hand_version : i.version];
				if(  on  ) {
					display_fillbox_wh_clip_rgb( r.x - 2, r.y - 2, r.w + 4, r.h + 4, yellow, false );
				}
				draw_box( r, white, on  ||  hovered == &i ? color_idx_to_rgb( COL_BLACK ) : SYSCOL_SHADOW );
				build_picture_t::draw( v, scr_rect( r.x + 1, r.y + 1, CELL_WIDTH, CELL_HEIGHT ), build_picture_t::CELL );
				if(  i.count > 1  ) {
					sprintf( buf, "%u", i.count );
					const scr_coord_val w = proportional_string_width( buf ) + 4;
					display_fillbox_wh_clip_rgb( r.x + r.w - w - 1, r.y + r.h - LINESPACE - 1, w, LINESPACE, SYSCOL_TEXT_HIGHLIGHT, false );
					display_proportional_clip_rgb( r.x + r.w - w + 1, r.y + r.h - LINESPACE - 1, buf, ALIGN_LEFT, get_chosen_text(), false );
				}
				if(  hovered == &i  ) {
					tstrncpy( buf, build_catalog_t::get_text( v.desc->get_name() ), sizeof(buf) );
					win_set_tooltip( get_mouse_x() + TOOLTIP_MOUSE_OFFSET_X, get_mouse_y() + TOOLTIP_MOUSE_OFFSET_Y, buf, &i, this );
				}
				break;
			}
		}
	}
}


// --- detail

scr_coord_val build_detail_t::get_height() { return PIXELS(211); }
scr_coord_val build_detail_t::get_picture_width() { return PIXELS(270); }


void build_detail_t::layout()
{
	items.clear();
	uint32 card, version;
	if(  !build_window_t::get_in_hand( card, version )  ) {
		return;
	}
	const build_card_t &c = *build_catalog_t::get_cards()[card];
	const build_version_t &v = c.versions[version];
	const scr_coord_val x0 = get_picture_width() + 2 * D_H_SPACE;
	const scr_coord_val chip = LINESPACE + D_V_SPACE;

	// buttons at the bottom
	bool slotted = false;
	for(  uint8 s = 0;  s < build_catalog_t::MAX_SLOTS;  s++  ) {
		slotted |= v.desc  &&  !strcmp( build_catalog_t::get_slot( s ), v.name );
	}
	scr_coord_val x = x0;
	for(  int b = 0;  b < 2  &&  v.desc;  b++  ) {
		build_item_t i;
		i.type = b ? build_item_t::RENAME_BUTTON : build_item_t::SLOT_BUTTON;
		i.card = card;
		i.version = version;
		i.count = slotted;
		i.value = NULL;
		i.text = b ? "Rename" : slotted ? "Off the quick bar" : "To the quick bar";
		const scr_coord_val w = proportional_string_width( translator::translate( i.text ) ) + 2 * D_H_SPACE;
		i.r = scr_rect( x, size.h - chip - D_V_SPACE, w, chip );
		items.append( i );
		x += w + D_H_SPACE;
	}

	// switches from the bottom up are hard to read: from below the texts down
	scr_coord_val y = D_V_SPACE + 3 * LINESPACE + 2 * LINESPACE + D_V_SPACE;
	if(  c.section == build_catalog_t::SEC_SIGNALS  ) {
		y += 2 * LINESPACE;
	}
	vector_tpl<const char *> names;
	for(  int pass = 0;  pass < 2;  pass++  ) {
		FOR(vector_tpl<build_version_t>, const &o, c.versions) {
			for(  uint8 s = 0;  s < o.switch_count;  s++  ) {
				// the side comes first
				if(  !strcmp( o.switches[s].name, "Side" ) == (pass == 0)  ) {
					names.append_unique( o.switches[s].name );
				}
			}
		}
	}
	FOR(vector_tpl<const char *>, const name, names) {
		vector_tpl<const char *> values;
		FOR(vector_tpl<build_version_t>, const &o, c.versions) {
			if(  const char *value = o.get_switch( name )  ) {
				values.append_unique( value );
			}
		}
		if(  values.get_count() < 2  ) {
			continue;
		}
		const bool side = !strcmp( name, "Side" );
		bool left = false, right = false;
		FOR(vector_tpl<const char *>, const value, values) {
			left |= !strcmp( value, "Left side" );
			right |= !strcmp( value, "Right side" );
		}
		build_item_t i;
		i.type = build_item_t::TEXT;
		i.card = card;
		i.version = version;
		i.count = 0;
		i.text = name;
		i.value = NULL;
		const scr_coord_val label = PIXELS(62);
		i.r = scr_rect( x0, y, label, chip );
		items.append( i );
		x = x0 + label;
		for(  uint32 n = 0;  n < values.get_count() + (side  &&  left  &&  right);  n++  ) {
			const bool mouse = n == values.get_count();
			i.type = mouse ? build_item_t::SIDE_BY_MOUSE : build_item_t::SWITCH;
			i.text = name;
			i.value = mouse ? "By the mouse" : values[n];
			// does it go with the other switches as they are?
			bool fits = mouse;
			FOR(vector_tpl<build_version_t>, const &o, c.versions) {
				const char *value = o.get_switch( name );
				fits |= value == i.value  &&  o.count_equal( v ) + (value != v.get_switch( name )) >= v.switch_count;
			}
			i.count = fits;
			const scr_coord_val w = proportional_string_width( build_catalog_t::get_text( i.value ) ) + 2 * D_H_SPACE;
			if(  x + w > size.w - D_H_SPACE  &&  x > x0 + label  ) {
				x = x0 + label;
				y += chip + 2;
			}
			i.r = scr_rect( x, y, w, chip );
			items.append( i );
			x += w + 3;
		}
		y += chip + D_V_SPACE;
	}
}


void build_detail_t::draw(scr_coord offset)
{
	offset += pos;
	const PIXVAL white = color_idx_to_rgb( COL_WHITE );
	display_fillbox_wh_clip_rgb( offset.x, offset.y - 1, size.w, 1, SYSCOL_SHADOW, false );
	const scr_coord_val x0 = offset.x + get_picture_width() + 2 * D_H_SPACE;
	const scr_coord_val w = offset.x + size.w - x0 - D_H_SPACE;
	uint32 card, version;
	if(  !build_window_t::get_in_hand( card, version )  ) {
		draw_wrapped( scr_rect( offset.x + 2 * D_H_SPACE, offset.y + 2 * D_V_SPACE, size.w - 4 * D_H_SPACE, size.h ), translator::translate( "Click a card to take its tool, or point at something on the map and press q." ), SYSCOL_TEXT, true );
		return;
	}
	const build_card_t &c = *build_catalog_t::get_cards()[card];
	const build_version_t &v = c.versions[version];
	build_picture_t::draw( v, scr_rect( offset.x, offset.y, get_picture_width(), size.h ), build_picture_t::LARGE );

	scr_coord_val y = offset.y + D_V_SPACE;
	if(  !window->rename_input.is_visible()  ) {
		draw_text( scr_rect( x0, y, w, LINESPACE ), build_catalog_t::get_card_name( c ), SYSCOL_TEXT_HIGHLIGHT );
	}
	y += LINESPACE;
	char buf[1024];
	if(  v.desc  ) {
		draw_text( scr_rect( x0, y, w, LINESPACE ), build_catalog_t::get_text( v.desc->get_name() ), SYSCOL_TEXT );
	}
	y += LINESPACE;
	// the tooltip of the tool after the name: price, upkeep, capacity or speed
	tstrncpy( buf, v.tool->get_tooltip( world()->get_active_player() ), sizeof(buf) );
	const char *facts = buf;
	for(  const char *p = buf;  *p;  p++  ) {
		if(  *p == ','  &&  p[1] == ' '  &&  (p[2] == '-'  ||  (p[2] >= '0'  &&  p[2] <= '9'))  ) {
			facts = p + 2;
			break;
		}
	}
	y += max( LINESPACE, draw_wrapped( scr_rect( x0, y, w, LINESPACE ), facts, SYSCOL_TEXT, true ) );
	if(  v.borrowed  ) {
		draw_text( scr_rect( x0, y, w, LINESPACE ), translator::translate( "The slowest one that is fast enough" ), SYSCOL_TEXT );
		y += LINESPACE;
	}
	else if(  v.desc  ) {
		char built[32], near_view[32];
		number_to_string( built, v.get_built(), 0 );
		number_to_string( near_view, v.get_near(), 0 );
		snprintf( buf, sizeof(buf), translator::translate( "Built %s times, %s near the view" ), built, near_view );
		draw_text( scr_rect( x0, y, w, LINESPACE ), buf, SYSCOL_TEXT );
		y += LINESPACE;
	}
	if(  c.section == build_catalog_t::SEC_SIGNALS  ) {
		draw_wrapped( scr_rect( x0, y, w, 2 * LINESPACE ), translator::translate( build_catalog_t::get_function_text( c.function ) ), SYSCOL_TEXT, true );
	}

	const build_item_t *hovered = get_hovered( offset );
	const char *side = v.get_switch( "Side" );
	FOR(vector_tpl<build_item_t>, const &i, items) {
		const scr_rect r( offset + i.r.get_pos(), i.r.get_size() );
		const scr_coord_val ty = r.y + (r.h - LINESPACE) / 2;
		if(  i.type == build_item_t::TEXT  ) {
			draw_text( scr_rect( r.x, ty, r.w, LINESPACE ), build_catalog_t::get_text( i.text ), SYSCOL_TEXT );
			continue;
		}
		bool on = false;
		const char *text = i.text;
		if(  i.type == build_item_t::SWITCH  ) {
			text = i.value;
			on = v.get_switch( i.text ) == i.value  &&  !(build_window_t::side_by_mouse  &&  side  &&  !strcmp( i.text, "Side" ));
		}
		else if(  i.type == build_item_t::SIDE_BY_MOUSE  ) {
			text = i.value;
			on = build_window_t::side_by_mouse;
		}
		draw_box( r, on ? SYSCOL_TEXT_HIGHLIGHT : hovered == &i ? SYSCOL_LIST_BACKGROUND_SELECTED_NF : white, SYSCOL_SHADOW );
		draw_text( scr_rect( r.x + D_H_SPACE, ty, r.w - D_H_SPACE, LINESPACE ), build_catalog_t::get_text( text ), on ? get_chosen_text() : i.type == build_item_t::SWITCH  &&  !i.count ? color_idx_to_rgb( MN_GREY1 ) : SYSCOL_TEXT );
	}
}


// --- the window -----------------------------------------------------------------------------------

build_window_t::build_window_t() :
	gui_frame_t( translator::translate( "Build" ) ),
	tabs( this ),
	sections( this ),
	list( this ),
	scroll( &list ),
	detail( this )
{
	set_table_layout( 0, 0 );   // the parts are placed by place_parts()
	search[0] = 0;
	rename_text[0] = 0;
	seen_generation = seen_counts = 0;
	seen_center = koord::invalid;
	seen_complete = false;
	seen_tool = NULL;
	relayout = redraw = true;
	last_scroll = 0;
	new_focus = FOCUS_KEEP;

	input.set_text( search, sizeof(search) );
	input.add_listener( this );
	add_component( &input );

	order.new_component<gui_scrolled_list_t::const_text_scrollitem_t>( translator::translate( "Nearest first" ), SYSCOL_TEXT );
	order.new_component<gui_scrolled_list_t::const_text_scrollitem_t>( translator::translate( "Most used first" ), SYSCOL_TEXT );
	order.new_component<gui_scrolled_list_t::const_text_scrollitem_t>( translator::translate( "By name" ), SYSCOL_TEXT );
	order.set_selection( sorting );
	order.add_listener( this );
	add_component( &order );

	add_component( &tabs );
	add_component( &sections );
	scroll.set_show_scroll_x( false );
	scroll.set_scroll_amount_y( CARD_PICTURE * 2 / 3 );
	add_component( &scroll );
	add_component( &detail );
	rename_input.set_text( rename_text, sizeof(rename_text) );
	rename_input.add_listener( this );
	rename_input.set_visible( false );
	add_component( &rename_input );

	build_counts_t::advance();

	set_resizemode( diagonal_resize );
	const scr_coord_val w = max( PIXELS(640), PIXELS(128) + 3 * (CARD_WIDTH + 2 + GAP) + GAP + D_SCROLLBAR_WIDTH );
	set_min_windowsize( scr_size( PIXELS(128) + 2 * (CARD_WIDTH + 2 + GAP) + GAP + D_SCROLLBAR_WIDTH, PIXELS(480) ) );
	set_windowsize( scr_size( w, max( PIXELS(480), display_get_height() - env_t::iconsize.h - win_get_statusbar_height() ) ) );
}


void build_window_t::set_windowsize(scr_size size)
{
	gui_frame_t::set_windowsize( size );
	place_parts();
}


void build_window_t::place_parts()
{
	const scr_size s = get_client_windowsize();
	scr_coord_val y = D_V_SPACE;
	const scr_coord_val order_w = PIXELS(130);
	input.set_pos( scr_coord( D_H_SPACE, y ) );
	input.set_size( scr_size( s.w - order_w - 3 * D_H_SPACE, D_EDIT_HEIGHT ) );
	order.set_pos( scr_coord( s.w - order_w - D_H_SPACE, y ) );
	order.set_size( scr_size( order_w, D_EDIT_HEIGHT ) );
	order.set_max_size( scr_size( order_w, D_EDIT_HEIGHT + LINESPACE * 5 ) );
	y += D_EDIT_HEIGHT + D_V_SPACE;
	tabs.set_pos( scr_coord( D_H_SPACE, y ) );
	tabs.set_size( scr_size( s.w - 2 * D_H_SPACE, build_tabs_t::get_height() ) );
	y += build_tabs_t::get_height();
	const scr_coord_val h = max( 0, s.h - y - build_detail_t::get_height() - 1 );
	sections.set_pos( scr_coord( 0, y ) );
	sections.set_size( scr_size( PIXELS(128), h ) );
	scroll.set_pos( scr_coord( PIXELS(128), y ) );
	scroll.set_size( scr_size( s.w - PIXELS(128), h ) );
	detail.set_pos( scr_coord( 0, y + h + 1 ) );
	detail.set_size( scr_size( s.w, build_detail_t::get_height() ) );
	const scr_coord_val x0 = build_detail_t::get_picture_width() + 2 * D_H_SPACE;
	rename_input.set_pos( scr_coord( x0, y + h + 1 ) );
	rename_input.set_size( scr_size( s.w - x0 - D_H_SPACE, D_EDIT_HEIGHT ) );
	relayout = true;
}


void build_window_t::update_lists()
{
	relayout = false;
	redraw = true;
	seen_generation = build_catalog_t::get_generation();
	seen_center = world()->get_viewport()->get_world_position();
	seen_complete = build_counts_t::is_complete();
	tabs.layout();
	sections.layout();
	section = sections.get_first();
	// the list is as wide as the pane without its scroll bar
	list.layout( scroll.get_size().w - D_SCROLLBAR_WIDTH );
	scroll.set_size( scroll.get_size() );
	detail.layout();
}


void build_window_t::click(const build_item_t &i, bool right)
{
	redraw = true;
	new_focus = FOCUS_NONE;   // keys belong to the map again
	switch(  i.type  ) {
		case build_item_t::TAB:
			if(  right  ) {
				static const char *const bars[build_catalog_t::MAX_TABS] = { NULL, "RAILTOOLS", "ROADTOOLS", "TRAMTOOLS", "SHIPTOOLS", "AIRTOOLS", "SPECIALTOOLS", "SLOPETOOLS", "NGTOOLS" };
				FOR(vector_tpl<toolbar_t *>, const b, tool_t::toolbar_tool) {
					if(  bars[i.card]  &&  b->get_default_param()  &&  !strcmp( b->get_default_param(), bars[i.card] )  ) {
						b->show_toolbar( world()->get_active_player() );
						break;
					}
				}
				return;
			}
			tab = i.card;
			section = 0xFF;
			place = "";
			search[0] = 0;
			scroll.set_scroll_position( 0, 0 );
			relayout = true;
			break;
		case build_item_t::SECTION:
			section = i.card;
			place = "";
			search[0] = 0;
			scroll.set_scroll_position( 0, 0 );
			relayout = true;
			break;
		case build_item_t::PLACE:
			place = i.text;
			scroll.set_scroll_position( 0, 0 );
			relayout = true;
			break;
		case build_item_t::CARD: {
			uint32 c, v;
			// a second click on the card in hand keeps its version
			take( i.card, get_in_hand( c, v )  &&  c == i.card ? v : i.version, false );
			break;
		}
		case build_item_t::CELL: {
			uint32 c, v, take_version = i.version;
			if(  get_in_hand( c, v )  &&  c == i.card  ) {
				// clicking on goes through the versions of this style
				const build_card_t &card = *build_catalog_t::get_cards()[c];
				if(  card.versions[v].get_switch( "Style" ) == i.text  ) {
					do {
						v = (v + 1) % card.versions.get_count();
					} while(  card.versions[v].get_switch( "Style" ) != i.text  );
					take_version = v;
				}
			}
			take( i.card, take_version, false );
			break;
		}
		case build_item_t::SWITCH:
			if(  !strcmp( i.text, "Side" )  ) {
				side_by_mouse = false;
			}
			set_switch( i.text, i.value );
			break;
		case build_item_t::SIDE_BY_MOUSE:
			side_by_mouse = !side_by_mouse;
			break;
		case build_item_t::SLOT_BUTTON: {
			const build_version_t &v = build_catalog_t::get_cards()[i.card]->versions[i.version];
			if(  i.count  ) {
				for(  uint8 s = 0;  s < build_catalog_t::MAX_SLOTS;  s++  ) {
					if(  !strcmp( build_catalog_t::get_slot( s ), v.name )  ) {
						build_catalog_t::set_slot( s, "" );
					}
				}
			}
			else {
				uint8 s = 0;
				while(  s < build_catalog_t::MAX_SLOTS - 1  &&  *build_catalog_t::get_slot( s )  ) {
					s++;   // the last one is used again when all are full
				}
				build_catalog_t::set_slot( s, v.name );
				build_quickbar_t::open();
				top_win( this );
			}
			detail.layout();
			break;
		}
		case build_item_t::RENAME_BUTTON:
			tstrncpy( rename_text, build_catalog_t::get_card_name( *build_catalog_t::get_cards()[i.card] ), sizeof(rename_text) );
			rename_input.set_text( rename_text, sizeof(rename_text) );
			rename_input.set_visible( true );
			new_focus = FOCUS_RENAME;
			break;
		default:
			break;
	}
}


bool build_window_t::action_triggered(gui_action_creator_t *comp, value_t)
{
	if(  comp == &input  ) {
		new_focus = FOCUS_NONE;
	}
	else if(  comp == &order  ) {
		sorting = max( 0, order.get_selection() );
		relayout = true;
	}
	else if(  comp == &rename_input  ) {
		uint32 card, version;
		if(  get_in_hand( card, version )  ) {
			build_catalog_t::rename_card( *build_catalog_t::get_cards()[card], rename_text );
		}
		rename_input.set_visible( false );
		new_focus = FOCUS_NONE;
		relayout = true;
	}
	return true;
}


/// the focus may only change when no event is under way in the window
void build_window_t::apply_focus()
{
	if(  new_focus != FOCUS_KEEP  ) {
		set_focus( new_focus == FOCUS_RENAME ? &rename_input : NULL );
		new_focus = FOCUS_KEEP;
	}
}


bool build_window_t::infowin_event(const event_t *ev)
{
	if(  ev->ev_class == EVENT_KEYBOARD  ) {
		gui_component_t *const focus = get_focus();
		if(  focus != &input  &&  focus != &rename_input  ) {
			// not typing: Tab is the next version, all other keys are the map's
			if(  ev->ev_code == SIM_KEY_TAB  ) {
				next_version();
				redraw = true;
				return true;
			}
			return false;
		}
		if(  ev->ev_code == SIM_KEY_ESCAPE  ) {
			search[0] = 0;
			rename_input.set_visible( false );
			set_focus( NULL );
			relayout = true;
			return true;
		}
		gui_frame_t::infowin_event( ev );
		apply_focus();
		redraw = true;
		if(  focus == &input  ) {
			relayout = true;
			scroll.set_scroll_position( 0, 0 );
		}
		return true;
	}
	if(  (IS_WHEELUP( ev )  ||  IS_WHEELDOWN( ev ))  &&  !order.getroffen( ev->mx, ev->my - D_TITLEBAR_HEIGHT )  ) {
		// the wheel moves the list wherever the mouse is in the window
		event_t ev2 = *ev;
		translate_event( &ev2, -scroll.get_pos().x, -D_TITLEBAR_HEIGHT - scroll.get_pos().y );
		scroll.infowin_event( &ev2 );
		redraw = true;
		return true;
	}
	if(  ev->ev_class == EVENT_STRING  &&  get_focus() == &input  ) {
		relayout = true;
	}
	const bool swallowed = gui_frame_t::infowin_event( ev );
	if(  ev->ev_class == INFOWIN  &&  ev->ev_code == WIN_OPEN  ) {
		new_focus = FOCUS_NONE;
	}
	apply_focus();
	return swallowed;
}


void build_window_t::draw(scr_coord pos, scr_size size)
{
	build_counts_t::advance();

	// a new order only when it does not move the cards under the mouse
	const scr_coord mouse( get_mouse_x(), get_mouse_y() );
	const bool inside = mouse.x >= pos.x  &&  mouse.y >= pos.y  &&  mouse.x < pos.x + size.w  &&  mouse.y < pos.y + size.h;
	build_catalog_t::get_cards();
	if(  seen_generation != build_catalog_t::get_generation()  ) {
		relayout = true;
	}
	if(  seen_counts != build_counts_t::get_generation()  ) {
		seen_counts = build_counts_t::get_generation();
		redraw = true;
	}
	if(  !inside  &&  ((sorting == 0  &&  koord_distance( seen_center, world()->get_viewport()->get_world_position() ) > 10)  ||  seen_complete != build_counts_t::is_complete())  ) {
		relayout = true;
	}
	if(  relayout  ) {
		update_lists();
	}
	const tool_t *tool = world()->get_tool( world()->get_active_player_nr() );
	if(  tool != seen_tool  ) {
		seen_tool = tool;
		rename_input.set_visible( false );
		detail.layout();
		redraw = true;
	}
	if(  mouse != last_mouse  ||  scroll.get_scroll_y() != last_scroll  ) {
		last_mouse = mouse;
		last_scroll = scroll.get_scroll_y();
		redraw = true;
	}

	if(  redraw  ) {
		set_dirty();
	}
	gui_frame_t::draw( pos, size );
	if(  !*search  &&  get_focus() != &input  ) {
		draw_text( scr_rect( pos.x + input.get_pos().x + D_H_SPACE, pos.y + D_TITLEBAR_HEIGHT + input.get_pos().y + (input.get_size().h - LINESPACE) / 2, input.get_size().w - 2 * D_H_SPACE, LINESPACE ), translator::translate( "Search all tools: smichov, tsk left, slope, 160" ), color_idx_to_rgb( MN_GREY1 ) );
	}
	if(  redraw  ) {
		mark_rect_dirty_wc( pos.x, pos.y, pos.x + size.w, pos.y + size.h );
		redraw = false;
	}
}


build_window_t *build_window_t::get_window() { return dynamic_cast<build_window_t *>( win_get_magic( magic_build_window ) ); }


void build_window_t::open(uint8 new_tab)
{
	if(  new_tab < build_catalog_t::MAX_TABS  &&  new_tab != tab  ) {
		tab = new_tab;
		section = 0xFF;
		place = "";
	}
	if(  build_window_t *w = get_window()  ) {
		w->search[0] = 0;
		w->relayout = true;
		w->scroll.set_scroll_position( 0, 0 );
		top_win( w );
	}
	else {
		build_window_t *n = new build_window_t();
		if(  win_has_stored_pos( magic_build_window )  ) {
			create_win( -1, -1, n, w_info, magic_build_window );
		}
		else {
			create_win( 0, env_t::iconsize.h, n, w_info, magic_build_window );
		}
	}
	for(  uint8 s = 0;  s < build_catalog_t::MAX_SLOTS;  s++  ) {
		if(  *build_catalog_t::get_slot( s )  &&  !win_get_magic( magic_build_quickbar )  ) {
			build_quickbar_t::open();
			top_win( get_window() );
			break;
		}
	}
}


void build_window_t::close()
{
	destroy_win( magic_build_window );
	destroy_win( magic_build_quickbar );
}


uint8 build_window_t::get_tab_of_toolbar(const char *title)
{
	static const struct { const char *title; uint8 tab; } tabs_of[] = {
		{ "RAILTOOLS", build_catalog_t::TAB_RAIL }, { "ROADTOOLS", build_catalog_t::TAB_ROAD }, { "TRAMTOOLS", build_catalog_t::TAB_TRAM },
		{ "SHIPTOOLS", build_catalog_t::TAB_WATER }, { "AIRTOOLS", build_catalog_t::TAB_AIR }, { "SPECIALTOOLS", build_catalog_t::TAB_BUILDINGS },
		{ "SLOPETOOLS", build_catalog_t::TAB_LAND }, { "MONORAILTOOLS", build_catalog_t::TAB_MORE }, { "MAGLEVTOOLS", build_catalog_t::TAB_MORE },
		{ "NGTOOLS", build_catalog_t::TAB_MORE }
	};
	for(  uint i = 0;  i < lengthof(tabs_of)  &&  env_t::build_window  &&  title;  i++  ) {
		if(  !strcmp( tabs_of[i].title, title )  ) {
			return tabs_of[i].tab;
		}
	}
	return build_catalog_t::TAB_HERE;
}


bool build_window_t::get_in_hand(uint32 &card, uint32 &version)
{
	const tool_t *tool = world()->get_tool( world()->get_active_player_nr() );
	// a borrowed bridge is chosen on the card of its track
	const vector_tpl<build_card_t *> &cards = build_catalog_t::get_cards();
	uint32 c, v;
	if(  *selected  &&  build_catalog_t::find_object( selected, c, v )  ) {
		for(  uint32 k = 0;  k < cards[c]->versions.get_count();  k++  ) {
			if(  cards[c]->versions[k].tool == tool  &&  (cards[c]->versions[k].borrowed  ||  k == v)  ) {
				card = c;
				version = k;
				return true;
			}
		}
	}
	return build_catalog_t::find( tool, NULL, card, version );
}


void build_window_t::take(uint32 card, uint32 version, bool show)
{
	const vector_tpl<build_card_t *> &cards = build_catalog_t::get_cards();
	if(  card >= cards.get_count()  ||  version >= cards[card]->versions.get_count()  ) {
		return;
	}
	const build_version_t v = cards[card]->versions[version];
	if(  v.borrowed  ) {
		// remembered by a way of the same card
		for(  uint32 k = 0;  k < cards[card]->versions.get_count();  k++  ) {
			if(  !cards[card]->versions[k].borrowed  ) {
				selected = cards[card]->versions[k].name;
				break;
			}
		}
	}
	else {
		selected = v.name;
	}
	const uint8 new_tab = cards[card]->tab, new_section = cards[card]->section;
	world()->set_tool( v.tool, world()->get_active_player() );
	build_window_t *w = get_window();
	if(  w  ) {
		w->redraw = true;
		if(  show  &&  (tab != build_catalog_t::TAB_HERE  ||  *w->search)  ) {
			if(  tab != new_tab  ||  section != new_section  ||  *w->search  ) {
				tab = new_tab;
				section = new_section;
				place = "";
				w->search[0] = 0;
				w->update_lists();
			}
		}
		if(  show  ) {
			// into view
			const vector_tpl<build_item_t> &items = w->list.get_items();
			FOR(vector_tpl<build_item_t>, const &i, items) {
				if(  (i.type == build_item_t::CARD  ||  i.type == build_item_t::CELL)  &&  i.card == card  ) {
					const sint32 y = w->scroll.get_scroll_y();
					if(  i.r.y < y  ||  i.r.y + i.r.h > y + w->scroll.get_size().h  ) {
						w->scroll.set_scroll_position( 0, max( 0, i.r.y - w->scroll.get_size().h / 3 ) );
					}
					break;
				}
			}
		}
	}
}


bool build_window_t::pick(koord3d pos)
{
	const grund_t *gr = world()->lookup( pos );
	if(  !gr  ) {
		return false;
	}
	vector_tpl<const obj_desc_timelined_t *> objects;
	build_catalog_t::get_objects_at( gr, objects );
	if(  objects.empty()  ) {
		return false;
	}
	uint32 card, version, next = 0;
	if(  get_in_hand( card, version )  ) {
		const obj_desc_timelined_t *in_hand = build_catalog_t::get_cards()[card]->versions[version].desc;
		for(  uint32 i = 0;  i < objects.get_count();  i++  ) {
			if(  objects[i] == in_hand  ) {
				next = (i + 1) % objects.get_count();
			}
		}
	}
	if(  build_catalog_t::find( NULL, objects[next], card, version )  ) {
		take( card, version, true );
		return true;
	}
	return false;
}


bool build_window_t::next_version()
{
	uint32 card, version;
	if(  !get_in_hand( card, version )  ) {
		return false;
	}
	const build_card_t &c = *build_catalog_t::get_cards()[card];
	const build_version_t &v = c.versions[version];
	const uint32 n = c.versions.get_count();
	if(  n < 2  ) {
		return false;
	}
	side_by_mouse = false;
	// another side of the same design first, else simply the next one
	if(  v.get_switch( "Side" )  ) {
		for(  uint32 k = 1;  k < n;  k++  ) {
			const build_version_t &o = c.versions[(version + k) % n];
			if(  o.switch_count == v.switch_count  &&  o.count_equal( v ) + 1 == v.switch_count  &&  o.get_switch( "Side" )  &&  o.get_switch( "Side" ) != v.get_switch( "Side" )  ) {
				take( card, (version + k) % n, false );
				return true;
			}
		}
	}
	take( card, (version + 1) % n, false );
	return true;
}


bool build_window_t::set_switch(const char *name, const char *value)
{
	uint32 card, version;
	if(  !get_in_hand( card, version )  ) {
		return false;
	}
	const build_card_t &c = *build_catalog_t::get_cards()[card];
	sint32 best = -1;
	uint8 equal = 0;
	for(  uint32 k = 0;  k < c.versions.get_count();  k++  ) {
		const char *o = c.versions[k].get_switch( name );
		if(  o  &&  !strcmp( o, value )  ) {
			const uint8 e = c.versions[k].count_equal( c.versions[version] );
			if(  best < 0  ||  e > equal  ) {
				best = k;
				equal = e;
			}
		}
	}
	if(  best >= 0  &&  (uint32)best != version  ) {
		take( card, best, false );
	}
	return best >= 0;
}


void build_window_t::follow_mouse(scr_coord mouse, koord3d pos)
{
	uint32 card, version;
	if(  !side_by_mouse  ||  !get_in_hand( card, version )  ) {
		return;
	}
	const build_version_t &v = build_catalog_t::get_cards()[card]->versions[version];
	const char *side = v.get_switch( "Side" );
	const grund_t *gr = world()->lookup( pos );
	if(  !side  ||  !strcmp( side, "Both sides" )  ||  !gr  ||  !gr->hat_wege()  ) {
		return;
	}
	ribi_t::ribi ribi = gr->get_weg_nr( 0 )->get_ribi_unmasked();
	if(  !ribi_t::is_straight( ribi )  ) {
		return;
	}
	// left is the far kerb as the player sees it: above the middle of the road
	const scr_coord_val raster = get_tile_raster_width();
	const scr_coord tile = world()->get_viewport()->get_screen_coord( pos );
	const int x = mouse.x - tile.x - raster / 2, y = mouse.y - tile.y - raster * 3 / 4;
	const int t = (ribi & ribi_t::northsouth) ? 2 * y + x : 2 * y - x;
	if(  abs( t ) < raster / 16  ) {
		return;   // in the middle: stay
	}
	const char *wanted = t < 0 ? "Left side" : "Right side";
	if(  strcmp( side, wanted )  ) {
		set_switch( "Side", wanted );
	}
}


void build_window_t::show(uint8 new_section, const char *search_text)
{
	section = new_section;
	place = "";
	tstrncpy( search, search_text ? search_text : "", sizeof(search) );
	update_lists();
}


// --- quick bar ------------------------------------------------------------------------------------

#define SLOT_WIDTH (PIXELS(84) + 2)
#define SLOT_PICTURE PIXELS(56)

build_quickbar_t::build_quickbar_t() : gui_frame_t( translator::translate( "Quick bar" ) )
{
	set_table_layout( 0, 0 );
	const scr_size s( build_catalog_t::MAX_SLOTS * (SLOT_WIDTH + 2) + 2, D_TITLEBAR_HEIGHT + SLOT_PICTURE + 2 + LINESPACE + 4 );
	set_min_windowsize( s );
	set_windowsize( s );
}


void build_quickbar_t::open()
{
	if(  gui_frame_t *w = win_get_magic( magic_build_quickbar )  ) {
		top_win( w );
		return;
	}
	build_quickbar_t *n = new build_quickbar_t();
	if(  win_has_stored_pos( magic_build_quickbar )  ) {
		create_win( -1, -1, n, w_info, magic_build_quickbar );
	}
	else {
		const scr_size s = n->get_windowsize();
		// in the middle of what the Build window leaves free
		const gui_frame_t *b = win_get_magic( magic_build_window );
		const scr_coord_val left = b  &&  win_get_pos( b ).x == 0 ? b->get_windowsize().w : 0;
		create_win( left + max( 0, display_get_width() - left - s.w ) / 2, display_get_height() - s.h - win_get_statusbar_height() - LINESPACE * 2, n, w_info, magic_build_quickbar );
	}
}


uint8 build_quickbar_t::get_slot_at(scr_coord p) const
{
	const int s = (p.x - 2) / (SLOT_WIDTH + 2);
	return p.x >= 2  &&  p.y >= D_TITLEBAR_HEIGHT  &&  s < build_catalog_t::MAX_SLOTS ? s : 0xFF;
}


bool build_quickbar_t::infowin_event(const event_t *ev)
{
	if(  IS_LEFTRELEASE( ev )  ||  IS_RIGHTRELEASE( ev )  ) {
		const uint8 s = get_slot_at( scr_coord( ev->mx, ev->my ) );
		if(  s < build_catalog_t::MAX_SLOTS  &&  s == get_slot_at( scr_coord( ev->cx, ev->cy ) )  ) {
			if(  IS_LEFTRELEASE( ev )  ) {
				use( s );
			}
			else {
				build_catalog_t::set_slot( s, "" );
			}
			set_dirty();
			return true;
		}
	}
	if(  ev->ev_class == EVENT_KEYBOARD  ) {
		return false;
	}
	return gui_frame_t::infowin_event( ev );
}


void build_quickbar_t::use(uint8 slot)
{
	uint32 card, version;
	const char *name = build_catalog_t::get_slot( slot );
	if(  *name  &&  build_catalog_t::find_object( name, card, version )  ) {
		build_window_t::take( card, version, true );
	}
}


void build_quickbar_t::draw(scr_coord pos, scr_size size)
{
	gui_frame_t::draw( pos, size );
	uint32 hand_card, hand_version;
	const bool in_hand = build_window_t::get_in_hand( hand_card, hand_version );
	for(  uint8 s = 0;  s < build_catalog_t::MAX_SLOTS;  s++  ) {
		const scr_rect r( pos.x + 2 + s * (SLOT_WIDTH + 2), pos.y + D_TITLEBAR_HEIGHT + 2, SLOT_WIDTH, SLOT_PICTURE + 2 + LINESPACE );
		uint32 card, version;
		const char *name = build_catalog_t::get_slot( s );
		const bool used = *name  &&  build_catalog_t::find_object( name, card, version );
		const bool on = used  &&  in_hand  &&  card == hand_card  &&  version == hand_version;
		draw_box( r, on ? color_idx_to_rgb( COL_YELLOW ) : color_idx_to_rgb( COL_WHITE ), on ? color_idx_to_rgb( COL_BLACK ) : SYSCOL_SHADOW );
		if(  used  ) {
			const build_card_t &c = *build_catalog_t::get_cards()[card];
			build_picture_t::draw( c.versions[version], scr_rect( r.x + 1, r.y + 1, r.w - 2, SLOT_PICTURE ), build_picture_t::CARD );
			draw_text( scr_rect( r.x + 3, r.y + SLOT_PICTURE + 1, r.w - 4, LINESPACE ), build_catalog_t::get_card_name( c ), color_idx_to_rgb( COL_BLACK ) );
			const scr_coord mouse( get_mouse_x(), get_mouse_y() );
			if(  mouse.x >= r.x  &&  mouse.y >= r.y  &&  mouse.x < r.x + r.w  &&  mouse.y < r.y + r.h  &&  win_get_top() == this  ) {
				static char tip[512];
				snprintf( tip, sizeof(tip), "%s\n%s", build_catalog_t::get_text( c.versions[version].desc->get_name() ), translator::translate( "Right click: empty this slot" ) );
				win_set_tooltip( mouse.x + TOOLTIP_MOUSE_OFFSET_X, r.y + r.h + TOOLTIP_MOUSE_OFFSET_Y, tip, this + s, this );
			}
		}
		char key[8];
		sprintf( key, "F%u", s + 2 );
		const scr_coord_val w = proportional_string_width( key ) + 4;
		display_fillbox_wh_clip_rgb( r.x + 1, r.y + 1, w, LINESPACE, SYSCOL_TEXT_HIGHLIGHT, false );
		display_proportional_clip_rgb( r.x + 3, r.y + 1, key, ALIGN_LEFT, get_chosen_text(), false );
	}
	mark_rect_dirty_wc( pos.x, pos.y, pos.x + size.w, pos.y + size.h );
}
