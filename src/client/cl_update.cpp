// cl_update.cpp -- jk2bonsai's release check and updater
//
// Once per run the client asks GitHub for the newest release of jk2bonsai's public repository
// (BONSAI_UPDATE_REPO, set at build time) and, when it is newer than this build, says so in
// cl_motdString, which the menus and the loading screen show. It replaces JK2MV's message of the
// day, whose server judged this engine by the JK2MV version it is based on.
//
// A copy installed with jk2bonsai's installer (an INSTALLED build with uninstall.exe beside it) can
// also update itself: the main menu offers the new version in a pop-up (ui/jk2mv/update_popup.menu).
// "Update now" (bonsai_update) downloads the release's installer, checks it against the SHA-256
// GitHub gives for it, closes the game and runs the installer quietly into the same folder; the
// game starts again when it is done. Windows asks whether the installer may make changes, as it
// does for any installer. A portable copy only gets the notice.
//
// The requests carry nothing about the player: GitHub's public API and its release download, the
// program's name and version as the User-Agent. cl_motd 0 turns both off. They run on their own
// thread, so a slow or missing network never holds up the game; only Windows builds check (WinHTTP,
// which verifies the certificate).
//
// What's New: the first time a version starts (cl_lastVersion is another), the main menu shows
// what changed since the version the player had, or this version's notes in a new install, in the
// pop-up ui/jk2mv/changelog_popup.menu. The menu module reads them from CHANGELOG.md, which the
// build puts in assetsmv.pk3 as ui/jk2mv/changelog.txt. Setup, JK2BONSAI, What's New and the console
// command changelog show every version's. cl_whatsNew: 0 never at the start, 1 not when the game
// was started with commands (a launcher's +connect, a test script; the next start shows it), 2 always.

#include "client.h"
#include <mv_setup.h>

#include <atomic>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#endif

#define UPDATE_TIMEOUT_MS	5000		// each of resolve, connect, send, receive
#define UPDATE_MAX_BYTES	(256 << 20)	// an installer larger than this is not one of ours

extern cvar_t	*cl_motd;

enum {
	UPDATE_IDLE,
	UPDATE_RUNNING,
	UPDATE_DONE,		// the thread finished; the main thread has not looked yet
	UPDATE_REPORTED		// the main thread has acted on it (or there was nothing to check)
};

// the check: written by its thread before UPDATE_DONE, read by the main thread after
static std::atomic<int>	updateState( UPDATE_IDLE );
static std::thread		updateThread;
static char				updateTag[64];			// the newest release's tag
static char				updateInstallerUrl[512];	// its installer, when it has one
static char				updateInstallerName[128];
static char				updateInstallerSha[65];	// lower-case hex

// the updater, on the main thread
static qboolean			updateOffered;			// an installed copy, a newer release with an installer
static qboolean			updatePopupShown;

// What's New
static cvar_t			*cl_lastVersion;		// the version the player last saw the notes of
static cvar_t			*cl_whatsNew;
static qboolean			changelogChecked;		// once a run, on the main menu

// the download: its thread writes these, the main thread polls them
static std::atomic<int>	dlState( UPDATE_IDLE );
static std::atomic<int>	dlPercent( -1 );
static std::atomic<bool>	dlCancel( false );
static std::thread		dlThread;
static char				dlError[128];
static char				dlPath[MAX_OSPATH];		// where the installer is saved
static int				dlShownPercent = -2;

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
CL_Update_JsonString

The string value of the first "key" at or after from in GitHub's answer (escapes are not undone: the
values read here have none). Returns where the value ends, or NULL.
==================
*/
static const char *CL_Update_JsonString( const char *from, const char *key, char *out, int outSize ) {
	char		quoted[64];
	const char	*p;
	int			n = 0;

	Com_sprintf( quoted, sizeof( quoted ), "\"%s\"", key );
	p = strstr( from, quoted );
	if ( !p ) {
		return NULL;
	}
	p += strlen( quoted );
	while ( *p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' ) p++;
	if ( *p++ != ':' ) {
		return NULL;
	}
	while ( *p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' ) p++;
	if ( *p++ != '"' ) {
		return NULL;
	}
	while ( *p && *p != '"' && n < outSize - 1 ) {
		out[n++] = *p++;
	}
	out[n] = '\0';
	return ( *p == '"' && n > 0 ) ? p : NULL;
}

/*
==================
CL_Update_FindInstaller

The release's installer: the asset whose name ends in -installer.exe, its download address (which
must be this repository's release download) and its SHA-256. False when any is missing.
==================
*/
static qboolean CL_Update_FindInstaller( const char *json ) {
	const char	*p = json, *next;
	char		name[128], digest[80], url[512], prefix[256];
	int			len, i;

	while ( ( next = CL_Update_JsonString( p, "name", name, sizeof( name ) ) ) != NULL ) {
		p = next;
		len = (int)strlen( name );
		if ( len < 14 || Q_stricmp( name + len - 14, "-installer.exe" ) ) {
			continue;
		}
		// the asset's fields follow its name: digest, then the download address
		if ( !CL_Update_JsonString( p, "digest", digest, sizeof( digest ) ) || Q_stricmpn( digest, "sha256:", 7 )
			|| strlen( digest ) != 7 + 64 || !CL_Update_JsonString( p, "browser_download_url", url, sizeof( url ) ) ) {
			return qfalse;
		}
		// this repository's release download, of this very file (so the digest read was this asset's)
		Com_sprintf( prefix, sizeof( prefix ), "https://github.com/%s/releases/download/", BONSAI_UPDATE_REPO );
		i = (int)strlen( url );
		if ( Q_stricmpn( url, prefix, (int)strlen( prefix ) ) || i <= len || url[i - len - 1] != '/'
			|| strcmp( url + i - len, name ) ) {
			return qfalse;
		}
		for ( i = 0; i < 64; i++ ) {
			char c = (char)tolower( digest[7 + i] );
			if ( !( ( c >= '0' && c <= '9' ) || ( c >= 'a' && c <= 'f' ) ) ) {
				return qfalse;
			}
			updateInstallerSha[i] = c;
		}
		updateInstallerSha[64] = '\0';
		for ( i = 0; name[i]; i++ ) {		// it becomes a file name: nothing but these
			if ( !isalnum( (unsigned char)name[i] ) && name[i] != '-' && name[i] != '_' && name[i] != '.' ) {
				return qfalse;
			}
		}
		Q_strncpyz( updateInstallerName, name, sizeof( updateInstallerName ) );
		Q_strncpyz( updateInstallerUrl, url, sizeof( updateInstallerUrl ) );
		return qtrue;
	}
	return qfalse;
}

#ifdef _WIN32
/*
==================
CL_Update_Open

An HTTPS GET of url, answered 200. Runs on the threads: no engine calls here but string helpers.
==================
*/
static qboolean CL_Update_Open( const char *url, const wchar_t *headers, HINTERNET handles[3] ) {
	wchar_t			wurl[512], host[256], path[512], agent[64];
	URL_COMPONENTS	uc;
	DWORD			status = 0, statusSize = sizeof( status );

	handles[0] = handles[1] = handles[2] = NULL;
	if ( !MultiByteToWideChar( CP_UTF8, 0, url, -1, wurl, ARRAY_LEN( wurl ) ) ) {
		return qfalse;
	}
	memset( &uc, 0, sizeof( uc ) );
	uc.dwStructSize = sizeof( uc );
	uc.lpszHostName = host;
	uc.dwHostNameLength = ARRAY_LEN( host );
	uc.lpszUrlPath = path;
	uc.dwUrlPathLength = ARRAY_LEN( path );
	if ( !WinHttpCrackUrl( wurl, 0, 0, &uc ) || uc.nScheme != INTERNET_SCHEME_HTTPS ) {
		return qfalse;
	}
	swprintf( agent, ARRAY_LEN( agent ), L"jk2bonsai/%hs", BONSAI_VERSION );

	handles[0] = WinHttpOpen( agent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0 );
	if ( !handles[0] ) {
		return qfalse;
	}
	WinHttpSetTimeouts( handles[0], UPDATE_TIMEOUT_MS, UPDATE_TIMEOUT_MS, UPDATE_TIMEOUT_MS, UPDATE_TIMEOUT_MS );
	handles[1] = WinHttpConnect( handles[0], host, uc.nPort, 0 );
	if ( !handles[1] ) {
		return qfalse;
	}
	// (a release download is redirected to GitHub's file host; WinHTTP follows it, never to plain http)
	handles[2] = WinHttpOpenRequest( handles[1], L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE );
	if ( !handles[2] ) {
		return qfalse;
	}
	if ( !WinHttpSendRequest( handles[2], headers ? headers : WINHTTP_NO_ADDITIONAL_HEADERS, headers ? (DWORD)-1L : 0,
			WINHTTP_NO_REQUEST_DATA, 0, 0, 0 )
		|| !WinHttpReceiveResponse( handles[2], NULL ) ) {
		return qfalse;
	}
	return (qboolean)( WinHttpQueryHeaders( handles[2], WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
		WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX ) && status == 200 );
}

static void CL_Update_Close( HINTERNET handles[3] ) {
	for ( int i = 2; i >= 0; i-- ) {
		if ( handles[i] ) {
			WinHttpCloseHandle( handles[i] );
		}
	}
}

/*
==================
CL_Update_Fetch

GitHub's answer for the newest release, into buf.
==================
*/
static qboolean CL_Update_Fetch( char *buf, int bufSize ) {
	HINTERNET	h[3];
	DWORD		got;
	int			len = 0;
	qboolean	ok = qfalse;

	if ( CL_Update_Open( va( "https://api.github.com/repos/%s/releases/latest", BONSAI_UPDATE_REPO ),
			L"Accept: application/vnd.github+json\r\n", h ) ) {
		while ( len < bufSize - 1 && WinHttpReadData( h[2], buf + len, (DWORD)( bufSize - 1 - len ), &got ) && got > 0 ) {
			len += (int)got;
		}
		buf[len] = '\0';
		ok = (qboolean)( len > 0 );
	}
	CL_Update_Close( h );
	return ok;
}
#endif

static void CL_Update_Thread( void ) {
#ifdef _WIN32
	static char	json[65536];		// the release's description comes too

	updateTag[0] = updateInstallerUrl[0] = '\0';
	if ( CL_Update_Fetch( json, sizeof( json ) ) && CL_Update_JsonString( json, "tag_name", updateTag, sizeof( updateTag ) ) ) {
		if ( !CL_Update_FindInstaller( json ) ) {
			updateInstallerUrl[0] = '\0';
		}
	} else {
		updateTag[0] = '\0';
	}
#endif
	updateState = UPDATE_DONE;
}

/*
==================
CL_Update_Installed

Whether this copy was installed with jk2bonsai's installer, which can then update it: an INSTALLED
build with the installer's uninstall.exe beside the program. Its folder goes into folder.
==================
*/
static qboolean CL_Update_Installed( char *folder, int folderSize ) {
#if defined( _WIN32 ) && defined( INSTALLED )
	char	exe[MAX_OSPATH], *slash;
	DWORD	len = GetModuleFileNameA( NULL, exe, sizeof( exe ) );

	if ( len == 0 || len >= sizeof( exe ) || !( slash = strrchr( exe, '\\' ) ) ) {
		return qfalse;
	}
	*slash = '\0';
	Q_strncpyz( folder, exe, folderSize );
	return (qboolean)( GetFileAttributesA( va( "%s\\uninstall.exe", exe ) ) != INVALID_FILE_ATTRIBUTES );
#else
	return qfalse;
#endif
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

#ifdef _WIN32
/*
==================
CL_Update_DownloadThread

Saves the installer to dlPath while hashing it, and keeps it only when its SHA-256 is GitHub's.
==================
*/
static void CL_Update_DownloadThread( void ) {
	static char			chunk[65536];
	HINTERNET			h[3];
	BCRYPT_ALG_HANDLE	alg = NULL;
	BCRYPT_HASH_HANDLE	hash = NULL;
	unsigned char		digest[32];
	char				hex[65];
	wchar_t				lengthText[32];
	DWORD				lengthSize = sizeof( lengthText ), got;
	long long			total = 0, length = 0;
	FILE				*f = NULL;
	int					i;
	bool				ok = false;

	dlError[0] = '\0';
	if ( !CL_Update_Open( updateInstallerUrl, NULL, h ) ) {
		Q_strncpyz( dlError, "GitHub could not be reached", sizeof( dlError ) );
		goto done;
	}
	if ( WinHttpQueryHeaders( h[2], WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, lengthText, &lengthSize, WINHTTP_NO_HEADER_INDEX ) ) {
		length = _wtoi64( lengthText );
	}
	if ( BCryptOpenAlgorithmProvider( &alg, BCRYPT_SHA256_ALGORITHM, NULL, 0 ) < 0
		|| BCryptCreateHash( alg, &hash, NULL, 0, NULL, 0, 0 ) < 0 ) {
		Q_strncpyz( dlError, "no SHA-256 on this system", sizeof( dlError ) );
		goto done;
	}
	f = fopen( dlPath, "wb" );
	if ( !f ) {
		Q_strncpyz( dlError, "the download could not be saved", sizeof( dlError ) );
		goto done;
	}
	while ( WinHttpReadData( h[2], chunk, sizeof( chunk ), &got ) && got > 0 ) {
		if ( dlCancel ) {
			Q_strncpyz( dlError, "cancelled", sizeof( dlError ) );
			goto done;
		}
		total += got;
		if ( total > UPDATE_MAX_BYTES || fwrite( chunk, 1, got, f ) != got
			|| BCryptHashData( hash, (PUCHAR)chunk, got, 0 ) < 0 ) {
			Q_strncpyz( dlError, "the download could not be saved", sizeof( dlError ) );
			goto done;
		}
		if ( length > 0 ) {
			dlPercent = (int)( total * 100 / length );
		}
	}
	if ( fclose( f ) ) {
		f = NULL;
		Q_strncpyz( dlError, "the download could not be saved", sizeof( dlError ) );
		goto done;
	}
	f = NULL;
	if ( total == 0 || ( length > 0 && total != length ) ) {
		Q_strncpyz( dlError, "the download was cut off", sizeof( dlError ) );
		goto done;
	}
	if ( BCryptFinishHash( hash, digest, sizeof( digest ), 0 ) < 0 ) {
		Q_strncpyz( dlError, "no SHA-256 on this system", sizeof( dlError ) );
		goto done;
	}
	for ( i = 0; i < 32; i++ ) {
		Com_sprintf( hex + i * 2, 3, "%02x", digest[i] );
	}
	if ( strcmp( hex, updateInstallerSha ) ) {
		Q_strncpyz( dlError, "the download is not the release's installer (its SHA-256 differs)", sizeof( dlError ) );
		goto done;
	}
	ok = true;

done:
	if ( f ) fclose( f );
	if ( hash ) BCryptDestroyHash( hash );
	if ( alg ) BCryptCloseAlgorithmProvider( alg, 0 );
	CL_Update_Close( h );
	if ( !ok ) {
		DeleteFileA( dlPath );
	}
	dlState = ok ? UPDATE_DONE : UPDATE_REPORTED;
}

/*
==================
CL_Update_PsQuote

s inside single quotes for PowerShell ('' for ').
==================
*/
static void CL_Update_PsQuote( char *out, int outSize, const char *s ) {
	int n = 0;

	if ( outSize < 3 ) {
		return;
	}
	out[n++] = '\'';
	for ( ; *s && n < outSize - 3; s++ ) {
		if ( *s == '\'' ) {
			out[n++] = '\'';
		}
		out[n++] = *s;
	}
	out[n++] = '\'';
	out[n] = '\0';
}

/*
==================
CL_Update_RunInstaller

Starts a hidden PowerShell that waits for this game to close, runs the installer quietly into the
game's folder (Windows asks the player whether it may), deletes it and starts the game again (also
when the installer was refused). Its script goes as -EncodedCommand: UTF-16LE in base64.
==================
*/
static qboolean CL_Update_RunInstaller( const char *folder ) {
	static const char	b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	static char			script[4096];
	static char			encoded[24576];
	static wchar_t		wscript[4096];
	static wchar_t		command[26000];
	char				exe[MAX_OSPATH], qInst[MAX_OSPATH * 2 + 4], qDir[MAX_OSPATH * 2 + 4], qExe[MAX_OSPATH * 2 + 4];
	char				dirArg[MAX_OSPATH + 8], qDirArg[MAX_OSPATH * 2 + 12];
	const unsigned char	*bytes;
	int					wlen, nbytes, i, n = 0;
	STARTUPINFOW		si;
	PROCESS_INFORMATION	pi;

	if ( !GetModuleFileNameA( NULL, exe, sizeof( exe ) ) ) {
		return qfalse;
	}
	Com_sprintf( dirArg, sizeof( dirArg ), "/D=%s", folder );	// NSIS: last, and not in quotes
	CL_Update_PsQuote( qInst, sizeof( qInst ), dlPath );
	CL_Update_PsQuote( qDir, sizeof( qDir ), folder );
	CL_Update_PsQuote( qDirArg, sizeof( qDirArg ), dirArg );
	CL_Update_PsQuote( qExe, sizeof( qExe ), exe );
	Com_sprintf( script, sizeof( script ),
		"$ErrorActionPreference = 'SilentlyContinue'\n"
		"Wait-Process -Id %lu -Timeout 60\n"
		"try { Start-Process -FilePath %s -ArgumentList '/S', %s -Wait -ErrorAction Stop } catch {}\n"
		"Remove-Item -LiteralPath %s -Force\n"
		"Start-Process -FilePath %s -WorkingDirectory %s\n",
		(unsigned long)GetCurrentProcessId(), qInst, qDirArg, qInst, qExe, qDir );

	wlen = MultiByteToWideChar( CP_ACP, 0, script, -1, wscript, ARRAY_LEN( wscript ) ) - 1;
	if ( wlen <= 0 ) {
		return qfalse;
	}
	bytes = (const unsigned char *)wscript;
	nbytes = wlen * 2;
	for ( i = 0; i < nbytes; i += 3 ) {
		unsigned v = bytes[i] << 16 | ( i + 1 < nbytes ? bytes[i + 1] << 8 : 0 ) | ( i + 2 < nbytes ? bytes[i + 2] : 0 );
		encoded[n++] = b64[( v >> 18 ) & 63];
		encoded[n++] = b64[( v >> 12 ) & 63];
		encoded[n++] = i + 1 < nbytes ? b64[( v >> 6 ) & 63] : '=';
		encoded[n++] = i + 2 < nbytes ? b64[v & 63] : '=';
	}
	encoded[n] = '\0';
	swprintf( command, ARRAY_LEN( command ), L"powershell.exe -NoProfile -NonInteractive -WindowStyle Hidden -EncodedCommand %hs", encoded );

	memset( &si, 0, sizeof( si ) );
	si.cb = sizeof( si );
	memset( &pi, 0, sizeof( pi ) );
	// a hidden console of its own (with DETACHED_PROCESS, no console, PowerShell quits without running)
	if ( !CreateProcessW( NULL, command, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi ) ) {
		return qfalse;
	}
	CloseHandle( pi.hThread );
	CloseHandle( pi.hProcess );
	return qtrue;
}
#endif

/*
==================
CL_Update_f

bonsai_update: downloads the newer release's installer and installs it (the pop-up's Update now).
bonsai_update cancel: stops a download (the pop-up's Later).
==================
*/
static void CL_Update_f( void ) {
#ifdef _WIN32
	char	temp[MAX_OSPATH];
	DWORD	len;

	if ( !Q_stricmp( Cmd_Argv( 1 ), "cancel" ) ) {
		dlCancel = true;
		return;
	}
	if ( !updateOffered ) {
		Com_Printf( "There is no update to install: %s\n", updateTag[0] ? "this copy updates with its installer only"
			: "no newer jk2bonsai release was found" );
		return;
	}
	if ( dlThread.joinable() ) {
		if ( dlState == UPDATE_RUNNING ) {
			return;			// it is downloading
		}
		dlThread.join();
	}
	len = GetTempPathA( sizeof( temp ), temp );
	if ( len == 0 || len >= sizeof( temp ) ) {
		Cvar_Set( "cl_updateStatus", "The download could not be saved." );
		return;
	}
	CreateDirectoryA( va( "%sjk2bonsai-update", temp ), NULL );
	Com_sprintf( dlPath, sizeof( dlPath ), "%sjk2bonsai-update\\%s", temp, updateInstallerName );
	dlState = UPDATE_RUNNING;
	dlPercent = -1;
	dlCancel = false;
	dlShownPercent = -2;
	Cvar_Set( "cl_updateStatus", "Downloading..." );
	Com_Printf( "downloading %s\n", updateInstallerUrl );
	dlThread = std::thread( CL_Update_DownloadThread );
#else
	Com_Printf( "This build does not update itself.\n" );
#endif
}

/*
==================
CL_UpdateCheck_Frame

On the main thread: tells the player about a newer release once the check has an answer, offers
an installed copy's update on the main menu, and follows a download.
==================
*/
/*
==================
CL_Changelog_Open

Opens What's New over the menus (in game, over the in-game menu): since "" is this version's
notes, a version the notes of those after it, "all" every version's.
==================
*/
static void CL_Changelog_Open( const char *since ) {
	Cvar_Set( "ui_changelogSince", since );
	if ( cls.state == CA_ACTIVE && uivm ) {
		VM_Call( uivm, UI_SET_ACTIVE_MENU, UIMENU_INGAME );
	}
	Cbuf_ExecuteText( EXEC_NOW, "bonsaiChangelogPopup\n" );
}

/*
==================
CL_Changelog_f

changelog: shows What's New, every version's notes.
==================
*/
static void CL_Changelog_f( void ) {
	CL_Changelog_Open( "all" );
}

/*
==================
CL_Changelog_Frame

The first time a version reaches the main menu, its notes; the version is recorded once they
were shown, so a start that skipped them (cl_whatsNew 1 and commands on the command line) leaves
them for the next.
==================
*/
static void CL_Changelog_Frame( void ) {
	char since[MAX_CVAR_VALUE_STRING];

	if ( changelogChecked || cls.state != CA_DISCONNECTED || !cls.uiStarted || !( cls.keyCatchers & KEYCATCH_UI )
		|| com_sv_running->integer || CL_Report_Waiting() ) {		// after the crash report's question
		return;
	}
	changelogChecked = qtrue;
	if ( !Q_stricmp( cl_lastVersion->string, BONSAI_VERSION ) || cl_whatsNew->integer <= 0
		|| ( cl_whatsNew->integer == 1 && com_startupCommands ) ) {
		return;
	}
	Q_strncpyz( since, cl_lastVersion->string, sizeof( since ) );
	Com_DPrintf( "What's New: %s, last seen %s\n", BONSAI_VERSION, since[0] ? since : "(none)" );
	Cvar_Set( "cl_lastVersion", BONSAI_VERSION );
	CL_Changelog_Open( since );
}

void CL_UpdateCheck_Frame( void ) {
	int		have[3], latest[3], i;
	char	folder[MAX_OSPATH];

	CL_Changelog_Frame();

	if ( updateState == UPDATE_DONE ) {
		if ( updateThread.joinable() ) {
			updateThread.join();
		}
		updateState = UPDATE_REPORTED;

		if ( !updateTag[0] ) {
			Com_DPrintf( "release check: no answer\n" );
		} else if ( !CL_Update_ParseVersion( BONSAI_VERSION, have ) || !CL_Update_ParseVersion( updateTag, latest ) ) {
			Com_DPrintf( "release check: cannot compare %s with %s\n", updateTag, BONSAI_VERSION );
		} else {
			for ( i = 0; i < 3 && latest[i] == have[i]; i++ ) {
			}
			if ( i == 3 || latest[i] < have[i] ) {
				Com_DPrintf( "release check: %s is the newest release\n", BONSAI_VERSION );
			} else {
				Cvar_Set( "cl_motdString", va( "jk2bonsai %d.%d.%d is available: github.com/%s/releases",
					latest[0], latest[1], latest[2], BONSAI_UPDATE_REPO ) );
				Com_Printf( "^3jk2bonsai %d.%d.%d is available^7 (this is %s): https://github.com/%s/releases/latest\n",
					latest[0], latest[1], latest[2], BONSAI_VERSION, BONSAI_UPDATE_REPO );
				if ( updateInstallerUrl[0] && CL_Update_Installed( folder, sizeof( folder ) ) ) {
					updateOffered = qtrue;
					Cvar_Set( "cl_updateVersion", va( "%d.%d.%d", latest[0], latest[1], latest[2] ) );
					Cvar_Set( "cl_updateStatus", "" );
				}
			}
		}
	}

	// the pop-up, once, on the main menu
	if ( updateOffered && !updatePopupShown && cls.state == CA_DISCONNECTED && cls.uiStarted
		&& ( cls.keyCatchers & KEYCATCH_UI ) && !com_sv_running->integer
		&& !CL_Report_Waiting() && changelogChecked ) {		// after the crash report's question and What's New
		updatePopupShown = qtrue;
		Cbuf_AddText( "bonsaiUpdatePopup\n" );
	}

#ifdef _WIN32
	// a download
	if ( dlState == UPDATE_RUNNING ) {
		int percent = dlPercent;
		if ( percent != dlShownPercent && percent >= 0 ) {
			dlShownPercent = percent;
			Cvar_Set( "cl_updateStatus", va( "Downloading... %d%%", percent ) );
		}
	} else if ( dlState == UPDATE_DONE ) {
		dlState = UPDATE_IDLE;
		if ( dlThread.joinable() ) {
			dlThread.join();
		}
		if ( CL_Update_Installed( folder, sizeof( folder ) ) && CL_Update_RunInstaller( folder ) ) {
			Cvar_Set( "cl_updateStatus", "Installing: the game closes and starts again." );
			Com_Printf( "installing jk2bonsai %s into %s; the game starts again when it is done\n",
				Cvar_VariableString( "cl_updateVersion" ), folder );
			Cbuf_AddText( "quit\n" );
		} else {
			DeleteFileA( dlPath );
			Cvar_Set( "cl_updateStatus", "The installer could not be started." );
		}
	} else if ( dlState == UPDATE_REPORTED ) {
		dlState = UPDATE_IDLE;
		if ( dlThread.joinable() ) {
			dlThread.join();
		}
		if ( Q_stricmp( dlError, "cancelled" ) ) {
			Cvar_Set( "cl_updateStatus", va( "The update failed: %s.", dlError ) );
			Com_Printf( "^3the update failed:^7 %s\n", dlError );
		} else {
			Cvar_Set( "cl_updateStatus", "" );
		}
	}
#endif
}

/*
==================
CL_UpdateCheck_Init

The updater's command and cvars (with the client's).
==================
*/
void CL_UpdateCheck_Init( void ) {
	Cvar_Get( "cl_updateVersion", "", CVAR_ROM );
	Cvar_Get( "cl_updateStatus", "", CVAR_ROM );
	Cmd_AddCommand( "bonsai_update", CL_Update_f );
	cl_lastVersion = Cvar_Get( "cl_lastVersion", "", CVAR_ARCHIVE );
	cl_whatsNew = Cvar_Get( "cl_whatsNew", "1", CVAR_ARCHIVE );
	Cvar_Get( "ui_changelogSince", "", 0 );
	Cmd_AddCommand( "changelog", CL_Changelog_f );
}

/*
==================
CL_UpdateCheck_Shutdown

Stops a download and waits for the threads (they give up within their timeouts).
==================
*/
void CL_UpdateCheck_Shutdown( void ) {
	Cmd_RemoveCommand( "bonsai_update" );
	Cmd_RemoveCommand( "changelog" );
	dlCancel = true;
	if ( dlThread.joinable() ) {
		dlThread.join();
	}
	if ( updateThread.joinable() ) {
		updateThread.join();
	}
}
