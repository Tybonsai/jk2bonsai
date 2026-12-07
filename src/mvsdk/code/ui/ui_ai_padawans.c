/*
===========================================================================
The player's AI Padawans

Characters of the player's own that join a game as bots (the game code's side: g_ai_padawan.c). Up
to AI_PADAWAN_MAX of them are kept, in the settings ui_ai_padawan0 to ui_ai_padawan15, each a line
of keys and values: what a profile keeps (ui_profiles.c: n name, m model, c1 color1, c2 color2, ca
the custom character last applied), and

  s   skill, 1 to 5      id  what tells it from the others for good, whatever it is renamed to
  b   its blend: whose style it plays in, players with weights ("me:55,s3:30,-:15"; the engine's
      client/cl_ai_padawan_players.cpp draws a new one, server/sv_ai_padawan.cpp plays it)
  who the player it copies (a Players Seen id, "me" for this computer's player); a new one copies the
      player, its blend that player alone
  net its own network (networks/pad_<id>_<date>_<time>, the engine's client/cl_ai_padawan_train.cpp):
      made when it is created (ai_padawan_own <id> new), trained and practised from then on; the
      engine sets it when a run made a new one, so a line written here keeps the one stored

ui_ai_padawan is the number of the one chosen; ui_ai_padawanSkill and ui_ai_padawanBlend hold its
skill and blend while it is shown (ui_ai_padawanBlendText says the blend in words; NEW STYLE draws
another, as NEW does for a new AI Padawan: ai_padawan_players blend new).

The AI Padawan list (ui/jk2mv/ai_padawans.menu) edits them with the controls a player's own looks are set with: the name editor, the lightsaber's colour,
the character grid and the custom character. Those all work on the player's settings, so while the
list is open the settings are the chosen AI Padawan's: the profile in use keeps the player's own and
puts them back when the list closes, and the engine sends the server nothing of it in between
(cl_holdUserinfo). ui_ai_padawanEdit says whose looks the settings hold (0 the player's, else the
AI Padawan's number plus one), on the disk too: a game that ended with the list open gives the
player's own back at its next start.

  uiScript ai_padawan begin       the list opened: the chosen AI Padawan's looks into the settings
  uiScript ai_padawan end         the list closed: the player's own back
  uiScript ai_padawan new         another AI Padawan, a copy of the one shown (the first: of the
                                  player), and the name editor for its name
  uiScript ai_padawan addOpen     ADD in the AI Padawans' tab (ai_padawan_tab.menu): the pop-up that asks who the new
                                  one copies and its looks (ui/jk2mv/ai_padawan_add.menu). ui_ai_padawanAddWho is the
                                  person (a Players Seen id; the engine's ai_padawan_players people and pick fill the
                                  pop-up's rows), ui_ai_padawanAddLook its looks: p<n> the saved character n
                                  (ui_profile<n>, ui_ai_padawanLookRow<n> and ui_ai_padawanLookName<n> show the first
                                  AI_PADAWAN_LOOKS), list a character from the list, make one in the creator (offered
                                  where the creator's menu is: ui_ai_padawanCanMake)
                                  Starts From (ui_ai_padawanAddStart) the network it starts from: the base network, or
                                  any the player has (the engine's ai_padawan_own starts fills ui_ai_padawanStart<n>)
  uiScript ai_padawan pick <i>    the person of the pop-up's row i (ai_padawan_players pick, at once)
  uiScript ai_padawan people <page|next|prev>   another page of them
  uiScript ai_padawan page <n>    its page (ui/jk2mv/ai_padawan_page.menu): the engine fills it (ai_padawan_own <id> page,
                                  client/cl_ai_padawan_train.cpp) while ui_ai_padawanPageId names it; pageClosed: no more
  uiScript ai_padawan options <train|practice>   the page's TRAIN and PRACTICE: the run's options first
                                  (ui/jk2mv/ai_padawan_options.menu: rows of the engine's settings list, pages aitrain and
                                  aipractice), START then runs it. For practice the free-for-all maps of the arenas' files
                                  go into ui_ai_padawanMap<n> (One Map's list; a map without bot routes says so), and while
                                  it shows ui_ai_padawanPracMaps says which maps it practises on
  uiScript ai_padawan forceRules  the practice options' SET: the Force Rules pop-up for Host Game's rules or for the
                                  practice's own (cl_ai_padawanPracticeForce; ui_forceRulesFor, ui_main.c)
  uiScript ai_padawan run <what>  the page's buttons, for the AI Padawan it shows: train, practice, stop, takeout, delete
                                  (it and its networks), use <row> (a network of its history back in use); cpu, cuda,
                                  cancel: the answer to the trainer's download question
  uiScript ai_padawan add         the new one from the pop-up's answers: it copies the person (who, its blend that
                                  person alone), has the looks chosen and that person's name (the next "AI Padawan
                                  <n>" for this computer's player), and its network at once; the list opens with it,
                                  and the name editor (or the creator, for make)
  uiScript ai_padawan askDelete   opens the pop-up that asks
  uiScript ai_padawan delete      deletes the AI Padawan shown, its networks to the Recycle Bin (the engine's
                                  ai_padawan_own <id> delete)
  uiScript ai_padawan style       another blend for it, drawn at random (NEW STYLE)
  uiScript ai_padawan spawn       asks the server of the game the player is in to let it join
  uiScript ai_padawan remove      asks it to take it out again
===========================================================================
*/
#include "ui_local.h"

#define AI_PADAWAN_MAX			16
#define AI_PADAWAN_SIZE		1024
#define AI_PADAWAN_ID			16
#define AI_PADAWAN_MENU		"ai_padawans"
#define AI_PADAWAN_SKILL		"4"
#define AI_PADAWAN_LOOKS		6			// saved characters the ADD pop-up offers
#define AI_PADAWAN_PROFILES		16			// (ui_profiles.c's PROFILE_MAX)
#define AI_PADAWAN_MAPS			64			// maps the practice options' One Map offers (ui_ai_padawanMap<n>)
#define AI_PADAWAN_OPTIONS		"ai_padawan_practice"

static qboolean		aiPadawanReady;
static void			AIPadawan_Get( int n, char *out, int size );
static qboolean		aiPadawanSession;				// this menu code put an AI Padawan's looks into the settings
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
	trap_Cvar_Register( NULL, "ui_ai_padawanBlend", "", 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanBlendText", "", 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanCount", "0", 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanStatus", "", 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanName", "", 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanAddWho", "me", 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanAddWhoName", "", 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanAddLook", "list", 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanCanMake", "0", 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanPracMapPick", "-1", 0 );
	trap_Cvar_Register( NULL, "ui_ai_padawanPracMaps", "", 0 );
	for ( n = 0; n < AI_PADAWAN_MAPS; n++ ) {
		trap_Cvar_Register( NULL, va( "ui_ai_padawanMap%i", n ), "", 0 );
	}
	for ( n = 0; n < AI_PADAWAN_LOOKS; n++ ) {
		trap_Cvar_Register( NULL, va( "ui_ai_padawanLookRow%i", n ), "0", 0 );
		trap_Cvar_Register( NULL, va( "ui_ai_padawanLookName%i", n ), "", 0 );
	}
}

/*
A picture of a character: its icon (models/players/<model>/icon_<skin>; for a created character the engine
answers with the portrait kept when it was made). which: 0-15 the AI Padawan n, 100-115 the saved character n.
*/
void UI_AIPadawans_DrawPortrait( int which, float x, float y, float w, float h ) {
	static char			names[AI_PADAWAN_MAX + AI_PADAWAN_PROFILES][MAX_QPATH * 2];
	static qhandle_t	icons[AI_PADAWAN_MAX + AI_PADAWAN_PROFILES];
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
	} else {
		return;
	}
	Q_strncpyz( model, Info_ValueForKey( line, "m" ), sizeof( model ) );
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

// is the list on screen (under a pop-up of its own, too)?
static qboolean AIPadawan_MenuOpen( void ) {
	menuDef_t *menu = Menus_FindByName( AI_PADAWAN_MENU );

	return (qboolean)( menu && ( menu->window.flags & WINDOW_VISIBLE ) );
}

// the settings as they are, as the line of the AI Padawan of that id (with what the settings do not hold,
// as its line keeps it: the player it copies, its network)
static void AIPadawan_Line( const char *id, char *out, int size ) {
	static const char	*kept[] = { "who", "net" };
	char	skill[16], blend[160], line[AI_PADAWAN_SIZE];
	int		s, n, i;

	UI_Profiles_Line( out, size );
	trap_Cvar_VariableStringBuffer( "ui_ai_padawanSkill", skill, sizeof( skill ) );
	trap_Cvar_VariableStringBuffer( "ui_ai_padawanBlend", blend, sizeof( blend ) );
	s = atoi( skill );
	Q_strcat( out, size, va( "\\s\\%i\\id\\%s", s >= 1 && s <= 5 ? s : atoi( AI_PADAWAN_SKILL ), id ) );
	if ( blend[0] && !strchr( blend, '\\' ) && !strchr( blend, ';' ) && !strchr( blend, '"' ) ) {
		Q_strcat( out, size, va( "\\b\\%s", blend ) );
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
	trap_Cvar_Set( "ui_ai_padawanBlend", Info_ValueForKey( line, "b" ) );
	trap_Cmd_ExecuteText( EXEC_NOW, "ai_padawan_players blend\n" );	// the blend in words, at once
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
// The practice options (ui/jk2mv/ai_padawan_options.menu, menu ai_padawan_practice): where it practises. The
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

// while the practice options show: One Map's pick into the setting, and the line saying where it practises
static void AIPadawan_PracticeFrame( void ) {
	menuDef_t	*menu = Menus_FindByName( AI_PADAWAN_OPTIONS );
	char		mode[16], map[MAX_QPATH], list[512], shown[1024], none[512], gone[512];
	int			pick, i, count = 0, without = 0;

	if ( !menu || !( menu->window.flags & WINDOW_VISIBLE ) ) {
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
		Com_sprintf( shown, sizeof( shown ), !map[0] ? "Choose the map." : AIPadawan_HasRoutes( map ) ? "It practises on %s."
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
settings are an AI Padawan's: another was chosen in the list, or the settings changed and the one shown
takes them. Where they are an AI Padawan's and the list is not there (the game ended with it open), the
player's own come back.
*/
qboolean UI_AIPadawans_Frame( void ) {
	int		n, count;

	AIPadawan_Register();
	AIPadawan_PracticeFrame();
	if ( !UI_AIPadawans_Editing() ) {
		return qfalse;
	}
	count = AIPadawan_Count();
	if ( !aiPadawanSession || !count || !AIPadawan_MenuOpen() ) {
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

// the chosen AI Padawan's line as the server takes it, and its name
static qboolean AIPadawan_ForServer( char *out, int size, char *name, int nameSize, char *id, int idSize ) {
	static const char	*keys[] = { "n", "m", "c1", "c2", "s", "id", "b", "net" };
	char	line[AI_PADAWAN_SIZE];
	int		i;

	if ( !aiPadawanSession || aiPadawanCurrent < 0 || aiPadawanCurrent >= AIPadawan_Count() ) {
		return qfalse;
	}
	AIPadawan_Save();
	AIPadawan_Get( aiPadawanCurrent, line, sizeof( line ) );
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
	AIPadawan_Status( "Start or join a game first, then open this list in it." );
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
	} else if ( !Q_stricmp( what, "end" ) ) {
		AIPadawan_End( qtrue );
	} else if ( !Q_stricmp( what, "page" ) ) {
		const char *row = "";

		if ( !String_Parse( args, &row ) || atoi( row ) < 0 || atoi( row ) >= count ) {
			return;
		}
		n = atoi( row );
		AIPadawan_Get( n, line, sizeof( line ) );
		trap_Cvar_Set( "ui_ai_padawan", va( "%i", n ) );
		trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan_own %s page\n", Info_ValueForKey( line, "id" ) ) );
		Menus_ActivateByName( "ai_padawan_page" );
	} else if ( !Q_stricmp( what, "options" ) ) {
		const char *kind = "";

		if ( String_Parse( args, &kind ) && !Q_stricmp( kind, "practice" ) ) {
			AIPadawan_PracticeMaps();
			trap_Cvar_Set( "ui_ai_padawanPracMaps", "" );
			Menus_ActivateByName( AI_PADAWAN_OPTIONS );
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
		} else if ( !Q_stricmp( act, "train" ) || !Q_stricmp( act, "practice" ) ) {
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
	} else if ( !Q_stricmp( what, "addOpen" ) ) {
		char	profile[AI_PADAWAN_SIZE];
		int		inUse = (int)trap_Cvar_VariableValue( "ui_profile" );

		if ( count >= AI_PADAWAN_MAX ) {
			AIPadawan_Status( va( "There is room for %i AI Padawans.", AI_PADAWAN_MAX ) );
			return;
		}
		trap_Cvar_Set( "ui_ai_padawanAddWho", "me" );
		trap_Cvar_Set( "ui_ai_padawanAddWhoName", "" );
		// MAKE ONE where the character creator is (its menu comes with the custom character mod's package, for the theme)
		trap_Cvar_Set( "ui_ai_padawanCanMake", Menus_FindByName( "cc_creator" ) ? "1" : "0" );
		trap_Cmd_ExecuteText( EXEC_NOW, "ai_padawan_players people 1\n" );
		trap_Cmd_ExecuteText( EXEC_NOW, "ai_padawan_own starts\n" );		// (Starts From: the base network, or one there is)
		for ( n = 0; n < AI_PADAWAN_LOOKS; n++ ) {
			trap_Cvar_VariableStringBuffer( va( "ui_profile%i", n ), profile, sizeof( profile ) );
			trap_Cvar_Set( va( "ui_ai_padawanLookRow%i", n ), profile[0] ? "1" : "0" );
			trap_Cvar_Set( va( "ui_ai_padawanLookName%i", n ), Info_ValueForKey( profile, "n" ) );
		}
		trap_Cvar_VariableStringBuffer( va( "ui_profile%i", inUse ), profile, sizeof( profile ) );
		trap_Cvar_Set( "ui_ai_padawanAddLook", inUse >= 0 && inUse < AI_PADAWAN_LOOKS && profile[0] ? va( "p%i", inUse ) : "list" );
		Menus_ActivateByName( "ai_padawan_add" );
	} else if ( !Q_stricmp( what, "pick" ) ) {
		const char *row = "";

		if ( String_Parse( args, &row ) ) {
			trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan_players pick %i\n", atoi( row ) ) );
		}
	} else if ( !Q_stricmp( what, "people" ) ) {
		const char *page = "";

		if ( String_Parse( args, &page ) && ( !Q_stricmp( page, "next" ) || !Q_stricmp( page, "prev" ) || atoi( page ) > 0 ) ) {
			trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan_players people %s\n", page ) );
		}
	} else if ( !Q_stricmp( what, "new" ) || !Q_stricmp( what, "add" ) ) {
		qboolean	add = (qboolean)!Q_stricmp( what, "add" );
		char		who[AI_PADAWAN_ID], whoName[64], look[16], profile[AI_PADAWAN_SIZE];
		qboolean	named = qfalse;

		Q_strncpyz( who, "me", sizeof( who ) );
		look[0] = whoName[0] = profile[0] = 0;
		if ( add ) {
			// ADD's pop-up: who it copies, and its looks
			trap_Cvar_VariableStringBuffer( "ui_ai_padawanAddWho", who, sizeof( who ) );
			trap_Cvar_VariableStringBuffer( "ui_ai_padawanAddWhoName", whoName, sizeof( whoName ) );
			trap_Cvar_VariableStringBuffer( "ui_ai_padawanAddLook", look, sizeof( look ) );
			if ( !who[0] || strchr( who, '\\' ) || strchr( who, ';' ) || strchr( who, '"' ) || strchr( who, ':' ) || strchr( who, ',' ) ) {
				Q_strncpyz( who, "me", sizeof( who ) );
			}
			if ( !Q_stricmp( look, "make" ) && !Menus_FindByName( "cc_creator" ) ) {
				Q_strncpyz( look, "list", sizeof( look ) );		// (no creator: a character from the list)
			}
			if ( look[0] == 'p' ) {
				trap_Cvar_VariableStringBuffer( va( "ui_profile%i", atoi( look + 1 ) ), profile, sizeof( profile ) );
			}
			Menus_CloseByName( "ai_padawan_add" );
			if ( !AIPadawan_MenuOpen() ) {
				// the editor opens (its looks are set there), and the new one is made in it
				Menus_ActivateByName( AI_PADAWAN_MENU );
			}
			count = AIPadawan_Count();
		}
		if ( count >= AI_PADAWAN_MAX ) {
			AIPadawan_Status( va( "There is room for %i AI Padawans.", AI_PADAWAN_MAX ) );
			return;
		}
		if ( UI_AIPadawans_Editing() ) {
			AIPadawan_Save();
		} else {
			UI_Profiles_Sync();
		}
		// it starts as what the settings hold: the AI Padawan shown, or the player's own looks for the first; or the
		// saved character chosen
		aiPadawanSession = qtrue;
		aiPadawanCurrent = -1;
		trap_Cvar_Set( "cl_holdUserinfo", "1" );
		trap_Cvar_Set( "ui_ai_padawanEdit", va( "%i", count + 1 ) );
		if ( profile[0] ) {
			UI_Profiles_ApplyLine( profile );
		}
		if ( whoName[0] && strcmp( who, "me" ) ) {
			// the person's name, if no AI Padawan has it
			Q_strncpyz( name, whoName, sizeof( name ) );
			named = qtrue;
			for ( n = 0; n < count; n++ ) {
				AIPadawan_Get( n, line, sizeof( line ) );
				if ( !Q_stricmp( Info_ValueForKey( line, "n" ), name ) ) {
					named = qfalse;
				}
			}
		}
		if ( !named ) {
			AIPadawan_NewName( name, sizeof( name ) );
		}
		trap_Cvar_Set( "name", name );
		trap_Cvar_Set( "ui_Name", name );
		AIPadawan_NewId( id, sizeof( id ) );
		trap_Cvar_Set( "ui_ai_padawanBlend", va( "%s:100", who ) );		// it copies one person
		AIPadawan_Line( id, line, sizeof( line ) );
		Q_strcat( line, sizeof( line ), va( "\\who\\%s", who ) );
		trap_Cvar_Set( va( "ui_ai_padawan%i", count ), line );
		AIPadawan_Use( count );
		AIPadawan_Count();
		AIPadawan_Status( !Q_stricmp( look, "list" ) ? "Pick its character from the list." : "" );
		if ( add ) {				// its own network at once: a copy of the one Starts From chose (the base one: "")
			char start[AI_PADAWAN_SIZE];

			trap_Cvar_VariableStringBuffer( va( "ui_ai_padawanStart%i", (int)trap_Cvar_VariableValue( "ui_ai_padawanAddStart" ) ), start, sizeof( start ) );
			Q_strncpyz( start, Info_ValueForKey( start, "net" ), sizeof( start ) );
			trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan_own %s new %s\n", id, strchr( start, ';' ) || strchr( start, '"' ) ? "" : start ) );
		} else {
			trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan_own %s new\n", id ) );	// its own network: the base one's copy, at once
		}
		if ( !Q_stricmp( look, "make" ) ) {
			Menus_OpenByName( "cc_creator" );	// its looks made in the creator
		} else if ( !named ) {
			Menus_OpenByName( "edit_name" );	// (an AI Padawan is told from the others by its name: the new one's, at once)
		}
	} else if ( !Q_stricmp( what, "askDelete" ) ) {
		if ( count && aiPadawanSession && aiPadawanCurrent >= 0 && aiPadawanCurrent < count ) {
			trap_Cvar_VariableStringBuffer( "name", name, sizeof( name ) );
			trap_Cvar_Set( "ui_ai_padawanName", name );
			Menus_OpenByName( "ai_padawan_delete" );
		}
	} else if ( !Q_stricmp( what, "delete" ) ) {
		if ( !count || !aiPadawanSession || aiPadawanCurrent < 0 || aiPadawanCurrent >= count ) {
			return;
		}
		// the engine deletes it: its line, and its networks to the Recycle Bin (not while it trains)
		AIPadawan_Get( aiPadawanCurrent, line, sizeof( line ) );
		Q_strncpyz( id, Info_ValueForKey( line, "id" ), sizeof( id ) );
		if ( !id[0] || strchr( id, ';' ) || strchr( id, '"' ) ) {
			return;
		}
		trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan_own %s delete\n", id ) );
		if ( AIPadawan_Count() == count ) {
			AIPadawan_Status( "It trains now: STOP it on its page first." );
			return;
		}
		count = AIPadawan_Count();
		if ( !count ) {
			trap_Cvar_Set( "ui_ai_padawan", "0" );
			trap_Cvar_Set( "ui_cc_custom", "0" );
			AIPadawan_End( qfalse );
		} else {
			AIPadawan_Use( aiPadawanCurrent > 0 ? aiPadawanCurrent - 1 : 0 );
		}
		AIPadawan_Status( "" );
	} else if ( !Q_stricmp( what, "style" ) ) {
		if ( count && aiPadawanSession ) {			// another blend for the one shown (the engine draws it)
			trap_Cmd_ExecuteText( EXEC_NOW, "ai_padawan_players blend new\n" );
			AIPadawan_Save();
		}
	} else if ( !Q_stricmp( what, "spawn" ) ) {
		if ( !AIPadawan_ForServer( line, sizeof( line ), name, sizeof( name ), id, sizeof( id ) ) || !AIPadawan_InGame() ) {
			return;
		}
		trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan spawn \"%s\"\n", line ) );
		AIPadawan_Status( va( "%s" S_COLOR_WHITE " was asked into the game.", name ) );
	} else if ( !Q_stricmp( what, "remove" ) ) {
		if ( !AIPadawan_ForServer( line, sizeof( line ), name, sizeof( name ), id, sizeof( id ) ) || !AIPadawan_InGame() ) {
			return;
		}
		trap_Cmd_ExecuteText( EXEC_NOW, va( "ai_padawan remove %s\n", id ) );
		AIPadawan_Status( va( "%s" S_COLOR_WHITE " was asked to leave.", name ) );
	}
}
