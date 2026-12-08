/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef DATAOBJ_SAVEGAME_EXPORT_H
#define DATAOBJ_SAVEGAME_EXPORT_H


#include <stddef.h>
#include "../simtypes.h"
#include "../halthandle_t.h"

class karte_t;
class savegame_export_job_t;


/// where the export's JSON goes: a file, or memory (the live viewer, see network/live_server.h)
class json_sink_t
{
public:
	virtual ~json_sink_t() {}
	/// @return false on an error (the export then fails)
	virtual bool write( const char *p, size_t n ) = 0;
};


/**
 * A growing buffer in memory, compressed as gzip as it fills when asked (the live viewer sends the snapshot
 * compressed: about a tenth of its size).
 */
class json_memory_sink_t : public json_sink_t
{
	char *data;
	size_t len, cap;
	void *zs;   // z_stream, when compressing
	bool failed;

	bool reserve( size_t more );

public:
	json_memory_sink_t( bool gzip );
	~json_memory_sink_t();

	bool write( const char *p, size_t n ) OVERRIDE;

	/// ends the gzip stream; call once, after the last write
	bool finish();

	const char *get_data() const { return data; }
	size_t get_size() const { return len; }

	/// hands the buffer over to the caller (free() it), the sink is empty afterwards
	char *release();
};


/**
 * Dumps the state of a loaded game as JSON.
 * Used by the command line switch -export, which writes the file and quits, and by the live viewer
 * (network/live_server.h), which builds the same JSON in slices while the game runs.
 */
class savegame_export_t
{
public:
	/**
	 * Writes the whole game state as one JSON object to path.
	 * @param welt the loaded world
	 * @param save_name name of the savegame as given to -load (may be NULL)
	 * @param path absolute or relative file name of the JSON file to create
	 * @return true if the file was written completely
	 */
	static bool write_json( karte_t *welt, const char *save_name, const char *path );

	/**
	 * The same JSON in steps: start a job, call step_job until it returns true, then delete it.
	 * Between steps the game runs on; every object is looked up anew by its handle, so a line, stop or convoy
	 * removed meanwhile is left out (the snapshot is not of one moment, but of the few seconds it takes).
	 * A job must be deleted before the world it reads is destroyed.
	 */
	static savegame_export_job_t *start_job( karte_t *welt, const char *save_name, json_sink_t *sink );
	/// works for about budget_ms; @return true when the JSON is complete (or failed: job_ok)
	static bool step_job( savegame_export_job_t *job, uint32 budget_ms );
	static bool job_ok( const savegame_export_job_t *job );
	/// 0..100, by the time the parts took on the owner's game
	static int job_progress( const savegame_export_job_t *job );
	static void delete_job( savegame_export_job_t *job );

	/// one stop: id, name, the clock, and its departure boards as in the export's stops[].boards
	static bool write_stop_boards_json( karte_t *welt, halthandle_t halt, json_sink_t *sink );

	/// every stop with a passenger board: id, name, which boards it has (for the board page's chooser)
	static bool write_stop_list_json( karte_t *welt, json_sink_t *sink );

	/// the clock and every convoy's position and state (a few keys of the export's convoys[]), cheap enough to ask for every few seconds
	static bool write_live_json( karte_t *welt, json_sink_t *sink, bool convoys );
};

#endif
