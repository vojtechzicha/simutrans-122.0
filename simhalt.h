/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef SIMHALT_H
#define SIMHALT_H


#include "convoihandle_t.h"
#include "linehandle_t.h"
#include "halthandle_t.h"

#include "simobj.h"
#include "display/simgraph.h"
#include "simtypes.h"

#include "bauer/goods_manager.h"

#include "descriptor/goods_desc.h"

#include "dataobj/koord.h"

#include "tpl/inthashtable_tpl.h"

#include "tpl/slist_tpl.h"
#include "tpl/vector_tpl.h"
#include "simplatform.h"


#define RECONNECTING (1)
#define REROUTING (2)

#define MAX_HALT_COST   8 // Total number of cost items
#define MAX_MONTHS     12 // Max history
#define MAX_HALT_NON_MONEY_TYPES 7 // number of non money types in HALT's financial statistic
#define HALT_ARRIVED         0 // the amount of ware that arrived here
#define HALT_DEPARTED        1 // the amount of ware that has departed from here
#define HALT_WAITING         2 // the amount of ware waiting
#define HALT_HAPPY           3 // number of happy passengers
#define HALT_UNHAPPY         4 // number of unhappy passengers
#define HALT_NOROUTE         5 // number of no-route passengers
#define HALT_CONVOIS_ARRIVED 6 // number of convois arrived this month
#define HALT_WALKED          7 // could walk to destination

class cbuffer_t;
class grund_t;
class fabrik_t;
class karte_t;
class karte_ptr_t;
class koord3d;
class loadsave_t;
class schedule_t;
class player_t;
class ware_t;
template<class T> class bucket_heap_tpl;

// -------------------------- Haltestelle ----------------------------

/**
 * Fork, through trains: a place past which the route planner does not see a train (a change point,
 * or a stop it passes without stopping): halt, and from which index of the train's destination halts
 * on a stop counts as beyond it.
 */
struct ride_cut_t {
	halthandle_t halt;
	uint32 from;
	ride_cut_t() : from(0) {}
	ride_cut_t(halthandle_t h, uint32 f) : halt(h), from(f) {}
};

/**
 * Fork: how passengers choose a through train or an extra service when it loads (built by the convoy
 * for the stop it stands at, see convoi_t::get_ride_rules; used by haltestelle_t::fetch_goods). The
 * choices are remembered per (planned change, destination) until the train stands at another stop or
 * the routes change (karte_t::get_schedule_counter): they depend only on the network.
 */
class ride_rules_t
{
	halthandle_t at;
	uint8 schedule_counter;
	vector_tpl<halthandle_t> stops;
	/// key -> 0 not looked at, 1 none, 2 + id of the stop to ride to
	inthashtable_tpl<uint64, uint32> choices;
public:
	/// an extra service: the planner never uses it, passengers board when it suits them
	bool extra;
	/// change points and passed stops ahead
	vector_tpl<ride_cut_t> cuts;

	ride_rules_t() : schedule_counter(0), extra(false) {}

	bool needed() const { return extra  ||  !cuts.empty(); }
	/// an ordinary train now: nothing of before counts
	void forget() { at = halthandle_t(); extra = false; cuts.clear(); choices.clear(); stops.clear(); }
	const ride_cut_t *get_cut(halthandle_t h) const;

	/// forget the choices unless they were made at this stop for these stops since the routes last changed
	void prepare(halthandle_t halt, const vector_tpl<halthandle_t> &destination_halts);
	bool is_at(halthandle_t halt) const { return at == halt; }

	static uint64 make_key(uint8 kind, halthandle_t via, uint8 catg, koord zielpos) {
		return ((uint64)kind << 62) | ((uint64)via.get_id() << 40) | ((uint64)catg << 32) | ((uint64)(uint16)zielpos.x << 16) | (uint64)(uint16)zielpos.y;
	}
	/// known: looked at before; returns the stop (unbound: none)
	halthandle_t lookup(uint64 key, bool &known) const;
	void remember(uint64 key, halthandle_t h);
};

/**
 * Haltestellen in Simutrans. Diese Klasse managed das Routing und Verladen
 * von Waren. Eine Haltestelle ist somit auch ein Warenumschlagplatz.
 * @see stadt_t
 * @see fabrik_t
 * @see convoi_t
 */
class haltestelle_t
{
public:
	enum station_flags { NOT_ENABLED=0, PAX=1, POST=2, WARE=4};

	enum stationtyp {invalid=0, loadingbay=1, railstation = 2, dock = 4, busstop = 8, airstop = 16, monorailstop = 32, tramstop = 64, maglevstop=128, narrowgaugestop=256 }; //could be combined with or!

private:
	/// List of all halts in the game.
	static vector_tpl<halthandle_t> alle_haltestellen;

	/**
	 * finds a stop by its name
	 */
	static stringhashtable_tpl<halthandle_t> all_names;

	/**
	 * Finds a stop by coordinate.
	 * only used during loading.
	 */
	static inthashtable_tpl<sint32,halthandle_t> *all_koords;

	/**
	 * struct holds new financial history for line
	 */
	sint64 financial_history[MAX_MONTHS][MAX_HALT_COST];

	/**
	 * initialize the financial history
	 */
	void init_financial_history();

	PIXVAL status_color, last_status_color;
	sint16 last_bar_count;
	vector_tpl<KOORD_VAL> last_bar_height; // caches the last height of the station bar for each good type drawn in display_status(). used for dirty tile management
	uint32 capacity[3]; // passenger, mail, goods
	uint8 overcrowded[256/8]; ///< bit field for each goods type (max 256)

	static uint8 status_step; // NONE or SCHEDULING or REROUTING

	slist_tpl<convoihandle_t> loading_here;
	sint32 last_loading_step;

	koord init_pos; // for halt without grounds, created during game initialisation

	/**
	 * Handle for ourselves. Can be used like the 'this' pointer
	 */
	halthandle_t self;

public:
	/**
	 * List of convois currently loading at this station.
	 * May contain invalid handles!
	 */
	const slist_tpl<convoihandle_t> &get_loading_convois() const { return loading_here; }

	// add convoi to loading queue
	void request_loading( convoihandle_t cnv );

	/* recalculates the station bar */
	void recalc_status();

	/**
	 * Handles changes of schedules and the resulting re-routing.
	 */
	static void step_all();

	static uint8 get_rerouting_status() { return status_step; }

	/**
	 * Resets reconnect_counter.
	 * The next call to step_all() will start complete reconnecting.
	 */
	static void reset_routing();

	/**
	 * Tries to generate some pedestrians on the square and the
	 * adjacent squares. Return actual number of generated
	 * pedestrians.
	 */
	static int generate_pedestrians(const koord3d pos, int count);

	/**
	 * Returns an index to a halt at koord k
	 * optionally limit to that owned by player sp
	 * by default create a new halt if none found
	 * Only used during loading.
	 */
	static halthandle_t get_halt_koord_index(koord k);

	/*
	 * this will only return something if this stop belongs to same player or is public, or is a dock (when on water)
	 */
	static halthandle_t get_halt(const koord3d pos, const player_t *player );

	static const vector_tpl<halthandle_t>& get_alle_haltestellen() { return alle_haltestellen; }

	/**
	 * Station factory method. Returns handles instead of pointers.
	 */
	static halthandle_t create(koord pos, player_t *player);

	/**
	 * Station factory method. Returns handles instead of pointers.
	 */
	static halthandle_t create(loadsave_t *file);

	/**
	* removes a ground tile from a station, deletes the building and, if last tile, also the halthandle
	*/
	static bool remove(player_t *player, koord3d pos);

	/**
	 * Station destruction method.
	 */
	static void destroy(halthandle_t);

	/**
	 * destroys all stations
	 */
	static void destroy_all();

	/**
	 * List of all tiles (grund_t) that belong to this halt.
	 */
	struct tile_t
	{
		tile_t(grund_t* grund_) : grund(grund_) {}

		bool operator ==(const tile_t& o) { return grund == o.grund; }
		bool operator !=(const tile_t& o) { return grund != o.grund; }

		grund_t*       grund;
		convoihandle_t reservation;
	};

	const slist_tpl<tile_t> &get_tiles() const { return tiles; };

	/**
	 * directly reachable halt with its connection weight
	 */
	struct connection_t
	{
		/// directly reachable halt
		halthandle_t halt;
		/// best connection weight to reach this destination
		uint16 weight:15;
		/// is halt a transfer halt
		bool is_transfer:1;

		connection_t() : weight(0), is_transfer(false) { }
		connection_t(halthandle_t _halt, uint16 _weight=0) : halt(_halt), weight(_weight), is_transfer(false) { }

		bool operator == (const connection_t &other) const { return halt == other.halt; }
		bool operator != (const connection_t &other) const { return halt != other.halt; }
		static bool compare(const connection_t &a, const connection_t &b) { return a.halt.get_id() < b.halt.get_id(); }
	};

	bool is_transfer(const uint8 catg) const { return all_links[catg].is_transfer; }

	// fork, walking links: a walk to another stop (see the walking-link API below)
	/// cost of a walk in route weight units (a ride costs 8 for the wait and 1 a stop); WALK_BLOCKED: no walk
	enum { WALK_COST_MAX = 8, WALK_BLOCKED = 255 };
	struct walk_link_t {
		halthandle_t halt;
		uint8 cost;
		bool by_hand;
		walk_link_t() : cost(0), by_hand(true) {}
		walk_link_t(halthandle_t h, uint8 c, bool hand) : halt(h), cost(c), by_hand(hand) {}
	};

private:
	slist_tpl<tile_t> tiles;


	/**
	 * Stores information about link to cargo network of a certain category
	 */
	struct link_t {
		/// List of all directly reachable halts with their respective connection weights
		vector_tpl<connection_t> connections;

		/**
		 * A transfer/interchange is a halt whereby ware can change line or lineless convoy.
		 * Thus, if a halt is served by 2 or more schedules (of lines or lineless convoys)
		 * for a particular ware type, it is a transfer/interchange for that ware type.
		 * Route searching is accelerated by differentiating transfer and non-transfer halts.
		 */
		bool is_transfer;

		/**
		 * Id of connected component in link graph.
		 * Two halts are connected if and only if they belong to the same connected component.
		 * Exception: if value == UNDECIDED_CONNECTED_COMPONENT, then we are in the middle of
		 * recalculating the link graph.
		 *
		 * The id of the component has to be equal to the halt-id of one of its halts.
		 * This ensures that we always have unique component ids.
		 */
		uint16 catg_connected_component;

#		define UNDECIDED_CONNECTED_COMPONENT (0xffff)

		link_t() { clear(); }

		void clear()
		{
			connections.clear();
			is_transfer = false;
			catg_connected_component = UNDECIDED_CONNECTED_COMPONENT;
		}
	};

	/// All links to networks of all freight categories, filled by rebuild_connected_components.
	link_t* all_links;

	// fork, walking links
	vector_tpl<walk_link_t> hand_links;
	vector_tpl<walk_link_t> walks;
	vector_tpl<halthandle_t> walk_group;
	/// the queue key bound of search_route: min(WEIGHT_MIN, cheapest costed walk of the 0-group)
	uint8 walk_key_bound;
	/// automatic links of this stop into walks (rebuild_connections)
	void add_automatic_walks();
	/// the stops an automatic link of this one may go to, before the check that they serve other schedules
	void get_automatic_walk_candidates( vector_tpl<halthandle_t> &out ) const;

	// fork, extra services: goods categories (bit per index) that only extra services carry here and that no
	// walking link takes to a stop with an ordinary line (rebuild_extra_only); there extra services are planned
	uint32 extra_only[8];

	/**
	 * Fills in catg_connected_component values for all halts and all categories.
	 * Uses depth-first search.
	 */
	static void rebuild_connected_components();

	/**
	 * Helper method: This halt (and all its connected neighbors) belong
	 * to the same component.
	 * Also sets connection_t::is_transfer.
	 * @param catg category of cargo network
	 * @param comp number of component
	 */
	void fill_connected_component(uint8 catg, uint16 comp);


	// Array with different categories that contains all waiting goods at this stop
	vector_tpl<ware_t> **cargo;

	/**
	 * Liste der angeschlossenen Fabriken
	 */
	slist_tpl<fabrik_t *> fab_list;

	player_t *owner;
	static karte_ptr_t welt;

	/**
	 * What is that for a station (for the image)
	 */
	stationtyp station_type;

	// private helper function for recalc_station_type()
	void add_to_station_type( grund_t *gr );

	/**
	 * Reconnect and reroute if counter different from welt->get_schedule_counter()
	 */
	static uint8 reconnect_counter;
	// since we do partial routing, we remember the last offset
	uint8 last_catg_index;

	/* station flags (most what enabled) */
	uint8 enables;

	// fork, station far reach: classes (planquadrat_t::FAR_*) a registered line or lineless convoy
	// carries here, set by rebuild_connections()
	uint8 reach_served;

	/**
	 * versucht die ware mit beriets wartender ware zusammenzufassen
	 */
	bool vereinige_waren(const ware_t &ware);

	// add the ware to the internal storage, called only internally
	void add_ware_to_halt(ware_t ware);

	/**
	 * liefert wartende ware an eine Fabrik
	 */
	void liefere_an_fabrik(const ware_t& ware) const;

	/**
	 * transfers all goods to given station
	 */
	void transfer_goods(halthandle_t halt);

	/**
	* parameter to ease sorting
	* sortierung is local and stores the sortorder for the individual station
	*/
	uint8 sortierung;
	bool resort_freight_info;

	haltestelle_t(loadsave_t *file);
	haltestelle_t(koord pos, player_t *player);
	~haltestelle_t();

public:
	/**
	* Called after schedule calculation of all stations is finished
	* will distribute the goods to changed routes (if there are any)
	* returns true upon completion
	*/
	bool reroute_goods(sint16 &units_remaining);

	/**
	 * getter/setter for sortby
	 */
	uint8 get_sortby() { return sortierung; }
	void set_sortby(uint8 sm) { resort_freight_info =true; sortierung = sm; }

	/**
	 * Calculates a status color for status bars
	 */
	PIXVAL get_status_farbe() const { return status_color; }

	/**
	 * Draws some nice colored bars giving some status information
	 */
	void display_status(KOORD_VAL xpos, KOORD_VAL ypos);

	/**
	 * sucht umliegende, erreichbare fabriken und baut daraus die
	 * Fabrikliste auf.
	 */
	void verbinde_fabriken();

	/**
	 * Connects factory to this halt if not already connected and
	 * reachability check for oil rigs passed.
	 * No station coverage checked.
	 * @returns true if succeeded
	 */
	bool connect_factory(fabrik_t *fab);

	void remove_fabriken(fabrik_t *fab);

	/**
	 * Rebuilds the list of connections to reachable halts
	 * returns the search number of connections
	 */
	sint32 rebuild_connections();

	/**
	 * Rebuilds connections of all halts connected to this halt.
	 * Prepares deletion of this halt without losing connections and routed freight.
	 */
	void rebuild_linked_connections();

	uint8 get_reconnect_counter() const  { return reconnect_counter; }

	void rotate90( const sint16 y_size );

	player_t *get_owner() const {return owner;}

	// just for info so far
	sint64 calc_maintenance() const;

	void merge_halt( halthandle_t halt_to_join );

	void change_owner( player_t *player );

	vector_tpl<connection_t> const& get_pax_connections()  const { return all_links[goods_manager_t::INDEX_PAS].connections;  }
	vector_tpl<connection_t> const& get_mail_connections() const { return all_links[goods_manager_t::INDEX_MAIL].connections; }

	// returns the matching warenziele (goods objectives/destinations)
	vector_tpl<connection_t> const& get_connections(uint8 const catg_index) const { return all_links[catg_index].connections; }

	/**
	 * Checks if there is connection for certain freight to the other halt.
	 * @param halt the other halt
	 * @param catg_index freight category index
	 * @return 0 - not connected, 1 - connected, -1 - undecided (call again later...)
	 */
	sint8 is_connected(halthandle_t halt, uint8 catg_index) const;

	/**
	 * Fork, stop types: a packet waiting here can leave for its next stop, i.e. that stop is one of
	 * our connections (built along the stop types, see rebuild_connections), or the packet has no
	 * next stop yet (fetch_goods searches one then).
	 */
	bool can_leave_for(const ware_t &ware) const;

	// ---- fork, walking links (documentation/fork-features/walking-links.md) ----
	/// the links made by hand (saved), WALK_BLOCKED ones included
	const vector_tpl<walk_link_t> &get_hand_links() const { return hand_links; }
	/// the costed walks in use (by hand 1-8 and automatic), rebuilt with the connections
	const vector_tpl<walk_link_t> &get_walks() const { return walks; }
	/// the other stops joined to this one by 0 links (one place for routing)
	const vector_tpl<halthandle_t> &get_walk_group() const { return walk_group; }
	/// the link by hand to this stop (NULL: none)
	const walk_link_t *get_hand_link( halthandle_t other ) const;
	/// sets (cost 0-8 or WALK_BLOCKED) or removes (remove) the link by hand between a and b, both ways
	static bool set_hand_link( halthandle_t a, halthandle_t b, uint8 cost, bool remove );
	/// does a walk carry this goods category? 0 links carry all (see walk_group)
	static bool walk_carries( const walk_link_t &w, uint8 catg ) {
		return catg == goods_manager_t::INDEX_PAS  ||  (catg == goods_manager_t::INDEX_MAIL  &&  w.by_hand);
	}
	/// this stop or a stop of its 0-group covers the packet's destination for its category
	bool reaches_target( const ware_t &ware ) const;
	/// takes a packet that walked here with its route already planned from here
	void take_walker( ware_t ware );
	/// recomputes every stop's 0-group from the links by hand
	static void rebuild_walk_groups();
	/// fork, extra services: recomputes every stop's extra_only (after rebuild_walk_groups, before the connections)
	static void rebuild_extra_only();
	/// fork, extra services: only extra services carry this category here and no walk leads to an ordinary line,
	/// so the extra services are planned here as ordinary ones (and to here from their other stops)
	bool is_extra_only( uint8 catg ) const { return (extra_only[catg >> 5] >> (catg & 31)) & 1; }
	/// all connections, walks and components at once (batch modes, the test harness); routing goes on as usual after
	static void reconnect_all_now();
	/// the weight of the last route search_route found (the test harness compares builds with it)
	static uint16 last_route_weight;
	/**
	 * moves the clicked tile of 'from' and the tiles of 'from' touching it (also diagonally) of the same kind (rail,
	 * road, water, air; tiles without a way go with any) into 'into', a new stop if unbound, named by the matching part
	 * of an "A / B" name, and 0-linked to 'from'. Returns 'into' (unbound: refused, error says why).
	 */
	static halthandle_t split_off( halthandle_t from, halthandle_t into, grund_t *clicked, const char *&error );
	/// tile distance between the nearest tiles of two stops
	static uint32 get_tile_distance( halthandle_t a, halthandle_t b );

	bool has_available_network( const player_t* player, uint8 catg_index = goods_manager_t::INDEX_NONE ) const;

	const slist_tpl<fabrik_t*>& get_fab_list() const { return fab_list; }

	/**
	 * called regularly to update status and reroute stuff
	 */
	bool step(uint8 what, sint16 &units_remaining);

	/**
	 * Called every month/every 24 game hours
	 */
	void new_month();

private:
	/* Node used during route search */
	struct route_node_t
	{
		halthandle_t halt;
		uint16       aggregate_weight;

		route_node_t() : aggregate_weight(0) {}
		route_node_t(halthandle_t h, uint16 w) : halt(h), aggregate_weight(w) {}

		// dereferencing to be used in binary_heap_tpl
		inline uint16 operator * () const { return aggregate_weight; }
	};

	// open_list needs access to route_node_t
	template<class T> friend class bucket_heap_tpl;

	/* Extra data for route search */
	struct halt_data_t
	{
		// transfer halt:
		// in static function search_route():  previous transfer halt (to track back route)
		// in member function search_route_resumable(): first transfer halt to get there
		halthandle_t transfer;
		// fork, walking links: search_route_resumable(): where the first ride boards
		halthandle_t board;
		uint16 best_weight;
		uint16 depth:14;
		bool destination:1;
		bool overcrowded:1;
		// fork, walking links: walks on the way here (they use no transfer), reached by a walk from
		// 'transfer' (search_route), a ride on the way, an automatic walk on the way, reached by a costed walk
		uint8 walks:4;
		bool walked:1;
		bool rode:1;
		bool auto_walk:1;
		bool last_costly:1;
	};

	/// fork, walking links: relax an edge of search_route (see there)
	static bool relax_static( halthandle_t from, halthandle_t to, uint16 total, uint8 walk_kind, bool to_is_transfer, uint8 ware_idx, bool no_routing_over_overcrowding );
	/// fork, walking links: relax an edge of search_route_resumable (see there)
	static bool relax_resumable( halthandle_t from, halthandle_t to, uint16 total, uint8 walk_kind, bool to_is_transfer );

	// store the best weight so far for a halt, and indicate whether it is a destination
	static halt_data_t halt_data[65536];

	// for efficient retrieval of the node with the smallest weight
	static bucket_heap_tpl<route_node_t> open_list;

	/**
	 * Markers used in route searching to avoid processing the same halt more than once
	 */
	static uint8 markers[65536];
	static uint8 current_marker;

	/**
	 * Remember last route search start and catg to resume search
	 */
	static halthandle_t last_search_origin;
	static uint8        last_search_ware_catg_idx;
public:
	enum routing_result_flags { NO_ROUTE=0, ROUTE_OK=1, ROUTE_WALK=2, ROUTE_OVERCROWDED=8 };

	/**
	 * Kann die Ware nicht zum Ziel geroutet werden (keine Route), dann werden
	 * Ziel und Zwischenziel auf koord::invalid gesetzt.
	 *
	 * @param ware die zu routende Ware
	 *
	 * for reverse routing, also the next to last stop can be added, if next_to_ziel!=NULL
	 *
	 * if avoid_overcrowding is set, a valid route in only found when there is no overflowing stop in between
	 */
	static int search_route( const halthandle_t *const start_halts, const uint16 start_halt_count, const bool no_routing_over_overcrowding, ware_t &ware, ware_t *const return_ware=NULL, halthandle_t *board=NULL );

	/**
	 * A separate version of route searching code for re-calculating routes
	 * Search is resumable, that is if called for the same halt and same goods category
	 * it reuses search history from last search
	 * It is faster than calling the above version on each packet, and is used for re-routing packets from the same halt.
	 * Fork, walking links: returns the stop where the first ride boards (self, or a stop the packet walks to;
	 * the caller moves it there); a bound ziel with no zwischenziel means the packet walks to its destination.
	 */
	halthandle_t search_route_resumable( ware_t &ware );

	bool get_pax_enabled()  const { return enables & PAX;  }
	bool get_mail_enabled() const { return enables & POST; }
	bool get_ware_enabled() const { return enables & WARE; }

	/// fork, station far reach: classes carried here by a line or lineless convoy (planquadrat_t::FAR_*)
	uint8 get_reach_served() const { return reach_served; }

	// check, if we accepts this good
	// often called, thus inline ...
	bool is_enabled( const goods_desc_t *wtyp ) const {
		return is_enabled(wtyp->get_catg_index());
	}

	// a separate version for checking with goods category index
	bool is_enabled( const uint8 catg_index ) const
	{
		if (catg_index == goods_manager_t::INDEX_PAS) {
			return enables&PAX;
		}
		else if(catg_index == goods_manager_t::INDEX_MAIL) {
			return enables&POST;
		}
		return enables&WARE;
	}

	/**
	 * Found route and station uncrowded
	 */
	void add_pax_happy(int n);

	/**
	 * Station in walking distance
	 */
	void add_pax_walked(int n);

	/**
	 * Found no route
	 */
	void add_pax_no_route(int n);

	/**
	 * Station crowded
	 */
	void add_pax_unhappy(int n);

	int get_pax_happy()    const { return (int)financial_history[0][HALT_HAPPY]; }
	int get_pax_no_route() const { return (int)financial_history[0][HALT_NOROUTE]; }
	int get_pax_unhappy()  const { return (int)financial_history[0][HALT_UNHAPPY]; }


	/**
	 * Add tile to list of station tiles.
	 * @param relink_factories if true call verbinde_fabriken, if not true take care of factory connections yourself
	 */
	bool add_grund(grund_t *gb, bool relink_factories = true);
	bool rem_grund(grund_t *gb);

	uint32 get_capacity(uint8 typ) const { return capacity[typ]; }

	bool existiert_in_welt() const;

	koord get_init_pos() const { return init_pos; }
	koord get_basis_pos() const;
	koord3d get_basis_pos3d() const;

public:
	void recalc_basis_pos();

	/// fork: shows the name on this tile of the stop (it becomes the first tile, the stop's position);
	/// false if gr is no tile of the stop or has a text of its own (a marker)
	bool move_name_to( grund_t *gr );

	// returns ground closest to this coordinate
	grund_t *get_ground_closest_to( const koord here ) const;

	/**
	 * return the closest square that belongs to this halt
	 */
	koord get_next_pos( koord start ) const;

	/// true, if this station is overcrowded for this ware
	bool is_overcrowded( const uint8 idx ) const { return (overcrowded[idx/8] & (1<<(idx%8)))!=0; }

	/// @returns total amount of the good waiting at this halt.
	uint32 get_ware_summe(const goods_desc_t *warentyp) const;

	/// fork: amount of the good waiting here that missed a full vehicle (may board overcrowded)
	uint32 get_ware_summe_missed(const goods_desc_t *warentyp) const;

	/**
	 * returns total number for a certain position (since more than one factory might connect to a stop)
	 */
	uint32 get_ware_fuer_zielpos(const goods_desc_t *warentyp, const koord zielpos) const;

	/**
	 * total amount of freight with specified next hop
	 */
	uint32 get_ware_fuer_zwischenziel(const goods_desc_t *warentyp, const halthandle_t zwischenziel) const;

	/// true, if we accept/deliver this kind of good
	bool gibt_ab(const goods_desc_t *warentyp) const { return cargo[warentyp->get_catg_index()] != NULL; }

	/// the packets waiting here of this goods category (NULL: none accepted)
	const vector_tpl<ware_t> *get_waiting(uint8 catg_index) const { return cargo[catg_index]; }

	/**
	 * retrieves a ware packet for any destination in the list
	 * needed, if the factory in question wants to remove something
	 */
	bool recall_ware( ware_t& w, uint32 menge );

	/**
	 * Fetches goods from this halt
	 * @param load Output parameter. Goods will be put into this list, the vehicle has to load them.
	 * @param good_category Specifies the kind of good (or compatible goods) we are requesting to fetch from this stop.
	 * @param amount How many units of the cargo we can fetch.
	 * @param schedule Schedule of the vehicle requesting the fetch.
	 * @param sp Company that's requesting the fetch.
	 * @param only_missed fork: only goods that missed a full convoy before (overcrowded passengers)
	 */
	void fetch_goods( slist_tpl<ware_t> &load, const goods_desc_t *good_category, uint32 requested_amount, const vector_tpl<halthandle_t>& destination_halts, bool only_missed = false, ride_rules_t *rules = NULL);

	/**
	 * Fork, through trains: a passenger whose next change is via; with a train of these destination
	 * halts and rules, to which later stop would they ride on, past a change point or passed stop,
	 * because their next leg after the change goes there? Unbound: none.
	 */
	static halthandle_t find_ride_through(const ware_t &ware, halthandle_t via, const vector_tpl<halthandle_t>& destination_halts, ride_rules_t &rules);

	/// Fork: the route planner's weight from this halt to the ware's destination (65535: no route)
	uint16 get_route_weight(const ware_t &ware);

private:
	/**
	 * Fork, extra service (fetch_goods, where it is not planned): each waiting passenger boards it for the stop of
	 * destination_halts with the lowest planner weight to the destination when riding there (as if the planner knew
	 * the service) plus the rest from there, if no more than as planned; a tie goes to the service, which is here.
	 */
	void fetch_extra( slist_tpl<ware_t> &load, vector_tpl<ware_t> &warray, uint32 requested_amount, const vector_tpl<halthandle_t>& destination_halts, bool only_missed, ride_rules_t &rules );
	/// fork: move (part of) a waiting packet into load, riding to stop; false once requested_amount is used up
	bool board_packet( slist_tpl<ware_t> &load, ware_t &tmp, uint32 &requested_amount, halthandle_t stop );

public:

	/**
	 * Fork: a full convoy leaves for these next stops; everybody still waiting for them missed it
	 * and may board the next one as overcrowded passengers.
	 */
	void mark_missed_connection( const goods_desc_t *good_category, const vector_tpl<halthandle_t>& destination_halts );

	/**
	 * Delivers goods (ware_t) to this halt.
	 * if no route is found, the good will be removed.
	 * @returns amount of goods
	 */
	uint32 liefere_an(ware_t ware);

	/**
	 * Delivers goods (ware_t) to this halt.
	 * Will not recalculate the route
	 * This is used for inital passenger, since they already know a route
	 * @returns amount of goods
	 */
	uint32 starte_mit_route(ware_t ware);

	const grund_t *find_matching_position(waytype_t wt) const;

	/**
	 * checks, if there is an unoccupied loading bay for this kind of thing
	 */
	bool find_free_position(const waytype_t w ,convoihandle_t cnv,const obj_t::typ d) const;

	/**
	 * reserves a position (caution: railblocks work differently!
	 */
	bool reserve_position(grund_t *gr,convoihandle_t cnv);

	/**
	 * frees a reserved  position (caution: railblocks work differently!
	 */
	bool unreserve_position(grund_t *gr, convoihandle_t cnv);

	/** true, if this can be reserved
	 */
	bool is_reservable(const grund_t *gr, convoihandle_t cnv) const;

	/**
	 * @param buf the buffer to fill
	 * @return Goods description text (buf)
	 */
	void get_freight_info(cbuffer_t & buf);

	/**
	 * @param buf the buffer to fill
	 * @return short list of the waiting goods (i.e. 110 Wood, 15 Coal)
	 */
	void get_short_freight_info(cbuffer_t & buf) const;

	/**
	 * Opens an information window for this station.
	 */
	void open_info_window();

	/**
	 * @return the type of a station
	 * (combination of: railstation, loading bay, dock)
	 */
	stationtyp get_station_type() const { return station_type; }
	void recalc_station_type();

	/**
	 * fragt den namen der Haltestelle ab.
	 * Der Name ist der text des ersten Untergrundes der Haltestelle
	 * @return der Name der Haltestelle.
	 */
	const char *get_name() const;

	void set_name(const char *name);

	// create an unique name: better to be called with valid handle, although it will work without
	char* create_name(koord k, char const* typ);

	void rdwr(loadsave_t *file);

	void finish_rd();

	/**
	 * Called before savegame will be loaded.
	 * Creates all_koords table.
	 */
	static void start_load_game();

	/**
	 * Called after loading of savegame almost finished,
	 * i.e. after finish_rd is finished.
	 * Deletes all_koords table.
	 */
	static void end_load_game();


	/**
	 * called, if a line serves this stop
	 */
	void add_line(linehandle_t line) { registered_lines.append_unique(line); }

	/**
	 * called, if a line removes this stop from it's schedule
	 */
	void remove_line(linehandle_t line) { registered_lines.remove(line); }

	/**
	 * list of line ids that serve this stop
	 */
	vector_tpl<linehandle_t> registered_lines;

	/**
	 * Register a lineless convoy which serves this stop
	 */
	void add_convoy(convoihandle_t convoy) { registered_convoys.append_unique(convoy); }

	/**
	 * Unregister a lineless convoy
	 */
	void remove_convoy(convoihandle_t convoy) { registered_convoys.remove(convoy); }

	/**
	 * A list of lineless convoys serving this stop
	 */
	vector_tpl<convoihandle_t> registered_convoys;

	/**
	 * book a certain amount into the halt's financial history
	 */
	void book(sint64 amount, int cost_type);

	/**
	 * return a pointer to the financial history
	 */
	sint64* get_finance_history() { return *financial_history; }

	/**
	 * return a specified element from the financial history
	 */
	sint64 get_finance_history(int month, int cost_type) const { return financial_history[month][cost_type]; }

	/** marks a coverage area
	*/
	void mark_unmark_coverage(const bool mark) const;

	/*
	* deletes factory references so map rotation won't segfault
	*/
	void release_factory_links();

	/**
	 * Initialise the markers to zero
	 */
	static void init_markers();

	/*
	 * check if it is in the station coverage
	 */
	bool is_halt_covered (const halthandle_t &halt) const;

	// fork: platforms (simplatform.h, documentation/fork-platforms-plan.md)
public:
	enum {
		PLATFORMS_CHOSEN = 1,           ///< cards on the map in the "chosen stops" view
		PLATFORMS_TRACKS_COMPACT = 2,   ///< track cards show the next stop only (else next stop and destination)
		PLATFORMS_STANDS_DEST = 4       ///< stand cards show the destination too (else the next stop only)
	};
private:
	vector_tpl<platform_label_t> platform_labels;   ///< saved, savegame 122.18
	uint8 platform_flags;                           ///< saved, savegame 122.18
	uint32 platform_stamp;                          ///< bumped when the platforms must be worked out again
	halt_platforms_t *platform_cache;
public:
	/// the platforms of the stop, worked out again when lines, tiles or names changed
	const vector_tpl<platform_t *> &get_platforms();

	/// the platforms must be worked out again (lines, tiles or numbers changed)
	void platforms_changed() { platform_stamp++; }
	uint32 get_platform_stamp() const { return platform_stamp; }

	uint8 get_platform_flags() const { return platform_flags; }
	void set_platform_flags(uint8 f) { platform_flags = f; }

	vector_tpl<platform_label_t> &access_platform_labels() { return platform_labels; }

	/// sets the number of the platform with that anchor and direction (empty: none); false if there is no such platform
	bool set_platform_number(koord3d anchor, uint8 dir, const char *text);
};

ENUM_BITSET(haltestelle_t::stationtyp)

#endif
