// cg_saberfield.c -- the hot-core blade (cg_saberStyle 2): a white-hot core with a clean edge into a
// glow in the blade's colour, and a swing that sweeps that shape from where the blade was a frame ago.
//
// The blade is light for the engine's HDR bloom pass. Every piece is a camera-facing poly whose texture
// coordinates are the distance from a centre line in units of the core's radius; the renderer turns that
// distance into the core's or the glow's light (bloomField stages, shaders saberfield/core and
// saberfield/glow, tr_bloom.cpp) and blends the pieces with max: each light falls with the distance, so
// a pixel gets the light of the nearest piece, and overlapping pieces make one shape with no seams.
//
// The pieces, each for the core and for the glow:
// - the blade now, and where the swing starts: a body along the blade and round ends; the core starts a
//   little inside the hilt (the hilt hides its base) and has a longer, pointed end whose apex is at the
//   blade's end; the glow runs from the emitter to the end with round ends;
// - between them, the swing: the area the blade swept (distance 0: the full light) and the paths of the
//   tip (a chain along its arc) and of the hilt. So the swing is one solid core with the blade's round
//   edge, and the glow surrounds it as it surrounds a still blade.
// The swing goes back one frame step (at most FIELD_SWING_TIME), so each frame's swing joins the last
// one's into one arc. It is kept relative to the player (position and view yaw): walking and turning
// make none. A tip that moves less than FIELD_SWING_MIN degrees in a frame makes none (an arm bobbing
// as the player runs); a fast swing's older part fades from white through the blade's colour to nothing.
// The blade's light flickers a little, its brightness and thickness together.
//
// Needs the renderer's bloomField sources (r_bloomField) and its bloom pass (r_bloom). Without them
// the other style is drawn (cg_saberstyle.c).

#include "cg_local.h"

#define FIELD_CORE_RADIUS	0.65f		// the core's radius (its white is about 1.1 of it wide each side)
#define FIELD_GLOW_FALLOFF	1.2f		// the glow falls by e every this many radii (as the shader's)
#define FIELD_GLOW_REACH	( 1.0f + 6.0f * FIELD_GLOW_FALLOFF )	// pieces reach this far (radii): the glow is gone
#define FIELD_CORE_REACH	1.02f		// the core is gone at 1
#define FIELD_TIP_LENGTH	2.2f		// the core's pointed end: this many radii long
#define FIELD_TIP_REACH		0.004f		// its apex this share of the length past the blade's end
#define FIELD_WHITE_EDGE	1.1f		// the core's white reaches this many radii (its gain clips the soft edge)
#define FIELD_CORE_BASE		0.03f		// the core starts this share of the longest blade inside the hilt
#define FIELD_SWING_TIME	50			// the swing goes back at most this many ms
#define FIELD_SWING_MIN		8.0f		// degrees of tip motion in a frame below which the swing shrinks (none below half)
#define FIELD_SWING_FADE	0.7f		// how far a fast swing's oldest part fades
#define FIELD_SWING_FADE_AT	30.0f		// degrees in a frame for the full fade
#define FIELD_HITCH			70			// a frame longer than this (ms) starts the swing afresh
#define FIELD_JUMP_DOT		0.5f		// so does a blade that turned more than 60 degrees in a frame
#define FIELD_ARC_STEP		3.0f		// the swing's tip path: a piece per this many degrees
#define FIELD_ARC_PIECES	15			// at most
#define FIELD_SHIMMER_MAX	1.25f		// the vertex colour's largest channel is the flicker over this (as the renderer's)

typedef struct {
	qboolean	valid;
	int			time;			// cg.time of the stored pose
	vec3_t		hilt, dir;		// relative to the player: origin and view yaw
	float		length;
	// this frame's swing, kept for a second draw in the same frame (a mirror)
	int			swingTime;
	vec3_t		oldHilt, oldDir;
	float		oldLength, swing;	// where the swing starts; how far it turned (degrees)
	qboolean	swinging;
} fieldBlade_t;

static fieldBlade_t	fieldBlades[MAX_CLIENTS][2];
static qhandle_t	fieldCoreShader, fieldGlowShader;

// the six colours' hues at full strength (the renderer lifts the weak channels)
static const float fieldHues[][3] = {
	{ 1.0f, 0.06f, 0.08f },		// red
	{ 1.0f, 0.4f, 0.08f },		// orange
	{ 1.0f, 0.8f, 0.12f },		// yellow
	{ 0.2f, 1.0f, 0.25f },		// green
	{ 0.15f, 0.35f, 1.0f },		// blue
	{ 0.55f, 0.1f, 1.0f },		// purple
};

void CG_SaberField_Register( void ) {
	memset( fieldBlades, 0, sizeof( fieldBlades ) );
	fieldCoreShader = trap_R_RegisterShader( "saberfield/core" );
	fieldGlowShader = trap_R_RegisterShader( "saberfield/glow" );
}

// Whether the hot-core blade can be drawn: chosen, and this engine draws bloomField sources.
qboolean CG_SaberField_Active( void ) {
	return (qboolean)( cg_saberStyle.integer == 2 && cg_engineBloom.integer && cg_engineBloomField.integer
		&& fieldCoreShader && fieldGlowShader );
}

// --- smooth noise for the flicker ---
static float Field_Hash( int i ) {
	unsigned int x = (unsigned int)i * 2654435761u + 0x9E3779B9u;

	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	x ^= x >> 16;
	return (float)(int)( x >> 8 ) / 16777216.0f;
}

static float Field_Noise( float f ) {
	int		i = (int)floor( f );
	float	t = f - i, s = t * t * ( 3.0f - 2.0f * t );

	return Field_Hash( i ) * ( 1.0f - s ) + Field_Hash( i + 1 ) * s;
}

static float Field_Smooth( float x ) {
	if ( x <= 0.0f ) {
		return 0.0f;
	}
	if ( x >= 1.0f ) {
		return 1.0f;
	}
	return x * x * ( 3.0f - 2.0f * x );
}

// --- the player's frame: origin and view yaw ---
static void Field_Carrier( int clientNum, vec3_t origin, float *c, float *s ) {
	centity_t	*cent = &cg_entities[clientNum];
	float		yaw = DEG2RAD( cent->lerpAngles[YAW] );

	VectorCopy( cent->lerpOrigin, origin );
	*c = cos( yaw );
	*s = sin( yaw );
}

static void Field_ToLocal( const vec3_t origin, float c, float s, const vec3_t p, qboolean point, vec3_t out ) {
	vec3_t	v;

	if ( point ) {
		VectorSubtract( p, origin, v );
	} else {
		VectorCopy( p, v );
	}
	out[0] = c * v[0] + s * v[1];
	out[1] = -s * v[0] + c * v[1];
	out[2] = v[2];
}

static void Field_FromLocal( const vec3_t origin, float c, float s, const vec3_t l, qboolean point, vec3_t out ) {
	vec3_t	v;

	v[0] = c * l[0] - s * l[1];
	v[1] = s * l[0] + c * l[1];
	v[2] = l[2];
	if ( point ) {
		VectorAdd( v, origin, out );
	} else {
		VectorCopy( v, out );
	}
}

// a blend of two directions, normalised
static void Field_Nlerp( const vec3_t a, const vec3_t b, float t, vec3_t out ) {
	int i;

	for ( i = 0; i < 3; i++ ) {
		out[i] = a[i] + t * ( b[i] - a[i] );
	}
	if ( VectorNormalize( out ) < 0.0001f ) {
		VectorCopy( a, out );
	}
}

static float Field_Angle( const vec3_t a, const vec3_t b ) {
	vec3_t	n;

	CrossProduct( a, b, n );
	return RAD2DEG( atan2( VectorLength( n ), DotProduct( a, b ) ) );
}

// --- the pieces: camera-facing polys whose st are the distance from the centre line in radii ---
static byte		fieldRGB[3];	// the hue x the flicker / FIELD_SHIMMER_MAX
static float	fieldRadius;	// the core's radius now (with the flicker)

static void Field_Vert( polyVert_t *v, const vec3_t p, float s, float t, float fade ) {
	VectorCopy( p, v->xyz );
	v->st[0] = s;
	v->st[1] = t;
	v->modulate[0] = fieldRGB[0];
	v->modulate[1] = fieldRGB[1];
	v->modulate[2] = fieldRGB[2];
	v->modulate[3] = (byte)( ( fade < 0 ? 0 : ( fade > 1 ? 1 : fade ) ) * 255.0f );
}

// the side of a segment facing the camera, at a point on it
static qboolean Field_Side( const vec3_t d, const vec3_t at, vec3_t side ) {
	vec3_t	ray;

	VectorSubtract( at, cg.refdef.vieworg, ray );
	CrossProduct( d, ray, side );
	return (qboolean)( VectorNormalize( side ) > 0.000001f );
}

// a body along a..b, `reach` radii to each side
static void Field_Body( qhandle_t shader, const vec3_t a, const vec3_t b, float fa, float fb, float reach ) {
	vec3_t		d, mid, side, p;
	polyVert_t	v[4];
	float		r = reach * fieldRadius;

	VectorSubtract( b, a, d );
	if ( VectorLength( d ) < 0.001f ) {
		return;
	}
	VectorAdd( a, b, mid );
	VectorScale( mid, 0.5f, mid );
	if ( !Field_Side( d, mid, side ) ) {
		return;
	}
	VectorMA( a, r, side, p );	Field_Vert( &v[0], p, reach, 0, fa );
	VectorMA( b, r, side, p );	Field_Vert( &v[1], p, reach, 0, fb );
	VectorMA( b, -r, side, p );	Field_Vert( &v[2], p, -reach, 0, fb );
	VectorMA( a, -r, side, p );	Field_Vert( &v[3], p, -reach, 0, fa );
	trap_R_AddPolyToScene( shader, 4, v );
}

// a round end at p
static void Field_Disc( qhandle_t shader, const vec3_t p, float fade, float reach ) {
	vec3_t		q, u, w;
	polyVert_t	v[4];
	float		r = reach * fieldRadius;

	VectorScale( cg.refdef.viewaxis[1], r, u );
	VectorScale( cg.refdef.viewaxis[2], r, w );
	VectorAdd( p, u, q );		VectorAdd( q, w, q );		Field_Vert( &v[0], q, reach, reach, fade );
	VectorSubtract( p, u, q );	VectorAdd( q, w, q );		Field_Vert( &v[1], q, -reach, reach, fade );
	VectorSubtract( p, u, q );	VectorSubtract( q, w, q );	Field_Vert( &v[2], q, -reach, -reach, fade );
	VectorAdd( p, u, q );		VectorSubtract( q, w, q );	Field_Vert( &v[3], q, reach, -reach, fade );
	trap_R_AddPolyToScene( shader, 4, v );
}

// the half beyond p along d, `stretch` times longer than it is wide (the core's pointed end): on screen
// along the blade, so it keeps its shape however the blade is turned
static void Field_Cap( qhandle_t shader, const vec3_t p, const vec3_t d, float fade, float reach, float stretch ) {
	vec3_t		ray, side, along, q;
	polyVert_t	v[4];
	float		r = reach * fieldRadius;

	VectorSubtract( p, cg.refdef.vieworg, ray );
	VectorNormalize( ray );
	CrossProduct( d, ray, side );
	if ( VectorNormalize( side ) < 0.01f ) {
		Field_Disc( shader, p, fade, reach );	// the blade points at the camera: the end is round
		return;
	}
	CrossProduct( ray, side, along );			// in the screen's plane, along the blade
	if ( DotProduct( along, d ) < 0 ) {
		VectorScale( along, -1.0f, along );
	}
	VectorMA( p, r, side, q );									Field_Vert( &v[0], q, reach, 0, fade );
	VectorMA( q, r * stretch, along, q );						Field_Vert( &v[1], q, reach, reach, fade );
	VectorMA( p, -r, side, q ); VectorMA( q, r * stretch, along, q );	Field_Vert( &v[2], q, -reach, reach, fade );
	VectorMA( p, -r, side, q );									Field_Vert( &v[3], q, -reach, 0, fade );
	trap_R_AddPolyToScene( shader, 4, v );
}

// Whether the swept area (the quad between the blade now and where its swing starts) is thinner on
// screen than the core: seen edge on, or a swing of a pixel or two. The two blades' and the paths'
// pieces cover it then, and its pieces are better not drawn: interpolated across such a sliver, the
// texture coordinates and colour can come out as no number at all, which drew a dark seam in the core.
static qboolean Field_Thin( vec3_t *p ) {
	float	x[4], y[4], area = 0, longest = 0, depth = 0;
	int		i;

	for ( i = 0; i < 4; i++ ) {
		vec3_t	v;
		float	f;

		VectorSubtract( p[i], cg.refdef.vieworg, v );
		f = DotProduct( v, cg.refdef.viewaxis[0] );
		if ( f < 1.0f ) {
			return qfalse;		// (reaching behind the camera: leave it to the renderer's clipping)
		}
		x[i] = DotProduct( v, cg.refdef.viewaxis[1] ) / f;
		y[i] = DotProduct( v, cg.refdef.viewaxis[2] ) / f;
		depth += 0.25f * f;
	}
	for ( i = 0; i < 4; i++ ) {
		int		j = ( i + 1 ) & 3;
		float	l = ( x[j] - x[i] ) * ( x[j] - x[i] ) + ( y[j] - y[i] ) * ( y[j] - y[i] );

		area += x[i] * y[j] - x[j] * y[i];
		if ( l > longest ) {
			longest = l;
		}
	}
	// its width across its longest edge, against the core's radius, both at the quad's depth
	return (qboolean)( longest <= 0 || fabs( 0.5f * area ) / sqrt( longest ) < fieldRadius / depth );
}

// a piece of the swept area: distance 0, the full light
static void Field_Sweep( qhandle_t shader, const vec3_t a0, const vec3_t b0, const vec3_t b1, const vec3_t a1, float f0, float f1 ) {
	polyVert_t	v[4];

	Field_Vert( &v[0], a0, 0, 0, f0 );
	Field_Vert( &v[1], b0, 0, 0, f0 );
	Field_Vert( &v[2], b1, 0, 0, f1 );
	Field_Vert( &v[3], a1, 0, 0, f1 );
	trap_R_AddPolyToScene( shader, 4, v );
}

// A piece of the tip's path a..b. The core's side ahead of the blade (along d) is stretched as its
// pointed end is, so a swinging tip stays pointed.
static void Field_TipPath( qhandle_t shader, const vec3_t a, const vec3_t b, const vec3_t d, float fa, float fb,
	float reach, float stretch ) {
	vec3_t		path, mid, side, p;
	polyVert_t	v[4];
	float		r = reach * fieldRadius;

	if ( stretch <= 1.0f ) {
		Field_Body( shader, a, b, fa, fb, reach );
		return;
	}
	VectorSubtract( b, a, path );
	if ( VectorLength( path ) < 0.001f ) {
		return;
	}
	VectorAdd( a, b, mid );
	VectorScale( mid, 0.5f, mid );
	if ( !Field_Side( path, mid, side ) ) {
		return;
	}
	if ( DotProduct( side, d ) < 0 ) {
		VectorScale( side, -1.0f, side );		// the side ahead of the blade
	}
	// ahead
	Field_Vert( &v[0], a, 0, 0, fa );
	Field_Vert( &v[1], b, 0, 0, fb );
	VectorMA( b, r * stretch, side, p );	Field_Vert( &v[2], p, reach, 0, fb );
	VectorMA( a, r * stretch, side, p );	Field_Vert( &v[3], p, reach, 0, fa );
	trap_R_AddPolyToScene( shader, 4, v );
	// behind
	Field_Vert( &v[0], a, 0, 0, fa );
	VectorMA( a, -r, side, p );				Field_Vert( &v[1], p, -reach, 0, fa );
	VectorMA( b, -r, side, p );				Field_Vert( &v[2], p, -reach, 0, fb );
	Field_Vert( &v[3], b, 0, 0, fb );
	trap_R_AddPolyToScene( shader, 4, v );
}

// one pose of the blade: the core (start s, end of its body q, pointed beyond) and the glow (emitter h
// to the end f, round ends)
typedef struct {
	vec3_t	s, q, h, f, d;
	float	fade;
} fieldPose_t;

static void Field_Pose( const vec3_t hilt, const vec3_t dir, float length, float fade, fieldPose_t *out ) {
	// the core's body ends where its pointed end's white apex lands FIELD_TIP_REACH past the blade's end
	float	trim = FIELD_WHITE_EDGE * FIELD_TIP_LENGTH * fieldRadius - FIELD_TIP_REACH * length;
	float	base = FIELD_CORE_BASE * SABER_LENGTH_MAX;
	float	body = length - ( trim > 0 ? trim : 0 );

	if ( body < 0 ) {
		body = 0;
	}
	VectorCopy( dir, out->d );
	VectorCopy( hilt, out->h );
	VectorMA( hilt, length, dir, out->f );
	VectorMA( hilt, -base, dir, out->s );
	VectorMA( hilt, body, dir, out->q );
	out->fade = fade;
}

static void Field_DrawPose( const fieldPose_t *p ) {
	Field_Body( fieldCoreShader, p->s, p->q, p->fade, p->fade, FIELD_CORE_REACH );
	Field_Disc( fieldCoreShader, p->s, p->fade, FIELD_CORE_REACH );
	Field_Cap( fieldCoreShader, p->q, p->d, p->fade, FIELD_CORE_REACH, FIELD_TIP_LENGTH );
	Field_Body( fieldGlowShader, p->h, p->f, p->fade, p->fade, FIELD_GLOW_REACH );
	Field_Disc( fieldGlowShader, p->h, p->fade, FIELD_GLOW_REACH );
	Field_Disc( fieldGlowShader, p->f, p->fade, FIELD_GLOW_REACH );
}

void CG_SaberField_Blade( int clientNum, int bladeNum, vec3_t base, vec3_t dir, float length, saber_colors_t color, int rgb ) {
	fieldBlade_t	*b;
	fieldPose_t		now, then, prev;
	vec3_t			origin, hue, h, d, tipNow, tipThen, area[4];
	float			c, s, shimmer, top, fade, deg, back, keep;
	int				i, k, pieces, dt;
	qboolean		thin;

	if ( length < 0.5f || clientNum < 0 || clientNum >= MAX_CLIENTS ) {
		return;
	}
	b = &fieldBlades[clientNum][bladeNum & 1];

	// --- the swing: where the blade was a frame step ago, carried along with the player ---
	if ( b->swingTime != cg.time ) {		// a second draw this frame (a mirror) reuses it
		Field_Carrier( clientNum, origin, &c, &s );
		b->swinging = qfalse;
		dt = cg.time - b->time;
		if ( b->valid && dt > 0 && dt <= FIELD_HITCH && dt <= cg.frametime ) {
			Field_FromLocal( origin, c, s, b->hilt, qtrue, b->oldHilt );
			Field_FromLocal( origin, c, s, b->dir, qfalse, b->oldDir );
			b->oldLength = b->length;
			// none from a jump in the pose or across an ignition
			if ( DotProduct( b->oldDir, dir ) >= FIELD_JUMP_DOT
				&& fabs( length - b->oldLength ) <= 0.1f * ( length > b->oldLength ? length : b->oldLength ) ) {
				back = dt > FIELD_SWING_TIME ? (float)FIELD_SWING_TIME / dt : 1.0f;		// the share of the step
				// small motions make none: below FIELD_SWING_MIN degrees of tip motion it shrinks, none below half
				VectorMA( base, length, dir, tipNow );
				VectorMA( b->oldHilt, b->oldLength, b->oldDir, tipThen );
				VectorSubtract( tipNow, tipThen, h );
				deg = RAD2DEG( atan2( VectorLength( h ), length ) );
				keep = Field_Smooth( ( deg - 0.5f * FIELD_SWING_MIN ) / ( 0.5f * FIELD_SWING_MIN ) );
				back *= keep;
				if ( back > 0.001f ) {
					for ( i = 0; i < 3; i++ ) {
						b->oldHilt[i] = base[i] + back * ( b->oldHilt[i] - base[i] );
					}
					Field_Nlerp( dir, b->oldDir, back, b->oldDir );
					b->oldLength = length + back * ( b->oldLength - length );
					b->swing = Field_Angle( dir, b->oldDir );
					b->swinging = qtrue;
				}
			}
		}
		Field_ToLocal( origin, c, s, base, qtrue, b->hilt );
		Field_ToLocal( origin, c, s, dir, qfalse, b->dir );
		b->length = length;
		b->time = cg.time;
		b->valid = qtrue;
		b->swingTime = cg.time;
	}

	// --- colour and flicker: a slow and a fast noise, brightness and thickness together ---
	shimmer = 1.0f + 0.30f * ( Field_Noise( cg.time * 0.009f + clientNum * 37 + bladeNum * 11 ) - 0.5f )
		+ 0.20f * ( Field_Noise( cg.time * 0.031f + 77 + clientNum * 5 ) - 0.5f );
	if ( rgb >= 0 ) {
		VectorSet( hue, ( ( rgb >> 16 ) & 255 ) / 255.0f, ( ( rgb >> 8 ) & 255 ) / 255.0f, ( rgb & 255 ) / 255.0f );
	} else {
		switch ( color ) {
		case SABER_RED:		VectorCopy( fieldHues[0], hue ); break;
		case SABER_ORANGE:	VectorCopy( fieldHues[1], hue ); break;
		case SABER_YELLOW:	VectorCopy( fieldHues[2], hue ); break;
		case SABER_GREEN:	VectorCopy( fieldHues[3], hue ); break;
		case SABER_PURPLE:	VectorCopy( fieldHues[5], hue ); break;
		default:			VectorCopy( fieldHues[4], hue ); break;
		}
	}
	top = hue[0] > hue[1] ? hue[0] : hue[1];
	top = top > hue[2] ? top : hue[2];
	if ( top < 0.001f ) {
		VectorSet( hue, 1, 1, 1 );
		top = 1;
	}
	for ( i = 0; i < 3; i++ ) {
		fieldRGB[i] = (byte)( hue[i] / top * ( shimmer / FIELD_SHIMMER_MAX ) * 255.0f + 0.5f );
	}
	fieldRadius = FIELD_CORE_RADIUS * shimmer;

	if ( cg_saberStyleDebug.integer ) {
		vec3_t	mid;
		float	depth;

		// (the core's radius in pixels at the blade's middle)
		VectorMA( base, 0.5f * length, dir, mid );
		VectorSubtract( mid, cg.refdef.vieworg, mid );
		depth = DotProduct( mid, cg.refdef.viewaxis[0] );
		CG_Printf( "saberfield t=%i client=%i blade=%i swing=%.2f shimmer=%.3f length=%.1f radius=%.1fpx\n", cg.time,
			clientNum, bladeNum, b->swinging ? b->swing : 0.0f, shimmer, length,
			depth > 1 ? fieldRadius * 0.5f * cg.refdef.width / ( tan( DEG2RAD( cg.refdef.fov_x * 0.5f ) ) * depth ) : 0.0f );
	}

	Field_Pose( base, dir, length, 1.0f, &now );
	if ( !b->swinging ) {
		Field_DrawPose( &now );
		return;
	}

	// --- the swing: the blade at both ends, the swept area and the paths of the tip and the hilt ---
	fade = FIELD_SWING_FADE * b->swing / FIELD_SWING_FADE_AT;		// (in proportion to the swing, up to the full fade)
	if ( fade > FIELD_SWING_FADE ) {
		fade = FIELD_SWING_FADE;
	}
	pieces = (int)ceil( b->swing / FIELD_ARC_STEP );
	if ( pieces < 1 ) {
		pieces = 1;
	} else if ( pieces > FIELD_ARC_PIECES ) {
		pieces = FIELD_ARC_PIECES;
	}
	Field_Pose( b->oldHilt, b->oldDir, b->oldLength, 1.0f - fade, &then );
	VectorCopy( now.s, area[0] );
	VectorCopy( now.f, area[1] );
	VectorCopy( then.f, area[2] );
	VectorCopy( then.s, area[3] );
	thin = Field_Thin( area );
	Field_DrawPose( &now );
	Field_DrawPose( &then );
	Field_Body( fieldCoreShader, now.s, then.s, now.fade, then.fade, FIELD_CORE_REACH );
	Field_Body( fieldGlowShader, now.h, then.h, now.fade, then.fade, FIELD_GLOW_REACH );
	prev = now;
	for ( k = 1; k <= pieces; k++ ) {
		fieldPose_t	p;
		float		t = (float)k / pieces;

		for ( i = 0; i < 3; i++ ) {
			h[i] = base[i] + t * ( b->oldHilt[i] - base[i] );
		}
		Field_Nlerp( dir, b->oldDir, t, d );
		Field_Pose( h, d, length + t * ( b->oldLength - length ), 1.0f - fade * Field_Smooth( t ), &p );
		if ( !thin ) {
			Field_Sweep( fieldCoreShader, prev.s, prev.q, p.q, p.s, prev.fade, p.fade );
			Field_Sweep( fieldGlowShader, prev.h, prev.f, p.f, p.h, prev.fade, p.fade );
		}
		Field_TipPath( fieldCoreShader, prev.q, p.q, d, prev.fade, p.fade, FIELD_CORE_REACH, FIELD_TIP_LENGTH );
		Field_TipPath( fieldGlowShader, prev.f, p.f, d, prev.fade, p.fade, FIELD_GLOW_REACH, 1.0f );
		prev = p;
	}
}
