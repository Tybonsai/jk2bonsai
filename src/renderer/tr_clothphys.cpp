/*
Cloth and hair physics for the parts of created characters (a mod's parts bring the data).

A part with cloth or hair to simulate carries a physics block in each surface of its .glm
that moves with it: after the surface's texture coordinates and inside its size (ofsEnd), so the
join of a created character, which copies surfaces whole, keeps it, and any other
reader of the file passes over it. The block:

	"CLPH" int version (1) int systemSize, system (systemSize bytes), int numVerts,
	numVerts x 4 x (unsigned short output, unsigned short weight * 65535)

and the system (the same in every surface of the part):

	"CLPS" int version (1 to 3) int kind (1 bone chains: hair, braids, head tails; 2 cloth) char key[16]
	float gravity (units/s^2), damping, inertia, stiffness, thickness, iterations, cone (radians),
	turn (version 3: the share of the model's own turn the particles feel; before, `inertia`)
	int numParticles, each: vec3 bind, short parent, short pinned, short bones[4], float weights[4], float maxDistance
	(version 3: and vec3 normal, float backstop: its outward direction in bind space, and how far it may
	go under its animated place along it; backstop < 0: none)
	int numEdges, each: unsigned short a, b, float rest, float stiffness
	int numOutputs, each: short type (0 a particle's translation, 1 a bone), short origin, short aim, short anchor
	int numColliders, each: short bone, short pad, vec3 a, vec3 b, float radius   (a capsule in bind space;
	version 3: and float radiusB, the radius at b: a tapered capsule)
	(version 2) int numTethers, each: unsigned short particle, anchor, float rest   (long range
	attachments: a free particle stays within `rest` of the pinned particle nearest it along the cloth)

Every surface of a part carries its own copy of the system: copies with the same content are one
system here, so a part is simulated once per entity however many surfaces it has.

Each frame the front end (R_ClothPhysics, from R_AddGhoulSurfaces once the bones are transformed) steps
the systems of every model drawn at the LOD it is drawn at, one simulation per model of each entity
(keyed by its Ghoul2 instance), in the model's own space: a particle's animated place is where the
bones put its bind position; pinned particles stay there, the rest fall, swing, keep their links'
lengths, stay outside the bones' capsules and within maxDistance of their animated place, a chain
link within the cone of its animated direction, and take `inertia` of the entity's own motion through
the world (a cloth solver's linear velocity scale). Every output then holds the
difference between its simulated and its animated transform, and RB_SurfaceGhoul adds each vertex's
weighted share of those to the position and normal it skinned. With r_clothPhysics 0 nothing is added.

Settings. Each system runs with a set of settings (clothSetting_e): its data's, then what the item's own
settings file says (clothphysics/<key>.cfg, "name value" lines, in the mod's packages or written by
clothphys_save into the home folder), then, while it is the item being edited (r_clothItem holds its key),
the r_cloth_* cvars live. clothphys_list lists the systems drawn lately, clothphys_edit [key|next|prev] picks
one and copies its settings into the cvars (the in-game PHYSICS TUNING page's sliders), clothphys_save
writes them as its file, clothphys_reload reads the files again, clothphys_defaults puts the data's back
into the cvars. r_clothPhysicsDebug 2 draws the simulation's points, links and capsules.

The Custom Character screen's PHYSICS tab (the ui module) tunes a piece on its preview. For it:
- r_partPick "<x> <y> <left> <top>" (pixels): the part of a created character under that point of the
  scene whose refdef starts at (left, top), answered in r_partPicked (its part id, or "none") once
  that scene is drawn: the nearest triangle of the Ghoul2 surfaces drawn there.
- r_partOutline "<part id> <left> <top>": that part drawn with an outline round its silhouette in that
  scene. Each batch of its surfaces marks the pixels it covers in the stencil buffer as it is drawn;
  when the scene is through, the part's hull (its vertices a little out along their normals) is drawn
  where the part itself is not: only the border is left, none of the lines inside it that the hull
  of every layer of a jacket gave. (Without a stencil buffer: that hull, front faces culled.)
- r_clothTravel "<x> <y> <z>": added to the entity's origin for the physics in scenes without a
  world: the travel a preview, standing in place, would have in a game (a jump's rise and fall).
- clothphys_edit part <id>: the first system of that part drawn lately.

What keeps the drawn cloth calm:
- smooth: steps are a fixed 1/60 s, frames whole milliseconds (16 at com_maxfps 60, 8 at 125). A frame
  without a step drew the cloth where it was while the body moved on, then the next caught up: a
  stutter every other frame at 125, and cloth left inside a limb that had moved (a long coat in
  the fast style's run: 12 % of its vertices under the skin with 16 ms frames, 2 % with steady
  1/60 s ones). The drawn offsets from the animated places are the last two steps', carried on by how
  far into the next step the frame is: 2, ahead of the last step (no later than the simulation: what
  a capsule pushed out is out at once; the default), or 1, between the last two (a step behind, and
  the calmest: a third of the jitter of 2 on a front apron, for a few vertices more under a limb
  that moves fast).
- soft: the leash (maxDistance), the backstop and the capsules move a particle without setting it
  moving: Verlet reads speed from position, so every such snap threw it back the other way.
- relative: damping takes off speed relative to the animated places' own, so a cloth follows the
  body undamped and only its swing about it is calmed.
- maxSpeed: a particle moves at most this many units a second relative to its animated place: what a
  landing (800 units a second to none) or the legs' instant turn hands the cloth is cut.
*/
#include "tr_local.h"

#ifndef DEDICATED
#include "../ghoul2/G2.h"
#include "../ghoul2/G2_local.h"
#include <map>
#include <string>
#include <vector>
#include <chrono>

static cvar_t	*r_clothPhysics;
static cvar_t	*r_clothPhysicsDebug;
static cvar_t	*r_clothItem;					// the key of the item whose settings the r_cloth_* cvars are
static cvar_t	*r_clothLabel;				// (what it is, for the tuning page)
static cvar_t	*r_partPick, *r_partPicked, *r_partOutline, *r_clothTravel;	// the creator's preview (see above)

enum clothSetting_e {
	CLS_STIFFNESS,		// the share of the way back to its animated place a particle is pulled each step
	CLS_DAMPING,			// the share of its speed taken off each step
	CLS_RELATIVE,		// 1: of its speed relative to its animated place's (the body followed undamped)
	CLS_MAXSPEED,		// units a second it may move relative to its animated place; 0: no limit
	CLS_TRAVEL,			// the share of the entity's travel through the world it feels (inertia)
	CLS_TURN,			// ... and of its turn
	CLS_REACH,			// times each particle's maxDistance
	CLS_GRAVITY,			// times gravity
	CLS_ITERATIONS,		// solver passes a step (1..16)
	CLS_BACKSTOP,		// times each particle's backstop (how far under its animated place it may go); 0: none
	CLS_THICKNESS,		// times the system's thickness (how far out of a capsule it stays)
	CLS_CONE,			// degrees a chain link may turn from its animated direction
	CLS_SMOOTH,			// the drawn cloth between steps: 0 as stepped, 1 between the last two, 2 ahead of the last
	CLS_SOFT,			// the share of a leash, backstop or capsule correction kept out of the speed
	CLS_DRAPE,			// (chains) 1: their rest is the chain hanging under gravity, not its modelled pose
	CLS_COUNT
};
static const char *clothSettingNames[CLS_COUNT] = { "stiffness", "damping", "relative", "maxSpeed", "travel", "turn",
	"reach", "gravity", "iterations", "backstop", "thickness", "cone", "smooth", "soft", "drape" };
static cvar_t	*clothSettingCvars[CLS_COUNT];

#define CLOTH_STEP		( 1.0f / 60.0f )
#define CLOTH_MAX_STEPS	4
#define CLOTH_RESET_MS	400				// a gap longer than this (not drawn, a pause) starts the system afresh
#define CLOTH_RESET_DIST	96.0f			// ... and so does a jump of the entity (a teleport, a respawn)

struct clothParticle_t {
	vec3_t	bind;
	short	parent, pinned;
	short	bones[4];
	float	weights[4];
	float	maxDistance;
	vec3_t	normal;						// (version 3) outward, bind space
	float	backstop;					// how far under its animated place along it it may go; < 0: no limit
};

struct clothEdge_t {
	unsigned short	a, b;
	float			rest, stiffness;
};

struct clothOutput_t {
	short	type, origin, aim, anchor;
};

struct clothCollider_t {
	short	bone, pad;
	vec3_t	a, b;
	float	radius, radiusB;			// at a and at b (version 3; before, the same)
};

struct clothTether_t {
	unsigned short	particle, anchor;
	float			rest;
};

struct clothSystem_t {
	int						size;
	unsigned				sum;					// of its bytes: the cache entry is the model's still
	int						kind;
	char					key[16];
	float					gravity, damping, inertia, stiffness, thickness, cone, turn;
	int						iterations;
	bool					backstops;				// any particle has one
	std::vector<float>		caps;					// (version 3) per particle and collider: the largest radius it
													// pushes that particle out to; empty: no limits
	std::vector<clothParticle_t>	particles;
	std::vector<clothEdge_t>		edges;
	std::vector<clothOutput_t>	outputs;
	std::vector<clothCollider_t>	colliders;
	std::vector<clothTether_t>	tethers;
	float					data[CLS_COUNT];			// the settings its data gives
	float					settings[CLS_COUNT];		// ... and its settings file over them
	bool					fromFile;
	float					capsThickness;			// the thickness the caps were made with
	const float				*capsFrom;				// ... and the positions (the rest's, or the particles' bind)
	std::vector<float>		rest;					// (drape) the chain hanging at rest, bind space; empty: not made
	float					restThickness;			// the thickness it was made with
};

struct clothInstance_t {
	const clothSystem_t		*sys;
	int						lastTime;
	int						lastFrame;				// tr.frameCount when it was last simulated
	float					accum;
	qboolean				valid;
	vec3_t					origin, axis[3];		// the entity's at the last step
	std::vector<float>		x, prev;				// particles: simulated (model space), 3 floats each
	std::vector<float>		target;					// animated
	std::vector<float>		model;					// (drape) the modelled places animated: what the bones turn from
	std::vector<float>		normal;					// the particles' outward normals there (the backstops')
	std::vector<float>		delta;					// per output: a 3x4 matrix (simulated - animated)
	std::vector<float>		offset;					// (r_clothPhysicsDebug: each particle's x - target last frame)
	std::vector<float>		tLast;					// the animated places at the last step
	std::vector<float>		oPrev, oCur;			// (smooth) x - target after the step before last, and the last
	std::vector<float>		shown;					// the particles as drawn this frame
	std::vector<float>		held;					// (soft) a step's particles before its hard corrections
	std::vector<float>		jit1, jit2;				// (r_clothPhysicsDebug) the drawn offsets one and two frames ago
	int						jitTime1, jitTime2;		// ... and when those frames were
	std::vector<float>		caps;					// (r_clothPhysicsDebug 2) the capsules this frame: a, b, ra, rb
};

// parsed systems: by their content (one per part), and by the address of each copy in a loaded model
static std::map<std::string, clothSystem_t *>		clothByContent;
static std::map<const byte *, clothSystem_t *>	clothSystems;
// simulations, by (the entity's Ghoul2 instance, its model's index in it, the system)
struct clothKey_t {
	const void	*ghoul2;
	int			model;
	const clothSystem_t *sys;
	bool operator<( const clothKey_t &o ) const {
		if ( ghoul2 != o.ghoul2 ) return ghoul2 < o.ghoul2;
		if ( model != o.model ) return model < o.model;
		return sys < o.sys;
	}
};
static std::map<clothKey_t, clothInstance_t>	clothInstances;
// this frame's simulations as the back end finds them: by (the model's transformed bone list, system)
struct clothDrawn_t {
	const clothInstance_t	*inst;
	int					time;
};
static std::map<std::pair<const void *, const clothSystem_t *>, clothDrawn_t>	clothDrawn;
static int	clothLastPurge;				// tr.frameCount of the last look for simulations no longer drawn
#define CLOTH_PURGE_FRAMES	600			// ... gone after this many frames without being drawn

static void Cloth_List_f( void );
static void Cloth_Edit_f( void );
static void Cloth_Save_f( void );
static void Cloth_Reload_f( void );
static void Cloth_Defaults_f( void );

void R_ClothPhysicsInit( void ) {
	r_clothPhysics = ri.Cvar_Get( "r_clothPhysics", "1", CVAR_ARCHIVE );
	r_clothPhysicsDebug = ri.Cvar_Get( "r_clothPhysicsDebug", "0", 0 );		// 1: prints; 2: and draws
	r_clothItem = ri.Cvar_Get( "r_clothItem", "", 0 );
	r_clothLabel = ri.Cvar_Get( "r_clothLabel", "", 0 );
	r_partPick = ri.Cvar_Get( "r_partPick", "", 0 );
	r_partPicked = ri.Cvar_Get( "r_partPicked", "", 0 );
	r_partOutline = ri.Cvar_Get( "r_partOutline", "", 0 );
	r_clothTravel = ri.Cvar_Get( "r_clothTravel", "", 0 );
	for ( int k = 0; k < CLS_COUNT; k++ ) {
		clothSettingCvars[k] = ri.Cvar_Get( va( "r_cloth_%s", clothSettingNames[k] ), "0", 0 );
	}
	ri.Cmd_AddCommand( "clothphys_list", Cloth_List_f );
	ri.Cmd_AddCommand( "clothphys_edit", Cloth_Edit_f );
	ri.Cmd_AddCommand( "clothphys_save", Cloth_Save_f );
	ri.Cmd_AddCommand( "clothphys_reload", Cloth_Reload_f );
	ri.Cmd_AddCommand( "clothphys_defaults", Cloth_Defaults_f );
}

// models are freed on a renderer restart or a map change: what points into them goes with them
void R_ClothPhysicsClear( void ) {
	for ( std::map<std::string, clothSystem_t *>::iterator it = clothByContent.begin(); it != clothByContent.end(); ++it ) {
		delete it->second;
	}
	clothByContent.clear();
	clothSystems.clear();
	clothInstances.clear();
	clothDrawn.clear();
}

void R_ClothPhysicsShutdown( void ) {
	R_ClothPhysicsClear();
	ri.Cmd_RemoveCommand( "clothphys_list" );
	ri.Cmd_RemoveCommand( "clothphys_edit" );
	ri.Cmd_RemoveCommand( "clothphys_save" );
	ri.Cmd_RemoveCommand( "clothphys_reload" );
	ri.Cmd_RemoveCommand( "clothphys_defaults" );
}

static const byte *Cloth_Block( const mdxmSurface_t *surf ) {
	int	bare = surf->ofsVerts + surf->numVerts * ( sizeof( mdxmVertex_t ) + sizeof( mdxmVertexTexCoord_t ) );

	if ( surf->ofsEnd - bare < 16 ) {
		return NULL;
	}
	const byte *b = (const byte *)surf + bare;
	if ( memcmp( b, "CLPH", 4 ) || *(const int *)( b + 4 ) != 1 ) {
		return NULL;
	}
	int size = *(const int *)( b + 8 );
	if ( size < 64 || bare + 12 + size + 4 > surf->ofsEnd ) {
		return NULL;
	}
	return b;
}

// (of its first bytes: the key, the parameters and the first particles; with the size, enough to tell
// another model's block at a reused address, and cheap enough for every surface drawn)
static unsigned Cloth_Sum( const byte *s, int size ) {
	unsigned sum = 2166136261u;
	for ( int i = 0; i < size && i < 256; i++ ) {
		sum = ( sum ^ s[i] ) * 16777619u;
	}
	return sum;
}

// A point's distance from a capsule's axis, and where along it (0..1) the nearest point is
static float Cloth_AxisDistance( const vec3_t a, const vec3_t b, const vec3_t p, float *along ) {
	vec3_t	ab, ap, q;
	float	len2 = 0, t = 0;

	VectorSubtract( b, a, ab );
	VectorSubtract( p, a, ap );
	len2 = DotProduct( ab, ab );
	if ( len2 > 1e-6f ) {
		t = DotProduct( ap, ab ) / len2;
		t = t < 0 ? 0 : t > 1 ? 1 : t;
	}
	VectorMA( a, t, ab, q );
	if ( along ) {
		*along = t;
	}
	return Distance( p, q );
}

// (version 3) A particle the bind pose has inside a capsule (a short hair's joints in the head's, a braid
// lying on the back in the spine's: the capsules are fitted to the body's average girth) is pushed out of
// it only to where it is at bind, not to the capsule's surface: that turned short hair over into the head
// and shoved braids off the back. Every other particle is pushed out to the surface, wherever the
// animation has it: a ponytail the head's tilt swings into the back comes out of it.
static void Cloth_Caps( clothSystem_t *sys, float thickness, const float *rest ) {
	size_t	nc = sys->colliders.size(), np = sys->particles.size();

	sys->capsThickness = thickness;
	sys->capsFrom = rest;
	sys->caps.assign( np * nc, 1e9f );
	for ( size_t c = 0; c < nc; c++ ) {
		const clothCollider_t &col = sys->colliders[c];
		for ( size_t i = 0; i < np; i++ ) {
			float	t, d = Cloth_AxisDistance( col.a, col.b, rest ? rest + i * 3 : sys->particles[i].bind, &t );
			float	r = col.radius + ( col.radiusB - col.radius ) * t + thickness;
			if ( d < r ) {
				sys->caps[i * nc + c] = d;
			}
		}
	}
}

// "name value" lines of clothphysics/<key>.cfg over the data's settings
static void Cloth_LoadSettings( clothSystem_t *sys ) {
	char	path[MAX_QPATH];
	char	*buf = NULL;

	memcpy( sys->settings, sys->data, sizeof( sys->settings ) );
	sys->fromFile = false;
	Com_sprintf( path, sizeof( path ), "clothphysics/%s.cfg", sys->key );
	int len = ri.FS_ReadFile( path, (void **)&buf );
	if ( len <= 0 || !buf ) {
		return;
	}
	std::string text( buf, len );
	ri.FS_FreeFile( buf );
	size_t at = 0;
	while ( at < text.size() ) {
		size_t end = text.find( '\n', at );
		std::string line = text.substr( at, end == std::string::npos ? std::string::npos : end - at );
		at = end == std::string::npos ? text.size() : end + 1;
		char	name[64];
		float	value;
		if ( line.compare( 0, 2, "//" ) == 0 || sscanf( line.c_str(), "%63s %f", name, &value ) != 2 ) {
			continue;
		}
		for ( int k = 0; k < CLS_COUNT; k++ ) {
			if ( !Q_stricmp( name, clothSettingNames[k] ) ) {
				sys->settings[k] = value;
				sys->fromFile = true;
			}
		}
	}
}

// the settings a system runs with this frame: the edited item's from the cvars
static const float *Cloth_Settings( const clothSystem_t *sys, float *live ) {
	if ( r_clothItem && r_clothItem->string[0] && !strcmp( r_clothItem->string, sys->key ) ) {
		for ( int k = 0; k < CLS_COUNT; k++ ) {
			live[k] = clothSettingCvars[k]->value;
		}
		return live;
	}
	return sys->settings;
}

static const clothSystem_t *Cloth_System( const byte *block ) {
	const byte *s = block + 12;
	int size = *(const int *)( block + 8 );
	unsigned sum = Cloth_Sum( s, size );
	std::map<const byte *, clothSystem_t *>::iterator it = clothSystems.find( s );

	if ( it != clothSystems.end() ) {
		if ( it->second->size == size && it->second->sum == sum ) {
			return it->second;
		}
		clothSystems.erase( it );						// (another model's block at a reused address)
	}
	int version = *(const int *)( s + 4 );
	if ( memcmp( s, "CLPS", 4 ) || version < 1 || version > 3 ) {
		return NULL;
	}
	char content[64];
	Com_sprintf( content, sizeof( content ), "%.16s %i %u", (const char *)s + 12, size, sum );
	std::map<std::string, clothSystem_t *>::iterator c = clothByContent.find( content );
	if ( c != clothByContent.end() ) {
		clothSystems[s] = c->second;
		return c->second;
	}
	const byte *end = s + size;
	clothSystem_t *sys = new clothSystem_t;
	sys->size = size;
	sys->sum = sum;
	const byte *p = s + 8;
	const float *f;
	int i, n;

	sys->kind = *(const int *)p; p += 4;
	memcpy( sys->key, p, 16 ); sys->key[15] = 0; p += 16;
	f = (const float *)p;
	sys->gravity = f[0]; sys->damping = f[1]; sys->inertia = f[2]; sys->stiffness = f[3];
	sys->thickness = f[4]; sys->iterations = (int)f[5]; sys->cone = f[6];
	sys->turn = version >= 3 ? f[7] : sys->inertia;
	sys->backstops = false;
	p += 32;
	const int particleSize = version >= 3 ? 60 : 44, colliderSize = version >= 3 ? 36 : 32;
	n = *(const int *)p; p += 4;
	for ( i = 0; i < n && p + particleSize <= end; i++, p += particleSize ) {
		clothParticle_t q;
		memcpy( q.bind, p, 12 );
		q.parent = *(const short *)( p + 12 );
		q.pinned = *(const short *)( p + 14 );
		memcpy( q.bones, p + 16, 8 );
		memcpy( q.weights, p + 24, 16 );
		q.maxDistance = *(const float *)( p + 40 );
		VectorClear( q.normal );
		q.backstop = -1;
		if ( version >= 3 ) {
			memcpy( q.normal, p + 44, 12 );
			q.backstop = *(const float *)( p + 56 );
			if ( q.backstop >= 0 && !q.pinned ) {
				sys->backstops = true;
			}
		}
		sys->particles.push_back( q );
	}
	n = *(const int *)p; p += 4;
	for ( i = 0; i < n && p + 12 <= end; i++, p += 12 ) {
		clothEdge_t e;
		e.a = *(const unsigned short *)p;
		e.b = *(const unsigned short *)( p + 2 );
		e.rest = *(const float *)( p + 4 );
		e.stiffness = *(const float *)( p + 8 );
		sys->edges.push_back( e );
	}
	n = *(const int *)p; p += 4;
	for ( i = 0; i < n && p + 8 <= end; i++, p += 8 ) {
		clothOutput_t o;
		memcpy( &o, p, 8 );
		sys->outputs.push_back( o );
	}
	n = *(const int *)p; p += 4;
	for ( i = 0; i < n && p + colliderSize <= end; i++, p += colliderSize ) {
		clothCollider_t c;
		c.bone = *(const short *)p;
		memcpy( c.a, p + 4, 12 );
		memcpy( c.b, p + 16, 12 );
		c.radius = *(const float *)( p + 28 );
		c.radiusB = version >= 3 ? *(const float *)( p + 32 ) : c.radius;
		sys->colliders.push_back( c );
	}
	if ( version >= 2 && p + 4 <= end ) {
		n = *(const int *)p; p += 4;
		for ( i = 0; i < n && p + 8 <= end; i++, p += 8 ) {
			clothTether_t t;
			t.particle = *(const unsigned short *)p;
			t.anchor = *(const unsigned short *)( p + 2 );
			t.rest = *(const float *)( p + 4 );
			if ( t.particle < sys->particles.size() && t.anchor < sys->particles.size() ) {
				sys->tethers.push_back( t );
			}
		}
	}
	if ( version >= 3 ) {
		Cloth_Caps( sys, sys->thickness, NULL );
	}
	if ( sys->iterations < 1 ) sys->iterations = 1;
	if ( sys->iterations > 16 ) sys->iterations = 16;
	{
		float *d = sys->data;
		d[CLS_STIFFNESS] = sys->stiffness; d[CLS_DAMPING] = sys->damping; d[CLS_RELATIVE] = 0; d[CLS_MAXSPEED] = 0;
		d[CLS_TRAVEL] = sys->inertia; d[CLS_TURN] = sys->turn; d[CLS_REACH] = 1; d[CLS_GRAVITY] = 1;
		d[CLS_ITERATIONS] = (float)sys->iterations; d[CLS_BACKSTOP] = 1; d[CLS_THICKNESS] = 1;
		d[CLS_CONE] = RAD2DEG( sys->cone ); d[CLS_SMOOTH] = 2; d[CLS_SOFT] = 0; d[CLS_DRAPE] = 0;
		if ( sys->kind == 2 ) {
			// cloth: damping of its swing about the body only, a speed limit relative to it, corrections
			// kept out of its speed, drawn between the last two steps (measured on a front apron)
			d[CLS_RELATIVE] = 1; d[CLS_MAXSPEED] = 150; d[CLS_SOFT] = 1; d[CLS_SMOOTH] = 1;
		}
	}
	Cloth_LoadSettings( sys );
	clothByContent[content] = sys;
	clothSystems[s] = sys;
	return sys;
}

static void Cloth_Transform( const mdxaBone_t &m, const vec3_t in, vec3_t out ) {
	out[0] = m.matrix[0][0] * in[0] + m.matrix[0][1] * in[1] + m.matrix[0][2] * in[2] + m.matrix[0][3];
	out[1] = m.matrix[1][0] * in[0] + m.matrix[1][1] * in[1] + m.matrix[1][2] * in[2] + m.matrix[1][3];
	out[2] = m.matrix[2][0] * in[0] + m.matrix[2][1] * in[1] + m.matrix[2][2] * in[2] + m.matrix[2][3];
}

static const mdxaBone_t *Cloth_Bone( const mdxaBone_v &bones, int b ) {
	return b >= 0 && (size_t)b < bones.size() ? &bones[b].second : NULL;
}

// where the bones put each particle now, and (normals, when there are backstops) its outward direction
#define CLOTH_DRAPE_STEPS		240		// steps of 1/60 s a chain falls to its rest

/*
(drape) A chain's rest: from its modelled pose, in the bind pose, its root held, let fall under gravity
until it hangs, its links kept, out of the capsules (radius and thickness). A braid modelled sticking
out behind the head (made to fall once it is simulated) kept to that
pose: its cone, max distance and backstop are measured from its animated place. With a rest, they are
measured from the chain hanging there, and the bones are turned from their modelled place.
*/
static const float *Cloth_Rest( const clothSystem_t *sys, float thickness ) {
	clothSystem_t	*w = (clothSystem_t *)sys;
	size_t		n = sys->particles.size(), i;

	if ( sys->rest.size() == n * 3 && sys->restThickness == thickness ) {
		return &sys->rest[0];
	}
	std::vector<float> x( n * 3 ), prev( n * 3 );
	for ( i = 0; i < n; i++ ) {
		VectorCopy( sys->particles[i].bind, &x[i * 3] );
	}
	prev = x;
	const float g = -sys->gravity * CLOTH_STEP * CLOTH_STEP;
	for ( int step = 0; step < CLOTH_DRAPE_STEPS; step++ ) {
		for ( i = 0; i < n; i++ ) {
			if ( sys->particles[i].pinned ) {
				continue;
			}
			float *p = &x[i * 3], *o = &prev[i * 3];
			vec3_t v;
			VectorSubtract( p, o, v );
			VectorCopy( p, o );
			VectorMA( p, 0.9f, v, p );
			p[2] += g;
		}
		for ( int it = 0; it < 8; it++ ) {
			for ( size_t e = 0; e < sys->edges.size(); e++ ) {
				const clothEdge_t &ed = sys->edges[e];
				if ( ed.a >= n || ed.b >= n ) {
					continue;
				}
				float	wa = sys->particles[ed.a].pinned ? 0.0f : 1.0f, wb = sys->particles[ed.b].pinned ? 0.0f : 1.0f;
				float	*pa = &x[ed.a * 3], *pb = &x[ed.b * 3];
				vec3_t	d;
				float	len;
				if ( wa + wb <= 0 ) {
					continue;
				}
				VectorSubtract( pb, pa, d );
				len = VectorLength( d );
				if ( len < 1e-6f ) {
					continue;
				}
				float k = ( len - ed.rest ) / ( len * ( wa + wb ) );
				VectorMA( pa, wa * k, d, pa );
				VectorMA( pb, -wb * k, d, pb );
			}
			for ( size_t c = 0; c < sys->colliders.size(); c++ ) {
				const clothCollider_t &col = sys->colliders[c];
				for ( i = 0; i < n; i++ ) {
					if ( sys->particles[i].pinned ) {
						continue;
					}
					float	*p = &x[i * 3], t, d = Cloth_AxisDistance( col.a, col.b, p, &t );
					float	r = col.radius + ( col.radiusB - col.radius ) * t + thickness;
					if ( d < r && d > 1e-4f ) {
						vec3_t ab, q, ap;
						VectorSubtract( col.b, col.a, ab );
						VectorMA( col.a, t, ab, q );
						VectorSubtract( p, q, ap );
						VectorMA( q, r / d, ap, p );
					}
				}
			}
		}
	}
	w->rest = x;
	w->restThickness = thickness;
	return &w->rest[0];
}

// where the bones put each of the given bind-space points now (the particles' own: their bind), and
// (normals, when there are backstops) the particles' outward directions
static void Cloth_Targets( const clothSystem_t *sys, const mdxaBone_v &bones, float *out, float *normals, const float *points = NULL ) {
	for ( size_t i = 0; i < sys->particles.size(); i++ ) {
		const clothParticle_t &q = sys->particles[i];
		const float *bind = points ? points + i * 3 : q.bind;
		vec3_t	acc = { 0, 0, 0 }, nrm = { 0, 0, 0 }, t;
		float	total = 0;

		for ( int k = 0; k < 4; k++ ) {
			const mdxaBone_t *m = q.weights[k] > 0 ? Cloth_Bone( bones, q.bones[k] ) : NULL;
			if ( m ) {
				Cloth_Transform( *m, bind, t );
				VectorMA( acc, q.weights[k], t, acc );
				total += q.weights[k];
				if ( normals ) {
					for ( int r = 0; r < 3; r++ ) {
						nrm[r] += q.weights[k] * ( m->matrix[r][0] * q.normal[0] + m->matrix[r][1] * q.normal[1] + m->matrix[r][2] * q.normal[2] );
					}
				}
			}
		}
		if ( total > 0 ) {
			VectorScale( acc, 1.0f / total, out + i * 3 );
		} else {
			VectorCopy( bind, out + i * 3 );
		}
		if ( normals ) {
			VectorNormalize( nrm );
			VectorCopy( nrm, normals + i * 3 );
		}
	}
}

// a point of the world, from the model's space at one moment to its space at another
static void Cloth_Carry( const vec3_t o0, vec3_t a0[3], const vec3_t o1, vec3_t a1[3], const float *in, float *out ) {
	vec3_t	w;
	int		k;

	VectorCopy( o0, w );
	for ( k = 0; k < 3; k++ ) {
		VectorMA( w, in[k], a0[k], w );
	}
	VectorSubtract( w, o1, w );
	for ( k = 0; k < 3; k++ ) {
		out[k] = DotProduct( w, a1[k] );
	}
}

// Out of each capsule (version 3: no further out than its cap, Cloth_Caps)
static void Cloth_Collide( const clothSystem_t *sys, const mdxaBone_v &bones, float *x, float thickness, const float *rest ) {
	const size_t nc = sys->colliders.size();
	if ( !sys->caps.empty() && ( sys->capsThickness != thickness || sys->capsFrom != rest ) ) {
		Cloth_Caps( (clothSystem_t *)sys, thickness, rest );		// (the thickness or the rest was changed: tuning)
	}
	const float *caps = sys->caps.size() == sys->particles.size() * nc ? &sys->caps[0] : NULL;

	for ( size_t c = 0; c < sys->colliders.size(); c++ ) {
		const clothCollider_t &col = sys->colliders[c];
		const mdxaBone_t *m = Cloth_Bone( bones, col.bone );
		vec3_t	a, b, ab;
		float	len2, r;

		if ( !m ) {
			continue;
		}
		Cloth_Transform( *m, col.a, a );
		Cloth_Transform( *m, col.b, b );
		VectorSubtract( b, a, ab );
		len2 = DotProduct( ab, ab );
		for ( size_t i = 0; i < sys->particles.size(); i++ ) {
			float	*p = x + i * 3, t = 0, d;
			vec3_t	q, ap;

			if ( sys->particles[i].pinned ) {
				continue;
			}
			VectorSubtract( p, a, ap );
			if ( len2 > 1e-6f ) {
				t = DotProduct( ap, ab ) / len2;
				t = t < 0 ? 0 : t > 1 ? 1 : t;
			}
			VectorMA( a, t, ab, q );
			VectorSubtract( p, q, ap );
			d = VectorLength( ap );
			r = col.radius + ( col.radiusB - col.radius ) * t + thickness;		// (tapered)
			if ( caps && caps[i * nc + c] < r ) {
				r = caps[i * nc + c];
			}
			if ( d < r ) {
				if ( d < 1e-4f ) {
					continue;
				}
				VectorMA( q, r / d, ap, p );
			}
		}
	}
}

static void Cloth_Step( clothInstance_t &inst, const mdxaBone_v &bones, const vec3_t gravity, const float *S ) {
	const clothSystem_t *sys = inst.sys;
	float	*x = &inst.x[0], *prev = &inst.prev[0], *t = &inst.target[0];
	const float *tl = inst.tLast.size() == inst.target.size() ? &inst.tLast[0] : t;
	const float *nt = sys->backstops && inst.normal.size() == inst.target.size() ? &inst.normal[0] : NULL;
	size_t	n = sys->particles.size(), i;
	float	damping = S[CLS_DAMPING] < 0 ? 0 : S[CLS_DAMPING] > 1 ? 1 : S[CLS_DAMPING];
	float	keep = 1.0f - damping;
	float	vmax = S[CLS_MAXSPEED] > 0 ? S[CLS_MAXSPEED] * CLOTH_STEP : 0;		// (per step)
	bool	relative = S[CLS_RELATIVE] > 0 || vmax > 0;
	int		iterations = (int)S[CLS_ITERATIONS];
	float	thickness = sys->thickness * S[CLS_THICKNESS];
	float	cone = DEG2RAD( S[CLS_CONE] );
	float	soft = S[CLS_SOFT] < 0 ? 0 : S[CLS_SOFT] > 1 ? 1 : S[CLS_SOFT];
	const float *rest = sys->kind == 1 && S[CLS_DRAPE] > 0 ? Cloth_Rest( sys, thickness ) : NULL;

	iterations = iterations < 1 ? 1 : iterations > 16 ? 16 : iterations;
	for ( i = 0; i < n; i++ ) {
		float *p = x + i * 3, *o = prev + i * 3;
		if ( sys->particles[i].pinned ) {
			VectorCopy( t + i * 3, p );
			VectorCopy( p, o );
			continue;
		}
		vec3_t v;
		VectorSubtract( p, o, v );
		VectorCopy( p, o );
		if ( relative ) {
			// the animated place's own motion since the last step is followed whole; only the rest is
			// damped, and limited to vmax
			vec3_t	va, rel;
			VectorSubtract( t + i * 3, tl + i * 3, va );
			VectorSubtract( v, va, rel );
			if ( vmax > 0 ) {
				float l = VectorLength( rel );
				if ( l > vmax ) {
					VectorScale( rel, vmax / l, rel );
				}
			}
			VectorAdd( p, va, p );
			VectorMA( p, keep, rel, p );
		} else {
			VectorMA( p, keep, v, p );
		}
		VectorMA( p, CLOTH_STEP * CLOTH_STEP, gravity, p );
	}
	for ( int it = 0; it < iterations; it++ ) {
		for ( size_t e = 0; e < sys->edges.size(); e++ ) {
			const clothEdge_t &ed = sys->edges[e];
			if ( ed.a >= n || ed.b >= n ) {
				continue;
			}
			float	*pa = x + ed.a * 3, *pb = x + ed.b * 3;
			float	wa = sys->particles[ed.a].pinned ? 0.0f : 1.0f, wb = sys->particles[ed.b].pinned ? 0.0f : 1.0f;
			vec3_t	d;
			float	len, k;

			if ( wa + wb <= 0 ) {
				continue;
			}
			VectorSubtract( pb, pa, d );
			len = VectorLength( d );
			if ( len < 1e-6f ) {
				continue;
			}
			k = ed.stiffness * ( len - ed.rest ) / ( len * ( wa + wb ) );
			VectorMA( pa, wa * k, d, pa );
			VectorMA( pb, -wb * k, d, pb );
		}
		if ( sys->kind == 1 && cone < 3.1f ) {
			// a chain link stays within the cone of its animated direction (the constraint's limits)
			float cosCone = cos( cone ), sinCone = sin( cone );
			for ( i = 0; i < n; i++ ) {
				int par = sys->particles[i].parent;
				if ( par < 0 || sys->particles[i].pinned ) {
					continue;
				}
				vec3_t	ad, sd, axis;
				float	*p = x + i * 3, *pp = x + par * 3;
				float	len, c;
				VectorSubtract( t + i * 3, t + par * 3, ad );
				VectorSubtract( p, pp, sd );
				len = VectorLength( sd );
				if ( VectorNormalize( ad ) < 1e-6f || len < 1e-6f ) {
					continue;
				}
				c = DotProduct( sd, ad ) / len;
				if ( c >= cosCone ) {
					continue;
				}
				// the direction on the cone's edge nearest the simulated one
				VectorMA( sd, -DotProduct( sd, ad ), ad, axis );
				if ( VectorNormalize( axis ) < 1e-6f ) {
					PerpendicularVector( axis, ad );
				}
				for ( int k = 0; k < 3; k++ ) {
					p[k] = pp[k] + len * ( ad[k] * cosCone + axis[k] * sinCone );
				}
			}
		}
		Cloth_Collide( sys, bones, x, thickness, rest );
		for ( size_t k = 0; k < sys->tethers.size(); k++ ) {
			const clothTether_t &th = sys->tethers[k];
			float	*p = x + th.particle * 3, *a = x + th.anchor * 3;
			vec3_t	d;
			float	len;
			VectorSubtract( p, a, d );
			len = VectorLength( d );
			if ( len > th.rest && len > 1e-6f ) {
				VectorMA( a, th.rest / len, d, p );
			}
		}
	}
	if ( soft > 0 ) {
		inst.held.resize( n * 3 );
	}
	for ( i = 0; i < n; i++ ) {
		const clothParticle_t &q = sys->particles[i];
		float	*p = x + i * 3, *a = t + i * 3;
		vec3_t	d;
		float	len, reach = q.maxDistance * S[CLS_REACH];

		if ( q.pinned ) {
			continue;
		}
		if ( S[CLS_STIFFNESS] > 0 ) {
			VectorSubtract( a, p, d );
			VectorMA( p, S[CLS_STIFFNESS], d, p );
		}
		if ( soft > 0 ) {
			VectorCopy( p, &inst.held[i * 3] );
		}
		VectorSubtract( p, a, d );
		len = VectorLength( d );
		if ( len > reach ) {
			VectorMA( a, reach / len, d, p );
		}
		if ( nt && q.backstop >= 0 && S[CLS_BACKSTOP] > 0 ) {
			// the backstop: no further than `backstop` under the animated place, along its
			// outward normal there. The outfit as animated lies outside the body, so this keeps the cloth
			// off it wherever the body is under it, whatever the capsules make of it
			float back = q.backstop * S[CLS_BACKSTOP];
			VectorSubtract( p, a, d );
			float under = DotProduct( d, nt + i * 3 );
			if ( under < -back ) {
				VectorMA( p, -back - under, nt + i * 3, p );
			}
		}
	}
	if ( nt ) {
		Cloth_Collide( sys, bones, x, thickness, rest );		// once more: what maxDistance pulled back stays outside
	}
	if ( soft > 0 ) {
		// (soft) what the leash, the backstop and the capsules moved is not read as speed next step
		for ( i = 0; i < n; i++ ) {
			if ( !sys->particles[i].pinned ) {
				for ( int k = 0; k < 3; k++ ) {
					prev[i * 3 + k] += soft * ( x[i * 3 + k] - inst.held[i * 3 + k] );
				}
			}
		}
	}
}

// the rotation taking direction a onto direction b (both non-zero)
static void Cloth_RotationBetween( const vec3_t a0, const vec3_t b0, float r[3][3] ) {
	vec3_t	a, b, axis;
	float	c, s, k;

	VectorCopy( a0, a );
	VectorCopy( b0, b );
	VectorNormalize( a );
	VectorNormalize( b );
	CrossProduct( a, b, axis );
	s = VectorLength( axis );
	c = DotProduct( a, b );
	if ( s < 1e-6f ) {
		memset( r, 0, sizeof( float ) * 9 );
		r[0][0] = r[1][1] = r[2][2] = 1;			// (opposite directions do not occur within a cone)
		return;
	}
	VectorScale( axis, 1.0f / s, axis );
	k = 1 - c;
	r[0][0] = c + axis[0] * axis[0] * k;
	r[0][1] = axis[0] * axis[1] * k - axis[2] * s;
	r[0][2] = axis[0] * axis[2] * k + axis[1] * s;
	r[1][0] = axis[1] * axis[0] * k + axis[2] * s;
	r[1][1] = c + axis[1] * axis[1] * k;
	r[1][2] = axis[1] * axis[2] * k - axis[0] * s;
	r[2][0] = axis[2] * axis[0] * k - axis[1] * s;
	r[2][1] = axis[2] * axis[1] * k + axis[0] * s;
	r[2][2] = c + axis[2] * axis[2] * k;
}

static void Cloth_Deltas( clothInstance_t &inst, const mdxaBone_v &bones, const float *S ) {
	const clothSystem_t *sys = inst.sys;
	const float *t = &inst.target[0];
	size_t	n = sys->particles.size();

	// (smooth) the animated places now plus the offsets of the last two steps, carried on by how far
	// into the next step this frame is: from the last step's (2), or from the one before it (1); else
	// as simulated
	inst.shown = inst.x;
	if ( S[CLS_SMOOTH] > 0 && inst.oPrev.size() == n * 3 && inst.oCur.size() == n * 3 ) {
		float a = inst.accum / CLOTH_STEP;
		a = a < 0 ? 0 : a > 1 ? 1 : a;
		if ( S[CLS_SMOOTH] >= 2 ) {
			a += 1;
		}
		for ( size_t i = 0; i < n * 3; i++ ) {
			inst.shown[i] = t[i] + inst.oPrev[i] + a * ( inst.oCur[i] - inst.oPrev[i] );
		}
	}
	const float *x = &inst.shown[0];

	inst.delta.assign( sys->outputs.size() * 12, 0.0f );
	for ( size_t o = 0; o < sys->outputs.size(); o++ ) {
		const clothOutput_t &out = sys->outputs[o];
		float *d = &inst.delta[o * 12];

		if ( out.origin < 0 || (size_t)out.origin >= sys->particles.size() ) {
			continue;
		}
		if ( out.type == 0 ) {							// cloth: the particle's displacement
			for ( int k = 0; k < 3; k++ ) {
				d[k * 4 + 3] = x[out.origin * 3 + k] - t[out.origin * 3 + k];
			}
			continue;
		}
		const mdxaBone_t *A = Cloth_Bone( bones, out.anchor );
		if ( !A || out.aim < 0 || (size_t)out.aim >= sys->particles.size() ) {
			continue;
		}
		// the bone turned about its joint so it aims where it is simulated to, and moved with its joint:
		// S(v) = so + R (A v - ao); the delta S - A
		vec3_t	ad, sd;
		float	R[3][3];
		// (from the bone's modelled place, where it hangs at a rest of its own: drape)
		const float *m = inst.model.size() == n * 3 ? &inst.model[0] : t;
		const float *ao = m + out.origin * 3, *so = x + out.origin * 3;
		VectorSubtract( m + out.aim * 3, ao, ad );
		VectorSubtract( x + out.aim * 3, so, sd );
		if ( VectorLength( ad ) < 1e-6f || VectorLength( sd ) < 1e-6f ) {
			continue;
		}
		Cloth_RotationBetween( ad, sd, R );
		for ( int r = 0; r < 3; r++ ) {
			for ( int c = 0; c < 4; c++ ) {
				float s = R[r][0] * A->matrix[0][c] + R[r][1] * A->matrix[1][c] + R[r][2] * A->matrix[2][c];
				if ( c == 3 ) {
					s += so[r] - ( R[r][0] * ao[0] + R[r][1] * ao[1] + R[r][2] * ao[2] );
				}
				d[r * 4 + c] = s - A->matrix[r][c];
			}
		}
	}
}

// the entity's origin for the physics: in a scene without a world, with r_clothTravel added
static void Cloth_Origin( const trRefEntity_t *ent, vec3_t out ) {
	VectorCopy( ent->e.origin, out );
	if ( ( tr.refdef.rdflags & RDF_NOWORLDMODEL ) && r_clothTravel && r_clothTravel->string[0] ) {
		vec3_t add = { 0, 0, 0 };
		sscanf( r_clothTravel->string, "%f %f %f", &add[0], &add[1], &add[2] );
		VectorAdd( out, add, out );
	}
}

static void Cloth_Reset( clothInstance_t &inst, const trRefEntity_t *ent, const vec3_t origin ) {
	inst.x = inst.target;
	inst.prev = inst.target;
	inst.tLast = inst.target;
	inst.oPrev.assign( inst.target.size(), 0.0f );
	inst.oCur.assign( inst.target.size(), 0.0f );
	inst.jit1.clear();
	inst.jit2.clear();
	inst.accum = 0;
	inst.valid = qtrue;
	VectorCopy( origin, inst.origin );
	AxisCopy( ent->e.axis, inst.axis );
}

static void Cloth_Simulate( clothInstance_t &inst, const trRefEntity_t *ent, const mdxaBone_v &bones, int time ) {
	const clothSystem_t *sys = inst.sys;
	size_t	n = sys->particles.size();
	float	live[CLS_COUNT];
	const float *S = Cloth_Settings( sys, live );
	vec3_t	origin;

	Cloth_Origin( ent, origin );
	inst.lastFrame = tr.frameCount;
	inst.target.resize( n * 3 );
	if ( sys->backstops ) {
		inst.normal.resize( n * 3 );
	}
	{
		const float *rest = sys->kind == 1 && S[CLS_DRAPE] > 0 ? Cloth_Rest( sys, sys->thickness * S[CLS_THICKNESS] ) : NULL;
		Cloth_Targets( sys, bones, &inst.target[0], sys->backstops ? &inst.normal[0] : NULL, rest );
		if ( rest ) {
			inst.model.resize( n * 3 );
			Cloth_Targets( sys, bones, &inst.model[0], NULL );
		} else {
			inst.model.clear();
		}
	}
	if ( !inst.valid || inst.x.size() != n * 3 || time - inst.lastTime > CLOTH_RESET_MS || time < inst.lastTime
		|| Distance( origin, inst.origin ) > CLOTH_RESET_DIST ) {
		Cloth_Reset( inst, ent, origin );
		inst.lastTime = time;
		Cloth_Deltas( inst, bones, S );
		if ( r_clothPhysicsDebug->integer ) {
			ri.Printf( PRINT_ALL, "clothphys %i %s reset%s\n", time, sys->key, ( tr.refdef.rdflags & RDF_NOWORLDMODEL ) ? " menu" : "" );
		}
		return;
	}
	if ( time == inst.lastTime ) {
		return;										// (drawn again this frame: a mirror, a portal)
	}
	// the entity's motion through the world: the cloth feels `inertia` of its travel and `turn` of its turn
	// (the legs turn 45 degrees in one frame onto a diagonal: felt whole, a coat swung round and folded)
	if ( S[CLS_TRAVEL] > 0 || S[CLS_TURN] > 0 ) {
		vec3_t	axis[3], zero = { 0, 0, 0 }, moved;
		AxisCopy( ent->e.axis, axis );
		Cloth_Carry( inst.origin, inst.axis, origin, axis, zero, moved );		// the travel alone
		for ( size_t i = 0; i < n; i++ ) {
			if ( sys->particles[i].pinned ) {
				continue;
			}
			for ( int pass = 0; pass < 2; pass++ ) {
				float	*p = pass ? &inst.prev[i * 3] : &inst.x[i * 3];
				vec3_t	carried;
				Cloth_Carry( inst.origin, inst.axis, origin, axis, p, carried );
				for ( int k = 0; k < 3; k++ ) {
					p[k] += S[CLS_TRAVEL] * moved[k] + S[CLS_TURN] * ( carried[k] - moved[k] - p[k] );
				}
			}
		}
	}
	VectorCopy( origin, inst.origin );
	AxisCopy( ent->e.axis, inst.axis );
	// gravity, in the model's space
	vec3_t	down = { 0, 0, -sys->gravity * S[CLS_GRAVITY] }, g;
	for ( int k = 0; k < 3; k++ ) {
		g[k] = DotProduct( down, ent->e.axis[k] );
	}
	inst.accum += ( time - inst.lastTime ) * 0.001f;
	inst.lastTime = time;
	int steps = 0;
	std::chrono::high_resolution_clock::time_point began = std::chrono::high_resolution_clock::now();
	if ( inst.oPrev.size() != n * 3 || inst.oCur.size() != n * 3 || inst.tLast.size() != n * 3 ) {
		inst.oPrev.assign( n * 3, 0.0f );
		inst.oCur.assign( n * 3, 0.0f );
		inst.tLast = inst.target;
	}
	while ( inst.accum >= CLOTH_STEP && steps < CLOTH_MAX_STEPS ) {
		Cloth_Step( inst, bones, g, S );
		inst.accum -= CLOTH_STEP;
		steps++;
		inst.oPrev.swap( inst.oCur );
		for ( size_t i = 0; i < n * 3; i++ ) {
			inst.oCur[i] = inst.x[i] - inst.target[i];
		}
		inst.tLast = inst.target;
	}
	if ( inst.accum > CLOTH_STEP ) {
		inst.accum = 0;								// (a slow frame: the rest of it is let go)
	}
	Cloth_Deltas( inst, bones, S );
	if ( r_clothPhysicsDebug->integer ) {
		// us: how long its steps and outputs took this frame (microseconds): the frame's cost of this system
		int us = (int)std::chrono::duration_cast<std::chrono::microseconds>( std::chrono::high_resolution_clock::now() - began ).count();
		// moved: the furthest a particle is from where the bones alone put it; swing: the most that
		// changed since the last frame (a particle hanging still: 0, however far it hangs)
		float most = 0, swing = 0;
		bool had = inst.offset.size() == n * 3;
		inst.offset.resize( n * 3 );
		for ( size_t i = 0; i < n; i++ ) {
			vec3_t off;
			VectorSubtract( &inst.x[i * 3], &inst.target[i * 3], off );
			float d = VectorLength( off );
			if ( d > most ) most = d;
			if ( had ) {
				float c = Distance( off, &inst.offset[i * 3] );
				if ( c > swing ) swing = c;
			}
			VectorCopy( off, &inst.offset[i * 3] );
		}
		// jit: last frame's drawn offsets against where a straight line between the frames either side
		// has them at its time (frames are not equally long), averaged over the particles: 0 for any
		// steady swing; off: the drawn offsets' average length now
		float jit = -1, mean = 0;
		std::vector<float> o0( n * 3 );
		for ( size_t i = 0; i < n * 3; i++ ) {
			o0[i] = inst.shown[i] - inst.target[i];
		}
		for ( size_t i = 0; i < n; i++ ) {
			mean += VectorLength( &o0[i * 3] ) / n;
		}
		if ( inst.jit1.size() == n * 3 && inst.jit2.size() == n * 3 && time > inst.jitTime2 ) {
			float w = (float)( inst.jitTime1 - inst.jitTime2 ) / ( time - inst.jitTime2 );
			jit = 0;
			for ( size_t i = 0; i < n; i++ ) {
				vec3_t r;
				for ( int k = 0; k < 3; k++ ) {
					r[k] = inst.jit1[i * 3 + k] - ( inst.jit2[i * 3 + k] + w * ( o0[i * 3 + k] - inst.jit2[i * 3 + k] ) );
				}
				jit += VectorLength( r ) / n;
			}
		}
		inst.jit2.swap( inst.jit1 );
		inst.jit1.swap( o0 );
		inst.jitTime2 = inst.jitTime1;
		inst.jitTime1 = time;
		ri.Printf( PRINT_ALL, "clothphys %i %s kind %i particles %i moved %.2f swing %.3f us %i steps %i jit %.4f off %.3f%s\n",
			time, sys->key, sys->kind, (int)n, most, swing, us, steps, jit, mean,
			( tr.refdef.rdflags & RDF_NOWORLDMODEL ) ? " menu" : "" );
		if ( r_clothPhysicsDebug->integer >= 2 ) {
			inst.caps.clear();
			for ( size_t c = 0; c < sys->colliders.size(); c++ ) {
				const clothCollider_t &col = sys->colliders[c];
				const mdxaBone_t *m = Cloth_Bone( bones, col.bone );
				vec3_t a, b;
				if ( !m ) {
					continue;
				}
				Cloth_Transform( *m, col.a, a );
				Cloth_Transform( *m, col.b, b );
				float th = sys->thickness * S[CLS_THICKNESS];
				float add[8] = { a[0], a[1], a[2], b[0], b[1], b[2], col.radius + th, col.radiusB + th };
				inst.caps.insert( inst.caps.end(), add, add + 8 );
			}
		}
	}
}

/*
Marks the bones the physics of a model needs (anchors, skinning, colliders) as used, so they are
transformed even when the model's own surfaces do not use them (a torso part alone in the creator's
preview has no leg bones, but its cloth collides with the thighs).
*/
void R_ClothPhysicsUsedBones( const model_t *mod, int *used, const mdxaHeader_t *aHeader ) {
	if ( !r_clothPhysics || !r_clothPhysics->integer || !mod->mdxm ) {
		return;
	}
	mdxaSkelOffsets_t *offsets = (mdxaSkelOffsets_t *)( (byte *)aHeader + sizeof( mdxaHeader_t ) );
	for ( int lod = 0; lod < mod->mdxm->numLODs; lod++ ) {
		for ( int s = 0; s < mod->mdxm->numSurfaces; s++ ) {
			const mdxmSurface_t *surf = (const mdxmSurface_t *)G2_FindSurface( (void *)mod, s, lod );
			const byte *block = surf ? Cloth_Block( surf ) : NULL;
			const clothSystem_t *sys = block ? Cloth_System( block ) : NULL;
			if ( !sys ) {
				continue;
			}
			std::vector<int> bones;
			for ( size_t i = 0; i < sys->particles.size(); i++ ) {
				for ( int k = 0; k < 4; k++ ) {
					if ( sys->particles[i].weights[k] > 0 ) bones.push_back( sys->particles[i].bones[k] );
				}
			}
			for ( size_t i = 0; i < sys->outputs.size(); i++ ) {
				if ( sys->outputs[i].type == 1 ) bones.push_back( sys->outputs[i].anchor );
			}
			for ( size_t i = 0; i < sys->colliders.size(); i++ ) {
				bones.push_back( sys->colliders[i].bone );
			}
			for ( size_t i = 0; i < bones.size(); i++ ) {
				for ( int b = bones[i]; b >= 0 && b < aHeader->numBones; ) {
					used[b] = 1;
					mdxaSkel_t *skel = (mdxaSkel_t *)( (byte *)aHeader + sizeof( mdxaHeader_t ) + offsets->offsets[b] );
					b = skel->parent;
				}
			}
		}
	}
}

// ------------------------------------------------------------------ the creator's preview: parts

// Which part of a created character a model drawn this frame is, by its bone list (the back end has
// only that and the surface): R_PartIdOfModel. (Every part's own header says model.glm.)
static std::map<const void *, std::string>	drawnParts;
static int	drawnPartsFrame = -1;

static void Part_Note( const model_t *mod, const void *boneList ) {
	char id[16];
	bool wanted = ( r_partPick && r_partPick->string[0] ) || ( r_partOutline && r_partOutline->string[0] );

	if ( drawnPartsFrame != tr.frameCount ) {
		drawnPartsFrame = tr.frameCount;
		drawnParts.clear();
	}
	if ( !wanted || !mod || !R_PartIdOfModel( mod->name, id, sizeof( id ) ) ) {
		return;
	}
	drawnParts[boneList] = id;
}

struct partRange_t {
	int firstIndex, numIndexes, firstVert, numVerts;
};
static std::vector<partRange_t>	partOutlined;		// of the surface batch being built: the outlined part's
static struct {
	bool	tested;						// a surface of the asked scene was tried
	float	depth;
	char	part[16];
} partPick;

// "<a> <x> <y>" or "<x> <y> <left> <top>": is this scene the one meant (its refdef's corner)
static bool Part_SceneIs( int left, int top ) {
	return ( backEnd.refdef.rdflags & RDF_NOWORLDMODEL ) && backEnd.refdef.x == left && backEnd.refdef.y == top;
}

/*
A Ghoul2 surface was skinned into tess (RB_SurfaceGhoul): if it is the outlined part's, note where;
if a pick is asked in this scene, try its triangles against the point.
*/
void RB_PartSurface( const void *boneList, int baseVert, int numVerts, int baseIndex, int numIndexes ) {
	bool outline = r_partOutline && r_partOutline->string[0], pick = r_partPick && r_partPick->string[0];
	if ( !outline && !pick ) {
		return;
	}
	std::map<const void *, std::string>::const_iterator it = drawnParts.find( boneList );
	if ( it == drawnParts.end() ) {
		return;
	}
	if ( outline ) {
		char	id[16];
		int		left = 0, top = 0;
		if ( sscanf( r_partOutline->string, "%15s %i %i", id, &left, &top ) == 3 && Part_SceneIs( left, top ) && it->second == id ) {
			partRange_t r = { baseIndex, numIndexes, baseVert, numVerts };
			partOutlined.push_back( r );
		}
	}
	if ( pick ) {
		int px = 0, py = 0, left = 0, top = 0;
		if ( sscanf( r_partPick->string, "%i %i %i %i", &px, &py, &left, &top ) != 4 || !Part_SceneIs( left, top ) ) {
			return;
		}
		// the point in the viewport, from its lower left corner as R_TransformClipToWindow counts
		float wx = px - backEnd.viewParms.viewportX, wy = ( glConfig.vidHeight - 1 - py ) - backEnd.viewParms.viewportY;
		static std::vector<float> win;
		win.resize( numVerts * 4 );
		for ( int i = 0; i < numVerts; i++ ) {
			vec4_t eye, clip, normalized, window;
			R_TransformModelToClip( tess.xyz[baseVert + i], backEnd.ori.modelMatrix, backEnd.viewParms.projectionMatrix, eye, clip );
			if ( clip[3] <= 0 ) {
				win[i * 4 + 3] = 0;
				continue;
			}
			R_TransformClipToWindow( clip, &backEnd.viewParms, normalized, window );
			win[i * 4] = window[0];
			win[i * 4 + 1] = window[1];
			win[i * 4 + 2] = normalized[2];
			win[i * 4 + 3] = 1;
		}
		if ( !partPick.tested ) {
			partPick.tested = true;
			partPick.depth = 1e9f;
			partPick.part[0] = 0;
		}
		for ( int t = 0; t + 2 < numIndexes; t += 3 ) {
			const float *a = &win[( tess.indexes[baseIndex + t] - baseVert ) * 4];
			const float *b = &win[( tess.indexes[baseIndex + t + 1] - baseVert ) * 4];
			const float *c = &win[( tess.indexes[baseIndex + t + 2] - baseVert ) * 4];
			if ( !a[3] || !b[3] || !c[3] ) {
				continue;
			}
			float d = ( b[1] - c[1] ) * ( a[0] - c[0] ) + ( c[0] - b[0] ) * ( a[1] - c[1] );
			if ( fabs( d ) < 1e-6f ) {
				continue;
			}
			float u = ( ( b[1] - c[1] ) * ( wx - c[0] ) + ( c[0] - b[0] ) * ( wy - c[1] ) ) / d;
			float v = ( ( c[1] - a[1] ) * ( wx - c[0] ) + ( a[0] - c[0] ) * ( wy - c[1] ) ) / d;
			if ( u < 0 || v < 0 || u + v > 1 ) {
				continue;
			}
			float z = u * a[2] + v * b[2] + ( 1 - u - v ) * c[2];
			if ( z < partPick.depth ) {
				partPick.depth = z;
				Q_strncpyz( partPick.part, it->second.c_str(), sizeof( partPick.part ) );
			}
		}
	}
}

// The outlined part's hulls of this scene, kept until all of it is drawn: per batch the matrix it was
// drawn with, its vertices moved out along their normals (4 floats each), its triangles
struct outlineHull_t {
	float						matrix[16];
	std::vector<float>			xyz;
	std::vector<unsigned int>	indexes;
};
static std::vector<outlineHull_t>	outlineHulls;
static bool	outlineStencilMarked;			// this scene has marks in the stencil buffer
#define PART_OUTLINE_WIDTH	0.5f
#define PART_OUTLINE_COLOUR	0.992f, 0.698f, 0.286f

// the batch is drawn (RB_EndSurface, after its stages): the outlined part's surfaces in it mark their
// pixels in the stencil buffer, and their hull waits for the scene's end
void RB_PartOutlineFlush( void ) {
	extern bool g_bRenderGlowingObjects;

	if ( partOutlined.empty() ) {
		return;
	}
	if ( g_bRenderGlowingObjects ) {
		partOutlined.clear();
		return;
	}
	GL_Bind( tr.whiteImage );
	qglDisableClientState( GL_COLOR_ARRAY );
	qglDisableClientState( GL_TEXTURE_COORD_ARRAY );
	if ( glConfig.stencilBits >= 1 ) {
		if ( !outlineStencilMarked ) {
			outlineStencilMarked = true;
			qglClearStencil( 0 );
			qglStencilMask( 255 );
			qglClear( GL_STENCIL_BUFFER_BIT );			// (within the scene's scissor)
		}
		// where these surfaces show (at or before what is drawn so far): 1
		GL_State( 0 );
		GL_Cull( CT_TWO_SIDED );
		qglColorMask( GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE );
		qglEnable( GL_STENCIL_TEST );
		qglStencilFunc( GL_ALWAYS, 1, 255 );
		qglStencilOp( GL_KEEP, GL_KEEP, GL_REPLACE );
		qglVertexPointer( 3, GL_FLOAT, 16, tess.xyz );
	} else {
		qglColor3f( PART_OUTLINE_COLOUR );
		GL_State( GLS_DEPTHMASK_TRUE );
		GL_Cull( CT_BACK_SIDED );
	}
	for ( size_t r = 0; r < partOutlined.size(); r++ ) {
		const partRange_t &range = partOutlined[r];
		if ( range.firstVert + range.numVerts > tess.numVertexes || range.firstIndex + range.numIndexes > tess.numIndexes ) {
			continue;
		}
		outlineHull_t hull;
		memcpy( hull.matrix, backEnd.ori.modelMatrix, sizeof( hull.matrix ) );
		hull.xyz.resize( range.numVerts * 4 );
		for ( int i = 0; i < range.numVerts; i++ ) {
			VectorMA( tess.xyz[range.firstVert + i], PART_OUTLINE_WIDTH, tess.normal[range.firstVert + i], &hull.xyz[i * 4] );
		}
		hull.indexes.resize( range.numIndexes );
		for ( int i = 0; i < range.numIndexes; i++ ) {
			hull.indexes[i] = tess.indexes[range.firstIndex + i] - range.firstVert;
		}
		if ( glConfig.stencilBits >= 1 ) {
			qglDrawElements( GL_TRIANGLES, range.numIndexes, GL_INDEX_TYPE, tess.indexes + range.firstIndex );
			outlineHulls.push_back( hull );
		} else {
			qglVertexPointer( 3, GL_FLOAT, 16, &hull.xyz[0] );
			qglDrawElements( GL_TRIANGLES, range.numIndexes, GL_INDEX_TYPE, &hull.indexes[0] );
		}
	}
	if ( glConfig.stencilBits >= 1 ) {
		qglColorMask( GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE );
		qglDisable( GL_STENCIL_TEST );
	}
	qglVertexPointer( 3, GL_FLOAT, 16, tess.xyz );
	qglColor3f( 1, 1, 1 );
	partOutlined.clear();
}

// the scene is drawn: the hulls where the part is not (and in front of what is there)
static void Cloth_DrawHulls( void ) {
	if ( outlineHulls.empty() && !outlineStencilMarked ) {
		return;
	}
	if ( !outlineHulls.empty() ) {
		GL_Bind( tr.whiteImage );
		GL_State( 0 );
		GL_Cull( CT_TWO_SIDED );
		qglDisableClientState( GL_COLOR_ARRAY );
		qglDisableClientState( GL_TEXTURE_COORD_ARRAY );
		qglEnable( GL_STENCIL_TEST );
		qglStencilFunc( GL_NOTEQUAL, 1, 255 );
		qglStencilOp( GL_KEEP, GL_KEEP, GL_KEEP );
		qglColor3f( PART_OUTLINE_COLOUR );
		for ( size_t h = 0; h < outlineHulls.size(); h++ ) {
			const outlineHull_t &hull = outlineHulls[h];
			qglLoadMatrixf( hull.matrix );
			qglVertexPointer( 3, GL_FLOAT, 16, &hull.xyz[0] );
			qglDrawElements( GL_TRIANGLES, (int)hull.indexes.size(), GL_INDEX_TYPE, &hull.indexes[0] );
		}
		qglDisable( GL_STENCIL_TEST );
		qglLoadMatrixf( backEnd.viewParms.world.modelMatrix );
		qglVertexPointer( 3, GL_FLOAT, 16, tess.xyz );
		qglColor3f( 1, 1, 1 );
		outlineHulls.clear();
	}
	outlineStencilMarked = false;
}

void RB_PartOutlineClear( void ) {
	partOutlined.clear();
}

// a scene's surfaces are drawn (RB_DrawSurfs): a pick tried in it is answered
void RB_PartSceneEnd( void ) {
	Cloth_DrawHulls();
	if ( partPick.tested ) {
		partPick.tested = false;
		ri.Cvar_Set( "r_partPicked", partPick.part[0] ? partPick.part : "none" );
		ri.Cvar_Set( "r_partPick", "" );
	}
}

/*
Steps the physics of one model of an entity, drawn at `lod`, once its bones are transformed.
*/
void R_ClothPhysics( const trRefEntity_t *ent, const void *ghoul2, int model, const model_t *mod, int lod, const void *boneList ) {
	Part_Note( mod, boneList );
	if ( !r_clothPhysics || !r_clothPhysics->integer || !mod->mdxm || lod < 0 || lod >= mod->mdxm->numLODs ) {
		return;
	}
	const mdxaBone_v &bones = *(const mdxaBone_v *)boneList;
	int time = tr.refdef.time;

	for ( int s = 0; s < mod->mdxm->numSurfaces; s++ ) {
		const mdxmSurface_t *surf = (const mdxmSurface_t *)G2_FindSurface( (void *)mod, s, lod );
		const byte *block = surf ? Cloth_Block( surf ) : NULL;
		const clothSystem_t *sys = block ? Cloth_System( block ) : NULL;
		if ( !sys ) {
			continue;
		}
		std::pair<const void *, const clothSystem_t *> drawn( boneList, sys );
		clothKey_t key = { ghoul2, model, sys };
		clothInstance_t &inst = clothInstances[key];
		if ( !inst.sys ) {
			inst.sys = sys;
			inst.valid = qfalse;
			inst.lastTime = time;
			inst.lastFrame = tr.frameCount;
		}
		if ( inst.lastTime != time || !inst.valid ) {
			Cloth_Simulate( inst, ent, bones, time );
		}
		clothDrawn_t &d = clothDrawn[drawn];
		d.inst = &inst;
		d.time = time;
	}
	// simulations of what is no longer drawn, by frames: the scenes of a frame need not share a clock
	// (a game's is its own, its menus' and the Custom Character screen's preview's the real time). By
	// time, a game's frame took the preview's simulation for one from the future and threw it away,
	// every frame: it started afresh every frame, and hung as animated
	if ( tr.frameCount - clothLastPurge > 100 || tr.frameCount < clothLastPurge ) {
		clothLastPurge = tr.frameCount;
		for ( std::map<clothKey_t, clothInstance_t>::iterator it = clothInstances.begin(); it != clothInstances.end(); ) {
			if ( tr.frameCount - it->second.lastFrame > CLOTH_PURGE_FRAMES || tr.frameCount < it->second.lastFrame ) {
				for ( std::map<std::pair<const void *, const clothSystem_t *>, clothDrawn_t>::iterator d = clothDrawn.begin(); d != clothDrawn.end(); ) {
					if ( d->second.inst == &it->second ) clothDrawn.erase( d++ ); else ++d;
				}
				clothInstances.erase( it++ );
			} else {
				++it;
			}
		}
	}
}

/*
After RB_SurfaceGhoul skinned a surface's vertices into tess (from baseVert on): adds each vertex's
share of its outputs' simulated motion.
*/
void RB_ClothPhysicsVerts( const mdxmSurface_t *surf, const void *boneList, int baseVert ) {
	if ( !r_clothPhysics || !r_clothPhysics->integer ) {
		return;
	}
	const byte *block = Cloth_Block( surf );
	if ( !block ) {
		return;
	}
	const clothSystem_t *sys = Cloth_System( block );
	if ( !sys ) {
		return;
	}
	std::map<std::pair<const void *, const clothSystem_t *>, clothDrawn_t>::const_iterator it =
		clothDrawn.find( std::make_pair( boneList, sys ) );
	// (only what the front end stepped for this frame: a bone list of the same address may be another's now)
	if ( it == clothDrawn.end() || it->second.time != backEnd.refdef.time || !it->second.inst->valid || it->second.inst->delta.empty() ) {
		return;
	}
	const clothInstance_t &inst = *it->second.inst;
	const byte *table = block + 12 + *(const int *)( block + 8 );
	int numVerts = *(const int *)table;
	const unsigned short *rec = (const unsigned short *)( table + 4 );
	const mdxmVertex_t *v = (const mdxmVertex_t *)( (const byte *)surf + surf->ofsVerts );
	size_t numOut = sys->outputs.size();

	if ( numVerts != surf->numVerts ) {
		return;
	}
	for ( int j = 0; j < numVerts; j++, rec += 8, v++ ) {
		vec3_t	dp = { 0, 0, 0 }, dn = { 0, 0, 0 };
		qboolean any = qfalse;

		for ( int k = 0; k < 4; k++ ) {
			unsigned short o = rec[k * 2];
			if ( o == 0xFFFF || o >= numOut ) {
				continue;
			}
			float w = rec[k * 2 + 1] * ( 1.0f / 65535.0f );
			const float *d = &inst.delta[o * 12];
			for ( int r = 0; r < 3; r++ ) {
				dp[r] += w * ( d[r * 4 + 0] * v->vertCoords[0] + d[r * 4 + 1] * v->vertCoords[1] + d[r * 4 + 2] * v->vertCoords[2] + d[r * 4 + 3] );
				dn[r] += w * ( d[r * 4 + 0] * v->normal[0] + d[r * 4 + 1] * v->normal[1] + d[r * 4 + 2] * v->normal[2] );
			}
			any = qtrue;
		}
		if ( any ) {
			float *xyz = tess.xyz[baseVert + j], *nrm = tess.normal[baseVert + j];
			VectorAdd( xyz, dp, xyz );
			VectorAdd( nrm, dn, nrm );
			VectorNormalize( nrm );
		}
	}
}
// ------------------------------------------------------------------ tuning commands

// the systems drawn in the last two seconds, one per key, in key order
static std::vector<const clothSystem_t *> Cloth_Recent( void ) {
	std::map<std::string, const clothSystem_t *> by;
	for ( std::map<clothKey_t, clothInstance_t>::iterator it = clothInstances.begin(); it != clothInstances.end(); ++it ) {
		if ( it->second.sys && tr.frameCount - it->second.lastFrame < 250 ) {		// (frames: a menu's clock is not the game's)
			by[it->second.sys->key] = it->second.sys;
		}
	}
	std::vector<const clothSystem_t *> out;
	for ( std::map<std::string, const clothSystem_t *>::iterator it = by.begin(); it != by.end(); ++it ) {
		out.push_back( it->second );
	}
	return out;
}

static const clothSystem_t *Cloth_ByKey( const char *key ) {
	for ( std::map<std::string, clothSystem_t *>::iterator it = clothByContent.begin(); it != clothByContent.end(); ++it ) {
		if ( !strcmp( it->second->key, key ) ) {
			return it->second;
		}
	}
	return NULL;
}

static void Cloth_ToCvars( const clothSystem_t *sys, const float *S ) {
	for ( int k = 0; k < CLS_COUNT; k++ ) {
		ri.Cvar_Set( clothSettingCvars[k]->name, va( "%g", S[k] ) );
	}
	ri.Cvar_Set( "r_clothItem", sys->key );
	ri.Cvar_Set( "r_clothLabel", va( "%s: %s, %i points%s", sys->key, sys->kind == 1 ? "hair or chain" : "cloth",
		(int)sys->particles.size(), sys->fromFile ? ", its own settings file" : "" ) );
}

static void Cloth_List_f( void ) {
	std::vector<const clothSystem_t *> recent = Cloth_Recent();
	ri.Printf( PRINT_ALL, "%i physics systems drawn lately (clothphys_edit <key> to tune one):\n", (int)recent.size() );
	for ( size_t i = 0; i < recent.size(); i++ ) {
		const clothSystem_t *sys = recent[i];
		ri.Printf( PRINT_ALL, "  %-6s %s, %i points%s\n", sys->key, sys->kind == 1 ? "chain" : "cloth",
			(int)sys->particles.size(), sys->fromFile ? ", settings file" : "" );
	}
}

// clothphys_edit [key|next|prev]: the item the r_cloth_* cvars tune, its settings copied into them
static void Cloth_Edit_f( void ) {
	const char *arg = ri.Cmd_Argc() > 1 ? ri.Cmd_Argv( 1 ) : "";
	const clothSystem_t *sys = NULL;
	std::vector<const clothSystem_t *> recent = Cloth_Recent();

	if ( !Q_stricmp( arg, "next" ) || !Q_stricmp( arg, "prev" ) || !arg[0] ) {
		if ( recent.empty() ) {
			ri.Printf( PRINT_ALL, "no physics drawn lately\n" );
			return;
		}
		int at = -1;
		for ( size_t i = 0; i < recent.size(); i++ ) {
			if ( !strcmp( recent[i]->key, r_clothItem->string ) ) at = (int)i;
		}
		int step = !Q_stricmp( arg, "prev" ) ? -1 : arg[0] ? 1 : 0;
		at = at < 0 ? 0 : ( at + step + (int)recent.size() ) % (int)recent.size();
		sys = recent[at];
	} else if ( !Q_stricmp( arg, "none" ) ) {
		ri.Cvar_Set( "r_clothItem", "" );
		ri.Cvar_Set( "r_clothLabel", "" );
		return;
	} else if ( !Q_stricmp( arg, "part" ) ) {		// part <id>: its first system (cloth 0, 1 ..., c a chain)
		const char *id = ri.Cmd_Argc() > 2 ? ri.Cmd_Argv( 2 ) : "";
		size_t len = strlen( id );
		for ( size_t i = 0; i < recent.size() && !sys; i++ ) {
			if ( len && !strncmp( recent[i]->key, id, len ) && strlen( recent[i]->key ) == len + 1 ) {
				sys = recent[i];
			}
		}
		if ( !sys ) {
			ri.Cvar_Set( "r_clothItem", "" );
			ri.Cvar_Set( "r_clothLabel", "" );
			return;
		}
	} else {
		sys = Cloth_ByKey( arg );
		if ( !sys ) {
			ri.Printf( PRINT_ALL, "no physics system %s loaded (clothphys_list)\n", arg );
			return;
		}
	}
	float live[CLS_COUNT];
	Cloth_ToCvars( sys, !strcmp( r_clothItem->string, sys->key ) ? Cloth_Settings( sys, live ) : sys->settings );
}

// clothphys_save: the edited item's settings as its file (clothphysics/<key>.cfg in the home folder)
static void Cloth_Save_f( void ) {
	const clothSystem_t *sys = r_clothItem->string[0] ? Cloth_ByKey( r_clothItem->string ) : NULL;
	if ( !sys ) {
		ri.Printf( PRINT_ALL, "nothing being edited (clothphys_edit)\n" );
		return;
	}
	std::string text = va( "// physics settings of %s (clothphys_save; tr_clothphys.cpp's clothSetting_e)\n", sys->key );
	for ( int k = 0; k < CLS_COUNT; k++ ) {
		text += va( "%s %g\n", clothSettingNames[k], clothSettingCvars[k]->value );
	}
	char path[MAX_QPATH];
	Com_sprintf( path, sizeof( path ), "clothphysics/%s.cfg", sys->key );
	ri.FS_WriteFile( path, text.c_str(), (int)text.size() );
	for ( std::map<std::string, clothSystem_t *>::iterator it = clothByContent.begin(); it != clothByContent.end(); ++it ) {
		if ( !strcmp( it->second->key, sys->key ) ) {
			for ( int k = 0; k < CLS_COUNT; k++ ) {
				it->second->settings[k] = clothSettingCvars[k]->value;
			}
			it->second->fromFile = true;
		}
	}
	ri.Printf( PRINT_ALL, "wrote %s\n", path );
}

static void Cloth_Reload_f( void ) {
	for ( std::map<std::string, clothSystem_t *>::iterator it = clothByContent.begin(); it != clothByContent.end(); ++it ) {
		Cloth_LoadSettings( it->second );
	}
	const clothSystem_t *sys = r_clothItem->string[0] ? Cloth_ByKey( r_clothItem->string ) : NULL;
	if ( sys ) {
		Cloth_ToCvars( sys, sys->settings );
	}
}

static void Cloth_Defaults_f( void ) {
	const clothSystem_t *sys = r_clothItem->string[0] ? Cloth_ByKey( r_clothItem->string ) : NULL;
	if ( sys ) {
		Cloth_ToCvars( sys, sys->data );
	}
}

/*
r_clothPhysicsDebug 2: the simulations drawn this frame, over everything: points (pinned white, free
yellow), links (green) and capsules (red: their axes and rings at both ends)
*/
static void Cloth_WorldPoint( const clothInstance_t &inst, const float *p, vec3_t out ) {
	VectorCopy( inst.origin, out );
	for ( int k = 0; k < 3; k++ ) {
		VectorMA( out, p[k], inst.axis[k], out );
	}
}

void RB_ClothPhysicsDebug( void ) {
	if ( !r_clothPhysicsDebug || r_clothPhysicsDebug->integer < 2 || !r_clothPhysics->integer ) {
		return;
	}
	qglLoadMatrixf( backEnd.viewParms.world.modelMatrix );
	GL_Bind( tr.whiteImage );
	GL_State( GLS_POLYMODE_LINE | GLS_DEPTHMASK_TRUE );
	qglDepthRange( 0, 0 );
	for ( std::map<clothKey_t, clothInstance_t>::iterator it = clothInstances.begin(); it != clothInstances.end(); ++it ) {
		const clothInstance_t &inst = it->second;
		const clothSystem_t *sys = inst.sys;
		if ( !sys || !inst.valid || inst.lastTime != backEnd.refdef.time || inst.shown.size() != sys->particles.size() * 3 ) {
			continue;
		}
		vec3_t a, b;
		qglColor3f( 0.2f, 1, 0.3f );
		qglBegin( GL_LINES );
		for ( size_t e = 0; e < sys->edges.size(); e++ ) {
			Cloth_WorldPoint( inst, &inst.shown[sys->edges[e].a * 3], a );
			Cloth_WorldPoint( inst, &inst.shown[sys->edges[e].b * 3], b );
			qglVertex3fv( a );
			qglVertex3fv( b );
		}
		qglEnd();
		qglPointSize( 5 );
		qglBegin( GL_POINTS );
		for ( size_t i = 0; i < sys->particles.size(); i++ ) {
			if ( sys->particles[i].pinned ) qglColor3f( 1, 1, 1 ); else qglColor3f( 1, 0.9f, 0.1f );
			Cloth_WorldPoint( inst, &inst.shown[i * 3], a );
			qglVertex3fv( a );
		}
		qglEnd();
		qglPointSize( 1 );
		qglColor3f( 1, 0.25f, 0.2f );
		for ( size_t c = 0; c + 8 <= inst.caps.size(); c += 8 ) {
			const float *cap = &inst.caps[c];
			vec3_t ab, u, w;
			VectorSubtract( cap + 3, cap, ab );
			if ( VectorNormalize( ab ) < 1e-6f ) {
				VectorSet( ab, 0, 0, 1 );
			}
			PerpendicularVector( u, ab );
			CrossProduct( ab, u, w );
			Cloth_WorldPoint( inst, cap, a );
			Cloth_WorldPoint( inst, cap + 3, b );
			qglBegin( GL_LINES );
			qglVertex3fv( a );
			qglVertex3fv( b );
			qglEnd();
			for ( int end = 0; end < 2; end++ ) {
				const float *o = cap + end * 3;
				float r = cap[6 + end];
				qglBegin( GL_LINE_LOOP );
				for ( int k = 0; k < 16; k++ ) {
					float ang = k * ( 2 * M_PI / 16 );
					vec3_t q;
					for ( int j = 0; j < 3; j++ ) {
						q[j] = o[j] + r * ( cos( ang ) * u[j] + sin( ang ) * w[j] );
					}
					Cloth_WorldPoint( inst, q, a );
					qglVertex3fv( a );
				}
				qglEnd();
			}
		}
	}
	qglDepthRange( 0, 1 );
	qglColor3f( 1, 1, 1 );
}
#endif // !DEDICATED
