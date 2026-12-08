/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef NETWORK_LIVE_SERVER_H
#define NETWORK_LIVE_SERVER_H


#include "../simtypes.h"

class karte_t;


/**
 * Fork: the save viewer (tools/saveviewer), served live by the running game, with live departure boards.
 *
 * A small HTTP server on localhost (env_t::live_viewer_port, simuconf.tab live_viewer_port, 0 = off;
 * live_viewer_lan = 1 also answers other computers of the network). It runs in the main thread: poll() is called
 * from every round of karte_t::interactive, accepts, reads and answers without blocking, so the game never waits
 * for a browser, and every answer reads the world as it is between two steps.
 *
 * The viewer's files are built into the program (network/live_viewer_files.cc, made by tools/saveviewer/embed.py).
 * Answers (GET only, nothing in the game can be changed):
 * - /, /viewer.css, /js/... the viewer
 * - /api/info: the clock, and the state of the snapshot
 * - /api/snapshot/start: begins a snapshot: the whole export (as -export writes it), built in slices of a few
 *   milliseconds between frames (the owner's game: about 12 s of work, spread over about 25 s while it runs on)
 * - /api/snapshot.json: the finished snapshot, gzip compressed
 * - /api/stop?id=N: one stop's departure boards now (as the export's stops[].boards), a millisecond
 * - /api/stops: the stops with a passenger board
 * - /api/live[?convoys=1]: the clock, and every convoy's position and state
 * Not in network games and batch modes (karte_t::interactive is not run there, or poll() returns at once).
 */
class live_server_t
{
public:
	/// one round: new connections, requests, answers, a slice of the snapshot; cheap when nothing happens
	static void poll( karte_t *welt );

	/// the world goes away (a game is loaded, a new map made): the snapshot and its job are dropped
	static void world_destroyed();

	/// the address the viewer answers at, "" when it is off
	static const char *get_url();
};

#endif
