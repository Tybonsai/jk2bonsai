// cl_update.cpp -- jk2bonsai's release check
//
// Once per run the client asks GitHub for the newest release of jk2bonsai's public repository
// (BONSAI_UPDATE_REPO, set at build time) and, when it is newer than this build, says so in
// cl_motdString, which the menus and the loading screen show. It replaces JK2MV's message of the
// day, whose server judged this engine by the JK2MV version it is based on.
//
// The request carries nothing about the player: GitHub's public API, the program's name and version
// as the User-Agent. cl_motd 0 turns it off. It runs on its own thread, so a slow or missing network
// never holds up the game; only Windows builds check (WinHTTP, which verifies the certificate).

#include "client.h"
#include <mv_setup.h>

#include <atomic>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#endif

#define UPDATE_TIMEOUT_MS	5000		// each of resolve, connect, send, receive

extern cvar_t	*cl_motd;

enum {
	UPDATE_IDLE,
	UPDATE_RUNNING,
	UPDATE_DONE,		// the thread finished; the main thread has not looked yet
	UPDATE_REPORTED		// the main thread has acted on it (or there was nothing to check)
};

static std::atomic<int>	updateState( UPDATE_IDLE );
static std::thread		updateThread;
static char				updateTag[64];		// the newest release's tag, written by the thread before UPDATE_DONE

/*
==================
CL_Update_ParseVersion

"v1.2.3", "1.2" -> 1, 2, 3 (0 for a missing part). False when it is not a version.
==================
*/
static qboolean CL_Update_ParseVersion( const char *s, int out[3] ) {
	int i;

	if ( *s == 'v' || *s == 'V' ) {
		s++;
	}
	for ( i = 0; i < 3; i++ ) {
		out[i] = 0;
	}
	for ( i = 0; i < 3; i++ ) {
		if ( !Q_isdigit( *s ) ) {
			return qfalse;
		}
		while ( Q_isdigit( *s ) ) {
			if ( out[i] > 100000 ) {
				return qfalse;
			}
			out[i] = out[i] * 10 + ( *s - '0' );
			s++;
		}
		if ( *s == '\0' ) {
			return (qboolean)( i >= 1 );
		}
		if ( *s != '.' ) {
			return qfalse;
		}
		s++;
	}
	return qfalse;
}

/*
==================
CL_Update_TagFromJson

The value of "tag_name" in GitHub's answer, or false.
==================
*/
static qboolean CL_Update_TagFromJson( const char *json, char *out, int outSize ) {
	const char	*p = strstr( json, "\"tag_name\"" );
	int			n = 0;

	if ( !p ) {
		return qfalse;
	}
	p += strlen( "\"tag_name\"" );
	while ( *p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' ) p++;
	if ( *p++ != ':' ) {
		return qfalse;
	}
	while ( *p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' ) p++;
	if ( *p++ != '"' ) {
		return qfalse;
	}
	while ( *p && *p != '"' && n < outSize - 1 ) {
		out[n++] = *p++;
	}
	out[n] = '\0';
	return (qboolean)( *p == '"' && n > 0 );
}

#ifdef _WIN32
/*
==================
CL_Update_Fetch

GETs https://api.github.com/repos/<repo>/releases/latest into buf. Runs on the update thread: no
engine calls here but string helpers.
==================
*/
static qboolean CL_Update_Fetch( char *buf, int bufSize ) {
	HINTERNET	session = NULL, connect = NULL, request = NULL;
	wchar_t		path[256], agent[64];
	DWORD		status = 0, statusSize = sizeof( status ), got;
	int			len = 0;
	qboolean	ok = qfalse;

	swprintf( path, ARRAY_LEN( path ), L"/repos/%hs/releases/latest", BONSAI_UPDATE_REPO );
	swprintf( agent, ARRAY_LEN( agent ), L"jk2bonsai/%hs", BONSAI_VERSION );

	session = WinHttpOpen( agent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0 );
	if ( !session ) {
		goto done;
	}
	WinHttpSetTimeouts( session, UPDATE_TIMEOUT_MS, UPDATE_TIMEOUT_MS, UPDATE_TIMEOUT_MS, UPDATE_TIMEOUT_MS );
	connect = WinHttpConnect( session, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0 );
	if ( !connect ) {
		goto done;
	}
	request = WinHttpOpenRequest( connect, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE );
	if ( !request ) {
		goto done;
	}
	if ( !WinHttpSendRequest( request, L"Accept: application/vnd.github+json\r\n", (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0 )
		|| !WinHttpReceiveResponse( request, NULL ) ) {
		goto done;
	}
	if ( !WinHttpQueryHeaders( request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
		&status, &statusSize, WINHTTP_NO_HEADER_INDEX ) || status != 200 ) {
		goto done;
	}
	while ( len < bufSize - 1 && WinHttpReadData( request, buf + len, (DWORD)( bufSize - 1 - len ), &got ) && got > 0 ) {
		len += (int)got;
	}
	buf[len] = '\0';
	ok = (qboolean)( len > 0 );

done:
	if ( request ) WinHttpCloseHandle( request );
	if ( connect ) WinHttpCloseHandle( connect );
	if ( session ) WinHttpCloseHandle( session );
	return ok;
}
#endif

static void CL_Update_Thread( void ) {
#ifdef _WIN32
	static char	json[32768];		// the release's description comes too; the tag is near the start

	updateTag[0] = '\0';
	if ( CL_Update_Fetch( json, sizeof( json ) ) && !CL_Update_TagFromJson( json, updateTag, sizeof( updateTag ) ) ) {
		updateTag[0] = '\0';
	}
#endif
	updateState = UPDATE_DONE;
}

/*
==================
CL_UpdateCheck_Start

Starts the check, once per run, unless cl_motd is 0 or this build names no repository.
==================
*/
void CL_UpdateCheck_Start( void ) {
	int expected = UPDATE_IDLE;

	if ( !cl_motd || !cl_motd->integer || !BONSAI_UPDATE_REPO[0] ) {
		return;
	}
#ifndef _WIN32
	updateState = UPDATE_REPORTED;
	return;
#endif
	if ( !updateState.compare_exchange_strong( expected, UPDATE_RUNNING ) ) {
		return;
	}
	Com_DPrintf( "checking for a newer jk2bonsai release (cl_motd 0 turns this off)\n" );
	updateThread = std::thread( CL_Update_Thread );
}

/*
==================
CL_UpdateCheck_Frame

On the main thread: once the check has finished, tells the player about a newer release.
==================
*/
void CL_UpdateCheck_Frame( void ) {
	int		have[3], latest[3], i;

	if ( updateState != UPDATE_DONE ) {
		return;
	}
	if ( updateThread.joinable() ) {
		updateThread.join();
	}
	updateState = UPDATE_REPORTED;

	if ( !updateTag[0] ) {
		Com_DPrintf( "release check: no answer\n" );
		return;
	}
	if ( !CL_Update_ParseVersion( BONSAI_VERSION, have ) || !CL_Update_ParseVersion( updateTag, latest ) ) {
		Com_DPrintf( "release check: cannot compare %s with %s\n", updateTag, BONSAI_VERSION );
		return;
	}
	for ( i = 0; i < 3 && latest[i] == have[i]; i++ ) {
	}
	if ( i == 3 || latest[i] < have[i] ) {
		Com_DPrintf( "release check: %s is the newest release\n", BONSAI_VERSION );
		return;
	}
	Cvar_Set( "cl_motdString", va( "jk2bonsai %d.%d.%d is available: github.com/%s/releases",
		latest[0], latest[1], latest[2], BONSAI_UPDATE_REPO ) );
	Com_Printf( "^3jk2bonsai %d.%d.%d is available^7 (this is %s): https://github.com/%s/releases/latest\n",
		latest[0], latest[1], latest[2], BONSAI_VERSION, BONSAI_UPDATE_REPO );
}

/*
==================
CL_UpdateCheck_Shutdown

Waits for a check still running (it gives up within its timeouts).
==================
*/
void CL_UpdateCheck_Shutdown( void ) {
	if ( updateThread.joinable() ) {
		updateThread.join();
	}
}
