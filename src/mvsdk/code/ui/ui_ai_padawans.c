/*
===========================================================================
The player's AI Padawans

Characters of the player's own that join a game as bots (the game code's side: g_ai_padawan.c). Up
to AI_PADAWAN_MAX of them are kept, in the settings ui_ai_padawan0 to ui_ai_padawan15, each a line
of keys and values: what a profile keeps (ui_profiles.c: n name, m model, c1 color1, c2 color2, ca
the custom character last applied, sh the lightsaber's hilt), and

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
  uiScript ai_padawan forceRules <combat|navigate>  combat or navigation training's Force Rules row's SET, as the row
                                  says (cl_ai_padawanCombatForce, cl_ai_padawanNavigateForce): the Force Rules pop-up for
                                  that training's own rules (ui_forceRulesFor combat or navigate, ui_main.c) or for Host
                                  Game's, or the padawan's own Force powers page
  uiScript ai_padawan intent end   its When It Fights page (ai_padawan_intent) closes: its four settings
                                  (ui_ai_padawanThreat, Habits, Hold, Release) its line's "iv", in a line beside
                                  WHEN IT FIGHTS (ui_ai_padawanIntentLine); they tune a padawan of version 4's intent
                                  model (qcommon/ai_padawan_intent.h padIntentTune_t)
  uiScript ai_padawan force <begin|end>  its Force powers page (ai_padawan_force, model/ai_padawans.txt): its side and
                                  a level for each power, as the player's own page has them (ui_force.c, UI_ForcePadawan_Begin),
                                  kept in its line as fp, a player's forcepowers (the game reads them when it joins:
                                  g_ai_padawan.c; the server's Force Rules and rank apply to them). Opened over Customize
                                  AI Padawan, Create New AI Padawan, or a training's options (ui_ai_padawanForce holds them
                                  meanwhile; ui_ai_padawanForceLine says them in a line)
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
#include "ui_force.h"

#define AI_PADAWAN_MAX			16
#define AI_PADAWAN_SIZE		1024
#define AI_PADAWAN_ID			16
#define AI_PADAWAN_MENU		"ai_padawans"			// Customize AI Padawan
#define AI_PADAWAN_CREATE		"ai_padawan_create"		// Create New AI Padawan
#define AI_PADAWAN_SKILL		"4"
#define AI_PADAWAN_FORCE		32
// the Force powers of one with none (a player without any of their own): JK2's own default for a player
#define AI_PADAWAN_FORCE_DEFAULT	"7-1-032330000000001333"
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
static int			aiPadawanForceOf = -1;			// its Force powers page is open for this one, without Customize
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
	trap_Cvar_Register( NULL, "ui_ai_padawanThreat", "100", 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanHabits", "100", 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanHold", "-1", 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanRelease", "-1", 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanIntentLine", "As its master", 0 );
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

// whether s is Force powers as a player's forcepowers has them: "<rank>-<side>-" and a level 0-3 for each power
static qboolean AIPadawan_ForceOk( const char *s ) {
	int		i, dashes = 0, digits = 0;

	for ( i = 0; s[i]; i++ ) {
		if ( s[i] == '-' ) {
			if ( !digits || ++dashes > 2 ) {
				return qfalse;
			}
			digits = 0;
		} else if ( s[i] >= '0' && s[i] <= '9' ) {
			if ( ( dashes == 1 && ( digits || ( s[i] != '1' && s[i] != '2' ) ) ) || ( dashes == 2 && s[i] > '3' ) ) {
				return qfalse;
			}
			digits++;
		} else {
			return qfalse;
		}
	}
	return (qboolean)( dashes == 2 && digits == NUM_FORCE_POWERS && i < AI_PADAWAN_FORCE );
}

// the player's own Force powers (a new AI Padawan copies them, as it copies their looks), JK2's default without any
static void AIPadawan_PlayerForce( char *out, int size ) {
	trap_Cvar_VariableStringBuffer( "forcepowers", out, size );
	if ( !AIPadawan_ForceOk( out ) ) {
		Q_strncpyz( out, AI_PADAWAN_FORCE_DEFAULT, size );
	}
}

// its Force powers in a few words, beside Customize's FORCE POWERS: its side and how many powers it has
static void AIPadawan_ForceLine( const char *fp ) {
	const char	*levels = NULL;
	int			i, n = 0;

	for ( i = 0; fp[i]; i++ ) {
		if ( fp[i] == '-' ) {
			levels = fp + i;			// (the last dash: the levels follow it; the QVM has no strrchr)
		}
	}
	if ( !AIPadawan_ForceOk( fp ) || !levels ) {
		AIPadawan_SetIfOther( "ui_ai_padawanForceLine", "" );
		return;
	}
	for ( i = 0; i < NUM_FORCE_POWERS; i++ ) {
		n += levels[1 + i] > '0';
	}
	AIPadawan_SetIfOther( "ui_ai_padawanForceLine", va( "%s side, %i power%s", strchr( fp, '-' )[1] == '2' ? "Dark" : "Light",
		n, n == 1 ? "" : "s" ) );
}

/*
When it fights (a padawan of version 4: its intent model's tuning, its line's "iv"): the four settings from a line's
"iv" (none: as its master, as learnt), as a line's "iv" ("" when they are all as learnt), and in a few words beside
WHEN IT FIGHTS.
*/
static void AIPadawan_IntentFrom( const char *iv ) {
	int		v[4] = { 100, 100, -1, -1 }, n = 0, at = 0, i;
	char	part[8];

	while ( iv[0] && n < 4 ) {
		for ( i = 0; iv[at] && iv[at] != ',' && i < 7; at++ ) {
			part[i++] = iv[at];
		}
		part[i] = 0;
		v[n++] = part[0] == '-' || !part[0] ? -1 : atoi( part );
		if ( iv[at] != ',' ) {
			break;
		}
		at++;
	}
	if ( n != 4 || v[0] < 0 || v[1] < 0 ) {
		v[0] = v[1] = 100;
		v[2] = v[3] = -1;
	}
	trap_Cvar_Set( "ui_ai_padawanThreat", va( "%i", v[0] ) );
	trap_Cvar_Set( "ui_ai_padawanHabits", va( "%i", v[1] ) );
	trap_Cvar_Set( "ui_ai_padawanHold", va( "%i", v[2] ) );
	trap_Cvar_Set( "ui_ai_padawanRelease", va( "%i", v[3] ) );
}

static void AIPadawan_IntentIv( char *out, int size ) {
	int		threat = (int)trap_Cvar_VariableValue( "ui_ai_padawanThreat" );
	int		habits = (int)trap_Cvar_VariableValue( "ui_ai_padawanHabits" );
	int		hold = (int)trap_Cvar_VariableValue( "ui_ai_padawanHold" );
	int		release = (int)trap_Cvar_VariableValue( "ui_ai_padawanRelease" );
	char	h[8], r[8];

	out[0] = 0;
	if ( threat >= 100 && habits >= 100 && hold < 0 && release < 0 ) {
		return;
	}
	Com_sprintf( h, sizeof( h ), hold < 0 ? "-" : "%i", hold );
	Com_sprintf( r, sizeof( r ), release < 0 ? "-" : "%i", release );
	Com_sprintf( out, size, "%i,%i,%s,%s", threat, habits, h, r );
}

static void AIPadawan_IntentLine( void ) {
	int		threat = (int)trap_Cvar_VariableValue( "ui_ai_padawanThreat" );
	int		habits = (int)trap_Cvar_VariableValue( "ui_ai_padawanHabits" );
	int		hold = (int)trap_Cvar_VariableValue( "ui_ai_padawanHold" );
	int		release = (int)trap_Cvar_VariableValue( "ui_ai_padawanRelease" );
	char	text[128];

	text[0] = 0;
	if ( threat < 100 ) {
		Q_strcat( text, sizeof( text ), va( "%sa threat over %i%%", text[0] ? ", " : "", threat ) );
	}
	if ( habits < 100 ) {
		Q_strcat( text, sizeof( text ), va( "%shabits %i%%", text[0] ? ", " : "", habits ) );
	}
	if ( hold >= 0 ) {
		Q_strcat( text, sizeof( text ), va( "%sholds %i.%i s", text[0] ? ", " : "", hold / 10, hold % 10 ) );
	}
	if ( release >= 0 ) {
		Q_strcat( text, sizeof( text ), va( "%sends after %i.%i s", text[0] ? ", " : "", release / 10, release % 10 ) );
	}
	AIPadawan_SetIfOther( "ui_ai_padawanIntentLine", text[0] ? text : "As its master" );
}

// the padawans that have no Force powers of their own yet (made before they had them) copy the player's
static void AIPadawan_GiveForce( void ) {
	char	line[MAX_INFO_STRING], mine[AI_PADAWAN_FORCE];
	int		n;

	AIPadawan_PlayerForce( mine, sizeof( mine ) );
	for ( n = 0; n < AI_PADAWAN_MAX; n++ ) {
		AIPadawan_Get( n, line, sizeof( line ) );
		if ( !line[0] ) {
			break;
		}
		if ( !AIPadawan_ForceOk( Info_ValueForKey( line, "fp" ) ) ) {
			Info_SetValueForKey( line, "fp", mine );
			trap_Cvar_Set( va( "ui_ai_padawan%i", n ), line );
		}
	}
}

// the settings as they are, as the line of the AI Padawan of that id (with what the settings do not hold,
// as its line keeps it: the player it copies, its network)
static void AIPadawan_Line( const char *id, char *out, int size ) {
	// (t: its teachers, the engine's Pad_Teachers; pub, pst: its id in the registry and r once retired there,
	// client/cl_ai_padawan_registry.cpp)
	static const char	*kept[] = { "who", "net", "t", "pub", "pst" };
	char	skill[16], line[AI_PADAWAN_SIZE], force[AI_PADAWAN_FORCE];
	int		s, n, i;

	UI_Profiles_Line( out, size );
	trap_Cvar_VariableStringBuffer( "ui_ai_padawanSkill", skill, sizeof( skill ) );
	s = atoi( skill );
	Q_strcat( out, size, va( "\\s\\%i\\id\\%s", s >= 1 && s <= 5 ? s : atoi( AI_PADAWAN_SKILL ), id ) );
	trap_Cvar_VariableStringBuffer( "ui_ai_padawanForce", force, sizeof( force ) );
	if ( AIPadawan_ForceOk( force ) ) {
		Q_strcat( out, size, va( "\\fp\\%s", force ) );			// (its side and Force powers)
	}
	AIPadawan_IntentIv( force, sizeof( force ) );
	if ( force[0] ) {
		Q_strcat( out, size, va( "\\iv\\%s", force ) );			// (when it fights)
	}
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
	if ( AIPadawan_ForceOk( Info_ValueForKey( line, "fp" ) ) ) {
		trap_Cvar_Set( "ui_ai_padawanForce", Info_ValueForKey( line, "fp" ) );
	} else {
		char mine[AI_PADAWAN_FORCE];

		AIPadawan_PlayerForce( mine, sizeof( mine ) );
		trap_Cvar_Set( "ui_ai_padawanForce", mine );
	}
	AIPadawan_ForceLine( UI_Cvar_VariableString( "ui_ai_padawanForce" ) );
	AIPadawan_IntentFrom( Info_ValueForKey( line, "iv" ) );
	AIPadawan_IntentLine();
}

// its Force powers page closes: what it shows is its own (in the settings of Customize or Create New AI Padawan, or
// straight into its line when a training's options opened it)
static void AIPadawan_ForceEnd( void ) {
	char	force[AI_PADAWAN_FORCE], line[MAX_INFO_STRING];

	UI_ForcePadawan_End( force, sizeof( force ) );
	if ( !AIPadawan_ForceOk( force ) ) {
		return;
	}
	trap_Cvar_Set( "ui_ai_padawanForce", force );
	AIPadawan_ForceLine( force );
	if ( aiPadawanForceOf >= 0 ) {
		AIPadawan_Get( aiPadawanForceOf, line, sizeof( line ) );
		if ( line[0] ) {
			Info_SetValueForKey( line, "fp", force );
			trap_Cvar_Set( va( "ui_ai_padawan%i", aiPadawanForceOf ), line );
		}
		aiPadawanForceOf = -1;
	} else if ( aiPadawanSession && !aiPadawanDraft ) {
		AIPadawan_Save();
	}
}

// the player's own looks back into the settings
static void AIPadawan_End( qboolean save ) {
	if ( uiForcePadawan ) {
		AIPadawan_ForceEnd();					// (its Force powers page was still open)
	}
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
	static const char	*keys[] = { "n", "m", "c1", "c2", "sh", "s", "id", "b", "net", "fp", "iv" };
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
		AIPadawan_GiveForce();					// (those made before they had Force powers of their own copy the player's)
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
			{
				char mine[AI_PADAWAN_FORCE];

				AIPadawan_PlayerForce( mine, sizeof( mine ) );		// (it copies the player's Force powers too)
				trap_Cvar_Set( "ui_ai_padawanForce", mine );
				AIPadawan_ForceLine( mine );
			}
			AIPadawan_IntentFrom( "" );			// (it fights as its master)
			AIPadawan_IntentLine();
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
	} else if ( !Q_stricmp( what, "page" ) || !Q_stricmp( what, "customize" ) || !Q_stricmp( what, "share" ) ) {
		// its page; or from its card, Customize AI Padawan or SHARE on it, over the Overview (both act on the padawan
		// whose page it would be: ui_ai_padawan, and the engine's ui_ai_padawanPageId)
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
		if ( !Q_stricmp( what, "share" ) ) {
			Menus_ActivateByName( "ai_padawan_share" );
		} else if ( !Q_stricmp( what, "customize" ) ) {
			Menus_ActivateByName( "ai_padawans" );
		} else {
			Menus_ActivateByName( "ai_padawan_page" );
		}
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
		const char	*kind = "combat";
		int			mode;

		String_Parse( args, &kind );
		kind = !Q_stricmp( kind, "navigate" ) ? "navigate" : "combat";
		mode = (int)trap_Cvar_VariableValue( !Q_stricmp( kind, "navigate" ) ? "cl_ai_padawanNavigateForce" : "cl_ai_padawanCombatForce" );
		if ( mode == 2 ) {						// its own Force powers: its page, for the padawan whose page shows
			int n = (int)trap_Cvar_VariableValue( "ui_ai_padawan" );

			if ( n >= 0 && n < AIPadawan_Count() ) {
				aiPadawanForceOf = n;
				Menus_ActivateByName( "ai_padawan_force" );
			}
		} else {
			trap_Cvar_Set( "ui_forceRulesFor", mode == 1 ? kind : "" );
			Menus_ActivateByName( "forcerules" );
		}
	} else if ( !Q_stricmp( what, "force" ) ) {
		const char	*step = "";
		char		line[AI_PADAWAN_SIZE];

		String_Parse( args, &step );
		if ( !Q_stricmp( step, "begin" ) ) {
			if ( aiPadawanForceOf >= 0 ) {		// (from a training's options: its line)
				AIPadawan_Get( aiPadawanForceOf, line, sizeof( line ) );
				if ( AIPadawan_ForceOk( Info_ValueForKey( line, "fp" ) ) ) {
					trap_Cvar_Set( "ui_ai_padawanForce", Info_ValueForKey( line, "fp" ) );
				} else {
					AIPadawan_PlayerForce( line, sizeof( line ) );
					trap_Cvar_Set( "ui_ai_padawanForce", line );
				}
				AIPadawan_Get( aiPadawanForceOf, line, sizeof( line ) );
				AIPadawan_SetIfOther( "ui_ai_padawanForceTitle", va( "Force Powers of %s", Info_ValueForKey( line, "n" ) ) );
			} else {
				trap_Cvar_VariableStringBuffer( "ui_Name", line, sizeof( line ) );
				AIPadawan_SetIfOther( "ui_ai_padawanForceTitle", va( "Force Powers of %s", line ) );
			}
			UI_ForcePadawan_Begin( UI_Cvar_VariableString( "ui_ai_padawanForce" ) );
		} else if ( !Q_stricmp( step, "end" ) ) {
			AIPadawan_ForceEnd();
		}
	} else if ( !Q_stricmp( what, "intent" ) ) {
		AIPadawan_IntentLine();					// (end: its settings are its own, as the rest of Customize's)
		if ( !aiPadawanDraft ) {
			AIPadawan_Save();
		}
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
its picture, its name with its badges after it (a globe when it is public, a bonsai for its Bonsai Grade), its icons
customize, share, spawn and remove (spawn and remove lit where they would work), and three lines the engine sets
(client/cl_ai_padawan_train.cpp, Pad_ShowStates), "<label>: <value>":

  Training   ui_ai_padawanRowTrain<n>    whether it is being trained now, waiting, or idle
  League     ui_ai_padawanRowLeague<n>   whether it duels on the AI Padawan duel server (public), and its standing
  Spawned    ui_ai_padawanRowSpawned<n>  whether it is in the player's game: Spawning... from the click until it joins

The mouse is read as the cards are drawn (as the kill tracker's table): a card under it lights up; a click on a lit
icon opens Customize AI Padawan or Share on it, spawns or removes it, a click on the rest of the card opens its page. A line cut short shows whole in a box by
the mouse. The item's forecolor is the text's, its outlinecolor the colour of what is under the mouse. The grid as it
is drawn is in ui_ai_padawanCards ("<columns> <rows> <x> <y> <card width> <card height> <gap>", the menus' 640 by
480), for the tests to find a card; where each card's badges start (after its name, so as long as its name is) is in
ui_ai_padawanCardBadges, "<x> <y> <size>" a card.
===========================================================================
*/
#define CARD_GAP		6.0f
#define CARD_FONT		2
#define CARD_LINE_STEP	1.15f		// a status line's step, in lines: close under each other

static qhandle_t	cardPics[10];			// the badges' and icons' pictures
static char			cardGrid[96];
static char			cardBadges[512];		// where each card's badges start: "<x> <y> <size>" a card (for the tests)

static void Cards_Pics( void ) {
	static const char *names[10] = { "public", "bonsai1", "bonsai2", "bonsai3", "bonsai4", "bonsai5", "spawn", "remove",
									 "customize", "share" };
	int i;

	if ( cardPics[0] ) {
		return;
	}
	for ( i = 0; i < 10; i++ ) {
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
	char		tip[4][160];
	int			tips = 0;
	qboolean	iconTip = qfalse;
	float		cw, ch, s, pad, nameS, lineS, lineH, iconS;
	char		grid[96], buf[160], fit[160], badges[512] = "";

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
	// a wide card is as tall as its picture, or as its name, lines and icons under each other: nothing empty below
	if ( cw >= 150 ) {
		float	need = 2 * pad + nameS * 27.0f + s + 3 * lineH * CARD_LINE_STEP + 2 * s + iconS, pic = cw * 0.36f + 2 * pad;

		if ( need < pic ) {
			need = pic;
		}
		if ( ch > need ) {
			ch = need;
		}
	}
	Com_sprintf( grid, sizeof( grid ), "%i %i %g %g %g %g %g", cols, rows, x, y, cw, ch, CARD_GAP );
	if ( strcmp( grid, cardGrid ) ) {
		Q_strncpyz( cardGrid, grid, sizeof( cardGrid ) );
		trap_Cvar_Set( "ui_ai_padawanCards", grid );
	}
	Cards_Colour( dim, text[0], text[1], text[2], text[3] * 0.55f );

	for ( n = 0; n < count && n < AI_PADAWAN_MAX; n++ ) {
		float		cx = x + ( n % cols ) * ( cw + CARD_GAP ), cy = y + ( n / cols ) * ( ch + CARD_GAP );
		qboolean	hover = (qboolean)( active && Cards_In( cx, cy, cw, ch ) );
		qboolean	wide = (qboolean)( cw >= 150 );
		float		ps, tx, ty, right;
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

		// its picture: at the top left, as tall as its name and lines in a wide card; the name's line in a narrow one
		ps = wide ? ch - 2 * pad : nameS * 27.0f + 2 * s;
		if ( wide && ps > cw * 0.36f ) {
			ps = cw * 0.36f;
		}
		UI_AIPadawans_DrawPortrait( n, cx + pad, cy + pad, ps, ps );

		// its icons, CUSTOMIZE, SHARE, spawn and remove: at the bottom right of a wide card, the top right of a narrow
		// one (its lines take its bottom); customize and share always lit, spawn and remove where they would work
		right = cx + cw - pad;
		{
			float	iy = wide ? cy + ch - pad - iconS : cy + pad;

			for ( icon = 3; icon >= 0; icon-- ) {
				static const char	*scripts[4] = { "customize", "share", "spawn", "remove" };
				static const char	*names[4] = { "Customize: its name, character, lightsaber and style",
												  "Share: make it public, or what the registry has of it",
												  "Spawn: bring it into your game", "Remove: take it out of your game" };
				float		ox = right - iconS;
				qboolean	on = qtrue, over;

				if ( icon >= 2 ) {
					trap_Cvar_VariableStringBuffer( va( icon == 3 ? "ui_ai_padawanRowRemove%i" : "ui_ai_padawanRowSpawn%i", n ),
						value, sizeof( value ) );
					on = (qboolean)!strcmp( value, "1" );
				}
				over = (qboolean)( active && Cards_In( ox - 1, iy - 1, iconS + 2, iconS + 2 ) );
				if ( over ) {
					Q_strncpyz( tip[0], names[icon], sizeof( tip[0] ) );	// (only its name in the box by the mouse)
					tips = 1;
					iconTip = qtrue;
				}
				if ( over && on ) {
					Cards_Colour( colour, accent[0], accent[1], accent[2], 0.35f );
					uiInfo.uiDC.fillRect( ox - 1, iy - 1, iconS + 2, iconS + 2, colour );
					if ( pressed ) {
						char		script[32];
						const char	*args = script;

						// (its own copy: the script's own va() calls would write over va's)
						Com_sprintf( script, sizeof( script ), "%s %i", scripts[icon], n );
						trap_S_StartLocalSound( uiInfo.uiDC.Assets.menuEnterSound, CHAN_LOCAL_SOUND );
						UI_AIPadawans_Script( &args );
						pressed = qfalse;			// (the card under it opens nothing)
						if ( icon < 2 ) {
							return;					// (its screen opens over the Overview)
						}
					}
				}
				Cards_Colour( colour, 1, 1, 1, on ? ( over ? 1.0f : 0.8f ) : 0.22f );
				trap_R_SetColor( colour );
				UI_DrawHandlePic( ox, iy, iconS, iconS, cardPics[icon == 0 ? 8 : icon == 1 ? 9 : 4 + icon] );
				right = ox - 3 * s;
			}
			trap_R_SetColor( NULL );
			if ( !wide ) {
				right -= 2 * s;					// (the name stops before the icons)
			} else {
				right = cx + cw - pad;
			}
		}

		// its name, and its badges after it, as tall as its letters: a globe when it is public, a bonsai for its
		// Bonsai Grade
		trap_Cvar_VariableStringBuffer( va( "ui_ai_padawanRowName%i", n ), name, sizeof( name ) );
		if ( !name[0] ) {
			AIPadawan_Get( n, line, sizeof( line ) );
			Q_strncpyz( name, Info_ValueForKey( line, "n" ), sizeof( name ) );
		}
		tx = cx + pad + ps + 4 * s;
		{
			float		badge = nameS * 22.0f, by = cy + pad + nameS * 2.5f, bx, room;
			qboolean	pub = (qboolean)( trap_Cvar_VariableValue( va( "ui_ai_padawanRowPublic%i", n ) ) != 0 );

			bonsai = (int)trap_Cvar_VariableValue( va( "ui_ai_padawanRowBonsai%i", n ) );
			room = right - tx - 2 - ( pub ? badge + 3 * s : 0 ) - ( bonsai >= 1 && bonsai <= 5 ? badge + 3 * s : 0 );
			UI_List_FitText( name, nameS, room, fit, sizeof( fit ) );
			uiInfo.uiDC.drawText( tx, cy + pad, nameS, text, fit, 0, 0, ITEM_TEXTSTYLE_NORMAL, CARD_FONT );
			bx = tx + uiInfo.uiDC.textWidth( fit, nameS, CARD_FONT ) + 4 * s;
			Q_strcat( badges, sizeof( badges ), va( "%i %i %i ", (int)bx, (int)by, (int)( badge + 0.5f ) ) );
			if ( pub ) {
				trap_R_SetColor( globe );
				UI_DrawHandlePic( bx, by, badge, badge, cardPics[0] );
				bx += badge + 3 * s;
			}
			if ( bonsai >= 1 && bonsai <= 5 ) {
				trap_R_SetColor( tree[bonsai - 1] );
				UI_DrawHandlePic( bx, by, badge, badge, cardPics[bonsai] );
			}
			trap_R_SetColor( NULL );
		}

		// the three lines, "Training: Idle", close under the name: beside the picture in a wide card, the card's width in a
		// narrow one
		if ( !wide ) {
			tx = cx + pad;
		}
		ty = cy + pad + nameS * 27.0f + s;
		{
			float	step = wide ? lineH * CARD_LINE_STEP : lineH;

			for ( i = 0; i < 3; i++ ) {
				float	lw = uiInfo.uiDC.textWidth( va( "%s: ", labels[i] ), lineS, CARD_FONT );
				float	vw = cx + cw - pad - tx - lw;

				trap_Cvar_VariableStringBuffer( va( cvars[i], n ), buf, sizeof( buf ) );
				if ( !buf[0] ) {
					Q_strncpyz( buf, "...", sizeof( buf ) );
				}
				uiInfo.uiDC.drawText( tx, ty + i * step, lineS, dim, va( "%s:", labels[i] ), 0, 0, ITEM_TEXTSTYLE_NORMAL, CARD_FONT );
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
				if ( hover && !iconTip && strcmp( fit, buf ) && tips < 4 ) {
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

	if ( strcmp( badges, cardBadges ) ) {
		Q_strncpyz( cardBadges, badges, sizeof( cardBadges ) );
		trap_Cvar_Set( "ui_ai_padawanCardBadges", badges );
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
worse: red, an arrow down; ~s the same: white. A cell starting # is a little chart of its values (0 to 99). A row
starting = is a head of its own (a second table in the same columns): drawn as the head is, with a line under it.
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
		if ( row[0] == '=' ) {							// (a head within the table)
			n = Table_Split( row + 1, cells );
			for ( i = 0; i < n && i < cols; i++ ) {
				float tw = uiInfo.uiDC.textWidth( cells[i], TABLE_SCALE * 0.9f, CARD_FONT );

				uiInfo.uiDC.drawText( i ? rights[i] - tw - 2 : lefts[i] + 2, ty + 1, TABLE_SCALE * 0.9f, dim, cells[i], 0, 0,
					ITEM_TEXTSTYLE_NORMAL, CARD_FONT );
			}
			Cards_Colour( colour, text[0], text[1], text[2], 0.25f );
			uiInfo.uiDC.fillRect( x, ty + TABLE_ROW - 2, w, 1, colour );
			continue;
		}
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
