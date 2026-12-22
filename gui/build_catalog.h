/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef GUI_BUILD_CATALOG_H
#define GUI_BUILD_CATALOG_H


#include "../simtypes.h"
#include "../dataobj/koord.h"
#include "../tpl/vector_tpl.h"


class grund_t;
class obj_desc_timelined_t;
class player_t;
class tool_t;


/// what tells the versions of a card apart ("Side" = "Left side"): English texts, shown translated
struct build_switch_t
{
	const char *name;
	const char *value;
};


/// one tool of the toolbars on its card
struct build_version_t
{
	enum kind_t { WAY, BRIDGE, TUNNEL, WAYOBJ, SIGN, STOP, DEPOT, BUILDING, TOOL };
	enum { MAX_SWITCHES = 6 };

	tool_t *tool;
	const obj_desc_timelined_t *desc; ///< NULL: a tool without an object (slopes, removing ...)
	const char *name;                 ///< object name in UTF-8
	uint8 kind;
	uint8 switch_count;
	bool borrowed;                    ///< bridge, tunnel or elevated way of another card (this way has none)
	sint32 speed;                     ///< km/h of ways and overhead lines, 0: none
	build_switch_t switches[MAX_SWITCHES];

	build_version_t() : tool(NULL), desc(NULL), name(""), kind(TOOL), switch_count(0), borrowed(false), speed(0) {}

	/// @returns the value of that switch or NULL
	const char *get_switch(const char *switch_name) const;
	void set_switch(const char *switch_name, const char *value);
	/// switches with the same value in both
	uint8 count_equal(const build_version_t &other) const;
	uint32 get_built() const;
	uint32 get_near() const;
};


/// a card of the Build window: one design with all its versions
struct build_card_t
{
	uint8 tab;
	uint8 section;
	uint8 function;      ///< signals: row of the signal table
	const char *key;     ///< English card name (or the object name), shown translated
	const char *place;   ///< "" if it belongs to no place
	vector_tpl<build_version_t> versions;

	build_card_t() : tab(0), section(0), function(0), key(""), place("") {}

	/// the version to show first: most built near the view, then on the map
	uint32 get_best_version() const;
	uint32 get_built() const;
	uint32 get_near() const;
	/// versions that are no borrowed ways
	uint32 get_own_count() const;
};


/**
 * Fork: everything the toolbars build, sorted into tabs, sections and cards for the Build window
 * (documentation/fork-features/build-window.md). The tools come from the filled toolbars, so the timeline, the
 * scenario and the underground view leave out the same ones. Tab and section follow from the object; which objects
 * share a card, their place and switches come from the pakset's card files (folder build, .tsv), and without an entry an object
 * has a card of its own (left, right and both sides versions of a name are joined in any case).
 */
class build_catalog_t
{
public:
	enum tab_t { TAB_HERE, TAB_RAIL, TAB_ROAD, TAB_TRAM, TAB_WATER, TAB_AIR, TAB_BUILDINGS, TAB_LAND, TAB_MORE, MAX_TABS };

	enum section_t {
		SEC_TRACK, SEC_ROADS, SEC_WAYS, SEC_PLATFORMS, SEC_STOPS, SEC_BUS_STATIONS, SEC_SIGNALS, SEC_SIGNS,
		SEC_WIRES, SEC_LIGHTS, SEC_GOODS, SEC_BUILDINGS, SEC_DEPOTS,
		SEC_BLD_PASSENGERS, SEC_BLD_POST, SEC_BLD_MIXED, SEC_BLD_GOODS,
		SEC_SLOPES, SEC_MARKERS, SEC_EDITOR,
		SEC_MONORAIL, SEC_MAGLEV, SEC_NARROWGAUGE, SEC_POWER,
		SEC_REMOVE,
		MAX_SECTIONS
	};

	/// rows of the signal table
	enum function_t {
		SIG_MAIN, SIG_PRE, SIG_LONGBLOCK, SIG_AUTOBLOCK, SIG_BLOCKPOST, SIG_PLATFORM, SIG_BOUNDARY, SIG_CHOOSE, SIG_ENDCHOOSE,
		SIG_PRIORITY, SIG_ONEWAY, SIG_MINSPEED, SIG_GATE, SIG_DISPLAY,
		MAX_FUNCTIONS
	};

	static const char *get_tab_name(uint8 tab);
	static const char *get_section_name(uint8 section);
	/// the same in the player's language
	static const char *get_tab_text(uint8 tab);
	static const char *get_section_text(uint8 section);
	static const char *get_function_name(uint8 function);
	static const char *get_function_text(uint8 function);

	/// the toolbars changed: sort again when the cards are next asked for
	static void set_dirty() { dirty = true; }

	/// counts every sorting, so windows know that their pointers are old
	static uint32 get_generation();

	static const vector_tpl<build_card_t *> &get_cards();

	/// the card and version of that tool or object; false if it has none
	static bool find(const tool_t *tool, const obj_desc_timelined_t *desc, uint32 &card, uint32 &version);
	static bool find_object(const char *utf8_name, uint32 &card, uint32 &version);

	/// what stands on this tile and has a card, stops and signals first, then wires, ways last
	static void get_objects_at(const grund_t *gr, vector_tpl<const obj_desc_timelined_t *> &objects);

	/// the text shown for a card, switch, value or place; UTF-8, a renamed card has the player's name
	static const char *get_text(const char *key);
	static const char *get_card_name(const build_card_t &card);
	static void rename_card(const build_card_t &card, const char *name);

	/// slots of the quick bar: object names, "" for an empty one
	enum { MAX_SLOTS = 8 };
	static const char *get_slot(uint8 slot);
	static void set_slot(uint8 slot, const char *utf8_name);

	/// reads a card file (tests; the pakset's own are read at the first sorting); false if it cannot be opened
	static bool read_cards(const char *path);
	/// forgets the entries of all card files (tests)
	static void clear_entries();

	/// lower case without diacritics, separators as spaces: what the search compares
	static void normalise(const char *text, char *out, size_t max);

	/// the search: every word of the text is somewhere in the card's or version's texts
	static bool matches(const build_card_t &card, const build_version_t &version, const char *normalised_words);

private:
	static bool dirty;

	static void rebuild();
};


/**
 * Fork: how many of each object stand on the map and near the view. Near is counted at once (81 x 81 tiles) when the
 * view has moved or some seconds have passed; the whole map is walked in slices while a Build window is open and
 * again after each full round, so nothing has to report what it builds or removes.
 */
class build_counts_t
{
public:
	enum { NEAR_DISTANCE = 40, TILES_PER_CALL = 20000 };

	/// another map: forget everything
	static void reset();
	/// a slice of the map and, if due, the view's surroundings (called once per frame by an open window)
	static void advance();
	/// the whole map at once (tests)
	static void count_all();

	static uint32 get_built(const obj_desc_timelined_t *desc);
	static uint32 get_near(const obj_desc_timelined_t *desc);
	/// false until the first round over the map is complete
	static bool is_complete();
	/// counts every time the numbers of the view's surroundings change
	static uint32 get_generation();
};

#endif
