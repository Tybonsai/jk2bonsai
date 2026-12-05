/*
===========================================================================
The kill tracker

For the player at this PC: the kills, deaths and duels against every other player met, kept by the
other player's name from one session to the next (base/killtracker.dat in the home folder).

It reads only what every server sends every client: the obituary event (who was killed and by
whom, a free-standing event entity of the snapshot) and the player's own duel state. So it works
whatever game code the server and this client run. Bots are left out (cl_killTrackerBots counts
them too, for trying it out against bots).

  cl_killTracker		the setting: 1 keeps the records
  killtracker			the records, in the console
  killtracker reset		forget every record

The menus and the game code ask for the records with CL_KillTracker_Get (a system call of each:
cl_ui.cpp, cl_cgame.cpp).
===========================================================================
*/
#include "client.h"
#include <time.h>

#define KT_FILE			BASEGAME "/killtracker.dat"
#define KT_MAX			2048		// records kept: past that the one unchanged for longest goes
#define KT_NAME			64
#define KT_SAVE_AFTER	15000		// a change is on the disk this many msec later at most
#define KT_DUEL_WINDOW	400			// a kill this soon after a private duel was seen on ends that duel

typedef struct {
	char	name[KT_NAME];			// as it was last seen, colours and all
	char	key[KT_NAME];			// without colours: what the record goes by
	int		kills, deaths, won, lost;
	int		last;					// when it last changed: minutes since 1970
} ktRecord_t;

typedef struct {
	char	key[KT_NAME];			// who had this client number when its counts began
	int		kills, deaths;
} ktSlot_t;

static cvar_t		*cl_killTracker;
static cvar_t		*cl_killTrackerBots;

static ktRecord_t	ktRecords[KT_MAX];
static int			ktCount;
static qboolean		ktLoaded;
static int			ktDirtySince;					// cls.realtime of the first change not on the disk yet (0: none)

static int			ktEventSeen[MAX_GENTITIES];		// the server time an event entity was last in a snapshot
static struct {
	int		levelStart;								// the match the counts below are of
	int		kills, deaths;
	ktSlot_t slots[MAX_CLIENTS];
	int		duelWith, duelTime;						// the private duel last seen on: against whom, and when
} ktMatch;

/*
===========================================================================
The records
===========================================================================
*/

// a name without its colour codes and without spaces around it
static void KT_Key( const char *name, char *key, int size ) {
	int len = 0;

	while ( *name == ' ' ) {
		name++;
	}
	while ( *name && len < size - 1 ) {
		if ( Q_IsColorString( name ) ) {
			name += 2;
			continue;
		}
		if ( (unsigned char)*name >= 0x20 && *name != 0x7f && *name != '"' ) {
			key[len++] = *name;
		}
		name++;
	}
	while ( len > 0 && key[len - 1] == ' ' ) {
		len--;
	}
	key[len] = 0;
}

// a name as it is kept: nothing a line of the file could not hold
static void KT_Name( const char *name, char *out, int size ) {
	int len = 0;

	for ( ; *name && len < size - 1; name++ ) {
		if ( (unsigned char)*name >= 0x20 && *name != 0x7f && *name != '"' && *name != ';' && *name != '\\' ) {
			out[len++] = *name;
		}
	}
	out[len] = 0;
}

static ktRecord_t *KT_Find( const char *key ) {
	int i;

	for ( i = 0; i < ktCount; i++ ) {
		if ( !Q_stricmp( ktRecords[i].key, key ) ) {
			return &ktRecords[i];
		}
	}
	return NULL;
}

static ktRecord_t *KT_Add( const char *key ) {
	ktRecord_t *r;

	if ( ktCount >= KT_MAX ) {
		int i, oldest = 0;

		for ( i = 1; i < ktCount; i++ ) {
			if ( ktRecords[i].last < ktRecords[oldest].last ) {
				oldest = i;
			}
		}
		ktRecords[oldest] = ktRecords[--ktCount];
	}
	r = &ktRecords[ktCount++];
	Com_Memset( r, 0, sizeof( *r ) );
	Q_strncpyz( r->key, key, sizeof( r->key ) );
	Q_strncpyz( r->name, key, sizeof( r->name ) );
	return r;
}

static void KT_Load( void ) {
	fileHandle_t	f = 0;
	char			*buf, *line, *end;
	int				len;

	if ( ktLoaded ) {
		return;
	}
	ktLoaded = qtrue;
	ktCount = 0;
	if ( !FS_SV_FileExists( KT_FILE ) ) {
		return;
	}
	len = FS_SV_FOpenFileRead( KT_FILE, &f );
	if ( !f || len <= 0 ) {
		if ( f ) {
			FS_FCloseFile( f );
		}
		return;
	}
	buf = (char *)Z_Malloc( len + 1, TAG_TEMP_WORKSPACE, qfalse );
	FS_Read( buf, len, f );
	FS_FCloseFile( f );
	buf[len] = 0;

	// a line: <kills> <deaths> <duels won> <duels lost> <last change> "<name>"
	for ( line = buf; *line; line = end ) {
		ktRecord_t	r;
		char		*open, *close, key[KT_NAME];

		end = strchr( line, '\n' );
		if ( end ) {
			*end++ = 0;
		} else {
			end = line + strlen( line );
		}
		open = strchr( line, '"' );
		close = strrchr( line, '"' );
		if ( !open || close == open ) {
			continue;
		}
		*close = 0;
		Com_Memset( &r, 0, sizeof( r ) );
		if ( sscanf( line, "%d %d %d %d %d", &r.kills, &r.deaths, &r.won, &r.lost, &r.last ) != 5 ) {
			continue;
		}
		KT_Key( open + 1, key, sizeof( key ) );
		if ( !key[0] || KT_Find( key ) || ktCount >= KT_MAX ) {
			continue;
		}
		KT_Name( open + 1, r.name, sizeof( r.name ) );
		Q_strncpyz( r.key, key, sizeof( r.key ) );
		ktRecords[ktCount++] = r;
	}
	Z_Free( buf );
}

static void KT_Save( void ) {
	fileHandle_t	f;
	int				i;

	ktDirtySince = 0;
	if ( !ktLoaded ) {
		return;
	}
	f = FS_SV_FOpenFileWrite( KT_FILE );
	if ( !f ) {
		Com_Printf( "Kill tracker: could not write %s\n", KT_FILE );
		return;
	}
	FS_Printf( f, "// the kill tracker's records: kills, deaths, duels won, duels lost, last change, name\n" );
	for ( i = 0; i < ktCount; i++ ) {
		const ktRecord_t *r = &ktRecords[i];

		FS_Printf( f, "%d %d %d %d %d \"%s\"\n", r->kills, r->deaths, r->won, r->lost, r->last, r->name );
	}
	FS_FCloseFile( f );
}

static void KT_Changed( void ) {
	if ( !ktDirtySince ) {
		ktDirtySince = cls.realtime ? cls.realtime : 1;
	}
}

/*
===========================================================================
What happens in a match
===========================================================================
*/
static const char *KT_ConfigString( int index ) {
	return cl.gameState.stringData + cl.gameState.stringOffsets[index];
}

// the player with a client number: the name and the key. qfalse when there is none to keep a
// record of (nobody there, or a bot)
static qboolean KT_Client( int client, char *name, char *key ) {
	const char *cs;

	if ( client < 0 || client >= MAX_CLIENTS ) {
		return qfalse;
	}
	cs = KT_ConfigString( CS_PLAYERS + client );
	if ( !cs[0] ) {
		return qfalse;
	}
	if ( Info_ValueForKey( cs, "skill" )[0] && !cl_killTrackerBots->integer ) {
		return qfalse;		// the game gives only bots a skill
	}
	KT_Name( Info_ValueForKey( cs, "n" ), name, KT_NAME );
	KT_Key( name, key, KT_NAME );
	return (qboolean)( key[0] != 0 );
}

// this match's counts against a client number; they begin again when somebody else has the number
static ktSlot_t *KT_Slot( int client, const char *key ) {
	ktSlot_t *slot = &ktMatch.slots[client];

	if ( Q_stricmp( slot->key, key ) ) {
		Com_Memset( slot, 0, sizeof( *slot ) );
		Q_strncpyz( slot->key, key, sizeof( slot->key ) );
	}
	return slot;
}

// one player killed another; duel: it ended a duel between them
static void KT_Kill( int attacker, int target, qboolean duel ) {
	char		name[KT_NAME], key[KT_NAME];
	int			me = clc.clientNum, other;
	qboolean	mine;
	ktRecord_t	*r;
	ktSlot_t	*slot;

	if ( attacker == target ) {
		return;
	}
	if ( attacker == me ) {
		other = target;
		mine = qtrue;
	} else if ( target == me ) {
		other = attacker;
		mine = qfalse;
	} else {
		return;
	}
	if ( !KT_Client( other, name, key ) ) {
		return;
	}
	KT_Load();
	r = KT_Find( key );
	if ( !r ) {
		r = KT_Add( key );
	}
	Q_strncpyz( r->name, name, sizeof( r->name ) );
	r->last = (int)( time( NULL ) / 60 );
	slot = KT_Slot( other, key );
	if ( mine ) {
		r->kills++;
		slot->kills++;
		ktMatch.kills++;
		r->won += duel ? 1 : 0;
	} else {
		r->deaths++;
		slot->deaths++;
		ktMatch.deaths++;
		r->lost += duel ? 1 : 0;
	}
	KT_Changed();
}

static void KT_Obituary( int attacker, int target ) {
	int			me = clc.clientNum, other;
	qboolean	duel = qfalse;

	if ( attacker == me ) {
		other = target;
	} else if ( target == me ) {
		other = attacker;
	} else {
		return;
	}
	if ( atoi( Info_ValueForKey( KT_ConfigString( CS_SERVERINFO ), "g_gametype" ) ) == GT_TOURNAMENT ) {
		duel = qtrue;		// the duel game type: every kill ends one
	} else if ( other == ktMatch.duelWith && cl.snap.serverTime - ktMatch.duelTime <= KT_DUEL_WINDOW
		&& cl.snap.serverTime >= ktMatch.duelTime ) {
		duel = qtrue;		// a private duel, which the server ends in the frame of the kill
	}
	KT_Kill( attacker, target, duel );
}

/*
The snapshot just parsed (cl.snap): its new obituaries. An event entity stays in the snapshots for
EVENT_VALID_MSEC; it is one event however many snapshots show it, as the game code has it.
*/
void CL_KillTracker_Snapshot( void ) {
	int i, levelStart;

	if ( !cl_killTracker || !cl_killTracker->integer || clc.demoplaying || !cl.snap.valid ) {
		return;
	}
	levelStart = atoi( KT_ConfigString( CS_LEVEL_START_TIME ) );
	if ( levelStart != ktMatch.levelStart ) {		// the map began again: a new match
		Com_Memset( &ktMatch, 0, sizeof( ktMatch ) );
		ktMatch.levelStart = levelStart;
		ktMatch.duelWith = -1;
	}
	if ( cl.snap.ps.clientNum == clc.clientNum && cl.snap.ps.duelInProgress ) {
		ktMatch.duelWith = cl.snap.ps.duelIndex;
		ktMatch.duelTime = cl.snap.serverTime;
	}
	for ( i = 0; i < cl.snap.numEntities; i++ ) {
		const entityState_t	*es = &cl.parseEntities[( cl.snap.parseEntitiesNum + i ) & ( MAX_PARSE_ENTITIES - 1 )];
		int					last;

		if ( es->eType <= ET_EVENTS || es->number < 0 || es->number >= MAX_GENTITIES ) {
			continue;
		}
		last = ktEventSeen[es->number];
		ktEventSeen[es->number] = cl.snap.serverTime;
		if ( cl.snap.serverTime >= last && cl.snap.serverTime - last <= EVENT_VALID_MSEC ) {
			continue;		// seen
		}
		if ( ( ( es->eType - ET_EVENTS ) & ~EV_EVENT_BITS ) == EV_OBITUARY ) {
			Com_DPrintf( "Kill tracker: %i was killed by %i (this is %i)\n", es->otherEntityNum, es->otherEntityNum2, clc.clientNum );
			KT_Obituary( es->otherEntityNum2, es->otherEntityNum );
		}
	}
	if ( cl.snap.serverTime - ktMatch.duelTime > KT_DUEL_WINDOW || cl.snap.serverTime < ktMatch.duelTime ) {
		ktMatch.duelWith = -1;
	}
}

// a new map or server
void CL_KillTracker_Gamestate( void ) {
	int i;

	for ( i = 0; i < MAX_GENTITIES; i++ ) {
		ktEventSeen[i] = -100000;
	}
	Com_Memset( &ktMatch, 0, sizeof( ktMatch ) );
	ktMatch.levelStart = -1;
	ktMatch.duelWith = -1;
}

void CL_KillTracker_Frame( void ) {
	if ( ktDirtySince && ( cls.realtime - ktDirtySince > KT_SAVE_AFTER || cls.state < CA_PRIMED ) ) {
		KT_Save();
	}
}

void CL_KillTracker_Shutdown( void ) {
	if ( ktDirtySince ) {
		KT_Save();
	}
}

/*
===========================================================================
What the menus and the game code ask
===========================================================================
*/
static void KT_Info( char *buf, int size, const ktRecord_t *r, const ktSlot_t *slot ) {
	char info[MAX_INFO_STRING];

	info[0] = 0;
	if ( r ) {
		Info_SetValueForKey( info, "n", r->name );
		Info_SetValueForKey( info, "k", va( "%i", r->kills ) );
		Info_SetValueForKey( info, "d", va( "%i", r->deaths ) );
		Info_SetValueForKey( info, "w", va( "%i", r->won ) );
		Info_SetValueForKey( info, "l", va( "%i", r->lost ) );
	}
	if ( slot ) {
		Info_SetValueForKey( info, "mk", va( "%i", slot->kills ) );
		Info_SetValueForKey( info, "md", va( "%i", slot->deaths ) );
	}
	Q_strncpyz( buf, info, size );
}

/*
kind 0	how many records there are
kind 1	the record at index, as an info string: n the name, k kills, d deaths, w duels won,
		l duels lost. Returns 0 past the last
kind 2	the record against the player who has the client number index now, the same with mk and md,
		the kills and deaths of this match. Returns 0 when there is none
kind 3	this match: k kills, d deaths. Returns whether the tracker is on
*/
int CL_KillTracker_Get( int kind, int index, char *buf, int size ) {
	if ( buf && size > 0 ) {
		buf[0] = 0;
	}
	if ( !cl_killTracker ) {
		return 0;
	}
	KT_Load();
	switch ( kind ) {
	case 0:
		return ktCount;
	case 1:
		if ( index < 0 || index >= ktCount || !buf || size <= 0 ) {
			return 0;
		}
		KT_Info( buf, size, &ktRecords[index], NULL );
		return 1;
	case 2: {
		char		name[KT_NAME], key[KT_NAME];
		ktRecord_t	*r;

		if ( !buf || size <= 0 || cls.state != CA_ACTIVE || !cl_killTracker->integer
			|| index == clc.clientNum || !KT_Client( index, name, key ) ) {
			return 0;
		}
		r = KT_Find( key );
		if ( !r ) {
			return 0;
		}
		KT_Info( buf, size, r, Q_stricmp( ktMatch.slots[index].key, key ) ? NULL : &ktMatch.slots[index] );
		return 1;
	}
	case 3:
		if ( buf && size > 0 ) {
			char info[MAX_INFO_STRING];

			info[0] = 0;
			Info_SetValueForKey( info, "k", va( "%i", ktMatch.kills ) );
			Info_SetValueForKey( info, "d", va( "%i", ktMatch.deaths ) );
			Q_strncpyz( buf, info, size );
		}
		return cl_killTracker->integer != 0;
	}
	return 0;
}

static int QDECL KT_ByKills( const void *a, const void *b ) {
	const ktRecord_t *ra = *(const ktRecord_t * const *)a, *rb = *(const ktRecord_t * const *)b;

	if ( ra->kills != rb->kills ) {
		return rb->kills - ra->kills;
	}
	return Q_stricmp( ra->key, rb->key );
}

static void KT_Command_f( void ) {
	static const ktRecord_t	*sorted[KT_MAX];
	const char				*what = Cmd_Argv( 1 );
	int						i, kills = 0, deaths = 0, won = 0, lost = 0;

	KT_Load();
	if ( !Q_stricmp( what, "reset" ) ) {
		ktCount = 0;
		Com_Memset( ktMatch.slots, 0, sizeof( ktMatch.slots ) );
		ktMatch.kills = ktMatch.deaths = 0;
		KT_Save();
		Com_Printf( "Kill tracker: every record is forgotten.\n" );
		return;
	}
	if ( !Q_stricmp( what, "save" ) ) {
		KT_Save();
		return;
	}
	if ( !Q_stricmp( what, "kill" ) && Cmd_Argc() >= 4 ) {
		// killtracker kill <attacker> <target>: as if the server had said so, for the tests
		if ( cls.state == CA_ACTIVE && cl_killTracker->integer ) {
			KT_Obituary( atoi( Cmd_Argv( 2 ) ), atoi( Cmd_Argv( 3 ) ) );
		}
		return;
	}
	if ( what[0] ) {
		Com_Printf( "usage: killtracker [reset]\n" );
		return;
	}
	for ( i = 0; i < ktCount; i++ ) {
		sorted[i] = &ktRecords[i];
	}
	qsort( sorted, ktCount, sizeof( sorted[0] ), KT_ByKills );
	Com_Printf( "Kills Deaths  Duels  Opponent\n" );
	for ( i = 0; i < ktCount; i++ ) {
		const ktRecord_t *r = sorted[i];

		Com_Printf( "%5i %6i %3i-%-3i %s" S_COLOR_WHITE "\n", r->kills, r->deaths, r->won, r->lost, r->name );
		kills += r->kills;
		deaths += r->deaths;
		won += r->won;
		lost += r->lost;
	}
	Com_Printf( "%5i %6i %3i-%-3i Total, %i opponent%s\n", kills, deaths, won, lost, ktCount, ktCount == 1 ? "" : "s" );
	if ( !cl_killTracker->integer ) {
		Com_Printf( "The kill tracker is off (cl_killTracker).\n" );
	}
}

void CL_KillTracker_Init( void ) {
	cl_killTracker = Cvar_Get( "cl_killTracker", "0", CVAR_ARCHIVE | CVAR_GLOBAL );
	cl_killTrackerBots = Cvar_Get( "cl_killTrackerBots", "0", 0 );
	Cmd_AddCommand( "killtracker", KT_Command_f );
	CL_KillTracker_Gamestate();
}
