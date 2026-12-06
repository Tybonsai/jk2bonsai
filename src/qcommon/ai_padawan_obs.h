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
#define PAD_FAR			1024.0f		// things that are not players are told of this near
#define PAD_REMEMBER	5000		// a player out of sight is "last seen there" this long
#define PAD_OBS_VERSION	2

// who a step of a file is
#define PAD_FLAG_BOT		1		// a bot
#define PAD_FLAG_NETWORK	2		// a network chose its input
#define PAD_FLAG_OWN		4		// recorded by the player's own client

enum {
	T_WEAPON, T_WEAPONSTATE, T_SABERMOVE, T_SABERBLOCKED, T_ANIM, T_STANCE, T_FORCEPOWER, T_HANDEXTEND,
	T_PMTYPE, T_GAMETYPE, T_TEAM, T_FORCESIDE, T_MOVEDIR, T_ETYPE, T_ITEM, T_COUNT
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
	SF_COUNT
};

enum {
	SC_WEAPON, SC_WEAPONSTATE, SC_SABERMOVE, SC_SABERBLOCKED, SC_TORSOANIM, SC_LEGSANIM, SC_STANCE, SC_FORCESEL,
	SC_HANDEXTEND, SC_PMTYPE, SC_GAMETYPE, SC_TEAM, SC_FORCESIDE, SC_MOVEDIR, SC_COUNT
};

enum {
	EF_SEEN, EF_AGE, EF_FORWARD, EF_RIGHT, EF_UP, EF_DISTANCE, EF_NEAR, EF_BEARING_SIN, EF_BEARING_COS, EF_PITCH_OFF,
	EF_VEL_FORWARD, EF_VEL_RIGHT, EF_VEL_UP, EF_FACING_SIN, EF_FACING_COS, EF_ITS_PITCH, EF_PLAYER, EF_SAMETEAM,
	EF_DUELPARTNER, EF_ISDEAD, EF_HOLSTERED, EF_SABERINFLIGHT, EF_ONGROUND, EF_SABERLOCKED, EF_INDUEL, EF_ELECTRIFIED,
	EF_POWERSACTIVE,											// one for each force power
	EF_COUNT = EF_POWERSACTIVE + NUM_FORCE_POWERS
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

typedef struct {
	float	selfF[SF_COUNT];
	int		selfC[SC_COUNT];
	float	entF[PAD_SLOTS][EF_COUNT];
	int		entC[PAD_SLOTS][EC_COUNT];
	int		there[PAD_SLOTS];
} padObs_t;

typedef struct {
	int		choice[AH_COUNT];
	int		button[PAD_BUTTONS];
	float	yaw, pitch;				// degrees a step, as they were (a choice is the nearest of its head's values)
} padAct_t;

// the text that says all of the above: in an observations file's header, and its hash in a network
const std::string	&PadSpec_Text( void );
unsigned			PadSpec_Hash( void );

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
} padView_t;

// what it remembers between steps: where it last saw each player
typedef struct {
	struct { int time; vec3_t origin; } seen[MAX_CLIENTS];
} padMemory_t;

void PadObs_Make( const padView_t &v, padMemory_t &m, padObs_t &o );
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
