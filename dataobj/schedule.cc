/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <stdio.h>

#include "../simdebug.h"
#include "../gui/simwin.h"
#include "../simtypes.h"
#include "../simworld.h"
#include "../simhalt.h"
#include "../display/simimg.h"

#include "../utils/cbuffer_t.h"
#include "../gui/messagebox.h"
#include "../descriptor/building_desc.h"
#include "../boden/grund.h"
#include "../obj/gebaeude.h"
#include "../player/simplay.h"
#include "../simdepot.h"
#include "loadsave.h"
#include "translator.h"

#include "schedule.h"

#include "../tpl/slist_tpl.h"


schedule_entry_t schedule_t::dummy_entry(koord3d::invalid, 0, 0);


// copy all entries from schedule src to this and adjusts current_stop
void schedule_t::copy_from(const schedule_t *src)
{
	// make sure, we can access both
	if(  src==NULL  ) {
		dbg->fatal("schedule_t::copy_to()","cannot copy from NULL");
		return;
	}
	entries.clear();
	FOR(minivec_tpl<schedule_entry_t>, const& i, src->entries) {
		entries.append(i);
	}
	set_current_stop( src->get_current_stop() );
	no_standing = src->no_standing;
	no_overcrowding = src->no_overcrowding;
	extra = src->extra;
	city_board = src->city_board;

	editing_finished = src->is_editing_finished();
}



bool schedule_t::is_stop_allowed(const grund_t *gr) const
{
	// first: check, if we can go here
	waytype_t const my_waytype = get_waytype();
	bool ok = gr->hat_weg(my_waytype);
	if(  !ok  ) {
		if(  my_waytype==air_wt  ) {
			// everywhere is ok but not on stops (we have to load at airports only ...)
			ok = !gr->get_halt().is_bound();
		}
		else if(  my_waytype==water_wt  &&  gr->get_typ()==grund_t::wasser  ) {
			ok = true;
		}
		else if(  my_waytype==tram_wt  ) {
			// tram rails are track internally
			ok = gr->hat_weg(track_wt);
		}
	}

	if(  ok  ) {
		// ok, we can go here; but we must also check, that we are not entering a foreign depot
		depot_t *dp = gr->get_depot();
		ok &= (dp==NULL  ||  (int)dp->get_tile()->get_desc()->get_extra()==my_waytype);
	}

	return ok;
}



/* returns a valid halthandle if there is a next halt in the schedule;
 * it may however not be allowed to load there, if the owner mismatches!
 */
halthandle_t schedule_t::get_next_halt( player_t *player, halthandle_t halt ) const
{
	if(  entries.get_count()>1  ) {
		for(  uint i=1;  i < entries.get_count();  i++  ) {
			halthandle_t h = haltestelle_t::get_halt( entries[ (current_stop+i) % entries.get_count() ].pos, player );
			if(  h.is_bound()  &&  h != halt  ) {
				return h;
			}
		}
	}
	return halthandle_t();
}


/* returns a valid halthandle if there is a previous halt in the schedule;
 * it may however not be allowed to load there, if the owner mismatches!
 */
halthandle_t schedule_t::get_prev_halt( player_t *player ) const
{
	if(  entries.get_count()>1  ) {
		for(  uint i=1;  i < entries.get_count()-1u;  i++  ) {
			halthandle_t h = haltestelle_t::get_halt( entries[ (current_stop+entries.get_count()-i) % entries.get_count() ].pos, player );
			if(  h.is_bound()  ) {
				return h;
			}
		}
	}
	return halthandle_t();
}


bool schedule_t::insert(const grund_t* gr, uint8 minimum_loading, uint8 waiting_time_shift )
{
	// stored in minivec, so we have to avoid adding too many
	if(  entries.get_count()>=254  ) {
		create_win( new news_img("Maximum 254 stops\nin a schedule!\n"), w_time_delete, magic_none);
		return false;
	}

	if(  is_stop_allowed(gr)  ) {
		entries.insert_at(current_stop, schedule_entry_t(gr->get_pos(), minimum_loading, waiting_time_shift));
		current_stop ++;
		make_current_stop_valid();
		return true;
	}
	else {
		// too many stops or wrong kind of stop
		create_win( new news_img(get_error_msg()), w_time_delete, magic_none);
		return false;
	}
}



bool schedule_t::append(const grund_t* gr, uint8 minimum_loading, uint8 waiting_time_shift)
{
	// stored in minivec, so we have to avoid adding too many
	if(entries.get_count()>=254) {
		create_win( new news_img("Maximum 254 stops\nin a schedule!\n"), w_time_delete, magic_none);
		return false;
	}

	if(is_stop_allowed(gr)) {
		entries.append(schedule_entry_t(gr->get_pos(), minimum_loading, waiting_time_shift), 4);
		return true;
	}
	else {
		DBG_MESSAGE("schedule_t::append()","forbidden stop at %i,%i,%i",gr->get_pos().x, gr->get_pos().x, gr->get_pos().z );
		// error
		create_win( new news_img(get_error_msg()), w_time_delete, magic_none);
		return false;
	}
}



// cleanup a schedule
void schedule_t::cleanup()
{
	if(  entries.empty()  ) {
		return; // nothing to check
	}

	// first and last must not be the same!
	koord3d lastpos = entries.back().pos;
	// now we have to check all entries ...
	for(  uint8 i=0;  i<entries.get_count();  i++  ) {
		if(  entries[i].pos == lastpos  ) {
			// ignore double entries just one after the other
			entries.remove_at(i);
			if(  i<current_stop  ) {
				current_stop --;
			}
			i--;
		} else if(  entries[i].pos == koord3d::invalid  ) {
			// ignore double entries just one after the other
			entries.remove_at(i);
		}
		else {
			// next pos for check
			lastpos = entries[i].pos;
		}
	}
	make_current_stop_valid();
}



bool schedule_t::remove()
{
	bool ok = entries.remove_at(current_stop);
	make_current_stop_valid();
	return ok;
}



void schedule_t::rdwr(loadsave_t *file)
{
	xml_tag_t f( file, "fahrplan_t" );

	make_current_stop_valid();

	uint8 size = entries.get_count();
	if(  file->is_version_less(101, 1)  ) {
		uint32 dummy=current_stop;
		file->rdwr_long(dummy);
		current_stop = (uint8)dummy;

		sint32 maxi=size;
		file->rdwr_long(maxi);
		DBG_MESSAGE("schedule_t::rdwr()","read schedule %p with %i entries",this,maxi);
		if(file->is_version_less(86, 10)) {
			// old array had different maxi-counter
			maxi ++;
		}
		size = (uint8)max(0,maxi);
	}
	else {
		file->rdwr_byte(current_stop);
		file->rdwr_byte(size);
	}
	entries.resize(size);

	if(file->is_version_less(99, 12)) {
		for(  uint8 i=0; i<size; i++  ) {
			koord3d pos;
			uint32 dummy;
			pos.rdwr(file);
			file->rdwr_long(dummy);
			entries.append(schedule_entry_t(pos, (uint8)dummy, 0));
		}
	}
	else {
		// loading/saving new version
		for(  uint8 i=0;  i<size;  i++  ) {
			if(entries.get_count()<=i) {
				entries.append( schedule_entry_t() );
				entries[i] .waiting_time_shift = 0;
			}
			entries[i].pos.rdwr(file);
			file->rdwr_byte(entries[i].minimum_loading);
			if(file->is_version_atleast(99, 18)) {
				file->rdwr_byte(entries[i].waiting_time_shift);
			}
			if(file->is_version_atleast(122, 1)) {
				// fork: waiting time in calendar minutes
				file->rdwr_short(entries[i].waiting_time);
			}
			if(file->is_version_atleast(122, 2)) {
				// fork: timetable slots
				file->rdwr_short(entries[i].departure_interval);
				file->rdwr_short(entries[i].departure_offset);
			}
			if(file->is_version_atleast(122, 3)) {
				// fork: stop type (saved for a version before 122.24, a change point becomes a terminal:
				// without it the through train would draw everybody past the change)
				if(  file->is_saving()  &&  !file->is_version_atleast(122, 24)  &&  entries[i].change_point  &&  entries[i].stop_type == schedule_entry_t::regular  ) {
					uint8 terminal = schedule_entry_t::terminal;
					file->rdwr_byte(terminal);
				}
				else {
					file->rdwr_byte(entries[i].stop_type);
				}
				if(  entries[i].stop_type >= schedule_entry_t::max_stop_type  ||  (entries[i].stop_type == schedule_entry_t::hold  &&  !allows_hold())  ) {
					entries[i].stop_type = schedule_entry_t::regular;
				}
			}
			if(file->is_version_atleast(122, 4)) {
				// fork: more departure offsets per cycle
				uint8 count = entries[i].extra_offset_count;
				file->rdwr_byte(count);
				uint16 offsets[schedule_entry_t::MAX_EXTRA_OFFSETS];
				for(  uint8 k=0;  k<count;  k++  ) {
					uint16 o = k < schedule_entry_t::MAX_EXTRA_OFFSETS ? entries[i].extra_offsets[k] : 0;
					file->rdwr_short(o);
					if(  k < schedule_entry_t::MAX_EXTRA_OFFSETS  ) {
						offsets[k] = o;
					}
				}
				if(  file->is_loading()  ) {
					entries[i].set_extra_offsets( offsets, min( count, schedule_entry_t::MAX_EXTRA_OFFSETS ) );
				}
			}
			if(file->is_version_atleast(122, 6)) {
				// fork: coupling with a train of another line
				file->rdwr_short(entries[i].couple_line_id);
				file->rdwr_short(entries[i].couple_max_wait);
				if(  file->is_loading()  &&  !allows_coupling()  ) {
					entries[i].couple_line_id = 0;
					entries[i].couple_max_wait = 0;
				}
			}
			if(file->is_version_atleast(122, 9)) {
				// fork: how late a convoy may still leave in its timetable slot
				file->rdwr_short(entries[i].departure_window);
			}
			if(file->is_version_atleast(122, 14)) {
				// fork: line number and destination for the departure boards
				file->rdwr_byte(entries[i].board_auto);
				for(  int k=0;  k<schedule_entry_t::MAX_BOARD_TEXTS;  k++  ) {
					plainstring text = entries[i].board_text[k];
					file->rdwr_str(text);
					if(  file->is_loading()  ) {
						// (most entries set nothing: keep no empty strings around)
						entries[i].board_text[k] = text.c_str()  &&  text.c_str()[0] ? text.c_str() : NULL;
					}
				}
			}
			if(file->is_version_atleast(122, 24)) {
				// fork: through trains, change point and passed stop
				file->rdwr_byte(entries[i].change_point);
				entries[i].passes.rdwr(file);
			}
			else if(  file->is_loading()  ) {
				entries[i].change_point = 0;
				entries[i].passes = koord3d::invalid;
			}
		}
	}
	if(  file->is_version_atleast(122, 8)  ) {
		// fork: standing and overcrowded passengers; extra service (122.24); city board (122.26)
		uint8 flags = (no_standing ? 1 : 0) | (no_overcrowding ? 2 : 0) | (extra  &&  file->is_version_atleast(122, 24) ? 4 : 0) | (city_board  &&  file->is_version_atleast(122, 26) ? 8 : 0);
		file->rdwr_byte(flags);
		no_standing = (flags & 1) != 0;
		no_overcrowding = (flags & 2) != 0;
		extra = (flags & 4) != 0  &&  file->is_version_atleast(122, 24);
		city_board = (flags & 8) != 0  &&  file->is_version_atleast(122, 26);
	}
	else if(  file->is_loading()  ) {
		no_standing = false;
		no_overcrowding = false;
		extra = false;
		city_board = false;
	}
	if(file->is_loading()) {
		editing_finished = true;
	}
	if(current_stop>=entries.get_count()  ) {
		if (!entries.empty()) {
			dbg->error("schedule_t::rdwr()","current_stop %i >count %i => current_stop = 0", current_stop, entries.get_count() );
		}
		current_stop = 0;
	}
}


void schedule_t::rotate90( sint16 y_size )
{
	// now we have to rotate all entries ...
	FOR(minivec_tpl<schedule_entry_t>, & i, entries) {
		i.pos.rotate90(y_size);
	}
}


/**
 * compare this schedule (schedule) with another, passed in schedule
 */
bool schedule_t::matches(karte_t *welt, const schedule_t *schedule)
{
	if(  schedule == NULL  ) {
		return false;
	}
	// same pointer => equal!
	if(  this==schedule  ) {
		return true;
	}
	// no match for empty schedules
	if(  schedule->entries.empty()  ||  entries.empty()  ) {
		return false;
	}
	// now we have to check all entries ...
	// we need to do this that complicated, because the last stop may make the difference
	uint16 f1=0, f2=0;
	while(  f1+f2<entries.get_count()+schedule->entries.get_count()  ) {
		if(f1<entries.get_count()  &&  f2<schedule->entries.get_count()  &&  schedule->entries[(uint8)f2].pos == entries[(uint8)f1].pos) {
			// minimum_loading/waiting ignored: identical
			f1++;
			f2++;
		}
		else {
			bool ok = false;
			if(  f1<entries.get_count()  ) {
				grund_t *gr1 = welt->lookup(entries[(uint8)f1].pos);
				if(  gr1  &&  gr1->get_depot()  ) {
					// skip depot
					f1++;
					ok = true;
				}
			}
			if(  f2<schedule->entries.get_count()  ) {
				grund_t *gr2 = welt->lookup(schedule->entries[(uint8)f2].pos);
				if(  gr2  &&  gr2->get_depot()  ) {
					ok = true;
					f2++;
				}
			}
			// no depot but different => do not match!
			if(  !ok  ) {
				/* in principle we could also check for same halt; but this is dangerous,
				 * since a rebuilding of a single square might change that
				 */
				return false;
			}
		}
	}
	return f1==entries.get_count()  &&  f2==schedule->entries.get_count();
}



/**
 * Ordering based on halt id
 */
class HaltIdOrdering
{
public:
	bool operator()(const halthandle_t& a, const halthandle_t& b) const { return a.get_id() < b.get_id(); }
};


/**
 * compare this schedule (schedule) with another, ignoring order and exact positions and waypoints
 */
bool schedule_t::similar( const schedule_t *schedule, const player_t *player )
{
	if(  schedule == NULL  ) {
		return false;
	}
	// same pointer => equal!
	if(  this == schedule  ) {
		return true;
	}
	// unequal count => not equal
	const uint8 min_count = min( schedule->entries.get_count(), entries.get_count() );
	if(  min_count == 0  ) {
		return false;
	}
	// now we have to check all entries: So we add all stops to a vector we will iterate over
	vector_tpl<halthandle_t> halts;
	for(  uint8 idx = 0;  idx < this->entries.get_count();  idx++  ) {
		koord3d p = this->entries[idx].pos;
		halthandle_t halt = haltestelle_t::get_halt( p, player );
		if(  halt.is_bound()  ) {
			halts.insert_unique_ordered( halt, HaltIdOrdering() );
		}
	}
	vector_tpl<halthandle_t> other_halts;
	for(  uint8 idx = 0;  idx < schedule->entries.get_count();  idx++  ) {
		koord3d p = schedule->entries[idx].pos;
		halthandle_t halt = haltestelle_t::get_halt( p, player );
		if(  halt.is_bound()  ) {
			other_halts.insert_unique_ordered( halt, HaltIdOrdering() );
		}
	}
	// now compare them
	if(  other_halts.get_count() != halts.get_count()  ) {
		return false;
	}
	// number of unique halt similar => compare them now
	for(  uint32 idx = 0;  idx < halts.get_count();  idx++  ) {
		if(  halts[idx] != other_halts[idx]  ) {
			return false;
		}
	}
	return true;
}



void schedule_t::add_return_way()
{
	if(  entries.get_count()<127  &&  entries.get_count()>1  ) {
		// fork, through trains: a stop passed between entries i and i+1 is passed going back after the copy of i+1
		// (and after the last entry, which now turns back), so each copy takes the passed stop of the entry before it
		const uint8 count = entries.get_count();
		const koord3d last_passes = entries[count-2].passes;
		for(  uint8 maxi=count-2;  maxi>0;  maxi--  ) {
			// (a copy first: appending may move the entries, and theirs texts with them)
			schedule_entry_t entry = entries[maxi];
			entry.passes = entries[maxi-1].passes;
			entries.append(entry);
		}
		entries[count-1].passes = last_passes;
	}
}


bool schedule_t::duplicate_entries()
{
	const uint8 count = entries.get_count();
	if(  count > 127  ) {
		// stored in minivec, so we have to avoid adding too many
		return false;
	}
	for(  uint8 i=0;  i<count;  i++  ) {
		// (a copy first, as above)
		const schedule_entry_t entry = entries[i];
		entries.append(entry);
	}
	return true;
}



void schedule_t::sprintf_schedule( cbuffer_t &buf ) const
{
	// fork: the type is followed by the standing/overcrowding flags
	buf.printf("%u|%d,%d|", current_stop, (int)get_type(), (no_standing ? 1 : 0) | (no_overcrowding ? 2 : 0) | (extra ? 4 : 0) | (city_board ? 8 : 0));
	FOR(minivec_tpl<schedule_entry_t>, const& i, entries) {
		buf.printf("%s,%i,%i,%i,%i,%i,%i,%i", i.pos.get_str(), (int)i.minimum_loading, (int)i.waiting_time_shift, (int)i.waiting_time, (int)i.departure_interval, (int)i.departure_offset, (int)i.stop_type, (int)i.extra_offset_count);
		for(  uint8 k=0;  k<i.extra_offset_count;  k++  ) {
			buf.printf(",%i", (int)i.extra_offsets[k]);
		}
		buf.printf(",%i,%i,%i", (int)i.couple_line_id, (int)i.couple_max_wait, (int)i.departure_window);
		// fork: board texts, with the separators escaped
		buf.printf(",%i", (int)i.board_auto);
		for(  int k=0;  k<schedule_entry_t::MAX_BOARD_TEXTS;  k++  ) {
			buf.append(",");
			for(  const char *c = i.has_board_text(k) ? i.board_text[k].c_str() : "";  *c;  c++  ) {
				if(  *c==','  ||  *c=='|'  ||  *c=='%'  ) {
					buf.printf("%%%02X", (unsigned)(uint8)*c);
				}
				else {
					buf.append(c, 1);
				}
			}
		}
		// fork: through trains
		buf.printf(",%i,%i,%i,%i", (int)i.change_point, (int)i.passes.x, (int)i.passes.y, (int)i.passes.z);
		buf.append("|");
	}
}


bool schedule_t::sscanf_schedule( const char *ptr )
{
	const char *p = ptr;
	// first: clear current schedule
	while (!entries.empty()) {
		remove();
	}
	if ( p == NULL  ||  *p == 0) {
		// empty string
		return false;
	}
	//  first get current_stop pointer
	current_stop = atoi( p );
	while(  *p  &&  *p!='|'  ) {
		p++;
	}
	if(  *p!='|'  ) {
		dbg->error( "schedule_t::sscanf_schedule()","incomplete entry termination!" );
		return false;
	}
	p++;
	//  then schedule type
	int type = atoi( p );
	//  .. check for correct type
	if(  type != (int)get_type()) {
		dbg->error( "schedule_t::sscanf_schedule()","schedule has wrong type (%d)! should have been %d.", type, get_type() );
		return false;
	}
	no_standing = false;
	no_overcrowding = false;
	extra = false;
	city_board = false;
	while(  *p  &&  *p!='|'  ) {
		if(  *p==','  ) {
			// fork: standing/overcrowding flags, extra service, city board
			const int flags = atoi( p+1 );
			no_standing = (flags & 1) != 0;
			no_overcrowding = (flags & 2) != 0;
			extra = (flags & 4) != 0;
			city_board = (flags & 8) != 0;
		}
		p++;
	}
	if(  *p!='|'  ) {
		dbg->error( "schedule_t::sscanf_schedule()","incomplete entry termination!" );
		return false;
	}
	p++;
	// now scan the entries: nine fixed values, then the number of extra offsets and those offsets,
	// then the coupling line and its maximum wait, then the departure window, then the board texts
	while(  *p>0  ) {
		const int max_values = 20 + schedule_entry_t::MAX_EXTRA_OFFSETS;
		sint32 values[max_values];
		const char *fields[max_values];
		int count = 0;
		while(  *p  &&  *p != '|'  ) {
			if(  count < max_values  ) {
				values[count] = atoi( p );
				fields[count] = p;
			}
			count ++;
			while(  *p  &&  (*p!=','  &&  *p!='|')  ) {
				p++;
			}
			if(  *p == ','  ) {
				p++;
				if(  *p == '|'  &&  count < max_values  ) {
					// an empty last field (an empty board text)
					values[count] = 0;
					fields[count] = p;
					count ++;
				}
			}
		}
		if(  *p != '|'  ) {
			dbg->error( "schedule_t::sscanf_schedule()","incomplete entry termination!" );
			return false;
		}
		p++;
		if(  count < 9  ) {
			dbg->error( "schedule_t::sscanf_schedule()","incomplete string!" );
			return false;
		}
		// ok, now we have a complete entry
		schedule_entry_t entry(koord3d(values[0], values[1], values[2]), values[3], values[4], values[5], values[6], values[7], values[8]);
		const int extra_count = count > 9 ? min( (int)values[9], (int)schedule_entry_t::MAX_EXTRA_OFFSETS ) : 0;
		if(  count > 10  ) {
			uint16 offsets[schedule_entry_t::MAX_EXTRA_OFFSETS];
			uint8 n = 0;
			for(  int k=10;  k<count  &&  k<max_values  &&  n<extra_count;  k++  ) {
				offsets[n++] = (uint16)values[k];
			}
			entry.set_extra_offsets( offsets, n );
		}
		if(  count >= 12 + extra_count  &&  12 + extra_count <= max_values  ) {
			entry.couple_line_id = (uint16)values[10 + extra_count];
			entry.couple_max_wait = (uint16)values[11 + extra_count];
		}
		if(  count >= 13 + extra_count  &&  13 + extra_count <= max_values  ) {
			entry.departure_window = (uint16)values[12 + extra_count];
		}
		if(  count >= 16 + extra_count  &&  16 + extra_count <= max_values  ) {
			// fork: board texts, unescaped
			entry.board_auto = (uint8)values[13 + extra_count];
			for(  int k=0;  k<schedule_entry_t::MAX_BOARD_TEXTS;  k++  ) {
				char text[256];
				size_t n = 0;
				for(  const char *c = fields[14 + extra_count + k];  *c  &&  *c!=','  &&  *c!='|'  &&  n+1 < sizeof(text);  c++  ) {
					if(  *c=='%'  &&  c[1]  &&  c[2]  ) {
						const char hex[3] = { c[1], c[2], 0 };
						text[n++] = (char)strtol( hex, NULL, 16 );
						c += 2;
					}
					else {
						text[n++] = *c;
					}
				}
				text[n] = 0;
				entry.board_text[k] = n ? text : NULL;
			}
		}
		if(  count >= 20 + extra_count  &&  20 + extra_count <= max_values  ) {
			// fork: through trains
			entry.change_point = values[16 + extra_count] != 0;
			entry.passes = koord3d( values[17 + extra_count], values[18 + extra_count], values[19 + extra_count] );
		}
		entries.append(entry);
	}
	sanitize_stop_types();
	return true;
}


bool schedule_t::is_rail() const
{
	const waytype_t wt = get_waytype();
	return wt == track_wt  ||  wt == monorail_wt  ||  wt == maglev_wt  ||  wt == narrowgauge_wt;
}


bool schedule_t::has_planning_cuts() const
{
	FOR(minivec_tpl<schedule_entry_t>, const& e, entries) {
		if(  e.cuts_planning()  ) {
			return true;
		}
	}
	return false;
}


bool schedule_t::allows_coupling() const
{
	const waytype_t wt = get_waytype();
	return wt == track_wt  ||  wt == tram_wt  ||  wt == monorail_wt  ||  wt == maglev_wt  ||  wt == narrowgauge_wt;
}


bool schedule_t::allows_hold() const
{
	return allows_coupling()  ||  get_waytype() == road_wt;
}


void schedule_t::sanitize_stop_types()
{
	FOR( minivec_tpl<schedule_entry_t>, &entry, entries ) {
		if(  entry.stop_type == schedule_entry_t::hold  &&  !allows_hold()  ) {
			entry.stop_type = schedule_entry_t::regular;
		}
		if(  !allows_coupling()  ) {
			entry.couple_line_id = 0;
			entry.couple_max_wait = 0;
		}
	}
}


uint8 schedule_entry_t::get_departure_offsets(uint16 *out) const
{
	if(  departure_interval == 0  ) {
		return 0;
	}
	uint8 n = 0;
	out[n++] = departure_offset < departure_interval ? departure_offset : departure_interval - 1;
	for(  uint8 k=0;  k<extra_offset_count  &&  k<MAX_EXTRA_OFFSETS;  k++  ) {
		const uint16 o = extra_offsets[k];
		if(  o >= departure_interval  ) {
			continue;
		}
		// insert sorted, skip duplicates
		uint8 i = 0;
		while(  i < n  &&  out[i] < o  ) {
			i ++;
		}
		if(  i < n  &&  out[i] == o  ) {
			continue;
		}
		for(  uint8 j=n;  j>i;  j--  ) {
			out[j] = out[j-1];
		}
		out[i] = o;
		n ++;
	}
	return n;
}


uint16 schedule_entry_t::get_auto_departure_window() const
{
	uint16 offsets[MAX_EXTRA_OFFSETS + 1];
	const uint8 n = get_departure_offsets( offsets );
	if(  n == 0  ) {
		return 0;
	}
	// the gap over the end of the cycle, then the gaps within it
	uint16 gap = departure_interval - offsets[n-1] + offsets[0];
	for(  uint8 k=1;  k<n;  k++  ) {
		gap = min( gap, offsets[k] - offsets[k-1] );
	}
	return gap / 2;
}


void schedule_entry_t::set_extra_offsets(const uint16 *offsets, uint8 count)
{
	extra_offset_count = 0;
	for(  uint8 k=0;  k<count  &&  extra_offset_count<MAX_EXTRA_OFFSETS;  k++  ) {
		const uint16 o = offsets[k];
		if(  departure_interval > 0  &&  o >= departure_interval  ) {
			continue;
		}
		if(  o == departure_offset  ) {
			continue;
		}
		// insert sorted, skip duplicates
		uint8 i = 0;
		while(  i < extra_offset_count  &&  extra_offsets[i] < o  ) {
			i ++;
		}
		if(  i < extra_offset_count  &&  extra_offsets[i] == o  ) {
			continue;
		}
		for(  uint8 j=extra_offset_count;  j>i;  j--  ) {
			extra_offsets[j] = extra_offsets[j-1];
		}
		extra_offsets[i] = o;
		extra_offset_count ++;
	}
}


uint32 schedule_entry_t::get_waiting_ticks() const
{
	const karte_t *welt = world();
	const sint32 minutes_per_month = welt->get_settings().get_minutes_per_month();
	if(  waiting_time > 0  &&  minutes_per_month > 0  ) {
		return (uint32)( ((sint64)welt->ticks_per_world_month * waiting_time) / minutes_per_month );
	}
	if(  waiting_time_shift > 0  ) {
		return welt->ticks_per_world_month >> (16 - waiting_time_shift);
	}
	return 0;
}


void schedule_t::append_minutes( cbuffer_t &buf, uint16 minutes )
{
	if(  minutes >= 60  ) {
		if(  minutes % 60 == 0  ) {
			buf.printf( "%dh", minutes / 60 );
		}
		else {
			buf.printf( "%dh%02d", minutes / 60, minutes % 60 );
		}
	}
	else {
		buf.printf( "%d'", minutes );
	}
}


void schedule_t::append_timetable( cbuffer_t &buf, schedule_entry_t const& entry )
{
	if(  entry.has_timetable()  ) {
		buf.append("[");
		append_minutes( buf, entry.departure_interval );
		if(  entry.extra_offset_count > 0  ) {
			// several departures per cycle: plain minutes, e.g. [1h+1,11,31,41]
			uint16 offsets[schedule_entry_t::MAX_EXTRA_OFFSETS + 1];
			const uint8 n = entry.get_departure_offsets( offsets );
			for(  uint8 k=0;  k<n;  k++  ) {
				buf.printf( "%c%d", k == 0 ? '+' : ',', offsets[k] );
			}
		}
		else if(  entry.departure_offset > 0  ) {
			buf.append("+");
			append_minutes( buf, entry.departure_offset );
		}
		if(  entry.has_departure_window()  ) {
			// set by hand: how late it may still leave, e.g. [1h+30' late 15']
			buf.append(" late ");
			append_minutes( buf, entry.departure_window );
		}
		buf.append("]");
	}
}


const char *schedule_entry_t::get_stop_type_name(uint8 stop_type)
{
	switch(  stop_type  ) {
		case terminal:    return "Terminal";
		case all_off:     return "All off";
		case only_load:   return "Only load";
		case only_unload: return "Only unload";
		case hold:        return "Hold";
		default:          return "Regular stop";
	}
}


void schedule_t::append_stop_type( cbuffer_t &buf, schedule_entry_t const& entry )
{
	if(  entry.stop_type != schedule_entry_t::regular  ) {
		buf.printf( "[%s]", translator::translate( schedule_entry_t::get_stop_type_name( entry.stop_type ) ) );
	}
}


void schedule_t::gimme_stop_name(cbuffer_t& buf, karte_t* welt, player_t const* const player_, schedule_entry_t const& entry, int const max_chars)
{
	const char *p;
	halthandle_t halt = haltestelle_t::get_halt(entry.pos, player_);
	if(halt.is_bound()) {
		if (entry.minimum_loading != 0  &&  max_chars <= 0) {
			buf.printf("%d%% ", entry.minimum_loading);
		}
		p = halt->get_name();
	}
	else {
		const grund_t* gr = welt->lookup(entry.pos);
		if(gr==NULL) {
			p = translator::translate("Invalid coordinate");
		}
		else if(gr->get_depot() != NULL) {
			p = translator::translate("Depot");
		}
		else {
			p = translator::translate("Wegpunkt");
		}
	}
	// finally append
	if(max_chars > 0  &&  strlen(p)>(unsigned)max_chars) {
		buf.printf("%.*s...", max_chars - 3, p);
	}
	else {
		buf.append(p);
	}
	// position (when no length restriction)
	if (max_chars <= 0) {
		buf.printf(" (%s)", entry.pos.get_str());
	}
}


const char *schedule_t::get_board_text(uint8 entry, uint8 what, uint8 *from, bool skip_self) const
{
	const uint8 n = entries.get_count();
	if(  from  ) {
		*from = 255;
	}
	if(  entry >= n  ) {
		return NULL;
	}
	for(  uint8 k = skip_self ? 1 : 0;  k < n;  k++  ) {
		const uint8 i = (entry + n - k) % n;
		if(  entries[i].sets_board_text( what )  ) {
			if(  from  ) {
				*from = i;
			}
			if(  entries[i].is_board_none( what )  ) {
				return "";
			}
			return entries[i].has_board_text( what )  &&  !entries[i].is_board_auto( what ) ? entries[i].board_text[what].c_str() : NULL;
		}
	}
	return NULL;
}


void schedule_t::append_board_texts( cbuffer_t &buf, schedule_entry_t const& entry )
{
	cbuffer_t parts;
	if(  entry.is_board_none( schedule_entry_t::BOARD_LINE )  ) {
		parts.append( translator::translate("no line number") );
	}
	else if(  entry.board_auto & (1 << schedule_entry_t::BOARD_LINE)  ) {
		parts.append( translator::translate("line automatic") );
	}
	else if(  entry.has_board_text( schedule_entry_t::BOARD_LINE )  ) {
		parts.printf( translator::translate("line %s"), entry.board_text[schedule_entry_t::BOARD_LINE].c_str() );
	}
	if(  entry.board_auto & (1 << schedule_entry_t::BOARD_DESTINATION)  ) {
		if(  parts.len()  ) {
			parts.append( ", " );
		}
		parts.append( translator::translate("destination automatic") );
	}
	else if(  entry.has_board_text( schedule_entry_t::BOARD_DESTINATION )  ) {
		if(  parts.len()  ) {
			parts.append( ", " );
		}
		parts.printf( translator::translate("to %s"), entry.board_text[schedule_entry_t::BOARD_DESTINATION].c_str() );
	}
	if(  parts.len()  ) {
		buf.printf( " {%s}", (const char *)parts );
	}
}
