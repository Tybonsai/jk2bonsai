/*
AI Padawans: how this computer's player plays, on any server.

A network learns to play as people do from what they saw and pressed (qcommon/ai_padawan_obs.cpp).
A server makes that for the players of the games it hosts; this makes it for the player of this
client, on whatever server they play, from the snapshots the client is sent and the inputs it makes:
the same numbers a server would make for them. Every 50 ms of the game (a step) it notes what the
player saw, and with the next step what they pressed in between.

The file is me/<date>_<time>_<map>.obs in the AI Padawans' folder (fs_aiPadawanPath), one for each map
played.
It stays on this computer. Nothing is written for demos, for following another player, for
spectating, or for a match of less than 10 seconds of play.

  cl_ai_padawanRecord 1     how this computer's player plays is recorded (0: not)
*/

#include "client.h"
#include "../qcommon/ai_padawan_obs.h"

#include <vector>
#include <ctime>

#define ME_FOLDER		"me"				// in the AI Padawans' folder
#define ME_LEAST_STEPS	200				// 10 seconds of play: less is not written

typedef struct {
	int			time, msec;
	padObs_t	obs;
	padAct_t	act;
} meStep_t;

static cvar_t	*cl_ai_padawanRecord;
static cvar_t	*cl_ai_padawanRecording;
static cvar_t	*cl_ai_padawanShowView;

static struct {
	padFile_t				*file;
	std::vector<meStep_t>	waiting;			// the first steps, until there are enough to keep
	qboolean				stepOn;
	int						stepStart;
	padObs_t				obs;
	padInput_t				input;
	padMemory_t				memory;
	int						steps;
	int						firstTime, lastTime, client;
	long long				realStart;
	char					map[MAX_QPATH];
} me;

static const char *Me_ConfigString( int index ) {
	return cl.gameState.stringData + cl.gameState.stringOffsets[index];
}

static void Me_Open( void ) {
	qtime_t			t;
	char			name[MAX_OSPATH], map[MAX_QPATH], *c, extra[1024];
	fileHandle_t	f;

	Q_strncpyz( me.map, Info_ValueForKey( Me_ConfigString( CS_SERVERINFO ), "mapname" ), sizeof( me.map ) );
	Q_strncpyz( map, me.map[0] ? me.map : "map", sizeof( map ) );
	for ( c = map; *c; c++ ) {
		if ( !( ( *c >= 'a' && *c <= 'z' ) || ( *c >= 'A' && *c <= 'Z' ) || ( *c >= '0' && *c <= '9' ) || *c == '_' || *c == '-' ) ) {
			*c = '_';
		}
	}
	Com_RealTime( &t );
	Com_sprintf( name, sizeof( name ), ME_FOLDER "/%04i%02i%02i_%02i%02i%02i_%s.obs", 1900 + t.tm_year, t.tm_mon + 1, t.tm_mday,
		t.tm_hour, t.tm_min, t.tm_sec, map );
	Com_sprintf( extra, sizeof( extra ), "source client\nmap %s\nserver %s\nname %s\nclient %i\n", me.map, cls.servername,
		Cvar_VariableString( "name" ), clc.clientNum );
	f = FS_AIPadawanOpenWrite( name );
	me.file = PadFile_Open( f, name, extra );
	if ( !me.file ) {
		Com_Printf( S_COLOR_YELLOW "AI Padawans: %s cannot be written: how you play is not recorded\n", name );
		return;
	}
	Com_Printf( "AI Padawans: how you play is recorded to %s (cl_ai_padawanRecord)\n", name );
}

static void Me_Write( int time, int msec, const padObs_t &obs, const padAct_t &act ) {
	if ( !me.steps ) {
		me.firstTime = time;
		me.realStart = (long long)::time( NULL );
		me.client = clc.clientNum;
	}
	me.lastTime = time + msec;
	me.steps++;
	if ( me.file ) {
		PadFile_Step( me.file, time, clc.clientNum, PAD_FLAG_OWN, msec, obs, act, NULL );
		return;
	}
	me.waiting.push_back( { time, msec, obs, act } );
	if ( (int)me.waiting.size() < ME_LEAST_STEPS ) {
		return;
	}
	Me_Open();
	for ( const meStep_t &s : me.waiting ) {
		if ( me.file ) {
			PadFile_Step( me.file, s.time, clc.clientNum, PAD_FLAG_OWN, s.msec, s.obs, s.act, NULL );
		}
	}
	me.waiting.clear();
	me.waiting.shrink_to_fit();
}

// whether how you play is recorded now, for the game code's eye over your head (cl_ai_padawanRecording)
static void Me_Recording( qboolean on ) {
	if ( cl_ai_padawanRecording && cl_ai_padawanRecording->integer != (int)on ) {
		Cvar_Set( "cl_ai_padawanRecording", on ? "1" : "0" );
	}
}

// the end of a match (a new map, a disconnect, the game closing, recording turned off)
void CL_AIPadawan_Stop( void ) {
	if ( me.file ) {
		char	name[MAX_OSPATH];
		int		steps;

		Q_strncpyz( name, PadFile_Name( me.file ), sizeof( name ) );
		steps = PadFile_Close( me.file );
		Com_Printf( "AI Padawans: %.1f minutes of how you played are in %s\n", steps * PAD_STEP_MSEC / 60000.0f, name );
		CL_AIPadawanPlay_AddOwn( name, me.client, me.firstTime, me.lastTime, steps * PAD_STEP_MSEC, me.realStart );
		if ( steps > 0 ) {
			CL_AIPadawanTrain_NewPlay();
		}
	}
	me.file = NULL;
	me.waiting.clear();
	me.waiting.shrink_to_fit();
	me.stepOn = qfalse;
	me.steps = 0;
	memset( &me.memory, 0, sizeof( me.memory ) );
	me.input.haveLast = qfalse;
	Me_Recording( qfalse );
}

// a new gamestate: a new match, perhaps on another map
void CL_AIPadawan_Gamestate( void ) {
	CL_AIPadawan_Stop();
}

// every input this client makes
void CL_AIPadawan_Command( const usercmd_t *cmd ) {
	if ( !cl_ai_padawanRecord || !cl_ai_padawanRecord->integer || clc.demoplaying ) {
		return;
	}
	PadInput_Add( me.input, cmd, me.stepOn );
}

static qboolean Me_Playing( void ) {
	const playerState_t *ps = &cl.snap.ps;

	return (qboolean)( cls.state == CA_ACTIVE && cl.snap.valid && !( cl.snap.snapFlags & SNAPFLAG_NOT_ACTIVE )
		&& ps->clientNum == clc.clientNum && !( ps->pm_flags & PMF_FOLLOW )
		&& ps->persistant[PERS_TEAM] != TEAM_SPECTATOR && ps->pm_type != PM_SPECTATOR
		&& ps->pm_type != PM_INTERMISSION && ps->pm_type != PM_SPINTERMISSION );
}

// a new snapshot: the step that is over is written, and a new one begins with what the player sees now
void CL_AIPadawan_Snapshot( void ) {
	const int	now = cl.snap.serverTime;
	qboolean	playing;

	if ( !cl_ai_padawanRecord || clc.demoplaying ) {
		Me_Recording( qfalse );
		return;
	}
	if ( !cl_ai_padawanRecord->integer ) {
		if ( me.file || me.steps ) {
			CL_AIPadawan_Stop();
		}
		Me_Recording( qfalse );
		return;
	}
	playing = Me_Playing();
	Me_Recording( playing );
	if ( me.stepOn && ( !playing || now - me.stepStart >= PAD_STEP_MSEC || now < me.stepStart ) ) {
		if ( me.input.cmds > 0 && now > me.stepStart ) {
			padAct_t act;

			PadInput_Pressed( me.input, now - me.stepStart, act );
			Me_Write( me.stepStart, now - me.stepStart, me.obs, act );
		}
		me.stepOn = qfalse;
	}
	if ( !playing || me.stepOn ) {
		return;
	}
	{
		static const entityState_t	*ents[MAX_PARSE_ENTITIES];
		byte				areaBits[MAX_MAP_AREA_BYTES];
		char				map[MAX_QPATH];
		padView_t			v;
		int					i;

		v.time = now;
		v.gametype = atoi( Info_ValueForKey( Me_ConfigString( CS_SERVERINFO ), "g_gametype" ) );
		Q_strncpyz( map, Info_ValueForKey( Me_ConfigString( CS_SERVERINFO ), "mapname" ), sizeof( map ) );
		v.map = map;
		v.ps = &cl.snap.ps;
		v.numEnts = cl.snap.numEntities < MAX_PARSE_ENTITIES ? cl.snap.numEntities : MAX_PARSE_ENTITIES;
		for ( i = 0; i < v.numEnts; i++ ) {
			ents[i] = &cl.parseEntities[( cl.snap.parseEntitiesNum + i ) & ( MAX_PARSE_ENTITIES - 1 )];
		}
		v.ents = ents;
		for ( i = 0; i < MAX_MAP_AREA_BYTES; i++ ) {
			areaBits[i] = (byte)~cl.snap.areamask[i];			// (the snapshot's bit is set where an area is hidden)
		}
		v.areaBits = areaBits;
		for ( i = 0; i < MAX_CLIENTS; i++ ) {
			v.team[i] = PadObs_Team( Me_ConfigString( CS_PLAYERS + i ) );
		}
		me.stepOn = qtrue;
		me.stepStart = now;
		PadInput_Begin( me.input );
		PadObs_Make( v, me.memory, me.obs );
	}
}

/*
cl_ai_padawanShowView 1: what an AI Padawan's depth view sees from this player, drawn over the game (version 4 of
what a bot sees: ai_padawan_obs.h PadObs_View): a mark where each trace ended, by what it hit (green a floor, orange
a wall, blue the sky, red lava or slime, grey nothing in reach), and the ground probe's points (yellow a floor,
magenta none, white blocked). Measured from the snapshot's player state, as a recording is.
*/
static refdef_t	viewScene;
static int		viewSceneTime;

void CL_AIPadawan_ViewScene( const refdef_t *fd ) {
	if ( cl_ai_padawanShowView && cl_ai_padawanShowView->integer && !( fd->rdflags & RDF_NOWORLDMODEL ) ) {
		viewScene = *fd;
		viewSceneTime = cls.realtime;
	}
}

void CL_AIPadawan_DrawView( void ) {
	static const float	colour[5][4] = { { 0.6f, 0.6f, 0.6f, 0.9f }, { 0.2f, 1, 0.3f, 0.95f }, { 1, 0.55f, 0.1f, 0.95f },
		{ 0.3f, 0.6f, 1, 0.95f }, { 1, 0.1f, 0.1f, 1 } };
	static const float	probe[3][4] = { { 1, 1, 0.2f, 1 }, { 1, 0.2f, 1, 1 }, { 1, 1, 1, 1 } };
	float				out[SF_COUNT_V4 - SF_VIEW], sx = 640.0f / cls.glconfig.vidWidth, sy = 480.0f / cls.glconfig.vidHeight;
	vec3_t				ends[PAD_VIEW_RAYS + PAD_PROBES];
	int					kinds[PAD_VIEW_RAYS + PAD_PROBES], i;

	if ( !cl_ai_padawanShowView || !cl_ai_padawanShowView->integer || !cl.snap.valid || cls.realtime - viewSceneTime > 200 ) {
		return;
	}
	PadObs_View( cl.snap.ps.origin, cl.snap.ps.viewangles, (float)cl.snap.ps.viewheight, cl.snap.ps.velocity, out, ends, kinds );
	for ( i = 0; i < PAD_VIEW_RAYS + PAD_PROBES; i++ ) {
		const refdef_t	&fd = viewScene;
		vec3_t			d;
		float			x, y, z, px, py, size;

		VectorSubtract( ends[i], fd.vieworg, d );
		x = DotProduct( d, fd.viewaxis[0] );
		y = DotProduct( d, fd.viewaxis[1] );
		z = DotProduct( d, fd.viewaxis[2] );
		if ( x < 4.0f ) {
			continue;
		}
		px = fd.x + fd.width * 0.5f * ( 1.0f - y / x / tanf( DEG2RAD( fd.fov_x * 0.5f ) ) );
		py = fd.y + fd.height * 0.5f * ( 1.0f - z / x / tanf( DEG2RAD( fd.fov_y * 0.5f ) ) );
		size = i < PAD_VIEW_RAYS ? 7.0f : 10.0f;
		SCR_FillRect( px * sx - size * 0.5f, py * sy - size * 0.5f, size, size,
			i < PAD_VIEW_RAYS ? colour[kinds[i]] : probe[kinds[i] == PVK_FLOOR ? 0 : kinds[i] == PVK_NOTHING ? 1 : 2] );
	}
}

void CL_AIPadawan_Init( void ) {
	cl_ai_padawanRecord = Cvar_Get( "cl_ai_padawanRecord", "1", CVAR_ARCHIVE );
	cl_ai_padawanRecording = Cvar_Get( "cl_ai_padawanRecording", "0", CVAR_ROM );
	cl_ai_padawanShowView = Cvar_Get( "cl_ai_padawanShowView", "0", CVAR_TEMP );
	CL_AIPadawanPlay_Init();
}
