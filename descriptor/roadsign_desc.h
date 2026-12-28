/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef DESCRIPTOR_ROADSIGN_DESC_H
#define DESCRIPTOR_ROADSIGN_DESC_H


#include "obj_base_desc.h"
#include "image_list.h"
#include "skin_desc.h"
#include "../dataobj/ribi.h"
#include "../simtypes.h"
#include "../network/checksum.h"


/**
 * Road signs
 *
 * Child nodes:
 *  0   Name
 *  1   Copyright
 *  2   Image list
 */
class roadsign_desc_t : public obj_desc_transport_infrastructure_t {
	friend class roadsign_reader_t;

private:
	uint16 flags;

	sint8 offset_left; // default 14

	uint16 min_speed; // 0 = no min speed

public:
	enum types {
		NONE                  = 0,
		ONE_WAY               = 1U << 0,
		CHOOSE_SIGN           = 1U << 1,
		PRIVATE_ROAD          = 1U << 2,
		SIGN_SIGNAL           = 1U << 3,
		SIGN_PRE_SIGNAL       = 1U << 4,
		ONLY_BACKIMAGE        = 1U << 5,
		SIGN_LONGBLOCK_SIGNAL = 1U << 6,
		END_OF_CHOOSE_AREA    = 1U << 7,
		SIGN_PRIORITY_SIGNAL  = 1U << 8,
		PLATFORM_SIGNAL       = 1U << 9,  // fork: exit signal of a station track (with SIGN_SIGNAL)
		STATION_BOUNDARY      = 1U << 10, // fork: sign where a single-track line enters a station
		BLOCK_POST            = 1U << 11, // fork: block signal on a single-track line (with SIGN_SIGNAL)
		AUTOBLOCK             = 1U << 12, // fork: automatic block signal, red, yellow or green by its block (with SIGN_SIGNAL)
		PLATFORM_DISPLAY      = 1U << 13, // fork: platform display, the game draws the next departure (simplatform.h)
		TRACK_SIGN            = 1U << 14, // fork: track or stand sign, the game draws the number and the lines
		FACES_EXIT            = 1U << 15  // fork: no entry sign on a road, faces whoever comes in where the one-way traffic leaves
	};

	image_id get_image_id(ribi_t::dir dir) const
	{
		image_t const* const image = get_child<image_list_t>(2)->get_image(dir);
		return image != NULL ? image->get_id() : IMG_EMPTY;
	}

	uint16 get_count() const { return get_child<image_list_t>(2)->get_count(); }

	skin_desc_t const* get_cursor() const { return get_child<skin_desc_t>(3); }

	uint16 get_min_speed() const { return min_speed; }

	bool is_single_way() const { return (flags & ONE_WAY) != 0; }

	bool is_private_way() const { return (flags & PRIVATE_ROAD) != 0; }

	//  return true for a traffic light
	// (fork: a station boundary with more images is an entry signal showing aspects, see roadsign_t::shows_aspects)
	bool is_traffic_light() const { return (get_count() > 4)  &&  !is_station_boundary(); }

	// fork: red, green and yellow images for N,S,W,E: a choose signal with exactly 12 images (stock uses
	// 16 or more for track with catenary, pak128.cs has 20 and 24), a station boundary with 12 or 24
	bool has_yellow_aspect() const { return get_count()==12  ||  (is_station_boundary()  &&  get_count()==24); }

	bool is_choose_sign() const { return (flags & CHOOSE_SIGN) != 0; }

	//  return true for signal
	bool is_simple_signal() const { return (flags & (
		SIGN_SIGNAL |
		SIGN_PRE_SIGNAL |
		SIGN_PRIORITY_SIGNAL |
		SIGN_LONGBLOCK_SIGNAL |
		PLATFORM_SIGNAL |
		BLOCK_POST |
		CHOOSE_SIGN)) == SIGN_SIGNAL; }

	//  return true for presignal
	bool is_pre_signal() const { return (flags & SIGN_PRE_SIGNAL) != 0; }

	//  return true for priority signal
	bool is_priority_signal() const { return (flags & SIGN_PRIORITY_SIGNAL) != 0; }

	//  return true for single track section signal
	bool is_longblock_signal() const { return (flags & SIGN_LONGBLOCK_SIGNAL) != 0; }

	bool is_end_choose_signal() const { return (flags & END_OF_CHOOSE_AREA) != 0; }

	// fork: one-way exit signal of a station track; it never makes the track one-way
	bool is_platform_signal() const { return (flags & PLATFORM_SIGNAL) != 0; }

	// fork: one-way block signal (hradlo) on a single-track line; it never makes the track one-way
	bool is_block_post() const { return (flags & BLOCK_POST) != 0; }

	// fork: automatic block signal (autoblok): a plain signal that shows its block's aspect, see signal_t::refresh_autoblock
	bool is_autoblock() const { return (flags & AUTOBLOCK) != 0; }

	// fork: one-way signal that leaves the track two-way (platform signal or block post)
	bool is_directional_signal() const { return (flags & (PLATFORM_SIGNAL | BLOCK_POST)) != 0; }

	// fork: where a single-track line enters a station (lichobeznikova tabulka)
	bool is_station_boundary() const { return (flags & STATION_BOUNDARY) != 0; }

	// fork: a no entry sign: its picture goes by where the road leaves the tile, not by where the traffic comes from (they
	// differ on a bend). Pictures 0-3 (N, S, W, E) are named by the traffic on a straight road. Also for a choose sign: it is
	// for vehicles that leave the tile towards dir, so its readers come from the other end too
	bool faces_exit() const { return (flags & FACES_EXIT) != 0; }

	// fork: one way and no entry on one tile: pictures 0-3 show both posts on a straight road, and each sign alone comes as
	// a part, 0-3 one way, 4-7 no entry. The parts are kept behind cursor and icon, where older programs don't look: with
	// more than four pictures they would take the sign for a traffic light and open the street both ways
	bool has_parts() const { return faces_exit()  &&  get_cursor()!=NULL  &&  get_cursor()->get_count()>=10; }
	image_id get_part_image_id(uint8 i) const { return get_cursor()->get_image_id( 2 + i ); }

	// fork, platforms: a display or a track/stand sign at a stop; no effect on vehicles
	bool is_platform_display() const { return (flags & PLATFORM_DISPLAY) != 0; }
	bool is_track_sign() const { return (flags & TRACK_SIGN) != 0; }
	bool is_platform_object() const { return (flags & (PLATFORM_DISPLAY | TRACK_SIGN)) != 0; }

	bool is_signal_type() const
	{
		return (flags&(
				SIGN_SIGNAL |
				SIGN_PRE_SIGNAL |
				SIGN_PRIORITY_SIGNAL |
				SIGN_LONGBLOCK_SIGNAL)
			) != 0;
	}

	uint16 get_flags() const { return flags; }

	sint8 get_offset_left() const { return offset_left; }

	void calc_checksum(checksum_t *chk) const
	{
		obj_desc_transport_infrastructure_t::calc_checksum(chk);
		chk->input(flags);
		chk->input(min_speed);
	}
};

ENUM_BITSET(roadsign_desc_t::types)

#endif
