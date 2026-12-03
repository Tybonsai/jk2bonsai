// cg_saberstyle.c -- a lightsaber blade drawn from baked layers, with a swing fan in place of a trail.
//
// There is no persistent trail. Every frame the angle the blade turned through since the previous
// frame is measured, scaled to a fixed time window, and the blade is fanned backwards over that angle
// about the swing plane's normal:
// - a star of half-fins around the blade: the front ones stay on the blade, the back ones move to
//   the trailing edge;
// - a sheet in the swing plane, filling the fan with the light of the blade's core;
// - cross discs at several heights, with strips joining them across the fan.
// Opacity fades at grazing angles. The halo round the blade is either a set of camera-facing strips
// with the bloom baked into them, or the engine's HDR bloom (r_bloom) over the same quads drawn as
// emission.
//
// The layers' textures, their shaders and the numbers that describe them come from a package, in
// gfx/effects/sabers/style/. Without one the stock blade is drawn (CG_SaberStyle_Active).
//
// tables.dat there is text: a key, then its values; a list starts with its length.
//   swipeWindow <ms>             the blade's turn is scaled to this much time
//   swipeMax <degrees>           the widest fan
//   bladeHilt <f>, bladeTip <f>  shares of the layers' length before the blade's light begins and after it ends
//   fresnel <f>                  opacity by angle: f * (1 - (1 - |N.V|)^5)
//   finRadius <f>                a half-fin's radius over the longest blade's length
//   bloomMargin <f>              a bloom strip's half width and end overhang, likewise
//   bloomFlicker <m>             the brightness the bloom strips of a swing were baked at
//   fins <n> <degrees>...        the front half-fins' angles about the blade
//   crossHeight <n> <f>...       the cross discs' heights, as shares of the layers' length
//   crossAlpha <n> <f>...        and their opacity
//   flicker <step ms> <base> <scale> <n> <0-255>...   brightness over time: base + scale * value / 255
//   flickerTiers <n> <m>...      the brightness each set of textures _m<i> was baked at
//   bloomStrips <n> <count>...   the bloom's tiers: strips over the fan (the first: the still blade)
//   bloomStep <n> <degrees>...   and how far apart they were baked
//   bloomLevel <n> <f>...        the sheet's visibility each level of interior strips was baked at
//   stillSin <n> <f>...          the still blade's bloom: sin(blade, view) of each tier
//   stillFlicker <n> <m>...      and the brightness of each
//   fadeGain <colours> <layers> <steps> <f>...   rgb modulate by fade, per colour and layer (sheet, fin, cross)

#include "cg_local.h"

#define STYLE_PATH				"gfx/effects/sabers/style/"
#define STYLE_FILE				STYLE_PATH "tables.dat"
#define STYLE_FILE_MAX			16384
#define STYLE_RGB_PREFIX		"saberrgb/"		// shaders the renderer makes for a colour (tr_saberstyle.cpp)

#define STYLE_COLORS			6
#define STYLE_CUSTOM			12			// colours of players' own drawn at once (until the next map)
#define STYLE_SETS				( STYLE_COLORS + STYLE_CUSTOM )
#define STYLE_LAYERS			3			// sheet, fin, cross
#define MAX_STYLE_TIERS			4
#define MAX_STYLE_FINS			8
#define MAX_STYLE_CROSS			8
#define MAX_STYLE_FLICKER		1024
#define MAX_STYLE_BLOOM_TIERS	8
#define MAX_STYLE_BLOOM_LEVELS	4
#define MAX_STYLE_STILL_TIERS	8
#define MAX_STYLE_STILL_FLICKER	4
#define MAX_STYLE_FADE_STEPS	32

#define STYLE_SHEET_STEP_DEG	2.5f		// the sheet is a fan of flat segments
#define STYLE_FILL_FULL			0.25f		// the wedge between the blade's halves, at the tip, in fin radii:
#define STYLE_FILL_END			1.0f		// filled with the core's light up to the first, none from the second
#define STYLE_SHEET_SEGMENTS	48			// at most
#define STYLE_BLOOM_STEP_DEG	1.5f		// widest bloom strip spacing before the next strip-count tier

typedef struct {
	qboolean	loaded;
	float		swipeWindow, swipeMax;
	float		bladeHilt, bladeTip;
	float		fresnel;
	float		finRadius, bloomMargin, bloomFlicker;
	int			numFins;
	float		fins[MAX_STYLE_FINS];
	int			numCross;
	float		crossHeight[MAX_STYLE_CROSS];
	float		crossAlpha[MAX_STYLE_CROSS];
	float		flickerStep, flickerBase, flickerScale;
	int			numFlicker;
	byte		flicker[MAX_STYLE_FLICKER];
	int			numTiers;
	float		flickerTiers[MAX_STYLE_TIERS];
	int			numBloomTiers;
	int			bloomStrips[MAX_STYLE_BLOOM_TIERS];
	float		bloomStep[MAX_STYLE_BLOOM_TIERS];
	int			numBloomLevels;
	float		bloomLevel[MAX_STYLE_BLOOM_LEVELS];
	int			numStillTiers;
	float		stillSin[MAX_STYLE_STILL_TIERS];
	int			numStillFlicker;
	float		stillFlicker[MAX_STYLE_STILL_FLICKER];
	int			fadeSteps;
	float		fadeGain[STYLE_COLORS][STYLE_LAYERS][MAX_STYLE_FADE_STEPS];
} saberStyle_t;

typedef struct {
	qboolean	valid;
	int			time;
	vec3_t		base;
	vec3_t		dir;
	float		phi;			// fan angle (degrees) used for this frame
	vec3_t		swingX;			// swing direction (perpendicular to the blade)
	vec3_t		swingY;			// swing-plane normal
} styleBlade_t;

static const char *styleColorNames[STYLE_COLORS] = { "red", "orange", "yellow", "green", "blue", "purple" };

static saberStyle_t	style;
static styleBlade_t	styleBlades[MAX_CLIENTS][2];
// A set of shaders is a colour's: the six shipped ones first, then colours of players' own, which the
// renderer makes on being asked (saberrgb/<rrggbb>/<layer>, tr_saberstyle.cpp).
static qhandle_t	styleFinShader[STYLE_SETS][MAX_STYLE_TIERS];
static qhandle_t	styleSheetShader[STYLE_SETS][MAX_STYLE_TIERS];
static qhandle_t	styleCrossShader[STYLE_SETS];
static qhandle_t	styleEmitFinShader[STYLE_SETS][MAX_STYLE_TIERS];		// sources for the engine's bloom (r_bloom)
static qhandle_t	styleEmitSheetShader[STYLE_SETS][MAX_STYLE_TIERS];
static qhandle_t	styleBloomShader[STYLE_SETS][MAX_STYLE_BLOOM_TIERS][MAX_STYLE_BLOOM_LEVELS][2];	// [tier][sheet level][0 edge strip, 1 interior]
static qhandle_t	styleStillShader[STYLE_SETS][MAX_STYLE_STILL_TIERS][MAX_STYLE_STILL_FLICKER];	// still blade bloom by sin(blade, view), flicker
static int			styleCustomRGB[STYLE_CUSTOM];		// the colour a set after the six is for
static qboolean		styleCustomMade[STYLE_CUSTOM];		// and whether the renderer made it
static int			styleNumCustom;
static qboolean		styleRegistered;

static qboolean Style_Float( const char **p, float *out ) {
	const char *token = COM_ParseExt( p, qtrue );

	if ( !token[0] ) {
		return qfalse;
	}
	*out = (float)atof( token );
	return qtrue;
}

// "<n> <value>..."
static qboolean Style_List( const char **p, float *out, int max, int *count ) {
	float	n;
	int		i;

	if ( !Style_Float( p, &n ) || n < 1 || n > max ) {
		return qfalse;
	}
	*count = (int)n;
	for ( i = 0; i < *count; i++ ) {
		if ( !Style_Float( p, &out[i] ) ) {
			return qfalse;
		}
	}
	return qtrue;
}

// gfx/effects/sabers/style/tables.dat. Leaves style.loaded off when there is none, or it is not whole.
static void Style_Load( void ) {
	static char		text[STYLE_FILE_MAX];
	static float	values[MAX_STYLE_FLICKER];
	fileHandle_t	f;
	const char		*p, *token;
	char			key[64];
	qboolean		ok = qtrue;
	int				len, i, n, colours, layers;

	memset( &style, 0, sizeof( style ) );
	len = trap_FS_FOpenFile( STYLE_FILE, &f, FS_READ );
	if ( !f ) {
		return;
	}
	if ( len <= 0 || len >= STYLE_FILE_MAX ) {
		trap_FS_FCloseFile( f );
		CG_Printf( "saber style: %s is empty or too long\n", STYLE_FILE );
		return;
	}
	trap_FS_Read( text, len, f );
	text[len] = 0;
	trap_FS_FCloseFile( f );

	key[0] = 0;
	p = text;
	while ( ok ) {
		token = COM_ParseExt( &p, qtrue );
		if ( !token[0] ) {
			break;
		}
		Q_strncpyz( key, token, sizeof( key ) );
		if ( !Q_stricmp( key, "swipeWindow" ) ) {
			ok = Style_Float( &p, &style.swipeWindow );
		} else if ( !Q_stricmp( key, "swipeMax" ) ) {
			ok = Style_Float( &p, &style.swipeMax );
		} else if ( !Q_stricmp( key, "bladeHilt" ) ) {
			ok = Style_Float( &p, &style.bladeHilt );
		} else if ( !Q_stricmp( key, "bladeTip" ) ) {
			ok = Style_Float( &p, &style.bladeTip );
		} else if ( !Q_stricmp( key, "fresnel" ) ) {
			ok = Style_Float( &p, &style.fresnel );
		} else if ( !Q_stricmp( key, "finRadius" ) ) {
			ok = Style_Float( &p, &style.finRadius );
		} else if ( !Q_stricmp( key, "bloomMargin" ) ) {
			ok = Style_Float( &p, &style.bloomMargin );
		} else if ( !Q_stricmp( key, "bloomFlicker" ) ) {
			ok = Style_Float( &p, &style.bloomFlicker );
		} else if ( !Q_stricmp( key, "fins" ) ) {
			ok = Style_List( &p, style.fins, MAX_STYLE_FINS, &style.numFins );
		} else if ( !Q_stricmp( key, "crossHeight" ) ) {
			ok = Style_List( &p, style.crossHeight, MAX_STYLE_CROSS, &style.numCross );
		} else if ( !Q_stricmp( key, "crossAlpha" ) ) {
			ok = (qboolean)( Style_List( &p, style.crossAlpha, MAX_STYLE_CROSS, &n ) && n == style.numCross );
		} else if ( !Q_stricmp( key, "flicker" ) ) {
			ok = (qboolean)( Style_Float( &p, &style.flickerStep ) && Style_Float( &p, &style.flickerBase )
				&& Style_Float( &p, &style.flickerScale ) && Style_List( &p, values, MAX_STYLE_FLICKER, &style.numFlicker ) );
			for ( i = 0; ok && i < style.numFlicker; i++ ) {
				style.flicker[i] = (byte)( values[i] < 0 ? 0 : ( values[i] > 255 ? 255 : values[i] ) );
			}
		} else if ( !Q_stricmp( key, "flickerTiers" ) ) {
			ok = Style_List( &p, style.flickerTiers, MAX_STYLE_TIERS, &style.numTiers );
		} else if ( !Q_stricmp( key, "bloomStrips" ) ) {
			ok = Style_List( &p, values, MAX_STYLE_BLOOM_TIERS, &style.numBloomTiers );
			for ( i = 0; ok && i < style.numBloomTiers; i++ ) {
				style.bloomStrips[i] = (int)values[i];
			}
		} else if ( !Q_stricmp( key, "bloomStep" ) ) {
			ok = (qboolean)( Style_List( &p, style.bloomStep, MAX_STYLE_BLOOM_TIERS, &n ) && n == style.numBloomTiers );
		} else if ( !Q_stricmp( key, "bloomLevel" ) ) {
			ok = Style_List( &p, style.bloomLevel, MAX_STYLE_BLOOM_LEVELS, &style.numBloomLevels );
		} else if ( !Q_stricmp( key, "stillSin" ) ) {
			ok = Style_List( &p, style.stillSin, MAX_STYLE_STILL_TIERS, &style.numStillTiers );
		} else if ( !Q_stricmp( key, "stillFlicker" ) ) {
			ok = Style_List( &p, style.stillFlicker, MAX_STYLE_STILL_FLICKER, &style.numStillFlicker );
		} else if ( !Q_stricmp( key, "fadeGain" ) ) {
			float count[3];

			ok = (qboolean)( Style_Float( &p, &count[0] ) && Style_Float( &p, &count[1] ) && Style_Float( &p, &count[2] ) );
			colours = ok ? (int)count[0] : 0;
			layers = ok ? (int)count[1] : 0;
			style.fadeSteps = ok ? (int)count[2] : 0;
			ok = (qboolean)( ok && colours == STYLE_COLORS && layers == STYLE_LAYERS
				&& style.fadeSteps >= 2 && style.fadeSteps <= MAX_STYLE_FADE_STEPS );
			for ( i = 0; ok && i < STYLE_COLORS * STYLE_LAYERS * style.fadeSteps; i++ ) {
				ok = Style_Float( &p, &style.fadeGain[i / ( STYLE_LAYERS * style.fadeSteps )][( i / style.fadeSteps ) % STYLE_LAYERS][i % style.fadeSteps] );
			}
		} else {
			ok = qfalse;
		}
	}
	if ( !ok ) {
		CG_Printf( "saber style: %s: cannot read \"%s\"\n", STYLE_FILE, key );
		return;
	}
	// everything the blade is drawn from must be there
	if ( style.swipeWindow <= 0 || style.swipeMax <= 0 || style.bladeHilt < 0 || style.bladeTip < 0
		|| style.bladeHilt + style.bladeTip > 0.9f || style.fresnel <= 0 || style.finRadius <= 0 || style.bloomMargin <= 0
		|| style.bloomFlicker <= 0 || !style.numFins || style.flickerStep < 1 || !style.numFlicker || !style.numTiers
		|| !style.numBloomTiers || !style.numBloomLevels || !style.numStillTiers || !style.numStillFlicker || !style.fadeSteps ) {
		CG_Printf( "saber style: %s is not complete\n", STYLE_FILE );
		return;
	}
	style.loaded = qtrue;
}

// a set's shaders: "<prefix><layer>"
static void Style_RegisterSet( int c, const char *prefix ) {
	int		t, l;
	char	name[MAX_QPATH];

	for ( t = 0; t < style.numTiers; t++ ) {
		Com_sprintf( name, sizeof( name ), "%sfin_m%i", prefix, t );
		styleFinShader[c][t] = trap_R_RegisterShader( name );
		Com_sprintf( name, sizeof( name ), "%ssheet_m%i", prefix, t );
		styleSheetShader[c][t] = trap_R_RegisterShader( name );
		Com_sprintf( name, sizeof( name ), "%semit_fin_m%i", prefix, t );
		styleEmitFinShader[c][t] = trap_R_RegisterShader( name );
		Com_sprintf( name, sizeof( name ), "%semit_sheet_m%i", prefix, t );
		styleEmitSheetShader[c][t] = trap_R_RegisterShader( name );
	}
	Com_sprintf( name, sizeof( name ), "%scross", prefix );
	styleCrossShader[c] = trap_R_RegisterShader( name );
	for ( t = 0; t < style.numStillTiers; t++ ) {
		for ( l = 0; l < style.numStillFlicker; l++ ) {
			Com_sprintf( name, sizeof( name ), "%sbloom_still%im%i", prefix, t, l );
			styleStillShader[c][t][l] = trap_R_RegisterShader( name );
		}
	}
	for ( t = 1; t < style.numBloomTiers; t++ ) {
		for ( l = 0; l < style.numBloomLevels; l++ ) {
			Com_sprintf( name, sizeof( name ), "%sbloom_t%il%ie", prefix, t, l );
			styleBloomShader[c][t][l][0] = trap_R_RegisterShader( name );
			if ( l > 0 ) {
				Com_sprintf( name, sizeof( name ), "%sbloom_t%il%ik", prefix, t, l );
				styleBloomShader[c][t][l][1] = trap_R_RegisterShader( name );
			}
		}
	}
}

void CG_SaberStyle_Register( void ) {
	int c;

	CG_SaberField_Register();		// the hot-core blade (cg_saberStyle 2, cg_saberfield.c)
	styleRegistered = qfalse;
	styleNumCustom = 0;
	memset( styleBlades, 0, sizeof( styleBlades ) );
	Style_Load();
	if ( !style.loaded ) {
		return;
	}
	for ( c = 0; c < STYLE_COLORS; c++ ) {
		Style_RegisterSet( c, va( STYLE_PATH "%s_", styleColorNames[c] ) );
	}
	styleRegistered = (qboolean)( styleFinShader[0][0] && styleSheetShader[0][0] );
	if ( !styleRegistered ) {
		CG_Printf( "saber style: %s without its textures\n", STYLE_FILE );
	}
}

// Whether blades are drawn in a style of this file's: the hot-core blade (cg_saberStyle 2, where the
// engine draws it), or this one: it is chosen (cg_saberStyle 1, or 2 elsewhere) and a package brought it.
qboolean CG_SaberStyle_Active( void ) {
	return (qboolean)( CG_SaberField_Active() || ( cg_saberStyle.integer && styleRegistered ) );
}

/*
A saber colour of a player's own from the userinfo's color2: "x<rrggbb>" (JK2 itself sends a number
there and does nothing with it, so a server passes it on to everybody as it is). The hue at full
strength, 0xRRGGBB; -1 for anything else.
*/
int CG_SaberStyle_RGB( const char *color2 ) {
	int		i, v[3], top = 0;

	if ( !color2 || ( color2[0] != 'x' && color2[0] != 'X' ) || strlen( color2 ) != 7 ) {
		return -1;
	}
	for ( i = 0; i < 3; i++ ) {
		int	k;

		v[i] = 0;
		for ( k = 0; k < 2; k++ ) {
			char ch = color2[1 + 2 * i + k];

			if ( ch >= '0' && ch <= '9' ) {
				v[i] = v[i] * 16 + ch - '0';
			} else if ( ch >= 'a' && ch <= 'f' ) {
				v[i] = v[i] * 16 + ch - 'a' + 10;
			} else if ( ch >= 'A' && ch <= 'F' ) {
				v[i] = v[i] * 16 + ch - 'A' + 10;
			} else {
				return -1;
			}
		}
		if ( v[i] > top ) {
			top = v[i];
		}
	}
	if ( !top ) {
		return 0xffffff;		// black: a blade is light
	}
	for ( i = 0; i < 3; i++ ) {
		v[i] = ( v[i] * 255 + top / 2 ) / top;
	}
	return ( v[0] << 16 ) | ( v[1] << 8 ) | v[2];
}

// "rrggbb" (the QVM's own sprintf has no %x)
static const char *Style_Hex( int rgb ) {
	static char			text[8];
	static const char	digits[] = "0123456789abcdef";
	int					i;

	for ( i = 0; i < 6; i++ ) {
		text[i] = digits[( rgb >> ( 20 - 4 * i ) ) & 15];
	}
	text[6] = 0;
	return text;
}

// The set of shaders for a colour of a player's own, or -1: the renderer cannot make one (another
// engine), or all STYLE_CUSTOM are taken. The first blade in a new colour has its textures made.
static int Style_CustomSet( int rgb ) {
	int i;

	if ( rgb < 0 || !cg_engineSaberRGB.integer ) {
		return -1;
	}
	for ( i = 0; i < styleNumCustom; i++ ) {
		if ( styleCustomRGB[i] == rgb ) {
			return styleCustomMade[i] ? STYLE_COLORS + i : -1;
		}
	}
	if ( styleNumCustom >= STYLE_CUSTOM ) {
		return -1;
	}
	i = styleNumCustom++;
	styleCustomRGB[i] = rgb;
	Style_RegisterSet( STYLE_COLORS + i, va( STYLE_RGB_PREFIX "%s/", Style_Hex( rgb ) ) );
	styleCustomMade[i] = (qboolean)( styleFinShader[STYLE_COLORS + i][0] && styleSheetShader[STYLE_COLORS + i][0]
		&& styleCrossShader[STYLE_COLORS + i] && styleStillShader[STYLE_COLORS + i][0][0]
		&& ( style.numBloomTiers < 2 || styleBloomShader[STYLE_COLORS + i][1][0][0] ) );
	if ( !styleCustomMade[i] ) {
		CG_Printf( "saber style: no blade textures for the colour %s (the six colours' are drawn)\n", Style_Hex( rgb ) );
	}
	return styleCustomMade[i] ? STYLE_COLORS + i : -1;
}

// Strip count and texture tier for a fan of phi degrees: the fewest baked strip counts that keep
// strips at most STYLE_BLOOM_STEP_DEG apart (else the most), then the tier of that count whose baked
// spacing is nearest.
static int Style_BloomTier( float phi, int *strips ) {
	int		i, n, most, best;
	float	step, err, bestErr;

	if ( phi < 2.0f || style.numBloomTiers < 2 ) {
		*strips = 1;
		return 0;
	}
	n = 0;
	most = 0;
	for ( i = 1; i < style.numBloomTiers; i++ ) {
		int count = style.bloomStrips[i];

		if ( count < 2 ) {
			continue;
		}
		if ( count > most ) {
			most = count;
		}
		if ( phi / ( count - 1 ) <= STYLE_BLOOM_STEP_DEG && ( !n || count < n ) ) {
			n = count;
		}
	}
	if ( !n ) {
		n = most;
	}
	if ( n < 2 ) {
		*strips = 1;
		return 0;
	}
	step = phi / ( n - 1 );
	best = 0;
	bestErr = 1e9f;
	for ( i = 1; i < style.numBloomTiers; i++ ) {
		if ( style.bloomStrips[i] != n || style.bloomStep[i] <= 0 ) {
			continue;
		}
		err = step > style.bloomStep[i] ? step / style.bloomStep[i] : style.bloomStep[i] / step;	// |log ratio| order
		if ( err < bestErr ) {
			bestErr = err;
			best = i;
		}
	}
	*strips = n;
	return best;
}

#define STYLE_SHEET_VIS			0.85f	// interior strip weight: this x fresnel x on-screen crowding^0.75 (fitted)
#define STYLE_BLOOM_TEX_MARGIN	( 52.0f / 360.0f )	// bloom texture rows beyond each blade end
#define STYLE_CAP_MIN_SIN		0.1f	// caps stretch at most 10x along a blade pointing at the camera
#define STYLE_CAP_NEAR			8.0f	// and stop this far in front of the camera

// How far a bloom strip's end cap reaches along the blade from an end (sgn -1 hilt, +1 tip) so it
// keeps the size `margin` on screen.
static float Style_CapExtent( const vec3_t end, const vec3_t d, float sgn, float margin ) {
	vec3_t	v, c;
	float	sn, e, toward, depth;

	VectorSubtract( end, cg.refdef.vieworg, v );
	depth = DotProduct( v, cg.refdef.viewaxis[0] );
	VectorNormalize( v );
	CrossProduct( d, v, c );
	sn = VectorLength( c );
	e = margin / ( sn > STYLE_CAP_MIN_SIN ? sn : STYLE_CAP_MIN_SIN );
	toward = -sgn * DotProduct( d, cg.refdef.viewaxis[0] );
	if ( toward > 0.001f ) {
		float lim = ( depth - STYLE_CAP_NEAR ) / toward;
		if ( lim < margin ) {
			lim = margin;
		}
		if ( e > lim ) {
			e = lim;
		}
	}
	return e;
}

// Sheet visibility level for the interior bloom strips: they stand for the swept sheet, whose
// emission on screen goes as fresnel x |N.V|^0.5 (a translucent surface does not pile up edge-on).
// Level 0 draws the two edge strips only.
static int Style_BloomLevel( float f ) {
	int		i, best;
	float	err, bestErr;

	if ( style.numBloomLevels < 2 || f < 0.5f * style.bloomLevel[1] ) {
		return 0;
	}
	best = 1;
	bestErr = 1e9f;
	for ( i = 1; i < style.numBloomLevels; i++ ) {
		err = f > style.bloomLevel[i] ? f / style.bloomLevel[i] : style.bloomLevel[i] / f;
		if ( err < bestErr ) {
			bestErr = err;
			best = i;
		}
	}
	return best;
}

static int Style_ColorIndex( saber_colors_t color ) {
	switch ( color ) {
	case SABER_RED:		return 0;
	case SABER_ORANGE:	return 1;
	case SABER_YELLOW:	return 2;
	case SABER_GREEN:	return 3;
	case SABER_PURPLE:	return 5;
	default:			return 4;
	}
}

// opacity by angle: fresnel * (1 - (1 - |N.V|)^5)
static float Style_Fresnel( const vec3_t normal, const vec3_t point ) {
	vec3_t	view;
	float	f, f2;

	VectorSubtract( point, cg.refdef.vieworg, view );
	VectorNormalize( view );
	f = 1.0f - fabs( DotProduct( normal, view ) );
	if ( f < 0.0001f ) {
		f = 0.0001f;
	}
	f2 = f * f;
	return style.fresnel * ( 1.0f - f2 * f2 * f );
}

// the blade's brightness now
static float Style_Flicker( void ) {
	int		i = ( cg.time / (int)style.flickerStep ) % style.numFlicker;

	return style.flickerBase + style.flickerScale * ( style.flicker[i] / 255.0f );
}

// Blade direction rotated back toward -swingX by deg degrees about the swing-plane normal
static void Style_FanDir( const styleBlade_t *b, float deg, vec3_t out, vec3_t outX ) {
	float	r = DEG2RAD( deg ), c = cos( r ), s = sin( r );
	int		i;

	for ( i = 0; i < 3; i++ ) {
		out[i] = c * b->dir[i] - s * b->swingX[i];
		outX[i] = c * b->swingX[i] + s * b->dir[i];
	}
}

// rgb modulate as a function of the fade for the layer being drawn (fadeGain), or NULL: the layers
// are tonemapped textures of light that was faded before the tonemapper, so a faded bright core
// stays white; scaling the tonemapped texture by the fade would turn it grey. Alpha keeps the real
// coverage.
static const float	*styleGain;

static void Style_SetVert( polyVert_t *v, const vec3_t p, float s, float t, float alpha ) {
	float	g, f;
	int		i;

	if ( alpha < 0 ) {
		alpha = 0;
	} else if ( alpha > 1 ) {
		alpha = 1;
	}
	g = alpha;
	if ( styleGain ) {
		f = alpha * ( style.fadeSteps - 1 );
		i = (int)f;
		if ( i >= style.fadeSteps - 1 ) {
			g = styleGain[style.fadeSteps - 1];
		} else {
			g = styleGain[i] + ( f - i ) * ( styleGain[i + 1] - styleGain[i] );
		}
	}
	VectorCopy( p, v->xyz );
	v->st[0] = s;
	v->st[1] = t;
	v->modulate[0] = v->modulate[1] = v->modulate[2] = (byte)( g * 255.0f );	// premultiplied
	v->modulate[3] = (byte)( alpha * 255.0f );
}

// The same quad as an HDR emission source for the engine's bloom pass (r_bloom): the fade scales
// the emission linearly, so rgb and alpha both get the plain fade (no tonemap gain).
static void Style_EmitQuad( qhandle_t shader, polyVert_t *v ) {
	polyVert_t	ev[4];
	int			i;

	for ( i = 0; i < 4; i++ ) {
		ev[i] = v[i];
		ev[i].modulate[0] = ev[i].modulate[1] = ev[i].modulate[2] = ev[i].modulate[3];
	}
	if ( ev[0].modulate[3] < 2 && ev[1].modulate[3] < 2 && ev[2].modulate[3] < 2 && ev[3].modulate[3] < 2 ) {
		return;
	}
	trap_R_AddPolyToScene( shader, 4, ev );
}

static void Style_AddQuad( qhandle_t shader, polyVert_t *v ) {
	if ( v[0].modulate[3] < 2 && v[1].modulate[3] < 2 && v[2].modulate[3] < 2 && v[3].modulate[3] < 2 ) {
		return;		// faded out by the angle
	}
	trap_R_AddPolyToScene( shader, 4, v );
}

void CG_SaberStyle_Blade( int clientNum, int bladeNum, vec3_t base, vec3_t dir, float length, saber_colors_t color, int rgb ) {
	styleBlade_t	*b;
	vec3_t		tip, prevTip, motion, d, d1, x, x1, n, p0, p1, p2, p3, mid, view, side, e, fn, q0, q3, meshBase;
	polyVert_t	v[4];
	float		radius, margin, phi, angle, dt, m, fade, h, step, glow, sx, ar, sheet, trim, a, hext, text, t0, t1, crowd, sn;
	float		fill, wedge;
	int			tier, ci, gi, i, j, k, segs, bt, bl, edge, st, sf, engineBloom, pass;
	float		strength;

	if ( CG_SaberField_Active() ) {
		CG_SaberField_Blade( clientNum, bladeNum, base, dir, length, color, rgb );
		return;
	}
	if ( !styleRegistered || length < 0.5f || clientNum < 0 || clientNum >= MAX_CLIENTS ) {
		return;
	}
	b = &styleBlades[clientNum][bladeNum & 1];
	gi = Style_ColorIndex( color );		// the nearest of the six: its fade tables, and its shaders if there is no set
	ci = Style_CustomSet( rgb );
	if ( ci < 0 ) {
		ci = gi;
	}

	// --- the swing: how far the blade turned, and about what ---
	if ( !( b->valid && b->time == cg.time ) ) {		// a second draw this frame (mirror) reuses the fan
		dt = (float)( cg.time - b->time );
		phi = 0;
		VectorMA( base, length, dir, tip );
		if ( b->valid && dt > 0 && dt < 250 ) {
			CrossProduct( b->dir, dir, n );
			angle = RAD2DEG( atan2( VectorLength( n ), DotProduct( b->dir, dir ) ) );
			phi = angle * style.swipeWindow / dt;
			if ( phi > style.swipeMax ) {
				phi = style.swipeMax;
			}
			// tip motion minus hilt motion: the swing direction
			VectorMA( b->base, length, b->dir, prevTip );
			VectorSubtract( tip, prevTip, motion );
			VectorSubtract( motion, base, motion );
			VectorAdd( motion, b->base, motion );
		} else {
			VectorClear( motion );
		}
		CrossProduct( dir, motion, n );
		if ( VectorNormalize( n ) < 0.0001f ) {
			PerpendicularVector( n, dir );		// no swing: any basis around the blade
			phi = 0;
		}
		VectorCopy( n, b->swingY );
		CrossProduct( b->swingY, dir, b->swingX );
		VectorNormalize( b->swingX );
		VectorCopy( base, b->base );
		VectorCopy( dir, b->dir );
		b->phi = phi;
		b->time = cg.time;
		b->valid = qtrue;
	}
	phi = b->phi;

	// The layers are longer than the blade. Every baked texture (fins, sheet, and the bloom, which is
	// laid out against the same length) holds the blade's light only between bladeHilt and
	// 1 - bladeTip of it: the layers start inside the hilt and end past the blade's cap. Drawn from the
	// emitter to the blade's end, the light would begin beyond the emitter, a gap between hilt and
	// blade, and stop short of where the blade ends and hits. So the layers are laid out with their
	// lit part on the blade: from here on base and length are the layers'. (The swing above is
	// measured on the blade itself.)
	{
		float mesh = length / ( 1.0f - style.bladeHilt - style.bladeTip );

		VectorMA( base, -style.bladeHilt * mesh, dir, meshBase );
		base = meshBase;
		length = mesh;
	}

	// Bloom style (cg_saberBloom 1, with the engine's r_bloom): the blade is drawn only as HDR emission
	// quads, which the engine blurs in screen space and composites with the scene through its
	// tonemapper. Baked style (the default, and any other engine): tonemapped layers and the bloom
	// strips at the end stand in for that.
	engineBloom = cg_saberBloom.integer && cg_engineBloom.integer && styleEmitFinShader[ci][0];

	radius = style.finRadius * SABER_LENGTH_MAX;		// half-fin radius
	margin = style.bloomMargin * SABER_LENGTH_MAX;		// bloom strip half width

	// The front fins point ahead of the swing and the back ones behind it, on the two edges of the
	// fan. Between the edges there was only the sheet, lighter than the core and not drawn at all
	// below half a degree: a dark wedge down the middle of a blade that sways or turns slowly. A small
	// fan is filled with the core's own light instead (fill), which fades out as the wedge at the tip
	// grows from STYLE_FILL_FULL to STYLE_FILL_END fin radii; the sheet fades in as it goes.
	fill = 0.0f;
	if ( phi > 0.0f ) {
		wedge = length * (float)tan( DEG2RAD( phi ) ) / radius;
		if ( wedge <= STYLE_FILL_FULL ) {
			fill = 1.0f;
		} else if ( wedge < STYLE_FILL_END ) {
			fill = ( STYLE_FILL_END - wedge ) / ( STYLE_FILL_END - STYLE_FILL_FULL );
		}
	}
	m = Style_Flicker();
	tier = 0;
	for ( i = 1; i < style.numTiers; i++ ) {
		if ( fabs( style.flickerTiers[i] - m ) < fabs( style.flickerTiers[tier] - m ) ) {
			tier = i;
		}
	}
	if ( cg_saberStyleDebug.integer && b->time == cg.time ) {
		CG_Printf( "saberstyle t=%i client=%i blade=%i phi=%.2f\n", cg.time, clientNum, bladeNum, phi );
		if ( cg_saberStyleDebug.integer > 1 ) {
			// pose and camera, for comparing a frame with a render made elsewhere
			CG_Printf( "saberpose t=%i base=%.3f,%.3f,%.3f dir=%.5f,%.5f,%.5f sx=%.5f,%.5f,%.5f sy=%.5f,%.5f,%.5f len=%.2f phi=%.3f m=%.3f\n",
				cg.time, base[0], base[1], base[2], dir[0], dir[1], dir[2], b->swingX[0], b->swingX[1], b->swingX[2],
				b->swingY[0], b->swingY[1], b->swingY[2], length, phi, m );
			CG_Printf( "sabercam t=%i org=%.3f,%.3f,%.3f fwd=%.5f,%.5f,%.5f left=%.5f,%.5f,%.5f up=%.5f,%.5f,%.5f fov=%.3f,%.3f size=%i,%i\n",
				cg.time, cg.refdef.vieworg[0], cg.refdef.vieworg[1], cg.refdef.vieworg[2],
				cg.refdef.viewaxis[0][0], cg.refdef.viewaxis[0][1], cg.refdef.viewaxis[0][2],
				cg.refdef.viewaxis[1][0], cg.refdef.viewaxis[1][1], cg.refdef.viewaxis[1][2],
				cg.refdef.viewaxis[2][0], cg.refdef.viewaxis[2][1], cg.refdef.viewaxis[2][2],
				cg.refdef.fov_x, cg.refdef.fov_y, cg.refdef.width, cg.refdef.height );
		}
	}

	// --- swing-plane sheet: the blade's core swept over the fan ---
	styleGain = style.fadeGain[gi][0];
	if ( phi > 0.5f && fill < 0.996f && ( cg_saberStyleParts.integer & 1 ) ) {
		segs = (int)ceil( phi / STYLE_SHEET_STEP_DEG );
		if ( segs > STYLE_SHEET_SEGMENTS ) {
			segs = STYLE_SHEET_SEGMENTS;
		}
		for ( k = 0; k < segs; k++ ) {
			Style_FanDir( b, phi * k / segs, d, x );
			Style_FanDir( b, phi * ( k + 1 ) / segs, d1, x1 );
			VectorMA( base, length, d1, p2 );
			VectorMA( base, length, d, p3 );
			Style_SetVert( &v[0], base, 0.5f, 1, ( 1.0f - fill ) * Style_Fresnel( b->swingY, base ) );
			Style_SetVert( &v[1], base, 0.5f, 1, ( 1.0f - fill ) * Style_Fresnel( b->swingY, base ) );
			Style_SetVert( &v[2], p2, 0.5f, 0, ( 1.0f - fill ) * Style_Fresnel( b->swingY, p2 ) );
			Style_SetVert( &v[3], p3, 0.5f, 0, ( 1.0f - fill ) * Style_Fresnel( b->swingY, p3 ) );
			if ( engineBloom ) {
				Style_EmitQuad( styleEmitSheetShader[ci][tier], v );	// the engine renders it in HDR
			} else {
				Style_AddQuad( styleSheetShader[ci][tier], v );
			}
		}
	}

	// --- half-fin star: the front ones on the blade, the back ones on the trailing edge ---
	styleGain = style.fadeGain[gi][1];
	for ( j = 0; j < 2 && ( cg_saberStyleParts.integer & 2 ); j++ ) {
		Style_FanDir( b, j ? phi : 0, d, x );
		VectorMA( base, length, d, tip );
		for ( i = 0; i < style.numFins; i++ ) {
			ar = DEG2RAD( style.fins[i] );
			sx = j ? -cos( ar ) : cos( ar );
			for ( k = 0; k < 3; k++ ) {
				e[k] = sx * x[k] + sin( ar ) * b->swingY[k];
			}
			CrossProduct( e, d, fn );
			VectorNormalize( fn );
			VectorCopy( base, p0 );
			VectorMA( base, radius, e, p1 );
			VectorMA( tip, radius, e, p2 );
			VectorCopy( tip, p3 );
			Style_SetVert( &v[0], p0, 0.5f, 1, Style_Fresnel( fn, p0 ) );
			Style_SetVert( &v[1], p1, 0.0f, 1, Style_Fresnel( fn, p1 ) );
			Style_SetVert( &v[2], p2, 0.0f, 0, Style_Fresnel( fn, p2 ) );
			Style_SetVert( &v[3], p3, 0.5f, 0, Style_Fresnel( fn, p3 ) );
			if ( engineBloom ) {
				Style_EmitQuad( styleEmitFinShader[ci][tier], v );
			} else {
				Style_AddQuad( styleFinShader[ci][tier], v );
			}
			if ( j == 0 && fill > 0.004f ) {
				// the wedge to the back fins' edge: this fin's light on the axis (s = 0.5), across the fan
				Style_FanDir( b, phi, d1, x1 );
				VectorMA( base, length, d1, q3 );
				Style_SetVert( &v[0], base, 0.5f, 1, fill * Style_Fresnel( fn, base ) );
				Style_SetVert( &v[1], base, 0.5f, 1, fill * Style_Fresnel( fn, base ) );
				Style_SetVert( &v[2], q3, 0.5f, 0, fill * Style_Fresnel( fn, q3 ) );
				Style_SetVert( &v[3], tip, 0.5f, 0, fill * Style_Fresnel( fn, tip ) );
				if ( engineBloom ) {
					Style_EmitQuad( styleEmitFinShader[ci][tier], v );
				} else {
					Style_AddQuad( styleFinShader[ci][tier], v );
				}
			}
		}
	}

	// --- cross discs: front and back half-discs, strips across the fan between them ---
	styleGain = style.fadeGain[gi][2];
	for ( i = 0; i < style.numCross && ( cg_saberStyleParts.integer & 4 ); i++ ) {
		h = style.crossHeight[i] * length;
		fade = style.crossAlpha[i];
		for ( j = 0; j < 2; j++ ) {
			sx = j ? -1.0f : 1.0f;
			Style_FanDir( b, j ? phi : 0, d, x );
			VectorMA( base, h, d, mid );
			VectorMA( mid, radius, b->swingY, p0 );
			VectorMA( mid, -radius, b->swingY, p1 );
			VectorMA( p1, sx * radius, x, p2 );
			VectorMA( p0, sx * radius, x, p3 );
			Style_SetVert( &v[0], p0, 0, 0.5f, fade * Style_Fresnel( d, p0 ) );
			Style_SetVert( &v[1], p1, 1, 0.5f, fade * Style_Fresnel( d, p1 ) );
			Style_SetVert( &v[2], p2, 1, j ? 1.0f : 0.0f, fade * Style_Fresnel( d, p2 ) );
			Style_SetVert( &v[3], p3, 0, j ? 1.0f : 0.0f, fade * Style_Fresnel( d, p3 ) );
			Style_AddQuad( styleCrossShader[ci], v );
		}
		if ( phi > 0.5f ) {
			segs = (int)( phi / 10.0f ) + 1;		// the arc is smooth: ~10 degree pieces
			step = phi / segs;
			for ( k = 0; k < segs; k++ ) {
				Style_FanDir( b, k * step, d, x );
				Style_FanDir( b, ( k + 1 ) * step, d1, x1 );
				VectorMA( base, h, d, q0 );
				VectorMA( base, h, d1, q3 );
				VectorMA( q0, radius, b->swingY, p0 );
				VectorMA( q0, -radius, b->swingY, p1 );
				VectorMA( q3, -radius, b->swingY, p2 );
				VectorMA( q3, radius, b->swingY, p3 );
				Style_SetVert( &v[0], p0, 0, 0.5f, fade * Style_Fresnel( d, p0 ) );
				Style_SetVert( &v[1], p1, 1, 0.5f, fade * Style_Fresnel( d, p1 ) );
				Style_SetVert( &v[2], p2, 1, 0.5f, fade * Style_Fresnel( d1, p2 ) );
				Style_SetVert( &v[3], p3, 0, 0.5f, fade * Style_Fresnel( d1, p3 ) );
				Style_AddQuad( styleCrossShader[ci], v );
			}
		}
	}

	// --- baked bloom: camera-facing strips across the fan, screen-blended. A bloom of the summed
	// light, tonemapped once, bleaches a swing's halo pale; screen blending adds the strips in the
	// tonemapper's optical depth -ln(1 - T), and each tier's textures hold one strip's share for
	// that strip count and spacing. ---
	styleGain = NULL;
	// cg_saberGlow: the glow's strength, 1 as baked. A strip is screen blended and its vertex colour
	// scales it; past 1 the strips are drawn a second time with what is over.
	strength = cg_saberGlow.value;
	if ( strength < 0.0f ) {
		strength = 0.0f;
	} else if ( strength > 2.0f ) {
		strength = 2.0f;
	}
	if ( ( cg_saberStyleParts.integer & 8 ) && !engineBloom && strength > 0.004f ) {
		glow = m / style.bloomFlicker;		// flicker brightens the bloom too
		bt = Style_BloomTier( phi, &segs );
		// Interior strips stand for the sheet. A translucent sheet's emission per pixel is faded by
		// its angle but does not pile up when foreshortened, while the strips crowd on screen by
		// |x . side| at mid fan; STYLE_SHEET_VIS x crowding^0.75 is fitted.
		VectorMA( base, 0.5f * length, dir, mid );
		Style_FanDir( b, 0.5f * phi, d, x );
		VectorMA( base, 0.5f * length, d, view );
		VectorSubtract( view, cg.refdef.vieworg, view );
		CrossProduct( d, view, side );
		VectorNormalize( side );
		crowd = (float)fabs( DotProduct( x, side ) );
		crowd = sqrt( crowd ) * sqrt( sqrt( crowd ) );		// ^0.75, fitted
		sheet = STYLE_SHEET_VIS * Style_Fresnel( b->swingY, mid ) * crowd;
		bl = segs > 1 ? Style_BloomLevel( sheet ) : 0;
		st = 0;
		sf = 0;
		if ( segs == 1 ) {
			// still blade: its bloom baked at this foreshortening
			VectorSubtract( mid, cg.refdef.vieworg, view );
			VectorNormalize( view );
			CrossProduct( dir, view, side );
			sn = VectorLength( side );
			if ( sn < style.stillSin[style.numStillTiers - 1] ) {
				sn = style.stillSin[style.numStillTiers - 1];
			}
			for ( i = 1; i < style.numStillTiers; i++ ) {
				float a0 = sn > style.stillSin[st] ? sn / style.stillSin[st] : style.stillSin[st] / sn;
				float a1 = sn > style.stillSin[i] ? sn / style.stillSin[i] : style.stillSin[i] / sn;
				if ( a1 < a0 ) {
					st = i;
				}
			}
			// the still bloom is baked at a few brightnesses; the vertex scale covers the rest (at most 1)
			sf = 0;
			for ( i = 1; i < style.numStillFlicker; i++ ) {
				if ( fabs( m - style.stillFlicker[i] ) < fabs( m - style.stillFlicker[sf] ) ) {
					sf = i;
				}
			}
			glow = m / style.stillFlicker[sf];
		}
		trim = bl ? sheet / style.bloomLevel[bl] : 1.0f;	// fine step between levels, interior strips only
		if ( trim < 0.6f ) {
			trim = 0.6f;
		} else if ( trim > 1.5f ) {
			trim = 1.5f;
		}
		for ( k = 0; k < segs; k++ ) {
			edge = ( k == 0 || k == segs - 1 );
			if ( !edge && !bl ) {
				continue;
			}
			Style_FanDir( b, segs > 1 ? phi * k / ( segs - 1 ) : 0, d, x );
			VectorMA( base, 0.5f * length, d, mid );
			VectorSubtract( mid, cg.refdef.vieworg, view );
			CrossProduct( d, view, side );
			if ( VectorNormalize( side ) < 0.000001f ) {
				continue;
			}
			a = edge ? glow : glow * trim;
			if ( a > 1.0f ) {
				a = 1.0f;		// (a vertex colour's most, as before there was a strength)
			}
			a *= strength;
			// A bloom is a screen-space blur: the end caps keep their on-screen size when the blade
			// is foreshortened, so they stretch along it by 1 / sin(blade, view).
			VectorMA( base, length, d, tip );
			hext = Style_CapExtent( base, d, -1.0f, margin );
			text = Style_CapExtent( tip, d, 1.0f, margin );
			for ( pass = 0; pass < 2; pass++ ) {
				float ap = pass ? a - 1.0f : a;

				if ( ap < 0.004f ) {
					break;
				}
				for ( j = 0; j < 3; j++ ) {
					switch ( j ) {
					case 0:  VectorMA( base, -hext, d, q0 ); VectorCopy( base, q3 ); t0 = 1.0f; t1 = 1.0f - STYLE_BLOOM_TEX_MARGIN; break;
					case 1:  VectorCopy( base, q0 ); VectorCopy( tip, q3 ); t0 = 1.0f - STYLE_BLOOM_TEX_MARGIN; t1 = STYLE_BLOOM_TEX_MARGIN; break;
					default: VectorCopy( tip, q0 ); VectorMA( tip, text, d, q3 ); t0 = STYLE_BLOOM_TEX_MARGIN; t1 = 0.0f; break;
					}
					VectorMA( q0, margin, side, p0 );
					VectorMA( q0, -margin, side, p1 );
					VectorMA( q3, -margin, side, p2 );
					VectorMA( q3, margin, side, p3 );
					Style_SetVert( &v[0], p0, 0, t0, ap );
					Style_SetVert( &v[1], p1, 1, t0, ap );
					Style_SetVert( &v[2], p2, 1, t1, ap );
					Style_SetVert( &v[3], p3, 0, t1, ap );
					trap_R_AddPolyToScene( segs == 1 ? styleStillShader[ci][st][sf] : styleBloomShader[ci][bt][bl][edge ? 0 : 1], 4, v );
				}
			}
		}
	}
}

// Dynamic light, as CG_DoSaber adds for the stock blade.
void CG_SaberStyle_Light( vec3_t base, vec3_t dir, float length, saber_colors_t color, int own ) {
	vec3_t	mid, rgb;

	switch ( color ) {
	case SABER_RED:		VectorSet( rgb, 1.0f, 0.2f, 0.2f ); break;
	case SABER_ORANGE:	VectorSet( rgb, 1.0f, 0.5f, 0.1f ); break;
	case SABER_YELLOW:	VectorSet( rgb, 1.0f, 1.0f, 0.2f ); break;
	case SABER_GREEN:	VectorSet( rgb, 0.2f, 1.0f, 0.2f ); break;
	case SABER_PURPLE:	VectorSet( rgb, 0.9f, 0.2f, 1.0f ); break;
	default:			VectorSet( rgb, 0.2f, 0.4f, 1.0f ); break;
	}
	if ( own >= 0 ) {
		// a colour of the player's own: as bright in its weakest channel as the six are
		VectorSet( rgb, 0.2f + 0.8f * ( ( own >> 16 ) & 255 ) / 255.0f, 0.2f + 0.8f * ( ( own >> 8 ) & 255 ) / 255.0f,
			0.2f + 0.8f * ( own & 255 ) / 255.0f );
	}
	VectorMA( base, length * 0.5f, dir, mid );
	trap_R_AddLightToScene( mid, ( length * 2.0f ) + ( random() * 8.0f ), rgb[0], rgb[1], rgb[2] );
}
