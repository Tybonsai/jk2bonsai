/*
What a player sees and does, as AI Padawans learn it (see ai_padawan_obs.cpp).

Shared by the server (bots, the players of games it hosts) and the client (its own player, on any
server): both make it from the same things, what a client is sent in a snapshot.
*/
#ifndef AI_PADAWAN_OBS_H
#define AI_PADAWAN_OBS_H

#include "q_shared.h"

#include <string>

#define PAD_STEP_MSEC	50			// a step: a choice is made once in this much of the game's time
#define PAD_SLOTS		12			// things around it that it is told of
#define PAD_PLAYERS		8			// of them, players at most
#define PAD_GOAL_INPUTS		12			// a navigation specialist's goal inputs (ai_padawan_walk.h)
enum { PGE_ARRIVED = 1, PGE_STUCK = 2, PGE_NEW = 4 };	// a target's events (goalEvent)
#define PAD_FAR			1024.0f		// things that are not players are told of this near
#define PAD_REMEMBER	5000		// a player out of sight is "last seen there" this long
#define PAD_OBS_VERSION	5			// what it sees (3: its place on the map, the map, what it hears; 4: the depth view;
									// 5: the fight as the game tells it: hits taken and where from, blocks, locks, thrown sabers)
#define PAD_HOLDABLES	6			// version 5: the holdable items it carries (STAT_HOLDABLE_ITEMS bits 1 to 6)
#define PAD_OBS_OLDEST	2			// networks made for this version and later still play (given what they saw then)
#define PAD_HEAR		1250.0f		// the farthest a player is heard (a shot; quieter sounds are heard nearer)
#define PAD_REACH		192.0f		// a player it hits is no farther than this from its eyes (a lightsaber's reach and more)

// version 4: what it sees ahead (the depth view: traces from its eyes across what it faces, and a few to its sides
// and behind) and the floor along its way (the ground probe); docs/ai-padawan.md "Version 4"
#define PAD_VIEW_COLS		16			// across PAD_VIEW_WIDE degrees of what it faces
#define PAD_VIEW_ROWS		5			// from PAD_VIEW_DOWN degrees below its view to PAD_VIEW_UP above
#define PAD_VIEW_AROUND		4			// to its sides and behind, level
#define PAD_VIEW_RAYS		( PAD_VIEW_COLS * PAD_VIEW_ROWS + PAD_VIEW_AROUND )
#define PAD_VIEW_WIDE		100.0f
#define PAD_VIEW_DOWN		35.0f
#define PAD_VIEW_UP			20.0f
#define PAD_VIEW_FAR		1536.0f		// how far a trace goes
#define PAD_VIEW_HEIGHT		128.0f		// a height is told in these (a normal jump is about half of one)
#define PAD_PROBES			8			// points along its way (where it moves, else where it faces)
enum { PV_DIST, PV_HEIGHT, PV_FLOOR, PV_WALL, PV_SKY, PV_HAZARD, PAD_VIEW_NUMS };	// a trace's numbers
enum { PP_HEIGHT, PP_NOFLOOR, PP_BLOCKED, PAD_PROBE_NUMS };						// a probe point's
enum { PVK_NOTHING, PVK_FLOOR, PVK_WALL, PVK_SKY, PVK_HAZARD };					// what a trace hit
// who a step of a file is
#define PAD_FLAG_BOT		1		// a bot
#define PAD_FLAG_NETWORK	2		// a network chose its input
#define PAD_FLAG_OWN		4		// recorded by the player's own client

enum {
	T_WEAPON, T_WEAPONSTATE, T_SABERMOVE, T_SABERBLOCKED, T_ANIM, T_STANCE, T_FORCEPOWER, T_HANDEXTEND,
	T_PMTYPE, T_GAMETYPE, T_TEAM, T_FORCESIDE, T_MOVEDIR, T_ETYPE, T_ITEM, T_MAP, T_COUNT
};

enum {
	SF_HEALTH, SF_ARMOR, SF_FORCE, SF_VEL_FORWARD, SF_VEL_RIGHT, SF_VEL_UP, SF_PITCH, SF_ONGROUND, SF_DUCKED,
	SF_WEAPONTIME, SF_TORSOTIMER, SF_LEGSTIMER, SF_HOLSTERED, SF_SABERINFLIGHT, SF_SABERLOCK, SF_CHAIN,
	SF_DUEL, SF_DEAD, SF_SPEED, SF_RAGERECOVERY, SF_ELECTRIFIED, SF_FALLINGTODEATH, SF_GRAVITY, SF_ZOOMED,
	SF_JUMPLEVEL, SF_SEELEVEL,
	SF_POWERSACTIVE,											// one for each force power
	SF_POWERSKNOWN = SF_POWERSACTIVE + NUM_FORCE_POWERS,		// one for each force power
	SF_AMMO = SF_POWERSKNOWN + NUM_FORCE_POWERS,				// one for each kind of ammunition
	SF_WEAPONS = SF_AMMO + 10,									// one for each weapon it carries
	SF_WALLS = SF_WEAPONS + 16,									// how far to a wall, eight ways round
	SF_DROPS = SF_WALLS + 8,									// how far down the floor is a step that way
	SF_FLOOR = SF_DROPS + 8,
	SF_CEILING,
	// version 3: where it is on the map
	SF_PLACED,													// 1: the numbers below are known (0 in older files)
	SF_POS_X, SF_POS_Y, SF_POS_Z,								// its place, scaled
	SF_MAPYAW_SIN, SF_MAPYAW_COS,								// which way it faces on the map
	// version 4: the depth view, PAD_VIEW_NUMS a trace, and the ground probe, PAD_PROBE_NUMS a point
	SF_VIEW,
	SF_PROBE = SF_VIEW + PAD_VIEW_RAYS * PAD_VIEW_NUMS,
	// version 5 (docs/ai-padawan.md section 15): the fight as its player state and its snapshot tell it
	SF_FIGHT = SF_PROBE + PAD_PROBES * PAD_PROBE_NUMS,
	SF_HURT = SF_FIGHT,											// 1: it was hurt since its last step
	SF_HURT_SIN, SF_HURT_COS,									// where that blow came from, against where it faces
	SF_HURT_PITCH,												// and from how far above (1) or below (-1)
	SF_HURT_COUNT,												// how much it took (the game's damageCount, /100)
	SF_LOCK_LEFT,												// seconds of a saber lock to go
	SF_LOCK_ADVANCE,											// it is pushing the lock its way
	SF_KNOCKBACK,												// thrown about (PMF_TIME_KNOCKBACK)
	SF_PM_TIME,													// seconds of that or of landing to go
	SF_DODGE,													// a dodge animation of the Force is playing
	SF_BLOCKED_NOW,												// a saber was blocked at its body since its last step
	SF_SABERHIT_NOW,											// a saber hit its body since its last step
	SF_THROWN_DIST,												// how far its thrown saber is (/1024; 0 in its hand)
	SF_CAN_THROW,												// it may throw its saber
	SF_ON_MOVER,												// it stands on something that moves (a lift, a door)
	SF_HOLDABLES,												// one for each holdable item (PAD_HOLDABLES)
	SF_COUNT = SF_HOLDABLES + PAD_HOLDABLES,
	SF_COUNT_V2 = SF_PLACED,
	SF_COUNT_V3 = SF_VIEW,
	SF_COUNT_V4 = SF_FIGHT
};

enum {
	SC_WEAPON, SC_WEAPONSTATE, SC_SABERMOVE, SC_SABERBLOCKED, SC_TORSOANIM, SC_LEGSANIM, SC_STANCE, SC_FORCESEL,
	SC_HANDEXTEND, SC_PMTYPE, SC_GAMETYPE, SC_TEAM, SC_FORCESIDE, SC_MOVEDIR,
	SC_MAP,														// version 3: which map (its name as a row of a table)
	SC_COUNT,
	SC_COUNT_V2 = SC_MAP
};

enum {
	EF_SEEN, EF_AGE, EF_FORWARD, EF_RIGHT, EF_UP, EF_DISTANCE, EF_NEAR, EF_BEARING_SIN, EF_BEARING_COS, EF_PITCH_OFF,
	EF_VEL_FORWARD, EF_VEL_RIGHT, EF_VEL_UP, EF_FACING_SIN, EF_FACING_COS, EF_ITS_PITCH, EF_PLAYER, EF_SAMETEAM,
	EF_DUELPARTNER, EF_ISDEAD, EF_HOLSTERED, EF_SABERINFLIGHT, EF_ONGROUND, EF_SABERLOCKED, EF_INDUEL, EF_ELECTRIFIED,
	EF_POWERSACTIVE,											// one for each force power
	EF_HEARD = EF_POWERSACTIVE + NUM_FORCE_POWERS,				// version 3: a player out of sight it hears now
	// version 5: a player's saber blocked, or a saber hitting them, since its last step (the game's events, at the
	// point on the body); a thrown saber in the air, and whether it is its own
	EF_BLOCKED_NOW, EF_SABERHIT_NOW, EF_THROWN_SABER, EF_MINE,
	EF_COUNT,
	EF_COUNT_V2 = EF_HEARD,
	EF_COUNT_V4 = EF_BLOCKED_NOW
};

enum { EC_ETYPE, EC_WEAPON, EC_SABERMOVE, EC_TORSOANIM, EC_LEGSANIM, EC_STANCE, EC_ITEM, EC_WEAPONSTATE, EC_COUNT };

// an action: one choice from each of these, and each button held or not
enum { AH_FORWARD, AH_RIGHT, AH_UP, AH_YAW, AH_PITCH, AH_GENCMD, AH_WEAPON, AH_FORCESEL, AH_COUNT };

typedef struct { const char *name; int size; } padTable_t;
typedef struct { const char *name; int table; } padCat_t;
typedef struct { const char *name; int size; const float *values; } padHead_t;
typedef struct { const char *name; int bit; } padButton_t;

#define PAD_YAWS		21
#define PAD_PITCHES		15
#define PAD_BUTTONS		8
#define PAD_CHOICES		( 3 + 3 + 3 + PAD_YAWS + PAD_PITCHES + 32 + 32 + 32 )
#define PAD_LOGITS		( PAD_CHOICES + PAD_BUTTONS )

extern const padTable_t		padTables[T_COUNT];
extern const padCat_t		padSelfCats[SC_COUNT];
extern const padCat_t		padEntCats[EC_COUNT];
extern const float			padYaw[PAD_YAWS];
extern const float			padPitch[PAD_PITCHES];
extern const padHead_t		padHeads[AH_COUNT];
extern const padButton_t	padButtons[PAD_BUTTONS];

// the player's own counts as a step begins: its score, its deaths, its hits on others (all from its
// player state), and the damage it did to other players (the server's count; -1 where unknown)
enum { PT_SCORE, PT_KILLED, PT_HITS, PT_DEALT, PAD_TALLIES };

typedef struct {
	float	selfF[SF_COUNT];
	int		selfC[SC_COUNT];
	float	entF[PAD_SLOTS][EF_COUNT];
	int		entC[PAD_SLOTS][EC_COUNT];
	int		there[PAD_SLOTS];
	// not seen by a network: what the trainer's rewards are worked out from (written in a file's record)
	int		tally[PAD_TALLIES];
	// also not seen by a network, for each slot: who is there (its entity number, -1 none), the damage they
	// did to the player since its last step, the hits the player landed on them since then (an estimate:
	// a client is not told whom it hit), and the damage the player did to them (-1: unknown, as on a client)
	int		who[PAD_SLOTS];
	int		hitBy[PAD_SLOTS];
	int		hitsTo[PAD_SLOTS];
	int		dealtTo[PAD_SLOTS];
	// also not seen by a network: an intent model's score for the player at this step and whether its working
	// setting had it in combat (ai_padawan_intent.h; -1 when no intent model scored it)
	float	intent;
	int		combat;
	// also not seen by a network: the goal its intent model's goals chose (ai_padawan_walk.h PG_*; -1: none chose)
	// and its navigation specialist's goal inputs at this step (zeros when it plays none)
	int		goal;
	float	goalF[PAD_GOAL_INPUTS];
	// and, for the trainer's rewards, where it is going (x y z) and the seconds the way there takes, and what
	// happened to its target this step (PGE_*: arrived, stuck, a new one)
	float	goalTo[4];
	int		goalEvent;
} padObs_t;

typedef struct {
	int		choice[AH_COUNT];
	int		button[PAD_BUTTONS];
	float	yaw, pitch;				// degrees a step, as they were (a choice is the nearest of its head's values)
} padAct_t;

// the text that says all of the above: in an observations file's header, and its hash in a network.
// A version before this one (PAD_OBS_OLDEST and on) is the first numbers of each part of this one.
const std::string	&PadSpec_Text( int version = PAD_OBS_VERSION );
unsigned			PadSpec_Hash( int version = PAD_OBS_VERSION );
int					PadSpec_Version( unsigned hash );				// the version a hash is of, 0 if none this engine knows

// what a client is sent: its own state, the entities of its snapshot, the areas it can see into, and
// each client's team from the configstrings (-1: nobody there)
typedef struct {
	int						time;				// the snapshot's (the game's) time
	int						gametype;
	const playerState_t		*ps;
	const entityState_t		*const *ents;
	int						numEnts;
	const byte				*areaBits;			// a bit set: that area can be seen into
	int						team[MAX_CLIENTS];
	const char				*map;				// the map's name (serverinfo's mapname)
} padView_t;

// what it remembers between steps: where it last saw each player; its health and shields and its hits on
// others at its last step (who hurt it and whom it hit since)
typedef struct {
	struct { int time; vec3_t origin; } seen[MAX_CLIENTS];
	int			lastLife, lastHits;
	qboolean	haveLast;
	// version 5: its damage events counted so far, and the saber events it has counted (an event lasts in the
	// snapshots for a while: each is counted once)
	int			lastDamage;
	struct { int num, time; } events[16];
} padMemory_t;

// version: what to make (an older one for a network made for it: nothing heard, its memory its own)
void PadObs_Make( const padView_t &v, padMemory_t &m, padObs_t &o, int version = PAD_OBS_VERSION );
// the depth view and the ground probe (version 4) of a player whose origin, view angles, view height and velocity
// these are: SF_COUNT - SF_VIEW numbers to out; and, when given, where each trace and probe point ended and what it
// hit (PAD_VIEW_RAYS + PAD_PROBES of each; a probe's kind: PVK_FLOOR, PVK_NOTHING without a floor, PVK_WALL blocked)
void PadObs_View( const vec3_t origin, const vec3_t viewangles, float viewheight, const vec3_t velocity, float *out,
	vec3_t *ends = NULL, int *kinds = NULL );
// how far it could run each of eight ways round from where it faces (a fraction of PAD_ROOM_FAR) before a wall, a rise
// it cannot step up or a drop of more than PAD_ROOM_DROP: what perception learns to tell from the depth view (written
// in files, not seen by a network)
#define PAD_ROOM_FAR		512.0f
#define PAD_ROOM_DROP		160.0f
void PadObs_Room( const vec3_t origin, float yaw, float *out );
// a version 3 observations file of the ai_padawan folder made version 4: the depth view traced again for every
// step from its place, facing and pitch, on the map loaded now (which must be the file's). 0 and why on failure,
// else the number of steps
int PadFile_Reobserve( const char *in, const char *out, const char *map, char *why, int whySize );
int PadObs_Team( const char *playerConfigstring );			// a CS_PLAYERS configstring's team, -1 if empty

// what was pressed in a step, from every input of it
typedef struct {
	int			cmds;
	int			buttons, gencmd, yawSum, pitchSum;
	usercmd_t	last;
	qboolean	haveLast;
} padInput_t;

void PadInput_Begin( padInput_t &in );
void PadInput_Add( padInput_t &in, const usercmd_t *cmd, qboolean counting );
void PadInput_Pressed( const padInput_t &in, int stepMsec, padAct_t &a );

// an observations file: "JKPO", the version, the header (the spec, its hash, the record, and any
// lines given), then every record in one zlib stream
typedef struct padFile_s padFile_t;

padFile_t *PadFile_Open( fileHandle_t f, const char *name, const char *extraHeader );
void PadFile_Step( padFile_t *pf, int time, int client, int flags, int msec, const padObs_t &o, const padAct_t &a,
	const float *logits );
int PadFile_Close( padFile_t *pf );			// the number of steps it holds
const char *PadFile_Name( const padFile_t *pf );

#endif
