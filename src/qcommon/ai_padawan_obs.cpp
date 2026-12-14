/*
What a player sees and does, as AI Padawans learn it.

What it sees (an observation) is made every 50 ms of the game (a step), measured from the player
itself: its own state, the players and things around it that it could see, a few traces for walls
and drops. What it does (an action) is the fields of usercmd_t: which way it moves, how far it
turns, which buttons it holds.

It is made only from what a client is sent in a snapshot: its own player state, the entity states
of what is near, the areas it can see into, and the configstrings. So the server makes it for bots
and for the players of the games it hosts, and a client makes it for its own player on any server,
and both are the same numbers: a network learns from exactly what it will be given in a game.
Walls and sight are traced against the map only (the collision map, which both have), never other
entities.

An observations file holds a step for each player: what it saw, and what it pressed in that step.
*/

#include "qcommon.h"
#include "cm_public.h"
#include "../game/bg_public.h"
#include "ai_padawan_obs.h"

#include <cmath>
#include <vector>
#include <algorithm>
#include <zlib.h>

#define OBS_MAGIC		"JKPO"
#define OBS_FILE_VERSION	2			// of the file: 2, its records in one zlib stream (what they hold: the spec's "obs" line)

// ---------------------------------------------------------------------------------------------
// what an observation and an action are made of

// a number that names something (a weapon, an animation) is looked up in a table of the network's
const padTable_t padTables[T_COUNT] = {
	{ "weapon", 32 }, { "weaponstate", 8 }, { "sabermove", 256 }, { "saberblocked", 32 }, { "anim", 2048 },
	{ "stance", 8 }, { "forcepower", 32 }, { "handextend", 16 }, { "pmtype", 8 }, { "gametype", 16 },
	{ "team", 4 }, { "forceside", 4 }, { "movedir", 8 }, { "etype", 32 }, { "item", 128 }, { "map", 64 }
};

const padCat_t padSelfCats[SC_COUNT] = {
	{ "weapon", T_WEAPON }, { "weaponstate", T_WEAPONSTATE }, { "sabermove", T_SABERMOVE },
	{ "saberblocked", T_SABERBLOCKED }, { "torsoanim", T_ANIM }, { "legsanim", T_ANIM }, { "stance", T_STANCE },
	{ "forcesel", T_FORCEPOWER }, { "handextend", T_HANDEXTEND }, { "pmtype", T_PMTYPE }, { "gametype", T_GAMETYPE },
	{ "team", T_TEAM }, { "forceside", T_FORCESIDE }, { "movedir", T_MOVEDIR }, { "map", T_MAP }
};

const padCat_t padEntCats[EC_COUNT] = {
	{ "etype", T_ETYPE }, { "weapon", T_WEAPON }, { "sabermove", T_SABERMOVE }, { "torsoanim", T_ANIM },
	{ "legsanim", T_ANIM }, { "stance", T_STANCE }, { "item", T_ITEM }, { "weaponstate", T_WEAPONSTATE }
};

// how far it turns in a step, in degrees: the choices
const float padYaw[PAD_YAWS] = { -80, -54, -36, -24, -15, -9, -5, -2.5f, -1, -0.3f, 0, 0.3f, 1, 2.5f, 5, 9, 15, 24, 36, 54, 80 };
const float padPitch[PAD_PITCHES] = { -40, -20, -10, -5, -2.5f, -1, -0.3f, 0, 0.3f, 1, 2.5f, 5, 10, 20, 40 };

const padHead_t padHeads[AH_COUNT] = {
	{ "forward", 3, NULL }, { "right", 3, NULL }, { "up", 3, NULL }, { "yaw", PAD_YAWS, padYaw },
	{ "pitch", PAD_PITCHES, padPitch }, { "gencmd", 32, NULL }, { "weapon", 32, NULL }, { "forcesel", 32, NULL }
};

const padButton_t padButtons[PAD_BUTTONS] = {
	{ "attack", BUTTON_ATTACK }, { "altattack", BUTTON_ALT_ATTACK }, { "use", BUTTON_USE }, { "walking", BUTTON_WALKING },
	{ "forcepower", BUTTON_FORCEPOWER }, { "grip", BUTTON_FORCEGRIP }, { "lightning", BUTTON_FORCE_LIGHTNING },
	{ "drain", BUTTON_FORCE_DRAIN }
};

/*
The text that says what an observation and an action are made of, for each version this engine makes.
Version 3 adds numbers at the end of each part of version 2 (its own numbers, its names, a thing's
numbers) and a table: so a network made for version 2 is given the first numbers of each part.
*/
static std::string	specText[PAD_OBS_VERSION + 1];
static unsigned		specHash[PAD_OBS_VERSION + 1];

static void Spec_Line( std::string &text, const char *fmt, ... ) {
	va_list	args;
	char	line[512];

	va_start( args, fmt );
	Q_vsnprintf( line, sizeof( line ), fmt, args );
	va_end( args );
	text += line;
	text += "\n";
}

static void Spec_Floats( std::string &text, const char *kind, const char *name, int n ) {
	int i;

	for ( i = 0; i < n; i++ ) {
		Spec_Line( text, "%s %s%i", kind, name, i );
	}
}

static void Spec_Make( int version ) {
	static const char *self[] = { "health", "armor", "force", "velforward", "velright", "velup", "pitch", "onground",
		"ducked", "weapontime", "torsotimer", "legstimer", "holstered", "saberinflight", "saberlock", "chain", "duel",
		"dead", "speed", "ragerecovery", "electrified", "fallingtodeath", "gravity", "zoomed", "jumplevel", "seelevel" };
	static const char *place[] = { "placed", "posx", "posy", "posz", "mapyawsin", "mapyawcos" };
	static const char *ent[] = { "seen", "age", "forward", "right", "up", "distance", "near", "bearingsin", "bearingcos",
		"pitchoff", "velforward", "velright", "velup", "facingsin", "facingcos", "itspitch", "player", "sameteam",
		"duelpartner", "dead", "holstered", "saberinflight", "onground", "saberlocked", "induel", "electrified" };
	const int	tables = version >= 3 ? T_COUNT : T_MAP;
	const int	selfCats = version >= 3 ? SC_COUNT : SC_COUNT_V2;
	std::string	&text = specText[version];
	int			i, j;
	const char	*p;

	static_assert( ARRAY_LEN( self ) == SF_POWERSACTIVE, "a name for each of its own numbers" );
	static const char *view[] = { "dist", "height", "floor", "wall", "sky", "hazard" };
	static const char *probe[] = { "height", "nofloor", "blocked" };
	static_assert( ARRAY_LEN( place ) == SF_COUNT_V3 - SF_PLACED, "a name for each number of its place" );
	static_assert( ARRAY_LEN( view ) == PAD_VIEW_NUMS && ARRAY_LEN( probe ) == PAD_PROBE_NUMS, "a name for each number of a trace" );
	static_assert( ARRAY_LEN( ent ) == EF_POWERSACTIVE, "a name for each number of a thing" );
	text.clear();
	Spec_Line( text, "obs %i", version );
	Spec_Line( text, "step %i", PAD_STEP_MSEC );
	Spec_Line( text, "slots %i", PAD_SLOTS );
	for ( i = 0; i < tables; i++ ) {
		Spec_Line( text, "table %s %i", padTables[i].name, padTables[i].size );
	}
	for ( i = 0; i < (int)ARRAY_LEN( self ); i++ ) {
		Spec_Line( text, "selffloat %s", self[i] );
	}
	Spec_Floats( text, "selffloat", "poweractive", NUM_FORCE_POWERS );
	Spec_Floats( text, "selffloat", "powerknown", NUM_FORCE_POWERS );
	Spec_Floats( text, "selffloat", "ammo", 10 );
	Spec_Floats( text, "selffloat", "hasweapon", 16 );
	Spec_Floats( text, "selffloat", "wall", 8 );
	Spec_Floats( text, "selffloat", "drop", 8 );
	Spec_Line( text, "selffloat floor" );
	Spec_Line( text, "selffloat ceiling" );
	for ( i = 0; version >= 3 && i < (int)ARRAY_LEN( place ); i++ ) {
		Spec_Line( text, "selffloat %s", place[i] );
	}
	for ( i = 0; version >= 4 && i < PAD_VIEW_RAYS; i++ ) {
		for ( j = 0; j < PAD_VIEW_NUMS; j++ ) {
			Spec_Line( text, "selffloat view%i%s", i, view[j] );
		}
	}
	for ( i = 0; version >= 4 && i < PAD_PROBES; i++ ) {
		for ( j = 0; j < PAD_PROBE_NUMS; j++ ) {
			Spec_Line( text, "selffloat probe%i%s", i, probe[j] );
		}
	}
	static const char *fight[] = { "hurt", "hurtfromsin", "hurtfromcos", "hurtpitch", "hurtcount", "lockleft",
		"lockadvance", "knockback", "pmtime", "dodge", "blockednow", "saberhitnow", "throwndist", "canthrow", "onmover" };
	static_assert( ARRAY_LEN( fight ) == SF_HOLDABLES - SF_FIGHT, "a name for each number of the fight" );
	for ( i = 0; version >= 5 && i < (int)ARRAY_LEN( fight ); i++ ) {
		Spec_Line( text, "selffloat %s", fight[i] );
	}
	if ( version >= 5 ) {
		Spec_Floats( text, "selffloat", "holdable", PAD_HOLDABLES );
	}
	for ( i = 0; i < selfCats; i++ ) {
		Spec_Line( text, "selfcat %s %s", padSelfCats[i].name, padTables[padSelfCats[i].table].name );
	}
	for ( i = 0; i < (int)ARRAY_LEN( ent ); i++ ) {
		Spec_Line( text, "entfloat %s", ent[i] );
	}
	Spec_Floats( text, "entfloat", "poweractive", NUM_FORCE_POWERS );
	if ( version >= 3 ) {
		Spec_Line( text, "entfloat heard" );
	}
	if ( version >= 5 ) {
		Spec_Line( text, "entfloat blockednow" );
		Spec_Line( text, "entfloat saberhitnow" );
		Spec_Line( text, "entfloat thrownsaber" );
		Spec_Line( text, "entfloat mine" );
	}
	for ( i = 0; i < EC_COUNT; i++ ) {
		Spec_Line( text, "entcat %s %s", padEntCats[i].name, padTables[padEntCats[i].table].name );
	}
	for ( i = 0; i < AH_COUNT; i++ ) {
		std::string values;

		for ( j = 0; padHeads[i].values && j < padHeads[i].size; j++ ) {
			values += va( " %g", padHeads[i].values[j] );
		}
		Spec_Line( text, "choice %s %i%s", padHeads[i].name, padHeads[i].size, values.c_str() );
	}
	for ( i = 0; i < PAD_BUTTONS; i++ ) {
		Spec_Line( text, "button %s %i", padButtons[i].name, padButtons[i].bit );
	}
	specHash[version] = 2166136261u;
	for ( p = text.c_str(); *p; p++ ) {
		specHash[version] = ( specHash[version] ^ (byte)*p ) * 16777619u;
	}
}

const std::string &PadSpec_Text( int version ) {
	if ( version < PAD_OBS_OLDEST || version > PAD_OBS_VERSION ) {
		version = PAD_OBS_VERSION;
	}
	if ( specText[version].empty() ) {
		Spec_Make( version );
	}
	return specText[version];
}

unsigned PadSpec_Hash( int version ) {
	if ( version < PAD_OBS_OLDEST || version > PAD_OBS_VERSION ) {
		version = PAD_OBS_VERSION;
	}
	PadSpec_Text( version );
	return specHash[version];
}

int PadSpec_Version( unsigned hash ) {
	int version;

	for ( version = PAD_OBS_VERSION; version >= PAD_OBS_OLDEST; version-- ) {
		if ( PadSpec_Hash( version ) == hash ) {
			return version;
		}
	}
	return 0;
}

// ---------------------------------------------------------------------------------------------
// what it sees

static float Clampf( float v, float lo, float hi ) {
	return v < lo ? lo : ( v > hi ? hi : v );
}

static int Clampi( int v, int size ) {
	return v < 0 ? 0 : ( v >= size ? size - 1 : v );
}

// how far a line goes through the map (0 to 1)
static float Obs_Trace( const vec3_t from, const vec3_t to, int mask ) {
	trace_t tr;

	CM_BoxTrace( &tr, from, to, vec3_origin, vec3_origin, 0, mask, qfalse );
	return tr.startsolid ? 0.0f : tr.fraction;
}

/*
The depth view (version 4): traces from its eyes across what it faces (PAD_VIEW_COLS across PAD_VIEW_WIDE degrees,
PAD_VIEW_ROWS from PAD_VIEW_DOWN below its view to PAD_VIEW_UP above, the lowest row first, each row from its left),
then PAD_VIEW_AROUND level ones to its left, right and behind. Each tells how far it went (of PAD_VIEW_FAR), how high
it ended against its feet (in PAD_VIEW_HEIGHT), and what it hit: a floor it can stand on, a wall or a slope too steep,
the sky, lava or slime, or nothing in reach (all three 0). Then the ground probe: PAD_PROBES points along its way (where
it moves, standing still where it faces): the floor's height under each against its feet, no floor there (a pit, the
sky of a map's void, lava), or a wall before it. Against the map only, as the walls are, so a client sees what the server sees.
*/
static const float padProbeAt[PAD_PROBES] = { 32, 64, 128, 192, 256, 320, 384, 512 };

static int Obs_Kind( const trace_t &tr ) {
	if ( tr.startsolid ) {
		return PVK_WALL;
	}
	if ( tr.fraction >= 1.0f ) {
		return PVK_NOTHING;
	}
	if ( tr.contents & ( CONTENTS_LAVA | CONTENTS_SLIME ) ) {
		return PVK_HAZARD;
	}
	if ( tr.surfaceFlags & SURF_SKY ) {
		return PVK_SKY;
	}
	return tr.plane.normal[2] >= 0.7f ? PVK_FLOOR : PVK_WALL;
}

void PadObs_View( const vec3_t origin, const vec3_t viewangles, float viewheight, const vec3_t velocity, float *out,
	vec3_t *ends, int *kinds ) {
	const int	solid = CONTENTS_SOLID | CONTENTS_PLAYERCLIP, seen = solid | CONTENTS_LAVA | CONTENTS_SLIME;
	const float	feet = origin[2] + DEFAULT_MINS_2;
	vec3_t		eye, dir, end, a, top;
	trace_t		tr;
	int			r, c, i, k;

	VectorCopy( origin, eye );
	eye[2] += viewheight;
	for ( i = 0; i < PAD_VIEW_RAYS; i++ ) {
		float *v = out + i * PAD_VIEW_NUMS;

		if ( i < PAD_VIEW_COLS * PAD_VIEW_ROWS ) {
			r = i / PAD_VIEW_COLS;
			c = i % PAD_VIEW_COLS;
			a[PITCH] = viewangles[PITCH] - ( -PAD_VIEW_DOWN + r * ( PAD_VIEW_UP + PAD_VIEW_DOWN ) / ( PAD_VIEW_ROWS - 1 ) );
			a[YAW] = viewangles[YAW] + PAD_VIEW_WIDE * 0.5f - c * PAD_VIEW_WIDE / ( PAD_VIEW_COLS - 1 );
		} else {
			static const float around[PAD_VIEW_AROUND] = { 90, -90, 150, -150 };

			a[PITCH] = 10;
			a[YAW] = viewangles[YAW] + around[i - PAD_VIEW_COLS * PAD_VIEW_ROWS];
		}
		a[PITCH] = Clampf( a[PITCH], -89, 89 );
		a[ROLL] = 0;
		AngleVectors( a, dir, NULL, NULL );
		VectorMA( eye, PAD_VIEW_FAR, dir, end );
		CM_BoxTrace( &tr, eye, end, vec3_origin, vec3_origin, 0, seen, qfalse );
		k = Obs_Kind( tr );
		memset( v, 0, sizeof( float ) * PAD_VIEW_NUMS );
		v[PV_DIST] = tr.startsolid ? 0.0f : tr.fraction;
		if ( k != PVK_NOTHING ) {
			v[PV_HEIGHT] = Clampf( ( tr.endpos[2] - feet ) / PAD_VIEW_HEIGHT, -8, 8 );
			v[PV_FLOOR + k - PVK_FLOOR] = 1;
		}
		if ( ends ) {
			VectorCopy( tr.endpos, ends[i] );
			kinds[i] = k;
		}
	}

	// the ground probe
	{
		vec3_t	flat, from, at;
		float	speed = sqrtf( velocity[0] * velocity[0] + velocity[1] * velocity[1] ), *p = out + PAD_VIEW_RAYS * PAD_VIEW_NUMS;
		bool	blocked = false;

		if ( speed > 60.0f ) {
			VectorSet( flat, velocity[0] / speed, velocity[1] / speed, 0 );
		} else {
			VectorSet( a, 0, viewangles[YAW], 0 );
			AngleVectors( a, flat, NULL, NULL );
		}
		VectorCopy( origin, top );
		top[2] += 16.0f;			// 40 above its feet: over a step, under a rail
		for ( i = 0; i < PAD_PROBES; i++ ) {
			float *v = p + i * PAD_PROBE_NUMS;

			memset( v, 0, sizeof( float ) * PAD_PROBE_NUMS );
			VectorMA( top, padProbeAt[i], flat, at );
			if ( !blocked ) {
				CM_BoxTrace( &tr, top, at, vec3_origin, vec3_origin, 0, solid, qfalse );
				blocked = tr.startsolid || tr.fraction < 1.0f;
			}
			if ( blocked ) {
				v[PP_BLOCKED] = 1;
				if ( ends ) {
					VectorCopy( at, ends[PAD_VIEW_RAYS + i] );
					kinds[PAD_VIEW_RAYS + i] = PVK_WALL;
				}
				continue;
			}
			VectorCopy( at, from );
			VectorCopy( at, end );
			end[2] -= 1024.0f + 64.0f;
			CM_BoxTrace( &tr, from, end, vec3_origin, vec3_origin, 0, seen, qfalse );
			// no floor: nothing below in reach, lava or slime, or the sky (a map's void below its edges)
			if ( tr.fraction >= 1.0f || ( tr.contents & ( CONTENTS_LAVA | CONTENTS_SLIME ) ) || ( tr.surfaceFlags & SURF_SKY ) ) {
				v[PP_NOFLOOR] = 1;
				v[PP_HEIGHT] = tr.fraction >= 1.0f ? -8.0f : Clampf( ( tr.endpos[2] - feet ) / PAD_VIEW_HEIGHT, -8, 8 );
			} else {
				v[PP_HEIGHT] = Clampf( ( tr.endpos[2] - feet ) / PAD_VIEW_HEIGHT, -8, 8 );
			}
			if ( ends ) {
				VectorCopy( tr.endpos, ends[PAD_VIEW_RAYS + i] );
				kinds[PAD_VIEW_RAYS + i] = v[PP_NOFLOOR] ? PVK_NOTHING : PVK_FLOOR;
			}
		}
	}
}

void PadObs_Room( const vec3_t origin, float yaw, float *out ) {
	const int	solid = CONTENTS_SOLID | CONTENTS_PLAYERCLIP, below = solid | CONTENTS_LAVA | CONTENTS_SLIME;
	const float	step = 32.0f;
	vec3_t		a, dir, at, next, down;
	trace_t		tr;
	int			i, k;

	for ( i = 0; i < 8; i++ ) {
		float run = 0;

		VectorSet( a, 0, yaw + i * 45.0f, 0 );
		AngleVectors( a, dir, NULL, NULL );
		VectorCopy( origin, at );
		for ( k = 1; k * step <= PAD_ROOM_FAR; k++ ) {
			VectorMA( at, step, dir, next );
			CM_BoxTrace( &tr, at, next, vec3_origin, vec3_origin, 0, solid, qfalse );
			if ( tr.startsolid || tr.fraction < 1.0f ) {
				run += step * ( tr.startsolid ? 0.0f : tr.fraction );
				break;
			}
			VectorCopy( next, down );
			down[2] -= PAD_ROOM_DROP - DEFAULT_MINS_2;
			CM_BoxTrace( &tr, next, down, vec3_origin, vec3_origin, 0, below, qfalse );
			if ( tr.fraction >= 1.0f || ( tr.contents & ( CONTENTS_LAVA | CONTENTS_SLIME ) ) || ( tr.surfaceFlags & SURF_SKY ) ) {
				break;			// a drop: it runs to the edge, not over it
			}
			run += step;
			VectorCopy( tr.endpos, at );
			at[2] -= DEFAULT_MINS_2;		// stood on that floor
		}
		out[i] = Clampf( run / PAD_ROOM_FAR, 0, 1 );
	}
}

typedef struct {
	const byte	*pvs;
	const byte	*areaBits;
	vec3_t		eye;
} padSight_t;

// could it see that point: in its potentially visible set, in an area it sees into, and no wall between
static qboolean Obs_Sees( const padSight_t &s, const vec3_t point ) {
	int leaf = CM_PointLeafnum( point ), cluster = CM_LeafCluster( leaf ), area = CM_LeafArea( leaf );

	if ( cluster < 0 ) {
		return qfalse;
	}
	if ( s.pvs && !( s.pvs[cluster >> 3] & ( 1 << ( cluster & 7 ) ) ) ) {
		return qfalse;
	}
	if ( area >= 0 && s.areaBits && !( s.areaBits[area >> 3] & ( 1 << ( area & 7 ) ) ) ) {
		return qfalse;
	}
	return (qboolean)( Obs_Trace( s.eye, point, CONTENTS_SOLID ) >= 1.0f );
}

// where a thing is at a time, and how it moves (as the game's own trajectories go)
static void Obs_Evaluate( const trajectory_t *tr, int time, vec3_t origin, vec3_t velocity ) {
	float t = ( time - tr->trTime ) * 0.001f;

	VectorCopy( tr->trBase, origin );
	VectorClear( velocity );
	switch ( tr->trType ) {
	case TR_LINEAR:
		VectorMA( tr->trBase, t, tr->trDelta, origin );
		VectorCopy( tr->trDelta, velocity );
		break;
	case TR_LINEAR_STOP:
		if ( time > tr->trTime + tr->trDuration ) {
			t = tr->trDuration * 0.001f;
		} else {
			VectorCopy( tr->trDelta, velocity );
		}
		VectorMA( tr->trBase, t < 0 ? 0 : t, tr->trDelta, origin );
		break;
	case TR_GRAVITY:
		VectorMA( tr->trBase, t, tr->trDelta, origin );
		origin[2] -= 0.5f * DEFAULT_GRAVITY * t * t;
		VectorCopy( tr->trDelta, velocity );
		velocity[2] -= DEFAULT_GRAVITY * t;
		break;
	case TR_INTERPOLATE:
		VectorCopy( tr->trDelta, velocity );			// (a player's: its velocity)
		break;
	default:
		break;
	}
}

// is the observer in that player's mind trick (it does not see them)?
static qboolean Obs_Tricked( int num, const entityState_t *other ) {
	int bits;

	if ( !( other->forcePowersActive & ( 1 << FP_TELEPATHY ) ) ) {
		return qfalse;
	}
	bits = num < 16 ? other->trickedentindex : num < 32 ? other->trickedentindex2
		: num < 48 ? other->trickedentindex3 : other->trickedentindex4;
	return (qboolean)( ( bits >> ( num & 15 ) ) & 1 );
}

typedef struct {
	int						num;
	float					dist;
	qboolean				player, seen, heard;
	vec3_t					origin, velocity;
	const entityState_t		*ent;
} padThing_t;

// where a thing is and how it moves, as the player has it: in front, to its right, above
static void Obs_Place( float *f, const vec3_t eye, const float *angles, const vec3_t forward, const vec3_t right,
	const vec3_t ownVel, const vec3_t origin, const vec3_t velocity ) {
	vec3_t	d, v;
	float	flat, dist, yawTo, pitchTo;

	VectorSubtract( origin, eye, d );
	flat = sqrtf( d[0] * d[0] + d[1] * d[1] );
	dist = VectorLength( d );
	f[EF_FORWARD] = Clampf( DotProduct( d, forward ) / 1024.0f, -4, 4 );
	f[EF_RIGHT] = Clampf( DotProduct( d, right ) / 1024.0f, -4, 4 );
	f[EF_UP] = Clampf( d[2] / 512.0f, -4, 4 );
	f[EF_DISTANCE] = Clampf( dist / 1024.0f, 0, 4 );
	f[EF_NEAR] = Clampf( dist / 256.0f, 0, 1 );
	yawTo = flat > 0.01f ? RAD2DEG( atan2f( d[1], d[0] ) ) : angles[YAW];
	pitchTo = dist > 0.01f ? -RAD2DEG( atan2f( d[2], flat ) ) : 0;
	f[EF_BEARING_SIN] = sinf( DEG2RAD( AngleSubtract( yawTo, angles[YAW] ) ) );
	f[EF_BEARING_COS] = cosf( DEG2RAD( AngleSubtract( yawTo, angles[YAW] ) ) );
	f[EF_PITCH_OFF] = Clampf( AngleSubtract( pitchTo, angles[PITCH] ) / 90.0f, -2, 2 );
	VectorSubtract( velocity, ownVel, v );
	f[EF_VEL_FORWARD] = Clampf( DotProduct( v, forward ) / 300.0f, -4, 4 );
	f[EF_VEL_RIGHT] = Clampf( DotProduct( v, right ) / 300.0f, -4, 4 );
	f[EF_VEL_UP] = Clampf( v[2] / 300.0f, -4, 4 );
}

/*
How far off a player's sounds are heard (0: it makes none a player would hear): a shot or a force power
being used carries furthest (about where the game's sounds fade out), then whatever the game plays an
event for (a footstep, a jump, a hit, a swing), a lightsaber swinging, running, and last the hum of a
lightsaber that is on. Only from what an entity state holds, so the client hears as the server does.
*/
static float Obs_Loudness( const entityState_t *ent, const vec3_t velocity ) {
	float far = 0;

	if ( ( ent->eFlags & EF_FIRING ) || ent->forcePowersActive ) {
		far = PAD_HEAR;
	}
	if ( ent->event & ~EV_EVENT_BITS ) {
		far = MAX( far, 1000.0f );
	}
	if ( ent->weapon == WP_SABER && !ent->shouldtarget ) {
		far = MAX( far, ent->saberMove > LS_READY ? 1000.0f : 300.0f );
	}
	if ( ent->groundEntityNum != ENTITYNUM_NONE && velocity[0] * velocity[0] + velocity[1] * velocity[1] > 200.0f * 200.0f ) {
		far = MAX( far, 600.0f );
	}
	return far;
}

// could it hear a sound there: in its potentially visible set and an area it sees into (what its snapshot
// would hold), through walls, and near enough
static qboolean Obs_Hears( const padSight_t &s, const vec3_t point, float far ) {
	int leaf = CM_PointLeafnum( point ), cluster = CM_LeafCluster( leaf ), area = CM_LeafArea( leaf );

	if ( far <= 0 || cluster < 0 || Distance( s.eye, point ) > far ) {
		return qfalse;
	}
	if ( s.pvs && !( s.pvs[cluster >> 3] & ( 1 << ( cluster & 7 ) ) ) ) {
		return qfalse;
	}
	return (qboolean)!( area >= 0 && s.areaBits && !( s.areaBits[area >> 3] & ( 1 << ( area & 7 ) ) ) );
}

// a map's name as a row of the map table: 1 to 63 (0: not known)
static int Obs_MapRow( const char *map ) {
	unsigned	h = 2166136261u;
	const char	*c;

	if ( !map || !map[0] ) {
		return 0;
	}
	for ( c = map; *c; c++ ) {
		h = ( h ^ (byte)tolower( *c ) ) * 16777619u;
	}
	return 1 + (int)( h % (unsigned)( padTables[T_MAP].size - 1 ) );
}

static bool Obs_Nearer( const padThing_t &a, const padThing_t &b ) {
	return a.dist != b.dist ? a.dist < b.dist : a.num < b.num;
}

int PadObs_Team( const char *cs ) {
	if ( !cs || !cs[0] ) {
		return -1;
	}
	return Clampi( atoi( Info_ValueForKey( cs, "t" ) ), 4 );
}

/*
Version 5: the saber blocks and hits a client is sent since its last step (the game's EV_SABER_BLOCK and EV_SABER_HIT
events, freestanding at the point where the blade met a body or a blade), each counted for the player whose body is
nearest that point (it, or a player it sees; none farther than 64 units across or off its height): 1 in blocked or
saberHit for that player. An event stays in the snapshots a while: each is counted once (memory.events).
*/
static void Obs_SaberEvents( const padView_t &v, padMemory_t &m, const playerState_t *ps, int self,
	const entityState_t *const *players, const padSight_t &sight, int now, float *blocked, float *saberHit ) {
	for ( int i = 0; i < v.numEnts; i++ ) {
		const entityState_t	*ent = v.ents[i];
		const int			event = ent->eType - ET_EVENTS;
		vec3_t				at, vel;
		int					k, best = -1, slot = -1, oldest = 0;
		float				bestDist = 64.0f;

		if ( ent->eType < ET_EVENTS || ( event != EV_SABER_BLOCK && event != EV_SABER_HIT ) ) {
			continue;
		}
		for ( k = 0; k < (int)ARRAY_LEN( m.events ); k++ ) {
			if ( m.events[k].num == ent->number + 1 && now - m.events[k].time < 500 ) {
				break;
			}
			if ( m.events[k].time < m.events[oldest].time ) {
				oldest = k;
			}
		}
		if ( k < (int)ARRAY_LEN( m.events ) ) {
			continue;									// (counted at an earlier step)
		}
		slot = oldest;
		m.events[slot].num = ent->number + 1;
		m.events[slot].time = now ? now : 1;
		Obs_Evaluate( &ent->pos, now, at, vel );
		if ( !Obs_Sees( sight, at ) ) {
			continue;
		}
		for ( k = -1; k < MAX_CLIENTS; k++ ) {
			const int	who = k < 0 ? self : k;
			vec3_t		body, d;

			if ( k >= 0 ) {
				if ( k == self || !players[k] ) {
					continue;
				}
				Obs_Evaluate( &players[k]->pos, now, body, vel );
			} else {
				VectorCopy( ps->origin, body );
			}
			VectorSubtract( at, body, d );
			if ( d[2] < -40.0f || d[2] > 72.0f ) {		// (from the feet to above the head of a standing player)
				continue;
			}
			d[2] = 0;
			if ( VectorLength( d ) < bestDist ) {
				bestDist = VectorLength( d );
				best = who;
			}
		}
		if ( best >= 0 ) {
			( event == EV_SABER_BLOCK ? blocked : saberHit )[best] = 1;
		}
	}
}

/*
What a player sees now. Everything is measured from itself, so that it means the same on every
map: in front and to the right of where it looks, not north and east. Version 3 adds where it is on
the map (so a network can learn a map's ways, as a player does) and the players it hears.
*/
void PadObs_Make( const padView_t &v, padMemory_t &m, padObs_t &o, int version ) {
	const playerState_t			*ps = v.ps;
	const int					now = v.time, self = ps->clientNum;
	const int					team = ps->persistant[PERS_TEAM];
	const entityState_t			*players[MAX_CLIENTS] = { NULL };
	vec3_t						forward, right, flatAngles, p, q;
	float						*f = o.selfF, yaw;
	int							i, n = 0;
	padSight_t					sight;
	std::vector<padThing_t>		things, rest;
	float						blocked[MAX_CLIENTS] = { 0 }, saberHit[MAX_CLIENTS] = { 0 };	// (version 5)

	memset( &o, 0, sizeof( o ) );
	for ( i = 0; i < PAD_SLOTS; i++ ) {
		o.who[i] = -1;
		o.dealtTo[i] = -1;
	}
	o.intent = -1;
	o.combat = -1;
	o.goal = -1;
	memset( o.goalF, 0, sizeof( o.goalF ) );
	memset( o.goalTo, 0, sizeof( o.goalTo ) );
	o.goalEvent = 0;
	VectorCopy( ps->origin, sight.eye );
	sight.eye[2] += ps->viewheight;
	sight.pvs = CM_ClusterPVS( CM_LeafCluster( CM_PointLeafnum( sight.eye ) ) );
	sight.areaBits = v.areaBits;
	yaw = ps->viewangles[YAW];
	VectorSet( flatAngles, 0, yaw, 0 );
	AngleVectors( flatAngles, forward, right, NULL );

	f[SF_HEALTH] = Clampf( ps->stats[STAT_HEALTH] / 100.0f, 0, 3 );
	f[SF_ARMOR] = Clampf( ps->stats[STAT_ARMOR] / 100.0f, 0, 3 );
	f[SF_FORCE] = Clampf( ps->fd.forcePower / 100.0f, 0, 3 );
	f[SF_VEL_FORWARD] = Clampf( DotProduct( ps->velocity, forward ) / 300.0f, -4, 4 );
	f[SF_VEL_RIGHT] = Clampf( DotProduct( ps->velocity, right ) / 300.0f, -4, 4 );
	f[SF_VEL_UP] = Clampf( ps->velocity[2] / 300.0f, -4, 4 );
	f[SF_PITCH] = Clampf( AngleNormalize180( ps->viewangles[PITCH] ) / 90.0f, -1, 1 );
	f[SF_ONGROUND] = ps->groundEntityNum != ENTITYNUM_NONE;
	f[SF_DUCKED] = ( ps->pm_flags & PMF_DUCKED ) != 0;
	f[SF_WEAPONTIME] = Clampf( ps->weaponTime / 1000.0f, 0, 2 );
	f[SF_TORSOTIMER] = Clampf( ps->torsoTimer / 1000.0f, 0, 2 );
	f[SF_LEGSTIMER] = Clampf( ps->legsTimer / 1000.0f, 0, 2 );
	f[SF_HOLSTERED] = ps->saberHolstered != 0;
	f[SF_SABERINFLIGHT] = ps->saberInFlight != 0;
	f[SF_SABERLOCK] = ps->saberLockTime > now;
	f[SF_CHAIN] = Clampf( ps->saberAttackChainCount / 5.0f, 0, 2 );
	f[SF_DUEL] = ps->duelInProgress != 0;
	f[SF_DEAD] = ps->pm_type == PM_DEAD || ps->stats[STAT_HEALTH] <= 0;
	f[SF_SPEED] = Clampf( ps->speed / 250.0f, 0, 4 );
	f[SF_RAGERECOVERY] = ps->fd.forceRageRecoveryTime > now;
	f[SF_ELECTRIFIED] = ps->electrifyTime > now;
	f[SF_FALLINGTODEATH] = ps->fallingToDeath != 0;
	f[SF_GRAVITY] = Clampf( ps->gravity / 800.0f, 0, 2 );
	f[SF_ZOOMED] = ps->zoomMode != 0;
	f[SF_JUMPLEVEL] = Clampf( ps->fd.forcePowerLevel[FP_LEVITATION] / 3.0f, 0, 1 );
	f[SF_SEELEVEL] = Clampf( ps->fd.forcePowerLevel[FP_SEE] / 3.0f, 0, 1 );
	for ( i = 0; i < NUM_FORCE_POWERS; i++ ) {
		f[SF_POWERSACTIVE + i] = ( ps->fd.forcePowersActive >> i ) & 1;
		f[SF_POWERSKNOWN + i] = ( ps->fd.forcePowersKnown >> i ) & 1;
	}
	for ( i = 0; i < 10; i++ ) {
		f[SF_AMMO + i] = Clampf( ps->ammo[i] / 300.0f, 0, 2 );
	}
	for ( i = 0; i < 16; i++ ) {
		f[SF_WEAPONS + i] = ( ps->stats[STAT_WEAPONS] >> i ) & 1;
	}
	// walls eight ways round, and whether the floor goes on a step that way
	for ( i = 0; i < 8; i++ ) {
		vec3_t	dir, a;
		float	wall;

		VectorSet( a, 0, yaw + i * 45.0f, 0 );
		AngleVectors( a, dir, NULL, NULL );
		VectorMA( ps->origin, 512.0f, dir, p );
		wall = Obs_Trace( ps->origin, p, CONTENTS_SOLID | CONTENTS_PLAYERCLIP );
		f[SF_WALLS + i] = wall;
		VectorMA( ps->origin, wall * 512.0f > 65.0f ? 64.0f : wall * 512.0f * 0.9f, dir, p );
		VectorCopy( p, q );
		q[2] -= 256.0f;
		f[SF_DROPS + i] = Obs_Trace( p, q, CONTENTS_SOLID | CONTENTS_PLAYERCLIP );
	}
	VectorCopy( ps->origin, p );
	p[2] -= 512.0f;
	f[SF_FLOOR] = Obs_Trace( ps->origin, p, CONTENTS_SOLID | CONTENTS_PLAYERCLIP );
	VectorCopy( ps->origin, p );
	p[2] += 256.0f;
	f[SF_CEILING] = Obs_Trace( ps->origin, p, CONTENTS_SOLID | CONTENTS_PLAYERCLIP );
	// where it is on the map, and which way it faces there
	f[SF_PLACED] = 1;
	f[SF_POS_X] = Clampf( ps->origin[0] / 4096.0f, -4, 4 );
	f[SF_POS_Y] = Clampf( ps->origin[1] / 4096.0f, -4, 4 );
	f[SF_POS_Z] = Clampf( ps->origin[2] / 4096.0f, -4, 4 );
	f[SF_MAPYAW_SIN] = sinf( DEG2RAD( yaw ) );
	f[SF_MAPYAW_COS] = cosf( DEG2RAD( yaw ) );
	if ( version >= 4 ) {
		PadObs_View( ps->origin, ps->viewangles, (float)ps->viewheight, ps->velocity, f + SF_VIEW );
	}
	if ( version >= 5 ) {
		// a blow since its last step: where it came from (the game keeps the way it travelled; 255 255: the world's)
		if ( m.haveLast && ps->damageEvent != m.lastDamage ) {
			f[SF_HURT] = 1;
			f[SF_HURT_COUNT] = Clampf( ps->damageCount / 100.0f, 0, 2 );
			if ( !( ps->damageYaw == 255 && ps->damagePitch == 255 ) ) {
				const float from = ps->damageYaw * 360.0f / 256.0f + 180.0f;

				f[SF_HURT_SIN] = sinf( DEG2RAD( AngleSubtract( from, yaw ) ) );
				f[SF_HURT_COS] = cosf( DEG2RAD( AngleSubtract( from, yaw ) ) );
				f[SF_HURT_PITCH] = Clampf( -AngleNormalize180( ps->damagePitch * 360.0f / 256.0f ) / 90.0f, -1, 1 );
			}
		}
		f[SF_LOCK_LEFT] = ps->saberLockTime > now ? Clampf( ( ps->saberLockTime - now ) / 1000.0f, 0, 2 ) : 0;
		f[SF_LOCK_ADVANCE] = ps->saberLockTime > now && ps->saberLockAdvance;
		f[SF_KNOCKBACK] = ( ps->pm_flags & PMF_TIME_KNOCKBACK ) != 0;
		f[SF_PM_TIME] = ( ps->pm_flags & ( PMF_TIME_KNOCKBACK | PMF_TIME_LAND ) ) ? Clampf( ps->pm_time / 1000.0f, 0, 2 ) : 0;
		f[SF_DODGE] = ps->forceDodgeAnim != 0;
		f[SF_CAN_THROW] = ps->saberCanThrow != 0;
		f[SF_ON_MOVER] = ps->groundEntityNum != ENTITYNUM_NONE && ps->groundEntityNum != ENTITYNUM_WORLD;
		for ( i = 0; i < PAD_HOLDABLES; i++ ) {
			f[SF_HOLDABLES + i] = ( ps->stats[STAT_HOLDABLE_ITEMS] >> ( i + 1 ) ) & 1;
		}
		for ( i = 0; ps->saberInFlight && i < v.numEnts; i++ ) {
			if ( v.ents[i]->number == ps->saberEntityNum ) {
				vec3_t at, vel;

				Obs_Evaluate( &v.ents[i]->pos, now, at, vel );
				f[SF_THROWN_DIST] = Clampf( Distance( ps->origin, at ) / 1024.0f, 0, 2 );
				break;
			}
		}
	}
	o.selfC[SC_MAP] = Obs_MapRow( v.map );
	o.tally[PT_SCORE] = ps->persistant[PERS_SCORE];
	o.tally[PT_KILLED] = ps->persistant[PERS_KILLED];
	o.tally[PT_HITS] = ps->persistant[PERS_HITS];
	o.tally[PT_DEALT] = -1;

	o.selfC[SC_WEAPON] = Clampi( ps->weapon, 32 );
	o.selfC[SC_WEAPONSTATE] = Clampi( ps->weaponstate, 8 );
	o.selfC[SC_SABERMOVE] = Clampi( ps->saberMove, 256 );
	o.selfC[SC_SABERBLOCKED] = Clampi( ps->saberBlocked, 32 );
	o.selfC[SC_TORSOANIM] = Clampi( ps->torsoAnim & ~ANIM_TOGGLEBIT, 2048 );
	o.selfC[SC_LEGSANIM] = Clampi( ps->legsAnim & ~ANIM_TOGGLEBIT, 2048 );
	o.selfC[SC_STANCE] = Clampi( ps->fd.saberAnimLevel, 8 );
	o.selfC[SC_FORCESEL] = Clampi( ps->fd.forcePowerSelected, 32 );
	o.selfC[SC_HANDEXTEND] = Clampi( ps->forceHandExtend, 16 );
	o.selfC[SC_PMTYPE] = Clampi( ps->pm_type, 8 );
	o.selfC[SC_GAMETYPE] = Clampi( v.gametype, 16 );
	o.selfC[SC_TEAM] = Clampi( team, 4 );
	o.selfC[SC_FORCESIDE] = Clampi( ps->fd.forceSide, 4 );
	o.selfC[SC_MOVEDIR] = Clampi( ps->movementDir, 8 );

	// the other players: those it sees, and those it saw a moment ago where it saw them
	for ( i = 0; i < v.numEnts; i++ ) {
		const entityState_t *ent = v.ents[i];

		if ( ent->number >= 0 && ent->number < MAX_CLIENTS && ent->number != self && ent->eType == ET_PLAYER ) {
			players[ent->number] = ent;
		}
	}
	if ( version >= 5 ) {
		Obs_SaberEvents( v, m, ps, self, players, sight, now, blocked, saberHit );
		f[SF_BLOCKED_NOW] = blocked[self];
		f[SF_SABERHIT_NOW] = saberHit[self];
	}
	for ( i = 0; i < MAX_CLIENTS; i++ ) {
		const entityState_t	*ent = players[i];
		padThing_t			t;

		if ( i == self || v.team[i] < 0 || v.team[i] == TEAM_SPECTATOR ) {
			m.seen[i].time = 0;
			continue;
		}
		memset( &t, 0, sizeof( t ) );
		t.num = i;
		t.player = qtrue;
		if ( ent && !Obs_Tricked( self, ent ) ) {
			vec3_t head;

			Obs_Evaluate( &ent->pos, now, t.origin, t.velocity );
			VectorCopy( t.origin, head );
			head[2] += DEFAULT_VIEWHEIGHT;
			t.seen = (qboolean)( Obs_Sees( sight, head ) || Obs_Sees( sight, t.origin ) );
			t.heard = (qboolean)( !t.seen && version >= 3 && Obs_Hears( sight, t.origin, Obs_Loudness( ent, t.velocity ) ) );
		}
		if ( t.seen ) {
			t.ent = ent;
			m.seen[i].time = now ? now : 1;
			VectorCopy( t.origin, m.seen[i].origin );
		} else if ( t.heard ) {
			// where the sound comes from, nothing else of them; and it is "last seen there" from now on
			m.seen[i].time = now ? now : 1;
			VectorCopy( t.origin, m.seen[i].origin );
			VectorCopy( ps->velocity, t.velocity );
		} else if ( !m.seen[i].time || now - m.seen[i].time > PAD_REMEMBER ) {
			continue;
		} else {
			VectorCopy( m.seen[i].origin, t.origin );
			VectorCopy( ps->velocity, t.velocity );			// (where it was: no movement of its own)
		}
		t.dist = Distance( sight.eye, t.origin );
		things.push_back( t );
	}
	std::sort( things.begin(), things.end(), Obs_Nearer );
	if ( things.size() > PAD_PLAYERS ) {
		things.resize( PAD_PLAYERS );
	}
	// what else is near: shots in the air, things to pick up
	for ( i = 0; i < v.numEnts; i++ ) {
		const entityState_t	*ent = v.ents[i];
		padThing_t			t;

		if ( ent->number < MAX_CLIENTS || ( ent->eFlags & EF_NODRAW ) ) {
			continue;
		}
		// (version 5: a lightsaber in flight too, which the game sends as a general entity)
		if ( ent->eType != ET_ITEM && ent->eType != ET_MISSILE && ent->eType != ET_SPECIAL
			&& ent->eType != ET_HOLOCRON && ent->eType != ET_TEAM
			&& !( version >= 5 && ent->eType == ET_GENERAL && ent->saberInFlight ) ) {
			continue;
		}
		memset( &t, 0, sizeof( t ) );
		t.num = ent->number;
		t.seen = qtrue;
		t.ent = ent;
		Obs_Evaluate( &ent->pos, now, t.origin, t.velocity );
		t.dist = Distance( sight.eye, t.origin );
		if ( t.dist <= PAD_FAR ) {
			rest.push_back( t );
		}
	}
	std::sort( rest.begin(), rest.end(), Obs_Nearer );
	for ( const padThing_t &t : rest ) {
		if ( things.size() >= PAD_SLOTS ) {
			break;
		}
		if ( Obs_Sees( sight, t.origin ) ) {
			things.push_back( t );
		}
	}

	for ( const padThing_t &t : things ) {
		const entityState_t	*ent = t.ent;
		float				*e = o.entF[n];
		int					*c = o.entC[n];

		o.who[n] = t.num;
		o.there[n++] = 1;
		e[EF_SEEN] = t.seen;
		Obs_Place( e, sight.eye, ps->viewangles, forward, right, ps->velocity, t.origin, t.velocity );
		if ( t.player ) {
			e[EF_PLAYER] = 1;
			c[EC_ETYPE] = ET_PLAYER;
			e[EF_SAMETEAM] = v.gametype >= GT_TEAM && v.team[t.num] == team;
			e[EF_DUELPARTNER] = ps->duelInProgress && ps->duelIndex == t.num;
			if ( !t.seen ) {
				e[EF_AGE] = Clampf( ( now - m.seen[t.num].time ) / (float)PAD_REMEMBER, 0, 1 );
				e[EF_HEARD] = t.heard;
				continue;
			}
			{
				// which way it looks: 1 in facingcos is straight at the player
				vec3_t	back;
				float	yawBack, itsYaw = ent->apos.trBase[YAW];

				VectorSubtract( ps->origin, t.origin, back );
				yawBack = ( back[0] || back[1] ) ? RAD2DEG( atan2f( back[1], back[0] ) ) : itsYaw;
				e[EF_FACING_SIN] = sinf( DEG2RAD( AngleSubtract( itsYaw, yawBack ) ) );
				e[EF_FACING_COS] = cosf( DEG2RAD( AngleSubtract( itsYaw, yawBack ) ) );
			}
			e[EF_ITS_PITCH] = Clampf( AngleNormalize180( ent->apos.trBase[PITCH] ) / 90.0f, -1, 1 );
			if ( version >= 5 ) {
				e[EF_BLOCKED_NOW] = blocked[t.num];
				e[EF_SABERHIT_NOW] = saberHit[t.num];
			}
			e[EF_ISDEAD] = ( ent->eFlags & EF_DEAD ) != 0;
			e[EF_HOLSTERED] = ent->shouldtarget != 0;
			e[EF_SABERINFLIGHT] = ent->saberInFlight != 0;
			e[EF_ONGROUND] = ent->groundEntityNum != ENTITYNUM_NONE;
			e[EF_SABERLOCKED] = ps->saberLockTime > now && ps->saberLockEnemy == t.num;
			e[EF_INDUEL] = ent->bolt1 != 0;
			e[EF_ELECTRIFIED] = ent->emplacedOwner > now;
			for ( i = 0; i < NUM_FORCE_POWERS; i++ ) {
				e[EF_POWERSACTIVE + i] = ( ent->forcePowersActive >> i ) & 1;
			}
			c[EC_WEAPON] = Clampi( ent->weapon, 32 );
			c[EC_SABERMOVE] = Clampi( ent->saberMove, 256 );
			c[EC_TORSOANIM] = Clampi( ent->torsoAnim & ~ANIM_TOGGLEBIT, 2048 );
			c[EC_LEGSANIM] = Clampi( ent->legsAnim & ~ANIM_TOGGLEBIT, 2048 );
			c[EC_STANCE] = Clampi( ent->fireflag, 8 );
			c[EC_WEAPONSTATE] = Clampi( ent->modelindex2, 8 );
		} else {
			c[EC_ETYPE] = Clampi( ent->eType == ET_GENERAL ? ET_MISSILE : ent->eType, 32 );	// (a saber in flight: as a dropped one)
			c[EC_WEAPON] = Clampi( ent->eType == ET_GENERAL ? WP_SABER : ent->weapon, 32 );
			c[EC_ITEM] = ent->eType == ET_ITEM ? Clampi( ent->modelindex, 128 ) : 0;
			if ( version >= 5 ) {
				e[EF_MINE] = ps->saberInFlight && ps->saberEntityNum == t.num;
				for ( i = 0; i < MAX_CLIENTS && !e[EF_MINE]; i++ ) {
					if ( players[i] && players[i]->saberInFlight && players[i]->saberEntityNum == t.num ) {
						e[EF_THROWN_SABER] = 1;
						break;
					}
				}
				e[EF_THROWN_SABER] = e[EF_THROWN_SABER] || e[EF_MINE];
			}
		}
	}

	/*
	Who hurt it and whom it hit since its last step, for the trainer (a network is not given these). What
	its health and shields lost counts for its last attacker (PERS_ATTACKER, a player), as the server's
	own count of damage does. Its hits on others (PERS_HITS) go to the nearest player in reach that shows
	a pain or death event now, or failing that the nearest it sees in reach in front of it, or the nearest
	it aims straight at: a client is not told whom it hit, so this is an estimate (the server also writes
	the damage done to each, dealtTo).
	*/
	{
		const int	life = MAX( 0, ps->stats[STAT_HEALTH] ) + MAX( 0, ps->stats[STAT_ARMOR] );
		const int	hits = ps->persistant[PERS_HITS];
		const int	by = ps->persistant[PERS_ATTACKER];
		int			k, pass;

		if ( m.haveLast && life < m.lastLife && by >= 0 && by < MAX_CLIENTS && by != self ) {
			for ( k = 0; k < n; k++ ) {
				if ( o.who[k] == by ) {
					o.hitBy[k] = m.lastLife - life;
					break;
				}
			}
		}
		if ( m.haveLast && hits > m.lastHits ) {
			// (0: in reach and in pain, or dying: a hit that killed shows a death event; 1: in reach and in front;
			// 2: anywhere, straight where it aims: a shot, a thrown lightsaber, a force power)
			for ( pass = 0; pass < 3; pass++ ) {
				for ( k = 0; k < n; k++ ) {
					const padThing_t	&t = things[k];
					const int			event = t.ent ? t.ent->event & ~EV_EVENT_BITS : 0;
					const float			ahead = o.entF[k][EF_BEARING_COS];

					if ( !t.player || !t.seen || !t.ent || ( pass < 2 && t.dist > PAD_REACH ) ) {
						continue;
					}
					if ( pass == 0 ? event == EV_PAIN || ( event >= EV_DEATH1 && event <= EV_DEATH3 )
						: ahead > ( pass == 1 ? 0.3f : 0.95f ) ) {
						break;
					}
				}
				if ( k < n ) {
					o.hitsTo[k] = hits - m.lastHits;
					break;
				}
			}
		}
		m.lastLife = life;
		m.lastHits = hits;
		m.lastDamage = ps->damageEvent;
		m.haveLast = qtrue;
	}
}

// ---------------------------------------------------------------------------------------------
// what it pressed

void PadInput_Begin( padInput_t &in ) {
	in.cmds = in.buttons = in.gencmd = in.yawSum = in.pitchSum = 0;
}

// every input, in order; those of a step that is under way are counted in it
void PadInput_Add( padInput_t &in, const usercmd_t *cmd, qboolean counting ) {
	if ( counting ) {
		if ( in.haveLast ) {
			in.yawSum += (short)( cmd->angles[YAW] - in.last.angles[YAW] );
			in.pitchSum += (short)( cmd->angles[PITCH] - in.last.angles[PITCH] );
		}
		in.buttons |= cmd->buttons;
		if ( !in.gencmd ) {
			in.gencmd = cmd->generic_cmd;
		}
		in.cmds++;
	}
	in.last = *cmd;
	in.haveLast = qtrue;
}

static int Pad_Nearest( const float *values, int n, float v ) {
	int i, best = 0;

	for ( i = 1; i < n; i++ ) {
		if ( fabsf( values[i] - v ) < fabsf( values[best] - v ) ) {
			best = i;
		}
	}
	return best;
}

static int Pad_Sign( int v ) {
	return v > 0 ? 2 : ( v < 0 ? 0 : 1 );
}

// what was pressed in the step that ends now, as an action
void PadInput_Pressed( const padInput_t &in, int stepMsec, padAct_t &a ) {
	int		i;
	float	scale = stepMsec > 0 ? (float)PAD_STEP_MSEC / stepMsec : 1.0f;

	memset( &a, 0, sizeof( a ) );
	a.choice[AH_FORWARD] = Pad_Sign( in.last.forwardmove );
	a.choice[AH_RIGHT] = Pad_Sign( in.last.rightmove );
	a.choice[AH_UP] = Pad_Sign( in.last.upmove );
	a.yaw = in.yawSum * ( 360.0f / 65536.0f ) * scale;
	a.pitch = in.pitchSum * ( 360.0f / 65536.0f ) * scale;
	a.choice[AH_YAW] = Pad_Nearest( padYaw, PAD_YAWS, a.yaw );
	a.choice[AH_PITCH] = Pad_Nearest( padPitch, PAD_PITCHES, a.pitch );
	a.choice[AH_GENCMD] = Clampi( in.gencmd, 32 );
	a.choice[AH_WEAPON] = Clampi( in.last.weapon, 32 );
	a.choice[AH_FORCESEL] = Clampi( in.last.forcesel, 32 );
	for ( i = 0; i < PAD_BUTTONS; i++ ) {
		a.button[i] = ( in.buttons & padButtons[i].bit ) != 0;
	}
}

// ---------------------------------------------------------------------------------------------
// the observations file: a header of text (what an observation is made of), then a record for each
// player and step, every number four bytes, all records in one zlib stream (flushed now and then,
// so a game that ends badly leaves all but the last few seconds readable)

#define FILE_FLUSH_EVERY	400

struct padFile_s {
	fileHandle_t		f;
	z_stream			z;
	int					steps, sinceFlush;
	char				name[MAX_OSPATH];
	std::vector<byte>	record;
};

static void File_Deflate( padFile_t *pf, const void *data, int len, int flush ) {
	byte out[32768];

	pf->z.next_in = (Bytef *)data;
	pf->z.avail_in = (uInt)len;
	do {
		pf->z.next_out = out;
		pf->z.avail_out = sizeof( out );
		deflate( &pf->z, flush );
		if ( sizeof( out ) - pf->z.avail_out ) {
			FS_Write( out, (int)( sizeof( out ) - pf->z.avail_out ), pf->f );
		}
	} while ( pf->z.avail_out == 0 );
}

padFile_t *PadFile_Open( fileHandle_t f, const char *name, const char *extraHeader ) {
	std::string	header;
	unsigned	version = OBS_FILE_VERSION, len;
	padFile_t	*pf;

	if ( !f ) {
		return NULL;
	}
	pf = new padFile_t();
	pf->f = f;
	Q_strncpyz( pf->name, name, sizeof( pf->name ) );
	if ( deflateInit( &pf->z, 6 ) != Z_OK ) {
		FS_FCloseFile( f );
		delete pf;
		return NULL;
	}
	header = PadSpec_Text();
	header += va( "spec %u\n", PadSpec_Hash() );
	header += va( "record time:i client:i flags:i msec:i selffloat:f%i selfcat:i%i entfloat:f%i entcat:i%i there:i%i "
		"choice:i%i button:i%i turn:f2 haslogits:i logits:f%i tally:i%i who:i%i hitby:i%i hitsto:i%i dealtto:i%i "
		"intent:f combat:i goal:i goalf:f%i goalto:f4 goalevent:i room:f8\n",
		SF_COUNT, SC_COUNT, PAD_SLOTS * EF_COUNT, PAD_SLOTS * EC_COUNT, PAD_SLOTS, AH_COUNT, PAD_BUTTONS, PAD_LOGITS,
		PAD_TALLIES, PAD_SLOTS, PAD_SLOTS, PAD_SLOTS, PAD_SLOTS, PAD_GOAL_INPUTS );
	header += "tally score killed hits dealt\n";
	header += "body zlib\n";
	if ( extraHeader && extraHeader[0] ) {
		header += extraHeader;
		if ( header.back() != '\n' ) {
			header += "\n";
		}
	}
	len = (unsigned)header.size();
	FS_Write( OBS_MAGIC, 4, f );
	FS_Write( &version, 4, f );
	FS_Write( &len, 4, f );
	FS_Write( header.data(), (int)len, f );
	return pf;
}

template<typename T> static void Record_Put( std::vector<byte> &r, const T *data, size_t size ) {
	r.insert( r.end(), (const byte *)data, (const byte *)data + size );
}

void PadFile_Step( padFile_t *pf, int time, int client, int flags, int msec, const padObs_t &o, const padAct_t &a,
	const float *logits ) {
	static const float	none[PAD_LOGITS] = { 0 };
	int					head[4] = { time, client, flags, msec };
	int					has = logits != NULL;
	float				turn[2] = { a.yaw, a.pitch };

	if ( !pf ) {
		return;
	}
	std::vector<byte> &r = pf->record;
	r.clear();
	Record_Put( r, head, sizeof( head ) );
	Record_Put( r, o.selfF, sizeof( o.selfF ) );
	Record_Put( r, o.selfC, sizeof( o.selfC ) );
	Record_Put( r, o.entF, sizeof( o.entF ) );
	Record_Put( r, o.entC, sizeof( o.entC ) );
	Record_Put( r, o.there, sizeof( o.there ) );
	Record_Put( r, a.choice, sizeof( a.choice ) );
	Record_Put( r, a.button, sizeof( a.button ) );
	Record_Put( r, turn, sizeof( turn ) );
	Record_Put( r, &has, sizeof( has ) );
	Record_Put( r, logits ? logits : none, sizeof( none ) );
	Record_Put( r, o.tally, sizeof( o.tally ) );
	Record_Put( r, o.who, sizeof( o.who ) );
	Record_Put( r, o.hitBy, sizeof( o.hitBy ) );
	Record_Put( r, o.hitsTo, sizeof( o.hitsTo ) );
	Record_Put( r, o.dealtTo, sizeof( o.dealtTo ) );
	Record_Put( r, &o.intent, sizeof( o.intent ) );
	Record_Put( r, &o.combat, sizeof( o.combat ) );
	Record_Put( r, &o.goal, sizeof( o.goal ) );
	Record_Put( r, o.goalF, sizeof( o.goalF ) );
	Record_Put( r, o.goalTo, sizeof( o.goalTo ) );
	Record_Put( r, &o.goalEvent, sizeof( o.goalEvent ) );
	{
		float	room[8];
		vec3_t	origin;

		if ( o.selfF[SF_PLACED] > 0.5f ) {
			VectorSet( origin, o.selfF[SF_POS_X] * 4096.0f, o.selfF[SF_POS_Y] * 4096.0f, o.selfF[SF_POS_Z] * 4096.0f );
			PadObs_Room( origin, RAD2DEG( atan2f( o.selfF[SF_MAPYAW_SIN], o.selfF[SF_MAPYAW_COS] ) ), room );
		} else {
			for ( int i = 0; i < 8; i++ ) {
				room[i] = -1;
			}
		}
		Record_Put( r, room, sizeof( room ) );
	}
	pf->steps++;
	if ( ++pf->sinceFlush >= FILE_FLUSH_EVERY ) {
		pf->sinceFlush = 0;
		File_Deflate( pf, r.data(), (int)r.size(), Z_SYNC_FLUSH );
	} else {
		File_Deflate( pf, r.data(), (int)r.size(), Z_NO_FLUSH );
	}
}

int PadFile_Close( padFile_t *pf ) {
	int steps;

	if ( !pf ) {
		return 0;
	}
	File_Deflate( pf, NULL, 0, Z_FINISH );
	deflateEnd( &pf->z );
	FS_FCloseFile( pf->f );
	steps = pf->steps;
	delete pf;
	return steps;
}

const char *PadFile_Name( const padFile_t *pf ) {
	return pf ? pf->name : "";
}

/*
A version 3 file made version 4 (ai_padawan_reobserve): every record as it was, with the depth view and the ground
probe traced again from what the record says of the player: its place (posx, posy, posz), which way it faced
(mapyawsin, mapyawcos), its pitch, whether it was ducked (the view height) and its speed forward and to the right
(the probe's way). The map must be the file's, loaded. The records are read and written as a stream, never whole.
*/
static bool Re_Field( const std::string &record, const char *want, int &offset, int &count, int &size ) {
	size_t	at = 0;
	int		off = 0;

	size = 0;
	offset = -1;
	while ( at < record.size() ) {
		size_t	sp = record.find( ' ', at );
		std::string	part = record.substr( at, sp == std::string::npos ? std::string::npos : sp - at );
		size_t	colon = part.find( ':' );

		if ( colon != std::string::npos && colon + 1 < part.size() ) {
			std::string	name = part.substr( 0, colon );
			int			n = colon + 2 < part.size() ? atoi( part.c_str() + colon + 2 ) : 1;

			if ( name == want ) {
				offset = off;
				count = n;
			}
			off += 4 * ( n > 0 ? n : 1 );
		}
		if ( sp == std::string::npos ) {
			break;
		}
		at = sp + 1;
	}
	size = off;
	return offset >= 0;
}

int PadFile_Reobserve( const char *in, const char *out, const char *map, char *why, int whySize ) {
	static const char	*specKeys[] = { "obs", "step", "slots", "table", "selffloat", "selfcat", "entfloat", "entcat",
		"choice", "button", "spec", "record" };
	fileHandle_t		f, o;
	unsigned			version, hlen, magic;
	std::string			header, record, rest, fileMap;
	std::vector<std::string>	selfNames;
	unsigned			specHashIn = 0;
	int					obs = 0, length, off, count, recSize, steps = 0;

	why[0] = 0;
	length = FS_AIPadawanOpenRead( in, &f );
	if ( length <= 0 || !f ) {
		Q_strncpyz( why, va( "%s cannot be read", in ), whySize );
		return 0;
	}
	if ( FS_Read( &magic, 4, f ) != 4 || memcmp( &magic, OBS_MAGIC, 4 ) || FS_Read( &version, 4, f ) != 4
		|| FS_Read( &hlen, 4, f ) != 4 || version != OBS_FILE_VERSION || hlen > 1 << 20 ) {
		FS_FCloseFile( f );
		Q_strncpyz( why, va( "%s is not an observations file this can read", in ), whySize );
		return 0;
	}
	header.resize( hlen );
	FS_Read( &header[0], (int)hlen, f );
	{
		size_t at = 0;

		while ( at < header.size() ) {
			size_t		nl = header.find( '\n', at );
			std::string	line = header.substr( at, nl == std::string::npos ? std::string::npos : nl - at );
			std::string	key = line.substr( 0, line.find( ' ' ) ), value = line.size() > key.size() ? line.substr( key.size() + 1 ) : "";
			bool		spec = false;

			for ( const char *k : specKeys ) {
				spec = spec || key == k;
			}
			if ( key == "obs" ) {
				obs = atoi( value.c_str() );
			} else if ( key == "selffloat" ) {
				selfNames.push_back( value );
			} else if ( key == "spec" ) {
				specHashIn = (unsigned)strtoul( value.c_str(), NULL, 10 );
			} else if ( key == "record" ) {
				record = value;
			} else if ( key == "map" ) {
				fileMap = value;
			}
			if ( !spec && !line.empty() ) {
				rest += line + "\n";
			}
			if ( nl == std::string::npos ) {
				break;
			}
			at = nl + 1;
		}
	}
	if ( obs != 3 || specHashIn != PadSpec_Hash( 3 ) || (int)selfNames.size() != SF_COUNT_V3 ) {
		FS_FCloseFile( f );
		Q_strncpyz( why, va( "%s is not of version 3 of what a bot sees (it is %i)", in, obs ), whySize );
		return 0;
	}
	if ( fileMap.empty() || Q_stricmp( fileMap.c_str(), map ) ) {
		FS_FCloseFile( f );
		Q_strncpyz( why, va( "%s was recorded on %s: load that map first (devmap %s)", in,
			fileMap.empty() ? "a map it does not name" : fileMap.c_str(), fileMap.c_str() ), whySize );
		return 0;
	}
	if ( !Re_Field( record, "selffloat", off, count, recSize ) || count != SF_COUNT_V3 ) {
		FS_FCloseFile( f );
		Q_strncpyz( why, va( "%s: its records are not as this engine writes them", in ), whySize );
		return 0;
	}
	o = FS_AIPadawanOpenWrite( out );
	if ( !o ) {
		FS_FCloseFile( f );
		Q_strncpyz( why, va( "%s cannot be written", out ), whySize );
		return 0;
	}
	{
		std::string	newRecord = record, h;
		std::string	from = va( "selffloat:f%i", SF_COUNT_V3 ), to = va( "selffloat:f%i", SF_COUNT_V4 );
		size_t		at = newRecord.find( from );
		unsigned	newLen, newVersion = OBS_FILE_VERSION;

		newRecord.replace( at, from.size(), to );
		h = PadSpec_Text( 4 );
		h += va( "spec %u\n", PadSpec_Hash( 4 ) );
		h += "record " + newRecord + " room:f8\n";
		h += rest;
		h += "reobserved 3\n";
		newLen = (unsigned)h.size();
		FS_Write( OBS_MAGIC, 4, o );
		FS_Write( &newVersion, 4, o );
		FS_Write( &newLen, 4, o );
		FS_Write( h.data(), (int)newLen, o );
	}
	{
		const int			idxPos = SF_POS_X, idxPlaced = SF_PLACED;
		z_stream			zi, zo;
		byte				inBuf[32768], outBuf[32768];
		std::vector<byte>	pending, rec;
		const int			added = ( SF_COUNT_V4 - SF_COUNT_V3 ) * 4;
		int					left = length - 12 - (int)hlen, ret = Z_OK;

		memset( &zi, 0, sizeof( zi ) );
		memset( &zo, 0, sizeof( zo ) );
		inflateInit( &zi );
		deflateInit( &zo, 6 );
		auto put = [&]( const byte *data, int len, int flush ) {
			zo.next_in = (Bytef *)data;
			zo.avail_in = (uInt)len;
			do {
				zo.next_out = outBuf;
				zo.avail_out = sizeof( outBuf );
				deflate( &zo, flush );
				if ( sizeof( outBuf ) - zo.avail_out ) {
					FS_Write( outBuf, (int)( sizeof( outBuf ) - zo.avail_out ), o );
				}
			} while ( zo.avail_out == 0 );
		};
		while ( left > 0 && ret != Z_STREAM_END ) {
			int got = FS_Read( inBuf, left < (int)sizeof( inBuf ) ? left : (int)sizeof( inBuf ), f );

			if ( got <= 0 ) {
				break;
			}
			left -= got;
			zi.next_in = inBuf;
			zi.avail_in = (uInt)got;
			do {
				byte chunk[65536];

				zi.next_out = chunk;
				zi.avail_out = sizeof( chunk );
				ret = inflate( &zi, Z_NO_FLUSH );
				if ( ret != Z_OK && ret != Z_STREAM_END && ret != Z_BUF_ERROR ) {
					left = 0;		// cut off badly: what came before
					break;
				}
				pending.insert( pending.end(), chunk, chunk + ( sizeof( chunk ) - zi.avail_out ) );
				while ( (int)pending.size() >= recSize ) {
					const float	*sf = (const float *)( pending.data() + off );
					float		view[SF_COUNT_V4 - SF_COUNT_V3];
					vec3_t		origin, angles, flat, fwd, right, vel;

					memset( view, 0, sizeof( view ) );
					if ( sf[idxPlaced] > 0.5f ) {
						VectorSet( origin, sf[idxPos] * 4096.0f, sf[idxPos + 1] * 4096.0f, sf[idxPos + 2] * 4096.0f );
						angles[YAW] = RAD2DEG( atan2f( sf[SF_MAPYAW_SIN], sf[SF_MAPYAW_COS] ) );
						angles[PITCH] = sf[SF_PITCH] * 90.0f;
						angles[ROLL] = 0;
						VectorSet( flat, 0, angles[YAW], 0 );
						AngleVectors( flat, fwd, right, NULL );
						VectorScale( fwd, sf[SF_VEL_FORWARD] * 300.0f, vel );
						VectorMA( vel, sf[SF_VEL_RIGHT] * 300.0f, right, vel );
						vel[2] = sf[SF_VEL_UP] * 300.0f;
						PadObs_View( origin, angles, sf[SF_DUCKED] > 0.5f ? CROUCH_VIEWHEIGHT : DEFAULT_VIEWHEIGHT, vel, view );
					}
					rec.assign( pending.begin(), pending.begin() + off + SF_COUNT_V3 * 4 );
					rec.insert( rec.end(), (const byte *)view, (const byte *)view + added );
					rec.insert( rec.end(), pending.begin() + off + SF_COUNT_V3 * 4, pending.begin() + recSize );
					{
						float room[8];

						if ( sf[idxPlaced] > 0.5f ) {
							PadObs_Room( origin, angles[YAW], room );
						} else {
							for ( int k = 0; k < 8; k++ ) {
								room[k] = -1;
							}
						}
						rec.insert( rec.end(), (const byte *)room, (const byte *)room + sizeof( room ) );
					}
					put( rec.data(), (int)rec.size(), ( ++steps % FILE_FLUSH_EVERY ) ? Z_NO_FLUSH : Z_SYNC_FLUSH );
					pending.erase( pending.begin(), pending.begin() + recSize );
				}
			} while ( zi.avail_out == 0 && ret != Z_STREAM_END );
		}
		put( NULL, 0, Z_FINISH );
		inflateEnd( &zi );
		deflateEnd( &zo );
	}
	FS_FCloseFile( f );
	FS_FCloseFile( o );
	return steps ? steps : ( Q_strncpyz( why, va( "%s holds no steps", in ), whySize ), 0 );
}
