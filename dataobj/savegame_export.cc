/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <zlib.h>

#include "savegame_export.h"

#include "../simconst.h"
#include "../simconvoi.h"
#include "../simdebug.h"
#include "../simfab.h"
#include "../simhalt.h"
#include "../simplatform.h"
#include "../simline.h"
#include "../simunits.h"
#include "../simlinemgmt.h"
#include "../simcity.h"
#include "../simversion.h"
#include "../simworld.h"
#include "../sys/simsys.h"

#include "../bauer/goods_manager.h"
#include "../boden/grund.h"
#include "../boden/wege/weg.h"
#include "../boden/wege/schiene.h"
#include "../obj/signal.h"
#include "../obj/roadsign.h"
#include "../descriptor/roadsign_desc.h"
#include "../descriptor/way_desc.h"
#include "../simdepot.h"
#include "../gui/departure_board.h"
#include "../obj/label.h"
#include "regions.h"
#include "../descriptor/building_desc.h"
#include "../descriptor/goods_desc.h"
#include "../obj/gebaeude.h"
#include "../descriptor/vehicle_desc.h"
#include "../player/finance.h"
#include "../player/simplay.h"
#include "../vehicle/simvehicle.h"

#include "environment.h"
#include "koord.h"
#include "koord3d.h"
#include "schedule.h"
#include "settings.h"
#include "translator.h"

#include "../macros.h"
#include "../utils/simstring.h"
#include "../utils/plainstring.h"

#include "../tpl/inthashtable_tpl.h"
#include "../tpl/minivec_tpl.h"
#include "../tpl/slist_tpl.h"
#include "../tpl/vector_tpl.h"
#include "../tpl/weighted_vector_tpl.h"


/// at most this many direct connections are written per stop, to keep the file bounded
#define EXPORT_MAX_CONNECTIONS_PER_HALT (512)


/**
 * Minimal streaming JSON writer.
 * Tracks a single "a value was just finished" flag; that is enough since every
 * container is itself a value.
 */
class json_writer_t
{
private:
	json_sink_t *sink;
	bool need_comma;
	bool failed;
	/// bytes are gathered here and handed to the sink in large pieces
	char buf[65536];
	size_t len;

	void flush_buf()
	{
		if(  len  &&  !failed  &&  !sink->write( buf, len )  ) {
			failed = true;
		}
		len = 0;
	}

	inline void put( char c )
	{
		if(  len == sizeof(buf)  ) {
			flush_buf();
		}
		buf[len++] = c;
	}

	void put( const char *p, size_t n )
	{
		if(  len + n > sizeof(buf)  ) {
			flush_buf();
			if(  n > sizeof(buf)  ) {
				if(  !failed  &&  !sink->write( p, n )  ) {
					failed = true;
				}
				return;
			}
		}
		memcpy( buf + len, p, n );
		len += n;
	}

	void put( const char *s ) { put( s, strlen( s ) ); }

	void comma()
	{
		if(  need_comma  ) {
			put( ',' );
		}
		need_comma = false;
	}

	/**
	 * Length of the complete, well-formed UTF-8 sequence starting at p, or 0 if
	 * the bytes there are not one (invalid lead byte, missing or wrong continuation).
	 * Names in the game are cut to a fixed byte length, so a string can end in the
	 * middle of a multibyte character; such a tail is dropped, since a JSON file
	 * must be valid UTF-8.
	 */
	static size_t utf8_sequence_length( const unsigned char *p )
	{
		size_t len;
		if(  *p < 0x80  ) {
			return 1;
		}
		else if(  (*p & 0xE0) == 0xC0  &&  *p >= 0xC2  ) {
			len = 2;
		}
		else if(  (*p & 0xF0) == 0xE0  ) {
			len = 3;
		}
		else if(  (*p & 0xF8) == 0xF0  &&  *p <= 0xF4  ) {
			len = 4;
		}
		else {
			return 0;
		}
		for(  size_t i = 1;  i < len;  i++  ) {
			if(  (p[i] & 0xC0) != 0x80  ) {
				return 0;
			}
		}
		return len;
	}

	void raw_string( const char *s )
	{
		put( '"' );
		if(  s  ) {
			for(  const unsigned char *p = (const unsigned char *)s;  *p;  ) {
				switch(  *p  ) {
					case '"':  put( "\\\"" ); p++; break;
					case '\\': put( "\\\\" ); p++; break;
					case '\b': put( "\\b" );  p++; break;
					case '\f': put( "\\f" );  p++; break;
					case '\n': put( "\\n" );  p++; break;
					case '\r': put( "\\r" );  p++; break;
					case '\t': put( "\\t" );  p++; break;
					default:
						if(  *p < 0x20  ||  *p == 0x7F  ) {
							char u[8];
							snprintf( u, sizeof(u), "\\u%04x", (unsigned)*p );
							put( u );
							p++;
						}
						else if(  *p < 0x80  ) {
							put( (char)*p );
							p++;
						}
						else {
							const size_t n = utf8_sequence_length( p );
							if(  n == 0  ) {
								// broken or truncated multibyte character: skip the byte
								p++;
							}
							else {
								put( (const char *)p, n );
								p += n;
							}
						}
						break;
				}
			}
		}
		put( '"' );
	}

public:
	json_writer_t( json_sink_t *s ) : sink(s), need_comma(false), failed(false), len(0) {}

	/// hands what is gathered to the sink; true if every write so far succeeded
	bool finish() { flush_buf(); return !failed; }

	void newline() { put( '\n' ); }

	void start_object() { comma(); put( '{' ); need_comma = false; }
	void end_object()   { put( '}' ); need_comma = true; }
	void start_array()  { comma(); put( '[' ); need_comma = false; }
	void end_array()    { put( ']' ); need_comma = true; }

	void key( const char *k ) { comma(); raw_string( k ); put( ':' ); }

	void value_null()               { comma(); put( "null" ); need_comma = true; }
	void value_bool( bool b )       { comma(); put( b ? "true" : "false" ); need_comma = true; }
	void value_int( sint64 v )
	{
		comma();
		char n[24];
		snprintf( n, sizeof(n), "%lld", (long long)v );
		put( n );
		need_comma = true;
	}
	void value_string( const char *s ) { comma(); raw_string( s ); need_comma = true; }

	void value_double( double d )
	{
		comma();
		// guard against inf/nan, which are not valid JSON
		if(  !(d > -1e300  &&  d < 1e300)  ) {
			put( "null" );
		}
		else {
			char n[64];
			snprintf( n, sizeof(n), "%.2f", d );
			put( n );
		}
		need_comma = true;
	}

	/// money is stored as 1/100 credits
	void value_money( sint64 cents ) { value_double( (double)cents / 100.0 ); }

	void object_key( const char *k )  { key( k ); start_object(); }
	void array_key( const char *k )   { key( k ); start_array(); }

	void kv_null( const char *k )                 { key( k ); value_null(); }
	void kv_bool( const char *k, bool b )         { key( k ); value_bool( b ); }
	void kv_int( const char *k, sint64 v )        { key( k ); value_int( v ); }
	void kv_double( const char *k, double d )     { key( k ); value_double( d ); }
	void kv_money( const char *k, sint64 cents )  { key( k ); value_money( cents ); }

	void kv_string( const char *k, const char *s )
	{
		key( k );
		if(  s  ) {
			value_string( s );
		}
		else {
			value_null();
		}
	}

	void kv_koord( const char *k, const koord &p )
	{
		key( k );
		start_object();
		kv_int( "x", p.x );
		kv_int( "y", p.y );
		end_object();
	}

	void kv_koord3d( const char *k, const koord3d &p )
	{
		key( k );
		start_object();
		kv_int( "x", p.x );
		kv_int( "y", p.y );
		kv_int( "z", p.z );
		end_object();
	}

	void koord3d_value( const koord3d &p )
	{
		start_object();
		kv_int( "x", p.x );
		kv_int( "y", p.y );
		kv_int( "z", p.z );
		end_object();
	}
};


static const char *export_linetype_name( simline_t::linetype lt )
{
	switch(  lt  ) {
		case simline_t::truckline:      return "road";
		case simline_t::trainline:      return "rail";
		case simline_t::shipline:       return "ship";
		case simline_t::airline:        return "air";
		case simline_t::monorailline:   return "monorail";
		case simline_t::tramline:       return "tram";
		case simline_t::maglevline:     return "maglev";
		case simline_t::narrowgaugeline:return "narrowgauge";
		default:                        return "other";
	}
}


static const char *export_convoi_state_name( int state )
{
	switch(  state  ) {
		case convoi_t::INITIAL:                          return "initial";
		case convoi_t::EDIT_SCHEDULE:                    return "edit_schedule";
		case convoi_t::ROUTING_1:                        return "routing";
		case convoi_t::NO_ROUTE:                         return "no_route";
		case convoi_t::DRIVING:                          return "driving";
		case convoi_t::LOADING:                          return "loading";
		case convoi_t::WAITING_FOR_CLEARANCE:            return "waiting_for_clearance";
		case convoi_t::WAITING_FOR_CLEARANCE_ONE_MONTH:  return "waiting_for_clearance_one_month";
		case convoi_t::CAN_START:                        return "can_start";
		case convoi_t::CAN_START_ONE_MONTH:              return "can_start_one_month";
		case convoi_t::SELF_DESTRUCT:                    return "self_destruct";
		case convoi_t::WAITING_FOR_CLEARANCE_TWO_MONTHS: return "waiting_for_clearance_two_months";
		case convoi_t::CAN_START_TWO_MONTHS:             return "can_start_two_months";
		case convoi_t::LEAVING_DEPOT:                    return "leaving_depot";
		case convoi_t::ENTERING_DEPOT:                   return "entering_depot";
		case convoi_t::COUPLED:                          return "coupled";
		case convoi_t::UNCOUPLING:                       return "uncoupling";
		default:                                         return "unknown";
	}
}


static const char *export_ai_type_name( const player_t *player )
{
	switch(  player->get_ai_id()  ) {
		case player_t::AI_GOODS:     return "goods_ai";
		case player_t::AI_PASSENGER: return "passenger_ai";
		case player_t::AI_SCRIPTED:  return "script";
		default:                     return NULL;
	}
}


/**
 * Recomputes the line status the same way simline_t::recalc_status() does,
 * but as a stable name instead of a theme colour.
 */
static const char *export_line_state_name( karte_t *welt, linehandle_t line )
{
	if(  line->get_finance_history( 0, LINE_CONVOIS ) == 0  ) {
		return "no_convoys";
	}
	if(  line->get_finance_history( 0, LINE_PROFIT ) < 0  ) {
		return "loss";
	}
	if(  (line->get_finance_history( 0, LINE_OPERATIONS ) | line->get_finance_history( 1, LINE_OPERATIONS )) == 0  ) {
		return "nothing_moved";
	}
	if(  welt->use_timeline()  ) {
		FOR( vector_tpl<convoihandle_t>, const cnv, line->get_convoys() ) {
			if(  cnv.is_bound()  &&  cnv->has_obsolete_vehicles()  ) {
				return "obsolete";
			}
		}
	}
	return "ok";
}


static const char *board_kind_name( gui_departure_board_view_t::kind_t k )
{
	return k == gui_departure_board_view_t::KIND_TRAINS ? "trains" : k == gui_departure_board_view_t::KIND_OTHERS ? "others" : "freight";
}

static void export_schedule( json_writer_t &w, const schedule_t *schedule, player_t *owner, linehandle_t line, gui_departure_board_view_t::kind_t board_kind )
{
	if(  schedule == NULL  ) {
		w.value_null();
		return;
	}
	karte_ptr_t welt;
	w.start_object();
	w.kv_int( "current_stop", schedule->get_current_stop() );
	// 122.0 has no bidirectional/mirrored schedules
	w.kv_null( "bidirectional" );
	w.kv_null( "mirrored" );
	// fork: standing and overcrowded passengers
	w.kv_bool( "no_standing", schedule->is_no_standing() );
	w.kv_bool( "no_overcrowding", !schedule->allows_overcrowding() );
	// fork: an extra service, never planned (122.24)
	w.kv_bool( "extra", schedule->is_extra() );
	// fork: a rail schedule on the city board, as buses and trams (122.26)
	w.kv_bool( "city_board", schedule->is_city_board() );
	w.array_key( "entries" );
	uint8 entry_nr = 0;
	FOR( minivec_tpl<schedule_entry_t>, const &entry, schedule->entries ) {
		w.start_object();
		w.kv_koord3d( "pos", entry.pos );
		halthandle_t halt = haltestelle_t::get_halt( entry.pos, owner );
		if(  halt.is_bound()  ) {
			w.kv_int( "halt_id", halt.get_id() );
		}
		else {
			w.kv_null( "halt_id" );
		}
		// a depot entry ends a coupled run like a stop the other train skips (next_stop_halt in simconvoi.cc)
		const grund_t *gr = halt.is_bound() ? NULL : welt->lookup( entry.pos );
		w.kv_bool( "depot", gr  &&  gr->get_depot() );
		w.kv_int( "minimum_loading", entry.minimum_loading );
		w.kv_int( "waiting_time", entry.waiting_time_shift );
		w.kv_int( "waiting_time_minutes", entry.waiting_time );
		w.kv_int( "departure_interval", entry.departure_interval );
		w.kv_int( "departure_offset", entry.departure_offset );
		w.array_key( "departure_offsets" );
		{
			uint16 offsets[schedule_entry_t::MAX_EXTRA_OFFSETS + 1];
			const uint8 n = entry.get_departure_offsets( offsets );
			for(  uint8 k=0;  k<n;  k++  ) {
				w.value_int( offsets[k] );
			}
		}
		w.end_array();
		// fork: minutes a convoy may still leave after its slot, null = half the gap to the next slot
		if(  entry.has_departure_window()  ) {
			w.kv_int( "departure_window", entry.departure_window );
		}
		else {
			w.kv_null( "departure_window" );
		}
		w.kv_int( "stop_type", entry.stop_type );
		// fork, coupling: a train of this schedule joins a train of that line here
		if(  entry.has_coupling()  ) {
			w.kv_int( "couple_line_id", entry.couple_line_id );
		}
		else {
			w.kv_null( "couple_line_id" );
		}
		w.kv_int( "couple_max_wait", entry.couple_max_wait );
		// fork, through trains (122.24): the planner sees no ride across this entry; the stop passed after it
		w.kv_bool( "change_point", entry.is_change_point() );
		if(  entry.has_passes()  ) {
			const halthandle_t passed = haltestelle_t::get_halt( entry.passes, owner );
			w.kv_koord3d( "passes", entry.passes );
			if(  passed.is_bound()  ) {
				w.kv_int( "passes_halt_id", passed.get_id() );
			}
			else {
				w.kv_null( "passes_halt_id" );
			}
		}
		else {
			w.kv_null( "passes" );
			w.kv_null( "passes_halt_id" );
		}
		// fork, platforms: the number of the track or stand it stops at (null: none, or the platform has no number)
		{
			const char *number = NULL;
			if(  halt.is_bound()  ) {
				const vector_tpl<platform_t *> &list = halt->get_platforms();
				const sint32 pi = platforms_t::find_schedule_platform( list, schedule, entry_nr, line );
				if(  pi >= 0  &&  list[pi]->number[0]  ) {
					number = list[pi]->number;
				}
			}
			if(  number  ) {
				w.kv_string( "platform", number );
			}
			else {
				w.kv_null( "platform" );
			}
		}
		// fork: departure board texts, what this stop sets and what departures from it show
		static const char *const board_keys[schedule_entry_t::MAX_BOARD_TEXTS] = { "line", "destination" };
		w.object_key( "board" );
		for(  uint8 k = 0;  k < schedule_entry_t::MAX_BOARD_TEXTS;  k++  ) {
			char key[32];
			sprintf( key, "%s_mode", board_keys[k] );
			w.kv_string( key, entry.is_board_none( k ) ? "none" : entry.is_board_auto( k ) ? "auto" : entry.has_board_text( k ) ? "text" : "inherit" );
			if(  entry.has_board_text( k )  ) {
				w.kv_string( board_keys[k], entry.board_text[k].c_str() );
			}
			else {
				w.kv_null( board_keys[k] );
			}
			sprintf( key, "%s_shown", board_keys[k] );
			const char *shown = schedule->get_board_text( entry_nr, k );
			if(  shown  ) {
				w.kv_string( key, shown );
			}
			else {
				w.kv_null( key );
			}
		}
		// what the stop's board shows for departures from here (departs: false when its board lists none from this
		// entry: it does not load here, goes on to another track of the stop first, or runs to a siding)
		{
			gui_departure_board_view_t::stream_texts_t t;
			const bool departs = halt.is_bound()  &&  board_kind != gui_departure_board_view_t::KIND_FREIGHT
				&&  gui_departure_board_view_t::is_departure_entry( schedule, entry_nr, owner, halt )
				&&  gui_departure_board_view_t::get_stream_texts( schedule, entry_nr, owner, line, halt, board_kind, t );
			w.kv_bool( "departs", departs );
			if(  departs  ) {
				w.kv_string( "number", t.line_number );
				w.kv_string( "category", t.category );
				w.kv_string( "to", t.destination );
				w.kv_int( "to_halt_id", t.dest_halt.is_bound() ? t.dest_halt.get_id() : 0 );
				w.kv_string( "via", t.via );
			}
		}
		w.end_object();
		// fork, departure board: minutes from being ready to leave the last entry with a timetable before this one
		// (anchor) to being ready to leave here, learned by the line's trains or estimated (simline_t::estimate_run_times)
		if(  line.is_bound()  &&  !entry.has_timetable()  &&  welt->has_calendar()  ) {
			const uint8 anchor = line->get_timetable_anchor( entry_nr );
			if(  anchor != 255  ) {
				const uint8 stretch = (entry_nr + schedule->get_count() - anchor) % schedule->get_count();
				sint64 run[256];
				line->estimate_run_times( schedule, anchor, stretch, run );
				sint64 learned;
				w.object_key( "run_time" );
				w.kv_int( "anchor", anchor );
				w.kv_int( "minutes", run[stretch] );
				w.kv_bool( "learned", line->get_run_time( anchor, entry_nr, learned ) );
				w.end_object();
			}
			else {
				w.kv_null( "run_time" );
			}
		}
		else {
			w.kv_null( "run_time" );
		}
		w.end_object();
		entry_nr++;
	}
	w.end_array();
	w.end_object();
}


/// the game's date and clock (meta.date; the live viewer's answers carry it too)
static void export_date( json_writer_t &w, karte_t *welt )
{
	w.object_key( "date" );
	w.kv_int( "year", welt->get_last_year() );
	w.kv_int( "month", welt->get_last_month() + 1 );
	w.kv_int( "ticks", welt->get_ticks() );
	w.kv_int( "absolute_month", welt->get_current_month() );
	if(  welt->has_calendar()  ) {
		// world calendar date (fork): what the status bar clock shows
		const karte_t::calendar_date_t date = welt->get_calendar_date( welt->get_calendar_minutes() );
		w.object_key( "calendar" );
		w.kv_int( "year", date.year );
		w.kv_int( "month", date.month + 1 );
		w.kv_int( "day", date.day );
		w.kv_int( "weekday", date.weekday + 1 );
		w.kv_int( "hour", date.hour );
		w.kv_int( "minute", date.minute );
		// calendar minutes since the game's start: the board times of the stops' boards count the same way
		w.kv_int( "minutes", welt->get_calendar_minutes() );
		w.end_object();
	}
	w.end_object();
}


static void export_meta( json_writer_t &w, karte_t *welt, const char *save_name )
{
	w.object_key( "meta" );
	w.kv_string( "save_file", save_name );
	w.kv_string( "game_version", SAVEGAME_VER_NR );
	w.kv_string( "program_version", VERSION_NUMBER );

	// strip the trailing slash the pakset directory name carries
	char pakset[256];
	tstrncpy( pakset, env_t::objfilename.c_str(), lengthof( pakset ) );
	size_t const plen = strlen( pakset );
	if(  plen > 0  &&  pakset[plen-1] == '/'  ) {
		pakset[plen-1] = 0;
	}
	w.kv_string( "pakset", pakset );

	char stamp[32];
	time_t const now = time( NULL );
	struct tm utc;
#ifdef _WIN32
	gmtime_s( &utc, &now );
#else
	gmtime_r( &now, &utc );
#endif
	strftime( stamp, lengthof( stamp ), "%Y-%m-%dT%H:%M:%SZ", &utc );
	w.kv_string( "exported_at", stamp );

	w.object_key( "map" );
	w.kv_int( "width", welt->get_size().x );
	w.kv_int( "height", welt->get_size().y );
	w.end_object();

	export_date( w, welt );

	int player_count = 0;
	for(  int i = 0;  i < MAX_PLAYER_COUNT;  i++  ) {
		if(  welt->get_player( i ) != NULL  ) {
			player_count++;
		}
	}
	w.kv_int( "player_count", player_count );
	w.end_object();
}


static void export_settings( json_writer_t &w, karte_t *welt )
{
	settings_t const &s = welt->get_settings();

	w.object_key( "settings" );
	w.kv_int( "starting_year", s.get_starting_year() );
	w.kv_int( "starting_month", s.get_starting_month() );
	w.kv_int( "bits_per_month", s.get_bits_per_month() );
	w.kv_int( "minutes_per_month", s.get_minutes_per_month() );
	w.kv_bool( "calendar_seasons", s.get_calendar_seasons() );
	w.kv_int( "passing_hold_minutes", s.get_passing_hold_minutes() );
	w.kv_int( "passing_hold_max_minutes", s.get_passing_hold_max_minutes() );
	w.kv_int( "block_yield_minutes", s.get_block_yield_minutes() );
	w.kv_int( "use_timeline", s.get_use_timeline() );
	w.kv_bool( "freeplay", s.is_freeplay() );
	w.kv_money( "starting_money", s.get_starting_money( s.get_starting_year() ) );
	w.kv_int( "pay_for_total_distance", s.get_pay_for_total_distance_mode() );
	w.kv_int( "factory_worker_percentage", s.get_factory_worker_percentage() );
	w.kv_int( "factory_worker_radius", s.get_factory_worker_radius() );
	w.kv_int( "tourist_percentage", s.get_tourist_percentage() );
	w.kv_int( "passenger_factor", s.get_passenger_factor() );
	// the factor the towns use, with its fraction (passenger_factor is it rounded, as a stock save holds it)
	w.kv_double( "passenger_factor_exact", s.get_passenger_factor_16() / 16.0 );
	// how strongly passengers prefer near destinations: the factor in use this year and the year table
	w.kv_int( "locality_factor", koord::locality_factor );
	w.array_key( "locality_factor_table" );
	for(  int i = 0;  i < 10;  i++  ) {
		// as get_locality_factor(): a year 0 after the first entry ends the table
		if(  i > 0  &&  s.get_locality_factor_year( i ) == 0  ) {
			break;
		}
		w.start_object();
		w.kv_int( "year", s.get_locality_factor_year( i ) );
		w.kv_int( "factor", s.get_locality_factor_value( i ) );
		w.end_object();
	}
	w.end_array();
	w.kv_int( "passenger_multiplier", s.get_passenger_multiplier() );
	w.kv_int( "mail_multiplier", s.get_mail_multiplier() );
	w.kv_int( "goods_multiplier", s.get_goods_multiplier() );
	w.kv_int( "electricity_multiplier", s.get_electricity_multiplier() );
	w.kv_int( "max_route_steps", s.get_max_route_steps() );
	w.kv_int( "max_choose_route_steps", s.get_max_choose_route_steps() );
	w.kv_int( "max_transfers", s.get_max_transfers() );
	w.kv_int( "max_hops", s.get_max_hops() );
	w.kv_int( "traffic_level", s.get_traffic_level() );
	w.kv_bool( "separate_halt_capacities", s.is_separate_halt_capacities() );
	w.kv_bool( "avoid_overcrowding", s.is_avoid_overcrowding() );
	w.kv_bool( "no_routing_over_overcrowding", s.is_no_routing_over_overcrowding() );
	w.kv_int( "station_coverage", s.get_station_coverage() );
	w.kv_int( "station_far_reach", s.get_station_far_reach() );
	w.kv_int( "walk_link_distance", s.get_walk_link_distance() );
	w.kv_int( "region_share", s.get_region_share() );
	w.kv_bool( "allow_buying_obsolete_vehicles", s.get_allow_buying_obsolete_vehicles() );
	w.kv_int( "just_in_time", s.get_just_in_time() );
	w.kv_int( "industry_increase_every", s.get_industry_increase_every() );
	w.kv_int( "minimum_city_distance", s.get_minimum_city_distance() );
	w.kv_int( "groundwater", s.get_groundwater() );
	w.kv_int( "way_toll_runningcost_percentage", s.get_way_toll_runningcost_percentage() );
	w.kv_int( "way_toll_waycost_percentage", s.get_way_toll_waycost_percentage() );
	w.kv_int( "bonus_basefactor", s.get_bonus_basefactor() );
	w.kv_money( "maintenance_building", s.maint_building );
	w.kv_bool( "numbered_stations", s.get_numbered_stations() );
	w.kv_bool( "station_name_on_first_tile", s.get_station_name_on_first_tile() );
	w.kv_bool( "beginner_mode", s.get_beginner_mode() );
	w.kv_int( "beginner_price_factor", s.get_beginner_price_factor() );
	w.kv_int( "city_count", s.get_city_count() );
	w.kv_int( "factory_count", s.get_factory_count() );
	w.kv_int( "tourist_attractions", s.get_tourist_attractions() );
	w.kv_int( "mean_citizen_count", s.get_mean_citizen_count() );
	w.kv_int( "crossconnect_factor", s.get_crossconnect_factor() );
	w.kv_int( "factory_maximum_intransit_percentage", s.get_factory_maximum_intransit_percentage() );
	w.kv_bool( "factory_enforce_demand", s.get_factory_enforce_demand() );
	w.kv_int( "pak_diagonal_multiplier", s.get_pak_diagonal_multiplier() );
	w.kv_int( "way_height_clearance", s.get_way_height_clearance() );
	w.kv_int( "used_vehicle_reduction", s.get_used_vehicle_reduction() );
	w.kv_int( "stadtauto_duration", s.get_stadtauto_duration() );
	w.kv_bool( "with_private_paks", s.get_with_private_paks() );
	w.kv_int( "rotation", s.get_rotation() );
	w.kv_money( "cst_multiply_dock", s.cst_multiply_dock );
	w.kv_money( "cst_multiply_station", s.cst_multiply_station );
	w.kv_money( "cst_multiply_roadstop", s.cst_multiply_roadstop );
	w.kv_money( "cst_multiply_airterminal", s.cst_multiply_airterminal );
	w.kv_money( "cst_multiply_post", s.cst_multiply_post );
	w.kv_money( "cst_multiply_headquarter", s.cst_multiply_headquarter );
	w.kv_money( "cst_depot_rail", s.cst_depot_rail );
	w.kv_money( "cst_depot_road", s.cst_depot_road );
	w.kv_money( "cst_depot_ship", s.cst_depot_ship );
	w.kv_money( "cst_depot_air", s.cst_depot_air );
	w.kv_money( "cst_buy_land", s.cst_buy_land );
	w.kv_money( "cst_alter_land", s.cst_alter_land );
	w.kv_money( "cst_set_slope", s.cst_set_slope );
	w.kv_money( "cst_found_city", s.cst_found_city );
	w.kv_money( "cst_multiply_found_industry", s.cst_multiply_found_industry );
	w.kv_money( "cst_remove_tree", s.cst_remove_tree );
	w.kv_money( "cst_multiply_remove_haus", s.cst_multiply_remove_haus );
	w.kv_money( "cst_transformer", s.cst_transformer );
	w.kv_money( "cst_maintain_transformer", s.cst_maintain_transformer );
	w.kv_string( "language", env_t::language_iso );
	w.end_object();
}


static void export_goods( json_writer_t &w )
{
	w.array_key( "goods" );
	for(  uint8 i = 0;  i < goods_manager_t::get_count();  i++  ) {
		const goods_desc_t *ware = goods_manager_t::get_info( i );
		if(  ware == NULL  ) {
			continue;
		}
		w.newline();
		w.start_object();
		w.kv_int( "index", ware->get_index() );
		w.kv_string( "name", ware->get_name() );
		w.kv_int( "catg", ware->get_catg() );
		w.kv_int( "catg_index", ware->get_catg_index() );
		// special freight (catg 0) has one category per good; the game shows the good's name for it
		const char *catg_name = ware->get_catg() == 0 ? ware->get_name() : ware->get_catg_name();
		w.kv_string( "catg_name", catg_name );
		// names as the game shows them in its current language (the keys above stay the pak ids)
		w.kv_string( "label", translator::translate( ware->get_name() ) );
		w.kv_string( "catg_label", translator::translate( catg_name ) );
		w.kv_int( "speed_bonus", ware->get_speed_bonus() );
		w.kv_int( "weight_per_unit", ware->get_weight_per_unit() );
		w.kv_int( "value", ware->get_value() );
		w.end_object();
	}
	w.end_array();
}


static void export_players( json_writer_t &w, karte_t *welt )
{
	// count convoys and halts per player first
	sint32 convoy_count[MAX_PLAYER_COUNT];
	sint32 halt_count[MAX_PLAYER_COUNT];
	for(  int i = 0;  i < MAX_PLAYER_COUNT;  i++  ) {
		convoy_count[i] = 0;
		halt_count[i] = 0;
	}
	FOR( vector_tpl<convoihandle_t>, const cnv, welt->convoys() ) {
		if(  cnv.is_bound()  &&  cnv->get_owner()  ) {
			const sint8 nr = cnv->get_owner()->get_player_nr();
			if(  nr >= 0  &&  nr < MAX_PLAYER_COUNT  ) {
				convoy_count[nr]++;
			}
		}
	}
	FOR( vector_tpl<halthandle_t>, const halt, haltestelle_t::get_alle_haltestellen() ) {
		if(  halt.is_bound()  &&  halt->get_owner()  ) {
			const sint8 nr = halt->get_owner()->get_player_nr();
			if(  nr >= 0  &&  nr < MAX_PLAYER_COUNT  ) {
				halt_count[nr]++;
			}
		}
	}

	w.array_key( "players" );
	for(  int i = 0;  i < MAX_PLAYER_COUNT;  i++  ) {
		player_t *player = welt->get_player( i );
		if(  player == NULL  ) {
			continue;
		}
		w.newline();
		w.start_object();
		w.kv_int( "id", i );
		w.kv_string( "name", player->get_name() );
		w.kv_bool( "is_human", player->get_ai_id() == player_t::HUMAN );
		w.kv_string( "ai_type", export_ai_type_name( player ) );
		w.kv_bool( "active", player->is_active() );
		w.kv_bool( "locked", player->is_locked() );
		w.kv_int( "color1", player->get_player_color1() );
		w.kv_int( "color2", player->get_player_color2() );

		finance_t *finance = player->get_finance();
		if(  finance  ) {
			w.kv_money( "cash", finance->get_account_balance() );
			w.kv_money( "net_wealth", finance->get_netwealth() );
			w.object_key( "finance" );
			w.kv_money( "revenue_this_month", finance->get_history_veh_month( TT_ALL, 0, ATV_REVENUE ) );
			w.kv_money( "profit_this_month", finance->get_history_veh_month( TT_ALL, 0, ATV_PROFIT ) );
			w.kv_money( "operating_profit_this_month", finance->get_history_veh_month( TT_ALL, 0, ATV_OPERATING_PROFIT ) );
			w.kv_money( "revenue_last_year", finance->get_history_veh_year( TT_ALL, 1, ATV_REVENUE ) );
			w.kv_money( "profit_last_year", finance->get_history_veh_year( TT_ALL, 1, ATV_PROFIT ) );
			w.kv_money( "maintenance", finance->get_maintenance( TT_ALL ) );
			w.kv_money( "assets", finance->get_history_veh_month( TT_ALL, 0, ATV_NON_FINANCIAL_ASSETS ) );
			w.kv_int( "transported_this_month", finance->get_history_veh_month( TT_ALL, 0, ATV_TRANSPORTED ) );
			w.end_object();
		}
		else {
			w.kv_null( "cash" );
			w.kv_null( "net_wealth" );
			w.kv_null( "finance" );
		}

		const koord hq = player->get_headquarter_pos();
		if(  hq == koord::invalid  ) {
			w.kv_null( "headquarters" );
		}
		else {
			w.kv_koord( "headquarters", hq );
		}

		w.kv_int( "convoy_count", convoy_count[i] );
		w.kv_int( "line_count", player->simlinemgmt.get_line_count() );
		w.kv_int( "halt_count", halt_count[i] );
		w.end_object();
	}
	w.end_array();
}


static void export_line( json_writer_t &w, karte_t *welt, linehandle_t line )
{
	if(  !line.is_bound()  ) {
		return;
	}
	player_t *player = line->get_owner();
	const int i = player ? player->get_player_nr() : 0;
	w.newline();
	w.start_object();
	w.kv_int( "id", line.get_id() );
	w.kv_string( "name", line->get_name() );
	w.kv_int( "owner_id", i );
	w.kv_string( "type", export_linetype_name( line->get_linetype() ) );
	w.kv_string( "state", export_line_state_name( welt, line ) );
	w.kv_bool( "withdraw", line->get_withdraw() );
	w.kv_bool( "hold_marker", line->get_hold_marker() );

	w.array_key( "goods_categories" );
	FOR( minivec_tpl<uint8>, const catg, line->get_goods_catg_index() ) {
		w.value_int( catg );
	}
	w.end_array();

	w.array_key( "convoy_ids" );
	FOR( vector_tpl<convoihandle_t>, const cnv, line->get_convoys() ) {
		if(  cnv.is_bound()  ) {
			w.value_int( cnv.get_id() );
		}
	}
	w.end_array();

	w.kv_string( "board_kind", board_kind_name( gui_departure_board_view_t::get_kind( line ) ) );
	w.key( "schedule" );
	export_schedule( w, line->get_schedule(), player, line, gui_departure_board_view_t::get_kind( line ) );

	w.object_key( "stats" );
	static const char *const line_stat_key[MAX_LINE_COST] = {
		"capacity", "transported", "convoys", "revenue",
		"operations", "profit", "distance", "maxspeed", "waytoll"
	};
	static const bool line_stat_money[MAX_LINE_COST] = {
		false, false, false, true, true, true, false, false, true
	};
	for(  int cost = 0;  cost < MAX_LINE_COST;  cost++  ) {
		w.array_key( line_stat_key[cost] );
		for(  int month = 0;  month < MAX_MONTHS;  month++  ) {
			if(  line_stat_money[cost]  ) {
				w.value_money( line->get_finance_history( month, cost ) );
			}
			else {
				w.value_int( line->get_finance_history( month, cost ) );
			}
		}
		w.end_array();
	}
	w.end_object();

	w.end_object();
}


/// the lines of every player, in the order the export writes them
static void collect_lines( karte_t *welt, vector_tpl<linehandle_t> &out )
{
	for(  int i = 0;  i < MAX_PLAYER_COUNT;  i++  ) {
		player_t *player = welt->get_player( i );
		if(  player == NULL  ) {
			continue;
		}
		vector_tpl<linehandle_t> lines;
		player->simlinemgmt.get_lines( simline_t::line, &lines );
		FOR( vector_tpl<linehandle_t>, const line, lines ) {
			out.append( line );
		}
	}
}


// halt id -> ids of the lines whose schedule stops there.
// registered_lines on a halt only knows lines that have convoys (simline_t::finish_rd),
// so lines without convoys would otherwise be missing from the stop side.
// vector_tpl cannot be copied, so the table holds pointers; free_schedule_lines() releases them
typedef inthashtable_tpl<uint16, vector_tpl<uint16>*> halt_lines_map_t;

static void collect_schedule_lines( karte_t *welt, halt_lines_map_t &halt_lines )
{
	for(  int i = 0;  i < MAX_PLAYER_COUNT;  i++  ) {
		player_t *player = welt->get_player( i );
		if(  player == NULL  ) {
			continue;
		}
		vector_tpl<linehandle_t> lines;
		player->simlinemgmt.get_lines( simline_t::line, &lines );
		FOR( vector_tpl<linehandle_t>, const line, lines ) {
			if(  !line.is_bound()  ||  line->get_schedule() == NULL  ) {
				continue;
			}
			FOR( minivec_tpl<schedule_entry_t>, const &entry, line->get_schedule()->entries ) {
				halthandle_t halt = haltestelle_t::get_halt( entry.pos, player );
				if(  !halt.is_bound()  ) {
					continue;
				}
				vector_tpl<uint16> *ids = halt_lines.get( halt.get_id() );
				if(  ids == NULL  ) {
					ids = new vector_tpl<uint16>();
					halt_lines.put( halt.get_id(), ids );
				}
				ids->append_unique( line.get_id() );
			}
		}
	}
}


static void free_schedule_lines( halt_lines_map_t &halt_lines )
{
	FOR( halt_lines_map_t, const &entry, halt_lines ) {
		delete entry.value;
	}
	halt_lines.clear();
}


/**
 * fork: the stop's departure boards (passenger trains, other passenger vehicles) as they stand in the save: the rows
 * the board shows, with the train and its delay, the line number, destination, vias and the track. Times are calendar
 * minutes since the game's start (meta.date.calendar.minutes is now).
 */
static void export_stop_boards( json_writer_t &w, halthandle_t halt )
{
	static gui_departure_board_view_t *board = NULL;
	if(  board == NULL  ) {
		board = new gui_departure_board_view_t();
	}
	const uint8 kinds = gui_departure_board_view_t::get_kinds_at( halt );
	w.object_key( "boards" );
	for(  int k = gui_departure_board_view_t::KIND_TRAINS;  k <= gui_departure_board_view_t::KIND_OTHERS;  k++  ) {
		if(  (kinds & (1 << k)) == 0  ) {
			continue;
		}
		board->set_kind( (gui_departure_board_view_t::kind_t)k );
		board->set_halt( halt );   // rebuilds
		w.array_key( board_kind_name( (gui_departure_board_view_t::kind_t)k ) );
		for(  uint32 i = 0;  i < board->get_row_count();  i++  ) {
			const gui_departure_board_view_t::row_t &r0 = board->get_row( i );
			const gui_departure_board_view_t::row_t *alt = board->get_alt_row( r0 );
			for(  int a = 0;  a < (alt ? 2 : 1);  a++  ) {
				const gui_departure_board_view_t::row_t &r = a ? *alt : r0;
				uint8 entry;
				const char *number, *dest, *via;
				board->get_row_texts( r, entry, number, dest, via );
				w.newline();
				w.start_object();
				w.kv_int( "row", i );
				if(  a  ) {
					w.kv_bool( "coupled", true );
				}
				if(  r.scheduled >= 0  ) {
					w.kv_int( "slot", r.scheduled );
				}
				else {
					w.kv_null( "slot" );
				}
				w.kv_int( "expected", r.expected );
				w.kv_int( "delay", r.delay );
				w.kv_bool( "booked", r.booked );
				w.kv_int( "convoy_id", r.cnv.is_bound() ? r.cnv.get_id() : 0 );
				w.kv_string( "train", r.train );
				w.kv_int( "line_id", r.line.is_bound() ? r.line.get_id() : 0 );
				w.kv_int( "entry", entry );
				w.kv_string( "number", number );
				w.kv_string( "to", dest );
				w.kv_string( "via", via );
				w.kv_string( "platform", r.platform_number );
				w.kv_string( "planned_platform", r.planned_number );
				w.kv_string( "platform_state", r.pstate == gui_departure_board_view_t::PLATFORM_CONFIRMED ? "confirmed" : r.pstate == gui_departure_board_view_t::PLATFORM_CHANGED ? "changed" : "planned" );
				w.end_object();
			}
		}
		w.end_array();
	}
	w.end_object();
}


static void export_stop( json_writer_t &w, halthandle_t halt, const halt_lines_map_t &halt_lines )
{
	if(  !halt.is_bound()  ) {
		return;
	}
	const uint8 max_catg = goods_manager_t::get_max_catg_index();
	w.newline();
	w.start_object();
	w.kv_int( "id", halt.get_id() );
	w.kv_string( "name", halt->get_name() );
	if(  halt->get_owner()  ) {
		w.kv_int( "owner_id", halt->get_owner()->get_player_nr() );
	}
	else {
		w.kv_null( "owner_id" );
	}
	w.kv_koord3d( "pos", halt->get_basis_pos3d() );

	w.array_key( "tiles" );
	FOR( slist_tpl<haltestelle_t::tile_t>, const &tile, halt->get_tiles() ) {
		if(  tile.grund  ) {
			w.koord3d_value( tile.grund->get_pos() );
		}
	}
	w.end_array();

	const haltestelle_t::stationtyp st = halt->get_station_type();
	w.array_key( "station_types" );
	if(  st & haltestelle_t::railstation  )     { w.value_string( "rail" ); }
	if(  st & haltestelle_t::busstop  )         { w.value_string( "bus" ); }
	if(  st & haltestelle_t::loadingbay  )      { w.value_string( "truck" ); }
	if(  st & haltestelle_t::dock  )            { w.value_string( "ship" ); }
	if(  st & haltestelle_t::airstop  )         { w.value_string( "air" ); }
	if(  st & haltestelle_t::monorailstop  )    { w.value_string( "monorail" ); }
	if(  st & haltestelle_t::tramstop  )        { w.value_string( "tram" ); }
	if(  st & haltestelle_t::maglevstop  )      { w.value_string( "maglev" ); }
	if(  st & haltestelle_t::narrowgaugestop  ) { w.value_string( "narrowgauge" ); }
	w.end_array();

	// every building of the stop as its pak object, also those that add nothing to station_types or capacity
	// (a road stop whose object enables neither passengers nor mail counts as "truck" above, though buses stop there)
	w.array_key( "buildings" );
	FOR( slist_tpl<haltestelle_t::tile_t>, const &tile, halt->get_tiles() ) {
		const gebaeude_t *gb = tile.grund ? tile.grund->find<gebaeude_t>() : NULL;
		const building_desc_t *desc = gb ? gb->get_tile()->get_desc() : NULL;
		if(  !desc  ) {
			continue;
		}
		w.newline();
		w.start_object();
		w.kv_koord3d( "pos", tile.grund->get_pos() );
		w.kv_string( "name", desc->get_name() );
		const building_desc_t::btype bt = desc->get_type();
		w.kv_string( "type", bt==building_desc_t::generic_stop ? "stop" : bt==building_desc_t::generic_extension ? "extension" :
			bt==building_desc_t::dock  ||  bt==building_desc_t::flat_dock ? "dock" : bt==building_desc_t::depot ? "depot" : "other" );
		const char *wt = NULL;
		if(  bt==building_desc_t::generic_stop  ||  bt==building_desc_t::generic_extension  ||  bt==building_desc_t::depot  ) {
			switch(  desc->get_extra()  ) {
				case road_wt:        wt = "road";        break;
				case track_wt:       wt = "rail";        break;
				case tram_wt:        wt = "tram";        break;
				case water_wt:       wt = "water";       break;
				case air_wt:         wt = "air";         break;
				case monorail_wt:    wt = "monorail";    break;
				case maglev_wt:      wt = "maglev";      break;
				case narrowgauge_wt: wt = "narrowgauge"; break;
				default: ;
			}
		}
		else if(  bt==building_desc_t::dock  ||  bt==building_desc_t::flat_dock  ) {
			wt = "water";
		}
		if(  wt  ) {
			w.kv_string( "waytype", wt );
		}
		else {
			w.kv_null( "waytype" );
		}
		w.kv_int( "capacity", desc->get_capacity() );
		w.object_key( "enabled" );
		w.kv_bool( "passengers", (desc->get_enabled() & 1)!=0 );
		w.kv_bool( "mail", (desc->get_enabled() & 2)!=0 );
		w.kv_bool( "goods", (desc->get_enabled() & 4)!=0 );
		w.end_object();
		w.kv_bool( "on_tram_and_road", tile.grund->has_two_ways() );
		w.end_object();
	}
	w.end_array();

	w.object_key( "enabled" );
	w.kv_bool( "passengers", halt->get_pax_enabled() );
	w.kv_bool( "mail", halt->get_mail_enabled() );
	w.kv_bool( "goods", halt->get_ware_enabled() );
	w.end_object();

	w.object_key( "capacity" );
	w.kv_int( "passengers", halt->get_capacity( 0 ) );
	w.kv_int( "mail", halt->get_capacity( 1 ) );
	w.kv_int( "goods", halt->get_capacity( 2 ) );
	w.end_object();

	sint64 waiting_pax = 0;
	sint64 waiting_mail = 0;
	sint64 waiting_goods = 0;
	sint64 waiting_missed = 0;
	w.array_key( "waiting" );
	for(  uint8 i = 0;  i < goods_manager_t::get_count();  i++  ) {
		const goods_desc_t *ware = goods_manager_t::get_info( i );
		if(  ware == NULL  ||  ware == goods_manager_t::none  ) {
			continue;
		}
		const uint32 amount = halt->get_ware_summe( ware );
		if(  amount == 0  ) {
			continue;
		}
		if(  ware->get_catg_index() == goods_manager_t::INDEX_PAS  ) {
			waiting_pax += amount;
		}
		else if(  ware->get_catg_index() == goods_manager_t::INDEX_MAIL  ) {
			waiting_mail += amount;
		}
		else {
			waiting_goods += amount;
		}
		w.start_object();
		w.kv_int( "goods_index", ware->get_index() );
		w.kv_string( "goods_name", ware->get_name() );
		w.kv_int( "catg_index", ware->get_catg_index() );
		w.kv_int( "amount", amount );
		// fork: waiting after a full vehicle left without them, may board overcrowded
		const uint32 missed = halt->get_ware_summe_missed( ware );
		waiting_missed += missed;
		w.kv_int( "missed", missed );
		w.end_object();
	}
	w.end_array();

	w.object_key( "waiting_total" );
	w.kv_int( "passengers", waiting_pax );
	w.kv_int( "mail", waiting_mail );
	w.kv_int( "goods", waiting_goods );
	w.kv_int( "missed", waiting_missed );
	w.end_object();

	w.object_key( "pax" );
	w.kv_int( "happy", halt->get_pax_happy() );
	w.kv_int( "unhappy", halt->get_pax_unhappy() );
	w.kv_int( "no_route", halt->get_pax_no_route() );
	w.end_object();

	vector_tpl<uint16> line_ids;
	FOR( vector_tpl<linehandle_t>, const line, halt->registered_lines ) {
		if(  line.is_bound()  ) {
			line_ids.append_unique( line.get_id() );
		}
	}
	if(  const vector_tpl<uint16> *scheduled = halt_lines.get( halt.get_id() )  ) {
		FOR( vector_tpl<uint16>, const id, *scheduled ) {
			line_ids.append_unique( id );
		}
	}
	w.array_key( "line_ids" );
	FOR( vector_tpl<uint16>, const id, line_ids ) {
		w.value_int( id );
	}
	w.end_array();

	// fork, platforms: tracks and stands with their numbers and the lines that board there by next stop
	static const char *const kind_names[] = { "track", "stand", "other" };
	static const char *const dir_names[] = { "", "N", "E", "", "S", "", "", "", "W" };
	w.kv_int( "platform_flags", halt->get_platform_flags() );
	w.array_key( "platforms" );
	FOR( vector_tpl<platform_t *>, const p, halt->get_platforms() ) {
		w.start_object();
		w.kv_string( "kind", kind_names[p->kind] );
		if(  p->number[0]  ) {
			w.kv_string( "number", p->number );
		}
		else {
			w.kv_null( "number" );
		}
		if(  p->dir  ) {
			w.kv_string( "direction", dir_names[p->dir] );
		}
		else {
			w.kv_null( "direction" );
		}
		w.kv_bool( "dead_end", p->dead_end );
		w.array_key( "tiles" );
		FOR( vector_tpl<koord3d>, const &k, p->tiles ) {
			w.start_object();
			w.kv_int( "x", k.x );
			w.kv_int( "y", k.y );
			w.kv_int( "z", k.z );
			w.end_object();
		}
		w.end_array();
		w.array_key( "groups" );
		FOR( vector_tpl<platform_group_t *>, const g, p->groups ) {
			w.start_object();
			w.kv_int( "next_halt_id", g->next.is_bound() ? g->next.get_id() : 0 );
			w.kv_string( "next_name", g->next_name );
			w.kv_int( "heading_halt_id", g->heading.is_bound() ? g->heading.get_id() : 0 );
			w.kv_string( "heading_name", g->heading_name );
			w.kv_string( "out", g->out ? dir_names[g->out] : "" );
			w.kv_bool( "name_shown", g->name_shown );
			w.array_key( "lines" );
			FOR( vector_tpl<platform_member_t>, const &m, g->members ) {
				w.start_object();
				w.kv_int( "line_id", m.line.is_bound() ? m.line.get_id() : 0 );
				w.kv_int( "entry", m.entry );
				w.kv_string( "number", m.number );
				w.kv_string( "destination", m.destination );
				w.end_object();
			}
			w.end_array();
			w.end_object();
		}
		w.end_array();
		w.array_key( "arrivals" );
		FOR( vector_tpl<platform_member_t>, const &m, p->arrivals ) {
			w.start_object();
			w.kv_int( "line_id", m.line.is_bound() ? m.line.get_id() : 0 );
			w.kv_string( "number", m.number );
			w.end_object();
		}
		w.end_array();
		w.end_object();
	}
	w.end_array();

	w.array_key( "convoy_ids" );
	FOR( vector_tpl<convoihandle_t>, const cnv, halt->registered_convoys ) {
		if(  cnv.is_bound()  ) {
			w.value_int( cnv.get_id() );
		}
	}
	w.end_array();

	export_stop_boards( w, halt );

	uint32 written_connections = 0;
	w.array_key( "connections" );
	for(  uint8 catg = 0;  catg < max_catg;  catg++  ) {
		FOR( vector_tpl<haltestelle_t::connection_t>, const &conn, halt->get_connections( catg ) ) {
			if(  written_connections >= EXPORT_MAX_CONNECTIONS_PER_HALT  ) {
				break;
			}
			if(  !conn.halt.is_bound()  ) {
				continue;
			}
			w.start_object();
			w.kv_int( "halt_id", conn.halt.get_id() );
			w.kv_int( "catg_index", catg );
			w.kv_int( "weight", conn.weight );
			w.kv_bool( "is_transfer", conn.is_transfer );
			w.end_object();
			written_connections++;
		}
		if(  written_connections >= EXPORT_MAX_CONNECTIONS_PER_HALT  ) {
			break;
		}
	}
	w.end_array();
	w.kv_bool( "connections_truncated", written_connections >= EXPORT_MAX_CONNECTIONS_PER_HALT );

	// fork, walking links: by hand (cost 0-8, 255 No walk) and automatic
	w.array_key( "walk_links" );
	FOR( vector_tpl<haltestelle_t::walk_link_t>, const &l, halt->get_hand_links() ) {
		if(  l.halt.is_bound()  ) {
			w.start_object();
			w.kv_int( "halt_id", l.halt.get_id() );
			w.kv_int( "cost", l.cost );
			w.kv_bool( "auto", false );
			w.end_object();
		}
	}
	FOR( vector_tpl<haltestelle_t::walk_link_t>, const &l, halt->get_walks() ) {
		if(  !l.by_hand  &&  l.halt.is_bound()  ) {
			w.start_object();
			w.kv_int( "halt_id", l.halt.get_id() );
			w.kv_int( "cost", l.cost );
			w.kv_bool( "auto", true );
			w.end_object();
		}
	}
	w.end_array();

	w.object_key( "stats" );
	static const char *const halt_stat_key[MAX_HALT_COST] = {
		"arrived", "departed", "waiting", "happy",
		"unhappy", "no_route", "convoys_arrived", "walked"
	};
	for(  int cost = 0;  cost < MAX_HALT_COST;  cost++  ) {
		w.array_key( halt_stat_key[cost] );
		for(  int month = 0;  month < MAX_MONTHS;  month++  ) {
			w.value_int( halt->get_finance_history( month, cost ) );
		}
		w.end_array();
	}
	w.end_object();

	w.end_object();
}


static void export_convoy_wait( json_writer_t &w, karte_t *welt, convoihandle_t cnv, convoihandle_t driver )
{
	const char *reason = NULL;
	convoihandle_t for_cnv;
	halthandle_t at_halt;
	if(  cnv->get_state() == convoi_t::UNCOUPLING  ) {
		reason = "platform_after_uncoupling";
	}
	else if(  driver->get_passing_hold_for().is_bound()  ) {
		reason = "passing_train";
		for_cnv = driver->get_passing_hold_for();
	}
	else if(  driver->get_section_hold_for().is_bound()  &&  driver->get_section_wait() == convoi_t::SECTION_WAIT_HOLD  ) {
		reason = "passing_train";
		for_cnv = driver->get_section_hold_for();
	}
	else if(  driver->get_section_wait() != convoi_t::SECTION_WAIT_NONE  &&  driver->is_waiting()  ) {
		switch(  driver->get_section_wait()  ) {
			case convoi_t::SECTION_WAIT_TRACK:      reason = "no_free_track";   break;
			case convoi_t::SECTION_WAIT_LAST_TRACK: reason = "last_free_track"; break;
			case convoi_t::SECTION_WAIT_ENTRY:      reason = "station_entry";   break;
			case convoi_t::SECTION_WAIT_BLOCK:      reason = "block_post";      break;
			case convoi_t::SECTION_WAIT_YIELD:      reason = "yielding";        break;
			default:                                reason = "single_track";    break;
		}
		at_halt = driver->get_section_wait_halt();
	}
	else if(  driver->is_platform_held()  ) {
		// an ordinary exit signal keeps it at the platform: the block after it is taken
		reason = "exit_signal";
	}
	else if(  cnv->is_waiting_for_coupling()  ) {
		reason = "coupling_partner";
	}
	else if(  cnv->is_queued_for_bay()  &&  cnv->is_waiting()  ) {
		// fork: every bay of the bus layover is taken
		reason = "layover_bay";
		at_halt = haltestelle_t::get_halt( cnv->get_layover_pos(), cnv->get_owner() );
	}
	else if(  cnv->is_waiting_in_stand()  &&  cnv->is_waiting()  &&  !cnv->get_route()->empty()  ) {
		// fork, stand bays: the same, waiting in its stand bay
		reason = "layover_bay";
		at_halt = haltestelle_t::get_halt( cnv->get_route()->back(), cnv->get_owner() );
	}

	if(  reason  ) {
		w.object_key( "waiting_for" );
		w.kv_string( "reason", reason );
		if(  for_cnv.is_bound()  ) {
			w.kv_int( "convoy_id", for_cnv.get_id() );
			w.kv_string( "convoy_name", for_cnv->get_name() );
		}
		if(  at_halt.is_bound()  ) {
			w.kv_int( "halt_id", at_halt.get_id() );
		}
		if(  driver->is_platform_held()  ) {
			// still at its stop position, boarding, until the platform signal ahead clears
			w.kv_bool( "held_at_platform", true );
		}
		w.end_object();
	}
	else {
		w.kv_null( "waiting_for" );
	}

	sint64 slot = 0;
	bool latest = false;
	if(  reason == NULL  &&  driver->get_planned_departure( slot, latest )  ) {
		const sint64 now = welt->get_calendar_minutes();
		const karte_t::calendar_date_t date = welt->get_calendar_date( slot );
		const karte_t::calendar_date_t today = welt->get_calendar_date( now );
		w.object_key( "departure" );
		w.kv_int( "hour", date.hour );
		w.kv_int( "minute", date.minute );
		w.kv_int( "days_ahead", date.day_number - today.day_number );
		w.kv_int( "in_minutes", slot > now ? slot - now : 0 );
		// true: at the latest (the maximum wait ends then), it may leave earlier once loaded
		w.kv_bool( "latest", latest );
		const bool timetabled = driver->get_line().is_bound()  &&  driver->get_schedule()->get_current_entry().has_timetable();
		w.kv_int( "ahead", timetabled ? driver->get_line()->count_earlier_waiting( driver ) : 0 );
		w.end_object();
	}
	else {
		w.kv_null( "departure" );
	}
}


static void export_convoy( json_writer_t &w, karte_t *welt, convoihandle_t cnv )
{
	if(  !cnv.is_bound()  ) {
		return;
	}
	w.newline();
	w.start_object();
	w.kv_int( "id", cnv.get_id() );
	w.kv_string( "name", cnv->get_name() );
	if(  cnv->get_owner()  ) {
		w.kv_int( "owner_id", cnv->get_owner()->get_player_nr() );
	}
	else {
		w.kv_null( "owner_id" );
	}
	if(  cnv->get_line().is_bound()  ) {
		w.kv_int( "line_id", cnv->get_line().get_id() );
	}
	else {
		w.kv_null( "line_id" );
	}
	w.kv_string( "state", export_convoi_state_name( cnv->get_state() ) );
	w.kv_koord3d( "pos", cnv->get_pos() );
	// fork, coupling: a primary drives the vehicles of the joined train as well, they are listed there
	const uint8 own_vehicles = cnv->get_own_vehicle_count();
	w.kv_int( "vehicle_count", own_vehicles );
	if(  cnv->is_coupled_primary()  ) {
		w.kv_string( "coupling", "primary" );
		w.kv_int( "coupled_with", cnv->get_coupled_convoi().get_id() );
	}
	else if(  cnv->is_coupled()  &&  cnv->get_coupled_convoi().is_bound()  ) {
		w.kv_string( "coupling", "joined" );
		w.kv_int( "coupled_with", cnv->get_coupled_convoi().get_id() );
	}
	else {
		w.kv_null( "coupling" );
		w.kv_null( "coupled_with" );
	}
	w.kv_bool( "running_late", cnv->is_running_late() );
	// fork, platforms: where it leaves its current stop from, as the boards say
	{
		const schedule_t *sch = cnv->get_schedule();
		const halthandle_t at = sch  &&  !sch->empty() ? haltestelle_t::get_halt( sch->get_current_entry().pos, cnv->get_owner() ) : halthandle_t();
		sint32 planned = -1, now_at = -1;
		if(  at.is_bound()  ) {
			platforms_t::get_platforms_of( at, sch, sch->get_current_stop(), cnv->get_line(), cnv.get_rep(), planned, now_at );
		}
		const vector_tpl<platform_t *> *list = at.is_bound() ? &at->get_platforms() : NULL;
		const sint32 shown = now_at >= 0 ? now_at : planned;
		if(  list  &&  shown >= 0  &&  (*list)[shown]->number[0]  ) {
			w.kv_string( "platform", (*list)[shown]->number );
			w.kv_string( "platform_state", now_at < 0 ? "planned" : (planned >= 0  &&  strcmp( (*list)[now_at]->number, (*list)[planned]->number ) ? "changed" : "confirmed") );
		}
		else {
			w.kv_null( "platform" );
			w.kv_null( "platform_state" );
		}
	}
	// fork, timetable: minutes late at the last stop with a timetable it left
	if(  cnv->get_departure_delay() != convoi_t::NO_DEPARTURE_DELAY  ) {
		w.kv_int( "departure_delay", cnv->get_departure_delay() );
	}
	else {
		w.kv_null( "departure_delay" );
	}
	// fork, coupling: the primary drives both trains, so speed, power, departure and waits are its own
	const convoihandle_t driver = cnv->is_coupled()  &&  cnv->get_coupled_convoi().is_bound() ? cnv->get_coupled_convoi() : cnv;
	const halthandle_t uncouple_halt = driver->is_coupled_primary() ? driver->get_uncouple_halt() : halthandle_t();
	if(  uncouple_halt.is_bound()  ) {
		w.kv_int( "uncouples_at", uncouple_halt.get_id() );
	}
	else {
		w.kv_null( "uncouples_at" );
	}

	export_convoy_wait( w, welt, cnv, driver );

	sint64 total_capacity = 0;
	sint64 total_loaded = 0;
	uint32 seats = 0, seated = 0, standing_places = 0, standing = 0, overcrowded_places = 0, overcrowded = 0;
	w.array_key( "vehicles" );
	for(  uint8 i = 0;  i < own_vehicles;  i++  ) {
		const vehicle_t *v = cnv->get_vehikel( i );
		if(  v == NULL  ) {
			continue;
		}
		const vehicle_desc_t *desc = v->get_desc();
		const goods_desc_t *freight = v->get_cargo_type();
		total_capacity += v->get_cargo_max();
		total_loaded += v->get_total_cargo();
		w.start_object();
		w.kv_string( "name", desc ? desc->get_name() : NULL );
		w.kv_int( "capacity", v->get_cargo_max() );
		if(  freight  ) {
			w.kv_int( "goods_catg", freight->get_catg_index() );
			w.kv_string( "goods_name", freight->get_name() );
		}
		else {
			w.kv_null( "goods_catg" );
			w.kv_null( "goods_name" );
		}
		w.kv_int( "loaded", v->get_total_cargo() );
		if(  desc  ) {
			w.kv_int( "max_speed", desc->get_topspeed() );
			w.kv_int( "power", desc->get_power() );
		}
		else {
			w.kv_null( "max_speed" );
			w.kv_null( "power" );
		}
		// fork, mixed traction: engine hauled without pulling right now
		w.kv_bool( "idle", v->is_idle() );
		// fork: passenger vehicles take standing and overcrowded passengers beyond their seats (capacity)
		if(  v->can_carry_crowd()  ) {
			uint16 s, st, o;
			v->get_crowd_split( s, st, o );
			w.kv_int( "seated", s );
			w.kv_int( "standing", st );
			w.kv_int( "overcrowded", o );
			w.kv_int( "standing_max", v->get_standing_max() - v->get_cargo_max() );
			w.kv_int( "overcrowded_max", v->get_overcrowded_max() - v->get_standing_max() );
			seats += v->get_cargo_max();
			seated += s;
			standing += st;
			overcrowded += o;
			standing_places += v->get_standing_max() - v->get_cargo_max();
			overcrowded_places += v->get_overcrowded_max() - v->get_standing_max();
		}
		w.end_object();
	}
	w.end_array();

	if(  seats > 0  ) {
		w.object_key( "crowd" );
		w.kv_int( "seats", seats );
		w.kv_int( "seated", seated );
		w.kv_int( "standing_places", standing_places );
		w.kv_int( "standing", standing );
		w.kv_int( "overcrowded_places", overcrowded_places );
		w.kv_int( "overcrowded", overcrowded );
		w.end_object();
	}
	else {
		w.kv_null( "crowd" );
	}

	// min_top_speed is in internal speed units, the dialogs show it as km/h
	w.kv_int( "max_speed", speed_to_kmh( driver->get_min_top_speed() ) );
	w.kv_int( "sum_power", driver->get_sum_power() );
	// fork, mixed traction (electric and other engines): which engines pull now, null otherwise
	if(  driver->has_mixed_traction()  ) {
		w.kv_string( "traction", driver->is_traction_off_wire() ? "off_wire" : (driver->get_traction_both_under_wire() ? "under_wire_all" : "under_wire_electric") );
	}
	else {
		w.kv_null( "traction" );
	}
	// like convoi_t::calc_loading(), from the own vehicles (the cached level of a joined train is not kept up)
	w.kv_int( "loading_level", total_capacity > 0 ? (total_loaded * 100) / total_capacity : 100 );
	w.kv_int( "loading_limit", cnv->get_loading_limit() );
	w.kv_int( "total_capacity", total_capacity );
	w.kv_int( "total_loaded", total_loaded );
	w.kv_bool( "has_obsolete_vehicles", cnv->has_obsolete_vehicles() );
	w.kv_bool( "hold_marker", cnv->get_hold_marker() );
	w.kv_bool( "hold_divert", cnv->is_hold_divert() );
	if(  cnv->has_claim()  ) {
		// fork: station boundary of the track claimed at the next station of a single-track section
		w.kv_string( "claim_boundary", cnv->get_claim_boundary().get_str() );
	}
	if(  cnv->get_layover_pos()!=koord3d::invalid  &&  !cnv->is_queued_for_bay()  ) {
		// fork: the bay it holds at a bus layover, parked in it or on its way there
		w.object_key( "layover" );
		w.kv_koord3d( "pos", cnv->get_layover_pos() );
		w.kv_int( "bay", cnv->get_layover_bay() );
		w.kv_bool( "parked", cnv->is_parked_in_bay() );
		// the tiles of the bay, pos first (more than one for a bus longer than a tile)
		w.array_key( "tiles" );
		FOR( vector_tpl<koord3d>, const &p, cnv->get_layover_tiles() ) {
			w.koord3d_value( p );
		}
		w.end_array();
		w.end_object();
	}

	const koord3d depot = cnv->get_home_depot();
	if(  depot == koord3d::invalid  ) {
		w.kv_null( "home_depot" );
	}
	else {
		w.kv_koord3d( "home_depot", depot );
	}

	w.kv_money( "profit_this_month", cnv->get_finance_history( 0, convoi_t::CONVOI_PROFIT ) );
	w.kv_money( "profit_last_year", cnv->get_finance_history( 1, convoi_t::CONVOI_PROFIT ) );
	w.kv_money( "revenue_this_month", cnv->get_finance_history( 0, convoi_t::CONVOI_REVENUE ) );
	w.kv_money( "operations_this_month", cnv->get_finance_history( 0, convoi_t::CONVOI_OPERATIONS ) );
	w.kv_int( "distance_this_month", cnv->get_finance_history( 0, convoi_t::CONVOI_DISTANCE ) );
	w.kv_int( "total_distance_traveled", cnv->get_total_distance_traveled() );

	// the entry of its schedule it is heading for or standing at (the line's entries for a line convoy)
	if(  cnv->get_schedule()  &&  !cnv->get_schedule()->empty()  ) {
		w.kv_int( "schedule_entry", cnv->get_schedule()->get_current_stop() );
	}
	else {
		w.kv_null( "schedule_entry" );
	}

	// the schedule of a line convoy is the line schedule, so only dump lineless ones
	w.key( "schedule" );
	if(  cnv->get_line().is_bound()  ) {
		w.value_null();
	}
	else {
		export_schedule( w, cnv->get_schedule(), cnv->get_owner(), cnv->get_line(), gui_departure_board_view_t::get_kind( cnv ) );
	}

	w.end_object();
}


static void export_cities( json_writer_t &w, karte_t *welt )
{
	w.array_key( "cities" );
	FOR( weighted_vector_tpl<stadt_t*>, const city, welt->get_cities() ) {
		if(  city == NULL  ) {
			continue;
		}
		w.newline();
		w.start_object();
		w.kv_string( "name", city->get_full_name() );
		w.kv_koord( "pos", city->get_pos() );
		w.kv_koord( "center", city->get_center() );
		w.kv_int( "population", city->get_einwohner() );
		w.kv_int( "buildings", city->get_buildings() );
		w.kv_int( "growth", city->get_wachstum() );
		// city limits (the box its buildings span, where it grows)
		w.kv_koord( "limits_nw", city->get_linksoben() );
		w.kv_koord( "limits_se", city->get_rechtsunten() );
		// fork, regions (savegame 122.19): the region id (0 none) and whether it was set by hand
		w.kv_int( "region_id", city->get_region() );
		// since 122.22 the town hall's tile decides; the keys stay for the viewer
		w.kv_bool( "region_by_hand", false );
		w.kv_string( "region_source", "map" );
		// fork, villages (savegame 122.21)
		w.array_key( "villages" );
		FOR( vector_tpl<stadt_t::village_t>, const &v, city->get_villages() ) {
			w.start_object();
			w.kv_int( "id", v.id );
			w.kv_string( "name", v.name.c_str() );
			w.kv_koord( "hall", v.hall );
			w.kv_int( "buildings", city->count_village_buildings( v.id ) );
			w.end_object();
		}
		w.end_array();
		// passengers and mail of this month and the last one: generated, could start their journey, walked
		const sint64 *hist = city->get_city_history_month();
		static const char *const month_key[2] = { "this_month", "last_month" };
		for(  int m = 0;  m < 2;  m++  ) {
			const sint64 *h = hist + m * MAX_CITY_HISTORY;
			w.object_key( month_key[m] );
			w.kv_int( "pax_generated", h[HIST_PAS_GENERATED] );
			w.kv_int( "pax_transported", h[HIST_PAS_TRANSPORTED] );
			w.kv_int( "pax_walked", h[HIST_PAS_WALKED] );
			w.kv_int( "mail_generated", h[HIST_MAIL_GENERATED] );
			w.kv_int( "mail_transported", h[HIST_MAIL_TRANSPORTED] );
			w.kv_int( "mail_walked", h[HIST_MAIL_WALKED] );
			w.end_object();
		}
		w.end_object();
	}
	w.end_array();
}


/// fork, regions: the tree (territory polygons are left out: they are what the import file holds)
static void export_regions( json_writer_t &w )
{
	w.array_key( "regions" );
	for(  uint16 id = 1;  id < region_manager_t::get_count();  id++  ) {
		const region_t *r = region_manager_t::get( id );
		if(  !r  ) {
			continue;   // merged into another region
		}
		w.newline();
		w.start_object();
		w.kv_int( "id", id );
		w.kv_int( "parent", r->parent );
		w.kv_string( "name", r->name.c_str() );
		w.kv_string( "code", r->code.c_str() ? r->code.c_str() : "" );
		w.kv_int( "depth", r->depth );
		w.kv_string( "level", region_manager_t::get_level_name( r->depth ) );
		w.end_object();
	}
	w.end_array();
}


/// fork: every marker, with what the ground under it holds (village placeholders are a public service marker on a
/// road piece with no connection: road_ribi 0)
static void export_label( json_writer_t &w, karte_t *welt, koord k )
{
	const grund_t *gr = welt->lookup_kartenboden( k );
	if(  !gr  ) {
		return;
	}
	const label_t *lb = gr->find<label_t>();
	const weg_t *road = gr->get_weg( road_wt );
	w.newline();
	w.start_object();
	w.kv_koord3d( "pos", gr->get_pos() );
	w.kv_int( "owner_id", lb ? lb->get_player_nr() : -1 );
	w.kv_string( "text", gr->get_text() );
	w.kv_int( "road_ribi", road ? (sint64)road->get_ribi_unmasked() : -1 );
	w.kv_int( "objects", gr->obj_count() );
	w.end_object();
}


// fork: what a rail signal or sign is, for the track layout (as the harness railsjson names them)
static const char *track_sign_kind( const roadsign_desc_t *d )
{
	return d->is_station_boundary() ? "station_boundary" : d->is_platform_signal() ? "platform" : d->is_block_post() ? "block_post"
		: d->is_choose_sign() ? "choose" : d->is_end_choose_signal() ? "end_of_choose" : d->is_pre_signal() ? "pre_signal"
		: d->is_priority_signal() ? "priority" : d->is_longblock_signal() ? "longblock" : d->is_platform_display() ? "platform_display"
		: d->is_track_sign() ? "track_sign" : d->is_simple_signal() ? "signal" : d->is_signal_type() ? "signal_other" : d->is_single_way() ? "one_way" : "sign";
}

/**
 * fork: every track tile of the map (rail, tram, narrow gauge, monorail, maglev) and its signals, compact, for the
 * viewer's layout diagrams and track map. Tiles: [x, y, z, ribi, way, flags, max_speed, mask, reserved_by]; way and
 * sign are indexes into the way and sign tables; flags 1 electrified, 2 bridge, 4 tunnel, 8 stop, 16 depot,
 * 32 level crossing, 64 slope; mask: directions a one-way sign closes; reserved_by: the convoy id holding the tile
 * (0 none). Signals: [x, y, z, sign, dir, for, state], for = the exits whose trains obey it (roadsign_t::applies_to),
 * state 0 red, 1 green, 2 next red.
 */
class track_export_t
{
	vector_tpl<const way_desc_t *> ways;
	vector_tpl<const roadsign_desc_t *> signs;
	vector_tpl<sint32> sig;   // 7 numbers per signal, written after the tiles

public:
	sint16 y;

	track_export_t() : y(0) {}

	void begin( json_writer_t &w )
	{
		w.object_key( "tracks" );
		w.array_key( "tiles" );
	}

	/// the tiles of row y, then the next row
	void row( json_writer_t &w, karte_t *welt )
	{
		static const waytype_t wts[] = { track_wt, narrowgauge_wt, monorail_wt, maglev_wt };
		const sint16 wx = welt->get_size().x;
		for(  sint16 x = 0;  x < wx;  x++  ) {
			const planquadrat_t *pl = welt->access( koord( x, y ) );
			if(  !pl  ) {
				continue;
			}
			for(  uint8 bi = 0;  bi < pl->get_boden_count();  bi++  ) {
				const grund_t *gr = pl->get_boden_bei( bi );
				if(  !gr  ||  !gr->hat_wege()  ) {
					continue;
				}
				for(  size_t wi = 0;  wi < lengthof( wts );  wi++  ) {
					const weg_t *weg = gr->get_weg( wts[wi] );
					if(  !weg  ) {
						continue;
					}
					sint32 wayi = ways.is_contained( weg->get_desc() ) ? (sint32)ways.index_of( weg->get_desc() ) : -1;
					if(  wayi < 0  ) {
						wayi = ways.get_count();
						ways.append( weg->get_desc() );
					}
					const ribi_t::ribi r = weg->get_ribi_unmasked();
					uint32 flags = 0;
					if(  weg->is_electrified()  ) flags |= 1;
					if(  gr->ist_bruecke()  ) flags |= 2;
					if(  gr->ist_tunnel()  ) flags |= 4;
					if(  gr->is_halt()  ) flags |= 8;
					if(  gr->get_depot()  ) flags |= 16;
					if(  gr->ist_uebergang()  ) flags |= 32;
					if(  gr->get_weg_hang()  ) flags |= 64;
					const schiene_t *sch = (const schiene_t *)weg;
					const convoihandle_t res = sch->get_reserved_convoi();
					w.newline();
					w.start_array();
					w.value_int( x );
					w.value_int( y );
					w.value_int( gr->get_hoehe() );
					w.value_int( r );
					w.value_int( wayi );
					w.value_int( flags );
					w.value_int( weg->get_max_speed() );
					w.value_int( weg->get_ribi_maske() );
					w.value_int( res.is_bound() ? res.get_id() : 0 );
					w.end_array();
					// a signal, and a sign (one way, private way) on the tile; only the first track of a tile carries them
					for(  int k = 0;  k < 2;  k++  ) {
						const roadsign_t *rs = k == 0 ? (const roadsign_t *)gr->find<signal_t>() : gr->find<roadsign_t>();
						if(  !rs  ||  rs->get_desc()->get_wtyp() != weg->get_desc()->get_wtyp()  ) {
							continue;
						}
						sint32 si = signs.is_contained( rs->get_desc() ) ? (sint32)signs.index_of( rs->get_desc() ) : -1;
						if(  si < 0  ) {
							si = signs.get_count();
							signs.append( rs->get_desc() );
						}
						uint8 obeys = 0;
						for(  int d = 0;  d < 4;  d++  ) {
							if(  (r & ribi_t::nsew[d])  &&  rs->applies_to( ribi_t::nsew[d] )  ) {
								obeys |= ribi_t::nsew[d];
							}
						}
						sig.append( x );
						sig.append( y );
						sig.append( gr->get_hoehe() );
						sig.append( si );
						sig.append( rs->get_dir() );
						sig.append( obeys );
						sig.append( rs->get_state() );
					}
				}
			}
		}
		y++;
	}

	void finish( json_writer_t &w )
	{
		w.end_array();
		w.array_key( "signals" );
		for(  uint32 i = 0;  i + 6 < sig.get_count();  i += 7  ) {
			w.newline();
			w.start_array();
			for(  uint32 k = 0;  k < 7;  k++  ) {
				w.value_int( sig[i + k] );
			}
			w.end_array();
		}
		w.end_array();
		w.array_key( "ways" );
		FOR( vector_tpl<const way_desc_t *>, d, ways ) {
			w.newline();
			w.start_object();
			w.kv_string( "name", d->get_name() );
			const waytype_t wt = d->get_wtyp();
			w.kv_string( "waytype", d->get_styp() == type_tram ? "tram" : wt == track_wt ? "rail" : wt == narrowgauge_wt ? "narrowgauge" : wt == monorail_wt ? "monorail" : wt == maglev_wt ? "maglev" : "other" );
			w.kv_int( "topspeed", d->get_topspeed() );
			w.end_object();
		}
		w.end_array();
		w.array_key( "signs" );
		FOR( vector_tpl<const roadsign_desc_t *>, d, signs ) {
			w.newline();
			w.start_object();
			w.kv_string( "name", d->get_name() );
			w.kv_string( "kind", track_sign_kind( d ) );
			w.kv_bool( "autoblock", d->is_autoblock() );
			w.end_object();
		}
		w.end_array();
		w.end_object();
}
};


static void export_factories( json_writer_t &w, karte_t *welt )
{
	w.array_key( "factories" );
	FOR( slist_tpl<fabrik_t*>, const fab, welt->get_fab_list() ) {
		if(  fab == NULL  ) {
			continue;
		}
		w.newline();
		w.start_object();
		w.kv_string( "name", fab->get_name() );
		w.kv_koord3d( "pos", fab->get_pos() );
		player_t *owner = fab->get_owner();
		if(  owner  ) {
			w.kv_int( "owner_id", owner->get_player_nr() );
		}
		else {
			w.kv_null( "owner_id" );
		}
		w.kv_int( "production", fab->get_current_production() );
		w.kv_int( "base_production", fab->get_base_production() );
		w.end_object();
	}
	w.end_array();
}


/* -------------------------------------------------------------- sinks */

class json_file_sink_t : public json_sink_t
{
	FILE *f;
public:
	json_file_sink_t( FILE *file ) : f(file) {}
	bool write( const char *p, size_t n ) OVERRIDE { return fwrite( p, 1, n, f ) == n; }
};


json_memory_sink_t::json_memory_sink_t( bool gzip ) : data(NULL), len(0), cap(0), zs(NULL), failed(false)
{
	if(  gzip  ) {
		z_stream *z = new z_stream;
		memset( z, 0, sizeof(z_stream) );
		// 15 + 16: a gzip header, which browsers take as Content-Encoding: gzip; level 1: fast, still about a tenth
		if(  deflateInit2( z, 1, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY ) != Z_OK  ) {
			delete z;
			failed = true;
		}
		else {
			zs = z;
		}
	}
}


json_memory_sink_t::~json_memory_sink_t()
{
	if(  zs  ) {
		deflateEnd( (z_stream *)zs );
		delete (z_stream *)zs;
	}
	free( data );
}


bool json_memory_sink_t::reserve( size_t more )
{
	if(  len + more <= cap  ) {
		return true;
	}
	size_t c = cap ? cap : 65536;
	while(  c < len + more  ) {
		c *= 2;
	}
	char *d = (char *)realloc( data, c );
	if(  d == NULL  ) {
		failed = true;
		return false;
	}
	data = d;
	cap = c;
	return true;
}


bool json_memory_sink_t::write( const char *p, size_t n )
{
	if(  failed  ) {
		return false;
	}
	if(  zs == NULL  ) {
		if(  !reserve( n )  ) {
			return false;
		}
		memcpy( data + len, p, n );
		len += n;
		return true;
	}
	z_stream *z = (z_stream *)zs;
	z->next_in = (Bytef *)const_cast<char *>( p );
	z->avail_in = (uInt)n;
	while(  z->avail_in > 0  ) {
		if(  !reserve( 65536 )  ) {
			return false;
		}
		z->next_out = (Bytef *)(data + len);
		z->avail_out = (uInt)(cap - len);
		if(  deflate( z, Z_NO_FLUSH ) == Z_STREAM_ERROR  ) {
			failed = true;
			return false;
		}
		len = cap - z->avail_out;
	}
	return true;
}


bool json_memory_sink_t::finish()
{
	if(  failed  ) {
		return false;
	}
	if(  zs == NULL  ) {
		return true;
	}
	z_stream *z = (z_stream *)zs;
	z->next_in = NULL;
	z->avail_in = 0;
	int r;
	do {
		if(  !reserve( 65536 )  ) {
			return false;
		}
		z->next_out = (Bytef *)(data + len);
		z->avail_out = (uInt)(cap - len);
		r = deflate( z, Z_FINISH );
		len = cap - z->avail_out;
	} while(  r == Z_OK  );
	deflateEnd( z );
	delete z;
	zs = NULL;
	if(  r != Z_STREAM_END  ) {
		failed = true;
	}
	return !failed;
}


char *json_memory_sink_t::release()
{
	char *d = data;
	data = NULL;
	len = cap = 0;
	return d;
}


/* -------------------------------------------------------------- the export in steps */

/**
 * The export as a sequence of parts. The large parts (lines, stops, convoys, labels, track rows) are written one
 * item per call, so that the live viewer can spread them over many frames; write_json runs them all at once.
 * The objects are collected as handles when their part starts and looked up again when written.
 */
class savegame_export_job_t
{
public:
	enum phase_t { HEAD, LINES, STOPS, CONVOYS, LABELS, FACTORIES, TRACKS, DONE };

	karte_t *welt;
	json_writer_t w;
	plainstring save_name;
	phase_t phase;
	uint32 index;
	vector_tpl<linehandle_t> lines;
	vector_tpl<halthandle_t> halts;
	vector_tpl<convoihandle_t> convoys;
	vector_tpl<koord> labels;
	halt_lines_map_t halt_lines;
	track_export_t tracks;
	bool ok;

	savegame_export_job_t( karte_t *welt, const char *save_name, json_sink_t *sink ) :
		welt(welt), w(sink), save_name(save_name), phase(HEAD), index(0), ok(true) {}

	~savegame_export_job_t() { free_schedule_lines( halt_lines ); }

	/// writes the next item (or a quick part whole); false when done
	bool step()
	{
		switch(  phase  ) {
			case HEAD:
				w.start_object();
				w.kv_int( "format", 1 );
				export_meta( w, welt, save_name.c_str() );
				export_settings( w, welt );
				export_goods( w );
				export_players( w, welt );
				collect_lines( welt, lines );
				w.array_key( "lines" );
				next( LINES );
				return true;

			case LINES:
				if(  index < lines.get_count()  ) {
					export_line( w, welt, lines[index++] );
					return true;
				}
				w.end_array();
				collect_schedule_lines( welt, halt_lines );
				FOR( vector_tpl<halthandle_t>, const h, haltestelle_t::get_alle_haltestellen() ) {
					halts.append( h );
				}
				w.array_key( "stops" );
				next( STOPS );
				return true;

			case STOPS:
				if(  index < halts.get_count()  ) {
					export_stop( w, halts[index++], halt_lines );
					return true;
				}
				w.end_array();
				free_schedule_lines( halt_lines );
				FOR( vector_tpl<convoihandle_t>, const c, welt->convoys() ) {
					convoys.append( c );
				}
				w.array_key( "convoys" );
				next( CONVOYS );
				return true;

			case CONVOYS:
				if(  index < convoys.get_count()  ) {
					export_convoy( w, welt, convoys[index++] );
					return true;
				}
				w.end_array();
				export_cities( w, welt );
				export_regions( w );
				FOR( slist_tpl<koord>, const &k, welt->get_label_list() ) {
					labels.append( k );
				}
				w.array_key( "labels" );
				next( LABELS );
				return true;

			case LABELS:
				if(  index < labels.get_count()  ) {
					export_label( w, welt, labels[index++] );
					return true;
				}
				w.end_array();
				next( FACTORIES );
				return true;

			case FACTORIES:
				export_factories( w, welt );
				tracks.begin( w );
				next( TRACKS );
				return true;

			case TRACKS:
				if(  tracks.y < welt->get_size().y  ) {
					tracks.row( w, welt );
					return true;
				}
				tracks.finish( w );
				w.end_object();
				w.newline();
				ok = w.finish();
				next( DONE );
				return false;

			case DONE:
				return false;
		}
		return false;
	}

	void next( phase_t p )
	{
		phase = p;
		index = 0;
	}

	int progress() const
	{
		// shares of the time on the owner's game (6 Dec 2026): lines 63 %, stops 32 %, the rest 5 %
		switch(  phase  ) {
			case HEAD:      return 0;
			case LINES:     return lines.get_count() ? 63 * index / lines.get_count() : 63;
			case STOPS:     return 63 + (halts.get_count() ? 32 * index / halts.get_count() : 32);
			case CONVOYS:   return 95 + (convoys.get_count() ? index / (convoys.get_count() / 2 + 1) : 1);
			case LABELS:    return 97;
			case FACTORIES: return 98;
			case TRACKS:    return 98 + (welt->get_size().y ? tracks.y / (welt->get_size().y / 2 + 1) : 1);
			case DONE:      return 100;
		}
		return 0;
	}
};


savegame_export_job_t *savegame_export_t::start_job( karte_t *welt, const char *save_name, json_sink_t *sink )
{
	return new savegame_export_job_t( welt, save_name, sink );
}


bool savegame_export_t::step_job( savegame_export_job_t *job, uint32 budget_ms )
{
	const uint32 start = dr_time();
	while(  job->step()  ) {
		if(  dr_time() - start >= budget_ms  ) {
			return false;
		}
	}
	return true;
}


bool savegame_export_t::job_ok( const savegame_export_job_t *job )
{
	return job->ok;
}


int savegame_export_t::job_progress( const savegame_export_job_t *job )
{
	return job->progress();
}


void savegame_export_t::delete_job( savegame_export_job_t *job )
{
	delete job;
}


bool savegame_export_t::write_json( karte_t *welt, const char *save_name, const char *path )
{
	if(  welt == NULL  ||  path == NULL  ) {
		return false;
	}

	FILE *f = fopen( path, "wb" );
	if(  f == NULL  ) {
		dbg->error( "savegame_export_t::write_json()", "cannot open '%s' for writing", path );
		return false;
	}

	dbg->message( "savegame_export_t::write_json()", "exporting game state to '%s'", path );

	json_file_sink_t sink( f );
	savegame_export_job_t job( welt, save_name, &sink );
	while(  job.step()  ) {
	}

	const bool ok = job.ok;
	if(  fclose( f ) != 0  ||  !ok  ) {
		dbg->error( "savegame_export_t::write_json()", "error while writing '%s'", path );
		return false;
	}

	dbg->message( "savegame_export_t::write_json()", "export of '%s' finished", path );
	return true;
}


/* -------------------------------------------------------------- the live viewer's small answers */

bool savegame_export_t::write_stop_boards_json( karte_t *welt, halthandle_t halt, json_sink_t *sink )
{
	json_writer_t w( sink );
	w.start_object();
	export_date( w, welt );
	if(  halt.is_bound()  ) {
		w.kv_int( "id", halt.get_id() );
		w.kv_string( "name", halt->get_name() );
		export_stop_boards( w, halt );
	}
	else {
		w.kv_null( "id" );
	}
	w.end_object();
	return w.finish();
}


bool savegame_export_t::write_stop_list_json( karte_t *welt, json_sink_t *sink )
{
	json_writer_t w( sink );
	w.start_object();
	export_date( w, welt );
	w.array_key( "stops" );
	FOR( vector_tpl<halthandle_t>, const halt, haltestelle_t::get_alle_haltestellen() ) {
		if(  !halt.is_bound()  ) {
			continue;
		}
		const uint8 kinds = gui_departure_board_view_t::get_kinds_at( halt );
		const bool trains = (kinds & (1 << gui_departure_board_view_t::KIND_TRAINS)) != 0;
		const bool others = (kinds & (1 << gui_departure_board_view_t::KIND_OTHERS)) != 0;
		if(  !trains  &&  !others  ) {
			continue;
		}
		w.newline();
		w.start_array();
		w.value_int( halt.get_id() );
		w.value_string( halt->get_name() );
		w.value_int( (trains ? 1 : 0) | (others ? 2 : 0) );
		w.end_array();
	}
	w.end_array();
	w.end_object();
	return w.finish();
}


bool savegame_export_t::write_live_json( karte_t *welt, json_sink_t *sink, bool convoys )
{
	json_writer_t w( sink );
	w.start_object();
	export_date( w, welt );
	w.kv_bool( "paused", welt->is_paused() );
	w.kv_bool( "fast_forward", welt->is_fast_forward() );
	if(  convoys  ) {
		// [id, x, y, z, state, schedule entry (-1 none), running late, departure delay (minutes, -1 none), loaded, load %]
		w.array_key( "convoys" );
		FOR( vector_tpl<convoihandle_t>, const cnv, welt->convoys() ) {
			if(  !cnv.is_bound()  ) {
				continue;
			}
			const koord3d pos = cnv->get_pos();
			const schedule_t *sch = cnv->get_schedule();
			w.newline();
			w.start_array();
			w.value_int( cnv.get_id() );
			w.value_int( pos.x );
			w.value_int( pos.y );
			w.value_int( pos.z );
			w.value_string( export_convoi_state_name( cnv->get_state() ) );
			w.value_int( sch ? (sint64)sch->get_current_stop() : -1 );
			w.value_bool( cnv->is_running_late() );
			w.value_int( cnv->get_departure_delay() != convoi_t::NO_DEPARTURE_DELAY ? (sint64)cnv->get_departure_delay() : -1 );
			sint64 cap = 0, loaded = 0;
			for(  uint8 i = 0;  i < cnv->get_vehicle_count();  i++  ) {
				const vehicle_t *v = cnv->get_vehikel( i );
				if(  v  ) {
					cap += v->get_cargo_max();
					loaded += v->get_total_cargo();
				}
			}
			w.value_int( loaded );
			w.value_int( cap ? loaded * 100 / cap : 0 );
			w.end_array();
		}
		w.end_array();
	}
	w.end_object();
	return w.finish();
}
