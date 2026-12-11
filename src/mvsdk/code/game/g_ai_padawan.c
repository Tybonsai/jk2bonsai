/*
===========================================================================
AI Padawans: bots that players bring with them

A player keeps a list of characters of their own in the menus (ui_ai_padawans.c) and has one join
the game they are in. The server needs no file for it: what the character is travels with the command, as a
line of keys and values, and the bot is made from it as one of bots.txt is.

  n   name            m   model            c1  color1            c2  color2
  s   skill, 1 to 5   id  what its owner's list calls it (letters and digits)
  net the network that plays it, of the server's (its networks folder; letters, digits, _ and -),
      kept in its userinfo as ai_padawan_net; none: the server's sv_ai_padawanNet
  iv  its owner's tuning of its intent model (a padawan of version 4): "<threat>,<habits>,<hold>,<release>",
      kept in its userinfo as ai_padawan_iv (server/sv_ai_padawan.cpp; qcommon/ai_padawan_intent.h)

  ai_padawan spawn "<line>" [team]   a player's command: that character joins
  ai_padawan remove [id]             their characters leave (one of them, or all)
  ai_padawan_add "<line>" [team]     the same for the server's console; nobody's, so it stays

  g_ai_padawans 0                    nobody may
  g_ai_padawans 1                    the player whose computer runs the game (the default)
  g_ai_padawans 2                    every player
  g_ai_padawans 3                    every player, their own public ones only (the project's free-for-all
                                     server): the line carries a pass from the registry ("pass", which the
                                     game asks for its owner's key), and the server's helper (registry/
                                     ffaserver.py) redeems it, downloads the padawan's network and lets it join:
  ai_padawan_wanted                  (console) the spawns waiting: "want <client> <pass> <id>" a line
  ai_padawan_add_for <client> <pass> "<line>"   (console) a waiting spawn joins, as that player's
  ai_padawan_refused <client> <pass> <why>      (console) ... or is refused, and the player told why
  g_ai_padawansPerPlayer             how many of one player's can be in the game at once (4); in the
                                     serverinfo, so the menus grey SPAWN when a player has as many in

A character is a bot to the server and to every client: it fights as the bots do, and takes a
player's place. It is told from the others by two keys of its userinfo, ai_padawan (its id) and
ai_padawan_owner (its owner's client number, -1 the server's), which stay with it over a restart of
the map. When its owner leaves, it leaves too.
===========================================================================
*/
#include "g_local.h"

#define AI_PADAWAN_LINE		512
#define AI_PADAWAN_ID			16
#define AI_PADAWAN_PERSONALITY	"botfiles/default.jkb"
#define AI_PADAWAN_NET			64
#define AI_PADAWAN_FORCE		32
// the Force powers of one that has none of its own (a line from before it had them): JK2's own default for a
// player, a light side Jedi Master with Jump, Push, Pull, Speed and the saber powers
#define AI_PADAWAN_FORCE_DEFAULT	"7-1-032330000000001333"
#define AI_PADAWAN_PASS			33

char *ConcatArgs( int start );		// (g_cmds.c)

// g_ai_padawans 3: a spawn a player asked for, until the server's helper lets it join or refuses it
#define AI_PADAWAN_WAIT_MSEC	60000		// a spawn the helper has not answered for this long is given up
static struct {
	char	pass[AI_PADAWAN_PASS];
	char	id[AI_PADAWAN_ID];
	char	name[MAX_NETNAME];
	int		since;						// (level.time it was asked for)
} aipWanted[MAX_CLIENTS];

// one of the line's values, at most that long
static void AIPadawan_Value( const char *line, const char *key, char *out, int size ) {
	Q_strncpyz( out, Info_ValueForKey( line, key ), size );
}

// letters and digits only: an id is part of a userinfo and of console commands
// a network's name: letters, digits, '_' and '-' (a file of the server's networks folder)
static void AIPadawan_CleanNet( char *net ) {
	char	*out = net;
	char	*in;

	for ( in = net; *in; in++ ) {
		if ( ( *in >= 'a' && *in <= 'z' ) || ( *in >= 'A' && *in <= 'Z' ) || ( *in >= '0' && *in <= '9' ) || *in == '_' || *in == '-' ) {
			*out++ = *in;
		}
	}
	*out = 0;
}

/*
Whether s is Force powers as a player's forcepowers has them: "<rank>-<side>-" and a level 0-3 for each power.
*/
qboolean AIPadawan_ForceString( const char *s ) {
	int		i, dashes = 0, digits = 0;

	for ( i = 0; s[i]; i++ ) {
		if ( s[i] == '-' ) {
			if ( !digits || ++dashes > 2 ) {
				return qfalse;
			}
			digits = 0;
		} else if ( s[i] >= '0' && s[i] <= '9' ) {
			if ( dashes == 1 && ( digits || ( s[i] != '1' && s[i] != '2' ) ) ) {
				return qfalse;					// (the side: 1 light, 2 dark)
			}
			if ( dashes == 2 && s[i] > '3' ) {
				return qfalse;
			}
			digits++;
		} else {
			return qfalse;
		}
	}
	return (qboolean)( dashes == 2 && digits == NUM_FORCE_POWERS && i < AI_PADAWAN_FORCE );
}

static void AIPadawan_CleanId( char *id ) {
	char	*out = id;
	char	*in;

	for ( in = id; *in; in++ ) {
		if ( ( *in >= 'a' && *in <= 'z' ) || ( *in >= 'A' && *in <= 'Z' ) || ( *in >= '0' && *in <= '9' ) ) {
			*out++ = *in;
		}
	}
	*out = 0;
}

// is this client a character, and whose (-1: the server's)? Its id in id, if wanted.
static qboolean AIPadawan_Is( int clientNum, int *owner, char *id, int idSize ) {
	char	userinfo[MAX_INFO_STRING];
	char	*value;

	if ( clientNum < 0 || clientNum >= level.maxclients || level.clients[clientNum].pers.connected == CON_DISCONNECTED
		|| !( g_entities[clientNum].r.svFlags & SVF_BOT ) ) {
		return qfalse;
	}
	trap_GetUserinfo( clientNum, userinfo, sizeof( userinfo ) );
	value = Info_ValueForKey( userinfo, "ai_padawan" );
	if ( !value[0] ) {
		return qfalse;
	}
	if ( id ) {
		Q_strncpyz( id, value, idSize );
	}
	if ( owner ) {
		*owner = atoi( Info_ValueForKey( userinfo, "ai_padawan_owner" ) );
	}
	return qtrue;
}

/*
Does a network play this bot? The server does that itself (the engine's sv_ai_padawan.cpp): with a
network loaded it answers the bot code's input for an AI Padawan with the network's. The bot code
then decides nothing for it (ai_main.c). A server without that answers nothing, and the setting
is not there: the bot code plays every bot.
*/
qboolean AIPadawan_NetDriven( int clientNum ) {
	if ( !trap_Cvar_VariableIntegerValue( "sv_ai_padawanNetLoaded" ) ) {
		return qfalse;
	}
	return AIPadawan_Is( clientNum, NULL, NULL, 0 );
}

static void AIPadawan_Say( gentity_t *to, const char *text ) {
	if ( to ) {
		trap_SendServerCommand( to - g_entities, va( "print \"%s\n\"", text ) );
	} else {
		G_Printf( "%s\n", text );
	}
}

// the padawan a player's spawn is for, while it is looked at: a refusal names it to their game (aip_refused), whose
// AI Padawans Overview says why at the padawan (client/cl_ai_padawan_train.cpp)
static char aipRefusing[AI_PADAWAN_ID];

static void AIPadawan_Refuse( gentity_t *to, const char *text ) {
	char	why[256];
	int		i;

	AIPadawan_Say( to, text );
	if ( !to || !aipRefusing[0] ) {
		return;
	}
	Q_strncpyz( why, text, sizeof( why ) );
	for ( i = 0; why[i]; i++ ) {
		if ( why[i] == '"' || why[i] == '\n' ) {
			why[i] = '\'';
		}
	}
	trap_SendServerCommand( to - g_entities, va( "aip_refused %s \"%s\"", aipRefusing, why ) );
}

/*
The character of a line joins. owner: the player it is for, NULL for the server's console.
*/
static void AIPadawan_Spawn( gentity_t *owner, const char *line, const char *team ) {
	char	name[MAX_NETNAME * 2], model[MAX_QPATH * 2], c1[32], c2[32], id[AI_PADAWAN_ID], other[AI_PADAWAN_ID];
	char	botinfo[MAX_INFO_STRING], extra[MAX_INFO_STRING / 4];
	char	net[AI_PADAWAN_NET], fp[AI_PADAWAN_FORCE];
	int		ownerNum = owner ? (int)( owner - g_entities ) : -1;
	int		i, who, count = 0;
	float	skill;

	if ( !trap_Cvar_VariableIntegerValue( "bot_enable" ) ) {
		AIPadawan_Refuse( owner, "Bots are off on this server (bot_enable)." );
		return;
	}
	if ( strlen( line ) >= AI_PADAWAN_LINE || line[0] != '\\' || !Info_Validate( line ) ) {
		AIPadawan_Refuse( owner, "That is not an AI Padawan." );
		return;
	}
	AIPadawan_Value( line, "n", name, sizeof( name ) );
	AIPadawan_Value( line, "m", model, sizeof( model ) );
	AIPadawan_Value( line, "c1", c1, sizeof( c1 ) );
	AIPadawan_Value( line, "c2", c2, sizeof( c2 ) );
	AIPadawan_Value( line, "id", id, sizeof( id ) );
	AIPadawan_CleanId( id );
	AIPadawan_Value( line, "net", net, sizeof( net ) );
	AIPadawan_CleanNet( net );
	AIPadawan_Value( line, "fp", fp, sizeof( fp ) );
	if ( !AIPadawan_ForceString( fp ) ) {
		Q_strncpyz( fp, AI_PADAWAN_FORCE_DEFAULT, sizeof( fp ) );
	}
	skill = atof( Info_ValueForKey( line, "s" ) );
	if ( skill < 1 || skill > 5 ) {
		skill = 4;
	}
	if ( !name[0] || !id[0] ) {
		AIPadawan_Refuse( owner, "An AI Padawan needs a name." );
		return;
	}
	for ( i = 0; i < level.maxclients; i++ ) {
		if ( AIPadawan_Is( i, &who, other, sizeof( other ) ) && who == ownerNum ) {
			if ( !Q_stricmp( other, id ) ) {
				AIPadawan_Say( owner, va( "%s" S_COLOR_WHITE " is in the game already.", name ) );
				return;
			}
			count++;
		}
	}
	if ( owner && count >= g_ai_padawansPerPlayer.integer ) {
		AIPadawan_Refuse( owner, va( "No more than %i of your AI Padawans can be in this game at once.", g_ai_padawansPerPlayer.integer ) );
		return;
	}

	botinfo[0] = 0;
	Info_SetValueForKey( botinfo, "name", name );
	Info_SetValueForKey( botinfo, "model", model[0] ? model : "kyle/default" );
	Info_SetValueForKey( botinfo, "color1", c1[0] ? c1 : "4" );
	Info_SetValueForKey( botinfo, "color2", c2[0] ? c2 : "4" );
	Info_SetValueForKey( botinfo, "personality", AI_PADAWAN_PERSONALITY );
	// its own Force powers (side, rank and levels), as a player's forcepowers: the game reads them for it
	// (w_force.c WP_InitForcePowers), and the server's Force Rules and rank apply to them as to a player's
	Com_sprintf( extra, sizeof( extra ), "\\ai_padawan\\%s\\ai_padawan_owner\\%i\\forcepowers\\%s%s%s", id, ownerNum, fp,
		net[0] ? "\\ai_padawan_net\\" : "", net );
	{
		char iv[32];											// its intent model's tuning (iv): digits, commas, "-"
		int  k;

		AIPadawan_Value( line, "iv", iv, sizeof( iv ) );
		for ( k = 0; iv[k] && ( ( iv[k] >= '0' && iv[k] <= '9' ) || iv[k] == ',' || iv[k] == '-' ); k++ ) {
		}
		if ( iv[0] && !iv[k] ) {
			Q_strcat( extra, sizeof( extra ), va( "\\ai_padawan_iv\\%s", iv ) );
		}
	}
	{
		char hilt[4];											// its lightsaber's hilt (sh, 1-3; 0 JK2's first): saberhilt

		AIPadawan_Value( line, "sh", hilt, sizeof( hilt ) );
		if ( hilt[0] >= '1' && hilt[0] <= '3' && !hilt[1] ) {
			Q_strcat( extra, sizeof( extra ), va( "\\saberhilt\\%s", hilt ) );
		}
	}
	if ( G_AddBotFromInfo( botinfo, skill, team, 0, NULL, extra ) < 0 ) {
		return;
	}
	// in a game that is under way, a client that runs on the server's computer loads the newcomer now
	if ( level.time - level.startTime > 1000 && trap_Cvar_VariableIntegerValue( "cl_running" ) ) {
		trap_SendServerCommand( -1, "loaddefered\n" );
	}
}

/*
The characters of an owner leave: the one of that id, or all of them where id is NULL or empty.
Returns how many left.
*/
static int AIPadawan_Remove( int ownerNum, const char *id ) {
	char	other[AI_PADAWAN_ID];
	int		i, who, count = 0;

	for ( i = 0; i < level.maxclients; i++ ) {
		if ( !AIPadawan_Is( i, &who, other, sizeof( other ) ) || who != ownerNum ) {
			continue;
		}
		if ( id && id[0] && Q_stricmp( other, id ) ) {
			continue;
		}
		trap_DropClient( i, G_GetStripEdString( "SVINGAME", "WAS_KICKED" ) );
		count++;
	}
	return count;
}

// a pass from the registry: 32 hexadecimal digits
static qboolean AIPadawan_IsPass( const char *pass ) {
	int i;

	for ( i = 0; i < 32; i++ ) {
		if ( !( ( pass[i] >= '0' && pass[i] <= '9' ) || ( pass[i] >= 'a' && pass[i] <= 'f' ) ) ) {
			return qfalse;
		}
	}
	return (qboolean)( pass[32] == 0 );
}

// how many of a player's characters are in the game
static int AIPadawan_Count( int ownerNum ) {
	int i, who, count = 0;

	for ( i = 0; i < level.maxclients; i++ ) {
		if ( AIPadawan_Is( i, &who, NULL, 0 ) && who == ownerNum ) {
			count++;
		}
	}
	return count;
}

/*
g_ai_padawans 3: a player's spawn waits for the server's helper, which asks the registry whose the pass's padawan
is (only its owner gets a pass) and brings its newest network. The character joins with the registry's name and
looks, and the line's id (the owner's own list knows it by that).
*/
static void AIPadawan_Want( gentity_t *ent, const char *line ) {
	int		num = ent - g_entities;
	char	pass[64], id[AI_PADAWAN_ID], name[MAX_NETNAME];

	if ( strlen( line ) >= AI_PADAWAN_LINE || line[0] != '\\' || !Info_Validate( line ) ) {
		AIPadawan_Say( ent, "That is not an AI Padawan." );
		return;
	}
	AIPadawan_Value( line, "pass", pass, sizeof( pass ) );
	AIPadawan_Value( line, "id", id, sizeof( id ) );
	AIPadawan_CleanId( id );
	AIPadawan_Value( line, "n", name, sizeof( name ) );
	if ( !AIPadawan_IsPass( pass ) || !id[0] ) {
		AIPadawan_Refuse( ent, "Only your own public AI Padawans can join this server: share it first (SHARE, on its page)." );
		return;
	}
	// (one on its way counts: a second wish would take its place while the helper brings the first)
	if ( aipWanted[num].pass[0] && level.time - aipWanted[num].since >= 0 && level.time - aipWanted[num].since < AI_PADAWAN_WAIT_MSEC ) {
		AIPadawan_Refuse( ent, va( "%s" S_COLOR_WHITE " is still on its way: wait for it.", aipWanted[num].name[0] ? aipWanted[num].name : "Your AI Padawan" ) );
		return;
	}
	if ( AIPadawan_Count( num ) >= g_ai_padawansPerPlayer.integer ) {
		AIPadawan_Refuse( ent, va( "No more than %i of your AI Padawans can be in this game at once.", g_ai_padawansPerPlayer.integer ) );
		return;
	}
	aipWanted[num].since = level.time;
	Q_strncpyz( aipWanted[num].pass, pass, sizeof( aipWanted[num].pass ) );
	Q_strncpyz( aipWanted[num].id, id, sizeof( aipWanted[num].id ) );
	Q_strncpyz( aipWanted[num].name, name, sizeof( aipWanted[num].name ) );
	AIPadawan_Say( ent, va( "%s" S_COLOR_WHITE " is on its way: the server is bringing its network from the registry.", name[0] ? name : "Your AI Padawan" ) );
}

// may this player bring characters?
static qboolean AIPadawan_Allowed( gentity_t *ent ) {
	if ( g_ai_padawans.integer >= 2 ) {
		return qtrue;
	}
	return (qboolean)( g_ai_padawans.integer == 1 && ent->client->pers.localClient );
}

/*
===============
Cmd_AIPadawan_f

A player's "ai_padawan spawn <line> [team]" and "ai_padawan remove [id]".
===============
*/
void Cmd_AIPadawan_f( gentity_t *ent ) {
	char	what[32], line[AI_PADAWAN_LINE], team[32], id[AI_PADAWAN_ID];

	trap_Argv( 1, what, sizeof( what ) );
	if ( !Q_stricmp( what, "spawn" ) ) {
		trap_Argv( 2, line, sizeof( line ) );
		trap_Argv( 3, team, sizeof( team ) );
		Q_strncpyz( aipRefusing, strlen( line ) < AI_PADAWAN_LINE ? Info_ValueForKey( line, "id" ) : "", sizeof( aipRefusing ) );
		AIPadawan_CleanId( aipRefusing );
		if ( !AIPadawan_Allowed( ent ) ) {
			AIPadawan_Refuse( ent, g_ai_padawans.integer ? "Only the player who hosts this game can bring AI Padawans into it."
				: "This server does not let players bring AI Padawans." );
		} else if ( g_ai_padawans.integer == 3 ) {
			AIPadawan_Want( ent, line );
		} else {
			AIPadawan_Spawn( ent, line, team );
		}
		aipRefusing[0] = 0;
	} else if ( !Q_stricmp( what, "remove" ) ) {
		trap_Argv( 2, id, sizeof( id ) );
		AIPadawan_CleanId( id );
		if ( !AIPadawan_Remove( ent - g_entities, id ) ) {
			AIPadawan_Say( ent, id[0] ? "That AI Padawan of yours is not in the game." : "None of your AI Padawans is in the game." );
		}
	} else {
		AIPadawan_Say( ent, "usage: ai_padawan spawn <padawan> [team], ai_padawan remove [id]" );
	}
}

/*
===============
Svcmd_AIPadawanAdd_f

The server console's "ai_padawan_add <line> [team]".
===============
*/
void Svcmd_AIPadawanAdd_f( void ) {
	char	line[AI_PADAWAN_LINE], team[32];

	trap_Argv( 1, line, sizeof( line ) );
	trap_Argv( 2, team, sizeof( team ) );
	if ( !line[0] ) {
		G_Printf( "usage: ai_padawan_add \"\\n\\<name>\\m\\<model>\\c1\\<color1>\\c2\\<color2>\\s\\<skill 1-5>\\id\\<id>\" [team]\n" );
		return;
	}
	AIPadawan_Spawn( NULL, line, team );
}

/*
===============
G_AIPadawan_OwnerLeft

A player has left: their characters leave with them.
===============
*/
void G_AIPadawan_OwnerLeft( int clientNum ) {
	if ( g_entities[clientNum].r.svFlags & SVF_BOT ) {
		return;
	}
	if ( clientNum >= 0 && clientNum < MAX_CLIENTS ) {
		aipWanted[clientNum].pass[0] = 0;
	}
	AIPadawan_Remove( clientNum, NULL );
}

/*
===============
Svcmd_AIPadawanWanted_f, Svcmd_AIPadawanAddFor_f, Svcmd_AIPadawanRefused_f

The server's helper (g_ai_padawans 3): the spawns waiting; one of them joins as its player's; or is refused.
===============
*/
void Svcmd_AIPadawanWanted_f( void ) {
	int i;

	for ( i = 0; i < level.maxclients && i < MAX_CLIENTS; i++ ) {
		if ( aipWanted[i].pass[0] && level.clients[i].pers.connected == CON_CONNECTED ) {
			G_Printf( "want %i %s %s\n", i, aipWanted[i].pass, aipWanted[i].id );
		} else {
			aipWanted[i].pass[0] = 0;
		}
	}
}

// the waiting spawn of a client, if the pass is its own (the client may have left and another come)
static gentity_t *AIPadawan_Waiting( int *num, char *pass, int passSize ) {
	char arg[16];

	trap_Argv( 1, arg, sizeof( arg ) );
	trap_Argv( 2, pass, passSize );
	*num = atoi( arg );
	if ( *num < 0 || *num >= level.maxclients || *num >= MAX_CLIENTS || !aipWanted[*num].pass[0]
		|| strcmp( aipWanted[*num].pass, pass ) || level.clients[*num].pers.connected != CON_CONNECTED ) {
		G_Printf( "no such spawn waits\n" );
		return NULL;
	}
	return &g_entities[*num];
}

void Svcmd_AIPadawanAddFor_f( void ) {
	char		pass[64], line[AI_PADAWAN_LINE];
	int			num;
	gentity_t	*ent = AIPadawan_Waiting( &num, pass, sizeof( pass ) );

	if ( !ent ) {
		return;
	}
	trap_Argv( 3, line, sizeof( line ) );
	if ( strlen( line ) < AI_PADAWAN_LINE - 32 && Info_Validate( line ) ) {
		Info_SetValueForKey( line, "id", aipWanted[num].id );		// (its owner's list knows it by that)
	}
	aipWanted[num].pass[0] = 0;
	AIPadawan_Spawn( ent, line, "" );
	G_Printf( "added for %i\n", num );
}

void Svcmd_AIPadawanRefused_f( void ) {
	char		pass[64];
	int			num;
	gentity_t	*ent = AIPadawan_Waiting( &num, pass, sizeof( pass ) );

	if ( !ent ) {
		return;
	}
	Q_strncpyz( aipRefusing, aipWanted[num].id, sizeof( aipRefusing ) );
	AIPadawan_Refuse( ent, va( "%s" S_COLOR_WHITE " cannot join: %s", aipWanted[num].name[0] ? aipWanted[num].name : "Your AI Padawan",
		ConcatArgs( 3 ) ) );
	aipRefusing[0] = 0;
	aipWanted[num].pass[0] = 0;
}
