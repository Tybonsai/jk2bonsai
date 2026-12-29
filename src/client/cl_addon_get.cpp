// cl_addon_get.cpp -- "Get add-ons": the list of add-ons a player can fetch, and fetching one
//
// The list is a small text file in a repository of its own (BONSAI_ADDON_LIST, set at build time;
// cl_addonList). This engine names no add-on: what is offered is whatever that file says today.
//
//   list 1
//   addon "<its folder in addons>"
//   {
//       title    "..."       version "1.2"    about "..."    content 1      (as in addon.txt, cl_addon.cpp)
//       size     104         megabytes, shown before it is fetched
//       url      "https://github.com/<owner>/<repository>/releases/download/<tag>/<file>.zip"
//       sha256   "..."       of that very file
//   }
//
// When it is read: when the player opens Get add-ons, and once a run at the main menu if an add-on is
// installed and cl_motd is on, to say (once for each version) that a newer one is out. An add-on is never
// fetched by itself, and one the player does not have is never brought up.
//
// Fetching: the zip is saved beside the add-ons (addons/.get), kept only when its SHA-256 is the list's,
// unpacked there with Windows' own tar.exe, and moved into addons/<folder> when it is whole. What an older
// copy had beside its own files (built.txt, a player's files) moves along. If anything fails, the older copy
// stays. Only from the main menu, and nothing is started. The requests carry nothing about the player.

#include "client.h"
#include <mv_setup.h>

#include <atomic>
#include <string>
#include <thread>

#ifdef _WIN32
#include "../qcommon/https_win.h"
#endif

#define LISTED_MAX			16
#define LIST_MAX_BYTES		65536
#define ADDON_MAX_BYTES		( 1024LL << 20 )

typedef struct {
	char	id[MAX_QPATH];		// its folder in addons
	char	title[48];
	char	version[24];
	char	about[MAX_CVAR_VALUE_STRING];
	char	owner[48];			// whose release it is, shown
	char	url[512];
	char	sha256[65];
	int		content;
	int		size;
} listed_t;

enum { STEP_IDLE, STEP_RUNNING, STEP_DONE };

static cvar_t	*cl_addonList;
static cvar_t	*cl_addonUpdateNotice;	// the last newer version told about by itself: not told twice
extern cvar_t	*cl_motd;

static listed_t	listed[LISTED_MAX];
static int		listedCount;
static int		listedShown;
static qboolean	listRead;				// it was read in this run
static qboolean	listFailed;
static qboolean	startChecked;			// once a run, on the main menu
static qboolean	startWaiting;			// the start's own check is under way: tell about a newer version

#ifdef _WIN32
// the list: written by its thread before STEP_DONE, read by the main thread after
static std::atomic<int>		listStep( STEP_IDLE );
static std::thread			listThread;
static std::string			listUrl, listText;

// fetching: the same
static std::atomic<int>		getStep( STEP_IDLE );
static std::atomic<int>		getPercent( -1 );		// 101: unpacking
static std::atomic<bool>	getCancel( false );
static std::thread			getThread;
static std::string			getUrl, getSha, getId, getTitle, getAddons, getOld, getError;
static bool					getLocal;
#endif
static char		getSaid[128];			// how the last one ended, and for which
static char		getSaidId[MAX_QPATH];

static qboolean Get_Local( void ) {		// (tests: a list and zips on this very PC)
	return (qboolean)!Q_stricmpn( cl_addonList->string, "http://127.0.0.1:", 17 );
}

static qboolean Get_Busy( void ) {
#ifdef _WIN32
	return (qboolean)( getStep != STEP_IDLE );
#else
	return qfalse;
#endif
}

/*
==================
Get_ReadList

The list's text into listed. An entry that is not whole or asks for something else than a GitHub
release's zip is left out.
==================
*/
static void Get_ReadList( const char *text ) {
	const char	*p = text, *token;
	char		key[MAX_TOKEN_CHARS];
	listed_t	a;
	int			i;

	listedCount = 0;
	if ( Q_stricmp( COM_ParseExt( &p, qtrue ), "list" ) || atoi( COM_ParseExt( &p, qfalse ) ) != 1 ) {
		listFailed = qtrue;			// not a list, or one for a later engine
		return;
	}
	while ( listedCount < LISTED_MAX ) {
		token = COM_ParseExt( &p, qtrue );
		if ( Q_stricmp( token, "addon" ) ) {
			break;
		}
		memset( &a, 0, sizeof( a ) );
		Q_strncpyz( a.id, COM_ParseExt( &p, qfalse ), sizeof( a.id ) );
		if ( Q_stricmp( COM_ParseExt( &p, qtrue ), "{" ) ) {
			break;
		}
		while ( 1 ) {
			Q_strncpyz( key, COM_ParseExt( &p, qtrue ), sizeof( key ) );
			if ( !key[0] || !Q_stricmp( key, "}" ) ) {
				break;
			}
			token = COM_ParseExt( &p, qfalse );
			if ( !Q_stricmp( key, "title" ) ) {
				CL_Addon_Text( a.title, sizeof( a.title ), token );
			} else if ( !Q_stricmp( key, "version" ) ) {
				CL_Addon_Text( a.version, sizeof( a.version ), token );
			} else if ( !Q_stricmp( key, "about" ) ) {
				CL_Addon_Text( a.about, sizeof( a.about ), token );
			} else if ( !Q_stricmp( key, "content" ) ) {
				a.content = atoi( token );
			} else if ( !Q_stricmp( key, "size" ) ) {
				a.size = atoi( token );
			} else if ( !Q_stricmp( key, "url" ) && strlen( token ) < sizeof( a.url ) ) {
				Q_strncpyz( a.url, token, sizeof( a.url ) );
			} else if ( !Q_stricmp( key, "sha256" ) && strlen( token ) == 64 ) {
				Q_strncpyz( a.sha256, token, sizeof( a.sha256 ) );
			}
		}
		for ( i = 0; a.id[i] && ( isalnum( (unsigned char)a.id[i] ) || a.id[i] == '-' || a.id[i] == '_' ); i++ ) {
		}
		if ( !i || a.id[i] || !Q_stricmp( a.id, "addons" ) || !a.title[0] || !a.version[0] || strlen( a.sha256 ) != 64 ) {
			continue;
		}
		for ( i = 0; i < 64 && isxdigit( (unsigned char)a.sha256[i] ); i++ ) {
		}
		if ( i < 64 ) {
			continue;
		}
		if ( Get_Local() && !Q_stricmpn( a.url, "http://127.0.0.1:", 17 ) ) {
			Q_strncpyz( a.owner, "this PC", sizeof( a.owner ) );
		} else if ( !strncmp( a.url, "https://github.com/", 19 ) && strstr( a.url, "/releases/download/" ) && !strstr( a.url, ".." ) ) {
			for ( i = 0; i < (int)sizeof( a.owner ) - 1 && a.url[19 + i] && a.url[19 + i] != '/'; i++ ) {
				a.owner[i] = a.url[19 + i];
			}
			Q_strncpyz( a.owner, va( "github.com/%s", a.owner ), sizeof( a.owner ) );
		} else {
			continue;
		}
		listed[listedCount++] = a;
	}
}

/*
==================
CL_AddonGet_Newer

The version the list has of an installed add-on, when it is a newer one than this; else NULL.
==================
*/
const char *CL_AddonGet_Newer( const char *id, const char *version ) {
	for ( int i = 0; i < listedCount; i++ ) {
		if ( !Q_stricmp( listed[i].id, id ) && CL_Update_IsNewer( listed[i].version, version ) ) {
			return listed[i].version;
		}
	}
	return NULL;
}

/*
==================
Get_Show

The listed add-on the pop-up shows, into its cvars. cl_addonGetState is which button it has.
==================
*/
static void Get_Show( void ) {
	const listed_t	*a;
	const char		*state = "none";
	char			have[24], status[MAX_CVAR_VALUE_STRING] = "";
	qboolean		installed;

	Cvar_Set( "cl_addonsListed", va( "%i", listedCount ) );
	if ( !cl_addonList->string[0] ) {
		Cvar_Set( "cl_addonGetState", "off" );
		return;
	}
	if ( !listedCount ) {
		Cvar_Set( "cl_addonGetTitle", "" );
		Cvar_Set( "cl_addonGetVersion", "" );
		Cvar_Set( "cl_addonGetAbout", "" );
		Cvar_Set( "cl_addonGetStatus", listFailed ? "The list of add-ons could not be read. Try again later."
			: listRead ? "There are no add-ons to get right now." : "Looking for add-ons..." );
		Cvar_Set( "cl_addonGetState", "none" );
		return;
	}
	listedShown %= listedCount;
	a = &listed[listedShown];
	installed = CL_Addon_Installed( a->id, have, sizeof( have ), NULL, 0 );
	if ( Get_Busy() ) {
		state = "busy";
#ifdef _WIN32
		int percent = getPercent;
		Q_strncpyz( status, getCancel ? "Stopping..." : percent > 100 ? "Unpacking..."
			: percent >= 0 ? va( "Downloading %s... %i%%", getTitle.c_str(), percent ) : va( "Downloading %s...", getTitle.c_str() ),
			sizeof( status ) );
#endif
	} else if ( getSaid[0] && !Q_stricmp( getSaidId, a->id ) ) {
		Q_strncpyz( status, getSaid, sizeof( status ) );
		state = !installed ? "get" : CL_Update_IsNewer( a->version, have ) ? "update" : "have";
	} else if ( a->content > Cvar_VariableIntegerValue( "cl_contentVersion" ) ) {
		Q_strncpyz( status, "It is for a newer jk2bonsai: update the game first.", sizeof( status ) );
	} else if ( installed && CL_Update_IsNewer( a->version, have ) ) {
		state = "update";
		Com_sprintf( status, sizeof( status ), "You have version %s.", have );
	} else if ( installed ) {
		state = "have";
		Q_strncpyz( status, "You have it: it is under ADD-ONS.", sizeof( status ) );
	} else {
		state = "get";
		Q_strncpyz( status, "It is a program like any other on your PC: get it only if you trust who made it.", sizeof( status ) );
	}
	Cvar_Set( "cl_addonGetTitle", a->title );
	Cvar_Set( "cl_addonGetVersion", a->size > 0 ? va( "Version %s, %i MB, from %s", a->version, a->size, a->owner )
		: va( "Version %s, from %s", a->version, a->owner ) );
	Cvar_Set( "cl_addonGetAbout", a->about );
	Cvar_Set( "cl_addonGetStatus", status );
	Cvar_Set( "cl_addonGetState", state );
}

#ifdef _WIN32
static void Get_ListThread( void ) {
	int status = 0;

	if ( !HTTPS_Send( "GET", listUrl.c_str(), NULL, NULL, 0, listText, status, LIST_MAX_BYTES, 0,
			!strncmp( listUrl.c_str(), "http://127.0.0.1:", 17 ) ) || status != 200 || listText.size() >= LIST_MAX_BYTES ) {
		listText.clear();
	}
	listStep = STEP_DONE;
}
#endif

static void Get_Fetch( void ) {
#ifdef _WIN32
	if ( listStep != STEP_IDLE || !cl_addonList->string[0] ) {
		return;
	}
	listUrl = cl_addonList->string;
	listRead = listFailed = qfalse;
	listStep = STEP_RUNNING;
	listThread = std::thread( Get_ListThread );
#endif
}

#ifdef _WIN32
// ------------------------------------------------------------------ the thread that fetches an add-on
// (nothing of the engine here: it is not the main thread)

static bool Get_There( const std::string &path ) {
	return GetFileAttributesA( path.c_str() ) != INVALID_FILE_ATTRIBUTES;
}

// a folder and all in it; of a link to another folder only the link
static void Get_RemoveTree( const std::string &path ) {
	WIN32_FIND_DATAA	found;
	DWORD				attributes = GetFileAttributesA( path.c_str() );
	HANDLE				h;

	if ( attributes == INVALID_FILE_ATTRIBUTES ) {
		return;
	}
	if ( attributes & FILE_ATTRIBUTE_READONLY ) {
		SetFileAttributesA( path.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY );
	}
	if ( !( attributes & FILE_ATTRIBUTE_DIRECTORY ) ) {
		DeleteFileA( path.c_str() );
		return;
	}
	if ( !( attributes & FILE_ATTRIBUTE_REPARSE_POINT ) && ( h = FindFirstFileA( ( path + "\\*" ).c_str(), &found ) ) != INVALID_HANDLE_VALUE ) {
		do {
			if ( strcmp( found.cFileName, "." ) && strcmp( found.cFileName, ".." ) ) {
				Get_RemoveTree( path + "\\" + found.cFileName );
			}
		} while ( FindNextFileA( h, &found ) );
		FindClose( h );
	}
	RemoveDirectoryA( path.c_str() );
}

// a virus scanner may still be reading files just unpacked: a few tries
static bool Get_Move( const std::string &from, const std::string &to ) {
	for ( int i = 0; i < 20; i++ ) {
		if ( MoveFileA( from.c_str(), to.c_str() ) ) {
			return true;
		}
		Sleep( 250 );
	}
	return false;
}

// what an older copy has and the new one does not (built.txt, a player's own files)
static void Get_CarryOver( const std::string &old, const std::string &target ) {
	WIN32_FIND_DATAA	found;
	HANDLE				h = FindFirstFileA( ( old + "\\*" ).c_str(), &found );

	if ( h == INVALID_HANDLE_VALUE ) {
		return;
	}
	do {
		if ( strcmp( found.cFileName, "." ) && strcmp( found.cFileName, ".." ) && !Get_There( target + "\\" + found.cFileName ) ) {
			MoveFileA( ( old + "\\" + found.cFileName ).c_str(), ( target + "\\" + found.cFileName ).c_str() );
		}
	} while ( FindNextFileA( h, &found ) );
	FindClose( h );
}

static bool Get_Unpack( const std::string &zip, const std::string &folder ) {
	char				system[MAX_PATH];
	UINT				len = GetSystemDirectoryA( system, sizeof( system ) );
	STARTUPINFOA		si;
	PROCESS_INFORMATION	pi;
	DWORD				code = 1;

	if ( !len || len >= sizeof( system ) ) {
		return false;
	}
	std::string tar = std::string( system ) + "\\tar.exe";		// (part of Windows 10 and 11; it refuses paths that lead out)
	std::string command = "\"" + tar + "\" -xf \"" + zip + "\" -C \"" + folder + "\"";
	memset( &si, 0, sizeof( si ) );
	si.cb = sizeof( si );
	memset( &pi, 0, sizeof( pi ) );
	if ( !CreateProcessA( tar.c_str(), &command[0], NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, folder.c_str(), &si, &pi ) ) {
		return false;
	}
	while ( WaitForSingleObject( pi.hProcess, 100 ) == WAIT_TIMEOUT ) {
		if ( getCancel ) {
			TerminateProcess( pi.hProcess, 1 );
			WaitForSingleObject( pi.hProcess, 5000 );
			break;
		}
	}
	GetExitCodeProcess( pi.hProcess, &code );
	CloseHandle( pi.hThread );
	CloseHandle( pi.hProcess );
	return code == 0 && !getCancel;
}

static void Get_Progress( long long done, long long length, void *context ) {
	if ( length > 0 ) {
		getPercent = (int)( done * 100 / length );
	}
}

static std::string Get_Install( void ) {
	const std::string	place = getAddons + "\\.get", zip = place + "\\addon.zip", unpacked = place + "\\new",
						target = getAddons + "\\" + getId;
	const std::string	kept[2] = { place + "\\old-" + getId, place + "\\deep-" + getId };
	const std::string	tries[3] = { unpacked + "\\addons\\" + getId, unpacked + "\\" + getId, unpacked };
	std::string			olds[2], from;
	wchar_t				wzip[MAX_OSPATH];
	int					i;

	// an earlier one of this add-on that was cut short (the PC went off) left the older copy in there: back with it
	for ( i = 0; i < 2; i++ ) {
		if ( !Get_There( kept[i] ) ) {
			continue;
		}
		if ( Get_There( target ) ) {
			Get_CarryOver( kept[i], target );
			Get_RemoveTree( kept[i] );
		} else if ( !Get_Move( kept[i], target ) ) {
			return "an older copy in addons\\.get is in use";
		}
	}
	Get_RemoveTree( unpacked );
	CreateDirectoryA( getAddons.c_str(), NULL );
	CreateDirectoryA( place.c_str(), NULL );		// (another add-on's older copy may be in it: it stays)
	if ( !CreateDirectoryA( unpacked.c_str(), NULL )
		|| !MultiByteToWideChar( CP_ACP, 0, zip.c_str(), -1, wzip, ARRAY_LEN( wzip ) ) ) {
		return "jk2bonsai's folder cannot be written to";
	}
	switch ( HTTPS_Download( getUrl.c_str(), wzip, getSha.c_str(), ADDON_MAX_BYTES, Get_Progress, NULL, &getCancel, getLocal ) ) {
	case HTTPS_OK:
		break;
	case HTTPS_UNREACHABLE:
		return "it could not be reached";
	case HTTPS_CANCELLED:
		return "stopped";
	case HTTPS_CUT_OFF:
		return "the download was cut off";
	case HTTPS_WRONG_SHA256:
		return "the file is not the one the list names (its SHA-256 differs)";
	default:
		return "the download could not be saved";
	}
	getPercent = 101;
	if ( !Get_Unpack( zip, unpacked ) ) {
		return getCancel ? "stopped" : "it could not be unpacked";
	}
	for ( i = 0; i < 3 && from.empty(); i++ ) {
		if ( Get_There( tries[i] + "\\addon.txt" ) ) {
			from = tries[i];
		}
	}
	if ( from.empty() ) {
		return "there is no add-on in it";
	}
	// the copy there now: out of the way, and back again if the new one cannot take its place
	if ( Get_There( target ) ) {
		olds[0] = target;
	}
	if ( !getOld.empty() && Q_stricmp( getOld.c_str(), target.c_str() ) && Get_There( getOld ) ) {
		olds[1] = getOld;				// (one that was unpacked a folder too deep)
	}
	for ( i = 0; i < 2; i++ ) {
		if ( !olds[i].empty() && !Get_Move( olds[i], kept[i] ) ) {
			if ( i && !olds[0].empty() ) {
				Get_Move( kept[0], olds[0] );
			}
			return "the copy you have is in use: close it first";
		}
	}
	if ( !Get_Move( from, target ) ) {
		for ( i = 0; i < 2; i++ ) {
			if ( !olds[i].empty() ) {
				Get_Move( kept[i], olds[i] );
			}
		}
		return "it could not be put into the addons folder";
	}
	for ( i = 1; i >= 0; i-- ) {
		if ( !olds[i].empty() ) {
			Get_CarryOver( kept[i], target );
			Get_RemoveTree( kept[i] );
		}
	}
	return "";
}

static void Get_Thread( void ) {
	getError = Get_Install();
	// (an older copy that could not be put back stays in there, and the next try puts it back)
	Get_RemoveTree( getAddons + "\\.get\\new" );
	Get_RemoveTree( getAddons + "\\.get\\addon.zip" );
	RemoveDirectoryA( ( getAddons + "\\.get" ).c_str() );		// only when it is empty
	getStep = STEP_DONE;
}
#endif

/*
==================
Get_Start

The pop-up's GET or UPDATE.
==================
*/
static void Get_Start( void ) {
#ifdef _WIN32
	const char	*state;
	char		have[24], folder[MAX_OSPATH];

	if ( cls.state != CA_DISCONNECTED ) {
		Com_Printf( "Add-ons are fetched from the main menu.\n" );
		return;
	}
	getSaid[0] = '\0';
	Get_Show();
	state = Cvar_VariableString( "cl_addonGetState" );
	if ( !listedCount || Get_Busy() || ( Q_stricmp( state, "get" ) && Q_stricmp( state, "update" ) ) ) {
		return;
	}
	const listed_t *a = &listed[listedShown];
	getAddons = std::string( Cvar_VariableString( "fs_basepath" ) ) + "\\addons";
	getOld = CL_Addon_Installed( a->id, have, sizeof( have ), folder, sizeof( folder ) ) ? getAddons + "\\" + folder : "";
	getUrl = a->url;
	getSha = a->sha256;
	getId = a->id;
	getTitle = a->title;
	getLocal = Get_Local() != qfalse;
	getError.clear();
	getPercent = -1;
	getCancel = false;
	getStep = STEP_RUNNING;
	Com_Printf( "getting %s %s: %s\n", a->title, a->version, a->url );
	getThread = std::thread( Get_Thread );
	Get_Show();
#endif
}

/*
==================
CL_AddonList_f

bonsai_addonlist: says what is listed. bonsai_addonlist refresh | next | get | stop: the pop-up's.
==================
*/
static void CL_AddonList_f( void ) {
	const char *what = Cmd_Argv( 1 );

	if ( !Q_stricmp( what, "get" ) ) {
		Get_Start();
		return;
	}
	if ( !Q_stricmp( what, "stop" ) ) {
#ifdef _WIN32
		getCancel = true;
#endif
	} else if ( !Q_stricmp( what, "next" ) && !Get_Busy() ) {
		listedShown++;
	} else if ( !Q_stricmp( what, "refresh" ) && !Get_Busy() ) {
		getSaid[0] = '\0';
		if ( !listRead || listFailed ) {
			Get_Fetch();
		}
	}
	Get_Show();
	if ( !what[0] ) {
		Com_Printf( "%i add-on%s listed in %s\n", listedCount, listedCount == 1 ? "" : "s", cl_addonList->string );
		for ( int i = 0; i < listedCount; i++ ) {
			Com_Printf( "  %s %s (%s): %s\n", listed[i].title, listed[i].version, listed[i].id, listed[i].url );
		}
	}
}

/*
==================
CL_AddonGet_Frame
==================
*/
void CL_AddonGet_Frame( void ) {
#ifdef _WIN32
	static int	shownPercent = -2;
	qboolean	menu = (qboolean)( cls.state == CA_DISCONNECTED && cls.uiStarted && ( cls.keyCatchers & KEYCATCH_UI )
					&& !com_sv_running->integer );
	int			i;

	// the start's check: only for a player who has an add-on, after the engine's own questions
	if ( !startChecked && menu && CL_UpdateCheck_Quiet() ) {
		startChecked = qtrue;
		if ( cl_motd->integer && Cvar_VariableIntegerValue( "cl_addons" ) > 0 && !listRead ) {
			startWaiting = qtrue;
			Get_Fetch();
		}
	}
	if ( listStep == STEP_DONE ) {
		if ( listThread.joinable() ) {
			listThread.join();
		}
		listStep = STEP_IDLE;
		listRead = qtrue;
		listFailed = qfalse;
		Get_ReadList( listText.c_str() );
		Get_Show();
		CL_Addon_Rescan();			// (its status says when a newer one is out)
	}
	if ( startWaiting && listRead && menu ) {
		startWaiting = qfalse;
		for ( i = 0; i < listedCount && !CL_Addon_NoticeShown(); i++ ) {
			const char	*notice = va( "%s %s", listed[i].id, listed[i].version );
			char		have[24];

			if ( CL_Addon_Installed( listed[i].id, have, sizeof( have ), NULL, 0 ) && CL_Update_IsNewer( listed[i].version, have )
				&& Q_stricmp( cl_addonUpdateNotice->string, notice ) ) {
				Cvar_Set( "cl_addonUpdateNotice", notice );
				listedShown = i;
				Get_Show();
				Cbuf_ExecuteText( EXEC_NOW, "bonsaiAddonsGetPopup\n" );
				break;
			}
		}
	}
	if ( getStep == STEP_RUNNING && getPercent != shownPercent ) {
		shownPercent = getPercent;
		Get_Show();
	} else if ( getStep == STEP_DONE ) {
		if ( getThread.joinable() ) {
			getThread.join();
		}
		getStep = STEP_IDLE;
		shownPercent = -2;
		Q_strncpyz( getSaidId, getId.c_str(), sizeof( getSaidId ) );
		if ( getError.empty() ) {
			Q_strncpyz( getSaid, "It is ready: open it under ADD-ONS.", sizeof( getSaid ) );
			Com_Printf( "%s is in %s\\%s\n", getTitle.c_str(), getAddons.c_str(), getId.c_str() );
		} else if ( getError == "stopped" ) {
			getSaid[0] = '\0';
		} else {
			Com_sprintf( getSaid, sizeof( getSaid ), "That did not work: %s.", getError.c_str() );
			Com_Printf( S_COLOR_YELLOW "%s was not fetched: %s\n", getTitle.c_str(), getError.c_str() );
		}
		CL_Addon_Rescan();
		Get_Show();
	}
#endif
}

void CL_AddonGet_Init( void ) {
	Cvar_Get( "cl_addonsListed", "0", CVAR_ROM );
	Cvar_Get( "cl_addonGetTitle", "", CVAR_ROM );
	Cvar_Get( "cl_addonGetVersion", "", CVAR_ROM );
	Cvar_Get( "cl_addonGetAbout", "", CVAR_ROM );
	Cvar_Get( "cl_addonGetStatus", "", CVAR_ROM );
	Cvar_Get( "cl_addonGetState", "none", CVAR_ROM );
#ifdef _WIN32
	cl_addonList = Cvar_Get( "cl_addonList", BONSAI_ADDON_LIST, CVAR_INIT | CVAR_VM_NOWRITE );
#else
	cl_addonList = Cvar_Get( "cl_addonList", "", CVAR_ROM );		// add-ons are Windows programs
#endif
	cl_addonUpdateNotice = Cvar_Get( "cl_addonUpdateNotice", "", CVAR_ARCHIVE );
	Cmd_AddCommand( "bonsai_addonlist", CL_AddonList_f );
	Get_Show();
}

void CL_AddonGet_Shutdown( void ) {
	Cmd_RemoveCommand( "bonsai_addonlist" );
#ifdef _WIN32
	getCancel = true;
	if ( getThread.joinable() ) {
		getThread.join();
	}
	if ( listThread.joinable() ) {
		listThread.join();
	}
	getStep = STEP_IDLE;
	listStep = STEP_IDLE;
#endif
}
