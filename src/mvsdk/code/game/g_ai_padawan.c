/*
===========================================================================
AI Padawans: bots that players bring with them

A player keeps a list of characters of their own in the menus (ui_ai_padawans.c) and has one join
the game they are in. The server needs no file for it: what the character is travels with the command, as a
line of keys and values, and the bot is made from it as one of bots.txt is.

  n   name            m   model            c1  color1            c2  color2
  s   skill, 1 to 5   id  what its owner's list calls it (letters and digits)
  b   its blend: the players whose style it plays in, with weights ("me:60,s3:25,s9:15"; the
      engine's sv_ai_padawan.cpp), kept in its userinfo as ai_padawan_blend
  net the network that plays it, of the server's (its networks folder; letters, digits, _ and -),
      kept in its userinfo as ai_padawan_net; none: the server's sv_ai_padawanNet

  ai_padawan spawn "<line>" [team]   a player's command: that character joins
  ai_padawan remove [id]             their characters leave (one of them, or all)
  ai_padawan_add "<line>" [team]     the same for the server's console; nobody's, so it stays

  g_ai_padawans 0                    nobody may
  g_ai_padawans 1                    the player whose computer runs the game (the default)
  g_ai_padawans 2                    every player
  g_ai_padawansPerPlayer             how many of one player's can be in the game at once (4)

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
#define AI_PADAWAN_BLEND		160
#define AI_PADAWAN_NET			64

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

// a blend keeps only what a blend is made of: letters, digits, ':', ',', '.' and '-' (no player's style)
static void AIPadawan_CleanBlend( char *blend ) {
	char	*out = blend;
	char	*in;

	for ( in = blend; *in; in++ ) {
		if ( ( *in >= 'a' && *in <= 'z' ) || ( *in >= 'A' && *in <= 'Z' ) || ( *in >= '0' && *in <= '9' )
			|| *in == ':' || *in == ',' || *in == '.' || *in == '-' ) {
			*out++ = *in;
		}
	}
	*out = 0;
}

/*
The character of a line joins. owner: the player it is for, NULL for the server's console.
*/
static void AIPadawan_Spawn( gentity_t *owner, const char *line, const char *team ) {
	char	name[MAX_NETNAME * 2], model[MAX_QPATH * 2], c1[32], c2[32], id[AI_PADAWAN_ID], other[AI_PADAWAN_ID];
	char	botinfo[MAX_INFO_STRING], extra[128 + AI_PADAWAN_BLEND + AI_PADAWAN_NET], blend[AI_PADAWAN_BLEND];
	char	net[AI_PADAWAN_NET];
	int		ownerNum = owner ? (int)( owner - g_entities ) : -1;
	int		i, who, count = 0;
	float	skill;

	if ( !trap_Cvar_VariableIntegerValue( "bot_enable" ) ) {
		AIPadawan_Say( owner, "Bots are off on this server (bot_enable)." );
		return;
	}
	if ( strlen( line ) >= AI_PADAWAN_LINE || line[0] != '\\' || !Info_Validate( line ) ) {
		AIPadawan_Say( owner, "That is not an AI Padawan." );
		return;
	}
	AIPadawan_Value( line, "n", name, sizeof( name ) );
	AIPadawan_Value( line, "m", model, sizeof( model ) );
	AIPadawan_Value( line, "c1", c1, sizeof( c1 ) );
	AIPadawan_Value( line, "c2", c2, sizeof( c2 ) );
	AIPadawan_Value( line, "id", id, sizeof( id ) );
	AIPadawan_CleanId( id );
	AIPadawan_Value( line, "b", blend, sizeof( blend ) );
	AIPadawan_CleanBlend( blend );
	AIPadawan_Value( line, "net", net, sizeof( net ) );
	AIPadawan_CleanNet( net );
	skill = atof( Info_ValueForKey( line, "s" ) );
	if ( skill < 1 || skill > 5 ) {
		skill = 4;
	}
	if ( !name[0] || !id[0] ) {
		AIPadawan_Say( owner, "An AI Padawan needs a name." );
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
		AIPadawan_Say( owner, va( "No more than %i of your AI Padawans can be in this game at once.", g_ai_padawansPerPlayer.integer ) );
		return;
	}

	botinfo[0] = 0;
	Info_SetValueForKey( botinfo, "name", name );
	Info_SetValueForKey( botinfo, "model", model[0] ? model : "kyle/default" );
	Info_SetValueForKey( botinfo, "color1", c1[0] ? c1 : "4" );
	Info_SetValueForKey( botinfo, "color2", c2[0] ? c2 : "4" );
	Info_SetValueForKey( botinfo, "personality", AI_PADAWAN_PERSONALITY );
	Com_sprintf( extra, sizeof( extra ), "\\ai_padawan\\%s\\ai_padawan_owner\\%i%s%s%s%s", id, ownerNum,
		blend[0] ? "\\ai_padawan_blend\\" : "", blend, net[0] ? "\\ai_padawan_net\\" : "", net );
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
		if ( !AIPadawan_Allowed( ent ) ) {
			AIPadawan_Say( ent, g_ai_padawans.integer ? "Only the player who hosts this game can bring AI Padawans into it."
				: "This server does not let players bring AI Padawans." );
			return;
		}
		trap_Argv( 2, line, sizeof( line ) );
		trap_Argv( 3, team, sizeof( team ) );
		AIPadawan_Spawn( ent, line, team );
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
	AIPadawan_Remove( clientNum, NULL );
}
