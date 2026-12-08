// cl_report.cpp -- crash, error and bug reports to jk2bonsai's issue tracker
//
// When the game crashes it writes crashlog-<time>.txt (sys_win32.cpp), and when it stops on a fatal
// error errorlog-<time>.txt (sys_main.cpp), in its home folder. At the next start this finds the
// newest one it has not looked at and, as the player chose, sends it, offers it on the main menu
// (ui/jk2mv/model/report_popup.txt) or leaves it. The first time it asks which they want (cl_crashReport:
// 0 not asked yet, 1 ask each time, 2 send automatically, 3 never). Players can also write a bug
// report at any time: the pop-up ui/jk2mv/model/bugreport_popup.txt (Setup, JK2BONSAI, Report a Bug) or the
// console command bugreport.
//
// Reports go to jk2bonsai's report relay (BONSAI_REPORT_URL, set at build time; a small web service),
// which holds the GitHub token and opens a public issue. So before anything leaves, the report is
// scrubbed here: the player's name (and those of the saved profiles), the account name, the game's and home folders, addresses,
// e-mail, chat lines and anything about rcon or passwords are taken out (the relay does it again).
// A crash report holds the exception, the call stack, the modules' names and the end of the
// console; an error report the error and the end of the console; a bug report the player's words
// and, if they leave it on, the end of the console.

#include "client.h"
#include "../sys/con_local.h"
#include <mv_setup.h>

#include <atomic>
#include <string>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#endif

#define REPORT_TIMEOUT_MS	5000			// resolve, connect, send (quitting waits for a report on its way)
#define REPORT_ANSWER_MS	10000			// the relay asks GitHub before it answers
#define REPORT_CONSOLE_LINES	150			// lines of the console in a report
#define REPORT_MAX_LOG		56000			// the relay takes 60000
#define REPORT_MAX_FILE		(512 << 10)		// a crash log larger than this is read only so far
#define REPORT_BUG_GAP_MS	60000			// between two bug reports
#define MAX_REPORT_MODULES	256				// modules a crash log lists

enum {
	CONSENT_UNASKED,
	CONSENT_ASK,
	CONSENT_AUTO,
	CONSENT_NEVER
};

enum {
	SEND_IDLE,
	SEND_RUNNING,
	SEND_DONE
};

static cvar_t	*cl_crashReport;
static std::string	reportUrl;		// cl_reportUrl as it was at start: a server cannot change where reports go
static cvar_t	*cl_reportLast;

// the last run's crash or error, waiting for the player's answer
static std::string	pendingReport;
static qboolean		pendingAsk;
static qboolean		pendingPopupShown;

// a report on its way (one at a time)
static std::atomic<int>	sendState( SEND_IDLE );
static std::thread		sendThread;
static std::string		sendBody;
static std::string		sendUrl;
static char				sendAnswer[256];	// the issue's address, or why it failed
static qboolean			sendOk;
static qboolean			sendIsBug;
static int				lastBugTime = -REPORT_BUG_GAP_MS;

/*
==============================================================================

SCRUBBING

==============================================================================
*/

static qboolean CL_Report_IsDigit( char c ) { return (qboolean)( c >= '0' && c <= '9' ); }
static qboolean CL_Report_IsAlnum( char c ) {
	return (qboolean)( CL_Report_IsDigit( c ) || ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) );
}

// every occurrence of what (any case) in s replaced by with
static void CL_Report_ReplaceAll( std::string &s, const char *what, const char *with ) {
	size_t	len = strlen( what );
	size_t	pos = 0;

	if ( len < 2 ) {
		return;
	}
	while ( pos + len <= s.size() ) {
		if ( !Q_stricmpn( s.c_str() + pos, what, (int)len ) ) {
			s.replace( pos, len, with );
			pos += strlen( with );
		} else {
			pos++;
		}
	}
}

// a folder in both spellings of its separators
static void CL_Report_ReplaceFolder( std::string &s, const char *folder, const char *with ) {
	char	path[MAX_OSPATH];
	int		len;

	if ( !folder || strlen( folder ) < 4 ) {			// not "C:\" or "."
		return;
	}
	Q_strncpyz( path, folder, sizeof( path ) );
	len = (int)strlen( path );
	while ( len > 3 && ( path[len - 1] == '\\' || path[len - 1] == '/' ) ) {
		path[--len] = '\0';
	}
	CL_Report_ReplaceAll( s, path, with );
	for ( char *c = path; *c; c++ ) {
		if ( *c == '\\' ) *c = '/';
	}
	CL_Report_ReplaceAll( s, path, with );
}

// "...\Users\<name>\..." (and /Users/, /home/): the account name out
static void CL_Report_ScrubUserFolders( std::string &s ) {
	static const char *const marks[] = { "\\Users\\", "/Users/", "/home/", "\\Documents and Settings\\" };

	for ( const char *mark : marks ) {
		size_t	len = strlen( mark );
		size_t	pos = 0;

		while ( pos + len <= s.size() ) {
			if ( Q_stricmpn( s.c_str() + pos, mark, (int)len ) ) {
				pos++;
				continue;
			}
			size_t start = pos + len, end = start;
			while ( end < s.size() && s[end] != '\\' && s[end] != '/' && s[end] != '\n' && s[end] != '\r'
				&& s[end] != ':' && s[end] != '"' && s[end] != '\'' ) {
				end++;
			}
			if ( end > start && s.compare( start, end - start, "<user>" ) ) {
				s.replace( start, end - start, "<user>" );
			}
			pos = start + 6;
		}
	}
}

// IPv4 addresses (and a port after them) become <ip>
static void CL_Report_ScrubAddresses( std::string &s ) {
	size_t pos = 0;

	while ( pos < s.size() ) {
		if ( !CL_Report_IsDigit( s[pos] ) || ( pos > 0 && ( CL_Report_IsAlnum( s[pos - 1] ) || s[pos - 1] == '.' ) ) ) {
			pos++;
			continue;
		}
		size_t	end = pos;
		int		groups = 0;
		qboolean ok = qtrue;
		for ( ;; ) {
			size_t	start = end;
			int		value = 0;
			while ( end < s.size() && CL_Report_IsDigit( s[end] ) && end - start < 4 ) {
				value = value * 10 + ( s[end] - '0' );
				end++;
			}
			if ( end == start || end - start > 3 || value > 255 ) {
				ok = qfalse;
				break;
			}
			groups++;
			if ( groups == 4 || end >= s.size() || s[end] != '.' || end + 1 >= s.size() || !CL_Report_IsDigit( s[end + 1] ) ) {
				break;
			}
			end++;
		}
		if ( !ok || groups != 4 || ( end < s.size() && ( CL_Report_IsAlnum( s[end] ) || ( s[end] == '.' && end + 1 < s.size() && CL_Report_IsDigit( s[end + 1] ) ) ) ) ) {
			while ( pos < s.size() && ( CL_Report_IsDigit( s[pos] ) || s[pos] == '.' ) ) {
				pos++;
			}
			continue;
		}
		if ( end + 1 < s.size() && s[end] == ':' && CL_Report_IsDigit( s[end + 1] ) ) {
			end++;
			while ( end < s.size() && CL_Report_IsDigit( s[end] ) ) {
				end++;
			}
		}
		s.replace( pos, end - pos, "<ip>" );
		pos += 4;
	}
}

// an e-mail address (a name, an at sign, a domain with a dot) becomes <email>
static void CL_Report_ScrubEmail( std::string &s ) {
	size_t at = 0;

	while ( ( at = s.find( '@', at ) ) != std::string::npos ) {
		size_t start = at, end = at + 1;
		while ( start > 0 && ( CL_Report_IsAlnum( s[start - 1] ) || strchr( "._%+-", s[start - 1] ) ) ) {
			start--;
		}
		qboolean dot = qfalse;
		while ( end < s.size() && ( CL_Report_IsAlnum( s[end] ) || s[end] == '.' || s[end] == '-' ) ) {
			if ( s[end] == '.' ) dot = qtrue;
			end++;
		}
		if ( start < at && end > at + 1 && dot ) {
			s.replace( start, end - start, "<email>" );
			at = start + 7;
		} else {
			at++;
		}
	}
}

// lines that are nobody's business: chat (JK2 puts \x19 before a chat's colon), rcon and
// passwords, the computer's name and addresses as the engine prints them at start
static qboolean CL_Report_DropLine( const std::string &line ) {
	if ( line.find( '\x19' ) != std::string::npos ) {
		return qtrue;
	}
	for ( const char *word : { "rcon", "password", "hostname:" } ) {
		for ( size_t i = 0; i + strlen( word ) <= line.size(); i++ ) {
			if ( !Q_stricmpn( line.c_str() + i, word, (int)strlen( word ) ) ) {
				return qtrue;
			}
		}
	}
	return (qboolean)( !line.compare( 0, 4, "IP: " ) || !line.compare( 0, 5, "IP6: " ) );
}

/*
==================
CL_Report_Scrub

Everything personal out of a report's text. Module lines keep their version numbers (which look
like addresses), so the caller marks them.
==================
*/
static void CL_Report_Scrub( std::string &s, qboolean versions ) {
	char	name[64];					// (a name with its colour codes is up to 35 long)

#ifdef _WIN32
	char	program[MAX_OSPATH];
	DWORD	len = GetModuleFileNameA( NULL, program, sizeof( program ) );
	if ( len > 0 && len < sizeof( program ) ) {
		char *slash = strrchr( program, '\\' );
		if ( slash ) {
			*slash = '\0';
			CL_Report_ReplaceFolder( s, program, "<game>" );
		}
	}
#endif
	CL_Report_ReplaceFolder( s, Cvar_VariableString( "fs_homepath" ), "<home>" );
	CL_Report_ReplaceFolder( s, Sys_DefaultHomePath(), "<home>" );
	CL_Report_ReplaceFolder( s, Cvar_VariableString( "fs_basepath" ), "<game>" );
	CL_Report_ReplaceFolder( s, Cvar_VariableString( "fs_cdpath" ), "<game>" );
	CL_Report_ReplaceFolder( s, Sys_Cwd(), "<game>" );
	CL_Report_ScrubUserFolders( s );

	// the player's name, with and without its colours, those of the saved profiles (ui_profile0 to
	// 15: lines of keys, the name in n) the same way, and the account's
	for ( int i = -1; i < 16; i++ ) {
		if ( i < 0 ) {
			Q_strncpyz( name, Cvar_VariableString( "name" ), sizeof( name ) );
		} else {
			Q_strncpyz( name, Info_ValueForKey( Cvar_VariableString( va( "ui_profile%i", i ) ), "n" ), sizeof( name ) );
		}
		if ( strlen( name ) >= 3 ) {
			CL_Report_ReplaceAll( s, name, "<player>" );
		}
		Q_CleanStr( name, qfalse );
		if ( strlen( name ) >= 3 ) {
			CL_Report_ReplaceAll( s, name, "<player>" );
		}
	}
	if ( strlen( Cvar_VariableString( "username" ) ) >= 3 ) {
		CL_Report_ReplaceAll( s, Cvar_VariableString( "username" ), "<user>" );
	}

	CL_Report_ScrubEmail( s );
	if ( !versions ) {
		CL_Report_ScrubAddresses( s );
	}
}

/*
==============================================================================

THE REPORT

==============================================================================
*/

// one line of text without JK2's colour codes
static std::string CL_Report_Plain( const std::string &line ) {
	std::string out;

	out.reserve( line.size() );
	for ( size_t i = 0; i < line.size(); i++ ) {
		if ( line[i] == '^' && i + 1 < line.size() && CL_Report_IsDigit( line[i + 1] ) ) {
			i++;
			continue;
		}
		if ( line[i] != '\r' ) {
			out += line[i];
		}
	}
	return out;
}

// the last lines of a console log, scrubbed
static std::string CL_Report_ConsoleTail( const std::string &text, int lines ) {
	std::string	out;
	size_t		start = text.size();
	int			found = 0;

	while ( start > 0 && found <= lines ) {
		start--;
		if ( text[start] == '\n' ) {
			found++;
		}
	}
	if ( found > lines ) {
		start++;
	}

	size_t pos = start;
	while ( pos < text.size() ) {
		size_t		nl = text.find( '\n', pos );
		std::string	line = CL_Report_Plain( text.substr( pos, nl == std::string::npos ? std::string::npos : nl - pos ) );
		if ( !CL_Report_DropLine( line ) ) {
			out += line;
			out += '\n';
		}
		if ( nl == std::string::npos ) {
			break;
		}
		pos = nl + 1;
	}
	CL_Report_Scrub( out, qfalse );
	return out;
}

// this run's console so far
static std::string CL_Report_Console( void ) {
	std::string text;

	if ( consoleLog.length == MAX_CONSOLE_LOG_SIZE ) {
		text.assign( consoleLog.text + consoleLog.writeHead, MAX_CONSOLE_LOG_SIZE - consoleLog.writeHead );
	}
	text.append( consoleLog.text, consoleLog.writeHead );
	return text;
}

// JSON's string escapes; bytes past ASCII are taken as Latin-1 (the console is not UTF-8)
static void CL_Report_JsonString( std::string &out, const std::string &s ) {
	char hex[8];

	out += '"';
	for ( unsigned char c : s ) {
		switch ( c ) {
		case '"': out += "\\\""; break;
		case '\\': out += "\\\\"; break;
		case '\n': out += "\\n"; break;
		case '\t': out += "\\t"; break;
		default:
			if ( c < 0x20 || c >= 0x7f ) {
				Com_sprintf( hex, sizeof( hex ), "\\u%04x", c );
				out += hex;
			} else {
				out += (char)c;
			}
		}
	}
	out += '"';
}

static std::string CL_Report_Json( const char *kind, const char *version, const std::string &summary,
		const std::string &description, const std::string &log ) {
	std::string	json = "{\"kind\":";
	char		build[256];

	Com_sprintf( build, sizeof( build ), "jk2bonsai %s (running %s), JK2MV %s, %s, %s", version, BONSAI_VERSION, JK2MV_VERSION,
#if defined( PORTABLE )
		"Portable",
#else
		"Installed",
#endif
		PLATFORM_STRING );

	CL_Report_JsonString( json, kind );
	json += ",\"version\":";
	CL_Report_JsonString( json, version );
	json += ",\"build\":";
	CL_Report_JsonString( json, build );
	json += ",\"summary\":";
	CL_Report_JsonString( json, summary.substr( 0, 200 ) );
	json += ",\"description\":";
	CL_Report_JsonString( json, description.substr( 0, 2000 ) );
	json += ",\"log\":";
	CL_Report_JsonString( json, log.size() > REPORT_MAX_LOG ? log.substr( 0, REPORT_MAX_LOG ) + "\n[cut]\n" : log );
	json += '}';
	return json;
}

// "a.b.c" in "jk2bonsai a.b.c" on a log's Build Version line, else this build's
static void CL_Report_LogVersion( const std::string &text, char *out, int outSize ) {
	size_t at = text.find( "Build Version:" );

	Q_strncpyz( out, BONSAI_VERSION, outSize );
	if ( at == std::string::npos || ( at = text.find( "jk2bonsai ", at ) ) == std::string::npos ) {
		return;
	}
	at += 10;
	size_t end = at;
	while ( end < text.size() && ( CL_Report_IsDigit( text[end] ) || text[end] == '.' ) ) {
		end++;
	}
	if ( end > at && end - at < (size_t)outSize ) {
		Q_strncpyz( out, text.c_str() + at, (int)( end - at ) + 1 );
	}
}

// the value after "key" on its line
static std::string CL_Report_Field( const std::string &text, const char *key ) {
	size_t at = text.find( key );

	if ( at == std::string::npos ) {
		return "";
	}
	at += strlen( key );
	while ( at < text.size() && text[at] == ' ' ) {
		at++;
	}
	size_t end = text.find_first_of( "\r\n", at );
	return text.substr( at, end == std::string::npos ? std::string::npos : end - at );
}

/*
==================
CL_Report_FromLog

A crash or error log made into a report: the header, the call stack with its addresses as offsets
in their modules (a release has no symbols, and the modules load somewhere else every run), the
modules by name and version, the end of the console.
==================
*/
static std::string CL_Report_FromLog( const std::string &text, qboolean crash, std::string &summary ) {
	std::string	head, modules, stack, console;
	std::string	*part = &head;
	char		version[32];
	size_t		pos = 0;
	char		moduleNames[MAX_REPORT_MODULES][64];
	unsigned long long	moduleBases[MAX_REPORT_MODULES];
	int			moduleCount = 0;

	while ( pos < text.size() ) {
		size_t		nl = text.find( '\n', pos );
		std::string	line = text.substr( pos, nl == std::string::npos ? std::string::npos : nl - pos );
		pos = nl == std::string::npos ? text.size() : nl + 1;

		if ( !line.compare( 0, 3, "---" ) ) {
			if ( line.find( "---Modules" ) == 0 ) part = &modules;
			else if ( line.find( "---Callstack" ) == 0 ) part = &stack;
			else if ( line.find( "---Console Log" ) == 0 ) {
				console = text.substr( pos );
				break;
			} else part = &head;
			continue;
		}
		if ( !line.empty() && line.back() == '\r' ) line.pop_back();
		if ( part == &modules ) {
			// "C:\...\name.dll:name (00007FF612340000), size: ..., fileVersion: 1.2.3.4": the file's name
			// and version for the report, the module's name and base for the call stack
			size_t colon = line.find( ':', 2 );
			size_t open = line.find( " (", colon == std::string::npos ? 0 : colon );
			if ( colon == std::string::npos || open == std::string::npos ) continue;
			std::string	path = line.substr( 0, colon );
			size_t		slash = path.find_last_of( "\\/" );
			std::string	entry = slash == std::string::npos ? path : path.substr( slash + 1 );
			std::string	ver = CL_Report_Field( line, "fileVersion:" );
			if ( !ver.empty() ) entry += " " + ver;
			modules += entry + "\n";
			if ( moduleCount < MAX_REPORT_MODULES ) {
				// the call stack names a module without its extension (jk2bonsai.exe: jk2bonsai)
				std::string	mod = line.substr( colon + 1, open - colon - 1 );
				size_t		dot = mod.find_last_of( '.' );
				Q_strncpyz( moduleNames[moduleCount], mod.substr( 0, dot ).c_str(), sizeof( moduleNames[0] ) );
				moduleBases[moduleCount++] = strtoull( line.c_str() + open + 2, NULL, 16 );
			}
			continue;
		}
		if ( part == &stack ) {
			// "00007FF6123456AB (name): ...": the address as an offset in its module, the same every run
			size_t open = line.find( " (" ), close = line.find( "):" );
			if ( open == 16 && close != std::string::npos && close > open ) {
				std::string			mod = line.substr( 18, close - 18 );
				unsigned long long	address = strtoull( line.c_str(), NULL, 16 );
				for ( int i = 0; i < moduleCount; i++ ) {
					if ( !Q_stricmp( moduleNames[i], mod.c_str() ) && address >= moduleBases[i] ) {
						line.replace( 0, 16, va( "%s+0x%llx", moduleNames[i], address - moduleBases[i] ) );
						break;
					}
				}
			}
		}
		*part += line + "\n";
	}

	summary = CL_Report_Field( text, crash ? "Exception Type:" : "Error:" );
	if ( summary.empty() && !crash ) {
		// an error log from before the Error line: its last line is the error, as the console printed it
		std::string	tail = CL_Report_ConsoleTail( console.empty() ? text : console, 3 );
		size_t		end = tail.find_last_not_of( "\r\n " );
		size_t		start = end == std::string::npos ? 0 : tail.find_last_of( '\n', end );
		summary = end == std::string::npos ? "" : tail.substr( start == std::string::npos ? 0 : start + 1, end - ( start == std::string::npos ? 0 : start ) );
	}
	summary = CL_Report_Plain( summary );
	CL_Report_Scrub( summary, qfalse );

	CL_Report_Scrub( head, qfalse );
	CL_Report_Scrub( modules, qtrue );
	CL_Report_Scrub( stack, qfalse );

	std::string log = head;
	if ( !stack.empty() ) log += "\n---Callstack----------------------------\n" + stack;
	if ( !modules.empty() ) log += "\n---Modules------------------------------\n" + modules;
	log += "\n---Console Log--------------------------\n" + CL_Report_ConsoleTail( console, REPORT_CONSOLE_LINES );

	CL_Report_LogVersion( text, version, sizeof( version ) );
	return CL_Report_Json( crash ? "crash" : "error", version, summary, "", log );
}

/*
==============================================================================

SENDING

==============================================================================
*/

// "key":"value" in the relay's answer
static void CL_Report_AnswerField( const char *json, const char *key, char *out, int outSize ) {
	const char *at = strstr( json, va( "\"%s\":\"", key ) );
	int			n = 0;

	out[0] = '\0';
	if ( !at ) {
		return;
	}
	at += strlen( key ) + 4;
	while ( *at && *at != '"' && n < outSize - 1 ) {
		out[n++] = *at++;
	}
	out[n] = '\0';
}

#ifdef _WIN32
/*
==================
CL_Report_Post

POSTs the report to the relay. HTTPS only, but for a relay on this computer (the tests'). Runs on
its own thread: no engine calls here but string helpers.
==================
*/
static void CL_Report_Post( void ) {
	wchar_t			wurl[512], host[256], path[512], agent[64];
	URL_COMPONENTS	uc;
	HINTERNET		session = NULL, connect = NULL, request = NULL;
	DWORD			status = 0, statusSize = sizeof( status ), got;
	char			answer[4096];
	int				len = 0;
	qboolean		local;

	sendOk = qfalse;
	Q_strncpyz( sendAnswer, "the relay could not be reached", sizeof( sendAnswer ) );

	if ( !MultiByteToWideChar( CP_UTF8, 0, sendUrl.c_str(), -1, wurl, ARRAY_LEN( wurl ) ) ) {
		sendState = SEND_DONE;
		return;
	}
	memset( &uc, 0, sizeof( uc ) );
	uc.dwStructSize = sizeof( uc );
	uc.lpszHostName = host;
	uc.dwHostNameLength = ARRAY_LEN( host );
	uc.lpszUrlPath = path;
	uc.dwUrlPathLength = ARRAY_LEN( path );
	if ( !WinHttpCrackUrl( wurl, 0, 0, &uc ) ) {
		Q_strncpyz( sendAnswer, "the relay's address is wrong", sizeof( sendAnswer ) );
		sendState = SEND_DONE;
		return;
	}
	local = (qboolean)( !wcscmp( host, L"127.0.0.1" ) || !_wcsicmp( host, L"localhost" ) );
	if ( uc.nScheme != INTERNET_SCHEME_HTTPS && !local ) {
		Q_strncpyz( sendAnswer, "the relay's address is not https", sizeof( sendAnswer ) );
		sendState = SEND_DONE;
		return;
	}
	swprintf( agent, ARRAY_LEN( agent ), L"jk2bonsai/%hs", BONSAI_VERSION );

	session = WinHttpOpen( agent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0 );
	if ( session ) {
		WinHttpSetTimeouts( session, REPORT_TIMEOUT_MS, REPORT_TIMEOUT_MS, REPORT_TIMEOUT_MS, REPORT_ANSWER_MS );
		connect = WinHttpConnect( session, host, uc.nPort, 0 );
	}
	if ( connect ) {
		request = WinHttpOpenRequest( connect, L"POST", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
			uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0 );
	}
	if ( request
		&& WinHttpSendRequest( request, L"Content-Type: application/json\r\n", (DWORD)-1L,
			(LPVOID)sendBody.data(), (DWORD)sendBody.size(), (DWORD)sendBody.size(), 0 )
		&& WinHttpReceiveResponse( request, NULL )
		&& WinHttpQueryHeaders( request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
			&status, &statusSize, WINHTTP_NO_HEADER_INDEX ) ) {
		while ( len < (int)sizeof( answer ) - 1 && WinHttpReadData( request, answer + len, (DWORD)( sizeof( answer ) - 1 - len ), &got ) && got > 0 ) {
			len += (int)got;
		}
		answer[len] = '\0';
		if ( status == 200 || status == 201 ) {
			sendOk = qtrue;
			CL_Report_AnswerField( answer, "url", sendAnswer, sizeof( sendAnswer ) );
		} else {
			char why[160];
			CL_Report_AnswerField( answer, "error", why, sizeof( why ) );
			Com_sprintf( sendAnswer, sizeof( sendAnswer ), "the relay answered %lu%s%s", (unsigned long)status, why[0] ? ": " : "", why );
		}
	}

	if ( request ) WinHttpCloseHandle( request );
	if ( connect ) WinHttpCloseHandle( connect );
	if ( session ) WinHttpCloseHandle( session );
	sendState = SEND_DONE;
}
#endif

// starts sending a report; false if one is on its way or reports are off
static qboolean CL_Report_Send( const std::string &json, qboolean bug ) {
	if ( reportUrl.empty() ) {
		return qfalse;
	}
	if ( sendState != SEND_IDLE ) {
		return qfalse;
	}
#ifdef _WIN32
	if ( sendThread.joinable() ) {
		sendThread.join();
	}
	sendBody = json;
	sendUrl = reportUrl;
	sendIsBug = bug;
	sendState = SEND_RUNNING;
	sendThread = std::thread( CL_Report_Post );
	return qtrue;
#else
	return qfalse;
#endif
}

/*
==============================================================================

THE LAST RUN'S LOGS

==============================================================================
*/

/*
==================
CL_Report_CheckLogs

The newest crash or error log after cl_reportLast, at start. The first time (cl_reportLast empty)
the logs already there are only noted: they are from before reports.
==================
*/
static void CL_Report_CheckLogs( void ) {
	const char	*home = Sys_DefaultHomePath();
	const char	**files;
	char		newest[MAX_OSPATH] = "";
	int			count, i;

	if ( !home || !home[0] ) {
		return;
	}
	files = Sys_ListFiles( home, ".txt", NULL, &count, qfalse );
	for ( i = 0; i < count; i++ ) {
		const char *f = files[i];
		if ( Q_stricmpn( f, "crashlog-", 9 ) && Q_stricmpn( f, "errorlog-", 9 ) ) {
			continue;
		}
		if ( !newest[0] || strcmp( f + 9, newest + 9 ) > 0 ) {
			Q_strncpyz( newest, f, sizeof( newest ) );
		}
	}
	Sys_FreeFileList( files );

	if ( !cl_reportLast->string[0] ) {				// the first start with reports
		Cvar_Set( "cl_reportLast", newest[0] ? va( "%.19s", newest + 9 ) : "0" );
		return;
	}
	if ( !newest[0] || strcmp( va( "%.19s", newest + 9 ), cl_reportLast->string ) <= 0 ) {
		return;
	}
	Cvar_Set( "cl_reportLast", va( "%.19s", newest + 9 ) );	// looked at, whatever the answer

	if ( cl_crashReport->integer == CONSENT_NEVER || reportUrl.empty() ) {
		return;
	}

	FILE *fp = fopen( va( "%s%c%s", home, PATH_SEP, newest ), "rb" );
	if ( !fp ) {
		return;
	}
	std::string	text;
	char		buf[16384];
	size_t		got;
	while ( text.size() < REPORT_MAX_FILE && ( got = fread( buf, 1, sizeof( buf ), fp ) ) > 0 ) {
		text.append( buf, got );
	}
	fclose( fp );

	qboolean	crash = (qboolean)!Q_stricmpn( newest, "crashlog-", 9 );
	std::string	summary;
	pendingReport = CL_Report_FromLog( text, crash, summary );

	Cvar_Set( "cl_reportWhat", crash ? "The game crashed last time:" : "The game stopped with an error last time:" );
	Cvar_Set( "cl_reportSummary", summary.size() > 56 ? ( summary.substr( 0, 55 ) + "..." ).c_str() : summary.c_str() );
	Com_Printf( "%s %s (%s)\n", crash ? "a crash log" : "an error log", newest, summary.c_str() );

	if ( cl_crashReport->integer == CONSENT_AUTO ) {
		CL_Report_Send( pendingReport, qfalse );
		pendingReport.clear();
	} else {
		pendingAsk = qtrue;			// the pop-up asks, on the main menu
	}
}

/*
==============================================================================

COMMANDS AND FRAMES

==============================================================================
*/

/*
==================
CL_Report_f

bonsai_report send: sends the last run's crash or error report (the pop-up's Yes or Send).
bonsai_report discard: does not (Never, Don't send, Esc).
==================
*/
static void CL_Report_f( void ) {
	const char *what = Cmd_Argv( 1 );

	if ( !Q_stricmp( what, "send" ) && !pendingReport.empty() ) {
		if ( !CL_Report_Send( pendingReport, qfalse ) ) {
			Com_Printf( "the report could not be sent: another is on its way, or this build has no report address\n" );
		}
	} else if ( Q_stricmp( what, "discard" ) && Q_stricmp( what, "send" ) ) {
		Com_Printf( "bonsai_report send|discard: the last run's crash or error report (none waiting: %s)\n",
			pendingReport.empty() ? "yes" : "no" );
		return;
	}
	pendingReport.clear();
	pendingAsk = qfalse;
}

/*
==================
CL_BugReport_f

bugreport: opens the bug report pop-up.
bugreport <text>: sends a bug report with this text and the end of the console.
bonsai_bugreport send: sends what the pop-up holds (ui_bugReport, ui_bugReportLog).
bonsai_bugreport open: the pop-up opens (clears the status line).
==================
*/
static void CL_BugReport_f( void ) {
	std::string	text;
	qboolean	fromPopup = (qboolean)!Q_stricmp( Cmd_Argv( 0 ), "bonsai_bugreport" );
	qboolean	withLog = qtrue;

	if ( fromPopup ) {
		if ( !Q_stricmp( Cmd_Argv( 1 ), "open" ) ) {		// the pop-up opens: no old status
			Cvar_Set( "cl_reportStatus", "" );
			return;
		}
		if ( Q_stricmp( Cmd_Argv( 1 ), "send" ) ) {
			return;
		}
		text = Cvar_VariableString( "ui_bugReport" );
		withLog = (qboolean)( Cvar_VariableIntegerValue( "ui_bugReportLog" ) != 0 );
	} else if ( Cmd_Argc() < 2 ) {
		Cvar_Set( "cl_reportStatus", "" );
		if ( cls.state == CA_ACTIVE && uivm ) {
			VM_Call( uivm, UI_SET_ACTIVE_MENU, UIMENU_INGAME );
		}
		Cbuf_ExecuteText( EXEC_NOW, "bonsaiBugPopup\n" );
		return;
	} else {
		text = Cmd_ArgsFrom( 1 );
	}

	size_t first = text.find_first_not_of( " \t" );
	if ( first == std::string::npos ) {
		Cvar_Set( "cl_reportStatus", "Write what went wrong first." );
		return;
	}
	if ( reportUrl.empty() ) {
		Cvar_Set( "cl_reportStatus", "This build has no report address." );
		Com_Printf( "This build sends no reports.\n" );
		return;
	}
	if ( sendState != SEND_IDLE ) {
		Cvar_Set( "cl_reportStatus", "A report is on its way: wait a moment." );
		return;
	}
	if ( Sys_Milliseconds() - lastBugTime < REPORT_BUG_GAP_MS ) {
		Cvar_Set( "cl_reportStatus", "Wait a minute between reports." );
		Com_Printf( "Wait a minute between bug reports.\n" );
		return;
	}

	std::string description = CL_Report_Plain( text.substr( first ) );
	CL_Report_Scrub( description, qfalse );
	std::string log = withLog ? CL_Report_ConsoleTail( CL_Report_Console(), REPORT_CONSOLE_LINES ) : "";
	if ( CL_Report_Send( CL_Report_Json( "bug", BONSAI_VERSION, "", description, log ), qtrue ) ) {
		lastBugTime = Sys_Milliseconds();
		Cvar_Set( "cl_reportStatus", "Sending..." );
	}
}

qboolean CL_Report_Waiting( void ) {
	return pendingAsk;
}

/*
==================
CL_Report_Frame

On the main thread: offers the last run's report on the main menu, and says how a sending ended.
==================
*/
void CL_Report_Frame( void ) {
	if ( pendingAsk && !pendingPopupShown && cls.state == CA_DISCONNECTED && cls.uiStarted
		&& ( cls.keyCatchers & KEYCATCH_UI ) && !com_sv_running->integer ) {
		pendingPopupShown = qtrue;
		Cbuf_ExecuteText( EXEC_NOW, "bonsaiReportPopup\n" );	// now: not behind commands already waiting
	}

	if ( sendState == SEND_DONE ) {
		if ( sendThread.joinable() ) {
			sendThread.join();
		}
		sendState = SEND_IDLE;
		if ( sendOk ) {
			Com_Printf( "^2%s report sent^7: %s\n", sendIsBug ? "bug" : "crash", sendAnswer[0] ? sendAnswer : "(no address)" );
			if ( sendIsBug ) {
				Cvar_Set( "cl_reportStatus", "Sent. Thank you!" );
				Cvar_Set( "ui_bugReport", "" );
			}
		} else {
			Com_Printf( "^3the %s report was not sent:^7 %s\n", sendIsBug ? "bug" : "crash", sendAnswer );
			if ( sendIsBug ) {
				Cvar_Set( "cl_reportStatus", va( "Not sent: %s.", sendAnswer ) );
				lastBugTime = -REPORT_BUG_GAP_MS;		// try again at once
			}
		}
	}
}

/*
==================
CL_Report_Init

The reporter's cvars and commands, and the last run's logs (with the client).
==================
*/
void CL_Report_Init( void ) {
	cl_crashReport = Cvar_Get( "cl_crashReport", "0", CVAR_ARCHIVE );
	// the build's relay; only the command line can name another (the tests' relay on this computer)
	reportUrl = Cvar_Get( "cl_reportUrl", BONSAI_REPORT_URL, CVAR_INIT )->string;
	Cvar_Get( "cl_reportOn", reportUrl.empty() ? "0" : "1", CVAR_ROM );	// the menus show the report rows
	Cvar_Set( "cl_reportOn", reportUrl.empty() ? "0" : "1" );
	cl_reportLast = Cvar_Get( "cl_reportLast", "", CVAR_ARCHIVE );
	Cvar_Get( "cl_reportWhat", "", CVAR_ROM );
	Cvar_Get( "cl_reportSummary", "", CVAR_ROM );
	Cvar_Get( "cl_reportStatus", "", CVAR_ROM );
	Cvar_Get( "ui_bugReport", "", CVAR_TEMP );
	Cvar_Get( "ui_bugReportLog", "1", CVAR_ARCHIVE );
	Cmd_AddCommand( "bonsai_report", CL_Report_f );
	Cmd_AddCommand( "bugreport", CL_BugReport_f );
	Cmd_AddCommand( "bonsai_bugreport", CL_BugReport_f );

	CL_Report_CheckLogs();
}

/*
==================
CL_Report_Shutdown

Waits for a report on its way (it gives up within its timeouts).
==================
*/
void CL_Report_Shutdown( void ) {
	Cmd_RemoveCommand( "bonsai_report" );
	Cmd_RemoveCommand( "bugreport" );
	Cmd_RemoveCommand( "bonsai_bugreport" );
	if ( sendThread.joinable() ) {
		sendThread.join();
	}
	sendState = SEND_IDLE;
}
