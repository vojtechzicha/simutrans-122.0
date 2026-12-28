/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

#include <string>
#include <string.h>
#include <stdlib.h>

#ifndef _WIN32
#	include <dirent.h>
#	include <algorithm>
#	include <vector>
#	ifdef __APPLE__
#		include <CoreFoundation/CoreFoundation.h>
#	endif
#else
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <windows.h>
#	include <io.h>
#endif

#include "../simdebug.h"
#include "../simmem.h"
#include "../simtypes.h"
#include "simstring.h"
#include "../unicode.h"
#include "searchfolder.h"


#ifndef _WIN32
/*
 * Fork: Windows lists a folder in NTFS order (names compared by UTF-16 code unit after upper-casing
 * them), readdir() in no order at all (APFS: hash order, names decomposed). Paks are read in the
 * order of the list, and in a pakset with doubled objects the copy read last wins, so a Mac loaded
 * other objects than Windows and the owner's saves from Windows crashed while loading. Sort the
 * entries as NTFS does: the name composed (NFC, as Windows stores it), then upper-cased.
 */
static uint16 ntfs_upcase(uint16 c)
{
	if(  c >= 'a'  &&  c <= 'z'  ) {
		return c - 32;
	}
	if(  c >= 0xE0  &&  c <= 0xFE  &&  c != 0xF7  ) {
		return c - 32;
	}
	if(  c == 0xFF  ) {
		return 0x178;
	}
	// Latin Extended-A: pairs of capital and small letter
	if(  (c >= 0x100  &&  c <= 0x137)  ||  (c >= 0x14A  &&  c <= 0x177)  ) {
		return c & ~1;
	}
	if(  (c >= 0x139  &&  c <= 0x148)  ||  (c >= 0x179  &&  c <= 0x17E)  ) {
		return (c & 1) ? c : c - 1;
	}
	return c;
}


static std::u16string ntfs_sort_key(const char *name)
{
	std::u16string key;
#ifdef __APPLE__
	if(  CFStringRef str = CFStringCreateWithCString( kCFAllocatorDefault, name, kCFStringEncodingUTF8 )  ) {
		CFMutableStringRef nfc = CFStringCreateMutableCopy( kCFAllocatorDefault, 0, str );
		CFRelease( str );
		CFStringNormalize( nfc, kCFStringNormalizationFormC );
		const CFIndex len = CFStringGetLength( nfc );
		std::vector<UniChar> buf( len );
		CFStringGetCharacters( nfc, CFRangeMake( 0, len ), buf.data() );
		CFRelease( nfc );
		for(  CFIndex i = 0;  i < len;  i++  ) {
			key += (char16_t)ntfs_upcase( buf[i] );
		}
		return key;
	}
#endif
	utf8_decoder_t decoder( (utf8 const *)name );
	while(  decoder.has_next()  ) {
		utf32 c = decoder.next();
		if(  c >= 0x10000  ) {
			c -= 0x10000;
			key += (char16_t)(0xD800 + (c >> 10));
			key += (char16_t)(0xDC00 + (c & 0x3FF));
		}
		else {
			key += (char16_t)ntfs_upcase( (uint16)c );
		}
	}
	return key;
}


static bool ntfs_order( const std::pair<std::u16string, char *> &a, const std::pair<std::u16string, char *> &b )
{
	return a.first < b.first;
}
#endif

/*
 *
 *  Description:
 *      If filepath ends with a slash, search for all files in the
 *      directory having the given extension.
 *      If filepath does not end with a slash and it also doesn't contain
 *      a dot after the last slash, then append extension to filepath and
 *      search for it.
 * Otherwise searches directly for filepath.
 *
 * No wildcards please!
 */
void searchfolder_t::add_entry(const std::string &path, const char *entry, const bool prepend)
{
	const size_t entry_len = strlen(entry);
	char *c = MALLOCN(char, path.length() + entry_len + 1);

	if(prepend) {
		sprintf(c,"%s%s",path.c_str(),entry);
	}
	else{
		sprintf(c,"%s",entry);
	}
	files.append(c);
}


void searchfolder_t::clear_list()
{
	FOR(vector_tpl<char*>, const i, files) {
		free(i);
	}
	files.clear();
}


int searchfolder_t::search(const std::string &filepath, const std::string &extension, const bool only_directories, const bool prepend_path)
{
	clear_list();
	return search_path(filepath, extension, only_directories, prepend_path);
}


int searchfolder_t::search_path(const std::string &filepath, const std::string &extension, const bool only_directories, const bool prepend_path)
{
	std::string path(filepath);
	std::string name;
	std::string lookfor;
	std::string ext;

#ifdef _WIN32
	// since we assume hardcoded path are using / we need to correct this for windows
	for(  uint i=0;  i<path.size();  i++  ) {
		if(  path[i]=='\\'  ) {
			path[i] = '/';
		}
	}
#endif

	if(extension.empty()) {
		//path=name;
		name = std::string("*");
		ext = std::string("");
	}
	else if(path[path.size() - 1] == '/') {
		// Look for a directory
		name = "*";
		ext = std::string(".") + extension;
	}
	else {
		int slash = path.rfind('/');
		int dot = path.rfind('.');

		if(dot == -1 || dot < slash) {
			// Look for a file with default extension
			name = path.substr(slash + 1, std::string::npos);
			path = path.substr(0, slash + 1);
			ext = std::string(".") + extension;
		}
		else {
			// Look for a file with own extension
			ext = path.substr(dot, std::string::npos);
			name = path.substr(slash + 1, dot - slash - 1);
			path = path.substr(0, slash + 1);
		}
	}
#ifdef _WIN32
	lookfor = path + name + ext;

	WCHAR path_inW[MAX_PATH];
	if(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, lookfor.c_str(), -1, path_inW, MAX_PATH) == 0) {
		// Conversion failed so results will be nonsense anyway.
		return files.get_count();
	}

	struct _wfinddata_t entry;
	intptr_t const hfind = _wfindfirst(path_inW, &entry);
	if(hfind == -1) {
		// Search failed.
		return files.get_count();
	}

	lookfor = ext;
	do {
		// Convert entry name.
		int const entry_name_size = WideCharToMultiByte( CP_UTF8, 0, entry.name, -1, NULL, 0, NULL, NULL );
		char *const entry_name = new char[entry_name_size];
		WideCharToMultiByte( CP_UTF8, 0, entry.name, -1, entry_name, entry_name_size, NULL, NULL );

		size_t entry_len = strlen(entry_name);
		// a name shorter than the ending can't match (and comparing would read before its start)
		if(  lookfor.empty()  ||  (entry_len >= lookfor.length()  &&  stricmp( entry_name + entry_len - lookfor.length(), lookfor.c_str() ) == 0)  ) {
			if(only_directories) {
				if ((entry.attrib & _A_SUBDIR)==0) {
					delete[] entry_name;
					continue;
				}
			}
			add_entry(path,entry_name,prepend_path);
		}
		delete[] entry_name;
	} while(_wfindnext(hfind, &entry) == 0 );
	_findclose(hfind);
#else
	lookfor = path + ".";

	if (DIR* const dir = opendir(lookfor.c_str())) {
		lookfor = (name == "*") ? ext : name + ext;

		std::vector< std::pair<std::u16string, char *> > found;
		while (dirent const* const entry = readdir(dir)) {
			if(entry->d_name[0]!='.' || (entry->d_name[1]!='.' && entry->d_name[1]!=0)) {
				size_t const entry_len = strlen(entry->d_name);
				// a name shorter than the ending can't match (and comparing would read before its start)
				if (entry_len >= lookfor.size()  &&  strcasecmp(entry->d_name + entry_len - lookfor.size(), lookfor.c_str()) == 0) {
					found.push_back( std::make_pair( ntfs_sort_key( entry->d_name ), strdup( entry->d_name ) ) );
				}
			}
		}
		closedir(dir);

		std::sort( found.begin(), found.end(), ntfs_order );
		for(  size_t i = 0;  i < found.size();  i++  ) {
			add_entry( path, found[i].second, prepend_path );
			free( found[i].second );
		}
	}
	(void) only_directories;
#endif
	return files.get_count();
}


#ifdef _WIN32
std::string searchfolder_t::complete(const std::string &filepath_raw, const std::string &extension)
{
	std::string filepath(filepath_raw);
	// since we assume hardcoded path are using / we need to correct this for windows
	for(  uint i=0;  i<filepath.size();  i++  ) {
		if(  filepath[i]=='\\'  ) {
			filepath[i] = '/';
		}
	}
#else
std::string searchfolder_t::complete(const std::string &filepath, const std::string &extension)
{
#endif
	if(filepath[filepath.size() - 1] != '/') {
		int slash = filepath.rfind('/');
		int dot = filepath.rfind('.');

		if(dot == -1 || dot < slash) {
			return filepath + "." + extension;
		}
	}
	return filepath;
}


/*
 * \note since we explicitly alloc the char *'s we must free them here
 */
searchfolder_t::~searchfolder_t()
{
	FOR(vector_tpl<char*>, const i, files) {
		free(i);
	}
	files.clear();
}
