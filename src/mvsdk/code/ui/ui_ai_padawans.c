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
			AIPadawan_Status( va( "%s" S_COLOR_WHITE " was asked into the game.", name ) );
		} else {
			trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan remove %s\n", id ) );
			AIPadawan_Status( va( "%s" S_COLOR_WHITE " was asked to leave.", name ) );
		}
	}
}
