/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include "build_catalog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

#include "tool_selector.h"

#include "../simdebug.h"
#include "../simmenu.h"
#include "../simtool.h"
#include "../simworld.h"
#include "../simplan.h"
#include "../unicode.h"
#include "../bauer/brueckenbauer.h"
#include "../bauer/hausbauer.h"
#include "../bauer/tunnelbauer.h"
#include "../bauer/wegbauer.h"
#include "../boden/grund.h"
#include "../boden/wege/weg.h"
#include "../dataobj/environment.h"
#include "../dataobj/translator.h"
#include "../descriptor/bridge_desc.h"
#include "../descriptor/building_desc.h"
#include "../descriptor/roadsign_desc.h"
#include "../descriptor/tunnel_desc.h"
#include "../descriptor/way_desc.h"
#include "../descriptor/way_obj_desc.h"
#include "../display/viewport.h"
#include "../obj/bruecke.h"
#include "../obj/gebaeude.h"
#include "../obj/roadsign.h"
#include "../obj/tunnel.h"
#include "../obj/wayobj.h"
#include "../sys/simsys.h"
#include "../tpl/ptrhashtable_tpl.h"
#include "../tpl/stringhashtable_tpl.h"
#include "../utils/searchfolder.h"
#include "../utils/simstring.h"


/// a line of a card file
struct card_entry_t
{
	const char *card;
	const char *place;
	const char *section;
	uint8 switch_count;
	build_switch_t switches[build_version_t::MAX_SWITCHES];
};

bool build_catalog_t::dirty = true;

static uint32 generation = 0;
static vector_tpl<build_card_t *> cards;
static ptrhashtable_tpl<const obj_desc_timelined_t *, uint32> card_of_desc;   // card << 8 | version
static ptrhashtable_tpl<const tool_t *, uint32> card_of_tool;
static stringhashtable_tpl<uint32> card_of_name;

static stringhashtable_tpl<char *> texts;          // every string the catalogue keeps, once
static stringhashtable_tpl<card_entry_t *> entries;
static bool entries_read = false;

static stringhashtable_tpl<const char *> renamed;  // tab/section/card -> the player's name
static const char *slots[build_catalog_t::MAX_SLOTS];
static bool user_file_read = false;


static const char *intern(const char *s)
{
	if(  char **known = texts.access( s )  ) {
		return *known;
	}
	char *copy = strdup( s );
	texts.put( copy, copy );
	return copy;
}


/// object names of older paks are in the Czech Windows code page or in Latin 2; texts and files are UTF-8
static const char *to_utf8(const char *s)
{
	bool plain = true;
	for(  const uint8 *p = (const uint8 *)s;  *p;  p++  ) {
		plain &= *p < 0x80;
	}
	if(  plain  ) {
		return s;
	}
	// valid UTF-8 already?
	const uint8 *p = (const uint8 *)s;
	bool valid = true;
	while(  *p  &&  valid  ) {
		const int more = *p < 0x80 ? 0 : (*p & 0xE0) == 0xC0 ? 1 : (*p & 0xF0) == 0xE0 ? 2 : (*p & 0xF8) == 0xF0 ? 3 : -1;
		p++;
		valid = more >= 0;
		for(  int i = 0;  i < more  &&  valid;  i++, p++  ) {
			valid = (*p & 0xC0) == 0x80;
		}
	}
	if(  valid  ) {
		return s;
	}
	char buf[1024];
	size_t n = 0;
	for(  p = (const uint8 *)s;  *p  &&  n < sizeof(buf) - 5;  p++  ) {
		utf16 c = *p;
		switch(  *p  ) {
			case 0x8A: c = 0x160; break;
			case 0x8D: c = 0x164; break;
			case 0x8E: c = 0x17D; break;
			case 0x9A: c = 0x161; break;
			case 0x9D: c = 0x165; break;
			case 0x9E: c = 0x17E; break;
			default:
				if(  *p >= 0xA0  ) {
					c = latin2_to_unicode( *p );
				}
				break;
		}
		n += utf16_to_utf8( c, (utf8 *)buf + n );
	}
	buf[n] = 0;
	return intern( buf );
}


const char *build_version_t::get_switch(const char *switch_name) const
{
	for(  uint8 i = 0;  i < switch_count;  i++  ) {
		if(  !strcmp( switches[i].name, switch_name )  ) {
			return switches[i].value;
		}
	}
	return NULL;
}


void build_version_t::set_switch(const char *switch_name, const char *value)
{
	for(  uint8 i = 0;  i < switch_count;  i++  ) {
		if(  !strcmp( switches[i].name, switch_name )  ) {
			switches[i].value = intern( value );
			return;
		}
	}
	if(  switch_count < MAX_SWITCHES  ) {
		switches[switch_count].name = intern( switch_name );
		switches[switch_count].value = intern( value );
		switch_count++;
	}
}


uint8 build_version_t::count_equal(const build_version_t &other) const
{
	uint8 n = 0;
	for(  uint8 i = 0;  i < switch_count;  i++  ) {
		const char *v = other.get_switch( switches[i].name );
		n += v  &&  !strcmp( v, switches[i].value );
	}
	return n;
}


uint32 build_version_t::get_built() const { return borrowed ? 0 : build_counts_t::get_built( desc ); }
uint32 build_version_t::get_near() const { return borrowed ? 0 : build_counts_t::get_near( desc ); }


uint32 build_card_t::get_built() const
{
	uint32 n = 0;
	for(  uint32 i = 0;  i < versions.get_count();  i++  ) {
		n += versions[i].get_built();
	}
	return n;
}


uint32 build_card_t::get_near() const
{
	uint32 n = 0;
	for(  uint32 i = 0;  i < versions.get_count();  i++  ) {
		n += versions[i].get_near();
	}
	return n;
}


uint32 build_card_t::get_own_count() const
{
	uint32 n = 0;
	for(  uint32 i = 0;  i < versions.get_count();  i++  ) {
		n += !versions[i].borrowed;
	}
	return n;
}


uint32 build_card_t::get_best_version() const
{
	uint32 best = 0;
	bool any = false;
	for(  uint32 i = 0;  i < versions.get_count();  i++  ) {
		const uint32 n = versions[i].get_near(), b = versions[best].get_near();
		if(  n > b  ||  (n == b  &&  versions[i].get_built() > versions[best].get_built())  ) {
			best = i;
		}
		any |= versions[i].get_built() > 0  ||  n > 0;
	}
	if(  !any  ) {
		// nothing built yet: a roof tells the platforms apart better than the bare platform
		for(  uint32 i = 0;  i < versions.get_count();  i++  ) {
			const char *roof = versions[i].get_switch( "Roof" );
			if(  roof  &&  strcmp( roof, "No roof" )  &&  strcmp( roof, "None" )  ) {
				return i;
			}
		}
	}
	return best;
}


// --- names --------------------------------------------------------------------------------------

static const char *const tab_names[build_catalog_t::MAX_TABS] = { "Here", "Rail", "Road", "Tram", "Water", "Air", "Buildings", "Land", "More" };

static const char *const section_names[build_catalog_t::MAX_SECTIONS] = {
	"Track", "Roads", "Ways", "Platforms", "Stops", "Bus stations", "Signals", "Signs and lights",
	"Overhead wires", "Street lights", "Goods and post", "Station buildings", "Depots",
	"For passengers", "For post", "Halls and glass", "For goods",
	"Slopes and water", "Markers and stops", "Map editor",
	"Monorail", "Maglev", "Narrow gauge", "Power lines",
	"Remove"
};

static const char *const function_names[build_catalog_t::MAX_FUNCTIONS] = {
	"Main signal", "Presignal", "Long block", "Automatic block", "Block post", "Platform exit (P)", "Station boundary (LT)",
	"Choose platform", "End of choose", "Priority", "One way", "Minimum speed", "Gate", "Display, track sign"
};

static const char *const function_texts[build_catalog_t::MAX_FUNCTIONS] = {
	"Lets a train into the next block when that block is free.",
	"Clear only when the next two blocks are free.",
	"Clear only when the way is free as far as the next signal, even past the next stops.",
	"A main signal whose lamps follow the trains in its block.",
	"Lets trains follow each other on a single-track line.",
	"Holds a train at the platform until the single track and a track at the next station are free.",
	"Where a single track enters a station. The train gets its track here.",
	"Sends the train to any free platform at its next stop.",
	"The search for a free platform stops here.",
	"Lets a train go up to the next signal, and shows a third light when that one is at stop.",
	"Trains pass in one direction only.",
	"Only trains at least this fast may pass.",
	"Closed to other players.",
	"Shows departures or the track number at a platform."
};

const char *build_catalog_t::get_tab_name(uint8 tab) { return tab < MAX_TABS ? tab_names[tab] : ""; }
const char *build_catalog_t::get_section_name(uint8 section) { return section < MAX_SECTIONS ? section_names[section] : ""; }
const char *build_catalog_t::get_function_name(uint8 function) { return function < MAX_FUNCTIONS ? function_names[function] : ""; }
const char *build_catalog_t::get_function_text(uint8 function) { return function < MAX_FUNCTIONS ? function_texts[function] : ""; }

/// "Build tab Water": the plain words are taken by old texts of the game ("Water" is "Canal")
static const char *get_own_text(const char *group, const char *name)
{
	const std::string key = std::string( group ) + name;
	const char *text = translator::translate( key.c_str() );
	return text == key.c_str() ? name : text;
}

const char *build_catalog_t::get_tab_text(uint8 tab) { return get_own_text( "Build tab ", get_tab_name( tab ) ); }
const char *build_catalog_t::get_section_text(uint8 section) { return get_own_text( "Build section ", get_section_name( section ) ); }

uint32 build_catalog_t::get_generation() { return generation; }


const char *build_catalog_t::get_text(const char *key)
{
	const char *text = translator::translate( key );
	if(  text == key  ||  !strcmp( text, key )  ) {
		// no text: at least without the underscores of an object name
		text = to_utf8( key );
		if(  strchr( text, '_' )  ) {
			std::string s = text;
			for(  size_t i = 0;  i < s.size();  i++  ) {
				if(  s[i] == '_'  ) {
					s[i] = ' ';
				}
			}
			return intern( s.c_str() );
		}
		return text;
	}
	if(  const char *nl = strchr( text, '\n' )  ) {
		return intern( std::string( text, nl - text ).c_str() );
	}
	return text;
}


static const char *get_rename_key(const build_card_t &card)
{
	return intern( (std::string( tab_names[card.tab] ) + "/" + section_names[card.section] + "/" + card.key).c_str() );
}


/// the ten slope tools have one tooltip for all
static const char *get_slope_name(const char *param)
{
	static const struct { int slope; const char *name; } names[] = {
		{ 36, "South slope" }, { 4, "North slope" }, { 12, "West slope" }, { 28, "East slope" },
		{ 72, "Steep south slope" }, { 8, "Steep north slope" }, { 24, "Steep west slope" }, { 56, "Steep east slope" },
		{ 82, "Raise a whole tile" }, { 83, "Lower a whole tile" }
	};
	const int slope = param ? atoi( param ) : 0;
	for(  uint i = 0;  i < lengthof(names);  i++  ) {
		if(  names[i].slope == slope  ) {
			return names[i].name;
		}
	}
	return NULL;
}


const char *build_catalog_t::get_card_name(const build_card_t &card)
{
	if(  const char **own = renamed.access( get_rename_key( card ) )  ) {
		return *own;
	}
	if(  !card.versions.empty()  &&  card.versions[0].kind == build_version_t::TOOL  ) {
		const tool_t *t = card.versions[0].tool;
		if(  t->get_id() == (TOOL_SETSLOPE | GENERAL_TOOL)  ) {
			if(  const char *slope = get_slope_name( t->get_default_param() )  ) {
				return get_text( slope );
			}
		}
		// the tooltip up to the price
		std::string s = t->get_tooltip( world()->get_active_player() );
		for(  size_t i = 0;  i + 2 < s.size();  i++  ) {
			if(  s[i] == '\n'  ||  (s[i] == ','  &&  s[i+1] == ' '  &&  (s[i+2] == '-'  ||  (s[i+2] >= '0'  &&  s[i+2] <= '9')))  ) {
				s.resize( i );
				break;
			}
		}
		return intern( s.c_str() );
	}
	return get_text( card.key );
}


// --- the player's file: slots of the quick bar and renamed cards ----------------------------------

#define USER_FILE "build-window.tab"

/// splits a line at its tabs (in place), without the line end; returns the number of fields
static uint32 split_line(char *line, char **field, uint32 max)
{
	line[strcspn( line, "\r\n" )] = 0;
	uint32 n = 0;
	char *p = line;
	while(  p  &&  n < max  ) {
		field[n++] = p;
		p = strchr( p, '\t' );
		if(  p  ) {
			*p++ = 0;
		}
	}
	return n;
}


static void read_user_file()
{
	if(  user_file_read  ) {
		return;
	}
	user_file_read = true;
	for(  uint i = 0;  i < lengthof(slots);  i++  ) {
		slots[i] = "";
	}
	FILE *f = dr_fopen( (std::string( env_t::user_dir ) + USER_FILE).c_str(), "rb" );
	if(  !f  ) {
		return;
	}
	char line[4096];
	char *field[3];
	while(  fgets( line, sizeof(line), f )  ) {
		const uint32 n = split_line( line, field, lengthof(field) );
		if(  n == 3  &&  !strcmp( field[0], "slot" )  ) {
			const int slot = atoi( field[1] ) - 1;
			if(  slot >= 0  &&  slot < build_catalog_t::MAX_SLOTS  ) {
				slots[slot] = intern( field[2] );
			}
		}
		else if(  n == 3  &&  !strcmp( field[0], "name" )  &&  *field[2]  ) {
			renamed.set( intern( field[1] ), intern( field[2] ) );
		}
	}
	fclose( f );
}


static void write_user_file()
{
	FILE *f = dr_fopen( (std::string( env_t::user_dir ) + USER_FILE).c_str(), "wb" );
	if(  !f  ) {
		dbg->warning( "build_catalog_t", "cannot write %s%s", env_t::user_dir, USER_FILE );
		return;
	}
	fprintf( f, "# Build window: slots of the quick bar and renamed cards, written by the game\n" );
	for(  uint i = 0;  i < lengthof(slots);  i++  ) {
		if(  *slots[i]  ) {
			fprintf( f, "slot\t%u\t%s\n", i + 1, slots[i] );
		}
	}
	FOR(stringhashtable_tpl<const char *>, const &i, renamed) {
		fprintf( f, "name\t%s\t%s\n", i.key, i.value );
	}
	fclose( f );
}


const char *build_catalog_t::get_slot(uint8 slot)
{
	read_user_file();
	return slot < MAX_SLOTS ? slots[slot] : "";
}


void build_catalog_t::set_slot(uint8 slot, const char *utf8_name)
{
	read_user_file();
	if(  slot < MAX_SLOTS  ) {
		slots[slot] = intern( utf8_name );
		write_user_file();
	}
}


void build_catalog_t::rename_card(const build_card_t &card, const char *name)
{
	read_user_file();
	const char *key = get_rename_key( card );
	renamed.remove( key );
	if(  name  &&  *name  &&  strcmp( name, get_card_name( card ) )  ) {
		renamed.set( key, intern( name ) );
	}
	write_user_file();
}


// --- card files -----------------------------------------------------------------------------------

bool build_catalog_t::read_cards(const char *path)
{
	FILE *f = dr_fopen( path, "rb" );
	if(  !f  ) {
		return false;
	}
	entries_read = true;
	dirty = true;
	char line[4096];
	char *field[16];
	uint32 lines = 0;
	while(  fgets( line, sizeof(line), f )  ) {
		char *start = line;
		if(  !strncmp( start, "\xEF\xBB\xBF", 3 )  ) {
			start += 3;
		}
		const uint32 n = split_line( start, field, lengthof(field) );
		if(  n < 2  ||  *field[0] == '#'  ||  !*field[0]  ) {
			continue;
		}
		card_entry_t *e = new card_entry_t();
		e->card = intern( field[1] );
		e->place = intern( n > 2 ? field[2] : "" );
		e->section = "";
		e->switch_count = 0;
		for(  uint32 i = 3;  i < n;  i++  ) {
			char *value = strchr( field[i], '=' );
			if(  !value  ) {
				continue;
			}
			*value++ = 0;
			if(  !strcmp( field[i], "section" )  ) {
				e->section = intern( value );
			}
			else if(  *field[i] >= 'A'  &&  *field[i] <= 'Z'  &&  *value  &&  e->switch_count < build_version_t::MAX_SWITCHES  ) {
				// switches start with a capital; other small fields are for later versions of the file
				e->switches[e->switch_count].name = intern( field[i] );
				e->switches[e->switch_count].value = intern( value );
				e->switch_count++;
			}
		}
		const char *name = intern( field[0] );
		if(  card_entry_t *old = entries.remove( name )  ) {
			delete old;
		}
		entries.put( name, e );
		lines++;
	}
	fclose( f );
	DBG_MESSAGE( "build_catalog_t::read_cards()", "%s: %u objects", path, lines );
	return true;
}


void build_catalog_t::clear_entries()
{
	FOR(stringhashtable_tpl<card_entry_t *>, const &i, entries) {
		delete i.value;
	}
	entries.clear();
	entries_read = true;
	dirty = true;
}


/// the pakset's files, and the ones of its add-ons folder after them
static void read_pakset_cards()
{
	if(  entries_read  ) {
		return;
	}
	entries_read = true;
	const std::string folders[2] = {
		std::string( env_t::program_dir ) + env_t::objfilename + "build/",
		std::string( env_t::user_dir ) + "addons/" + env_t::objfilename + "build/"
	};
	for(  int i = 0;  i < 2;  i++  ) {
		searchfolder_t folder;
		folder.search( folders[i], "tsv" );
		FOR(searchfolder_t, const &file, folder) {
			build_catalog_t::read_cards( file );
		}
	}
}


// --- sorting --------------------------------------------------------------------------------------

/// tab of a way type; objects of the rarer ones share the tab More, with a section each
static uint8 get_tab(waytype_t wt, uint8 &section)
{
	switch(  wt  ) {
		case track_wt:       return build_catalog_t::TAB_RAIL;
		case road_wt:        return build_catalog_t::TAB_ROAD;
		case tram_wt:        return build_catalog_t::TAB_TRAM;
		case water_wt:       return build_catalog_t::TAB_WATER;
		case air_wt:         return build_catalog_t::TAB_AIR;
		case monorail_wt:    section = build_catalog_t::SEC_MONORAIL;    return build_catalog_t::TAB_MORE;
		case maglev_wt:      section = build_catalog_t::SEC_MAGLEV;      return build_catalog_t::TAB_MORE;
		case narrowgauge_wt: section = build_catalog_t::SEC_NARROWGAUGE; return build_catalog_t::TAB_MORE;
		case powerline_wt:   section = build_catalog_t::SEC_POWER;       return build_catalog_t::TAB_MORE;
		default:             return build_catalog_t::TAB_BUILDINGS;
	}
}


static void sort_object(const build_version_t &v, uint8 &tab, uint8 &section, uint8 &function)
{
	const waytype_t wt = v.tool->get_waytype();
	switch(  v.kind  ) {
		case build_version_t::WAY: {
			const way_desc_t *w = static_cast<const way_desc_t *>( v.desc );
			const bool tram = w->get_wtyp() == track_wt  &&  w->get_styp() == type_tram;
			section = build_catalog_t::SEC_WAYS;
			tab = get_tab( tram ? tram_wt : w->get_wtyp(), section );
			if(  tab == build_catalog_t::TAB_RAIL  &&  w->get_styp() == type_all  ) {
				tab = build_catalog_t::TAB_ROAD;   // fences and pavements are drawn as special tracks
			}
			if(  tab == build_catalog_t::TAB_RAIL  ||  tab == build_catalog_t::TAB_TRAM  ) {
				section = build_catalog_t::SEC_TRACK;
			}
			else if(  tab == build_catalog_t::TAB_ROAD  ) {
				section = build_catalog_t::SEC_ROADS;
			}
			return;
		}
		case build_version_t::BRIDGE:
		case build_version_t::TUNNEL: {
			const waytype_t w = v.kind == build_version_t::BRIDGE ? static_cast<const bridge_desc_t *>( v.desc )->get_waytype() : static_cast<const tunnel_desc_t *>( v.desc )->get_waytype();
			section = build_catalog_t::SEC_WAYS;
			tab = get_tab( w, section );
			if(  tab == build_catalog_t::TAB_RAIL  ||  tab == build_catalog_t::TAB_TRAM  ) {
				section = build_catalog_t::SEC_TRACK;
			}
			else if(  tab == build_catalog_t::TAB_ROAD  ) {
				section = build_catalog_t::SEC_ROADS;
			}
			return;
		}
		case build_version_t::WAYOBJ: {
			const way_obj_desc_t *w = static_cast<const way_obj_desc_t *>( v.desc );
			section = w->is_overhead_line() ? build_catalog_t::SEC_WIRES : build_catalog_t::SEC_LIGHTS;
			tab = get_tab( w->get_wtyp(), section );
			return;
		}
		case build_version_t::SIGN: {
			const roadsign_desc_t *s = static_cast<const roadsign_desc_t *>( v.desc );
			section = s->get_wtyp() == track_wt  ||  s->get_wtyp() == tram_wt ? build_catalog_t::SEC_SIGNALS : build_catalog_t::SEC_SIGNS;
			tab = get_tab( s->get_wtyp(), section );
			function = s->is_platform_object() ? build_catalog_t::SIG_DISPLAY :
				s->is_private_way() ? build_catalog_t::SIG_GATE :
				s->is_station_boundary() ? build_catalog_t::SIG_BOUNDARY :
				s->is_platform_signal() ? build_catalog_t::SIG_PLATFORM :
				s->is_block_post() ? build_catalog_t::SIG_BLOCKPOST :
				s->is_autoblock() ? build_catalog_t::SIG_AUTOBLOCK :
				s->is_end_choose_signal() ? build_catalog_t::SIG_ENDCHOOSE :
				s->is_choose_sign() ? build_catalog_t::SIG_CHOOSE :
				s->is_pre_signal() ? build_catalog_t::SIG_PRE :
				s->is_longblock_signal() ? build_catalog_t::SIG_LONGBLOCK :
				s->is_priority_signal() ? build_catalog_t::SIG_PRIORITY :
				s->is_single_way() ? build_catalog_t::SIG_ONEWAY :
				s->is_signal_type() ? build_catalog_t::SIG_MAIN : build_catalog_t::SIG_MINSPEED;
			return;
		}
		case build_version_t::DEPOT:
			section = build_catalog_t::SEC_DEPOTS;
			tab = get_tab( (waytype_t)static_cast<const building_desc_t *>( v.desc )->get_extra(), section );
			return;
		case build_version_t::BUILDING: {
			const building_desc_t *b = static_cast<const building_desc_t *>( v.desc );
			section = build_catalog_t::SEC_BUILDINGS;
			tab = get_tab( (waytype_t)b->get_extra(), section );
			if(  tab == build_catalog_t::TAB_BUILDINGS  ) {
				const uint8 e = b->get_enabled();
				section = e == 1 ? build_catalog_t::SEC_BLD_PASSENGERS : e == 2 ? build_catalog_t::SEC_BLD_POST : (e & 1) ? build_catalog_t::SEC_BLD_MIXED : build_catalog_t::SEC_BLD_GOODS;
			}
			return;
		}
		case build_version_t::STOP: {
			const building_desc_t *b = static_cast<const building_desc_t *>( v.desc );
			const waytype_t w = b->get_type() == building_desc_t::generic_stop ? (waytype_t)b->get_extra() : water_wt;
			// a stop that takes nothing is a sign or a parking lot beside the other stops
			section = b->get_layover_kind() ? build_catalog_t::SEC_BUS_STATIONS :
				(b->get_enabled() & 1)  ||  (b->get_enabled() & 7) == 0 ? (w == track_wt ? build_catalog_t::SEC_PLATFORMS : build_catalog_t::SEC_STOPS) :
				build_catalog_t::SEC_GOODS;
			tab = get_tab( w, section );
			return;
		}
		default:
			tab = get_tab( wt, section );
			return;
	}
}


/// the object a building tool builds; kind TOOL if it builds none
static void find_desc(build_version_t &v)
{
	const tool_t *t = v.tool;
	const char *param = t->get_default_param( world()->get_active_player() );
	if(  !param  ||  !(t->get_id() & GENERAL_TOOL)  ||  t->get_id() == tool_t::dummy_id  ) {
		return;
	}
	switch(  t->get_id() & ~GENERAL_TOOL  ) {
		case TOOL_BUILD_WAY:
			if(  const way_desc_t *d = way_builder_t::get_desc( param )  ) {
				v.kind = build_version_t::WAY;
				v.desc = d;
				v.speed = d->get_topspeed();
			}
			break;
		case TOOL_BUILD_BRIDGE:
			if(  const bridge_desc_t *d = bridge_builder_t::get_desc( param )  ) {
				v.kind = build_version_t::BRIDGE;
				v.desc = d;
				v.speed = d->get_topspeed();
			}
			break;
		case TOOL_BUILD_TUNNEL:
			if(  const tunnel_desc_t *d = tunnel_builder_t::get_desc( param )  ) {
				v.kind = build_version_t::TUNNEL;
				v.desc = d;
				v.speed = d->get_topspeed();
			}
			break;
		case TOOL_BUILD_WAYOBJ:
			if(  const way_obj_desc_t *d = wayobj_t::find_desc( param )  ) {
				v.kind = build_version_t::WAYOBJ;
				v.desc = d;
				v.speed = d->is_overhead_line() ? d->get_topspeed() : 0;
			}
			break;
		case TOOL_BUILD_ROADSIGN:
			if(  const roadsign_desc_t *d = roadsign_t::find_desc( param )  ) {
				v.kind = build_version_t::SIGN;
				v.desc = d;
			}
			break;
		case TOOL_BUILD_STATION:
		case TOOL_BUILD_DEPOT:
			if(  const building_desc_t *d = hausbauer_t::get_desc( param )  ) {
				v.kind = d->get_type() == building_desc_t::depot ? build_version_t::DEPOT : d->get_type() == building_desc_t::generic_extension ? build_version_t::BUILDING : build_version_t::STOP;
				v.desc = d;
			}
			break;
	}
	if(  v.desc  ) {
		v.name = to_utf8( v.desc->get_name() );
	}
}


/// tools that build no object go to the section of their toolbar
static void sort_tool(const char *toolbar, uint8 &tab, uint8 &section)
{
	static const struct { const char *toolbar; uint8 tab, section; } places[] = {
		{ "SLOPETOOLS",    build_catalog_t::TAB_LAND,  build_catalog_t::SEC_SLOPES },
		{ "RAILTOOLS",     build_catalog_t::TAB_RAIL,  build_catalog_t::SEC_REMOVE },
		{ "TRAMTOOLS",     build_catalog_t::TAB_TRAM,  build_catalog_t::SEC_REMOVE },
		{ "ROADTOOLS",     build_catalog_t::TAB_ROAD,  build_catalog_t::SEC_REMOVE },
		{ "SHIPTOOLS",     build_catalog_t::TAB_WATER, build_catalog_t::SEC_REMOVE },
		{ "AIRTOOLS",      build_catalog_t::TAB_AIR,   build_catalog_t::SEC_REMOVE },
		{ "MONORAILTOOLS", build_catalog_t::TAB_MORE,  build_catalog_t::SEC_REMOVE },
		{ "MAGLEVTOOLS",   build_catalog_t::TAB_MORE,  build_catalog_t::SEC_REMOVE },
		{ "NGTOOLS",       build_catalog_t::TAB_MORE,  build_catalog_t::SEC_REMOVE },
		{ "EDITTOOLS",     build_catalog_t::TAB_LAND,  build_catalog_t::SEC_EDITOR }
	};
	tab = build_catalog_t::TAB_LAND;
	section = build_catalog_t::SEC_MARKERS;
	for(  uint i = 0;  i < lengthof(places);  i++  ) {
		if(  !strcmp( places[i].toolbar, toolbar )  ) {
			tab = places[i].tab;
			section = places[i].section;
		}
	}
}


/// "stop_L" -> "stop", "Left side"; the pakset's authors use L (levá), P (pravá) and BS or nothing for both sides
static const char *get_side(const char *name, std::string &stem)
{
	static const struct { const char *suffix; const char *side; } sides[] = {
		{ "_L", "Left side" }, { "-L", "Left side" }, { "_P", "Right side" }, { "-P", "Right side" }, { "_BS", "Both sides" }, { "-BS", "Both sides" }
	};
	const size_t len = strlen( name );
	for(  uint i = 0;  i < lengthof(sides);  i++  ) {
		const size_t n = strlen( sides[i].suffix );
		if(  len > n  &&  !strcmp( name + len - n, sides[i].suffix )  ) {
			stem.assign( name, len - n );
			return sides[i].side;
		}
	}
	stem = name;
	return NULL;
}


static build_card_t *find_card(uint8 tab, uint8 section, const char *key)
{
	// keys are interned, so the pointers can be compared
	FOR(vector_tpl<build_card_t *>, const c, cards) {
		if(  c->key == key  &&  c->tab == tab  &&  c->section == section  ) {
			return c;
		}
	}
	return NULL;
}


static const char *get_form(const build_version_t &v)
{
	switch(  v.kind  ) {
		case build_version_t::BRIDGE: return "Bridge";
		case build_version_t::TUNNEL: return "Tunnel";
		case build_version_t::WAY:    return static_cast<const way_desc_t *>( v.desc )->get_styp() == type_elevated  &&  static_cast<const way_desc_t *>( v.desc )->get_wtyp() != air_wt ? "Elevated" : "On the ground";
		default: return NULL;
	}
}


/// ground, elevated, bridge and tunnel are versions of a track; a track without one of them borrows the slowest that is fast enough
static void add_forms()
{
	static const char *const forms[3] = { "Elevated", "Bridge", "Tunnel" };
	const uint32 count = cards.get_count();
	for(  uint32 i = 0;  i < count;  i++  ) {
		build_card_t *c = cards[i];
		const build_version_t *ground = NULL;
		for(  uint32 k = 0;  k < c->versions.get_count();  k++  ) {
			build_version_t &v = c->versions[k];
			if(  !get_form( v )  ) {
				continue;
			}
			v.set_switch( "Form", get_form( v ) );
			if(  !ground  &&  v.kind == build_version_t::WAY  &&  !strcmp( get_form( v ), "On the ground" )  &&  static_cast<const way_desc_t *>( v.desc )->get_styp() != type_all  &&  v.speed > 0  ) {
				ground = &v;
			}
		}
		if(  !ground  ||  (c->section != build_catalog_t::SEC_TRACK  &&  c->section != build_catalog_t::SEC_ROADS)  ) {
			continue;
		}
		const build_version_t from = *ground;
		const uint8 tab = c->tab == build_catalog_t::TAB_TRAM ? (uint8)build_catalog_t::TAB_RAIL : c->tab;
		for(  uint f = 0;  f < lengthof(forms);  f++  ) {
			bool has = false;
			for(  uint32 k = 0;  k < c->versions.get_count();  k++  ) {
				has |= !strcmp( get_form( c->versions[k] ), forms[f] );
			}
			const build_version_t *best = NULL;
			for(  uint32 j = 0;  j < count  &&  !has;  j++  ) {
				if(  cards[j]->tab != tab  ||  cards[j]->section != (tab == build_catalog_t::TAB_RAIL ? build_catalog_t::SEC_TRACK : build_catalog_t::SEC_ROADS)  ) {
					continue;
				}
				for(  uint32 k = 0;  k < cards[j]->versions.get_count();  k++  ) {
					const build_version_t &v = cards[j]->versions[k];
					if(  !v.borrowed  &&  !strcmp( get_form( v ), forms[f] )  &&  v.speed >= from.speed  &&  (!best  ||  v.speed < best->speed)  ) {
						best = &v;
					}
				}
			}
			if(  best  ) {
				build_version_t b = *best;
				b.borrowed = true;
				b.switch_count = 0;
				for(  uint8 s = 0;  s < from.switch_count;  s++  ) {
					b.set_switch( from.switches[s].name, from.switches[s].value );
				}
				b.set_switch( "Form", forms[f] );
				c->versions.append( b );
			}
		}
	}
}


void build_catalog_t::rebuild()
{
	dirty = false;
	generation++;
	read_pakset_cards();
	read_user_file();

	FOR(vector_tpl<build_card_t *>, const c, cards) {
		delete c;
	}
	cards.clear();
	card_of_desc.clear();
	card_of_tool.clear();
	card_of_name.clear();

	// all tools of the toolbars, every object once
	struct found_t { build_version_t v; uint8 tab, section, function; };
	vector_tpl<found_t> found;
	ptrhashtable_tpl<const obj_desc_timelined_t *, bool> seen;
	stringhashtable_tpl<uint8> kinds;
	FOR(vector_tpl<toolbar_t *>, const bar, tool_t::toolbar_tool) {
		const char *title = bar->get_default_param();
		if(  bar == tool_t::toolbar_tool[0]  ||  bar == toolbar_last_used_t::last_used_tools  ||  !strcmp( title, "LISTTOOLS" )  ||  !bar->get_tool_selector()  ) {
			continue;
		}
		const tool_selector_t *sel = bar->get_tool_selector();
		for(  uint32 i = 0;  i < sel->get_tool_count();  i++  ) {
			found_t n;
			n.v.tool = sel->get_tool( i );
			if(  n.v.tool == tool_t::dummy  ) {
				continue;
			}
			n.tab = n.section = n.function = 0;
			find_desc( n.v );
			if(  n.v.desc  ) {
				if(  seen.access( n.v.desc )  ) {
					continue;
				}
				seen.put( n.v.desc, true );
				kinds.set( n.v.name, n.v.kind );
				sort_object( n.v, n.tab, n.section, n.function );
			}
			else {
				sort_tool( title, n.tab, n.section );
			}
			found.append( n );
		}
	}

	FOR(vector_tpl<found_t>, &n, found) {
		build_version_t &v = n.v;
		const char *key = NULL;
		const char *place = "";
		if(  !v.desc  ) {
			char id[64];
			sprintf( id, "tool %u %s", v.tool->get_id(), v.tool->get_default_param() ? v.tool->get_default_param() : "" );
			key = intern( id );
		}
		else if(  card_entry_t **entry = entries.access( v.name )  ) {
			const card_entry_t *e = *entry;
			key = *e->card ? e->card : intern( v.desc->get_name() );
			place = e->place;
			for(  uint8 i = 0;  i < e->switch_count;  i++  ) {
				v.set_switch( e->switches[i].name, e->switches[i].value );
			}
			if(  *e->section  ) {
				for(  uint8 s = 0;  s < MAX_SECTIONS;  s++  ) {
					if(  !strcmp( section_names[s], e->section )  ) {
						n.section = s;
					}
				}
			}
		}
		else {
			// no entry: a card of its own, only the sides of one stop belong together
			std::string stem;
			const char *side = get_side( v.name, stem );
			bool pair = false;
			static const char *const suffixes[] = { "", "_L", "-L", "_P", "-P", "_BS", "-BS" };
			for(  uint i = 0;  i < lengthof(suffixes)  &&  v.kind == build_version_t::STOP;  i++  ) {
				const std::string other = stem + suffixes[i];
				const uint8 *k = kinds.access( other.c_str() );
				pair |= k  &&  *k == v.kind  &&  other != v.name  &&  !entries.access( other.c_str() );
			}
			if(  pair  ) {
				key = intern( stem.c_str() );
				v.set_switch( "Side", side ? side : "Both sides" );
			}
			else {
				key = intern( v.desc->get_name() );
			}
		}
		if(  n.section == SEC_SIGNALS  ) {
			if(  !entries.access( v.name )  ) {
				key = intern( function_names[n.function] );
			}
			if(  !v.get_switch( "Style" )  ) {
				v.set_switch( "Style", "Pakset style" );
			}
		}

		build_card_t *c = find_card( n.tab, n.section, key );
		if(  !c  ) {
			c = new build_card_t();
			c->tab = n.tab;
			c->section = n.section;
			c->function = n.function;
			c->key = key;
			cards.append( c );
		}
		if(  *place  ) {
			c->place = place;
		}
		// two of a kind: number them, so that both can be chosen
		uint32 same = 0;
		FOR(vector_tpl<build_version_t>, const &o, c->versions) {
			const char *form = get_form( o ), *own_form = get_form( v );
			same += o.count_equal( v ) == v.switch_count  &&  (!form  ||  !own_form  ||  !strcmp( form, own_form ));
		}
		if(  same  ) {
			char number[16];
			sprintf( number, "No. %u", same + 1 );
			v.set_switch( "Drawing", number );
		}
		c->versions.append( v );
	}
	add_forms();

	for(  uint32 i = 0;  i < cards.get_count();  i++  ) {
		for(  uint32 k = 0;  k < cards[i]->versions.get_count();  k++  ) {
			const build_version_t &v = cards[i]->versions[k];
			if(  v.borrowed  ) {
				continue;
			}
			const uint32 at = (i << 8) | k;
			card_of_tool.set( v.tool, at );
			if(  v.desc  ) {
				card_of_desc.set( v.desc, at );
				card_of_name.set( v.name, at );
			}
		}
	}
	DBG_MESSAGE( "build_catalog_t::rebuild()", "%u tools on %u cards, %u entries", found.get_count(), cards.get_count(), entries.get_count() );
}


const vector_tpl<build_card_t *> &build_catalog_t::get_cards()
{
	if(  dirty  ) {
		rebuild();
	}
	return cards;
}


bool build_catalog_t::find(const tool_t *tool, const obj_desc_timelined_t *desc, uint32 &card, uint32 &version)
{
	get_cards();
	const uint32 *at = desc ? card_of_desc.access( desc ) : tool ? card_of_tool.access( tool ) : NULL;
	if(  at  ) {
		card = *at >> 8;
		version = *at & 255;
	}
	return at != NULL;
}


bool build_catalog_t::find_object(const char *utf8_name, uint32 &card, uint32 &version)
{
	get_cards();
	const uint32 *at = card_of_name.access( utf8_name );
	if(  at  ) {
		card = *at >> 8;
		version = *at & 255;
	}
	return at != NULL;
}


/// calls action( desc ) for everything on this ground that the toolbars build
template<class action_t> static void for_each_object(const grund_t *gr, action_t &action)
{
	for(  uint8 i = 0;  i < gr->get_top();  i++  ) {
		const obj_t *o = gr->obj_bei( i );
		switch(  o->get_typ()  ) {
			case obj_t::gebaeude:
			case obj_t::bahndepot:
			case obj_t::strassendepot:
			case obj_t::schiffdepot:
			case obj_t::airdepot:
			case obj_t::monoraildepot:
			case obj_t::maglevdepot:
			case obj_t::narrowgaugedepot:
			case obj_t::tramdepot: {
				const building_tile_desc_t *t = static_cast<const gebaeude_t *>( o )->get_tile();
				if(  t->get_desc()->is_transport_building()  ) {
					action( t->get_desc(), t->get_offset() == koord( 0, 0 ), 0 );
				}
				break;
			}
			case obj_t::roadsign:
			case obj_t::signal:
				action( static_cast<const roadsign_t *>( o )->get_desc(), true, 1 );
				break;
			case obj_t::wayobj:
				action( static_cast<const wayobj_t *>( o )->get_desc(), true, 2 );
				break;
			case obj_t::bruecke:
				action( static_cast<const bruecke_t *>( o )->get_desc(), true, 3 );
				break;
			case obj_t::tunnel:
				action( static_cast<const tunnel_t *>( o )->get_desc(), true, 3 );
				break;
			default:
				break;
		}
	}
	for(  int i = 0;  i < 2;  i++  ) {
		if(  const weg_t *w = gr->get_weg_nr( i )  ) {
			action( w->get_desc(), true, 4 );
		}
	}
}


struct collect_objects_t
{
	vector_tpl<const obj_desc_timelined_t *> *lists;
	void operator()(const obj_desc_timelined_t *desc, bool, int rank) { if(  desc  ) lists[rank].append_unique( desc ); }
};


void build_catalog_t::get_objects_at(const grund_t *gr, vector_tpl<const obj_desc_timelined_t *> &objects)
{
	vector_tpl<const obj_desc_timelined_t *> lists[5];
	collect_objects_t collect = { lists };
	for_each_object( gr, collect );
	uint32 card, version;
	for(  int i = 0;  i < 5;  i++  ) {
		FOR(vector_tpl<const obj_desc_timelined_t *>, const d, lists[i]) {
			if(  find( NULL, d, card, version )  ) {
				objects.append( d );
			}
		}
	}
}


// --- search ---------------------------------------------------------------------------------------

/// the letter without its diacritics, in lower case; 0 for everything that separates words
static char get_base_letter(utf32 c)
{
	static const struct { utf16 from, to; char letter; } ranges[] = {
		{ 0xC0, 0xC6, 'a' }, { 0xC7, 0xC7, 'c' }, { 0xC8, 0xCB, 'e' }, { 0xCC, 0xCF, 'i' }, { 0xD0, 0xD0, 'd' }, { 0xD1, 0xD1, 'n' },
		{ 0xD2, 0xD6, 'o' }, { 0xD8, 0xD8, 'o' }, { 0xD9, 0xDC, 'u' }, { 0xDD, 0xDD, 'y' }, { 0xDF, 0xDF, 's' }, { 0xE0, 0xE6, 'a' },
		{ 0xE7, 0xE7, 'c' }, { 0xE8, 0xEB, 'e' }, { 0xEC, 0xEF, 'i' }, { 0xF0, 0xF0, 'd' }, { 0xF1, 0xF1, 'n' }, { 0xF2, 0xF6, 'o' },
		{ 0xF8, 0xF8, 'o' }, { 0xF9, 0xFC, 'u' }, { 0xFD, 0xFF, 'y' }, { 0x100, 0x105, 'a' }, { 0x106, 0x10D, 'c' }, { 0x10E, 0x111, 'd' },
		{ 0x112, 0x11B, 'e' }, { 0x11C, 0x123, 'g' }, { 0x124, 0x127, 'h' }, { 0x128, 0x131, 'i' }, { 0x134, 0x135, 'j' }, { 0x136, 0x138, 'k' },
		{ 0x139, 0x142, 'l' }, { 0x143, 0x14B, 'n' }, { 0x14C, 0x153, 'o' }, { 0x154, 0x159, 'r' }, { 0x15A, 0x161, 's' }, { 0x162, 0x167, 't' },
		{ 0x168, 0x173, 'u' }, { 0x174, 0x175, 'w' }, { 0x176, 0x178, 'y' }, { 0x179, 0x17E, 'z' }
	};
	if(  c < 0x80  ) {
		return c >= 'A'  &&  c <= 'Z' ? (char)(c + 32) : (c >= 'a'  &&  c <= 'z')  ||  (c >= '0'  &&  c <= '9') ? (char)c : 0;
	}
	for(  uint i = 0;  i < lengthof(ranges);  i++  ) {
		if(  c >= ranges[i].from  &&  c <= ranges[i].to  ) {
			return ranges[i].letter;
		}
	}
	return 0;
}


void build_catalog_t::normalise(const char *text, char *out, size_t max)
{
	const utf8 *p = (const utf8 *)text;
	size_t n = 0;
	while(  *p  &&  n + 1 < max  ) {
		const char c = get_base_letter( utf8_decoder_t::decode( p ) );
		if(  c  ) {
			out[n++] = c;
		}
		else if(  n > 0  &&  out[n-1] != ' '  ) {
			out[n++] = ' ';
		}
	}
	out[n] = 0;
}


bool build_catalog_t::matches(const build_card_t &card, const build_version_t &version, const char *normalised_words)
{
	std::string all = get_card_name( card );
	const char *const parts[] = { card.key, version.name, version.desc ? get_text( version.desc->get_name() ) : "", card.place,
		tab_names[card.tab], get_tab_text( card.tab ), section_names[card.section], get_section_text( card.section ) };
	for(  uint i = 0;  i < lengthof(parts);  i++  ) {
		all += ' ';
		all += parts[i];
	}
	for(  uint8 i = 0;  i < version.switch_count;  i++  ) {
		all += ' ';
		all += version.switches[i].value;
		all += ' ';
		all += get_text( version.switches[i].value );
	}
	if(  version.speed > 0  ) {
		char speed[16];
		sprintf( speed, " %d", version.speed );
		all += speed;
	}
	char hay[4096];
	normalise( all.c_str(), hay, sizeof(hay) );

	const char *w = normalised_words;
	while(  *w  ) {
		while(  *w == ' '  ) {
			w++;
		}
		const size_t len = strcspn( w, " " );
		if(  len > 0  &&  !strstr( hay, std::string( w, len ).c_str() )  ) {
			return false;
		}
		w += len;
	}
	return true;
}


// --- counting -------------------------------------------------------------------------------------

typedef ptrhashtable_tpl<const obj_desc_timelined_t *, uint32> object_counts_t;

static object_counts_t counts[2];       // the last full round and the running one
static object_counts_t near_counts;
static uint8 counts_done = 0;           // index of the last full round
static bool counts_complete = false;
static uint32 counts_next = 0;          // next tile of the running round
static koord near_center = koord::invalid;
static uint32 near_time = 0;
static uint32 near_generation = 0;


struct count_objects_t
{
	object_counts_t *table;
	void operator()(const obj_desc_timelined_t *desc, bool first_tile, int)
	{
		if(  desc  &&  first_tile  ) {
			if(  uint32 *n = table->access( desc )  ) {
				(*n)++;
			}
			else {
				table->put( desc, 1 );
			}
		}
	}
};


static void count_tile(koord k, object_counts_t &table)
{
	if(  const planquadrat_t *pl = world()->access( k )  ) {
		count_objects_t count = { &table };
		for(  uint8 i = 0;  i < pl->get_boden_count();  i++  ) {
			for_each_object( pl->get_boden_bei( i ), count );
		}
	}
}


void build_counts_t::reset()
{
	counts[0].clear();
	counts[1].clear();
	near_counts.clear();
	counts_complete = false;
	counts_next = 0;
	near_center = koord::invalid;
	near_generation++;
}


void build_counts_t::advance()
{
	const koord size = world()->get_size();
	const uint32 tiles = (uint32)size.x * (uint32)size.y;
	if(  tiles == 0  ) {
		return;
	}
	object_counts_t &running = counts[counts_done ^ 1];
	for(  uint32 n = 0;  n < TILES_PER_CALL  &&  counts_next < tiles;  n++, counts_next++  ) {
		count_tile( koord( counts_next % size.x, counts_next / size.x ), running );
	}
	if(  counts_next >= tiles  ) {
		counts_done ^= 1;
		counts[counts_done ^ 1].clear();
		counts_complete = true;
		counts_next = 0;
	}

	const koord center = world()->get_viewport()->get_world_position();
	const uint32 now = dr_time();
	if(  near_center == koord::invalid  ||  koord_distance( center, near_center ) > 5  ||  now - near_time > 3000  ) {
		near_center = center;
		near_time = now;
		near_counts.clear();
		koord k;
		for(  k.y = center.y - NEAR_DISTANCE;  k.y <= center.y + NEAR_DISTANCE;  k.y++  ) {
			for(  k.x = center.x - NEAR_DISTANCE;  k.x <= center.x + NEAR_DISTANCE;  k.x++  ) {
				if(  world()->is_within_limits( k )  ) {
					count_tile( k, near_counts );
				}
			}
		}
		near_generation++;
	}
}


void build_counts_t::count_all()
{
	reset();
	do {
		advance();
	} while(  !counts_complete  );
}


uint32 build_counts_t::get_built(const obj_desc_timelined_t *desc)
{
	// before the first round is complete at least what was counted so far
	const uint32 *n = desc ? counts[counts_complete ? counts_done : counts_done ^ 1].access( desc ) : NULL;
	// never less than what stands around the view: that is counted at once, the map in slices
	return max( n ? *n : 0, get_near( desc ) );
}


uint32 build_counts_t::get_near(const obj_desc_timelined_t *desc)
{
	const uint32 *n = desc ? near_counts.access( desc ) : NULL;
	return n ? *n : 0;
}


bool build_counts_t::is_complete() { return counts_complete; }
uint32 build_counts_t::get_generation() { return near_generation; }
