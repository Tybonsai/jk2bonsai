// cl_addon.cpp -- add-ons: programs of their own that a player put beside the game
//
// An add-on is a folder in "addons" beside the program (fs_basepath) with a description in it:
//
//   addons/<folder>/addon.txt      title "..."      what the menus call it
//                                  program "x.exe"  the program, a file of this same folder
//                                  version "1.2"    the add-on's own version, shown only
//                                  about "..."      a sentence or two for the player
//                                  content 1        what the packages it makes are made for (below)
//   addons/<folder>/built.txt      written by the add-on when it put packages in base: content <n>, and
//                                  package "<file>.pk3" for each
//
// The main menu's ADD-ONS opens ui/jk2mv/model/addons_popup.txt: each one's title, what it does, whether
// what it built still fits this version, and a button that starts it. Get add-ons, beside it, fetches one
// from a list (cl_addon_get.cpp).
//
// A download unpacked one folder too deep is found as well: an add-on's zip holds "addons/<folder>", so
// unpacking it into addons itself gives addons/addons/<folder> (or addons/<the zip's name>/addons/<folder>).
//
// BONSAI_CONTENT is the number of what this engine expects of such packages. It goes up when packages
// made before stop working right with the engine, so that the game can say "build again" instead of
// showing something broken: once by itself on the main menu, and always in the pop-up.
//
// Starting a program is the player's alone. The game only ever starts the program an addon.txt names,
// from that add-on's own folder; it reads both from the disk, never through the file system that also
// holds packages, which servers can send; the folder cannot be a mod folder (FS_ReservedGameDir), so no
// mod's code can write there; and nothing is started while the game is connected to a server.

#include "client.h"

#ifdef _WIN32
#include <windows.h>
#endif

#define BONSAI_CONTENT		"1"		// what packages made by an add-on must be made for (cl_contentVersion)

#define ADDONS_MAX			8
#define ADDON_PACKAGES_MAX	32
#define ADDON_FILE_MAX		8192	// an addon.txt or built.txt larger than this is not one

typedef struct {
	char	folder[160];	// in addons (one unpacked too deep: with the folders between)
	char	title[48];
	char	program[MAX_QPATH];
	char	version[24];
	char	about[MAX_CVAR_VALUE_STRING];
	int		content;		// what it makes packages for
	int		built;			// what its packages in base were made for (0: none there)
} addon_t;

static addon_t	addons[ADDONS_MAX];
static int		addonCount;
static int		addonShown;			// the one the pop-up shows
static cvar_t	*cl_contentVersion;	// BONSAI_CONTENT; from the command line only, for tests
static cvar_t	*cl_addonNotice;	// the last notice given by itself: not given twice
static qboolean	addonNoticeChecked;	// once a run, on the main menu
static qboolean	addonNoticeShown;	// and it had something to say
#ifdef _WIN32
static HANDLE	addonProcess;		// the one started from here, while it runs
#endif

// text for a cvar and a menu: one line, nothing a script or a cvar string would trip over
void CL_Addon_Text( char *out, int outSize, const char *s ) {
	int n = 0;

	for ( ; *s && n < outSize - 1; s++ ) {
		if ( (unsigned char)*s >= ' ' && *s != '"' && *s != ';' && *s != '\\' ) {
			out[n++] = *s;
		}
	}
	out[n] = '\0';
}

// its own folder's name, without the folders it may be in by mistake
static const char *CL_Addon_Name( const addon_t *a ) {
	const char *slash = strrchr( a->folder, '\\' );

	return slash ? slash + 1 : a->folder;
}

#ifdef _WIN32
/*
==================
CL_Addon_ReadFile

A small text file from the disk (not through FS_*: see above), or qfalse.
==================
*/
static qboolean CL_Addon_ReadFile( const char *path, char *out, int outSize ) {
	FILE	*f = fopen( path, "rb" );
	size_t	len;

	if ( !f ) {
		return qfalse;
	}
	len = fread( out, 1, outSize, f );
	fclose( f );
	if ( len == 0 || len >= (size_t)outSize ) {
		return qfalse;
	}
	out[len] = '\0';
	return qtrue;
}

// a plain file name with this ending: no folder, no drive, no stream
static qboolean CL_Addon_IsFileName( const char *s, const char *ending ) {
	int len = (int)strlen( s ), end = (int)strlen( ending ), i;

	if ( len <= end || len >= MAX_QPATH || Q_stricmp( s + len - end, ending ) || s[0] == '.' ) {
		return qfalse;
	}
	for ( i = 0; i < len; i++ ) {
		if ( !isalnum( (unsigned char)s[i] ) && s[i] != '-' && s[i] != '_' && s[i] != '.' && s[i] != ' ' ) {
			return qfalse;
		}
	}
	return qtrue;
}

static qboolean CL_Addon_FileThere( const char *path ) {
	DWORD attributes = GetFileAttributesA( path );

	return (qboolean)( attributes != INVALID_FILE_ATTRIBUTES && !( attributes & FILE_ATTRIBUTE_DIRECTORY ) );
}

/*
==================
CL_Addon_ReadBuilt

What the packages an add-on put in base were made for: 0 when it built none, or one of them is gone.
==================
*/
static int CL_Addon_ReadBuilt( const char *folder ) {
	static char	text[ADDON_FILE_MAX];
	const char	*p = text, *token;
	int			content = 0, packages = 0;

	if ( !CL_Addon_ReadFile( va( "%s\\addons\\%s\\built.txt", Cvar_VariableString( "fs_basepath" ), folder ), text, sizeof( text ) ) ) {
		return 0;
	}
	while ( 1 ) {
		token = COM_ParseExt( &p, qtrue );
		if ( !token[0] ) {
			break;
		}
		if ( !Q_stricmp( token, "content" ) ) {
			content = atoi( COM_ParseExt( &p, qfalse ) );
		} else if ( !Q_stricmp( token, "package" ) ) {
			token = COM_ParseExt( &p, qfalse );
			if ( ++packages > ADDON_PACKAGES_MAX || !CL_Addon_IsFileName( token, ".pk3" )
				|| !CL_Addon_FileThere( va( "%s\\base\\%s", Cvar_VariableString( "fs_homepath" ), token ) ) ) {
				return 0;
			}
		}
	}
	return packages && content > 0 ? content : 0;
}

static qboolean CL_Addon_Read( const char *folder, addon_t *a ) {
	static char	text[ADDON_FILE_MAX];
	const char	*p = text;
	char		key[MAX_TOKEN_CHARS];

	memset( a, 0, sizeof( *a ) );
	if ( strlen( folder ) >= sizeof( a->folder )
		|| !CL_Addon_ReadFile( va( "%s\\addons\\%s\\addon.txt", Cvar_VariableString( "fs_basepath" ), folder ), text, sizeof( text ) ) ) {
		return qfalse;
	}
	Q_strncpyz( a->folder, folder, sizeof( a->folder ) );
	while ( 1 ) {
		Q_strncpyz( key, COM_ParseExt( &p, qtrue ), sizeof( key ) );
		if ( !key[0] ) {
			break;
		}
		if ( !Q_stricmp( key, "title" ) ) {
			CL_Addon_Text( a->title, sizeof( a->title ), COM_ParseExt( &p, qfalse ) );
		} else if ( !Q_stricmp( key, "program" ) ) {
			const char *program = COM_ParseExt( &p, qfalse );
			if ( CL_Addon_IsFileName( program, ".exe" ) ) {
				Q_strncpyz( a->program, program, sizeof( a->program ) );
			}
		} else if ( !Q_stricmp( key, "version" ) ) {
			CL_Addon_Text( a->version, sizeof( a->version ), COM_ParseExt( &p, qfalse ) );
		} else if ( !Q_stricmp( key, "about" ) ) {
			CL_Addon_Text( a->about, sizeof( a->about ), COM_ParseExt( &p, qfalse ) );
		} else if ( !Q_stricmp( key, "content" ) ) {
			a->content = atoi( COM_ParseExt( &p, qfalse ) );
		}
	}
	if ( !a->title[0] || !a->program[0]
		|| !CL_Addon_FileThere( va( "%s\\addons\\%s\\%s", Cvar_VariableString( "fs_basepath" ), folder, a->program ) ) ) {
		Com_Printf( S_COLOR_YELLOW "the add-on in addons\\%s is not complete: its addon.txt needs a title and a program that is there\n", folder );
		return qfalse;
	}
	a->built = CL_Addon_ReadBuilt( folder );
	return qtrue;
}
#endif

// whether its packages no longer fit this engine
static qboolean CL_Addon_Outdated( const addon_t *a ) {
	return (qboolean)( a->built > 0 && a->built < cl_contentVersion->integer );
}

static qboolean CL_Addon_Running( void ) {
#ifdef _WIN32
	if ( addonProcess ) {
		if ( WaitForSingleObject( addonProcess, 0 ) == WAIT_TIMEOUT ) {
			return qtrue;
		}
		CloseHandle( addonProcess );
		addonProcess = NULL;
	}
#endif
	return qfalse;
}

/*
==================
CL_Addon_Show

The add-on the pop-up shows, into its cvars.
==================
*/
static void CL_Addon_Show( void ) {
	const addon_t	*a;
	const char		*status, *newer;

	Cvar_Set( "cl_addons", va( "%i", addonCount ) );
	if ( !addonCount ) {
		Cvar_Set( "cl_addonTitle", "" );
		Cvar_Set( "cl_addonAbout", "" );
		Cvar_Set( "cl_addonVersion", "" );
		Cvar_Set( "cl_addonStatus", "You have no add-ons yet. An add-on is a program that makes things for jk2bonsai." );
		return;
	}
	addonShown %= addonCount;
	a = &addons[addonShown];
	if ( CL_Addon_Running() ) {
		status = "An add-on is open in a window of its own.";
	} else if ( ( newer = CL_AddonGet_Newer( CL_Addon_Name( a ), a->version ) ) != NULL ) {
		status = va( "Version %s is out: see GET ADD-ONS.%s", newer,
			CL_Addon_Outdated( a ) ? " Then open it and build again: what it built is for an older jk2bonsai." : "" );
	} else if ( !a->built ) {
		status = a->content ? "It has not put anything in your game yet." : "";
	} else if ( CL_Addon_Outdated( a ) ) {
		status = a->content < cl_contentVersion->integer
			? "What it built is for an older jk2bonsai. Get the add-on's newest version, then build again."
			: "What it built is for an older jk2bonsai: open it and build again.";
	} else if ( a->built > cl_contentVersion->integer ) {
		status = "What it built is for a newer jk2bonsai: update the game.";
	} else {
		status = "What it built fits this version of jk2bonsai.";
	}
	Cvar_Set( "cl_addonStatus", status );		// (first: it may be in va's buffer)
	Cvar_Set( "cl_addonTitle", a->title );
	Cvar_Set( "cl_addonAbout", a->about );
	Cvar_Set( "cl_addonVersion", a->version[0] ? va( "Version %s", a->version ) : "" );
}

#ifdef _WIN32
/*
==================
CL_Addon_ScanFolder

The add-ons in a folder of addons ("" is addons itself). One without an addon.txt may be a download
unpacked too deep: what is in it is looked at too (addons/addons/<folder>, addons/<any>/addons/<folder>).
==================
*/
static void CL_Addon_ScanFolder( const char *inside, int depth ) {
	WIN32_FIND_DATAA	found;
	char				folder[MAX_OSPATH], deeper[MAX_OSPATH];
	HANDLE				h;

	Com_sprintf( folder, sizeof( folder ), "%s\\addons\\%s*", Cvar_VariableString( "fs_basepath" ), inside );
	h = FindFirstFileA( folder, &found );
	if ( h == INVALID_HANDLE_VALUE ) {
		return;
	}
	do {
		if ( !( found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ) || found.cFileName[0] == '.' ) {
			continue;
		}
		Com_sprintf( folder, sizeof( folder ), "%s%s", inside, found.cFileName );
		if ( CL_Addon_Read( folder, &addons[addonCount] ) ) {
			addonCount++;
		} else if ( !Q_stricmp( found.cFileName, "addons" ) && depth < 2 ) {
			Com_sprintf( deeper, sizeof( deeper ), "%s\\", folder );
			CL_Addon_ScanFolder( deeper, depth + 1 );
		} else if ( !inside[0] ) {
			Com_sprintf( deeper, sizeof( deeper ), "%s\\addons\\", folder );
			CL_Addon_ScanFolder( deeper, depth + 1 );
		}
	} while ( addonCount < ADDONS_MAX && FindNextFileA( h, &found ) );
	FindClose( h );
}
#endif

/*
==================
CL_Addon_Scan

The add-ons beside the game, as they are now.
==================
*/
static void CL_Addon_Scan( void ) {
#ifdef _WIN32
	addonCount = 0;
	CL_Addon_ScanFolder( "", 0 );
#endif
	CL_Addon_Show();
}

void CL_Addon_Rescan( void ) {
	CL_Addon_Scan();
}

/*
==================
CL_Addon_Installed

Whether an add-on of this folder name is beside the game; its version, and where in addons it is.
==================
*/
qboolean CL_Addon_Installed( const char *id, char *version, int versionSize, char *folder, int folderSize ) {
	for ( int i = 0; i < addonCount; i++ ) {
		if ( !Q_stricmp( CL_Addon_Name( &addons[i] ), id ) ) {
			Q_strncpyz( version, addons[i].version, versionSize );
			if ( folder ) {
				Q_strncpyz( folder, addons[i].folder, folderSize );
			}
			return qtrue;
		}
	}
	return qfalse;
}

// whether this start already had its pop-up about add-ons
qboolean CL_Addon_NoticeShown( void ) {
	return addonNoticeShown;
}

/*
==================
CL_Addon_Open

Starts the add-on shown, in its own folder. It is told where this game keeps its packages.
==================
*/
static void CL_Addon_Open( void ) {
#ifdef _WIN32
	char				folder[MAX_OSPATH], path[MAX_OSPATH], command[MAX_OSPATH * 3];
	STARTUPINFOA		si;
	PROCESS_INFORMATION	pi;

	if ( cls.state != CA_DISCONNECTED ) {
		Com_Printf( "Add-ons are opened from the main menu.\n" );
		return;
	}
	CL_Addon_Scan();
	if ( !addonCount || CL_Addon_Running() ) {
		return;
	}
	Com_sprintf( folder, sizeof( folder ), "%s\\addons\\%s", Cvar_VariableString( "fs_basepath" ), addons[addonShown].folder );
	Com_sprintf( path, sizeof( path ), "%s\\%s", folder, addons[addonShown].program );
	Com_sprintf( command, sizeof( command ), "\"%s\" --base \"%s\\base\"", path, Cvar_VariableString( "fs_homepath" ) );
	memset( &si, 0, sizeof( si ) );
	si.cb = sizeof( si );
	memset( &pi, 0, sizeof( pi ) );
	// out of the game's job, if it has one: it goes on after the game is closed
	if ( !CreateProcessA( path, command, NULL, NULL, FALSE, CREATE_BREAKAWAY_FROM_JOB, NULL, folder, &si, &pi )
		&& !CreateProcessA( path, command, NULL, NULL, FALSE, 0, NULL, folder, &si, &pi ) ) {
		Com_Printf( S_COLOR_YELLOW "%s could not be started (%s)\n", addons[addonShown].title, path );
		Cvar_Set( "cl_addonStatus", "It could not be started." );
		return;
	}
	CloseHandle( pi.hThread );
	addonProcess = pi.hProcess;
	Com_Printf( "started %s\n", path );
	CL_Addon_Show();
#endif
}

/*
==================
CL_Addons_f

bonsai_addons: lists the add-ons. bonsai_addons refresh | next | open: the pop-up's.
==================
*/
static void CL_Addons_f( void ) {
	const char	*what = Cmd_Argv( 1 );
	int			i;

	if ( !Q_stricmp( what, "open" ) ) {
		CL_Addon_Open();
		return;
	}
	if ( !Q_stricmp( what, "next" ) ) {
		addonShown++;
	}
	CL_Addon_Scan();
	if ( what[0] ) {
		return;
	}
	Com_Printf( "%i add-on%s in %s\\addons\n", addonCount, addonCount == 1 ? "" : "s", Cvar_VariableString( "fs_basepath" ) );
	for ( i = 0; i < addonCount; i++ ) {
		Com_Printf( "  %s %s (%s\\%s): makes content %i, built %i, this game expects %i\n", addons[i].title, addons[i].version,
			addons[i].folder, addons[i].program, addons[i].content, addons[i].built, cl_contentVersion->integer );
	}
}

/*
==================
CL_Addon_Frame

Once a run, on the main menu: the pop-up by itself when what an add-on built is for an older engine,
and once only for each such change.
==================
*/
void CL_Addon_Frame( void ) {
	int i;

	if ( addonNoticeChecked || cls.state != CA_DISCONNECTED || !cls.uiStarted || !( cls.keyCatchers & KEYCATCH_UI )
		|| com_sv_running->integer || !CL_UpdateCheck_Quiet() ) {		// after the engine's own pop-ups
		return;
	}
	addonNoticeChecked = qtrue;
	for ( i = 0; i < addonCount; i++ ) {
		const char *notice = va( "%s %i %i", CL_Addon_Name( &addons[i] ), addons[i].built, cl_contentVersion->integer );

		if ( CL_Addon_Outdated( &addons[i] ) && Q_stricmp( cl_addonNotice->string, notice ) ) {
			Cvar_Set( "cl_addonNotice", notice );
			addonNoticeShown = qtrue;
			addonShown = i;
			CL_Addon_Show();
			Cbuf_ExecuteText( EXEC_NOW, "bonsaiAddonsPopup\n" );	// now: not behind commands already waiting
			return;
		}
	}
}

void CL_Addon_Init( void ) {
	Cvar_Get( "cl_addons", "0", CVAR_ROM );
#ifdef _WIN32
	Cvar_Get( "cl_addonsMenu", "1", CVAR_ROM );		// the home has ADD-ONS (they are Windows programs)
#else
	Cvar_Get( "cl_addonsMenu", "0", CVAR_ROM );
#endif
	Cvar_Get( "cl_addonTitle", "", CVAR_ROM );
	Cvar_Get( "cl_addonAbout", "", CVAR_ROM );
	Cvar_Get( "cl_addonVersion", "", CVAR_ROM );
	Cvar_Get( "cl_addonStatus", "", CVAR_ROM );
	cl_contentVersion = Cvar_Get( "cl_contentVersion", BONSAI_CONTENT, CVAR_INIT | CVAR_VM_NOWRITE );
	cl_addonNotice = Cvar_Get( "cl_addonNotice", "", CVAR_ARCHIVE );
	Cmd_AddCommand( "bonsai_addons", CL_Addons_f );
	CL_Addon_Scan();
	CL_AddonGet_Init();
}

void CL_Addon_Shutdown( void ) {
	CL_AddonGet_Shutdown();
	Cmd_RemoveCommand( "bonsai_addons" );
#ifdef _WIN32
	if ( addonProcess ) {
		CloseHandle( addonProcess );		// (it goes on by itself)
		addonProcess = NULL;
	}
#endif
}
