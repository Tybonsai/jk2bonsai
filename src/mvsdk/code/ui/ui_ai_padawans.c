/*
===========================================================================
The player's AI Padawans

Characters of the player's own that join a game as bots (the game code's side: g_ai_padawan.c). Up
to AI_PADAWAN_MAX of them are kept, in the settings ui_ai_padawan0 to ui_ai_padawan15, each a line
of keys and values: what a profile keeps (ui_profiles.c: n name, m model, c1 color1, c2 color2, ca
the custom character last applied), and

  s   skill, 1 to 5      id  what tells it from the others for good, whatever it is renamed to
  who the player it copies: "me", this computer's player (client/cl_ai_padawan_play.cpp keeps their play)
  net its own network (networks/pad_<id>_<date>_<time>, the engine's client/cl_ai_padawan_train.cpp):
      made when it is created (ai_padawan_own <id> new), trained and practised from then on; the
      engine sets it when a run made a new one, so a line written here keeps the one stored

ui_ai_padawan is the number of the one chosen; ui_ai_padawanSkill holds its skill while it is
shown. The skill is no longer chosen in the menus: with its own
network an AI Padawan's play is the network's (server/sv_ai_padawan.cpp), the skill only the bot
code's where the network is missing; a line keeps the one it has (a new one AI_PADAWAN_SKILL).

Customize AI Padawan (ui/jk2mv/model/ai_padawans.txt, screen ai_padawans) edits one with the controls a player's own looks are set with: the name editor, the lightsaber's colour,
the character grid and the custom character. Those all work on the player's settings, so while it
is open the settings are the chosen AI Padawan's: the profile in use keeps the player's own and
puts them back when it closes, and the engine sends the server nothing of it in between
(cl_holdUserinfo). ui_ai_padawanEdit says whose looks the settings hold (0 the player's, else the
AI Padawan's number plus one), on the disk too: a game that ended with it open gives the
player's own back at its next start. Create New AI Padawan (the same file, screen ai_padawan_create) is
the same with a new one that is not made yet: a draft, the settings its looks until CREATE makes it
or the screen closes without (nothing made, the player's own back).

  uiScript ai_padawan begin       Customize AI Padawan opened: the chosen AI Padawan's looks into the settings
  uiScript ai_padawan end         it closed: the player's own back
  uiScript ai_padawan overview    the Overview (ui/jk2mv/model/ai_padawan_tab.txt) opened: ui_ai_padawanCount, which
                                  says whether there is room for another (CREATE NEW AI PADAWAN, or that all are made)
  uiScript ai_padawan draft       CREATE NEW AI PADAWAN: Create New AI Padawan, where there is room
  uiScript ai_padawan draft begin it opened: a new one that copies the player ("me"),
                                  their looks to start from, the next "AI Padawan <n>" its name; end: it closed, and
                                  where CREATE did not make it nothing is (the player's own looks back)
  uiScript ai_padawan create      CREATE: the draft becomes an AI Padawan, its line and its own network (a copy of
                                  the base one: ai_padawan_own <id> new), and the screen closes
  uiScript ai_padawan page <n>    its page (ui/jk2mv/model/ai_padawan_page.txt): the engine fills it (ai_padawan_own <id> page,
                                  client/cl_ai_padawan_train.cpp) while ui_ai_padawanPageId names it; pageClosed: no more.
                                  Its title is ui_ai_padawanPageTitle, "<name> - AI Padawan"; Customize AI Padawan's
                                  ui_ai_padawanEditTitle, "Customize AI Padawan <name>" (both kept up to date here)
  uiScript ai_padawan options <train|practice|navigate>   the page's REFLECTION, COMBAT and NAVIGATION TRAINING: the run's
                                  options first (ui/jk2mv/model/ai_padawan_options.txt: rows of the engine's settings list, pages
                                  aitrain, aipractice, aimaps, aipracticemore and ainavigate, and aiteach: its teacher, whose list the engine fills, ai_padawan_own
                                  <id> teachers), START then runs it. For practice the free-for-all maps of the arenas' files
                                  go into ui_ai_padawanMap<n> (One Map's list; a map without bot routes says so), and while
                                  it shows ui_ai_padawanPracMaps says which maps it practises on
  uiScript ai_padawan forceRules  the practice options' SET: the Force Rules pop-up for Host Game's rules or for the
                                  practice's own (cl_ai_padawanPracticeForce; ui_forceRulesFor, ui_main.c)
  uiScript ai_padawan run <what>  the page's buttons, for the AI Padawan it shows: train, practice, stop, takeout, delete
                                  (it and its networks), use <row> (a network of its history back in use); cpu, cuda,
                                  cancel: the answer to the trainer's download question
  uiScript ai_padawan spawn <row> the spawn icon of a row of the Overview: asks the server of the game the player is
                                  in to let that padawan join (the engine lights the icon where it would: its server's
                                  g_ai_padawans, ui_ai_padawanRowSpawn<row>)
  uiScript ai_padawan remove <row> its remove icon: asks it to take it out again (lit while it is in)
  uiScript ai_padawan overviewClosed  the Overview closed (ui_ai_padawanOverview 0: the engine stops asking the
                                  registry each minute whether a public one duels now)
===========================================================================
*/
#include "ui_local.h"

#define AI_PADAWAN_MAX			16
#define AI_PADAWAN_SIZE		1024
#define AI_PADAWAN_ID			16
#define AI_PADAWAN_MENU		"ai_padawans"			// Customize AI Padawan
#define AI_PADAWAN_CREATE		"ai_padawan_create"		// Create New AI Padawan
#define AI_PADAWAN_SKILL		"4"
#define AI_PADAWAN_PROFILES		16			// (ui_profiles.c's PROFILE_MAX)
#define AI_PADAWAN_PUB_ROWS		8			// the rows of the Public part's list (the engine's REG_ROWS)
#define AI_PADAWAN_MAPS			64			// maps the practice options' One Map offers (ui_ai_padawanMap<n>)
#define AI_PADAWAN_OPTIONS		"ai_padawan_practice"
#define AI_PADAWAN_NAVIGATE		"ai_padawan_navigate"		// (NAVIGATION TRAINING's options: the same maps rows)

static qboolean		aiPadawanReady;
static void			AIPadawan_Get( int n, char *out, int size );
static qboolean		aiPadawanSession;				// this menu code put an AI Padawan's looks into the settings
static qboolean		aiPadawanDraft;					// ... a new one's, not made yet (Create New AI Padawan)
static int			aiPadawanCurrent = -1;
static char			aiPadawanMaps[AI_PADAWAN_MAPS][MAX_QPATH];		// One Map's list: the map of each row
static qboolean		aiPadawanMapRoutes[AI_PADAWAN_MAPS];			// it has bot routes
static int			aiPadawanMapCount;

static void AIPadawan_Register( void ) {
	int n;

	if ( aiPadawanReady ) {
		return;
	}
	aiPadawanReady = qtrue;
	trap_Cvar_Register( NULL, "ui_ai_padawan", "0", CVAR_ARCHIVE | CVAR_GLOBAL );
	trap_Cvar_Register( NULL, "ui_ai_padawanEdit", "0", CVAR_ARCHIVE | CVAR_GLOBAL );
	for ( n = 0; n < AI_PADAWAN_MAX; n++ ) {
		trap_Cvar_Register( NULL, va( "ui_ai_padawan%i", n ), "", CVAR_ARCHIVE | CVAR_GLOBAL );
	}
	trap_Cvar_Register( NULL, "ui_ai_padawanSkill", AI_PADAWAN_SKILL, 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanCount", "0", 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanStatus", "", 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanPageTitle", "AI Padawan", 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanEditTitle", "Customize AI Padawan", 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanPracMapPick", "-1", 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanPracMaps", "", 0 );
	for ( n = 0; n < AI_PADAWAN_MAPS; n++ ) {
		trap_Cvar_Register( NULL, va( "ui_ai_padawanMap%i", n ), "", 0 );
	}
}

/*
A row of the Overview, after its name (which: the row): a globe when the AI Padawan is public, a bonsai for its
Bonsai Grade (a stage a grade, green to gold), and its spawn and remove icons greyed where they would not work (the
lit ones are the row's buttons, over them). The engine sets what each row shows: ui_ai_padawanRowPublic<n>,
...RowBonsai<n> (1 to 5, 0 none), ...RowSpawn<n> and ...RowRemove<n> (1 lit, 0 greyed, "" no row;
client/cl_ai_padawan_train.cpp). The places in the item (76 by 16): the globe 0-12, the bonsai 15-30, spawn 38-54,
remove 58-74, as the item's height is 16. One item draws them all: the Overview's sixteen rows of separate items
filled the menus' memory (MAX_MENUITEMS, MEM_POOL_SIZE).
*/
void UI_AIPadawans_DrawBadges( int which, float x, float y, float w, float h ) {
	static const vec4_t	globe = { 0.55f, 0.85f, 1.0f, 1.0f }, grey = { 1.0f, 1.0f, 1.0f, 0.25f };
	static const vec4_t	tree[5] = { { 0.55f, 0.84f, 0.45f, 1.0f }, { 0.63f, 0.86f, 0.39f, 1.0f }, { 0.74f, 0.84f, 0.31f, 1.0f },
									{ 0.87f, 0.82f, 0.31f, 1.0f }, { 1.0f, 0.84f, 0.35f, 1.0f } };
	static qhandle_t	pics[8];
	float				u = h / 16.0f;			// (a unit of the item's own 76 by 16)
	int					bonsai, i;
	char				value[8];

	(void)w;
	if ( !pics[0] ) {
		static const char *names[8] = { "public", "bonsai1", "bonsai2", "bonsai3", "bonsai4", "bonsai5", "spawn", "remove" };

		for ( i = 0; i < 8; i++ ) {
			pics[i] = trap_R_RegisterShaderNoMip( va( "gfx/ai_padawan/%s", names[i] ) );
		}
	}
	if ( trap_Cvar_VariableValue( va( "ui_ai_padawanRowPublic%i", which ) ) ) {
		trap_R_SetColor( globe );
		UI_DrawHandlePic( x, y + 2 * u, 12 * u, 12 * u, pics[0] );
	}
	bonsai = (int)trap_Cvar_VariableValue( va( "ui_ai_padawanRowBonsai%i", which ) );
	if ( bonsai >= 1 && bonsai <= 5 ) {
		trap_R_SetColor( tree[bonsai - 1] );
		UI_DrawHandlePic( x + 15 * u, y, 15 * u, 15 * u, pics[bonsai] );
	}
	trap_R_SetColor( grey );
	trap_Cvar_VariableStringBuffer( va( "ui_ai_padawanRowSpawn%i", which ), value, sizeof( value ) );
	if ( !strcmp( value, "0" ) ) {
		UI_DrawHandlePic( x + 38 * u, y, 16 * u, 16 * u, pics[6] );
	}
	trap_Cvar_VariableStringBuffer( va( "ui_ai_padawanRowRemove%i", which ), value, sizeof( value ) );
	if ( !strcmp( value, "0" ) ) {
		UI_DrawHandlePic( x + 58 * u, y, 16 * u, 16 * u, pics[7] );
	}
	trap_R_SetColor( NULL );
}

/*
A picture of a character: its icon (models/players/<model>/icon_<skin>; for a created character the engine
answers with the portrait kept when it was made). which: 0-15 the AI Padawan n, 100-115 the saved character n,
200 the AI Padawan whose page shows, 300-307 the public AI Padawan in that row of the Public part's list: the
engine names its model in ui_ai_padawanPub<row>Model. A model this game does not have has no picture.
*/
void UI_AIPadawans_DrawPortrait( int which, float x, float y, float w, float h ) {
	static char			names[AI_PADAWAN_MAX + AI_PADAWAN_PROFILES + AI_PADAWAN_PUB_ROWS][MAX_QPATH * 2];
	static qhandle_t	icons[AI_PADAWAN_MAX + AI_PADAWAN_PROFILES + AI_PADAWAN_PUB_ROWS];
	char				line[AI_PADAWAN_SIZE], model[MAX_QPATH * 2], *slash;
	int					slot;

	if ( which == 200 ) {						// the AI Padawan whose page shows
		char	id[AI_PADAWAN_ID];
		int		n;

		trap_Cvar_VariableStringBuffer( "ui_ai_padawanPageId", id, sizeof( id ) );
		for ( n = 0; n < AI_PADAWAN_MAX; n++ ) {
			AIPadawan_Get( n, line, sizeof( line ) );
			if ( !line[0] ) {
				return;
			}
			if ( id[0] && !Q_stricmp( Info_ValueForKey( line, "id" ), id ) ) {
				break;
			}
		}
		if ( n == AI_PADAWAN_MAX ) {
			return;
		}
		slot = n;
	} else if ( which >= 0 && which < AI_PADAWAN_MAX ) {
		slot = which;
		AIPadawan_Get( which, line, sizeof( line ) );
	} else if ( which >= 100 && which < 100 + AI_PADAWAN_PROFILES ) {
		slot = AI_PADAWAN_MAX + which - 100;
		trap_Cvar_VariableStringBuffer( va( "ui_profile%i", which - 100 ), line, sizeof( line ) );
	} else if ( which >= 300 && which < 300 + AI_PADAWAN_PUB_ROWS ) {
		slot = AI_PADAWAN_MAX + AI_PADAWAN_PROFILES + which - 300;
		line[0] = 0;
	} else {
		return;
	}
	if ( which >= 300 ) {
		trap_Cvar_VariableStringBuffer( va( "ui_ai_padawanPub%iModel", which - 300 ), model, sizeof( model ) );
	} else {
		Q_strncpyz( model, Info_ValueForKey( line, "m" ), sizeof( model ) );
	}
	if ( !model[0] ) {
		return;
	}
	if ( strcmp( names[slot], model ) ) {
		char name[MAX_QPATH * 2];

		Q_strncpyz( names[slot], model, sizeof( names[slot] ) );
		Q_strncpyz( name, model, sizeof( name ) );
		slash = strchr( name, '/' );
		if ( slash ) {
			*slash = 0;
		}
		icons[slot] = trap_R_RegisterShaderNoMip( va( "models/players/%s/icon_%s", name, slash ? slash + 1 : "default" ) );
		if ( !icons[slot] && slash ) {
			icons[slot] = trap_R_RegisterShaderNoMip( va( "models/players/%s/icon_default", name ) );
		}
	}
	if ( icons[slot] ) {
		trap_R_SetColor( NULL );
		UI_DrawHandlePic( x, y, w, h, icons[slot] );
	}
}

static void AIPadawan_Get( int n, char *out, int size ) {
	trap_Cvar_VariableStringBuffer( va( "ui_ai_padawan%i", n ), out, size );
}

// how many there are; ui_ai_padawanCount says so to the list, which shows what there is to show
static int AIPadawan_Count( void ) {
	char	value[AI_PADAWAN_SIZE];
	int		n;

	for ( n = 0; n < AI_PADAWAN_MAX; n++ ) {
		AIPadawan_Get( n, value, sizeof( value ) );
		if ( !value[0] ) {
			break;
		}
	}
	if ( n != (int)trap_Cvar_VariableValue( "ui_ai_padawanCount" ) ) {
		trap_Cvar_Set( "ui_ai_padawanCount", va( "%i", n ) );
	}
	return n;
}

static void AIPadawan_Status( const char *text ) {
	trap_Cvar_Set( "ui_ai_padawanStatus", text );
}

// is that screen on show (under a pop-up of its own, too)?
static qboolean AIPadawan_Shown( const char *name ) {
	menuDef_t *menu = Menus_FindByName( name );

	return (qboolean)( menu && ( menu->window.flags & WINDOW_VISIBLE ) );
}

// the number of the AI Padawan of that id, or -1
static int AIPadawan_Find( const char *id ) {
	char	line[AI_PADAWAN_SIZE];
	int		n;

	for ( n = 0; id[0] && n < AI_PADAWAN_MAX; n++ ) {
		AIPadawan_Get( n, line, sizeof( line ) );
		if ( !line[0] ) {
			break;
		}
		if ( !Q_stricmp( Info_ValueForKey( line, "id" ), id ) ) {
			return n;
		}
	}
	return -1;
}

static void AIPadawan_SetIfOther( const char *cvar, const char *value ) {
	char now[256];

	trap_Cvar_VariableStringBuffer( cvar, now, sizeof( now ) );
	if ( strcmp( now, value ) ) {
		trap_Cvar_Set( cvar, value );
	}
}

// the titles with its name: its page's "<name> - AI Padawan", Customize AI Padawan's "Customize AI Padawan <name>"
// (the name as it is being edited)
static void AIPadawan_Titles( void ) {
	char	line[AI_PADAWAN_SIZE], id[AI_PADAWAN_ID], name[64];
	int		n;

	trap_Cvar_VariableStringBuffer( "ui_ai_padawanPageId", id, sizeof( id ) );
	n = AIPadawan_Find( id );
	if ( n >= 0 ) {
		AIPadawan_Get( n, line, sizeof( line ) );
		Q_strncpyz( name, Info_ValueForKey( line, "n" ), sizeof( name ) );
		AIPadawan_SetIfOther( "ui_ai_padawanPageTitle", va( "%s%s - AI Padawan", name, strchr( name, '^' ) ? S_COLOR_WHITE : "" ) );
	}
	if ( aiPadawanSession && !aiPadawanDraft ) {
		trap_Cvar_VariableStringBuffer( "ui_Name", name, sizeof( name ) );
		AIPadawan_SetIfOther( "ui_ai_padawanEditTitle", va( "Customize AI Padawan %s", name ) );
	}
}

// the settings as they are, as the line of the AI Padawan of that id (with what the settings do not hold,
// as its line keeps it: the player it copies, its network)
static void AIPadawan_Line( const char *id, char *out, int size ) {
	// (t: its teachers, the engine's Pad_Teachers; pub, pst: its id in the registry and r once retired there,
	// client/cl_ai_padawan_registry.cpp)
	static const char	*kept[] = { "who", "net", "t", "pub", "pst" };
	char	skill[16], line[AI_PADAWAN_SIZE];
	int		s, n, i;

	UI_Profiles_Line( out, size );
	trap_Cvar_VariableStringBuffer( "ui_ai_padawanSkill", skill, sizeof( skill ) );
	s = atoi( skill );
	Q_strcat( out, size, va( "\\s\\%i\\id\\%s", s >= 1 && s <= 5 ? s : atoi( AI_PADAWAN_SKILL ), id ) );
	for ( n = 0; n < AI_PADAWAN_MAX; n++ ) {
		AIPadawan_Get( n, line, sizeof( line ) );
		if ( !line[0] ) {
			break;
		}
		if ( !Q_stricmp( Info_ValueForKey( line, "id" ), id ) ) {
			for ( i = 0; i < (int)ARRAY_LEN( kept ); i++ ) {
				const char *value = Info_ValueForKey( line, kept[i] );

				if ( value[0] ) {
					Q_strcat( out, size, va( "\\%s\\%s", kept[i], value ) );
				}
			}
			break;
		}
	}
}

// what the settings hold now belongs to the AI Padawan they are of
static void AIPadawan_Save( void ) {
	char	line[AI_PADAWAN_SIZE], now[AI_PADAWAN_SIZE], id[AI_PADAWAN_ID];

	if ( !aiPadawanSession || aiPadawanCurrent < 0 || aiPadawanCurrent >= AIPadawan_Count() ) {
		return;
	}
	AIPadawan_Get( aiPadawanCurrent, line, sizeof( line ) );
	Q_strncpyz( id, Info_ValueForKey( line, "id" ), sizeof( id ) );
	AIPadawan_Line( id, now, sizeof( now ) );
	if ( strcmp( line, now ) ) {
		trap_Cvar_Set( va( "ui_ai_padawan%i", aiPadawanCurrent ), now );
	}
}

// an AI Padawan's looks into the settings: from here on they are its own
static void AIPadawan_Use( int n ) {
	char	line[AI_PADAWAN_SIZE];
	int		s;

	aiPadawanSession = qtrue;
	aiPadawanCurrent = n;
	trap_Cvar_Set( "cl_holdUserinfo", "1" );
	trap_Cvar_Set( "ui_ai_padawanEdit", va( "%i", n + 1 ) );
	trap_Cvar_Set( "ui_ai_padawan", va( "%i", n ) );
	AIPadawan_Get( n, line, sizeof( line ) );
	UI_Profiles_ApplyLine( line );
	s = atoi( Info_ValueForKey( line, "s" ) );
	trap_Cvar_Set( "ui_ai_padawanSkill", s >= 1 && s <= 5 ? va( "%i", s ) : AI_PADAWAN_SKILL );
}

// the player's own looks back into the settings
static void AIPadawan_End( qboolean save ) {
	if ( save ) {
		AIPadawan_Save();
	}
	if ( trap_Cvar_VariableValue( "ui_ai_padawanEdit" ) ) {
		UI_Profiles_Restore();
	}
	trap_Cvar_Set( "ui_ai_padawanEdit", "0" );
	trap_Cvar_Set( "cl_holdUserinfo", "0" );
	aiPadawanSession = qfalse;
	aiPadawanDraft = qfalse;
	aiPadawanCurrent = -1;
}

// an id no AI Padawan of the list has: the time it was made at, in letters and digits
static void AIPadawan_NewId( char *id, int size ) {
	static const char	digits[] = "0123456789abcdefghijklmnopqrstuvwxyz";
	char		line[AI_PADAWAN_SIZE];
	qtime_t		t;
	unsigned	stamp;
	int			i, n, tries;

	trap_RealTime( &t );
	stamp = (unsigned)( ( ( ( t.tm_year % 100 ) * 372 + t.tm_mon * 31 + t.tm_mday ) * 86400 )
		+ t.tm_hour * 3600 + t.tm_min * 60 + t.tm_sec );
	for ( tries = 0; tries < AI_PADAWAN_MAX * 2; tries++, stamp++ ) {
		unsigned v = stamp;

		for ( i = 0; i < 7 && i < size - 1; i++ ) {
			id[i] = digits[v % 36];
			v /= 36;
		}
		id[i] = 0;
		for ( n = 0; n < AI_PADAWAN_MAX; n++ ) {
			AIPadawan_Get( n, line, sizeof( line ) );
			if ( line[0] && !Q_stricmp( Info_ValueForKey( line, "id" ), id ) ) {
				break;
			}
		}
		if ( n == AI_PADAWAN_MAX ) {
			return;
		}
	}
}

// a name no AI Padawan of the list has
static void AIPadawan_NewName( char *name, int size ) {
	char	line[AI_PADAWAN_SIZE];
	int		k, n;

	for ( k = 1; k <= AI_PADAWAN_MAX + 1; k++ ) {
		Com_sprintf( name, size, "AI Padawan %i", k );
		for ( n = 0; n < AI_PADAWAN_MAX; n++ ) {
			AIPadawan_Get( n, line, sizeof( line ) );
			if ( line[0] && !Q_stricmp( Info_ValueForKey( line, "n" ), name ) ) {
				break;
			}
		}
		if ( n == AI_PADAWAN_MAX ) {
			return;
		}
	}
}

// ---------------------------------------------------------------------------------------------
// The practice options (ui/jk2mv/model/ai_padawan_options.txt, menu ai_padawan_practice): where it practises. The
// engine passes the choice to the trainer (client/cl_ai_padawan_train.cpp, Pad_PracticeArgs), which finds the maps
// itself (trainer/practice.py); here they are only shown, a map without bot routes marked: the stock bots stand
// still on it.

static qboolean AIPadawan_FileThere( const char *path ) {
	fileHandle_t	f;
	int				len = trap_FS_FOpenFile( path, &f, FS_READ );

	if ( f ) {
		trap_FS_FCloseFile( f );
	}
	return (qboolean)( len > 0 );
}

static qboolean AIPadawan_HasRoutes( const char *map ) {
	return AIPadawan_FileThere( va( "botroutes/%s.wnt", map ) );
}

// One Map's list: the free-for-all maps of the arenas' files (uiInfo.mapList), and the one chosen if it is another
static void AIPadawan_PracticeMaps( void ) {
	char	chosen[MAX_QPATH];
	int		i, pick = -1;

	trap_Cvar_VariableStringBuffer( "cl_ai_padawanPracticeMap", chosen, sizeof( chosen ) );
	aiPadawanMapCount = 0;
	for ( i = 0; i <= uiInfo.mapCount && aiPadawanMapCount < AI_PADAWAN_MAPS; i++ ) {
		const char *map = i < uiInfo.mapCount ? uiInfo.mapList[i].mapLoadName : chosen;

		if ( !map || !map[0] || strchr( map, '\\' ) || strchr( map, ';' ) || strchr( map, '"' )
			|| ( i < uiInfo.mapCount && !( uiInfo.mapList[i].typeBits & ( 1 << GT_FFA ) ) ) || ( i == uiInfo.mapCount && pick >= 0 ) ) {
			continue;
		}
		if ( !Q_stricmp( map, chosen ) ) {
			pick = aiPadawanMapCount;
		}
		Q_strncpyz( aiPadawanMaps[aiPadawanMapCount], map, sizeof( aiPadawanMaps[0] ) );
		aiPadawanMapRoutes[aiPadawanMapCount] = AIPadawan_HasRoutes( map );
		trap_Cvar_Set( va( "ui_ai_padawanMap%i", aiPadawanMapCount ),
			va( "\\n\\%s%s", map, aiPadawanMapRoutes[aiPadawanMapCount] ? "" : " (no bot routes)" ) );
		aiPadawanMapCount++;
	}
	for ( i = aiPadawanMapCount; i < AI_PADAWAN_MAPS; i++ ) {
		trap_Cvar_Set( va( "ui_ai_padawanMap%i", i ), "" );
	}
	if ( pick < 0 && aiPadawanMapCount ) {
		pick = 0;
		for ( i = 0; i < aiPadawanMapCount; i++ ) {
			if ( !Q_stricmp( aiPadawanMaps[i], "ffa_bespin" ) ) {
				pick = i;
			}
		}
		trap_Cvar_Set( "cl_ai_padawanPracticeMap", aiPadawanMaps[pick] );
	}
	trap_Cvar_Set( "ui_ai_padawanPracMapPick", va( "%i", pick ) );
}

// while the practice or navigation options show: One Map's pick into the setting, and the line saying where it trains
static void AIPadawan_PracticeFrame( void ) {
	menuDef_t	*menu = Menus_FindByName( AI_PADAWAN_OPTIONS ), *other = Menus_FindByName( AI_PADAWAN_NAVIGATE );
	char		mode[16], map[MAX_QPATH], list[512], shown[1024], none[512], gone[512];
	int			pick, i, count = 0, without = 0;

	if ( !( menu && ( menu->window.flags & WINDOW_VISIBLE ) ) && !( other && ( other->window.flags & WINDOW_VISIBLE ) ) ) {
		return;
	}
	pick = (int)trap_Cvar_VariableValue( "ui_ai_padawanPracMapPick" );
	trap_Cvar_VariableStringBuffer( "cl_ai_padawanPracticeMap", map, sizeof( map ) );
	if ( pick >= 0 && pick < aiPadawanMapCount && Q_stricmp( aiPadawanMaps[pick], map ) ) {
		trap_Cvar_Set( "cl_ai_padawanPracticeMap", aiPadawanMaps[pick] );
		Q_strncpyz( map, aiPadawanMaps[pick], sizeof( map ) );
	}
	trap_Cvar_VariableStringBuffer( "cl_ai_padawanPracticeMaps", mode, sizeof( mode ) );
	none[0] = gone[0] = 0;
	if ( !Q_stricmp( mode, "one" ) ) {
		Com_sprintf( shown, sizeof( shown ), !map[0] ? "Choose the map." : AIPadawan_HasRoutes( map ) ? "It trains on %s."
			: "%s has no bot routes: the stock bots stand still there.", map );
	} else if ( !Q_stricmp( mode, "ffa" ) ) {
		for ( i = 0; i < aiPadawanMapCount; i++ ) {
			if ( aiPadawanMapRoutes[i] ) {
				count++;
			} else if ( without++ < 6 ) {
				Q_strcat( none, sizeof( none ), va( "%s%s", none[0] ? ", " : "", aiPadawanMaps[i] ) );
			}
		}
		Com_sprintf( shown, sizeof( shown ), "%i free-for-all maps with bot routes.%s%s%s", count,
			without ? " Left out, no bot routes: " : "", none, without > 6 ? va( " and %i more", without - 6 ) : "" );
	} else if ( !Q_stricmp( mode, "list" ) ) {
		char *at, *next;

		trap_Cvar_VariableStringBuffer( "cl_ai_padawanPracticeMapList", list, sizeof( list ) );
		for ( at = list; at && *at; at = next ) {
			next = strchr( at, ',' );
			if ( next ) {
				*next++ = 0;
			}
			while ( *at == ' ' ) {
				at++;
			}
			for ( i = (int)strlen( at ); i > 0 && at[i - 1] == ' '; i-- ) {
				at[i - 1] = 0;
			}
			if ( !at[0] ) {
				continue;
			}
			if ( !AIPadawan_FileThere( va( "maps/%s.bsp", at ) ) ) {
				Q_strcat( gone, sizeof( gone ), va( "%s%s", gone[0] ? ", " : "", at ) );
				continue;
			}
			count++;
			if ( !AIPadawan_HasRoutes( at ) ) {
				Q_strcat( none, sizeof( none ), va( "%s%s", none[0] ? ", " : "", at ) );
			}
		}
		Com_sprintf( shown, sizeof( shown ), !count && !gone[0] ? "Write the maps' file names, with commas between them (ffa_bespin, ffa_deathstar)."
			: "%i map%s%s%s%s%s.", count, count == 1 ? "" : "s", none[0] ? "; no bot routes (the stock bots stand still there): " : "", none,
			gone[0] ? "; not found, left out: " : "", gone );
	} else {
		Q_strncpyz( shown, "The maps its person played on, in what is recorded of them (without bot routes: left out).", sizeof( shown ) );
	}
	trap_Cvar_VariableStringBuffer( "ui_ai_padawanPracMaps", list, sizeof( list ) );
	if ( strcmp( list, shown ) ) {
		trap_Cvar_Set( "ui_ai_padawanPracMaps", shown );
	}
}

qboolean UI_AIPadawans_Editing( void ) {
	return (qboolean)( trap_Cvar_VariableValue( "ui_ai_padawanEdit" ) != 0 );
}

/*
Called while a menu shows, a few times a second (UI_Profiles_Frame). Returns qtrue while the
settings are an AI Padawan's: another was chosen, or the settings changed and the one shown
takes them; or a new one's, not made yet. Where they are an AI Padawan's and its screen is not there
(the game ended with it open), the player's own come back; a new one's screen gone, nothing is made.
*/
qboolean UI_AIPadawans_Frame( void ) {
	int		n, count;

	AIPadawan_Register();
	AIPadawan_PracticeFrame();
	AIPadawan_Titles();
	if ( !UI_AIPadawans_Editing() ) {
		return qfalse;
	}
	if ( aiPadawanDraft ) {
		if ( !AIPadawan_Shown( AI_PADAWAN_CREATE ) ) {
			AIPadawan_End( qfalse );
			return qfalse;
		}
		return qtrue;
	}
	count = AIPadawan_Count();
	if ( !aiPadawanSession || !count || !AIPadawan_Shown( AI_PADAWAN_MENU ) ) {
		AIPadawan_End( (qboolean)( aiPadawanSession && count ) );
		return qfalse;
	}
	n = (int)trap_Cvar_VariableValue( "ui_ai_padawan" );
	if ( n < 0 || n >= count ) {
		n = aiPadawanCurrent >= 0 && aiPadawanCurrent < count ? aiPadawanCurrent : 0;
	}
	if ( n != aiPadawanCurrent ) {				// another was chosen: the one before keeps what the settings hold
		AIPadawan_Save();
		AIPadawan_Use( n );
		AIPadawan_Status( "" );
		return qtrue;
	}
	AIPadawan_Save();
	return qtrue;
}

// AI Padawan n's line as the server takes it, and its name
static qboolean AIPadawan_ForServer( int n, char *out, int size, char *name, int nameSize, char *id, int idSize ) {
	static const char	*keys[] = { "n", "m", "c1", "c2", "s", "id", "b", "net" };
	char	line[AI_PADAWAN_SIZE];
	int		i;

	if ( n < 0 || n >= AIPadawan_Count() ) {
		return qfalse;
	}
	if ( aiPadawanSession && !aiPadawanDraft && aiPadawanCurrent == n ) {
		AIPadawan_Save();				// (what the settings hold is its own)
	}
	AIPadawan_Get( n, line, sizeof( line ) );
	out[0] = 0;
	for ( i = 0; i < (int)ARRAY_LEN( keys ); i++ ) {
		const char *value = Info_ValueForKey( line, keys[i] );

		if ( value[0] ) {
			Q_strcat( out, size, va( "\\%s\\%s", keys[i], value ) );
		}
	}
	Q_strncpyz( name, Info_ValueForKey( line, "n" ), nameSize );
	Q_strncpyz( id, Info_ValueForKey( line, "id" ), idSize );
	return (qboolean)( id[0] != 0 );
}

static qboolean AIPadawan_InGame( void ) {
	uiClientState_t	state;

	trap_GetClientState( &state );
	if ( state.connState == CA_ACTIVE ) {
		return qtrue;
	}
	AIPadawan_Status( "Start or join a game first, then SPAWN it from its page." );
	return qfalse;
}

void UI_AIPadawans_Script( const char **args ) {
	const char	*what = "";
	char		line[AI_PADAWAN_SIZE], name[64], id[AI_PADAWAN_ID];
	int			n, count;

	if ( !String_Parse( args, &what ) ) {
		return;
	}
	AIPadawan_Register();
	count = AIPadawan_Count();
	if ( !Q_stricmp( what, "begin" ) ) {
		AIPadawan_Status( "" );
		if ( !count ) {
			trap_Cvar_Set( "ui_cc_custom", "0" );	// (the list's Customize button is the chosen AI Padawan's)
			return;
		}
		if ( !UI_AIPadawans_Editing() ) {
			UI_Profiles_Sync();				// the player's own looks are with their profile from here on
		}
		n = (int)trap_Cvar_VariableValue( "ui_ai_padawan" );
		AIPadawan_Use( n >= 0 && n < count ? n : 0 );
		AIPadawan_Titles();
	} else if ( !Q_stricmp( what, "end" ) ) {
		if ( !aiPadawanDraft ) {
			AIPadawan_End( qtrue );
		}
	} else if ( !Q_stricmp( what, "overview" ) ) {
		AIPadawan_Count();						// (room for another, or all are made)
		trap_Cvar_Set( "ui_ai_padawanOverview", "1" );		// (the engine asks the registry about the public ones: their grades)
	} else if ( !Q_stricmp( what, "overviewClosed" ) ) {
		trap_Cvar_Set( "ui_ai_padawanOverview", "0" );
	} else if ( !Q_stricmp( what, "draft" ) ) {
		const char *step = "";

		String_Parse( args, &step );
		if ( !Q_stricmp( step, "begin" ) ) {
			if ( aiPadawanDraft ) {
				return;							// (back from the name editor, the lightsaber's colours or the creator)
			}
			if ( UI_AIPadawans_Editing() ) {
				AIPadawan_End( qtrue );
			}
			UI_Profiles_Sync();					// the player's own looks are with their profile from here on
			// a new one that copies the player: their looks to start from, a name of its own
			aiPadawanSession = qtrue;
			aiPadawanDraft = qtrue;
			aiPadawanCurrent = -1;
			trap_Cvar_Set( "cl_holdUserinfo", "1" );
			trap_Cvar_Set( "ui_ai_padawanEdit", va( "%i", count + 1 ) );
			AIPadawan_NewName( name, sizeof( name ) );
			trap_Cvar_Set( "name", name );
			trap_Cvar_Set( "ui_Name", name );
			trap_Cvar_Set( "ui_ai_padawanSkill", AI_PADAWAN_SKILL );
			AIPadawan_Status( "" );
		} else if ( !Q_stricmp( step, "end" ) ) {
			if ( aiPadawanDraft ) {
				AIPadawan_End( qfalse );			// not made: nothing is, the player's own looks back
			}
		} else if ( count < AI_PADAWAN_MAX ) {
			Menus_ActivateByName( AI_PADAWAN_CREATE );
		}
	} else if ( !Q_stricmp( what, "create" ) ) {
		if ( !aiPadawanDraft ) {
			return;
		}
		if ( count >= AI_PADAWAN_MAX ) {
			AIPadawan_Status( va( "There is room for %i AI Padawans.", AI_PADAWAN_MAX ) );
			return;
		}
		// its line: what the settings hold, the player it copies; then the player's own looks back
		AIPadawan_NewId( id, sizeof( id ) );
		AIPadawan_Line( id, line, sizeof( line ) );
		Q_strcat( line, sizeof( line ), "\\who\\me" );
		trap_Cvar_Set( va( "ui_ai_padawan%i", count ), line );
		trap_Cvar_Set( "ui_ai_padawan", va( "%i", count ) );
		AIPadawan_End( qfalse );
		AIPadawan_Count();
		trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan_own %s new\n", id ) );	// its own network: the base one's copy
		Menus_CloseByName( AI_PADAWAN_CREATE );
	} else if ( !Q_stricmp( what, "page" ) ) {
		const char *row = "";

		if ( !String_Parse( args, &row ) || atoi( row ) < 0 || atoi( row ) >= count ) {
			return;
		}
		n = atoi( row );
		AIPadawan_Get( n, line, sizeof( line ) );
		trap_Cvar_Set( "ui_ai_padawan", va( "%i", n ) );
		trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan_own %s page\n", Info_ValueForKey( line, "id" ) ) );
		AIPadawan_Titles();
		AIPadawan_Status( "" );
		Menus_ActivateByName( "ai_padawan_page" );
	} else if ( !Q_stricmp( what, "options" ) ) {
		const char	*kind = "";
		char		pid[AI_PADAWAN_ID];

		// its teacher's rows (the settings list's page aiteach): the engine knows who can teach it
		trap_Cvar_VariableStringBuffer( "ui_ai_padawanPageId", pid, sizeof( pid ) );
		if ( pid[0] && !strchr( pid, ';' ) && !strchr( pid, '"' ) ) {
			trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan_own %s teachers\n", pid ) );
		}
		if ( String_Parse( args, &kind ) && ( !Q_stricmp( kind, "practice" ) || !Q_stricmp( kind, "navigate" ) ) ) {
			AIPadawan_PracticeMaps();
			trap_Cvar_Set( "ui_ai_padawanPracMaps", "" );
			if ( !Q_stricmp( kind, "navigate" ) ) {
				Menus_ActivateByName( AI_PADAWAN_NAVIGATE );
			} else {
				Menus_ActivateByName( AI_PADAWAN_OPTIONS );
			}
			AIPadawan_PracticeFrame();
		} else if ( !Q_stricmp( kind, "train" ) ) {
			Menus_ActivateByName( "ai_padawan_trainopts" );
		}
	} else if ( !Q_stricmp( what, "forceRules" ) ) {
		trap_Cvar_Set( "ui_forceRulesFor", trap_Cvar_VariableValue( "cl_ai_padawanPracticeForce" ) ? "practice" : "" );
		Menus_ActivateByName( "forcerules" );
	} else if ( !Q_stricmp( what, "pageClosed" ) ) {
		trap_Cvar_Set( "ui_ai_padawanPageId", "" );
	} else if ( !Q_stricmp( what, "run" ) ) {
		const char	*act = "", *row = "";
		char		pid[AI_PADAWAN_ID];

		trap_Cvar_VariableStringBuffer( "ui_ai_padawanPageId", pid, sizeof( pid ) );
		if ( !String_Parse( args, &act ) || !pid[0] || strchr( pid, ';' ) || strchr( pid, '"' ) ) {
			return;
		}
		if ( !Q_stricmp( act, "cpu" ) || !Q_stricmp( act, "cuda" ) || !Q_stricmp( act, "cancel" ) ) {
			trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan_train %s\n", act ) );		// (the download question's answer)
		} else if ( !Q_stricmp( act, "train" ) || !Q_stricmp( act, "practice" ) || !Q_stricmp( act, "navigate" ) ) {
			trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan_own %s teach\n", pid ) );	// (the teacher its options chose)
			trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan_train padawan %s %s\n", pid, act ) );
		} else if ( !Q_stricmp( act, "stop" ) || !Q_stricmp( act, "takeout" ) ) {
			trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan_train %s %s\n", act, pid ) );
		} else if ( !Q_stricmp( act, "usepick" ) ) {		// (the page's network list: the one chosen)
			trap_Cmd_ExecuteText( EXEC_NOW, "ai_padawan_own page usepick\n" );
		} else if ( !Q_stricmp( act, "use" ) && String_Parse( args, &row ) ) {
			trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan_own page use %i\n", atoi( row ) ) );
		} else if ( !Q_stricmp( act, "delete" ) ) {
			if ( UI_AIPadawans_Editing() ) {
				AIPadawan_End( qtrue );				// (the list's looks are the player's own again first)
			}
			trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan_own %s delete\n", pid ) );
			Menus_CloseByName( "ai_padawan_pagedelete" );
			Menus_CloseByName( "ai_padawan_page" );
			AIPadawan_Count();
		}
		if ( Q_stricmp( act, "delete" ) ) {
			trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan_own %s page\n", pid ) );	// (the page at once)
		}
	} else if ( !Q_stricmp( what, "spawn" ) || !Q_stricmp( what, "remove" ) ) {
		const char	*row = "";

		// the padawan of that row of the Overview
		if ( !String_Parse( args, &row ) || atoi( row ) < 0 || atoi( row ) >= count ) {
			return;
		}
		if ( !AIPadawan_ForServer( atoi( row ), line, sizeof( line ), name, sizeof( name ), id, sizeof( id ) )
			|| strchr( id, ';' ) || strchr( id, '"' ) || !AIPadawan_InGame() ) {
			return;
		}
		if ( !Q_stricmp( what, "spawn" ) ) {
			char info[MAX_INFO_STRING];

			trap_GetConfigString( CS_SERVERINFO, info, sizeof( info ) );
			if ( atoi( Info_ValueForKey( info, "g_ai_padawans" ) ) == 3 ) {
				// (the project's free-for-all server: only the player's own public ones, by a pass the engine asks the
				// registry for: cl_ai_padawan_registry.cpp)
				trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan_registry spawnown \"%s\"\n", line ) );
			} else {
				trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan spawn \"%s\"\n", line ) );
			}
			// its card says Spawning... in this frame (the engine keeps it so until it joins or is refused)
			trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan_own %s spawning\n", id ) );
			AIPadawan_Status( va( "%s" S_COLOR_WHITE " is spawning: it joins in a few seconds.", name ) );
		} else {
			trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan remove %s\n", id ) );
			AIPadawan_Status( va( "%s" S_COLOR_WHITE " was asked to leave.", name ) );
		}
	}
}

/*
===========================================================================
The AI Padawans Overview's cards (ownerdraw UI_AIP_CARDS): a card a padawan, sized by how many there are so they
all show with no scrolling (1-2 side by side, then 2 by 2, 3 by 2, 3 by 3, 4 by 3 and 4 by 4 at sixteen). Each card:
its picture, its name, its badges (a globe when it is public, a bonsai for its Bonsai Grade), its spawn and remove
icons (lit where they would work), and three lines the engine sets (client/cl_ai_padawan_train.cpp, Pad_ShowStates):

  Training   ui_ai_padawanRowTrain<n>    whether it is being trained now, waiting, or idle
  League     ui_ai_padawanRowLeague<n>   whether it duels on the AI Padawan duel server (public), and its standing
  Spawned    ui_ai_padawanRowSpawned<n>  whether it is in the player's game: Spawning... from the click until it joins

The mouse is read as the cards are drawn (as the kill tracker's table): a card under it lights up; a click on a lit
icon spawns or removes it, a click on the rest of the card opens its page. A line cut short shows whole in a box by
the mouse. The item's forecolor is the text's, its outlinecolor the colour of what is under the mouse. The grid as it
is drawn is in ui_ai_padawanCards ("<columns> <rows> <x> <y> <card width> <card height> <gap>", the menus' 640 by
480), for the tests to find a card.
===========================================================================
*/
#define CARD_GAP		6.0f
#define CARD_FONT		2

static qhandle_t	cardPics[8];			// the badges' and icons' pictures
static char			cardGrid[96];

static void Cards_Pics( void ) {
	static const char *names[8] = { "public", "bonsai1", "bonsai2", "bonsai3", "bonsai4", "bonsai5", "spawn", "remove" };
	int i;

	if ( cardPics[0] ) {
		return;
	}
	for ( i = 0; i < 8; i++ ) {
		cardPics[i] = trap_R_RegisterShaderNoMip( va( "gfx/ai_padawan/%s", names[i] ) );
	}
}

static qboolean Cards_In( float x, float y, float w, float h ) {
	float cx = uiInfo.uiDC.cursorx, cy = uiInfo.uiDC.cursory;

	return (qboolean)( cx >= x && cx < x + w && cy >= y && cy < y + h );
}

static void Cards_Colour( vec4_t out, float r, float g, float b, float a ) {
	out[0] = r;
	out[1] = g;
	out[2] = b;
	out[3] = a;
}

// a frame of one unit round a rectangle
static void Cards_Frame( float x, float y, float w, float h, const vec4_t colour ) {
	uiInfo.uiDC.fillRect( x, y, w, 1, colour );
	uiInfo.uiDC.fillRect( x, y + h - 1, w, 1, colour );
	uiInfo.uiDC.fillRect( x, y + 1, 1, h - 2, colour );
	uiInfo.uiDC.fillRect( x + w - 1, y + 1, 1, h - 2, colour );
}

// the columns and rows for this many cards
static void Cards_Grid( int count, int *cols, int *rows ) {
	*cols = count <= 4 ? 2 : count <= 9 ? 3 : 4;
	*rows = count <= 2 ? 1 : count <= 4 ? 2 : count <= 6 ? 2 : count <= 9 ? 3 : count <= 12 ? 3 : 4;
}

// a line's value colour, by what it says
static void Cards_LineColour( int line, int n, const char *text, vec4_t out ) {
	if ( line == 0 ) {
		int busy = (int)trap_Cvar_VariableValue( va( "ui_ai_padawanRowBusy%i", n ) );

		if ( busy == 1 ) {
			Cards_Colour( out, 1, 0.85f, 0.45f, 1 );
		} else if ( busy == 2 ) {
			Cards_Colour( out, 1, 0.45f, 0.4f, 1 );
		} else {
			Cards_Colour( out, 0.55f, 0.85f, 1, 1 );
		}
	} else if ( line == 1 ) {
		if ( !Q_stricmpn( text, "Duelling", 8 ) ) {
			Cards_Colour( out, 0.5f, 1, 0.5f, 1 );
		} else if ( !Q_stricmpn( text, "Private", 7 ) || !Q_stricmpn( text, "Retired", 7 ) ) {
			Cards_Colour( out, 1, 1, 1, 0.6f );
		} else {
			Cards_Colour( out, 0.55f, 0.85f, 1, 1 );
		}
	} else if ( !Q_stricmpn( text, "In your game", 12 ) ) {
		Cards_Colour( out, 0.5f, 1, 0.5f, 1 );
	} else if ( !Q_stricmpn( text, "Spawning", 8 ) ) {
		// (it breathes while it waits: the click was taken)
		Cards_Colour( out, 1, 0.85f, 0.45f, 0.65f + 0.35f * (float)sin( uiInfo.uiDC.realTime / 180.0 ) );
	} else if ( !Q_stricmpn( text, "Can't", 5 ) || !Q_stricmpn( text, "Didn't", 6 ) ) {
		Cards_Colour( out, 1, 0.45f, 0.4f, 1 );
	} else {
		Cards_Colour( out, 1, 1, 1, 0.6f );
	}
}

void UI_AIPadawans_DrawCards( float x, float y, float w, float h ) {
	static const char	*labels[3] = { "Training", "League", "Spawned" };
	static const char	*cvars[3] = { "ui_ai_padawanRowTrain%i", "ui_ai_padawanRowLeague%i", "ui_ai_padawanRowSpawned%i" };
	static const vec4_t	globe = { 0.55f, 0.85f, 1.0f, 1.0f };
	static const vec4_t	tree[5] = { { 0.55f, 0.84f, 0.45f, 1.0f }, { 0.63f, 0.86f, 0.39f, 1.0f }, { 0.74f, 0.84f, 0.31f, 1.0f },
									{ 0.87f, 0.82f, 0.31f, 1.0f }, { 1.0f, 0.84f, 0.35f, 1.0f } };
	vec4_t		accent, text, dim, colour;
	itemDef_t	*item = UI_List_Item( UI_AIP_CARDS, accent );
	qboolean	active = UI_List_Active(), pressed = UI_List_Pressed( NULL );
	int			count = AIPadawan_Count(), cols, rows, n, i, hoverCard = -1;
	char		tip[3][160];
	int			tips = 0;
	float		cw, ch, s, pad, nameS, lineS, lineH, iconS;
	char		grid[96], buf[160], fit[160];

	if ( item ) {
		x = item->window.rect.x;
		y = item->window.rect.y;
		w = item->window.rect.w;
		h = item->window.rect.h;
		Vector4Copy( item->window.foreColor, text );
	} else {
		Cards_Colour( text, 1, 1, 1, 1 );
	}
	if ( count <= 0 ) {
		return;
	}
	// (a press while the cards were not shown the frame before is the one that opened them: AI PADAWANS on the game's
	// menu, over where a card comes; it opens nothing here)
	{
		static int drawn;

		if ( uiInfo.uiDC.realTime - drawn > 150 ) {
			pressed = qfalse;
		}
		drawn = uiInfo.uiDC.realTime;
	}
	Cards_Pics();
	Cards_Grid( count, &cols, &rows );
	cw = ( w - ( cols - 1 ) * CARD_GAP ) / cols;
	ch = ( h - ( rows - 1 ) * CARD_GAP ) / rows;
	if ( ch > 150 ) {
		ch = 150;					// (one or two: not one tall slab each)
	}
	Com_sprintf( grid, sizeof( grid ), "%i %i %g %g %g %g %g", cols, rows, x, y, cw, ch, CARD_GAP );
	if ( strcmp( grid, cardGrid ) ) {
		Q_strncpyz( cardGrid, grid, sizeof( cardGrid ) );
		trap_Cvar_Set( "ui_ai_padawanCards", grid );
	}
	// sizes grow with the card: 1 at the smallest (16 cards), up to 2
	s = ch / 66.0f;
	if ( s < 1 ) {
		s = 1;
	} else if ( s > 2 ) {
		s = 2;
	}
	pad = 3 * s;
	nameS = 0.48f + 0.17f * ( s - 1 );
	lineS = 0.40f + 0.12f * ( s - 1 );
	lineH = lineS * 27.0f;
	iconS = 13 * s;
	Cards_Colour( dim, text[0], text[1], text[2], text[3] * 0.55f );

	for ( n = 0; n < count && n < AI_PADAWAN_MAX; n++ ) {
		float		cx = x + ( n % cols ) * ( cw + CARD_GAP ), cy = y + ( n / cols ) * ( ch + CARD_GAP );
		qboolean	hover = (qboolean)( active && Cards_In( cx, cy, cw, ch ) );
		qboolean	wide = (qboolean)( cw >= 150 );
		float		ps, tx, ty, right, ix;
		char		line[AI_PADAWAN_SIZE], name[64], value[8];
		int			bonsai, icon;

		// the card
		Cards_Colour( colour, 1, 1, 1, hover ? 0.10f : 0.045f );
		uiInfo.uiDC.fillRect( cx, cy, cw, ch, colour );
		Cards_Colour( colour, accent[0], accent[1], accent[2], hover ? 0.9f : 0.22f );
		Cards_Frame( cx, cy, cw, ch, colour );
		if ( hover ) {
			hoverCard = n;
		}

		// its picture: the card's height in a wide card, the name's line in a narrow one
		ps = wide ? ch - 2 * pad : nameS * 27.0f + 2 * s;
		if ( wide && ps > cw * 0.3f ) {
			ps = cw * 0.3f;
		}
		UI_AIPadawans_DrawPortrait( n, cx + pad, cy + pad, ps, ps );

		// the icons at the top right: remove, spawn, then the badges before them
		right = cx + cw - pad;
		for ( icon = 1; icon >= 0; icon-- ) {
			const char	*lit = icon ? "ui_ai_padawanRowRemove%i" : "ui_ai_padawanRowSpawn%i";
			float		ox = right - iconS;
			qboolean	on, over;

			trap_Cvar_VariableStringBuffer( va( lit, n ), value, sizeof( value ) );
			on = (qboolean)!strcmp( value, "1" );
			over = (qboolean)( on && active && Cards_In( ox - 1, cy + pad - 1, iconS + 2, iconS + 2 ) );
			if ( over ) {
				Cards_Colour( colour, accent[0], accent[1], accent[2], 0.35f );
				uiInfo.uiDC.fillRect( ox - 1, cy + pad - 1, iconS + 2, iconS + 2, colour );
				if ( pressed ) {
					char		script[32];
					const char	*args = script;

					// (its own copy: the script's own va() calls would write over va's)
					Com_sprintf( script, sizeof( script ), "%s %i", icon ? "remove" : "spawn", n );
					trap_S_StartLocalSound( uiInfo.uiDC.Assets.menuEnterSound, CHAN_LOCAL_SOUND );
					UI_AIPadawans_Script( &args );
					pressed = qfalse;			// (the card under it opens nothing)
				}
			}
			Cards_Colour( colour, 1, 1, 1, on ? 1.0f : 0.22f );
			trap_R_SetColor( colour );
			UI_DrawHandlePic( ox, cy + pad, iconS, iconS, cardPics[6 + icon] );
			right = ox - 3 * s;
		}
		bonsai = (int)trap_Cvar_VariableValue( va( "ui_ai_padawanRowBonsai%i", n ) );
		if ( bonsai >= 1 && bonsai <= 5 ) {
			trap_R_SetColor( tree[bonsai - 1] );
			UI_DrawHandlePic( right - iconS, cy + pad, iconS, iconS, cardPics[bonsai] );
			right -= iconS + 2 * s;
		}
		if ( trap_Cvar_VariableValue( va( "ui_ai_padawanRowPublic%i", n ) ) ) {
			trap_R_SetColor( globe );
			UI_DrawHandlePic( right - iconS * 0.85f, cy + pad + iconS * 0.075f, iconS * 0.85f, iconS * 0.85f, cardPics[0] );
			right -= iconS + 2 * s;
		}
		trap_R_SetColor( NULL );

		// its name
		trap_Cvar_VariableStringBuffer( va( "ui_ai_padawanRowName%i", n ), name, sizeof( name ) );
		if ( !name[0] ) {
			AIPadawan_Get( n, line, sizeof( line ) );
			Q_strncpyz( name, Info_ValueForKey( line, "n" ), sizeof( name ) );
		}
		tx = cx + pad + ps + 4 * s;
		UI_List_FitText( name, nameS, right - tx - 2, fit, sizeof( fit ) );
		uiInfo.uiDC.drawText( tx, cy + pad, nameS, text, fit, 0, 0, ITEM_TEXTSTYLE_NORMAL, CARD_FONT );

		// the three lines: under the name beside the picture in a wide card, the card's width in a narrow one
		if ( !wide ) {
			tx = cx + pad;
		}
		ty = cy + pad + nameS * 27.0f + 2 * s;
		{
			float	room = cy + ch - pad - ty, step = room / 3;

			if ( step > lineH * 1.6f ) {
				step = lineH * 1.6f;
			}
			for ( i = 0; i < 3; i++ ) {
				float	lw = uiInfo.uiDC.textWidth( va( "%s ", labels[i] ), lineS, CARD_FONT );
				float	vw = cx + cw - pad - tx - lw;

				trap_Cvar_VariableStringBuffer( va( cvars[i], n ), buf, sizeof( buf ) );
				if ( !buf[0] ) {
					Q_strncpyz( buf, "...", sizeof( buf ) );
				}
				uiInfo.uiDC.drawText( tx, ty + i * step, lineS, dim, labels[i], 0, 0, ITEM_TEXTSTYLE_NORMAL, CARD_FONT );
				// (too long for the card: the words before its colon, "Private", "Not spawned"; the tip has the rest)
				{
					char	*colon = strstr( buf, ": " ), shortText[160];

					if ( colon && uiInfo.uiDC.textWidth( buf, lineS, CARD_FONT ) > vw ) {
						Q_strncpyz( shortText, buf, colon - buf + 1 );
						UI_List_FitText( shortText, lineS, vw, fit, sizeof( fit ) );
					} else {
						UI_List_FitText( buf, lineS, vw, fit, sizeof( fit ) );
					}
				}
				Cards_LineColour( i, n, buf, colour );
				uiInfo.uiDC.drawText( tx + lw, ty + i * step, lineS, colour, fit, 0, 0, ITEM_TEXTSTYLE_NORMAL, CARD_FONT );
				if ( hover && strcmp( fit, buf ) && tips < 3 ) {
					Com_sprintf( tip[tips++], sizeof( tip[0] ), "%s: %s", labels[i], buf );
				}
			}
		}
		if ( hover && pressed ) {
			char		script[32];
			const char	*args = script;

			Com_sprintf( script, sizeof( script ), "page %i", n );
			trap_S_StartLocalSound( uiInfo.uiDC.Assets.menuEnterSound, CHAN_LOCAL_SOUND );
			UI_AIPadawans_Script( &args );
			return;					// (its page opens over the Overview)
		}
	}

	// a line cut short, whole, in a box by the mouse
	if ( hoverCard >= 0 && tips ) {
		float	bw = 0, bh = tips * 14.0f + 6, bx, by;

		for ( i = 0; i < tips; i++ ) {
			float tw = uiInfo.uiDC.textWidth( tip[i], 0.5f, CARD_FONT );

			bw = tw > bw ? tw : bw;
		}
		bw += 10;
		bx = uiInfo.uiDC.cursorx + 12;
		by = uiInfo.uiDC.cursory + 16;
		if ( bx + bw > SCREEN_WIDTH - 4 ) {
			bx = SCREEN_WIDTH - 4 - bw;
		}
		if ( by + bh > SCREEN_HEIGHT - 4 ) {
			by = uiInfo.uiDC.cursory - bh - 4;
		}
		Cards_Colour( colour, 0.02f, 0.03f, 0.10f, 0.95f );
		uiInfo.uiDC.fillRect( bx, by, bw, bh, colour );
		Cards_Colour( colour, accent[0], accent[1], accent[2], 0.8f );
		Cards_Frame( bx, by, bw, bh, colour );
		for ( i = 0; i < tips; i++ ) {
			uiInfo.uiDC.drawText( bx + 5, by + 3 + i * 14.0f, 0.5f, text, tip[i], 0, 0, ITEM_TEXTSTYLE_NORMAL, CARD_FONT );
		}
	}
}

/*
===========================================================================
A stats table (ownerdraw UI_AIP_TABLE; special: which, below), from cvars the engine sets (client/
cl_ai_padawan_train.cpp, "The stats tables"): <prefix>Head, its columns "<name>@<width>|..." (width 0: the room
the others leave; the first column is left-aligned, the others right-aligned), and <prefix>0 to <prefix>7, a row
each, its cells "|" apart. A cell ending ~u is better than what it is compared with: green, with an arrow up; ~d
worse: red, an arrow down; ~s the same: white. A cell starting # is a little chart of its values (0 to 99).
Nothing is drawn while the head is empty. The item's forecolor is the text's, its outlinecolor the charts'.
===========================================================================
*/
#define TABLE_SCALE		0.47f
#define TABLE_ROW		14.0f
#define TABLE_COLS		8

static const char *tablePrefixes[] = { "ui_ai_padawanLive", "ui_ai_padawanPastR", "ui_ai_padawanPastC", "ui_ai_padawanPastN",
									   "ui_ai_padawanCmp", "ui_ai_padawanLevels" };

// splits a "|" line into at most TABLE_COLS cells (in place)
static int Table_Split( char *line, char **cells ) {
	int n = 0;

	cells[n++] = line;
	for ( ; *line && n < TABLE_COLS; line++ ) {
		if ( *line == '|' ) {
			*line = 0;
			cells[n++] = line + 1;
		}
	}
	return n;
}

// an arrowhead of lines: up or down, its middle at x, its top at y
static void Table_Arrow( float x, float y, qboolean up, const vec4_t colour ) {
	int line;

	for ( line = 0; line < 4; line++ ) {
		float lw = up ? 1 + 2 * line : 7 - 2 * line;

		uiInfo.uiDC.fillRect( x - lw * 0.5f, y + line, lw, 1, colour );
	}
	uiInfo.uiDC.fillRect( x - 0.5f, up ? y + 4 : y - 3, 1, 3, colour );
}

// the little chart: a bar a value, the last one brighter
static void Table_Spark( float x, float y, float w, float h, const char *values, const vec4_t accent ) {
	int		vals[32], n = 0, i;
	vec4_t	colour;

	while ( *values && n < 32 ) {
		vals[n++] = atoi( values );
		while ( *values && *values != ',' ) {
			values++;
		}
		if ( *values == ',' ) {
			values++;
		}
	}
	if ( n < 1 ) {
		return;
	}
	{
		float bw = w / n;

		for ( i = 0; i < n; i++ ) {
			float bh = 1 + ( h - 1 ) * Com_Clamp( 0, 99, vals[i] ) / 99.0f;

			Cards_Colour( colour, accent[0], accent[1], accent[2], i == n - 1 ? 1.0f : 0.45f );
			uiInfo.uiDC.fillRect( x + i * bw, y + h - bh, bw > 2 ? bw - 1 : bw, bh, colour );
		}
	}
}

void UI_AIPadawans_DrawTable( int which, float x, float y, float w, float h ) {
	vec4_t		accent, text, dim, colour;
	itemDef_t	*item = NULL;
	char		head[256], row[256], *names[TABLE_COLS], *cells[TABLE_COLS];
	float		widths[TABLE_COLS], lefts[TABLE_COLS], rights[TABLE_COLS], flexible, ty;
	int			cols, i, r, rows;
	const char	*prefix;
	menuDef_t	*menu = uiPaintingMenu;

	if ( which < 0 || which >= (int)( sizeof( tablePrefixes ) / sizeof( tablePrefixes[0] ) ) ) {
		return;
	}
	prefix = tablePrefixes[which];
	trap_Cvar_VariableStringBuffer( va( "%sHead", prefix ), head, sizeof( head ) );
	if ( !head[0] ) {
		return;
	}
	// (the item of this table in the menu being drawn: its colours)
	for ( i = 0; menu && i < menu->itemCount; i++ ) {
		if ( menu->items[i]->window.ownerDraw == UI_AIP_TABLE && (int)menu->items[i]->special == which ) {
			item = menu->items[i];
			break;
		}
	}
	if ( item ) {
		Vector4Copy( item->window.foreColor, text );
		if ( item->window.outlineColor[3] > 0 ) {
			Vector4Copy( item->window.outlineColor, accent );
		} else {
			Cards_Colour( accent, 0.55f, 0.85f, 1, 1 );
		}
	} else {
		Cards_Colour( text, 1, 1, 1, 1 );
		Cards_Colour( accent, 0.55f, 0.85f, 1, 1 );
	}
	Cards_Colour( dim, text[0], text[1], text[2], text[3] * 0.55f );

	// the columns: the flexible one gets what the others leave
	cols = Table_Split( head, names );
	flexible = w;
	for ( i = 0; i < cols; i++ ) {
		char *at = strchr( names[i], '@' );

		widths[i] = at ? (float)atof( at + 1 ) : 0;
		if ( at ) {
			*at = 0;
		}
		flexible -= widths[i];
	}
	for ( i = 0; i < cols; i++ ) {
		lefts[i] = i ? rights[i - 1] : x;
		rights[i] = lefts[i] + ( widths[i] > 0 ? widths[i] : flexible > 20 ? flexible : 20 );
	}

	// the head
	for ( i = 0; i < cols; i++ ) {
		float tw = uiInfo.uiDC.textWidth( names[i], TABLE_SCALE * 0.9f, CARD_FONT );

		uiInfo.uiDC.drawText( i ? rights[i] - tw - 2 : lefts[i] + 2, y, TABLE_SCALE * 0.9f, dim, names[i], 0, 0,
			ITEM_TEXTSTYLE_NORMAL, CARD_FONT );
	}
	Cards_Colour( colour, text[0], text[1], text[2], 0.25f );
	uiInfo.uiDC.fillRect( x, y + TABLE_ROW - 1, w, 1, colour );

	// the rows, as many as there is room for
	rows = (int)( ( h - TABLE_ROW ) / TABLE_ROW );
	for ( r = 0; r < rows && r < 8; r++ ) {
		int n;

		trap_Cvar_VariableStringBuffer( va( "%s%i", prefix, r ), row, sizeof( row ) );
		if ( !row[0] ) {
			break;
		}
		ty = y + TABLE_ROW * ( r + 1 ) + 1;
		if ( r & 1 ) {
			Cards_Colour( colour, 1, 1, 1, 0.035f );
			uiInfo.uiDC.fillRect( x, ty - 1, w, TABLE_ROW, colour );
		}
		n = Table_Split( row, cells );
		for ( i = 0; i < n && i < cols; i++ ) {
			char		*cell = cells[i], fit[128];
			int			len = strlen( cell );
			int			mark = len >= 2 && cell[len - 2] == '~' ? cell[len - 1] : 0;
			float		room = rights[i] - lefts[i] - 4 - ( mark == 'u' || mark == 'd' ? 10 : 0 ), tw, tx;

			if ( cell[0] == '#' ) {
				Table_Spark( lefts[i] + 6, ty + 1, rights[i] - lefts[i] - 8, TABLE_ROW - 4, cell + 1, accent );
				continue;
			}
			if ( mark ) {
				cell[len - 2] = 0;
			}
			if ( mark == 'u' ) {
				Cards_Colour( colour, 0.45f, 1, 0.45f, 1 );
			} else if ( mark == 'd' ) {
				Cards_Colour( colour, 1, 0.45f, 0.4f, 1 );
			} else {
				Vector4Copy( i ? text : text, colour );
			}
			UI_List_FitText( cell, TABLE_SCALE, room, fit, sizeof( fit ) );
			tw = uiInfo.uiDC.textWidth( fit, TABLE_SCALE, CARD_FONT );
			tx = i ? rights[i] - tw - 2 - ( mark == 'u' || mark == 'd' ? 10 : 0 ) : lefts[i] + 2;
			uiInfo.uiDC.drawText( tx, ty, TABLE_SCALE, i ? colour : text, fit, 0, 0, ITEM_TEXTSTYLE_NORMAL, CARD_FONT );
			if ( mark == 'u' || mark == 'd' ) {
				Table_Arrow( rights[i] - 6, ty + 3, (qboolean)( mark == 'u' ), colour );
			}
		}
	}
}
