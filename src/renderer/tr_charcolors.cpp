/*
The character creator: outfit, hair, skin and eye colours.

An outfit piece is coloured through up to four colour channels per slot (Primary, Secondary,
Tertiary, Visor): it keeps a base texture and a mask texture whose channels say where each colour
goes, and a channel takes either the piece's own default colour or one from a palette. Hair has
one colour. A parts package brings, for every part:

	models/players/_ccparts/<id>.ccm		which slot the part is in, and per material group its kind,
										default colours and (hair) mean brightness
	(images are named by the group's number, not its name: <id>_<n>_b; a long group name made the
	path pass the engine's 63 characters and the image did not load)
	models/players/_ccparts/<id>_<n>_b		the base: the paintable texture without colour (outfit),
										or the grey strands with their opacity (hair)
	models/players/_ccparts/<id>_<group>_k	the colour masks (outfit)
	ui/ccpalette.txt						the outfit ("o"), hair ("h") and skin ("s") palettes, linear
										RGB, and the eye colours ("e", irises iris_<n>)
	models/players/_ccparts/<id>_<group>_s<set>	a skin group's texture in each of its skin sets; a
										skin tone (the palette says which set it tints) scales that
										set's texture so its average becomes the tone
	models/players/_ccparts/eye_sclera, iris_<n>	the eyeball: an iris laid into the sclera

A created character's colours travel as its skin name. The skin of a model cc_<parts> is either
"default" (every part keeps its own colours: the joined model's ordinary skin, char_composite.cpp) or
a colour code: cgame then registers models/players/_cc/<code>.skin, which is made here without a
file. A colour code is a row of three-character entries: one character for the channel (0-j: the
outfit slots helmet, torso, arms, legs, boots times the four channels; k: hair; l: skin tone; m: eye
colour), then the palette index in base 36. Channels not named keep the part's colour.

Such a skin lists no surfaces when made. The first time a surface of a part is drawn with it, the
surface's shader is worked out here from the part, its material group and the colours, and kept in
the skin: an unpainted group keeps its ordinary shader; a painted one gets "cc/<id><group><colours>",
a shader and image made here by mixing the base with the colours through the masks, in linear
light.

The creator's preview uses the skin models/players/_cc/preview.skin: its shaders are named
"cc/_<id><group>" and take their colours from the cvar ui_cc_colors ("<colour code>/<part ids
shown>"). When it changes, the images of the parts shown whose colours changed are mixed again in
place, so browsing colours costs no new images.
*/

#include "tr_local.h"

#ifndef DEDICATED

#define CC_PARTS			"models/players/_ccparts/"
#define CC_SKINS			"models/players/_cc/"
#define CC_PREVIEW_SKIN		CC_SKINS "preview.skin"
#define CC_PALETTE			"ui/ccpalette.txt"
#define CC_MAX_GROUPS		24
#define CC_CHANNELS			4			// an outfit piece's colour channels
#define CC_KEYS				10			// colours in a mixed image's name: a skin's tone, pattern and its colour,
										// eyeliner, eyeshadow, lipstick, freckles, scar, vitiligo
#define CC_COLOUR_SLOTS		6			// helmet, torso, arms, legs, boots, hair
#define CC_HAIR_SLOT		5
#define CC_CODE_CHANNELS	34			// 5 outfit slots * 4 channels, hair, skin tone, eye colour, horn colour,
										// head pattern and its colour, own part's (head tails') pattern and its colour,
										// eyeliner, eyeshadow, lipstick (pattern * 36 + makeup colour), freckles,
										// scar, vitiligo
#define CC_COSMETIC_CHANNEL	28
#define CC_COSMETICS		6
#define CC_HAIR_CHANNEL		20
#define CC_SKIN_CHANNEL		21
#define CC_EYE_CHANNEL		22
#define CC_HORN_CHANNEL		23			// a colour of the detail palette
#define CC_MARK_CHANNEL		24			// head: pattern 24 (mark_<n>), colour 25; own part: 26, 27
#define CC_SKIN_SETS		8			// the most skin texture sets a skin group can have ("s" lines of its .ccm)
#define CC_PALETTES			6			// outfit, hair, skin, eyes, details (horns, markings, tattoos), makeup
#define CC_DETAILS			4
#define CC_MAKEUP			5
#define CC_IRIS_RADIUS		0.15f		// of the eyeball's front projection, where the palette gives an eye colour none
#define CC_PALETTE_SIZE		1296		// two base 36 digits
#define CC_MAX_PREVIEW		8192		// every group of every part the creator shows (about 4,000 in all);
										// at 128, browsing filled it and later parts kept their first colours

enum { CC_PLAIN, CC_PAINT, CC_HAIR, CC_CAP, CC_SOFT, CC_SKIN, CC_EYE, CC_HORN };	// soft: hair cards blended (eyebrows,
																			// beards); horn: tinted like skin, in a horn colour
enum { CC_ELSEWHERE, CC_ON_HEAD, CC_ON_FEAT };	// where a part is: its skin can take the head's or the own part's pattern

typedef struct {
	char		name[MAX_QPATH];
	int			kind;
	float		mean;							// hair: mean grey of the strand texture
	qboolean	hasDefault[CC_CHANNELS];
	vec3_t		def[CC_CHANNELS];				// linear RGB
	qboolean	hasSet[CC_SKIN_SETS];			// skin: the skin sets it has a texture of, and their average colour
	vec3_t		setAvg[CC_SKIN_SETS];
} ccGroup_t;

typedef struct {
	qboolean	loaded;
	int			colourSlot;						// -1: never coloured
	int			place;							// CC_ON_HEAD, CC_ON_FEAT
	int			numGroups;
	ccGroup_t	groups[CC_MAX_GROUPS];
} ccPart_t;

static ccPart_t		*ccParts[36 * 36];
static qboolean		ccPaletteLoaded;
static qboolean		ccPaletteValid[CC_PALETTES][CC_PALETTE_SIZE];
static vec3_t		ccPalette[CC_PALETTES][CC_PALETTE_SIZE];
static int			ccToneSet[CC_PALETTE_SIZE];		// skin tones: the skin set they tint, -1 where the palette says none
static float		ccIrisRadius[CC_PALETTE_SIZE];	// eye colours: the iris's radius, 0 CC_IRIS_RADIUS (some
													// species' irises fill the eye)
typedef struct {
	char		name[MAX_QPATH];
	char		id[3];
	int			group;
	char		key[2 * CC_KEYS + 1];			// the colours it was last mixed with
} ccPreviewImage_t;

static ccPreviewImage_t	ccPreview[CC_MAX_PREVIEW];
static int				ccNumPreview;
static cvar_t		*ccPreviewCvar;
static int			ccPreviewModified = -1;
static float		ccToLinear[256];
static byte			ccToSRGB[4096];

static const char *ccSlotNames[] = { "helm", "tors", "arms", "legs", "boot", "hair", "brow", "beard" };

/*
A tokenizer of its own. Images are loaded while a shader is being parsed, and the image name the
loader gets is the shader parser's token: COM_ParseExt here would overwrite it, and the engine then
filed the mixed image under another name (a face drew with an eye's image).
*/
static char ccToken[MAX_QPATH * 2];

static const char *CC_Parse( const char **p, qboolean allowLineBreak ) {
	const char	*s = *p;
	int			n = 0;

	while ( *s && ( *s == ' ' || *s == '\t' || *s == '\r' || ( allowLineBreak && *s == '\n' ) ) ) {
		s++;
	}
	if ( *s == '"' ) {
		s++;
		while ( *s && *s != '"' && *s != '\n' ) {
			if ( n < (int)sizeof( ccToken ) - 1 ) ccToken[n++] = *s;
			s++;
		}
		if ( *s == '"' ) s++;
	} else {
		while ( *s && *s != ' ' && *s != '\t' && *s != '\r' && *s != '\n' ) {
			if ( n < (int)sizeof( ccToken ) - 1 ) ccToken[n++] = *s;
			s++;
		}
	}
	ccToken[n] = 0;
	*p = s;
	return ccToken;
}

static void CC_SkipLine( const char **p ) {
	while ( **p && **p != '\n' ) {
		( *p )++;
	}
}

static int CC_Digit( char c ) {
	if ( c >= '0' && c <= '9' ) return c - '0';
	if ( c >= 'a' && c <= 'z' ) return c - 'a' + 10;
	if ( c >= 'A' && c <= 'Z' ) return c - 'A' + 10;
	return -1;
}

static int CC_PartIndex( const char *id ) {
	int a = CC_Digit( id[0] ), b = CC_Digit( id[1] );
	return ( a < 0 || b < 0 ) ? -1 : a * 36 + b;
}

/*
Forgets everything: the renderer is restarted for every map, and with it all shaders and skins.
*/
void R_CC_Init( void ) {
	for ( size_t i = 0; i < ARRAY_LEN( ccParts ); i++ ) {
		if ( ccParts[i] ) {
			ri.Free( ccParts[i] );
			ccParts[i] = NULL;
		}
	}
	ccPaletteLoaded = qfalse;
	ccNumPreview = 0;
	ccPreviewCvar = ri.Cvar_Get( "ui_cc_colors", "", 0 );
	ccPreviewModified = ccPreviewCvar->modificationCount;
	for ( int i = 0; i < 256; i++ ) {
		float c = i / 255.0f;
		ccToLinear[i] = c <= 0.04045f ? c / 12.92f : powf( ( c + 0.055f ) / 1.055f, 2.4f );
	}
	for ( int i = 0; i < 4096; i++ ) {
		float c = i / 4095.0f;
		c = c <= 0.0031308f ? c * 12.92f : 1.055f * powf( c, 1.0f / 2.4f ) - 0.055f;
		ccToSRGB[i] = (byte)Com_Clamp( 0, 255, c * 255.0f + 0.5f );
	}
}

static byte CC_SRGB( float linear ) {
	int i = (int)( linear * 4095.0f + 0.5f );
	return ccToSRGB[i < 0 ? 0 : i > 4095 ? 4095 : i];
}

static void CC_LoadPalette( void ) {
	char		*text;
	const char	*p;

	ccPaletteLoaded = qtrue;
	memset( ccPaletteValid, 0, sizeof( ccPaletteValid ) );
	memset( ccToneSet, -1, sizeof( ccToneSet ) );
	memset( ccIrisRadius, 0, sizeof( ccIrisRadius ) );
	ri.FS_ReadFile( CC_PALETTE, (void **)&text );
	if ( !text ) {
		ri.Printf( PRINT_WARNING, "Character creator: %s not found\n", CC_PALETTE );
		return;
	}
	p = text;
	while ( 1 ) {
		const char	*token = CC_Parse( &p, qtrue );
		int			which, index;

		if ( !token[0] ) {
			break;
		}
		which = token[0] == 'o' ? 0 : token[0] == 'h' ? 1 : token[0] == 's' ? 2 : token[0] == 'e' ? 3
			: token[0] == 'k' ? CC_DETAILS : token[0] == 'u' ? CC_MAKEUP : -1;
		index = atoi( CC_Parse( &p, qfalse ) );
		vec3_t c;
		for ( int k = 0; k < 3; k++ ) {
			c[k] = atof( CC_Parse( &p, qfalse ) );
		}
		CC_Parse( &p, qfalse );				// family
		CC_Parse( &p, qfalse );				// name
		// skin tones: the skin set they tint; eye colours: the iris radius
		const char *extra = CC_Parse( &p, qfalse );
		int setIndex = extra[0] ? atoi( extra ) : -1;
		float radius = extra[0] ? (float)atof( extra ) : 0.0f;
		CC_SkipLine( &p );
		if ( which >= 0 && index >= 0 && index < CC_PALETTE_SIZE ) {
			VectorCopy( c, ccPalette[which][index] );
			ccPaletteValid[which][index] = qtrue;
			if ( which == 2 ) {
				ccToneSet[index] = setIndex;
			} else if ( which == 3 ) {
				ccIrisRadius[index] = radius > 0.0f && radius < 8.0f ? radius : 0.0f;
			}
		}
	}
	ri.FS_FreeFile( text );
}

/*
A part's colour description. Returns NULL for a part without one (built before colours existed, or
not a creator part at all).
*/
/*
Which part of a created character a model is, by its name: the file's stem up to an underscore,
"93" of <the parts' folder>/93_f.glm. qfalse: the model is not a part.
*/
qboolean R_PartIdOfModel( const char *modelName, char *id, int idSize ) {
	const char	*at = strstr( modelName, CC_PARTS );
	int			n = 0;

	if ( !at ) {
		return qfalse;
	}
	for ( at += strlen( CC_PARTS ); *at && *at != '.' && *at != '_' && n < idSize - 1; at++ ) {
		id[n++] = *at;
	}
	id[n] = 0;
	return (qboolean)( n > 0 );
}

static ccPart_t *CC_Part( const char *id ) {
	int			index = CC_PartIndex( id );
	ccPart_t	*part;
	char		*text;
	const char	*p;

	if ( index < 0 ) {
		return NULL;
	}
	if ( ccParts[index] ) {
		return ccParts[index]->loaded ? ccParts[index] : NULL;
	}
	part = ccParts[index] = (ccPart_t *)ri.Malloc( sizeof( ccPart_t ), TAG_IMAGE_T, qtrue );
	part->colourSlot = -1;
	ri.FS_ReadFile( va( CC_PARTS "%c%c.ccm", id[0], id[1] ), (void **)&text );
	if ( !text ) {
		return NULL;
	}
	p = text;
	while ( 1 ) {
		const char *token = CC_Parse( &p, qtrue );

		if ( !token[0] ) {
			break;
		}
		if ( !Q_stricmp( token, "slot" ) ) {
			token = CC_Parse( &p, qfalse );
			// skin in the hair slot is a head base that head tails hang from, which takes their markings
			part->place = !Q_stricmp( token, "head" ) ? CC_ON_HEAD
				: !Q_stricmp( token, "feat" ) || !Q_stricmp( token, "hair" ) ? CC_ON_FEAT : CC_ELSEWHERE;
			for ( size_t s = 0; s < ARRAY_LEN( ccSlotNames ); s++ ) {
				if ( !Q_stricmp( token, ccSlotNames[s] ) ) {
					part->colourSlot = s < CC_HAIR_SLOT ? (int)s : CC_HAIR_SLOT;	// brows and beards take the hair colour
				}
			}
		} else if ( !Q_stricmp( token, "g" ) && part->numGroups < CC_MAX_GROUPS ) {
			ccGroup_t *g = &part->groups[part->numGroups++];

			token = CC_Parse( &p, qfalse );
			g->kind = !Q_stricmp( token, "paint" ) ? CC_PAINT : !Q_stricmp( token, "hair" ) ? CC_HAIR
				: !Q_stricmp( token, "cap" ) ? CC_CAP : !Q_stricmp( token, "soft" ) ? CC_SOFT
				: !Q_stricmp( token, "skin" ) ? CC_SKIN : !Q_stricmp( token, "eye" ) ? CC_EYE
				: !Q_stricmp( token, "horn" ) ? CC_HORN : CC_PLAIN;
			Q_strncpyz( g->name, CC_Parse( &p, qfalse ), sizeof( g->name ) );
			Q_strlwr( g->name );
			g->mean = atof( CC_Parse( &p, qfalse ) );
			for ( int k = 0; k < CC_CHANNELS; k++ ) {
				token = CC_Parse( &p, qfalse );
				if ( token[0] && token[0] != '-' ) {
					g->hasDefault[k] = (qboolean)( sscanf( token, "%f,%f,%f", &g->def[k][0], &g->def[k][1], &g->def[k][2] ) == 3 );
				}
			}
		} else if ( !Q_stricmp( token, "s" ) ) {		// s <group> <set> <r> <g> <b>: a skin set's texture's average
			int gi = atoi( CC_Parse( &p, qfalse ) );
			int set = atoi( CC_Parse( &p, qfalse ) );

			if ( gi >= 0 && gi < part->numGroups && set >= 0 && set < CC_SKIN_SETS ) {
				for ( int c = 0; c < 3; c++ ) {
					part->groups[gi].setAvg[set][c] = atof( CC_Parse( &p, qfalse ) );
				}
				part->groups[gi].hasSet[set] = qtrue;
			}
		}
		CC_SkipLine( &p );
	}
	ri.FS_FreeFile( text );
	part->loaded = qtrue;
	return part;
}

/*
Palette index per code channel from a colour code, -1 where it names none.
*/
static void CC_ParseCode( const char *code, int chosen[CC_CODE_CHANNELS] ) {
	for ( int i = 0; i < CC_CODE_CHANNELS; i++ ) {
		chosen[i] = -1;
	}
	for ( size_t i = 0; code[i] && code[i + 1] && code[i + 2]; i += 3 ) {
		int channel = CC_Digit( code[i] );
		int hi = CC_Digit( code[i + 1] ), lo = CC_Digit( code[i + 2] );

		if ( channel >= 0 && channel < CC_CODE_CHANNELS && hi >= 0 && lo >= 0 ) {
			chosen[channel] = hi * 36 + lo;
		}
	}
}

/*
The colour code channel that colours channel k of a part's group, -1 for none.
*/
static int CC_ChannelOf( const ccPart_t *part, const ccGroup_t *group, int k ) {
	switch ( group->kind ) {
	case CC_HAIR: case CC_CAP: case CC_SOFT:	return k ? -1 : CC_HAIR_CHANNEL;
	case CC_SKIN:		// the tone; on a head or an own part (head tails) also a pattern and its colour
		if ( !k ) {
			return CC_SKIN_CHANNEL;
		}
		if ( k <= 2 ) {
			return part->place != CC_ELSEWHERE ? CC_MARK_CHANNEL + ( part->place == CC_ON_FEAT ? 2 : 0 ) + k - 1 : -1;
		}				// a head's makeup, freckles, scar and vitiligo
		return k < 3 + CC_COSMETICS && part->place == CC_ON_HEAD ? CC_COSMETIC_CHANNEL + k - 3 : -1;
	case CC_HORN:								return k ? -1 : CC_HORN_CHANNEL;
	case CC_EYE:								return k ? -1 : CC_EYE_CHANNEL;
	case CC_PAINT:
		return k < CC_CHANNELS && part->colourSlot >= 0 && part->colourSlot < CC_HAIR_SLOT ? part->colourSlot * CC_CHANNELS + k : -1;
	default:									return -1;
	}
}

/*
The four colours of a part's slot in a colour code, as name characters: two base 36 digits per
channel, "--" for the part's own. Returns whether any is chosen.
*/
static qboolean CC_Key( const ccPart_t *part, const ccGroup_t *group, const char *code, char key[2 * CC_KEYS + 1] ) {
	int			chosen[CC_CODE_CHANNELS];
	qboolean	any = qfalse;

	CC_ParseCode( code, chosen );
	for ( int k = 0; k < CC_KEYS; k++ ) {
		int channel = CC_ChannelOf( part, group, k );
		int c = channel < 0 ? -1 : chosen[channel];

		key[2 * k] = c < 0 ? '-' : "0123456789abcdefghijklmnopqrstuvwxyz"[c / 36];
		key[2 * k + 1] = c < 0 ? '-' : "0123456789abcdefghijklmnopqrstuvwxyz"[c % 36];
		any = (qboolean)( any || c >= 0 );
	}
	key[2 * CC_KEYS] = 0;
	return any;
}

/*
The colour code part of ui_cc_colors ("<code>/<ids>").
*/
static const char *CC_PreviewCode( void ) {
	static char	code[MAX_QPATH];
	const char	*slash;

	Q_strncpyz( code, ccPreviewCvar ? ccPreviewCvar->string : "", sizeof( code ) );
	slash = strchr( code, '/' );
	if ( slash ) {
		code[slash - code] = 0;
	}
	return code;
}

/*
The surface's shader under a colour skin; NULL to leave the surface as it is.
*/
static shader_t *CC_ResolveSurface( const skin_t *skin, const char *surfName ) {
	char		id[3], code[MAX_QPATH], name[MAX_QPATH];
	ccPart_t	*part;
	ccGroup_t	*group = NULL;
	int			gi = -1, best = 0;
	qboolean	preview;

	if ( strlen( surfName ) < 4 || surfName[2] != '_' ) {
		return NULL;
	}
	id[0] = surfName[0];
	id[1] = surfName[1];
	id[2] = 0;
	part = CC_Part( id );
	if ( !part ) {
		return NULL;
	}
	for ( int i = 0; i < part->numGroups; i++ ) {			// surfaces are "<id>_<group>_<n>", cut at 63
		int len = (int)strlen( part->groups[i].name );

		int rest = (int)strlen( surfName ) - 3;

		if ( len > best && !strncmp( surfName + 3, part->groups[i].name, len < rest ? len : rest ) ) {
			best = len;
			gi = i;
		}
	}
	if ( gi < 0 ) {
		return NULL;
	}
	group = &part->groups[gi];
	Com_sprintf( name, sizeof( name ), CC_PARTS "%s_%s", id, group->name );
	if ( group->kind == CC_PLAIN ) {
		return R_FindShader( name, lightmapsNone, stylesDefault, qtrue );
	}
	preview = (qboolean)!Q_stricmp( skin->name, CC_PREVIEW_SKIN );
	if ( preview ) {
		Com_sprintf( name, sizeof( name ), "cc/_%s%c", id, "0123456789abcdefghijklmnopqrstuvwxyz"[gi] );
	} else {
		char key[2 * CC_KEYS + 1];

		COM_StripExtension( skin->name + strlen( CC_SKINS ), code, sizeof( code ) );
		if ( !CC_Key( part, group, code, key ) ) {
			return R_FindShader( name, lightmapsNone, stylesDefault, qtrue );
		}
		Com_sprintf( name, sizeof( name ), "cc/%s%c_%s", id, "0123456789abcdefghijklmnopqrstuvwxyz"[gi], key );
	}
	return R_FindShader( name, lightmapsNone, stylesDefault, qtrue );
}

/*
The colours of a created character as a stock game module asks for them. Its cgame registers
models/players/<model>/model_<skin>.skin for every model; for a cc_ model whose skin is a colour
code that is the colour skin models/players/_cc/<code>.skin. (A game module that knows created
characters asks for that path itself.) "default", "red" and "blue" stay the joined model's own skin.
*/
qboolean R_CC_ColourSkinPath( const char *name, char *out, int outSize ) {
	static const char	prefix[] = "models/players/cc_";
	const char			*slash, *code;
	char				colours[MAX_QPATH];
	size_t				len;

	if ( Q_stricmpn( name, prefix, (int)strlen( prefix ) ) ) {
		return qfalse;
	}
	slash = strchr( name + strlen( prefix ), '/' );
	if ( !slash || Q_stricmpn( slash + 1, "model_", 6 ) ) {
		return qfalse;
	}
	code = slash + 7;
	len = strlen( code );
	if ( len <= 5 || len - 5 >= sizeof( colours ) || Q_stricmp( code + len - 5, ".skin" ) ) {
		return qfalse;
	}
	Q_strncpyz( colours, code, (int)( len - 5 + 1 ) );
	if ( !Q_stricmp( colours, "default" ) || !Q_stricmp( colours, "red" ) || !Q_stricmp( colours, "blue" ) ) {
		return qfalse;
	}
	Com_sprintf( out, outSize, CC_SKINS "%s.skin", colours );
	return qtrue;
}

qboolean R_CC_IsColourSkin( const char *name ) {
	return (qboolean)!Q_stricmpn( name, CC_SKINS, (int)strlen( CC_SKINS ) );
}

/*
A surface that a colour skin does not list yet: work out its shader and keep it in the skin.
*/
shader_t *R_CC_SkinShader( skin_t *skin, const char *surfName ) {
	shader_t *shader;

	R_SyncRenderThread();
	shader = CC_ResolveSurface( skin, surfName );
	if ( !shader ) {
		shader = tr.defaultShader;
	}
	if ( skin->numSurfaces < (int)ARRAY_LEN( skin->surfaces ) ) {
		skinSurface_t *surf = (skinSurface_t *)ri.Hunk_Alloc( sizeof( skinSurface_t ), h_low );

		Q_strncpyz( surf->name, surfName, sizeof( surf->name ) );
		surf->shader = shader;
		skin->surfaces[skin->numSurfaces++] = surf;
	}
	return shader;
}

/*
Splits a cc/ shader or image name: preview or not, the part, the group and the code's colours.
*/
static qboolean CC_ParseName( const char *name, ccPart_t **part, ccGroup_t **group, char id[3], qboolean *preview,
	int colours[CC_KEYS] ) {
	const char *p = name + 3;
	int gi;

	if ( Q_stricmpn( name, "cc/", 3 ) ) {
		return qfalse;
	}
	*preview = (qboolean)( *p == '_' );
	if ( *preview ) {
		p++;
	}
	// exactly "<id><group>" (preview) or "<id><group>_<4 x 2 colour digits or -->": nothing else,
	// such as the image loader's search for custom mipmaps ("..._mip1")
	if ( strlen( p ) != ( *preview ? 3u : 4u + 2 * CC_KEYS ) || ( !*preview && p[3] != '_' ) ) {
		return qfalse;
	}
	for ( const char *c = p + 4; !*preview && *c; c++ ) {
		if ( *c != '-' && CC_Digit( *c ) < 0 ) {
			return qfalse;
		}
	}
	id[0] = p[0];
	id[1] = p[1];
	id[2] = 0;
	gi = CC_Digit( p[2] );
	*part = CC_Part( id );
	if ( !*part || gi < 0 || gi >= ( *part )->numGroups ) {
		return qfalse;
	}
	*group = &( *part )->groups[gi];
	for ( int k = 0; k < CC_KEYS; k++ ) {
		colours[k] = -1;
	}
	if ( *preview ) {
		int chosen[CC_CODE_CHANNELS];

		CC_ParseCode( CC_PreviewCode(), chosen );
		for ( int k = 0; k < CC_KEYS; k++ ) {
			int channel = CC_ChannelOf( *part, *group, k );
			colours[k] = channel < 0 ? -1 : chosen[channel];
		}
	} else if ( p[3] == '_' ) {
		for ( int k = 0; k < CC_KEYS && p[4 + 2 * k] && p[5 + 2 * k]; k++ ) {
			int hi = CC_Digit( p[4 + 2 * k] ), lo = CC_Digit( p[5 + 2 * k] );
			colours[k] = hi < 0 || lo < 0 ? -1 : hi * 36 + lo;
		}
	}
	return qtrue;
}

/*
Shader text for a cc/ shader that no shader file defines.
*/
const char *R_CC_ShaderText( const char *name ) {
	static char	text[512];
	ccPart_t	*part;
	ccGroup_t	*group;
	char		id[3];
	qboolean	preview;
	int			colours[CC_KEYS];

	if ( !CC_ParseName( name, &part, &group, id, &preview, colours ) ) {
		return NULL;
	}
	if ( preview && ccNumPreview >= CC_MAX_PREVIEW ) {
		ri.Printf( PRINT_WARNING, "Character creator: too many preview images, %s keeps its colours\n", name );
	} else if ( preview ) {
		int i;
		for ( i = 0; i < ccNumPreview && Q_stricmp( ccPreview[i].name, name ); i++ ) {
		}
		if ( i == ccNumPreview ) {
			ccPreviewImage_t *e = &ccPreview[ccNumPreview++];

			Q_strncpyz( e->name, name, sizeof( e->name ) );
			Q_strncpyz( e->id, id, sizeof( e->id ) );
			e->group = (int)( group - part->groups );
			CC_Key( part, group, CC_PreviewCode(), e->key );		// what the image is about to be mixed with
		}
	}
	switch ( group->kind ) {
	case CC_HAIR:		// cards seen from both sides: cut out where dense, then the thin rest blended over
		Com_sprintf( text, sizeof( text ), "{\n\tcull disable\n\t{\n\t\tmap %s\n\t\talphaFunc GE128\n\t\tdepthWrite\n"
			"\t\trgbGen lightingDiffuse\n\t}\n\t{\n\t\tmap %s\n\t\tblendFunc GL_SRC_ALPHA GL_ONE_MINUS_SRC_ALPHA\n"
			"\t\trgbGen lightingDiffuse\n\t}\n}\n", name, name );
		break;
	case CC_CAP:		// the scalp under them, soft edged, drawn in front of the skin it lies on (Zero
						// Company offsets it: "Camera Offset", "Normal Offset"; without it the skin won
						// the depth test in patches and the hair looked bald there)
		Com_sprintf( text, sizeof( text ), "{\n\tcull disable\n\tpolygonOffset\n\t{\n\t\tmap %s\n"
			"\t\tblendFunc GL_SRC_ALPHA GL_ONE_MINUS_SRC_ALPHA\n\t\trgbGen lightingDiffuse\n\t}\n}\n", name );
		break;
	case CC_SOFT:		// eyebrows and facial hair: strands too thin to cut out
		Com_sprintf( text, sizeof( text ), "{\n\tcull disable\n\t{\n\t\tmap %s\n"
			"\t\tblendFunc GL_SRC_ALPHA GL_ONE_MINUS_SRC_ALPHA\n\t\trgbGen lightingDiffuse\n\t}\n}\n", name );
		break;
	default:
		Com_sprintf( text, sizeof( text ), "{\n\t{\n\t\tmap %s\n\t\trgbGen lightingDiffuse\n\t}\n}\n", name );
		break;
	}
	return text;
}

/*
One texel of a loaded image as linear RGB and alpha.
*/
static void CC_Texel( const byte *pic, pixelFormat_t format, int i, float rgb[3], float *alpha ) {
	const byte *t;

	switch ( format ) {
	case PXF_GRAY:
		rgb[0] = rgb[1] = rgb[2] = ccToLinear[pic[i]];
		*alpha = 1.0f;
		return;
	case PXF_RGB: case PXF_BGR:
		t = pic + i * 3;
		break;
	default:
		t = pic + i * 4;
		break;
	}
	if ( format == PXF_BGR || format == PXF_BGRA ) {
		rgb[0] = ccToLinear[t[2]]; rgb[1] = ccToLinear[t[1]]; rgb[2] = ccToLinear[t[0]];
	} else {
		rgb[0] = ccToLinear[t[0]]; rgb[1] = ccToLinear[t[1]]; rgb[2] = ccToLinear[t[2]];
	}
	*alpha = ( format == PXF_RGBA || format == PXF_BGRA ) ? t[3] / 255.0f : 1.0f;
}

/*
Mask channel k (0-3: R, G, B, A) of a texel, 0-1, not linearised: masks are data.
*/
static float CC_Mask( const byte *pic, pixelFormat_t format, int i, int k ) {
	switch ( format ) {
	case PXF_GRAY:	return k == 0 ? pic[i] / 255.0f : 0.0f;
	case PXF_RGB:	return k < 3 ? pic[i * 3 + k] / 255.0f : 0.0f;
	case PXF_BGR:	return k < 3 ? pic[i * 3 + 2 - k] / 255.0f : 0.0f;
	case PXF_BGRA:	return pic[i * 4 + ( k < 3 ? 2 - k : 3 )] / 255.0f;
	default:		return pic[i * 4 + k] / 255.0f;
	}
}

/*
An eyeball: the iris of eye colour <iris> laid into the middle of the sclera, with a soft edge.
*/
static void CC_LoadEye( int iris, byte **pic, int *width, int *height, pixelFormat_t *format ) {
	byte			*sclera = NULL, *ir = NULL;
	int				sw, sh, iw = 0, ih = 0;
	pixelFormat_t	sf, inf = PXF_RGBA;

	R_LoadImage( va( CC_PARTS "sclera_%i", iris ), &sclera, &sw, &sh, &sf );	// its own: some eyes are black
	if ( !sclera ) {
		R_LoadImage( CC_PARTS "eye_sclera", &sclera, &sw, &sh, &sf );
	}
	if ( !sclera ) {
		return;
	}
	R_LoadImage( va( CC_PARTS "iris_%i", iris ), &ir, &iw, &ih, &inf );
	byte	*out = (byte *)ri.Malloc( sw * sh * 4, TAG_IMAGE_T, qfalse );
	// an iris larger than the eye fills it, showing its middle
	float	own = iris >= 0 && iris < CC_PALETTE_SIZE ? ccIrisRadius[iris] : 0.0f;
	float	radius = ( own > 0.0f ? own : CC_IRIS_RADIUS ) * sw, cx = sw * 0.5f, cy = sh * 0.5f;

	for ( int y = 0; y < sh; y++ ) {
		for ( int x = 0; x < sw; x++ ) {
			int		i = y * sw + x;
			float	rgb[3], alpha, dx = x + 0.5f - cx, dy = y + 0.5f - cy;
			float	d = sqrtf( dx * dx + dy * dy );
			byte	*o = out + i * 4;

			CC_Texel( sclera, sf, i, rgb, &alpha );
			if ( ir && d < radius ) {
				float	irgb[3], ia, w = ( radius - d ) / ( radius * 0.08f );
				int		ix = (int)( ( dx / radius * 0.5f + 0.5f ) * iw ), iy = (int)( ( dy / radius * 0.5f + 0.5f ) * ih );

				ix = ix < 0 ? 0 : ix >= iw ? iw - 1 : ix;
				iy = iy < 0 ? 0 : iy >= ih ? ih - 1 : iy;
				CC_Texel( ir, inf, iy * iw + ix, irgb, &ia );
				w = w > 1 ? 1 : w;
				for ( int c = 0; c < 3; c++ ) {
					rgb[c] = rgb[c] * ( 1 - w ) + irgb[c] * w;
				}
			}
			for ( int c = 0; c < 3; c++ ) {
				o[c] = CC_SRGB( rgb[c] );
			}
			o[3] = 255;
		}
	}
	ri.Free( sclera );
	if ( ir ) {
		ri.Free( ir );
	}
	*pic = out;
	*width = sw;
	*height = sh;
	*format = PXF_RGBA;
}

/*
Skin in a tone: the texture of the skin set the tone tints (the palette says which), scaled so its
average colour becomes the tone. Without a tone, the part's first set as it is. Then a head's or an
own part's pattern (markings, tattoos: a mask, mark_<n>) in its colour. Horns are the same with a
horn colour instead of a tone.
*/
static void CC_LoadSkin( const char *id, const ccPart_t *part, const ccGroup_t *group, const int colours[CC_KEYS],
	byte **pic, int *width, int *height, pixelFormat_t *format ) {
	byte			*base = NULL, *mask = NULL;
	int				bw, bh, mw = 0, mh = 0;
	pixelFormat_t	bf, mf = PXF_RGBA;
	int				which = group->kind == CC_HORN ? CC_DETAILS : 2;
	int				tone = colours[0] >= 0 && colours[0] < CC_PALETTE_SIZE && ccPaletteValid[which][colours[0]] ? colours[0] : -1;
	int				set = which == 2 && tone >= 0 && ccToneSet[tone] >= 0 ? ccToneSet[tone] : 0;
	vec3_t			scale = { 1, 1, 1 }, ink = { 0.02f, 0.02f, 0.02f };

	if ( set >= CC_SKIN_SETS || !group->hasSet[set] ) {
		set = 0;
	}
	if ( tone >= 0 && group->hasSet[set] ) {
		for ( int c = 0; c < 3; c++ ) {
			scale[c] = ccPalette[which][tone][c] / ( group->setAvg[set][c] > 0.001f ? group->setAvg[set][c] : 0.001f );
		}
	}
	R_LoadImage( va( CC_PARTS "%s_%i_s%i", id, (int)( group - part->groups ), set ), &base, &bw, &bh, &bf );
	if ( !base ) {
		return;
	}
	if ( group->kind == CC_SKIN && colours[1] >= 0 ) {
		R_LoadImage( va( CC_PARTS "mark_%i", colours[1] ), &mask, &mw, &mh, &mf );
		if ( colours[2] >= 0 && colours[2] < CC_PALETTE_SIZE && ccPaletteValid[CC_DETAILS][colours[2]] ) {
			VectorCopy( ccPalette[CC_DETAILS][colours[2]], ink );
		}
	}
	// a head's makeup and facial details (cos_<layer>_<n>): eyeliner,
	// eyeshadow and lipstick in a makeup colour (their value: option * 36 + colour), then freckles darken,
	// scars and vitiligo lighten
	static const char	*layers = "lspfcv";
	byte				*cos[CC_COSMETICS] = { NULL };
	int					cw[CC_COSMETICS] = { 0 }, ch[CC_COSMETICS] = { 0 };
	pixelFormat_t		cf[CC_COSMETICS];
	vec3_t				paint[CC_COSMETICS];

	for ( int l = 0; group->kind == CC_SKIN && l < CC_COSMETICS; l++ ) {
		int v = colours[3 + l];

		if ( v < 0 ) {
			continue;
		}
		VectorSet( paint[l], 0.05f, 0.02f, 0.02f );
		if ( l < 3 ) {
			if ( ccPaletteValid[CC_MAKEUP][v % 36] ) {
				VectorCopy( ccPalette[CC_MAKEUP][v % 36], paint[l] );
			}
			v /= 36;
		}
		R_LoadImage( va( CC_PARTS "cos_%c_%i", layers[l], v ), &cos[l], &cw[l], &ch[l], &cf[l] );
	}
	byte *out = (byte *)ri.Malloc( bw * bh * 4, TAG_IMAGE_T, qfalse );
	for ( int i = 0; i < bw * bh; i++ ) {
		float	rgb[3], alpha, m = 0;
		byte	*o = out + i * 4;

		CC_Texel( base, bf, i, rgb, &alpha );
		if ( mask ) {				// the mask is in the same UV, maybe at another size: its alpha
			int mx = ( i % bw ) * mw / bw, my = ( i / bw ) * mh / bh;
			float mrgb[3];

			CC_Texel( mask, mf, my * mw + mx, mrgb, &m );
		}
		for ( int c = 0; c < 3; c++ ) {
			rgb[c] = rgb[c] * scale[c] * ( 1 - m ) + ink[c] * m;
		}
		for ( int l = 0; l < CC_COSMETICS; l++ ) {
			float	crgb[3], cm;
			int		cx, cy;

			if ( !cos[l] ) {
				continue;
			}
			cx = ( i % bw ) * cw[l] / bw;
			cy = ( i / bw ) * ch[l] / bh;
			CC_Texel( cos[l], cf[l], cy * cw[l] + cx, crgb, &cm );
			for ( int c = 0; c < 3; c++ ) {
				if ( l < 3 ) {						// makeup: its colour
					rgb[c] = rgb[c] * ( 1 - cm ) + paint[l][c] * cm;
				} else if ( l == 3 ) {				// freckles: browner, darker
					rgb[c] *= 1 - cm * ( c == 0 ? 0.45f : c == 1 ? 0.55f : 0.65f );
				} else if ( l == 4 ) {				// scar: paler, a little pink
					rgb[c] = rgb[c] * ( 1 - cm ) + ( rgb[c] * 1.8f + ( c ? 0.01f : 0.05f ) ) * cm;
				} else {							// vitiligo: depigmented patches
					rgb[c] = rgb[c] * ( 1 - cm ) + ( c == 0 ? 0.55f : c == 1 ? 0.42f : 0.38f ) * cm;
				}
			}
		}
		for ( int c = 0; c < 3; c++ ) {
			o[c] = CC_SRGB( rgb[c] );
		}
		o[3] = 255;
	}
	ri.Free( base );
	if ( mask ) {
		ri.Free( mask );
	}
	for ( int l = 0; l < CC_COSMETICS; l++ ) {
		if ( cos[l] ) {
			ri.Free( cos[l] );
		}
	}
	*pic = out;
	*width = bw;
	*height = bh;
	*format = PXF_RGBA;
}

/*
R_LoadImage for cc/ names: the base mixed with the colours. Leaves *pic NULL for anything else.
*/
void R_CC_LoadImage( const char *name, byte **pic, int *width, int *height, pixelFormat_t *format ) {
	ccPart_t		*part;
	ccGroup_t		*group;
	char			id[3];
	qboolean		preview;
	int				colours[CC_KEYS];
	byte			*base = NULL, *mask = NULL;
	int				bw, bh, mw = 0, mh = 0;
	pixelFormat_t	bf, mf = PXF_RGBA;
	vec3_t			use[CC_CHANNELS];
	qboolean		active[CC_CHANNELS];

	*pic = NULL;
	if ( !CC_ParseName( name, &part, &group, id, &preview, colours ) ) {
		return;
	}
	if ( !ccPaletteLoaded ) {
		CC_LoadPalette();
	}
	if ( group->kind == CC_EYE ) {
		CC_LoadEye( colours[0] >= 0 && colours[0] < CC_PALETTE_SIZE && ccPaletteValid[3][colours[0]] ? colours[0]
			: (int)group->mean, pic, width, height, format );
		return;
	}
	if ( group->kind == CC_SKIN || group->kind == CC_HORN ) {
		CC_LoadSkin( id, part, group, colours, pic, width, height, format );
		return;
	}
	R_LoadImage( va( CC_PARTS "%s_%i_b", id, (int)( group - part->groups ) ), &base, &bw, &bh, &bf );
	if ( !base ) {
		return;
	}
	if ( group->kind == CC_PAINT ) {
		R_LoadImage( va( CC_PARTS "%s_%i_k", id, (int)( group - part->groups ) ), &mask, &mw, &mh, &mf );
		if ( mask && ( mw != bw || mh != bh ) ) {
			ri.Free( mask );
			mask = NULL;
		}
	}
	for ( int k = 0; k < CC_CHANNELS; k++ ) {			// the chosen colour, else the part's own
		int which = group->kind == CC_PAINT ? 0 : 1;
		int c = colours[k];

		active[k] = group->hasDefault[k];
		VectorCopy( group->def[k], use[k] );
		if ( c >= 0 && c < CC_PALETTE_SIZE && ccPaletteValid[which][c] ) {
			VectorCopy( ccPalette[which][c], use[k] );
			active[k] = qtrue;
		}
	}
	byte *out = (byte *)ri.Malloc( bw * bh * 4, TAG_IMAGE_T, qfalse );
	for ( int i = 0; i < bw * bh; i++ ) {
		float	rgb[3], alpha;
		byte	*o = out + i * 4;

		CC_Texel( base, bf, i, rgb, &alpha );
		if ( group->kind == CC_PAINT ) {
			// linear: base * (1 - sum of masks) + sum of base * mask * 2 * colour
			float factor[3] = { 1, 1, 1 }, total = 0;

			for ( int k = 0; mask && k < CC_CHANNELS; k++ ) {
				float m = CC_Mask( mask, mf, i, k );

				if ( !active[k] || m <= 0 ) {
					continue;
				}
				total += m;
				for ( int c = 0; c < 3; c++ ) {
					factor[c] += m * 2.0f * use[k][c];
				}
			}
			total = total > 1 ? 1 : total;
			for ( int c = 0; c < 3; c++ ) {
				o[c] = CC_SRGB( rgb[c] * ( factor[c] - total ) );
			}
			o[3] = 255;
		} else if ( group->kind == CC_HAIR || group->kind == CC_SOFT ) {
			// the strand texture's grey, normalised and given contrast, times the hair colour
			float g = ( rgb[0] + rgb[1] + rgb[2] ) / 3.0f;
			float shade = powf( g / ( group->mean > 0.001f ? group->mean : 0.001f ), 1.5f );

			for ( int c = 0; c < 3; c++ ) {
				o[c] = CC_SRGB( shade * use[0][c] );
			}
			o[3] = (byte)( alpha * 255.0f + 0.5f );
		} else {						// the cap under the cards: the hair colour, shaded by its detail around its mean
			float shade = rgb[0] / ( group->mean > 0.001f ? group->mean : 0.001f );

			shade = shade < 0.6f ? 0.6f : shade > 1.4f ? 1.4f : shade;
			for ( int c = 0; c < 3; c++ ) {
				o[c] = CC_SRGB( use[0][c] * shade );
			}
			o[3] = (byte)( alpha * 255.0f + 0.5f );
		}
	}
	ri.Free( base );
	if ( mask ) {
		ri.Free( mask );
	}
	*pic = out;
	*width = bw;
	*height = bh;
	*format = PXF_RGBA;
}

/*
Every frame: when the creator changed its colours, mix again the images of the parts it shows whose
colours changed.
*/
void R_CC_CheckPreview( void ) {
	const char	*shown;

	if ( !ccPreviewCvar || ccPreviewCvar->modificationCount == ccPreviewModified ) {
		return;
	}
	ccPreviewModified = ccPreviewCvar->modificationCount;
	shown = strchr( ccPreviewCvar->string, '/' );
	shown = shown ? shown + 1 : "";
	for ( int i = 0; i < ccNumPreview; i++ ) {
		ccPreviewImage_t	*e = &ccPreview[i];
		ccPart_t			*part = CC_Part( e->id );
		char				key[2 * CC_KEYS + 1];
		qboolean			isShown = qfalse;
		byte				*pic;
		int					w, h;
		pixelFormat_t		f;

		for ( const char *p = shown; p[0] && p[1]; p += 2 ) {
			isShown = (qboolean)( isShown || ( p[0] == e->id[0] && p[1] == e->id[1] ) );
		}
		if ( !part || !isShown ) {
			continue;
		}
		if ( e->group < 0 || e->group >= part->numGroups ) {
			continue;
		}
		CC_Key( part, &part->groups[e->group], CC_PreviewCode(), key );
		if ( !strcmp( key, e->key ) ) {
			continue;
		}
		R_CC_LoadImage( e->name, &pic, &w, &h, &f );
		if ( pic ) {
			R_CC_ReuploadImage( e->name, pic, w, h );
			ri.Free( pic );
			Q_strncpyz( e->key, key, sizeof( e->key ) );
		}
	}
}

#else

void R_CC_Init( void ) {}
qboolean R_CC_IsColourSkin( const char *name ) { return qfalse; }
qboolean R_CC_ColourSkinPath( const char *name, char *out, int outSize ) { return qfalse; }
shader_t *R_CC_SkinShader( skin_t *skin, const char *surfName ) { return NULL; }
const char *R_CC_ShaderText( const char *name ) { return NULL; }
void R_CC_CheckPreview( void ) {}

#endif // !DEDICATED
