/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef NETWORK_LIVE_VIEWER_FILES_H
#define NETWORK_LIVE_VIEWER_FILES_H


#include "../simtypes.h"


/// fork: a file of the save viewer (tools/saveviewer), built into the program for the live viewer
struct live_viewer_file_t
{
	const char *path;             ///< as served, without the leading slash: "index.html", "js/ui.js"
	const char *type;             ///< Content-Type
	const char *const *pieces;    ///< the text, in pieces (MSVC takes no string literal over 64 KiB)
	uint32 piece_count;
};

/// the file at path (no leading slash), NULL if there is none; in network/live_viewer_files.cc,
/// which tools/saveviewer/embed.py writes
const live_viewer_file_t *live_viewer_find( const char *path );

#endif
