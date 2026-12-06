/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#ifndef TESTS_FORK_TOWN_RESTORE_H
#define TESTS_FORK_TOWN_RESTORE_H


// fork, test harness: put a deleted town back from an older save of the same game (see fork_town_restore.cc)
bool town_capture(const char *file_name, const char *town_name, void (*log)(const char *, ...));
bool town_restore(const char *file_name, bool apply, void (*log)(const char *, ...));
bool town_verify(const char *file_name, void (*log)(const char *, ...));

#endif
