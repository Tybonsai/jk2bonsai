// bg_movesets.c -- both games: movement sets, a clip per gait and direction for each weapon class
// and saber style, and the choice of animation on a server that does not make it

#include "q_shared.h"
#include "bg_public.h"
#include "bg_local.h"
#include "anims.h"

extern stringID_table_t animTable[MAX_ANIMATIONS+1];

/*
================
Movement sets

JK2 moves a character with one run and one back-run and turns the whole lower body the way it
goes. A movement set gives a weapon class or saber style a clip of its own per gait and direction:
the hips turn into the movement in the clip itself and the chest keeps facing the aim.
bg_pmove.c picks a set's clip by the keys held; cgame turns the legs by what is left between the
keys' direction and the clip's.

Which clip plays for which set, gait and direction, which way each travels and on which frames its
feet land is data of the mod that brings the clips: models/players/_humanoid/movesets.cfg, beside
the animation table whose rows the clips are in. Without that file there are no sets and everything
moves as in JK2.

movesets.cfg is words (COM_Parse; // comments):

  clip <animation> <set> <gait> <heading> <first step> <frames between steps>
      a set's clip. heading: where it travels, in degrees from forward, left positive; "still" for
      an idle. The steps: the frame a foot first lands on and the frames between landings.
  dirs <set> <gait> <animation> (nine)
      what plays for movementDir 0..7 (forward, forward-left, left, back-left, back, back-right,
      right, forward-right) and then standing still; "-" is JK2's own.
  turnedHead <share>
      a walk played turned toward a strafe turns the whole body (BG_MoveAnimTurnsBody): the share of
      that turn the head takes back toward the view. It depends on the clips' neck poses.

  sets: rifle pistol saberMedium saberStrong unarmed saberFast    gaits: run walk crouch
================
*/
#define MOVESETS_FILE	"models/players/_humanoid/movesets.cfg"
#define MAX_MOVE_ANIMS	192

static const char	*moveSetNames[MOVESET_NUM] = { "rifle", "pistol", "saberMedium", "saberStrong", "unarmed", "saberFast" };
static const char	*moveGaitNames[GAIT_NUM] = { "run", "walk", "crouch" };

static moveAnim_t	moveAnims[MAX_MOVE_ANIMS];
static int			moveAnimCount;
static int			moveTable[MOVESET_NUM][GAIT_NUM][9];
static int			moveAnimRow[MAX_TOTALANIMATIONS];	// an animation's row in moveAnims, plus one; 0: in no set
static float		moveTurnedHead;
static char			moveSetsText[32768];

static void MoveSets_Clear( void ) {
	int set, gait, dir;

	moveAnimCount = 0;
	moveTurnedHead = 0.2f;
	memset( moveAnimRow, 0, sizeof( moveAnimRow ) );
	for ( set = 0; set < MOVESET_NUM; set++ ) {
		for ( gait = 0; gait < GAIT_NUM; gait++ ) {
			for ( dir = 0; dir < 9; dir++ ) {
				moveTable[set][gait][dir] = -1;
			}
		}
	}
}

static int MoveSets_Name( const char *token, const char **names, int count ) {
	int i;

	for ( i = 0; i < count; i++ ) {
		if ( !Q_stricmp( token, names[i] ) ) {
			return i;
		}
	}
	return -1;
}

// one line after its first word; qfalse: not as described above
static qboolean MoveSets_Line( const char *word, const char **p ) {
	int		anim = -1, set, gait, dir;
	char	*token;

	if ( !Q_stricmp( word, "turnedHead" ) ) {
		token = COM_ParseExt( p, qtrue );
		if ( !token[0] ) {
			return qfalse;
		}
		moveTurnedHead = atof( token );
		return qtrue;
	}
	if ( !Q_stricmp( word, "clip" ) ) {
		anim = GetIDForString( animTable, COM_ParseExt( p, qtrue ) );
	} else if ( Q_stricmp( word, "dirs" ) ) {
		return qfalse;
	}
	set = MoveSets_Name( COM_ParseExt( p, qtrue ), moveSetNames, MOVESET_NUM );
	gait = MoveSets_Name( COM_ParseExt( p, qtrue ), moveGaitNames, GAIT_NUM );
	if ( set < 0 || gait < 0 ) {
		return qfalse;
	}
	if ( !Q_stricmp( word, "clip" ) ) {
		moveAnim_t *move;

		if ( anim < 0 || anim >= MAX_TOTALANIMATIONS || moveAnimRow[anim] || moveAnimCount >= MAX_MOVE_ANIMS ) {
			return qfalse;
		}
		move = &moveAnims[moveAnimCount];
		move->anim = anim;
		move->set = set;
		move->gait = gait;
		token = COM_ParseExt( p, qtrue );
		move->heading = !Q_stricmp( token, "still" ) ? MOVE_STILL : atoi( token );
		move->stepFirst = atoi( COM_ParseExt( p, qtrue ) );
		token = COM_ParseExt( p, qtrue );
		if ( !token[0] ) {
			return qfalse;
		}
		move->stepEvery = atof( token );
		moveAnimRow[anim] = ++moveAnimCount;
		return qtrue;
	}
	for ( dir = 0; dir < 9; dir++ ) {
		token = COM_ParseExt( p, qtrue );
		if ( !token[0] ) {
			return qfalse;
		}
		if ( !strcmp( token, "-" ) ) {
			continue;
		}
		anim = GetIDForString( animTable, token );
		if ( anim < 0 ) {
			return qfalse;
		}
		moveTable[set][gait][dir] = anim;
	}
	return qtrue;
}

/*
Reads the mod's movement sets. Game and cgame each call this once, before anything asks for a set.
qfalse: there is no such file, or it is not as described above; then there are no sets.
*/
qboolean BG_LoadMoveSets( void ) {
	fileHandle_t	f;
	int				len;
	const char		*p;
	char			*token;

	MoveSets_Clear();
	len = trap_FS_FOpenFile( MOVESETS_FILE, &f, FS_READ );
	if ( !f ) {
		return qfalse;
	}
	if ( len <= 0 || len >= (int)sizeof( moveSetsText ) ) {
		trap_FS_FCloseFile( f );
		return qfalse;
	}
	trap_FS_Read( moveSetsText, len, f );
	moveSetsText[len] = 0;
	trap_FS_FCloseFile( f );

	p = moveSetsText;
	while ( 1 ) {
		char word[16];

		token = COM_ParseExt( &p, qtrue );
		if ( !token[0] ) {
			break;
		}
		Q_strncpyz( word, token, sizeof( word ) );
		if ( !MoveSets_Line( word, &p ) ) {
			Com_Printf( S_COLOR_YELLOW "%s: a \"%s\" line is not a movement set's; no sets are used\n", MOVESETS_FILE, word );
			MoveSets_Clear();
			return qfalse;
		}
	}
	return (qboolean)( moveAnimCount > 0 );
}

qboolean BG_MoveSetsLoaded( void ) {
	return (qboolean)( moveAnimCount > 0 );
}

int BG_MoveSet( const playerState_t *ps ) {
	return BG_MoveSetFor( ps->weapon, (qboolean)!!ps->saberHolstered, (qboolean)!!ps->dualBlade, ps->fd.saberAnimLevel );
}

// the same from what an entity state carries of a player
int BG_MoveSetFor( int weapon, qboolean holstered, qboolean dual, int saberLevel ) {
	switch ( weapon ) {
	case WP_SABER:
		if ( holstered ) {
			return MOVESET_UNARMED;
		}
		if ( dual ) {
			return -1;
		}
		if ( saberLevel == FORCE_LEVEL_2 ) {
			return MOVESET_SABER_MEDIUM;
		}
		if ( saberLevel == FORCE_LEVEL_3 ) {
			return MOVESET_SABER_STRONG;
		}
		return MOVESET_SABER_FAST;
	case WP_STUN_BATON:
	case WP_BRYAR_PISTOL:
	case WP_THERMAL:
	case WP_TRIP_MINE:
	case WP_DET_PACK:
		return MOVESET_PISTOL;
	case WP_BLASTER:
	case WP_DISRUPTOR:
	case WP_BOWCASTER:
	case WP_REPEATER:
	case WP_DEMP2:
	case WP_FLECHETTE:
	case WP_ROCKET_LAUNCHER:
		return MOVESET_RIFLE;
	default:
		return -1;
	}
}

int BG_MoveSetAnim( int set, int gait, int dir ) {
	if ( set < 0 || set >= MOVESET_NUM || gait < 0 || gait >= GAIT_NUM ) {
		return -1;
	}
	if ( dir == MOVE_STILL ) {
		dir = 8;
	}
	if ( dir < 0 || dir > 8 ) {
		return -1;
	}
	return moveTable[set][gait][dir];
}

const moveAnim_t *BG_MoveAnimInfo( int anim ) {
	anim &= ~ANIM_TOGGLEBIT;
	if ( anim < 0 || anim >= MAX_TOTALANIMATIONS || !moveAnimRow[anim] ) {
		return NULL;
	}
	return &moveAnims[moveAnimRow[anim] - 1];
}

/*
Whether a set's clip, played turned by BG_MoveAnimYaw, carries the whole body round with it: a walk
a quarter turn or more from its own direction. Such a walk is a character walking freely, facing
the way it goes, with only its head turned back toward the view (cg_players.c): the set with no
weapon walks to the side like that.
*/
qboolean BG_MoveAnimTurnsBody( int anim, int dir ) {
	const moveAnim_t *move = BG_MoveAnimInfo( anim );
	int turn;

	if ( !move || move->gait != GAIT_WALK ) {
		return qfalse;
	}
	turn = BG_MoveAnimYaw( anim, dir );
	return (qboolean)( turn >= 90 || turn <= -90 );
}

float BG_MoveTurnedHead( void ) {
	return moveTurnedHead;
}

/*
How far the legs turn from the view while a set's animation plays and the player moves in
movementDir dir. A clip that travels the way the player moves needs no turn; a set without
diagonals plays its forward or back clip turned the 45 degrees that are left.
*/
int BG_MoveAnimYaw( int anim, int dir ) {
	const moveAnim_t *move = BG_MoveAnimInfo( anim );
	int turn;

	if ( !move || move->heading == MOVE_STILL || dir < 0 || dir > 7 ) {
		return 0;
	}
	turn = dir * 45 - move->heading;
	while ( turn > 180 ) {
		turn -= 360;
	}
	while ( turn < -180 ) {
		turn += 360;
	}
	// the keys changed and the animation has not followed yet; unless the set plays this clip for
	// this direction itself (the set with no weapon walks to each side on its forward walk, turned)
	if ( ( turn > 60 || turn < -60 ) && BG_MoveSetAnim( move->set, move->gait, dir ) != ( anim & ~ANIM_TOGGLEBIT ) ) {
		return 0;
	}
	return turn;
}

/*
================
A server that does not make this module's choices

The movement sets, the rifle's own raise and lower, the thrown mines and the one-handed stun baton
are choices of animation that pmove makes, so they are the server's. On a server that does not
make them (another game module, or this one without a mod's movement sets: bg_moveSetServer off)
pmove makes JK2's choices, so cgame's prediction is the server's own; cgame then shows the same
animations by translating what the server sends for every player, the local one included:
BG_DisplayAnims. Nothing but the choice of animation ever differed, so nothing is lost but what an
entity state does not say about another player (see idle there).
================
*/
qboolean bg_moveSetServer = qtrue;

// a weapon's stance and attack animation, this module's (own) or JK2's
int BG_WeaponReadyAnim( int weapon, qboolean own ) {
	if ( weapon <= WP_NONE || weapon >= WP_NUM_WEAPONS ) {
		return -1;
	}
	if ( weapon == WP_STUN_BATON ) {
		return own ? TORSO_WEAPONREADY2 : TORSO_WEAPONREADY3;
	}
	return WeaponReadyAnim[weapon];
}

int BG_WeaponAttackAnim( int weapon, qboolean own ) {
	if ( weapon <= WP_NONE || weapon >= WP_NUM_WEAPONS ) {
		return -1;
	}
	if ( weapon == WP_STUN_BATON ) {
		return own ? BOTH_ATTACK2 : BOTH_ATTACK3;
	}
	if ( weapon == WP_TRIP_MINE || weapon == WP_DET_PACK ) {
		return own ? BOTH_THERMAL_THROW : BOTH_ATTACK3;
	}
	return WeaponAttackAnim[weapon];
}

// does the server make this module's choices? The game module says so of itself once its movement
// sets are read (g_main.c), cgame from the serverinfo
void BG_SetMoveSetServer( qboolean own ) {
	bg_moveSetServer = own;
	WeaponReadyAnim[WP_STUN_BATON] = BG_WeaponReadyAnim( WP_STUN_BATON, own );
	WeaponAttackAnim[WP_STUN_BATON] = BG_WeaponAttackAnim( WP_STUN_BATON, own );
	WeaponAttackAnim[WP_TRIP_MINE] = BG_WeaponAttackAnim( WP_TRIP_MINE, own );
	WeaponAttackAnim[WP_DET_PACK] = BG_WeaponAttackAnim( WP_DET_PACK, own );
}

// JK2's animation for moving, as a movement set's clip for the direction (PM_Footsteps); else -1
static int BG_MoveFromStock( int anim, int set, int dir ) {
	int gait;

	switch ( anim ) {
	case BOTH_RUN1:
	case BOTH_RUNBACK1:
		gait = GAIT_RUN;
		break;
	case BOTH_WALK1:
	case BOTH_WALKBACK1:
		gait = GAIT_WALK;
		break;
	case BOTH_CROUCH1WALK:
	case BOTH_CROUCH1WALKBACK:
		gait = GAIT_CROUCH;
		break;
	case BOTH_CROUCH1IDLE:
		gait = GAIT_CROUCH;
		dir = MOVE_STILL;
		break;
	default:
		return -1;
	}
	return BG_MoveSetAnim( set, gait, dir );
}

/*
What to show for a player whose animations a stock pmove chose. legsAnim and torsoAnim come in as
sent (toggle bit included) and go out translated; dir is the movementDir. idle: the weapon is at
the ready with no shot or timer running. pmove knows that; for another player cgame takes it
from how long ago the torso's animation last changed, which is the one thing guessed here.
*/
void BG_DisplayAnims( int weapon, qboolean holstered, qboolean dual, int saberLevel, int dir, qboolean idle,
						int flags, int *legsAnim, int *torsoAnim ) {
	int legs = *legsAnim & ~ANIM_TOGGLEBIT;
	int torso = *torsoAnim & ~ANIM_TOGGLEBIT;
	int newLegs = legs, newTorso = torso;
	int set, anim;
	const moveAnim_t *move;
	qboolean moves = (qboolean)!!( flags & ANIMSET_MOVE ), poses = (qboolean)!!( flags & ANIMSET_POSE );

	if ( weapon <= WP_NONE || weapon >= WP_NUM_WEAPONS || !flags ) {
		return;
	}
	set = moves ? BG_MoveSetFor( weapon, holstered, dual, saberLevel ) : -1;

	// legs: PM_Footsteps
	anim = BG_MoveFromStock( legs, set, dir );
	if ( anim >= 0 ) {
		newLegs = anim;
	} else if ( !poses ) {
		// JK2's own stances
	} else if ( weapon == WP_SABER ) {
		if ( legs == BOTH_STAND2 && !holstered && !dual )
		{ // each style stands on its own stance's legs
			newLegs = saberLevel == FORCE_LEVEL_3 ? BOTH_SABERSLOW_STANCE
				: saberLevel == FORCE_LEVEL_2 ? BOTH_STAND2 : BOTH_SABERFAST_STANCE;
		}
	} else if ( legs == BG_WeaponReadyAnim( weapon, qfalse ) ) {
		newLegs = BG_WeaponReadyAnim( weapon, qtrue );
	}
	move = BG_MoveAnimInfo( newLegs );

	// torso
	if ( weapon == WP_SABER ) {
		if ( torso == legs )
		{ // the saber at the ready carries the legs' animation (bg_saber.c)
			newTorso = newLegs;
		}
		else if ( ( anim = BG_MoveFromStock( torso, set, dir ) ) >= 0 )
		{ // and keeps it for a moment when the legs stop
			newTorso = anim;
		}
		else if ( ( legs == BOTH_WALKBACK1 || legs == BOTH_WALKBACK2 ) && move && newLegs != legs
			&& ( torso == BOTH_STAND2 || torso == BOTH_SABERFAST_STANCE || torso == BOTH_SABERSLOW_STANCE ) )
		{ // JK2 holds the stance walking backwards (bg_saber.c: so the blade does not cut through a leg);
		  // a set's walk is one whole-body clip that holds the blade itself, and on a server that chooses
		  // the sets the torso plays it (its legs are not BOTH_WALKBACK1 there)
			newTorso = newLegs;
		}
	} else {
		int readyStock = BG_WeaponReadyAnim( weapon, qfalse ), ready = BG_WeaponReadyAnim( weapon, poses );
		int attackStock = BG_WeaponAttackAnim( weapon, qfalse );
		qboolean gun = (qboolean)( ( set == MOVESET_RIFLE || set == MOVESET_PISTOL )
			&& weapon != WP_THERMAL && weapon != WP_TRIP_MINE && weapon != WP_DET_PACK );
		qboolean withLegs = (qboolean)( gun && move && move->set == set );

		if ( torso == TORSO_DROPWEAP1 || torso == TORSO_RAISEWEAP1 )
		{ // PM_WeaponChangeAnim
			if ( poses && ready == TORSO_WEAPONREADY3 ) {
				newTorso = torso == TORSO_DROPWEAP1 ? TORSO_DROPWEAP4 : TORSO_RAISEWEAP4;
			}
		}
		else if ( torso == readyStock )
		{ // PM_MoveSetTorsoAnim
			newTorso = withLegs ? newLegs : ready;
		}
		else if ( gun && idle && ( torso == attackStock || torso == BOTH_ATTACK4 ) )
		{
			newTorso = withLegs ? newLegs : ready;
		}
		else if ( torso == attackStock )
		{
			newTorso = BG_WeaponAttackAnim( weapon, poses );
		}
	}

	*legsAnim = newLegs | ( *legsAnim & ANIM_TOGGLEBIT );
	*torsoAnim = newTorso | ( *torsoAnim & ANIM_TOGGLEBIT );
}

// a movement set's clip as JK2's animation for the same gait, forwards or backwards
static int BG_StockFromMove( const moveAnim_t *move ) {
	qboolean back = (qboolean)( move->heading != MOVE_STILL && ( move->heading > 90 || move->heading < -90 ) );

	switch ( move->gait ) {
	case GAIT_RUN:
		return back ? BOTH_RUNBACK1 : BOTH_RUN1;
	case GAIT_WALK:
		return back ? BOTH_WALKBACK1 : BOTH_WALK1;
	default:
		return move->heading == MOVE_STILL ? BOTH_CROUCH1IDLE : back ? BOTH_CROUCH1WALKBACK : BOTH_CROUCH1WALK;
	}
}

/*
The other way, on a server that chose the new animations itself: what JK2 would have chosen, for
the parts whose flag is NOT set (the player switched them off). The server's choice of clip says
which way the player moves, so nothing is guessed.
*/
void BG_StockAnims( int weapon, int flags, int *legsAnim, int *torsoAnim ) {
	int legs = *legsAnim & ~ANIM_TOGGLEBIT;
	int torso = *torsoAnim & ~ANIM_TOGGLEBIT;
	const moveAnim_t *move;

	if ( weapon <= WP_NONE || weapon >= WP_NUM_WEAPONS ) {
		return;
	}
	if ( !( flags & ANIMSET_MOVE ) ) {
		move = BG_MoveAnimInfo( torso );
		if ( move ) {
			torso = weapon == WP_SABER ? BG_StockFromMove( move ) : BG_WeaponReadyAnim( weapon, qtrue );
		}
		move = BG_MoveAnimInfo( legs );
		if ( move ) {
			legs = BG_StockFromMove( move );
		}
	}
	if ( !( flags & ANIMSET_POSE ) ) {
		if ( weapon == WP_SABER ) {
			if ( legs == BOTH_SABERFAST_STANCE || legs == BOTH_SABERSLOW_STANCE ) {
				legs = BOTH_STAND2;
			}
		} else {
			if ( legs == BG_WeaponReadyAnim( weapon, qtrue ) ) {
				legs = BG_WeaponReadyAnim( weapon, qfalse );
			}
			if ( torso == BG_WeaponReadyAnim( weapon, qtrue ) ) {
				torso = BG_WeaponReadyAnim( weapon, qfalse );
			} else if ( torso == BG_WeaponAttackAnim( weapon, qtrue ) ) {
				torso = BG_WeaponAttackAnim( weapon, qfalse );
			} else if ( torso == TORSO_DROPWEAP4 ) {
				torso = TORSO_DROPWEAP1;
			} else if ( torso == TORSO_RAISEWEAP4 ) {
				torso = TORSO_RAISEWEAP1;
			}
		}
	}
	*legsAnim = legs | ( *legsAnim & ANIM_TOGGLEBIT );
	*torsoAnim = torso | ( *torsoAnim & ANIM_TOGGLEBIT );
}
