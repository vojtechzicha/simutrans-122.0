/*
 * This file is part of the Simutrans project under the Artistic License.
 * (see LICENSE.txt)
 */

// the socket headers first (winsock must come before everything else)
#include "network.h"

#include <stdlib.h>
#include <string.h>

#include "live_server.h"
#include "live_viewer_files.h"
#include "../simdebug.h"
#include "../simhalt.h"
#include "../simworld.h"
#include "../sys/simsys.h"
#include "../dataobj/environment.h"
#include "../dataobj/savegame_export.h"
#include "../tpl/vector_tpl.h"
#include "../utils/cbuffer_t.h"
#include "../utils/simstring.h"


/// at most this many browser connections at once (a page asks for a few files, then one answer every second or two)
#define LIVE_MAX_CONNECTIONS (24)
/// a request (the headers) larger than this is refused
#define LIVE_MAX_REQUEST (8192)
/// a connection that sends nothing for this long is closed
#define LIVE_IDLE_MS (20000)
/// most bytes sent to one connection in one round, so one large answer does not hold up a frame
#define LIVE_SEND_PER_ROUND (8 << 20)


namespace {

struct live_connection_t
{
	SOCKET sock;
	char in[LIVE_MAX_REQUEST + 1];
	uint32 in_len;
	char *out;        // the whole answer (malloc), NULL while reading the request
	size_t out_len, out_pos;
	uint32 last_activity;
};

SOCKET listener = INVALID_SOCKET;
bool started = false;
char url[64] = "";
vector_tpl<live_connection_t *> connections;

/// counts the worlds, so the page knows its snapshot belongs to a game that is gone
uint32 generation = 1;

// the snapshot being built
savegame_export_job_t *job = NULL;
json_memory_sink_t *job_sink = NULL;
uint32 job_next_ms = 0;
uint32 job_started_ms = 0;
sint64 job_minutes = 0;

// the last finished snapshot (gzip)
char *snapshot = NULL;
size_t snapshot_size = 0;
sint64 snapshot_minutes = 0;
uint32 snapshot_generation = 0;
uint32 snapshot_build_ms = 0;
bool snapshot_failed = false;


/// closes a socket of ours (network_close_socket() also resets the game protocol's sockets when the number matches)
void close_socket( SOCKET s )
{
#if USE_WINSOCK
	closesocket( s );
#else
	close( s );
#endif
}


void set_nonblocking( SOCKET s )
{
#if USE_WINSOCK
	u_long one = 1;
	ioctlsocket( s, FIONBIO, &one );
#else
	fcntl( s, F_SETFL, fcntl( s, F_GETFL, 0 ) | O_NONBLOCK );
#endif
}


bool would_block()
{
#if USE_WINSOCK
	const int e = WSAGetLastError();
	return e == WSAEWOULDBLOCK  ||  e == WSAEINTR;
#else
	return errno == EWOULDBLOCK  ||  errno == EAGAIN  ||  errno == EINTR;
#endif
}


void close_connection( uint32 i )
{
	live_connection_t *c = connections[i];
	close_socket( c->sock );
	free( c->out );
	delete c;
	connections.remove_at( i );
}


bool open_listener()
{
#if USE_WINSOCK
	WSADATA wsa;
	if(  WSAStartup( MAKEWORD(2, 2), &wsa ) != 0  ) {
		dbg->warning( "live_server_t", "no sockets (WSAStartup failed): the live viewer is off" );
		return false;
	}
#endif
	SOCKET s = socket( AF_INET, SOCK_STREAM, IPPROTO_TCP );
	if(  s == INVALID_SOCKET  ) {
		dbg->warning( "live_server_t", "no socket: the live viewer is off" );
		return false;
	}
#if !USE_WINSOCK
	// a restarted game can take the port again at once (on Windows this option would let others take it too)
	int one = 1;
	setsockopt( s, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one) );
#endif
	struct sockaddr_in addr;
	memset( &addr, 0, sizeof(addr) );
	addr.sin_family = AF_INET;
	addr.sin_port = htons( (uint16)env_t::live_viewer_port );
	addr.sin_addr.s_addr = htonl( env_t::live_viewer_lan ? INADDR_ANY : INADDR_LOOPBACK );
	if(  bind( s, (struct sockaddr *)&addr, sizeof(addr) ) != 0  ||  listen( s, 16 ) != 0  ) {
		// another game runs already, or the port is taken
		dbg->warning( "live_server_t", "port %d is taken: the live viewer is off", env_t::live_viewer_port );
		close_socket( s );
		return false;
	}
	set_nonblocking( s );
	listener = s;
	snprintf( url, sizeof(url), "http://localhost:%d/", env_t::live_viewer_port );
	dbg->message( "live_server_t", "live viewer at %s%s", url, env_t::live_viewer_lan ? " (also for other computers)" : "" );
	return true;
}


/// JSON string, quoted
void json_string( cbuffer_t &buf, const char *s )
{
	buf.append( "\"" );
	for(  const unsigned char *p = (const unsigned char *)(s ? s : "");  *p;  p++  ) {
		if(  *p == '"'  ||  *p == '\\'  ) {
			char e[3] = { '\\', (char)*p, 0 };
			buf.append( e );
		}
		else if(  *p < 0x20  ) {
			buf.printf( "\\u%04x", (unsigned)*p );
		}
		else {
			char e[2] = { (char)*p, 0 };
			buf.append( e );
		}
	}
	buf.append( "\"" );
}


/// the answer: status line, headers, body; the connection is closed after it
void answer( live_connection_t *c, int status, const char *type, const char *body, size_t len, bool gzip = false, bool cache = false )
{
	const char *reason = status == 200 ? "OK" : status == 400 ? "Bad Request" : status == 403 ? "Forbidden" : status == 404 ? "Not Found"
		: status == 405 ? "Method Not Allowed" : status == 431 ? "Request Header Fields Too Large" : status == 503 ? "Service Unavailable" : "Error";
	cbuffer_t head;
	head.printf( "HTTP/1.1 %d %s\r\n", status, reason );
	head.printf( "Content-Type: %s\r\n", type );
	head.printf( "Content-Length: %lu\r\n", (unsigned long)len );
	if(  gzip  ) {
		head.append( "Content-Encoding: gzip\r\n" );
	}
	head.append( cache ? "Cache-Control: no-cache\r\n" : "Cache-Control: no-store\r\n" );
	head.append( "X-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n" );
	c->out_len = head.len() + len;
	c->out = (char *)malloc( c->out_len );
	memcpy( c->out, head.get_str(), head.len() );
	if(  len  ) {
		memcpy( c->out + head.len(), body, len );
	}
	c->out_pos = 0;
}


void answer_json( live_connection_t *c, const cbuffer_t &buf, int status = 200 )
{
	answer( c, status, "application/json; charset=utf-8", buf.get_str(), buf.len() );
}


void answer_error( live_connection_t *c, int status, const char *text )
{
	cbuffer_t buf;
	buf.append( "{\"error\":" );
	json_string( buf, text );
	buf.append( "}" );
	answer_json( c, buf, status );
}


void answer_sink( live_connection_t *c, json_memory_sink_t &sink, bool ok )
{
	if(  !ok  ||  !sink.finish()  ) {
		answer_error( c, 503, "out of memory" );
		return;
	}
	answer( c, 200, "application/json; charset=utf-8", sink.get_data(), sink.get_size() );
}


void snapshot_state( cbuffer_t &buf )
{
	buf.append( "{\"state\":" );
	if(  job  ) {
		buf.printf( "\"building\",\"progress\":%d,\"started_ms_ago\":%u", savegame_export_t::job_progress( job ), (unsigned)(dr_time() - job_started_ms) );
	}
	else if(  snapshot  &&  snapshot_generation == generation  ) {
		buf.printf( "\"ready\",\"size\":%lu,\"minutes\":%lld,\"build_ms\":%u", (unsigned long)snapshot_size, (long long)snapshot_minutes, (unsigned)snapshot_build_ms );
	}
	else {
		buf.append( snapshot_failed ? "\"failed\"" : "\"none\"" );
	}
	buf.append( "}" );
}


void answer_info( live_connection_t *c, karte_t *welt )
{
	json_memory_sink_t now( false );
	savegame_export_t::write_live_json( welt, &now, false );
	now.write( "", 1 );   // a terminating zero, for cbuffer_t::append
	now.finish();
	cbuffer_t buf;
	buf.printf( "{\"live\":true,\"generation\":%u,\"save\":", (unsigned)generation );
	json_string( buf, welt->get_settings().get_filename() );
	buf.append( ",\"snapshot\":" );
	snapshot_state( buf );
	buf.append( ",\"now\":" );
	if(  now.get_size() > 1  ) {
		buf.append( now.get_data() );
	}
	else {
		buf.append( "null" );
	}
	buf.append( "}" );
	answer_json( c, buf );
}


void start_snapshot( karte_t *welt )
{
	if(  job  ) {
		return;
	}
	job_sink = new json_memory_sink_t( true );
	job = savegame_export_t::start_job( welt, welt->get_settings().get_filename(), job_sink );
	job_started_ms = dr_time();
	job_next_ms = 0;
	job_minutes = welt->has_calendar() ? welt->get_calendar_minutes() : 0;
	snapshot_failed = false;
}


void drop_job()
{
	if(  job  ) {
		savegame_export_t::delete_job( job );
		job = NULL;
	}
	delete job_sink;
	job_sink = NULL;
}


/// a slice of the snapshot: about half the time while the game runs, more when it is paused
void step_snapshot( karte_t *welt )
{
	const uint32 now = dr_time();
	if(  job == NULL  ||  (sint32)(now - job_next_ms) < 0  ) {
		return;
	}
	const bool paused = welt->is_paused();
	const bool done = savegame_export_t::step_job( job, paused ? 40 : 12 );
	job_next_ms = dr_time() + (paused ? 4 : 12);
	if(  !done  ) {
		return;
	}
	const bool ok = savegame_export_t::job_ok( job )  &&  job_sink->finish();
	free( snapshot );
	snapshot = NULL;
	snapshot_size = 0;
	if(  ok  ) {
		snapshot_size = job_sink->get_size();
		snapshot = job_sink->release();
		snapshot_minutes = job_minutes;
		snapshot_generation = generation;
		snapshot_build_ms = dr_time() - job_started_ms;
		dbg->message( "live_server_t", "snapshot ready: %lu bytes compressed, %u ms", (unsigned long)snapshot_size, (unsigned)snapshot_build_ms );
	}
	else {
		snapshot_failed = true;
		dbg->warning( "live_server_t", "the snapshot failed (out of memory?)" );
	}
	drop_job();
}


/// the Host header must name this computer, so that no web page can read the game by a name of its own
/// (a DNS rebinding); with live_viewer_lan, the computer's own name in the network is fine too
bool host_allowed( const char *host )
{
	if(  host == NULL  ) {
		return true;   // HTTP/1.0
	}
	char h[256];
	size_t n = 0;
	while(  host[n]  &&  host[n] != '\r'  &&  host[n] != '\n'  &&  n + 1 < sizeof(h)  ) {
		h[n] = host[n];
		n++;
	}
	h[n] = 0;
	while(  n > 0  &&  h[n - 1] == ' '  ) {
		h[--n] = 0;
	}
	if(  h[0] == '['  ) {
		return true;   // an IPv6 address
	}
	char *colon = strrchr( h, ':' );
	if(  colon  ) {
		*colon = 0;
	}
	if(  STRICMP( h, "localhost" ) == 0  ) {
		return true;
	}
	bool numeric = h[0] != 0;
	for(  const char *p = h;  *p;  p++  ) {
		if(  !((*p >= '0'  &&  *p <= '9')  ||  *p == '.')  ) {
			numeric = false;
		}
	}
	if(  numeric  ) {
		return true;
	}
	if(  env_t::live_viewer_lan  ) {
		const size_t l = strlen( h );
		return strchr( h, '.' ) == NULL  ||  (l > 6  &&  STRICMP( h + l - 6, ".local" ) == 0)  ||  (l > 4  &&  STRICMP( h + l - 4, ".lan" ) == 0);
	}
	return false;
}


/// value of a header (from its value to the line end), NULL if missing
const char *find_header( const char *req, const char *name )
{
	const size_t nl = strlen( name );
	for(  const char *p = strstr( req, "\r\n" );  p  &&  p[2] != '\r';  p = strstr( p + 2, "\r\n" )  ) {
		const char *line = p + 2;
		if(  STRNICMP( line, name, nl ) == 0  &&  line[nl] == ':'  ) {
			const char *v = line + nl + 1;
			while(  *v == ' '  ) {
				v++;
			}
			return v;
		}
	}
	return NULL;
}


/// value of ?name=, -1 if missing
sint64 query_int( const char *query, const char *name )
{
	const size_t nl = strlen( name );
	for(  const char *p = query;  p  &&  *p;  ) {
		if(  strncmp( p, name, nl ) == 0  &&  p[nl] == '='  ) {
			return atoll( p + nl + 1 );
		}
		p = strchr( p, '&' );
		if(  p  ) {
			p++;
		}
	}
	return -1;
}


/**
 * For work on the viewer: with the environment variable SIMUTRANS_VIEWER_DIR (the tools/saveviewer folder) the files
 * come from there, so a change shows on reload without building the game. Only the viewer's own kinds of file, by a
 * plain relative path.
 */
bool answer_from_disk( live_connection_t *c, const char *rel )
{
	const char *dir = getenv( "SIMUTRANS_VIEWER_DIR" );
	if(  dir == NULL  ||  *dir == 0  ||  strstr( rel, ".." )  ||  *rel == '/'  ) {
		return false;
	}
	for(  const char *p = rel;  *p;  p++  ) {
		if(  !((*p >= 'a'  &&  *p <= 'z')  ||  (*p >= 'A'  &&  *p <= 'Z')  ||  (*p >= '0'  &&  *p <= '9')  ||  *p == '/'  ||  *p == '.'  ||  *p == '-'  ||  *p == '_')  ) {
			return false;
		}
	}
	const char *dot = strrchr( rel, '.' );
	const char *type = !dot ? NULL : !strcmp( dot, ".html" ) ? "text/html; charset=utf-8" : !strcmp( dot, ".js" ) ? "text/javascript; charset=utf-8"
		: !strcmp( dot, ".css" ) ? "text/css; charset=utf-8" : NULL;
	if(  type == NULL  ) {
		return false;
	}
	cbuffer_t name;
	name.printf( "%s/%s", dir, rel );
	FILE *f = dr_fopen( name.get_str(), "rb" );
	if(  f == NULL  ) {
		return false;
	}
	fseek( f, 0, SEEK_END );
	const long size = ftell( f );
	fseek( f, 0, SEEK_SET );
	char *data = (char *)malloc( size > 0 ? size : 1 );
	const size_t got = size > 0 ? fread( data, 1, size, f ) : 0;
	fclose( f );
	answer( c, 200, type, data, got );
	free( data );
	return true;
}


void handle_request( live_connection_t *c, karte_t *welt )
{
	c->in[c->in_len] = 0;
	char *req = c->in;
	const bool head_only = strncmp( req, "HEAD ", 5 ) == 0;
	if(  strncmp( req, "GET ", 4 ) != 0  &&  !head_only  ) {
		answer_error( c, 405, "only GET" );
		return;
	}
	if(  !host_allowed( find_header( req, "Host" ) )  ) {
		answer_error( c, 403, "unknown host name" );
		return;
	}
	// the target: /path?query
	char target[512];
	const char *t = req + (head_only ? 5 : 4);
	size_t n = 0;
	while(  t[n]  &&  t[n] != ' '  &&  t[n] != '\r'  &&  n + 1 < sizeof(target)  ) {
		target[n] = t[n];
		n++;
	}
	target[n] = 0;
	char *query = strchr( target, '?' );
	if(  query  ) {
		*query++ = 0;
	}
	const char *path = target;

	if(  strncmp( path, "/api/", 5 ) == 0  ) {
		const char *api = path + 5;
		if(  strcmp( api, "info" ) == 0  ) {
			answer_info( c, welt );
		}
		else if(  strcmp( api, "snapshot/start" ) == 0  ) {
			start_snapshot( welt );
			answer_info( c, welt );
		}
		else if(  strcmp( api, "snapshot.json" ) == 0  ) {
			if(  snapshot  &&  snapshot_generation == generation  ) {
				answer( c, 200, "application/json; charset=utf-8", snapshot, snapshot_size, true );
			}
			else {
				answer_error( c, 404, "no snapshot yet: ask /api/snapshot/start" );
			}
		}
		else if(  strcmp( api, "stop" ) == 0  ) {
			const sint64 id = query_int( query, "id" );
			halthandle_t halt;
			if(  id > 0  &&  id < 65536  ) {
				halt.set_id( (uint16)id );
			}
			json_memory_sink_t sink( false );
			answer_sink( c, sink, savegame_export_t::write_stop_boards_json( welt, halt, &sink ) );
		}
		else if(  strcmp( api, "stops" ) == 0  ) {
			json_memory_sink_t sink( false );
			answer_sink( c, sink, savegame_export_t::write_stop_list_json( welt, &sink ) );
		}
		else if(  strcmp( api, "live" ) == 0  ) {
			json_memory_sink_t sink( false );
			answer_sink( c, sink, savegame_export_t::write_live_json( welt, &sink, query_int( query, "convoys" ) > 0 ) );
		}
		else {
			answer_error( c, 404, "unknown" );
		}
	}
	else {
		if(  strcmp( path, "/" ) == 0  ) {
			path = "/index.html";
		}
		if(  answer_from_disk( c, path + 1 )  ) {
			return;
		}
		const live_viewer_file_t *f = live_viewer_find( path + 1 );
		if(  f == NULL  ) {
			answer_error( c, 404, "no such file" );
		}
		else {
			cbuffer_t body;
			for(  uint32 i = 0;  i < f->piece_count;  i++  ) {
				body.append( f->pieces[i] );
			}
			answer( c, 200, f->type, body.get_str(), body.len(), false, true );
		}
	}
	if(  head_only  &&  c->out  ) {
		// the headers only
		const char *end = strstr( c->out, "\r\n\r\n" );
		if(  end  ) {
			c->out_len = end + 4 - c->out;
		}
	}
}


/// reads what came, answers a complete request, sends what it can; false when the connection is done
bool serve( live_connection_t *c, karte_t *welt, uint32 now )
{
	if(  c->out == NULL  ) {
		const int got = recv( c->sock, c->in + c->in_len, LIVE_MAX_REQUEST - c->in_len, 0 );
		if(  got == 0  ) {
			return false;   // closed by the browser
		}
		if(  got < 0  ) {
			return would_block()  &&  now - c->last_activity < LIVE_IDLE_MS;
		}
		c->in_len += got;
		c->last_activity = now;
		c->in[c->in_len] = 0;
		if(  strstr( c->in, "\r\n\r\n" ) == NULL  ) {
			if(  c->in_len >= LIVE_MAX_REQUEST  ) {
				answer_error( c, 431, "request too large" );
			}
			else {
				return true;
			}
		}
		else {
			handle_request( c, welt );
		}
	}
	size_t sent_now = 0;
	while(  c->out_pos < c->out_len  &&  sent_now < LIVE_SEND_PER_ROUND  ) {
		const size_t left = c->out_len - c->out_pos;
		const size_t chunk = left < (size_t)(1 << 20) ? left : (size_t)(1 << 20);
#if defined(MSG_NOSIGNAL)
		const int flags = MSG_NOSIGNAL;
#else
		const int flags = 0;
#endif
		const int sent = send( c->sock, c->out + c->out_pos, (int)chunk, flags );
		if(  sent < 0  ) {
			return would_block()  &&  now - c->last_activity < LIVE_IDLE_MS;
		}
		c->out_pos += sent;
		sent_now += sent;
		c->last_activity = now;
	}
	return c->out_pos < c->out_len;
}

} // namespace


void live_server_t::poll( karte_t *welt )
{
	if(  env_t::networkmode  ||  env_t::live_viewer_port <= 0  ) {
		return;
	}
	if(  !started  ) {
		started = true;
		open_listener();
	}
	if(  listener == INVALID_SOCKET  ) {
		return;
	}
	const uint32 now = dr_time();
	while(  connections.get_count() < LIVE_MAX_CONNECTIONS  ) {
		SOCKET s = accept( listener, NULL, NULL );
		if(  s == INVALID_SOCKET  ) {
			break;
		}
		set_nonblocking( s );
#ifdef SO_NOSIGPIPE
		// macOS: a browser that goes away while an answer is sent must not end the game
		int one = 1;
		setsockopt( s, SOL_SOCKET, SO_NOSIGPIPE, (const char *)&one, sizeof(one) );
#endif
		live_connection_t *c = new live_connection_t;
		c->sock = s;
		c->in_len = 0;
		c->out = NULL;
		c->out_len = c->out_pos = 0;
		c->last_activity = now;
		connections.append( c );
	}
	for(  uint32 i = connections.get_count();  i-- > 0;  ) {
		if(  !serve( connections[i], welt, now )  ) {
			close_connection( i );
		}
	}
	step_snapshot( welt );
}


void live_server_t::world_destroyed()
{
	drop_job();
	free( snapshot );
	snapshot = NULL;
	snapshot_size = 0;
	generation++;
}


const char *live_server_t::get_url()
{
	return url;
}
