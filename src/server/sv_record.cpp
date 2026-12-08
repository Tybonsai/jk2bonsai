/*
Game recordings: what the game code was given, and the game again from that.

The game code (the game VM) only changes its state when the server calls it: a level starts, a client
connects, sends a command or its input, a frame runs. A recording is those calls in the order they
were made, each with what it was given (the time, a client's userinfo, the command's text, the input)
and every setting the game code read with the value it had. Calls the game code causes itself while
it is being called (a bot's input from the bot code, a bot being dropped) are not recorded: they
happen again. A bot's input that a network gave (sv_ai_padawan.cpp) is recorded, in front of the bots'
frame it was given in, and a replay answers the bot code with it: the replay needs no network.

What the server itself keeps for the game code and gives it back is recorded where it is given: a
client's userinfo with its connecting, its last input with its entering the game (the game code asks
for it when it places the player), and, for a level begun by a restart of the level before (every duel
after the first is), the configstrings that level left behind.

A replay starts the level and makes the same calls. It needs no clients and no clock, so a dedicated
server runs it as fast as the computer allows (sv_turbo). After each frame the players' and the linked
entities' states are hashed; the recording holds the hash of every frame, and the replay says where
its own first differs.

Recordings are in hosted/ of the AI Padawans' folder (fs_aiPadawanPath), whatever mod runs.

  sv_gameRecord 1    every level's game goes to hosted/<map>_<date>_<time>.svrec
  sv_gameRecord 2    the same, and after each frame the states themselves (a player's playerState_t,
                     a linked entity's entityState_t; only what changed)
  gamereplay <name> [states] [observe] [quit]
                     on a dedicated server: the recording again. states: its states go to
                     hosted/<name>.states.svrec, so a recording made with 1 gives them later.
                     observe: what each player saw and pressed, as a network is given it, goes to
                     hosted/<name>.obs (sv_ai_padawan.cpp)

The file: "JKGR", a version, a header of text lines (the map, the layouts of the two structures, so a
reader needs none of this source), then events: a type, a length, the event (see Rec_* below).
A player's password and address are not written (userinfo's password, and an ip that is not this
computer's becomes 0.0.0.0), nor a setting with "password" in its name.
*/

#include "server.h"
#include <mv_setup.h>

#include <string>
#include <unordered_map>
#include <vector>

#define REC_MAGIC		"JKGR"
#define REC_VERSION		1
#define REC_FOLDER		"hosted"		// in the AI Padawans' folder
#define REC_EXT			".svrec"

enum {
	EV_CVAR = 1,		// name, value: a setting as the game code read it, before the call that follows
	EV_CALL,			// a call into the game code (CALL_*)
	EV_THINK,			// a client's input (GAME_CLIENT_THINK), as what changed since its last
	EV_FRAME,			// a frame (GAME_RUN_FRAME): the time since the last, the states' hash after it
	EV_BOTFRAME,		// the bots' frame (BOTAI_START_FRAME): its time, from the last frame's
	EV_SLOTFREE,		// a client's slot can be used again
	EV_STATE,			// the states after the frame before
	EV_END,				// the level ended: the number of frames
	EV_CONFIG,			// number, text: a configstring the level before left, there as this level starts
	EV_BOTCMD			// a bot's input that the server gave in place of the bot code's (sv_ai_padawan.cpp), as EV_THINK
};

enum {
	CALL_INIT = 1,		// time, random seed, restart
	CALL_AFTERINIT,
	CALL_SHUTDOWN,		// restart
	CALL_CONNECT,		// client, first time, bot, userinfo
	CALL_BEGIN,			// client, its last input as the server has it (a usercmd_t)
	CALL_USERINFO,		// client, userinfo
	CALL_COMMAND,		// client, the command
	CALL_CONSOLE,		// the command
	CALL_DISCONNECT		// client, its slot is free at once (a bot's)
};

extern int	bot_enable;
void MV_FixSaberStealing( void );

cvar_t	*sv_gameRecord;
cvar_t	*sv_gameRecordFile;
static cvar_t	*sv_gameRecording;
cvar_t	*sv_turbo;

// ---------------------------------------------------------------------------------------------
// bytes

typedef std::vector<byte> bytes_t;

static void Put8( bytes_t &b, int v ) {
	b.push_back( (byte)v );
}

static void Put32( bytes_t &b, int v ) {
	unsigned u = (unsigned)v;

	b.push_back( u & 255 );
	b.push_back( ( u >> 8 ) & 255 );
	b.push_back( ( u >> 16 ) & 255 );
	b.push_back( ( u >> 24 ) & 255 );
}

static void PutVar( bytes_t &b, unsigned v ) {
	while ( v >= 128 ) {
		b.push_back( (byte)( v | 128 ) );
		v >>= 7;
	}
	b.push_back( (byte)v );
}

static void PutSigned( bytes_t &b, int v ) {			// small either way
	PutVar( b, ( (unsigned)v << 1 ) ^ (unsigned)( v >> 31 ) );
}

static void PutStr( bytes_t &b, const char *s ) {
	b.insert( b.end(), (const byte *)s, (const byte *)s + strlen( s ) + 1 );
}

typedef struct {
	const byte	*p, *end;
	qboolean	bad;
} reader_t;

static int Get8( reader_t &r ) {
	if ( r.p >= r.end ) {
		r.bad = qtrue;
		return 0;
	}
	return *r.p++;
}

static int Get32( reader_t &r ) {
	unsigned v = Get8( r );

	v |= (unsigned)Get8( r ) << 8;
	v |= (unsigned)Get8( r ) << 16;
	v |= (unsigned)Get8( r ) << 24;
	return (int)v;
}

static unsigned GetVar( reader_t &r ) {
	unsigned	v = 0;
	int			shift = 0, c;

	do {
		c = Get8( r );
		v |= (unsigned)( c & 127 ) << shift;
		shift += 7;
	} while ( ( c & 128 ) && shift < 35 && !r.bad );
	return v;
}

static int GetSigned( reader_t &r ) {
	unsigned v = GetVar( r );

	return (int)( ( v >> 1 ) ^ ( 0u - ( v & 1 ) ) );
}

static const char *GetStr( reader_t &r ) {
	const char *s = (const char *)r.p;

	while ( r.p < r.end && *r.p ) {
		r.p++;
	}
	if ( r.p >= r.end ) {
		r.bad = qtrue;
		return "";
	}
	r.p++;
	return s;
}

// ---------------------------------------------------------------------------------------------
// a file being written

typedef struct {
	fileHandle_t	f;
	bytes_t			buf;
	char			name[MAX_OSPATH];
} writer_t;

static void Writer_Flush( writer_t &w ) {
	if ( w.f && !w.buf.empty() ) {
		FS_Write( w.buf.data(), (int)w.buf.size(), w.f );
	}
	w.buf.clear();
}

static void Writer_Event( writer_t &w, int type, const bytes_t &payload ) {
	if ( !w.f ) {
		return;
	}
	Put8( w.buf, type );
	PutVar( w.buf, (unsigned)payload.size() );
	w.buf.insert( w.buf.end(), payload.begin(), payload.end() );
	if ( w.buf.size() > 16384 ) {
		Writer_Flush( w );
	}
}

static void Writer_Close( writer_t &w ) {
	if ( w.f ) {
		Writer_Flush( w );
		FS_FCloseFile( w.f );
		w.f = 0;
	}
}

// the fields a reader is told the place of: name, offset, count, i (int) or f (float)
#define PSF( f, t )		{ #f, (int)offsetof( playerState_t, f ), (int)( sizeof( ( (playerState_t *)0 )->f ) / 4 ), t }
#define ESF( f, t )		{ #f, (int)offsetof( entityState_t, f ), (int)( sizeof( ( (entityState_t *)0 )->f ) / 4 ), t }

typedef struct {
	const char	*name;
	int			offset, count;
	char		type;
} recField_t;

static const recField_t psFields[] = {
	PSF( commandTime, 'i' ), PSF( pm_type, 'i' ), PSF( pm_flags, 'i' ), PSF( pm_time, 'i' ), PSF( origin, 'f' ),
	PSF( velocity, 'f' ), PSF( weaponTime, 'i' ), PSF( weaponChargeTime, 'i' ), PSF( gravity, 'i' ), PSF( speed, 'i' ),
	PSF( delta_angles, 'i' ), PSF( groundEntityNum, 'i' ), PSF( legsTimer, 'i' ), PSF( legsAnim, 'i' ),
	PSF( torsoTimer, 'i' ), PSF( torsoAnim, 'i' ), PSF( movementDir, 'i' ), PSF( eFlags, 'i' ), PSF( clientNum, 'i' ),
	PSF( weapon, 'i' ), PSF( weaponstate, 'i' ), PSF( viewangles, 'f' ), PSF( viewheight, 'i' ), PSF( stats, 'i' ),
	PSF( persistant, 'i' ), PSF( powerups, 'i' ), PSF( ammo, 'i' ), PSF( saberInFlight, 'i' ), PSF( saberActive, 'i' ),
	PSF( saberMove, 'i' ), PSF( saberBlocking, 'i' ), PSF( saberBlocked, 'i' ), PSF( saberLockTime, 'i' ),
	PSF( saberLockEnemy, 'i' ), PSF( saberEntityNum, 'i' ), PSF( saberEntityState, 'i' ), PSF( saberAttackSequence, 'i' ),
	PSF( duelIndex, 'i' ), PSF( duelTime, 'i' ), PSF( duelInProgress, 'i' ), PSF( forceHandExtend, 'i' ),
	PSF( forceHandExtendTime, 'i' ), PSF( forceDodgeAnim, 'i' ), PSF( groundTime, 'i' ), PSF( otherKiller, 'i' ),
	PSF( fd.forcePowersKnown, 'i' ), PSF( fd.forcePowersActive, 'i' ), PSF( fd.forcePowerSelected, 'i' ),
	PSF( fd.forcePower, 'i' ), PSF( fd.forcePowerLevel, 'i' ), PSF( fd.forceSide, 'i' ), PSF( fd.forceRank, 'i' ),
	PSF( fd.saberAnimLevel, 'i' ), PSF( fd.saberDrawAnimLevel, 'i' ), PSF( fd.forceGripEntityNum, 'i' ),
	PSF( fd.forceGripBeingGripped, 'f' ), PSF( fd.forceJumpZStart, 'f' ), PSF( fd.forceJumpCharge, 'f' )
};

static const recField_t esFields[] = {
	ESF( number, 'i' ), ESF( eType, 'i' ), ESF( eFlags, 'i' ), ESF( pos.trType, 'i' ), ESF( pos.trTime, 'i' ),
	ESF( pos.trDuration, 'i' ), ESF( pos.trBase, 'f' ), ESF( pos.trDelta, 'f' ), ESF( apos.trType, 'i' ),
	ESF( apos.trTime, 'i' ), ESF( apos.trDuration, 'i' ), ESF( apos.trBase, 'f' ), ESF( apos.trDelta, 'f' ),
	ESF( time, 'i' ), ESF( time2, 'i' ), ESF( origin, 'f' ), ESF( origin2, 'f' ), ESF( angles, 'f' ), ESF( angles2, 'f' ),
	ESF( speed, 'f' ), ESF( otherEntityNum, 'i' ), ESF( otherEntityNum2, 'i' ), ESF( groundEntityNum, 'i' ),
	ESF( modelindex, 'i' ), ESF( modelindex2, 'i' ), ESF( clientNum, 'i' ), ESF( frame, 'i' ), ESF( saberInFlight, 'i' ),
	ESF( saberEntityNum, 'i' ), ESF( saberMove, 'i' ), ESF( forcePowersActive, 'i' ), ESF( solid, 'i' ),
	ESF( event, 'i' ), ESF( eventParm, 'i' ), ESF( owner, 'i' ), ESF( teamowner, 'i' ), ESF( powerups, 'i' ),
	ESF( weapon, 'i' ), ESF( legsAnim, 'i' ), ESF( torsoAnim, 'i' ), ESF( generic1, 'i' )
};

static qboolean Writer_Open( writer_t &w, const char *name, const char *map, int states ) {
	std::string	header;
	qtime_t		t;
	size_t		i;

	Q_strncpyz( w.name, name, sizeof( w.name ) );
	w.buf.clear();
	w.f = FS_AIPadawanOpenWrite( name );
	if ( !w.f ) {
		Com_Printf( S_COLOR_YELLOW "Could not write %s\n", name );
		return qfalse;
	}
	Com_RealTime( &t );
	header += va( "map %s\n", map );
	header += va( "maxclients %i\n", sv_maxclients->integer );
	header += va( "fps %i\n", sv_fps->integer );
	header += va( "gametype %i\n", Cvar_VariableIntegerValue( "g_gametype" ) );
	header += va( "bots %i\n", bot_enable );
	header += va( "states %i\n", states );
	header += va( "engine %s\n", Q3_VERSION );
	header += va( "date %04i-%02i-%02i %02i:%02i:%02i\n", 1900 + t.tm_year, 1 + t.tm_mon, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec );
	header += va( "pssize %i\n", (int)sizeof( playerState_t ) );
	header += va( "essize %i\n", (int)sizeof( entityState_t ) );
	for ( i = 0; i < ARRAY_LEN( psFields ); i++ ) {
		header += va( "ps %s %i %i %c\n", psFields[i].name, psFields[i].offset, psFields[i].count, psFields[i].type );
	}
	for ( i = 0; i < ARRAY_LEN( esFields ); i++ ) {
		header += va( "es %s %i %i %c\n", esFields[i].name, esFields[i].offset, esFields[i].count, esFields[i].type );
	}
	w.buf.insert( w.buf.end(), (const byte *)REC_MAGIC, (const byte *)REC_MAGIC + 4 );
	Put32( w.buf, REC_VERSION );
	Put32( w.buf, (int)header.size() );
	w.buf.insert( w.buf.end(), header.begin(), header.end() );
	Writer_Flush( w );
	return qtrue;
}

// ---------------------------------------------------------------------------------------------
// the states: their hash, and themselves as what changed

static unsigned Hash_Words( unsigned h, const void *data, int size ) {
	const unsigned	*p = (const unsigned *)data;
	int				n = size / 4;

	while ( n-- > 0 ) {
		h = ( h ^ *p++ ) * 0x01000193u;
		h ^= h >> 15;
	}
	return h;
}

// a player's state as it is compared and written: without the server's own measurement
static void Player_State( int i, playerState_t *ps ) {
	*ps = *SV_GameClientNum( i );
	ps->ping = 0;
}

/*
A player is in the game when its slot is in use and the game code has a state for it: after a restart
of the level the slots are still in use while the game code has nobody yet.
*/
static qboolean Player_There( int i ) {
	static playerState_t	none;
	playerState_t			ps;

	if ( svs.clients[i].state != CS_ACTIVE ) {
		return qfalse;
	}
	Player_State( i, &ps );
	return (qboolean)( memcmp( &ps, &none, sizeof( ps ) ) != 0 );
}

/*
The hash of every player's state the game code has (whoever the server thinks is there: the game
code's memory is what a replay has to come to), and of the linked entities.
*/
static void States_Hash( unsigned *players, unsigned *entities ) {
	unsigned	hp = 0x811c9dc5u, he = 0x811c9dc5u;
	int			i;

	if ( !sv.gentities || !sv.gameClients ) {
		*players = *entities = 0;
		return;
	}
	for ( i = 0; i < sv_maxclients->integer; i++ ) {
		playerState_t ps;

		Player_State( i, &ps );
		hp = Hash_Words( hp ^ (unsigned)i, &ps, sizeof( ps ) );
	}
	for ( i = 0; i < sv.num_entities; i++ ) {
		const sharedEntity_t *ent = SV_GentityNum( i );

		if ( !ent->r.linked ) {
			continue;
		}
		he = Hash_Words( he ^ (unsigned)i, &ent->s, sizeof( ent->s ) );
		he = Hash_Words( he, ent->r.currentOrigin, sizeof( ent->r.currentOrigin ) );
		he = Hash_Words( he, ent->r.currentAngles, sizeof( ent->r.currentAngles ) );
		he = Hash_Words( he, ent->r.mins, sizeof( ent->r.mins ) );
		he = Hash_Words( he, ent->r.maxs, sizeof( ent->r.maxs ) );
		he = Hash_Words( he, &ent->r.contents, sizeof( ent->r.contents ) );
		he = Hash_Words( he, &ent->r.svFlags, sizeof( ent->r.svFlags ) );
	}
	*players = hp;
	*entities = he;
}

typedef struct {
	bytes_t		ps;						// MAX_CLIENTS of playerState_t, as last written
	bytes_t		es;						// MAX_GENTITIES of entityState_t
	bytes_t		psOn, esOn;
} states_t;

static void States_Clear( states_t &s ) {
	s.ps.assign( MAX_CLIENTS * sizeof( playerState_t ), 0 );
	s.es.assign( MAX_GENTITIES * sizeof( entityState_t ), 0 );
	s.psOn.assign( MAX_CLIENTS, 0 );
	s.esOn.assign( MAX_GENTITIES, 0 );
}

// what changed from old to cur, as (bytes the same, bytes that follow, those bytes)...; old becomes cur
static void States_Delta( bytes_t &out, byte *old, const byte *cur, int size ) {
	bytes_t	enc;
	int		i = 0;

	while ( i < size ) {
		int skip = 0, run, same;

		while ( i + skip < size && old[i + skip] == cur[i + skip] ) {
			skip++;
		}
		if ( i + skip >= size ) {
			break;
		}
		i += skip;
		run = 0;
		same = 0;
		while ( i + run < size && same < 4 ) {				// a few bytes the same are cheaper kept in the run
			same = old[i + run] == cur[i + run] ? same + 1 : 0;
			run++;
		}
		run -= same;
		PutVar( enc, (unsigned)skip );
		PutVar( enc, (unsigned)run );
		enc.insert( enc.end(), cur + i, cur + i + run );
		i += run;
	}
	memcpy( old, cur, size );
	PutVar( out, (unsigned)enc.size() );
	out.insert( out.end(), enc.begin(), enc.end() );
}

/*
EV_STATE: the number of players, each as its number and what changed of its playerState_t; the number
of entities, each as its number and what changed of its entityState_t; the numbers of the players and
of the entities that were there after the frame before and are not now (their states start from
nothing again when they come back).
*/
static void States_Write( writer_t &w, states_t &s ) {
	bytes_t	out, part, gone;
	int		i, n;

	if ( !sv.gentities || !sv.gameClients ) {
		return;
	}
	n = 0;
	for ( i = 0; i < sv_maxclients->integer && i < MAX_CLIENTS; i++ ) {
		byte			*old = &s.ps[i * sizeof( playerState_t )];
		playerState_t	ps;

		if ( !Player_There( i ) ) {
			if ( s.psOn[i] ) {
				s.psOn[i] = 0;
				memset( old, 0, sizeof( playerState_t ) );
				PutVar( gone, (unsigned)i );
			}
			continue;
		}
		s.psOn[i] = 1;
		PutVar( part, (unsigned)i );
		Player_State( i, &ps );
		States_Delta( part, old, (const byte *)&ps, sizeof( playerState_t ) );
		n++;
	}
	PutVar( out, (unsigned)n );
	out.insert( out.end(), part.begin(), part.end() );
	PutVar( out, (unsigned)( gone.size() ) );				// (numbers under 128: one byte each)
	out.insert( out.end(), gone.begin(), gone.end() );

	part.clear();
	gone.clear();
	n = 0;
	int goneCount = 0;
	for ( i = 0; i < MAX_GENTITIES; i++ ) {
		byte					*old = &s.es[i * sizeof( entityState_t )];
		const sharedEntity_t	*ent = i < sv.num_entities ? SV_GentityNum( i ) : NULL;
		qboolean				there = (qboolean)( ent && ent->r.linked
									&& !( i < sv_maxclients->integer && Player_There( i ) ) );

		if ( !there ) {
			if ( s.esOn[i] ) {
				s.esOn[i] = 0;
				memset( old, 0, sizeof( entityState_t ) );
				PutVar( gone, (unsigned)i );
				goneCount++;
			}
			continue;
		}
		s.esOn[i] = 1;
		PutVar( part, (unsigned)i );
		States_Delta( part, old, (const byte *)&ent->s, sizeof( entityState_t ) );
		n++;
	}
	PutVar( out, (unsigned)n );
	out.insert( out.end(), part.begin(), part.end() );
	PutVar( out, (unsigned)goneCount );
	out.insert( out.end(), gone.begin(), gone.end() );
	Writer_Event( w, EV_STATE, out );
}

// ---------------------------------------------------------------------------------------------
// an input, as what changed since the client's last

static void Think_Put( bytes_t &b, int client, usercmd_t &last, const usercmd_t &cmd ) {
	int mask = 0, i;

	for ( i = 0; i < 3; i++ ) {
		if ( cmd.angles[i] != last.angles[i] ) {
			mask |= 1 << i;
		}
	}
	if ( cmd.buttons != last.buttons ) {
		mask |= 8;
	}
	if ( cmd.weapon != last.weapon || cmd.forcesel != last.forcesel || cmd.invensel != last.invensel
		|| cmd.generic_cmd != last.generic_cmd ) {
		mask |= 16;
	}
	if ( cmd.forwardmove != last.forwardmove || cmd.rightmove != last.rightmove || cmd.upmove != last.upmove ) {
		mask |= 32;
	}
	Put8( b, client );
	Put8( b, mask );
	PutSigned( b, cmd.serverTime - last.serverTime );
	for ( i = 0; i < 3; i++ ) {
		if ( mask & ( 1 << i ) ) {
			PutSigned( b, cmd.angles[i] - last.angles[i] );
		}
	}
	if ( mask & 8 ) {
		PutVar( b, (unsigned)cmd.buttons );
	}
	if ( mask & 16 ) {
		Put8( b, cmd.weapon );
		Put8( b, cmd.forcesel );
		Put8( b, cmd.invensel );
		Put8( b, cmd.generic_cmd );
	}
	if ( mask & 32 ) {
		Put8( b, cmd.forwardmove );
		Put8( b, cmd.rightmove );
		Put8( b, cmd.upmove );
	}
	last = cmd;
}

static int Think_Get( reader_t &r, usercmd_t last[MAX_CLIENTS], usercmd_t *cmd ) {
	int client = Get8( r ) & ( MAX_CLIENTS - 1 ), mask = Get8( r ), i;

	*cmd = last[client];
	cmd->serverTime += GetSigned( r );
	for ( i = 0; i < 3; i++ ) {
		if ( mask & ( 1 << i ) ) {
			cmd->angles[i] += GetSigned( r );
		}
	}
	if ( mask & 8 ) {
		cmd->buttons = (int)GetVar( r );
	}
	if ( mask & 16 ) {
		cmd->weapon = Get8( r );
		cmd->forcesel = Get8( r );
		cmd->invensel = Get8( r );
		cmd->generic_cmd = Get8( r );
	}
	if ( mask & 32 ) {
		cmd->forwardmove = (signed char)Get8( r );
		cmd->rightmove = (signed char)Get8( r );
		cmd->upmove = (signed char)Get8( r );
	}
	last[client] = *cmd;
	return client;
}

// ---------------------------------------------------------------------------------------------
// recording

static struct {
	qboolean	active;
	writer_t	w;
	int			depth;					// calls into the game code under way
	int			level;					// sv_gameRecord when the level started
	int			lastFrameTime;
	int			frames;
	usercmd_t	lastCmd[MAX_CLIENTS];
	usercmd_t	lastBotCmd[MAX_CLIENTS];
	states_t	states;
	std::unordered_map<std::string, std::string>	cvars;
} rec;

static struct {
	qboolean	priming;				// the level before the recorded one's restart is being started, as itself
	qboolean	armed;					// the level is starting: the recording's first call is awaited
	qboolean	running;
	qboolean	issuing;				// the replay itself is calling the game code
	int			depth;
	bytes_t		data;
	size_t		pos;
	char		name[MAX_OSPATH];
	int			lastFrameTime;
	int			frames, differ, firstDiffer;
	int			started;				// Sys_Milliseconds
	int			gameMsec;
	usercmd_t	lastCmd[MAX_CLIENTS];
	usercmd_t	lastBotCmd[MAX_CLIENTS];
	qboolean	quit;
	qboolean	writeStates;
	qboolean	observe;
	writer_t	statesFile;
	states_t	states;
} rp;

qboolean SV_Replay_Active( void ) {
	return (qboolean)( rp.priming || rp.armed || rp.running );
}

/*
The game code is being given a recording's calls. What it asks the server to do meanwhile (a console
command: a bot to add, the level to restart) is not done again: what the server did with it then, a
call into the game code or the level's end, is in the recording.
*/
qboolean SV_Replay_Following( void ) {
	return (qboolean)( rp.armed || rp.running );
}

// userinfo as it is written: no password, and no address but this computer's
static std::string Rec_Userinfo( const char *userinfo ) {
	char		info[MAX_INFO_STRING];
	const char	*ip;

	Q_strncpyz( info, userinfo, sizeof( info ) );
	Info_RemoveKey( info, "password" );
	ip = Info_ValueForKey( info, "ip" );
	if ( ip[0] && Q_stricmp( ip, "localhost" ) ) {
		Info_SetValueForKey( info, "ip", "0.0.0.0" );
	}
	return info;
}

/*
The game code read a setting (it registered it, asked for its value, or its copy was brought up to
date). A value the recording does not have yet is written, in front of the call under way.
*/
void SV_Record_CvarRead( const char *name ) {
	const cvar_t	*var;
	const char		*value;
	bytes_t			b;

	if ( !rec.active || !name || !name[0] || Q_stristr( name, "password" ) ) {
		return;
	}
	var = Cvar_FindVar( name );
	if ( var && ( var->flags & CVAR_VM_NOREAD ) ) {
		return;
	}
	value = var && var->string ? var->string : "";
	auto it = rec.cvars.find( name );
	if ( it != rec.cvars.end() && it->second == value ) {
		return;
	}
	rec.cvars[name] = value;
	PutStr( b, name );
	PutStr( b, value );
	Writer_Event( rec.w, EV_CVAR, b );
}

void SV_Record_SlotFreed( int clientNum ) {
	bytes_t b;

	if ( rec.active ) {
		Put8( b, clientNum );
		Writer_Event( rec.w, EV_SLOTFREE, b );
	}
}

static void Rec_Stop( void ) {
	bytes_t b;

	if ( !rec.active ) {
		return;
	}
	Put32( b, rec.frames );
	Writer_Event( rec.w, EV_END, b );
	Writer_Close( rec.w );
	Com_Printf( "Recorded %i frames of the game to %s\n", rec.frames, rec.w.name );
	SV_AIPadawan_RecordingEnds( rec.w.name );
	rec.active = qfalse;
	Cvar_Set( "sv_gameRecording", "0" );
	rec.cvars.clear();
}

// a level starts
static void Rec_Begin( int time ) {
	char	name[MAX_OSPATH];
	qtime_t	t;
	int		n;

	Rec_Stop();
	if ( !sv_gameRecord || sv_gameRecord->integer <= 0 || SV_Replay_Active() ) {
		return;
	}
	Com_RealTime( &t );
	for ( n = 1; n < 1000; n++ ) {							// (a server without a clock starts levels within a second)
		Com_sprintf( name, sizeof( name ), REC_FOLDER "/%s_%04i%02i%02i_%02i%02i%02i%s" REC_EXT, Cvar_VariableString( "mapname" ),
			1900 + t.tm_year, 1 + t.tm_mon, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, n > 1 ? va( "_%i", n ) : "" );
		if ( FS_AIPadawanSize( name ) <= 0 ) {
			break;
		}
	}
	rec.level = sv_gameRecord->integer;
	if ( !Writer_Open( rec.w, name, Cvar_VariableString( "mapname" ), rec.level >= 2 ) ) {
		return;
	}
	rec.active = qtrue;
	rec.depth = 0;
	rec.frames = 0;
	rec.lastFrameTime = time;
	memset( rec.lastCmd, 0, sizeof( rec.lastCmd ) );
	memset( rec.lastBotCmd, 0, sizeof( rec.lastBotCmd ) );
	rec.cvars.clear();
	States_Clear( rec.states );
	Cvar_Set( "sv_gameRecordFile", name );
	Cvar_Set( "sv_gameRecording", "1" );				// (players with this engine show an eye over every player's head)
	Com_Printf( "Recording the game to %s\n", name );
	SV_AIPadawan_RecordingBegins();
	// what the level before left the game code to find (a new map starts with none; the first two are the server's own)
	for ( n = 2; n < MAX_CONFIGSTRINGS; n++ ) {
		if ( sv.configstrings[n] && sv.configstrings[n][0] ) {
			bytes_t b;

			PutVar( b, (unsigned)n );
			PutStr( b, sv.configstrings[n] );
			Writer_Event( rec.w, EV_CONFIG, b );
		}
	}
}

// a bot's input that the server gave in place of the bot code's
void SV_Record_BotCommand( int clientNum, const usercmd_t *cmd ) {
	bytes_t b;

	if ( rec.active && (unsigned)clientNum < MAX_CLIENTS ) {
		Think_Put( b, clientNum, rec.lastBotCmd[clientNum], *cmd );
		Writer_Event( rec.w, EV_BOTCMD, b );
	}
}

// the call itself, wherever it is made from
static intptr_t Game_Call( int callnum, int a[12] ) {
	intptr_t r;

	SV_AIPadawan_BeforeCall( callnum, a[0] );
	r = VM_Call( gvm, callnum, a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9], a[10], a[11] );
	SV_AIPadawan_AfterCall( callnum, a[0] );
	return r;
}

static intptr_t Rec_Call( int callnum, int a[12] ) {
	bytes_t		b;
	int			type = EV_CALL;
	intptr_t	r;
	qboolean	keep = qtrue;

	if ( !rec.active || rec.depth > 0 ) {
		rec.depth++;
		r = Game_Call( callnum, a );
		rec.depth--;
		return r;
	}
	// what the call is given, as it is now: the call may change it
	switch ( callnum ) {
	case GAME_INIT:
		Put8( b, CALL_INIT );
		Put32( b, a[0] );
		Put32( b, a[1] );
		Put32( b, a[2] );
		break;
	case MVAPI_AFTER_INIT:
		Put8( b, CALL_AFTERINIT );
		break;
	case GAME_SHUTDOWN:
		Put8( b, CALL_SHUTDOWN );
		Put8( b, a[0] );
		break;
	case GAME_CLIENT_CONNECT:
		Put8( b, CALL_CONNECT );
		Put8( b, a[0] );
		Put8( b, a[1] );
		Put8( b, a[2] );
		PutStr( b, Rec_Userinfo( svs.clients[a[0]].userinfo ).c_str() );
		break;
	case GAME_CLIENT_BEGIN:
		Put8( b, CALL_BEGIN );
		Put8( b, a[0] );
		if ( (unsigned)a[0] < MAX_CLIENTS ) {
			const byte *cmd = (const byte *)&svs.clients[a[0]].lastUsercmd;

			b.insert( b.end(), cmd, cmd + sizeof( usercmd_t ) );
		}
		break;
	case GAME_CLIENT_USERINFO_CHANGED:
		Put8( b, CALL_USERINFO );
		Put8( b, a[0] );
		PutStr( b, Rec_Userinfo( svs.clients[a[0]].userinfo ).c_str() );
		break;
	case GAME_CLIENT_COMMAND:
		Put8( b, CALL_COMMAND );
		Put8( b, a[0] );
		PutStr( b, Cmd_Cmd() );
		break;
	case GAME_CONSOLE_COMMAND:
		Put8( b, CALL_CONSOLE );
		PutStr( b, Cmd_Cmd() );
		break;
	case GAME_CLIENT_DISCONNECT:
		Put8( b, CALL_DISCONNECT );
		Put8( b, a[0] );
		Put8( b, svs.clients[a[0]].netchan.remoteAddress.type == NA_BOT );
		break;
	case GAME_CLIENT_THINK:
		type = EV_THINK;
		if ( (unsigned)a[0] < MAX_CLIENTS ) {
			Think_Put( b, a[0], rec.lastCmd[a[0]], svs.clients[a[0]].lastUsercmd );
		}
		break;
	case GAME_RUN_FRAME:
		type = EV_FRAME;
		break;
	case BOTAI_START_FRAME:
		type = EV_BOTFRAME;
		PutSigned( b, a[0] - rec.lastFrameTime );
		break;
	default:
		keep = qfalse;										// nothing a replay could give the game code again
		break;
	}

	rec.depth++;
	r = Game_Call( callnum, a );
	rec.depth--;

	if ( callnum == GAME_CLIENT_CONNECT && r ) {
		keep = qfalse;										// refused: the game code kept nothing of it
	}
	if ( callnum == GAME_RUN_FRAME ) {
		unsigned players, entities;

		MV_FixSaberStealing();								// (the server's own change to the players, before they are hashed)
		States_Hash( &players, &entities );
		PutSigned( b, a[0] - rec.lastFrameTime );
		Put32( b, (int)players );
		Put32( b, (int)entities );
		rec.lastFrameTime = a[0];
		rec.frames++;
	}
	if ( keep ) {
		Writer_Event( rec.w, type, b );
	}
	if ( callnum == GAME_RUN_FRAME && rec.level >= 2 ) {
		States_Write( rec.w, rec.states );
	}
	if ( callnum == GAME_SHUTDOWN ) {
		Rec_Stop();
	}
	return r;
}

// ---------------------------------------------------------------------------------------------
// replaying

static void Replay_Stop( const char *why ) {
	if ( !rp.armed && !rp.running ) {
		return;
	}
	if ( rp.running ) {
		int		ms = Sys_Milliseconds() - rp.started;
		float	speed = ms > 0 ? (float)rp.gameMsec / ms : 0;

		Com_Printf( "gamereplay: %s: %i frames (%.1f s of the game) in %.1f s, %.0f times as fast, %i differ%s\n", why, rp.frames,
			rp.gameMsec / 1000.0f, ms / 1000.0f, speed, rp.differ,
			rp.differ ? va( " (the first: frame %i)", rp.firstDiffer ) : "" );
	} else {
		Com_Printf( "gamereplay: %s\n", why );
	}
	if ( rp.statesFile.f ) {
		Writer_Close( rp.statesFile );
		Com_Printf( "gamereplay: the states are in %s\n", rp.statesFile.name );
	}
	SV_AIPadawan_ObserveTo( NULL );
	rp.priming = rp.armed = rp.running = rp.issuing = qfalse;
	rp.depth = 0;
	rp.data.clear();
	rp.data.shrink_to_fit();
	if ( rp.quit ) {
		Cbuf_AddText( "quit\n" );
	}
}

// the settings a recording does not decide: this server's own
static qboolean Replay_KeepsOwn( const char *name ) {
	static const char *own[] = { "sv_maxclients", "dedicated", "sv_pure", "sv_gameRecord", "sv_gameRecordFile", "sv_turbo",
		"logfile", "sv_hostname", "sv_fps", "mapname", "bot_enable", NULL };
	const cvar_t	*var;
	int				i;

	for ( i = 0; own[i]; i++ ) {
		if ( !Q_stricmp( name, own[i] ) ) {
			return qtrue;
		}
	}
	if ( !Q_stricmpn( name, "fs_", 3 ) || !Q_stricmpn( name, "net_", 4 ) || !Q_stricmpn( name, "com_", 4 )
		|| !Q_stricmpn( name, "vm_", 3 ) ) {
		return qtrue;
	}
	if ( !Q_stricmp( name, "sv_ai_padawanNetLoaded" ) ) {
		return qfalse;										// whether a network played the bots then (sv_ai_padawan.cpp)
	}
	var = Cvar_FindVar( name );
	return (qboolean)( var && ( var->flags & ( CVAR_ROM | CVAR_INIT ) ) );
}

static void Replay_Cvar( reader_t &r ) {
	const char *name = GetStr( r );
	const char *value = GetStr( r );

	if ( r.bad || Replay_KeepsOwn( name ) ) {
		return;
	}
	if ( !Q_stricmp( name, "g_log" ) ) {
		value = "";											// a replay writes no log of the game
	}
	Cvar_Set( name, value );
}

// the next event: its type, and a reader of it. EV_END at the end of the file
static int Replay_Next( reader_t &r ) {
	reader_t	all;
	int			type;
	unsigned	len;

	all.p = rp.data.data() + rp.pos;
	all.end = rp.data.data() + rp.data.size();
	all.bad = qfalse;
	if ( all.p >= all.end ) {
		r = all;
		return EV_END;
	}
	type = Get8( all );
	len = GetVar( all );
	if ( all.bad || len > (unsigned)( all.end - all.p ) ) {
		r = all;
		r.bad = qtrue;
		rp.pos = rp.data.size();
		return EV_END;
	}
	r.p = all.p;
	r.end = all.p + len;
	r.bad = qfalse;
	rp.pos = ( all.p + len ) - rp.data.data();
	return type;
}

// settings up to the call the engine is making itself as the level starts
static qboolean Replay_UntilCall( int kind, reader_t &r ) {
	for ( ;; ) {
		int type = Replay_Next( r );

		if ( type == EV_CVAR ) {
			Replay_Cvar( r );
			continue;
		}
		if ( type == EV_CONFIG ) {
			int			n = (int)GetVar( r );
			const char	*text = GetStr( r );

			if ( !r.bad && n >= 2 && n < MAX_CONFIGSTRINGS ) {
				SV_SetConfigstring( n, text );
			}
			continue;
		}
		if ( type == EV_CALL && Get8( r ) == kind ) {
			return qtrue;
		}
		return qfalse;
	}
}

static intptr_t Replay_Issue( int callnum, int a0 = 0, int a1 = 0, int a2 = 0 ) {
	intptr_t r;

	rp.issuing = qtrue;
	r = SV_GameCall( callnum, a0, a1, a2 );
	rp.issuing = qfalse;
	return r;
}

static client_t *Replay_Slot( int n ) {
	client_t *cl;

	if ( n < 0 || n >= sv_maxclients->integer ) {
		return NULL;
	}
	cl = &svs.clients[n];
	if ( cl->state == CS_FREE || cl->state == CS_ZOMBIE ) {
		cl->gentity = SV_GentityNum( n );
		cl->gentity->s.number = n;
		cl->lastPacketTime = svs.time;
		cl->netchan.remoteAddress.type = NA_BOT;			// nobody is at the other end
		cl->rate = 16384;
		cl->state = CS_CONNECTED;
	}
	return cl;
}

// a recorded call, made again
static void Replay_CallEvent( reader_t &r ) {
	int			kind = Get8( r ), n;
	client_t	*cl;
	const char	*text;

	switch ( kind ) {
	case CALL_CONNECT: {
		int first, bot;

		n = Get8( r );
		first = Get8( r );
		bot = Get8( r );
		text = GetStr( r );
		cl = Replay_Slot( n );
		if ( !cl || r.bad ) {
			break;
		}
		Q_strncpyz( cl->userinfo, text, sizeof( cl->userinfo ) );
		Q_strncpyz( cl->name, Info_ValueForKey( text, "name" ), sizeof( cl->name ) );
		Replay_Issue( GAME_CLIENT_CONNECT, n, first, bot );
		break;
	}
	case CALL_BEGIN:
		n = Get8( r );
		cl = Replay_Slot( n );
		if ( !cl ) {
			break;
		}
		cl->state = CS_ACTIVE;
		cl->gentity = SV_GentityNum( n );
		cl->gentity->s.number = n;
		cl->deltaMessage = -1;
		if ( r.end - r.p >= (ptrdiff_t)sizeof( usercmd_t ) ) {
			memcpy( &cl->lastUsercmd, r.p, sizeof( usercmd_t ) );
		}
		Replay_Issue( GAME_CLIENT_BEGIN, n );
		break;
	case CALL_USERINFO:
		n = Get8( r );
		text = GetStr( r );
		cl = Replay_Slot( n );
		if ( !cl || r.bad ) {
			break;
		}
		Q_strncpyz( cl->userinfo, text, sizeof( cl->userinfo ) );
		Replay_Issue( GAME_CLIENT_USERINFO_CHANGED, n );
		break;
	case CALL_COMMAND:
		n = Get8( r );
		text = GetStr( r );
		if ( n < sv_maxclients->integer && !r.bad ) {
			Cmd_TokenizeString( text );
			Replay_Issue( GAME_CLIENT_COMMAND, n );
		}
		break;
	case CALL_CONSOLE:
		text = GetStr( r );
		if ( !r.bad ) {
			Cmd_TokenizeString( text );
			Replay_Issue( GAME_CONSOLE_COMMAND );
		}
		break;
	case CALL_DISCONNECT: {
		int freeNow;

		n = Get8( r );
		freeNow = Get8( r );
		cl = Replay_Slot( n );								// (a level can start by dropping who the game code never met: the bots of the map before)
		if ( !cl ) {
			break;
		}
		cl->state = CS_ZOMBIE;								// (as the server has it while the game code is told)
		Replay_Issue( GAME_CLIENT_DISCONNECT, n );
		SV_SetUserinfo( n, "" );
		if ( freeNow ) {
			cl->state = CS_FREE;
			cl->name[0] = 0;
		}
		break;
	}
	case CALL_SHUTDOWN:
		Replay_Stop( "the recording ended" );
		break;
	default:
		break;												// (CALL_INIT, CALL_AFTERINIT: made as the level started)
	}
}

// the recording up to and with its next frame
static void Replay_Step( void ) {
	reader_t	r;
	usercmd_t	cmd;
	int			n;

	while ( rp.running ) {
		int type = Replay_Next( r );

		switch ( type ) {
		case EV_CVAR:
			Replay_Cvar( r );
			break;
		case EV_SLOTFREE:
			n = Get8( r );
			if ( n < sv_maxclients->integer && svs.clients[n].state == CS_ZOMBIE ) {
				svs.clients[n].state = CS_FREE;
				svs.clients[n].name[0] = 0;
			}
			break;
		case EV_THINK:
			n = Think_Get( r, rp.lastCmd, &cmd );
			if ( !r.bad ) {
				rp.issuing = qtrue;
				SV_ClientThink( n, &cmd );
				rp.issuing = qfalse;
			}
			break;
		case EV_BOTCMD:
			n = Think_Get( r, rp.lastBotCmd, &cmd );
			if ( !r.bad ) {
				SV_AIPadawan_ReplayCommand( n, &cmd );
			}
			break;
		case EV_BOTFRAME:
			n = rp.lastFrameTime + GetSigned( r );
			if ( bot_enable && gvm ) {
				Replay_Issue( BOTAI_START_FRAME, n );
			}
			break;
		case EV_CALL:
			Replay_CallEvent( r );
			break;
		case EV_FRAME: {
			int			time = rp.lastFrameTime + GetSigned( r );
			unsigned	players = (unsigned)Get32( r ), entities = (unsigned)Get32( r ), nowPlayers, nowEntities;

			svs.time += time - rp.lastFrameTime;
			rp.gameMsec += time - rp.lastFrameTime;
			sv.time = time;
			rp.lastFrameTime = time;
			Replay_Issue( GAME_RUN_FRAME, time );
			MV_FixSaberStealing();
			States_Hash( &nowPlayers, &nowEntities );
			rp.frames++;
			if ( nowPlayers != players || nowEntities != entities ) {
				if ( !rp.differ ) {
					rp.firstDiffer = rp.frames;
					Com_Printf( "gamereplay: frame %i (time %i) is not as recorded: %s\n", rp.frames, time,
						nowPlayers != players ? ( nowEntities != entities ? "players and entities" : "players" ) : "entities" );
				}
				rp.differ++;
			}
			if ( rp.statesFile.f ) {
				States_Write( rp.statesFile, rp.states );
			}
			return;
		}
		case EV_STATE:
			break;
		case EV_END:
		default:
			Replay_Stop( r.bad ? "the recording is cut off" : "the recording ended" );
			return;
		}
	}
}

/*
The server's frame while a recording is replayed: the recording's frames, as many as the time
allows (with sv_turbo, one each time the engine comes round, without waiting). Returns qtrue when
the frame is the replay's.
*/
qboolean SV_Replay_Frame( int msec ) {
	int frameMsec;

	if ( !rp.running ) {
		return qfalse;
	}
	frameMsec = 1000 / ( sv_fps->integer > 0 ? sv_fps->integer : 20 );
	sv.timeResidual += msec;
	while ( rp.running && sv.timeResidual >= frameMsec ) {
		sv.timeResidual -= frameMsec;
		Replay_Step();
	}
	return qtrue;
}

static intptr_t Replay_Call( int callnum, int a[12] ) {
	reader_t	r;
	intptr_t	ret;

	if ( !rp.priming && !rp.issuing && rp.depth == 0 ) {
		// the engine's own call: the level's start is the recording's, the rest come from the recording
		switch ( callnum ) {
		case GAME_INIT:
			if ( rp.armed ) {
				int n;

				for ( n = 2; n < MAX_CONFIGSTRINGS; n++ ) {		// the level starts with what the recording's did
					if ( sv.configstrings[n] && sv.configstrings[n][0] ) {
						SV_SetConfigstring( n, "" );
					}
				}
			}
			if ( !rp.armed || !Replay_UntilCall( CALL_INIT, r ) ) {
				Replay_Stop( "the recording does not start with a level" );
				break;
			}
			a[0] = Get32( r );
			a[1] = Get32( r );
			a[2] = Get32( r );
			sv.time = a[0];
			rp.lastFrameTime = a[0];
			break;
		case MVAPI_AFTER_INIT:
			if ( rp.armed && !Replay_UntilCall( CALL_AFTERINIT, r ) ) {
				Replay_Stop( "the recording does not start as this game code does" );
			}
			break;
		case GAME_SHUTDOWN:
			if ( rp.running ) {
				Replay_Stop( "the level ended" );
			}
			break;
		default:
			return 0;
		}
	}
	rp.depth++;
	ret = Game_Call( callnum, a );
	rp.depth--;
	return ret;
}

/*
Every call the server makes into the game code.
*/
intptr_t SV_GameCall( int callnum, int a0, int a1, int a2, int a3, int a4, int a5, int a6, int a7, int a8, int a9, int a10, int a11 ) {
	int a[12] = { a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11 };

	if ( SV_Replay_Active() ) {
		return Replay_Call( callnum, a );
	}
	if ( callnum == GAME_INIT && rec.depth == 0 ) {
		Rec_Begin( a0 );
	}
	return Rec_Call( callnum, a );
}

// does the recording's level begin with a restart of the level before?
static qboolean Replay_BeginsWithRestart( void ) {
	size_t		pos = rp.pos;
	qboolean	restart = qfalse;
	reader_t	r;

	for ( ;; ) {
		int type = Replay_Next( r );

		if ( type == EV_CVAR || type == EV_CONFIG ) {
			continue;
		}
		if ( type == EV_CALL && Get8( r ) == CALL_INIT ) {
			Get32( r );
			Get32( r );
			restart = (qboolean)( Get32( r ) != 0 && !r.bad );
		}
		break;
	}
	rp.pos = pos;
	return restart;
}

// a header line's value
static std::string Header_Value( const std::string &header, const char *key ) {
	std::string	find = std::string( "\n" ) + key + " ";
	size_t		at = ( "\n" + header ).find( find ), end;

	if ( at == std::string::npos ) {
		return "";
	}
	at += find.size() - 1;									// (the "\n" put in front is not in header)
	end = header.find( '\n', at );
	return header.substr( at, end == std::string::npos ? std::string::npos : end - at );
}

/*
gamereplay <name> [states] [quit]
*/
static void SV_GameReplay_f( void ) {
	char		name[MAX_OSPATH], map[MAX_QPATH], statesName[MAX_OSPATH];
	void		*buffer;
	int			len, i, headerLen, maxclients;
	reader_t	r;
	std::string	header;

	if ( Cmd_Argc() < 2 ) {
		Com_Printf( "Usage: gamereplay <name> [states] [observe] [quit]\n"
			"A recorded game (sv_gameRecord) again, from " REC_FOLDER "/<name>" REC_EXT " in the AI Padawans' folder. states:\n"
			"the players' and entities' states after each frame go to " REC_FOLDER "/<name>.states" REC_EXT ". observe: what\n"
			"each player saw and pressed, as a network is given it, goes to " REC_FOLDER "/<name>.obs. quit: the server quits\n"
			"when it ends.\n" );
		return;
	}
	if ( !com_dedicated->integer ) {
		Com_Printf( "gamereplay runs on a dedicated server: start the game with +set dedicated 1\n" );
		return;
	}
	Q_strncpyz( name, Cmd_Argv( 1 ), sizeof( name ) );
	if ( strstr( name, ".." ) || strchr( name, ':' ) ) {
		Com_Printf( "gamereplay: not a recording's name\n" );
		return;
	}
	for ( const char *folder : { REC_FOLDER "/", "recordings/" } ) {			// (and the folder of older versions)
		if ( !Q_stricmpn( name, folder, (int)strlen( folder ) ) ) {
			memmove( name, name + strlen( folder ), strlen( name + strlen( folder ) ) + 1 );
		}
	}
	COM_StripExtension( name, name, sizeof( name ) );

	Replay_Stop( "another recording is asked for" );
	rp.quit = rp.writeStates = rp.observe = qfalse;
	for ( i = 2; i < Cmd_Argc(); i++ ) {
		if ( !Q_stricmp( Cmd_Argv( i ), "quit" ) ) {
			rp.quit = qtrue;
		} else if ( !Q_stricmp( Cmd_Argv( i ), "states" ) ) {
			rp.writeStates = qtrue;
		} else if ( !Q_stricmp( Cmd_Argv( i ), "observe" ) ) {
			rp.observe = qtrue;
		}
	}
	len = FS_AIPadawanReadFile( va( REC_FOLDER "/%s" REC_EXT, name ), &buffer );
	if ( len < 12 || !buffer ) {
		Com_Printf( "gamereplay: no recording " REC_FOLDER "/%s" REC_EXT "\n", name );
		if ( buffer ) {
			FS_FreeFile( buffer );
		}
		rp.armed = qtrue;									// (so that quit is honoured)
		Replay_Stop( "nothing to replay" );
		return;
	}
	rp.data.assign( (const byte *)buffer, (const byte *)buffer + len );
	FS_FreeFile( buffer );
	r.p = rp.data.data();
	r.end = r.p + rp.data.size();
	r.bad = qfalse;
	if ( memcmp( r.p, REC_MAGIC, 4 ) ) {
		rp.armed = qtrue;
		Replay_Stop( "not a recording of a game" );
		return;
	}
	r.p += 4;
	if ( Get32( r ) != REC_VERSION ) {
		rp.armed = qtrue;
		Replay_Stop( "a recording of another version" );
		return;
	}
	headerLen = Get32( r );
	if ( headerLen < 0 || headerLen > r.end - r.p ) {
		rp.armed = qtrue;
		Replay_Stop( "the recording is cut off" );
		return;
	}
	header.assign( (const char *)r.p, headerLen );
	rp.pos = ( r.p + headerLen ) - rp.data.data();
	Q_strncpyz( map, Header_Value( header, "map" ).c_str(), sizeof( map ) );
	maxclients = atoi( Header_Value( header, "maxclients" ).c_str() );
	if ( !map[0] || strchr( map, '\\' ) || FS_ReadFile( va( "maps/%s.bsp", map ), NULL ) == -1 ) {
		rp.armed = qtrue;
		Replay_Stop( va( "the recording's map is not here: %s", map ) );
		return;
	}
	if ( Header_Value( header, "engine" ) != Q3_VERSION ) {
		Com_Printf( "gamereplay: recorded by %s, this is %s: it may not come out the same\n",
			Header_Value( header, "engine" ).c_str(), Q3_VERSION );
	}

	// nobody is in a replay but the recording's players
	if ( com_sv_running->integer ) {
		for ( i = 0; i < sv_maxclients->integer; i++ ) {
			if ( svs.clients[i].state >= CS_CONNECTED ) {
				SV_DropClient( &svs.clients[i], "the server replays a recorded game" );
				svs.clients[i].state = CS_FREE;
			}
		}
	}
	Cvar_Get( "g_gametype", "0", CVAR_SERVERINFO | CVAR_USERINFO | CVAR_LATCH );
	Cvar_Set( "g_gametype", Header_Value( header, "gametype" ).c_str() );
	if ( maxclients >= 1 && maxclients <= MAX_CLIENTS ) {
		Cvar_SetLatched( "sv_maxclients", va( "%i", maxclients ) );
	}
	Cvar_Set( "sv_fps", Header_Value( header, "fps" ).c_str() );
	Cvar_Set( "bot_enable", Header_Value( header, "bots" ).c_str() );

	Q_strncpyz( rp.name, name, sizeof( rp.name ) );
	memset( rp.lastCmd, 0, sizeof( rp.lastCmd ) );
	memset( rp.lastBotCmd, 0, sizeof( rp.lastBotCmd ) );
	rp.frames = rp.differ = rp.firstDiffer = rp.gameMsec = 0;
	rp.depth = 0;
	rp.issuing = qfalse;
	Com_Printf( "gamereplay: %s (%s, recorded %s)\n", name, map, Header_Value( header, "date" ).c_str() );
	if ( Replay_BeginsWithRestart() ) {
		// The recording's level began as a restart of the level before it, which the game code does not
		// start as it starts a new map (the bots' library stays as it was). So the map is started as
		// itself first, then restarted as the server restarts a level: that restart is the recording's.
		rp.priming = qtrue;
		SV_SpawnServer( map, qtrue, eForceReload_NOTHING );
		rp.priming = qfalse;
		rp.armed = qtrue;
		sv.state = SS_LOADING;
		sv.restarting = qtrue;
		SV_RestartGameProgs();
		sv.state = SS_GAME;
		sv.restarting = qfalse;
	} else {
		rp.armed = qtrue;
		SV_SpawnServer( map, qtrue, eForceReload_NOTHING );
	}
	if ( !rp.armed ) {
		return;												// it stopped as the level started
	}
	if ( rp.writeStates ) {
		Com_sprintf( statesName, sizeof( statesName ), REC_FOLDER "/%s.states" REC_EXT, name );
		States_Clear( rp.states );
		Writer_Open( rp.statesFile, statesName, map, 1 );
	}
	if ( rp.observe ) {
		SV_AIPadawan_ObserveTo( va( REC_FOLDER "/%s.obs", name ) );
	}
	rp.armed = qfalse;
	rp.running = qtrue;
	rp.started = Sys_Milliseconds();
	sv.timeResidual = 0;
}

void SV_Record_Init( void ) {
	// a start line's and the console's alone: off at start, whatever a config says. It had a row in the menus and
	// was kept; a config that still has it on would record every game hosted, with no row left to turn it off.
	sv_gameRecord = Cvar_Get( "sv_gameRecord", "0", 0 );
	Cvar_Set( "sv_gameRecord", "0" );
	Com_StartupVariable( "sv_gameRecord" );
	sv_gameRecordFile = Cvar_Get( "sv_gameRecordFile", "", CVAR_ROM );
	// in the serverinfo, so that players know the game is recorded; 0 at start, whatever a config says
	sv_gameRecording = Cvar_Get( "sv_gameRecording", "0", CVAR_ROM | CVAR_SERVERINFO );
	Cvar_Set( "sv_gameRecording", "0" );
	sv_turbo = Cvar_Get( "sv_turbo", "0", CVAR_TEMP );
	Cmd_AddCommand( "gamereplay", SV_GameReplay_f );
}

/*
A dedicated server with sv_turbo runs its frames one after the other, each a frame's length of the
game's time: the length, or 0 when it keeps to the clock.
*/
int SV_Turbo( void ) {
	if ( !sv_turbo || !sv_turbo->integer || !com_dedicated->integer || !com_sv_running->integer ) {
		return 0;
	}
	return 1000 / ( sv_fps && sv_fps->integer > 0 ? sv_fps->integer : 20 );
}
