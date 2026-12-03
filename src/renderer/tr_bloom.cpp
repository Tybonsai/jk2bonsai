// tr_bloom.cpp -- HDR bloom for emissive surfaces (lightsabers), composited through UE's filmic curve
//
// Shader stages marked "bloomOnly" are skipped in the normal scene. After the scene is drawn, they
// are rendered into a 16-bit float buffer as HDR emission C with coverage A (premultiplied, depth
// tested against a copy of the scene depth). The buffer is blurred with a separable gaussian whose
// width is a fraction of the view height and everything is composited onto the scene in HDR:
//
//     out = scene + T( T^-1(scene) * (1 - A) + C + gain * blur(C) ) - T( T^-1(scene) )
//
// so an emissive surface drawn this way needs no colour of its own in the scene.
// T is a filmic tonemapper (ACES AP1 primaries, film slope 0.88, toe 0.55, shoulder 0.26, black
// clip 0, white clip 0.04). The bloom is added to the scene in HDR before the tonemapper, so a
// bright halo bleaches toward white
// instead of stacking saturated colour; pixels without bloom are left untouched. The bloomOnly
// textures hold sqrt( emission / r_bloomEmitScale ), decoded by a small shader while they are drawn
// (8-bit textures then keep their precision in the dim glow). JK2MV's overbright and gamma
// post-process are undone and redone around the tonemapper.
//
// Needs OpenGL 2.0 shaders and framebuffer objects (GL 3.0 or ARB/EXT_framebuffer_object). Without
// them r_bloom is forced to 0 and nothing changes.
//
// bloomField stages (the hot-core blade, cgame's cg_saberfield.c) are light sources computed from a
// distance rather than read from a texture. Their texture coordinates are the distance from the
// source's centre line in units of its radius; the stage turns that into a flat core with a short soft
// edge (core) or an exponential fall-off (glow), coloured by the vertex colour (a hue whose largest
// channel is the flicker). They are drawn with a max blend: every profile falls with the distance, so
// the most of the pieces at a pixel is the profile of the nearest piece, and a blade, its swing and
// their glow drawn as overlapping pieces add up to one shape with no seams. With such sources in the
// view the composite is a variant of its own: the light and its bloom (at the gain the stage asks for)
// are added to the scene before a filmic curve of their own (Hejl and Burgess-Dawson's published
// approximation, a stronger shoulder and a weaker toe than T: the white-hot core clips, the glow
// keeps its colour, and a dim glow adds little over a lit background), and the result is lerped to
// white by the core's coverage (alpha).

#include "tr_local.h"
#include <chrono>

void SetViewportAndScissor( void );
void RB_RenderDrawSurfList( drawSurf_t *drawSurfs, int numDrawSurfs );

cvar_t	*r_bloom;
cvar_t	*r_bloomSigma;
cvar_t	*r_bloomGain;
cvar_t	*r_bloomEmitScale;
cvar_t	*r_bloomDownsample;
cvar_t	*r_bloomDebug;
cvar_t	*r_bloomRect;
cvar_t	*r_bloomProfile;
cvar_t	*r_bloomBlit;
cvar_t	*r_sceneFbo;
cvar_t	*r_bloomInPlace;
cvar_t	*r_bloomField;

bool	g_bRenderBloomObjects = false;

#ifndef DEDICATED

// GL 2.0 / 3.0 entry points (loaded on first use)
static PFNGLCREATESHADERPROC				b_glCreateShader;
static PFNGLSHADERSOURCEPROC				b_glShaderSource;
static PFNGLCOMPILESHADERPROC				b_glCompileShader;
static PFNGLGETSHADERIVPROC					b_glGetShaderiv;
static PFNGLGETSHADERINFOLOGPROC			b_glGetShaderInfoLog;
static PFNGLDELETESHADERPROC				b_glDeleteShader;
static PFNGLCREATEPROGRAMPROC				b_glCreateProgram;
static PFNGLATTACHSHADERPROC				b_glAttachShader;
static PFNGLLINKPROGRAMPROC					b_glLinkProgram;
static PFNGLGETPROGRAMIVPROC				b_glGetProgramiv;
static PFNGLGETPROGRAMINFOLOGPROC			b_glGetProgramInfoLog;
static PFNGLDELETEPROGRAMPROC				b_glDeleteProgram;
static PFNGLUSEPROGRAMPROC					b_glUseProgram;
static PFNGLGETUNIFORMLOCATIONPROC			b_glGetUniformLocation;
static PFNGLUNIFORM1IPROC					b_glUniform1i;
static PFNGLUNIFORM1FPROC					b_glUniform1f;
static PFNGLUNIFORM2FPROC					b_glUniform2f;
static PFNGLUNIFORMMATRIX3FVPROC			b_glUniformMatrix3fv;
static PFNGLUNIFORM4FPROC					b_glUniform4f;
static PFNGLBLENDEQUATIONPROC				b_glBlendEquation;
static PFNGLGENFRAMEBUFFERSPROC				b_glGenFramebuffers;
static PFNGLBINDFRAMEBUFFERPROC				b_glBindFramebuffer;
static PFNGLFRAMEBUFFERTEXTURE2DPROC		b_glFramebufferTexture2D;
static PFNGLCHECKFRAMEBUFFERSTATUSPROC		b_glCheckFramebufferStatus;
static PFNGLDELETEFRAMEBUFFERSPROC			b_glDeleteFramebuffers;
static PFNGLACTIVETEXTUREPROC				b_glActiveTexture;

enum { BLOOM_UNTRIED, BLOOM_OK, BLOOM_FAILED };

typedef struct {
	int		state;				// BLOOM_*
	int		width, height;		// full size buffers (the window)
	int		smallW, smallH;		// blur buffers
	int		down;				// downsample factor they were made with
	GLuint	depthTex, emitTex, sceneTex, lutTex;
	GLuint	smallTex[2];
	GLuint	emitFbo, smallFbo[2];
	GLuint	emitSceneFbo, emitSceneDepth;	// emission buffer on the scene framebuffer's depth
	GLuint	progCompositeRect;	// composite reading the scene framebuffer in place
	GLuint	progDown, progBlur, progComposite, progShow, progDecode;
	GLuint	progField, progCompositeField, progCompositeRectField;	// bloomField sources (0: not available)
	int		frameUsed;			// last frame the pass ran (bloominfo)
	int		surfaces;			// bloom surfaces in the last pass
	int		rects, rectPixels;	// work rectangles of the last pass and their total area
	int		maxRects;			// most rectangles in one pass so far
	int		tilePixels;			// area the post passes covered in the last pass
	int		tileSize, tilesX, tilesY;
	byte	*tileMask;			// tiles within the glow's reach of a bloom triangle (last pass)
	qboolean depthStencil;		// depthTex matches the window's depth-stencil format
	int		blit;				// depth blit: 0 untried, 1 works, -1 copy instead
} bloomState_t;

static bloomState_t	bloom;

// Scene framebuffer (r_sceneFbo). With JK2MV's post-process gamma (r_gammamethod 2, the default)
// every frame is copied off the window into a texture for the gamma pass. Drawing the frame into a
// framebuffer object whose colour and depth are textures makes that copy unnecessary, and lets the
// bloom depth test against the scene's own depth and composite in place: it copies nothing either.
// The formats match the window's, so the image is the same. Not used with multisampling.
static struct {
	int			state;			// 0 untried, 1 usable, -1 not used
	int			width, height;
	GLuint		fbo, colorTex, depthTex;
	qboolean	depthStencil;
	qboolean	active;			// bound for the frame being drawn
} scene;

// The framebuffer the frame is being drawn into.
static GLuint SceneFbo( void ) {
	return scene.active ? scene.fbo : 0;
}

static PFNGLBLITFRAMEBUFFERPROC	b_glBlitFramebuffer;
static void ( APIENTRY *b_glTextureBarrier )( void );

// ---------------------------------------------------------------------------------------------
// the filmic tonemapper's constants

static const float FILM_SLOPE = 0.88f, FILM_TOE = 0.55f, FILM_SHOULDER = 0.26f, FILM_BLACK = 0.0f, FILM_WHITE = 0.04f;
// sRGB primaries -> ACES AP1, and back (row major)
static const float SRGB_2_AP1[9] = {
	0.61319f, 0.33951f, 0.04737f,
	0.07021f, 0.91634f, 0.01345f,
	0.02062f, 0.10957f, 0.86961f };
static float AP1_2_SRGB[9];

#define BLOOM_LUT_SIZE	1024
#define LUT_LOG_MIN		-8.0f
#define LUT_LOG_MAX		1.69897f	// log10(50): the inverse stops at 50, so saturated colours (which the
								// tonemapper only reaches at infinity) don't bleach to white under bloom
#define LUT_TONE_MAX	( 1.0f + FILM_WHITE )

static void FilmConstants( float *toeMatch, float *straightMatch, float *shoulderMatch ) {
	const float toeScale = 1.0f + FILM_BLACK - FILM_TOE;
	const float bt = ( 0.18f + FILM_BLACK ) / toeScale - 1.0f;
	*toeMatch = log10f( 0.18f ) - 0.5f * logf( ( 1.0f + bt ) / ( 1.0f - bt ) ) * ( toeScale / FILM_SLOPE );
	*straightMatch = ( 1.0f - FILM_TOE ) / FILM_SLOPE - *toeMatch;
	*shoulderMatch = FILM_SHOULDER / FILM_SLOPE - *straightMatch;
}

// UE FilmToneMap curve on log10 of one AP1 channel
static float FilmCurve( float logc ) {
	float toeMatch, straightMatch, shoulderMatch;
	FilmConstants( &toeMatch, &straightMatch, &shoulderMatch );
	const float toeScale = 1.0f + FILM_BLACK - FILM_TOE;
	const float shoulderScale = 1.0f + FILM_WHITE - FILM_SHOULDER;
	const float straight = FILM_SLOPE * ( logc + straightMatch );
	float toe = -FILM_BLACK + ( 2.0f * toeScale ) / ( 1.0f + expf( ( -2.0f * FILM_SLOPE / toeScale ) * ( logc - toeMatch ) ) );
	float shoulder = ( 1.0f + FILM_WHITE ) - ( 2.0f * shoulderScale ) / ( 1.0f + expf( ( 2.0f * FILM_SLOPE / shoulderScale ) * ( logc - shoulderMatch ) ) );
	toe = logc < toeMatch ? toe : straight;
	shoulder = logc > shoulderMatch ? shoulder : straight;
	float t = ( logc - toeMatch ) / ( shoulderMatch - toeMatch );
	t = t < 0.0f ? 0.0f : ( t > 1.0f ? 1.0f : t );
	if ( shoulderMatch < toeMatch )
		t = 1.0f - t;		// the default settings do this; without it the toe is crushed
	t = ( 3.0f - 2.0f * t ) * t * t;
	return toe + ( shoulder - toe ) * t;
}

static void Invert3( const float *m, float *o ) {
	const float det = m[0] * ( m[4] * m[8] - m[5] * m[7] ) - m[1] * ( m[3] * m[8] - m[5] * m[6] ) + m[2] * ( m[3] * m[7] - m[4] * m[6] );
	const float id = 1.0f / det;
	o[0] = ( m[4] * m[8] - m[5] * m[7] ) * id;	o[1] = ( m[2] * m[7] - m[1] * m[8] ) * id;	o[2] = ( m[1] * m[5] - m[2] * m[4] ) * id;
	o[3] = ( m[5] * m[6] - m[3] * m[8] ) * id;	o[4] = ( m[0] * m[8] - m[2] * m[6] ) * id;	o[5] = ( m[2] * m[3] - m[0] * m[5] ) * id;
	o[6] = ( m[3] * m[7] - m[4] * m[6] ) * id;	o[7] = ( m[1] * m[6] - m[0] * m[7] ) * id;	o[8] = ( m[0] * m[4] - m[1] * m[3] ) * id;
}

// ---------------------------------------------------------------------------------------------
// GLSL

static const char *vsBlur =
	"#version 120\n"
	"varying vec2 uv;\n"
	"varying vec4 bounds;\n"
	"void main() { uv = gl_MultiTexCoord0.xy; bounds = vec4( gl_MultiTexCoord1.xy, gl_MultiTexCoord2.xy ); gl_Position = gl_Vertex; }\n";

static const char *vsFullscreen =
	"#version 120\n"
	"varying vec2 uv;\n"
	"void main() { uv = gl_MultiTexCoord0.xy; gl_Position = gl_Vertex; }\n";

// 4 bilinear taps: a box filter over down x down source texels
static const char *fsDown =
	"#version 120\n"
	"uniform sampler2D src;\n"
	"uniform vec2 texel;\n"		// source texel size * (down / 4)
	"varying vec2 uv;\n"
	"void main() {\n"
	"	gl_FragColor = 0.25 * ( texture2D( src, uv + vec2( -texel.x, -texel.y ) ) + texture2D( src, uv + vec2( texel.x, -texel.y ) )\n"
	"	                      + texture2D( src, uv + vec2( -texel.x, texel.y ) ) + texture2D( src, uv + vec2( texel.x, texel.y ) ) );\n"
	"}\n";

// Separable gaussian out to 3 sigma. Taps i and i+1 are fetched together by one bilinear sample at
// their weighted offset (exact on a linearly filtered texture), which halves the fetches. Samples
// are clamped to the work rectangle, whose border lies past the glow's reach, so nothing outside it
// (left over from earlier frames) is read.
static const char *fsBlur =
	"#version 120\n"
	"uniform sampler2D src;\n"
	"uniform vec2 dir;\n"		// one texel along the blur direction
	"uniform float sigma;\n"	// in texels
	"varying vec4 bounds;\n"	// this work rectangle's edge texel centres: min.xy, max.xy
	"varying vec2 uv;\n"
	"vec4 tap( vec2 t ) { return texture2D( src, clamp( t, bounds.xy, bounds.zw ) ); }\n"
	"void main() {\n"
	"	vec4 sum = tap( uv );\n"
	"	float wsum = 1.0;\n"
	"	float r = ceil( 3.0 * sigma );\n"
	"	float k = -0.5 / ( sigma * sigma );\n"
	"	for ( int i = 1; i <= 96; i += 2 ) {\n"
	"		float fi = float( i );\n"
	"		if ( fi > r ) break;\n"
	"		float wa = exp( k * fi * fi );\n"
	"		float wb = fi + 1.0 > r ? 0.0 : exp( k * ( fi + 1.0 ) * ( fi + 1.0 ) );\n"
	"		float w = wa + wb;\n"
	"		float o = ( fi * wa + ( fi + 1.0 ) * wb ) / w;\n"
	"		sum += w * ( tap( uv + dir * o ) + tap( uv - dir * o ) );\n"
	"		wsum += 2.0 * w;\n"
	"	}\n"
	"	gl_FragColor = sum / wsum;\n"
	"}\n";

static const char *fsComposite =
	"#version 120\n"
	"uniform sampler2D scene;\n"
	"uniform sampler2D bloomTex;\n"
	"uniform sampler2D lut;\n"			// tone (0..1.04) -> log10 of the AP1 value
	"uniform sampler2D emit;\n"			// HDR emission C (rgb, premultiplied) and coverage A
	"uniform float scale;\n"			// bloom gain
	"uniform vec2 post;\n"				// JK2MV post-process: display = min( fb^(1/post.y) * post.x, 1 )
	"uniform vec2 bscale;\n"			// scene texcoords -> blur buffer texcoords
	"uniform mat3 s2a;\n"				// sRGB -> AP1
	"uniform mat3 a2s;\n"				// AP1 -> sRGB
	"uniform vec3 film;\n"				// toe match, straight match, shoulder match
	"varying vec2 uv;\n"
	"varying vec4 bounds;\n"			// this work rectangle's edge texel centres in the blur buffer
	"const vec3 Y = vec3( 0.2722287168, 0.6740817658, 0.0536895174 );\n"
	"const float slope = 0.88, toeScale = 0.45, shoulderScale = 0.78, toneMax = 1.04;\n"
	"vec3 toLinear( vec3 c ) { return mix( c / 12.92, pow( ( c + 0.055 ) / 1.055, vec3( 2.4 ) ), step( vec3( 0.04045 ), c ) ); }\n"
	"vec3 toSRGB( vec3 c ) { return mix( c * 12.92, 1.055 * pow( c, vec3( 1.0 / 2.4 ) ) - 0.055, step( vec3( 0.0031308 ), c ) ); }\n"
	"vec3 curve( vec3 lc ) {\n"
	"	vec3 straight = slope * ( lc + film.y );\n"
	"	vec3 toe = 2.0 * toeScale / ( 1.0 + exp( ( -2.0 * slope / toeScale ) * ( lc - film.x ) ) );\n"
	"	vec3 shoulder = 1.04 - 2.0 * shoulderScale / ( 1.0 + exp( ( 2.0 * slope / shoulderScale ) * ( lc - film.z ) ) );\n"
	"	toe = mix( straight, toe, step( lc, vec3( film.x ) ) );\n"
	"	shoulder = mix( straight, shoulder, step( vec3( film.z ), lc ) );\n"
	"	vec3 t = clamp( ( lc - film.x ) / ( film.z - film.x ), 0.0, 1.0 );\n"
	"	t = 1.0 - t;\n"						// shoulder match < toe match with the default film settings
	"	t = ( 3.0 - 2.0 * t ) * t * t;\n"
	"	return mix( toe, shoulder, t );\n"
	"}\n"
	"vec3 T( vec3 x ) {\n"
	"	vec3 ap1 = max( s2a * x, 0.0 );\n"
	"	ap1 = ( ap1 - dot( ap1, Y ) ) * 0.96 + dot( ap1, Y );\n"
	"	vec3 tone = curve( log( max( ap1, 1e-10 ) ) / log( 10.0 ) );\n"
	"	tone = ( tone - dot( tone, Y ) ) * 0.93 + dot( tone, Y );\n"
	"	return toSRGB( clamp( a2s * tone, 0.0, 1.0 ) );\n"
	"}\n"
	"float invCurve( float t ) { return texture2D( lut, vec2( clamp( t / toneMax, 0.0, 1.0 ), 0.5 ) ).r; }\n"
	"vec3 Tinv( vec3 d ) {\n"
	"	vec3 tone = s2a * toLinear( d );\n"
	"	tone = ( tone - 0.07 * dot( tone, Y ) ) / 0.93;\n"
	"	vec3 lc = vec3( invCurve( tone.r ), invCurve( tone.g ), invCurve( tone.b ) );\n"
	"	vec3 ap1 = pow( vec3( 10.0 ), lc );\n"
	"	ap1 = ( ap1 - 0.04 * dot( ap1, Y ) ) / 0.96;\n"
	"	return max( a2s * ap1, 0.0 );\n"
	"}\n"
	"void main() {\n"
	"	vec4 e = texture2D( emit, uv );\n"
	"	vec3 b = texture2D( bloomTex, clamp( uv * bscale, bounds.xy, bounds.zw ) ).rgb * scale;\n"
	"	if ( e.a < 0.002 && max( b.r, max( b.g, b.b ) ) < 1e-4 ) discard;\n"
	"	vec3 fb = texture2D( scene, uv ).rgb;\n"
	"	vec3 s = min( pow( fb, vec3( 1.0 / post.y ) ) * post.x, 1.0 );\n"
	"	vec3 h = Tinv( s );\n"
	"	vec3 d = clamp( s + T( h * ( 1.0 - e.a ) + e.rgb + b ) - T( h ), 0.0, 1.0 );\n"
	"	gl_FragColor = vec4( pow( d / post.x, vec3( post.y ) ), 1.0 );\n"
	"}\n";

// bloomOnly stages: decode sqrt( emission / scale ) to HDR emission, premultiplied by the vertex fade
static const char *vsDecode =
	"#version 120\n"
	"varying vec2 uv;\n"
	"varying vec4 col;\n"
	"void main() { uv = gl_MultiTexCoord0.xy; col = gl_Color; gl_Position = ftransform(); }\n";

static const char *fsDecode =
	"#version 120\n"
	"uniform sampler2D tex;\n"
	"uniform float emitScale;\n"
	"varying vec2 uv;\n"
	"varying vec4 col;\n"
	"void main() { vec4 t = texture2D( tex, uv ); gl_FragColor = vec4( t.rgb * t.rgb * emitScale * col.rgb, t.a * col.a ); }\n";

// bloomField stages: the light from a distance (uv, in radii). col: the hue with its largest channel at
// the flicker / shimmerMax, alpha the fade. A core is flat to 1 - edge radii and gone at 1; its strength
// eases from gain down to gain x fadeLevel as the fade goes to 0 (white-hot to coloured); alpha is its
// coverage, which the composite lerps to white. A glow is gain x exp( -(x - 1) / falloff ) outside 1;
// its alpha only marks the pixel as drawn. Weak channels are lifted to the colour floor. The light is
// written as it is: the field composite puts it through its own display curve. A distance that is not
// a number (a sliver of a piece, edge on) draws nothing.
static const char *fsField =
	"#version 120\n"
	"uniform vec4 field;\n"			// gain, shape (core: edge softness; glow: falloff), colour floor, fade level
	"uniform vec2 kind;\n"				// 1 core, 2 glow; shimmerMax
	"varying vec2 uv;\n"
	"varying vec4 col;\n"
	"void main() {\n"
	"	float top = max( col.r, max( col.g, col.b ) );\n"
	"	float x = length( uv );\n"
	"	if ( !( x < 1e6 ) || top < 1e-4 ) discard;\n"
	"	float w = col.a;\n"
	"	float level, cover;\n"
	"	if ( kind.x < 1.5 ) {\n"
	"		float p = 1.0 - smoothstep( 1.0 - field.y, 1.0, x );\n"
	"		level = p * w * pow( max( field.w, 1e-6 ), 1.0 - w );\n"
	"		cover = p * smoothstep( 0.4, 1.0, w );\n"
	"	} else {\n"
	"		level = exp( -max( x - 1.0, 0.0 ) / field.y ) * w;\n"
	"		cover = 0.0;\n"
	"	}\n"
	"	if ( !( level > 0.0 ) ) discard;\n"
	"	vec3 v = max( col.rgb / top, field.z ) * ( field.x * top * kind.y * level );\n"
	"	gl_FragColor = vec4( min( v, 60000.0 ), max( cover, 0.004 ) );\n"
	"}\n";

// r_bloomDebug: show a buffer (HDR, scaled) through the same tonemapper
static const char *fsShow =
	"#version 120\n"
	"uniform sampler2D src;\n"
	"uniform float scale;\n"
	"varying vec2 uv;\n"
	"void main() { vec3 c = texture2D( src, uv ).rgb * scale; gl_FragColor = vec4( c / ( 1.0 + c ), 1.0 ); }\n";

#define LOADGL( var, name ) \
	var = (decltype(var))WIN_GL_GetProcAddress( name ); \
	if ( !var ) var = (decltype(var))WIN_GL_GetProcAddress( name "EXT" ); \
	if ( !var ) var = (decltype(var))WIN_GL_GetProcAddress( name "ARB" ); \
	if ( !var ) { ri.Printf( PRINT_WARNING, "bloom: missing %s\n", name ); return qfalse; }

static qboolean LoadGL( void ) {
	LOADGL( b_glCreateShader, "glCreateShader" );
	LOADGL( b_glShaderSource, "glShaderSource" );
	LOADGL( b_glCompileShader, "glCompileShader" );
	LOADGL( b_glGetShaderiv, "glGetShaderiv" );
	LOADGL( b_glGetShaderInfoLog, "glGetShaderInfoLog" );
	LOADGL( b_glDeleteShader, "glDeleteShader" );
	LOADGL( b_glCreateProgram, "glCreateProgram" );
	LOADGL( b_glAttachShader, "glAttachShader" );
	LOADGL( b_glLinkProgram, "glLinkProgram" );
	LOADGL( b_glGetProgramiv, "glGetProgramiv" );
	LOADGL( b_glGetProgramInfoLog, "glGetProgramInfoLog" );
	LOADGL( b_glDeleteProgram, "glDeleteProgram" );
	LOADGL( b_glUseProgram, "glUseProgram" );
	LOADGL( b_glGetUniformLocation, "glGetUniformLocation" );
	LOADGL( b_glUniform1i, "glUniform1i" );
	LOADGL( b_glUniform1f, "glUniform1f" );
	LOADGL( b_glUniform2f, "glUniform2f" );
	LOADGL( b_glUniformMatrix3fv, "glUniformMatrix3fv" );
	LOADGL( b_glUniform4f, "glUniform4f" );
	LOADGL( b_glGenFramebuffers, "glGenFramebuffers" );
	LOADGL( b_glBindFramebuffer, "glBindFramebuffer" );
	LOADGL( b_glFramebufferTexture2D, "glFramebufferTexture2D" );
	LOADGL( b_glCheckFramebufferStatus, "glCheckFramebufferStatus" );
	LOADGL( b_glDeleteFramebuffers, "glDeleteFramebuffers" );
	LOADGL( b_glActiveTexture, "glActiveTexture" );
	return qtrue;
}

static GLuint CompileProgram( const char *name, const char *vs, const char *fs ) {
	GLuint shaders[2], prog;
	const char *src[2] = { vs, fs };
	const GLenum types[2] = { GL_VERTEX_SHADER, GL_FRAGMENT_SHADER };
	char log[2048];
	GLint ok;

	prog = b_glCreateProgram();
	for ( int i = 0; i < 2; i++ ) {
		shaders[i] = b_glCreateShader( types[i] );
		b_glShaderSource( shaders[i], 1, &src[i], NULL );
		b_glCompileShader( shaders[i] );
		b_glGetShaderiv( shaders[i], GL_COMPILE_STATUS, &ok );
		if ( !ok ) {
			b_glGetShaderInfoLog( shaders[i], sizeof( log ), NULL, log );
			ri.Printf( PRINT_WARNING, "bloom: %s %s shader failed:\n%s\n", name, i ? "fragment" : "vertex", log );
			return 0;
		}
		b_glAttachShader( prog, shaders[i] );
	}
	b_glLinkProgram( prog );
	b_glDeleteShader( shaders[0] );
	b_glDeleteShader( shaders[1] );
	b_glGetProgramiv( prog, GL_LINK_STATUS, &ok );
	if ( !ok ) {
		b_glGetProgramInfoLog( prog, sizeof( log ), NULL, log );
		ri.Printf( PRINT_WARNING, "bloom: %s link failed:\n%s\n", name, log );
		return 0;
	}
	return prog;
}

static GLuint MakeTexture( GLint internalFormat, int w, int h, GLenum format, GLenum type, GLint filter, const void *data ) {
	GLuint tex;
	qglGenTextures( 1, &tex );
	qglBindTexture( GL_TEXTURE_2D, tex );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
	qglTexImage2D( GL_TEXTURE_2D, 0, internalFormat, w, h, 0, format, type, data );
	return tex;
}

static GLuint MakeFbo( GLuint color, GLuint depth, qboolean depthStencil ) {
	GLuint fbo;
	b_glGenFramebuffers( 1, &fbo );
	b_glBindFramebuffer( GL_FRAMEBUFFER, fbo );
	b_glFramebufferTexture2D( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0 );
	if ( depth )
		b_glFramebufferTexture2D( GL_FRAMEBUFFER, depthStencil ? 0x821A /* GL_DEPTH_STENCIL_ATTACHMENT */ : GL_DEPTH_ATTACHMENT,
			GL_TEXTURE_2D, depth, 0 );
	const GLenum status = b_glCheckFramebufferStatus( GL_FRAMEBUFFER );
	b_glBindFramebuffer( GL_FRAMEBUFFER, SceneFbo() );
	if ( status != GL_FRAMEBUFFER_COMPLETE ) {
		ri.Printf( PRINT_WARNING, "bloom: framebuffer incomplete (0x%x)\n", status );
		return 0;
	}
	return fbo;
}

static void FreeBuffers( void ) {
	if ( bloom.emitFbo ) b_glDeleteFramebuffers( 1, &bloom.emitFbo );
	if ( bloom.emitSceneFbo ) b_glDeleteFramebuffers( 1, &bloom.emitSceneFbo );
	bloom.emitSceneFbo = bloom.emitSceneDepth = 0;
	if ( bloom.smallFbo[0] ) b_glDeleteFramebuffers( 2, bloom.smallFbo );
	GLuint texs[6] = { bloom.depthTex, bloom.emitTex, bloom.sceneTex, bloom.lutTex, bloom.smallTex[0], bloom.smallTex[1] };
	for ( int i = 0; i < 6; i++ )
		if ( texs[i] ) qglDeleteTextures( 1, &texs[i] );
	bloom.emitFbo = bloom.smallFbo[0] = bloom.smallFbo[1] = 0;
	bloom.depthTex = bloom.emitTex = bloom.sceneTex = bloom.lutTex = bloom.smallTex[0] = bloom.smallTex[1] = 0;
	bloom.width = bloom.height = 0;
	free( bloom.tileMask );
	bloom.tileMask = NULL;
}

static qboolean MakeBuffers( int w, int h, int down ) {
	FreeBuffers();
	bloom.width = w;
	bloom.height = h;
	bloom.down = down;
	bloom.smallW = ( w + down - 1 ) / down;
	bloom.smallH = ( h + down - 1 ) / down;

	// With the window's depth-stencil format the scene depth can be blitted rather than copied.
	bloom.depthStencil = qfalse;
	if ( glConfig.depthBits == 24 && glConfig.stencilBits == 8 ) {
		while ( qglGetError() != GL_NO_ERROR ) {}
		bloom.depthTex = MakeTexture( 0x88F0 /* GL_DEPTH24_STENCIL8 */, w, h, 0x84F9 /* GL_DEPTH_STENCIL */,
			0x84FA /* GL_UNSIGNED_INT_24_8 */, GL_NEAREST, NULL );
		if ( qglGetError() == GL_NO_ERROR )
			bloom.depthStencil = qtrue;
		else {
			qglDeleteTextures( 1, &bloom.depthTex );
			bloom.depthTex = 0;
		}
	}
	if ( !bloom.depthTex )
		bloom.depthTex = MakeTexture( GL_DEPTH_COMPONENT24, w, h, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, GL_NEAREST, NULL );
	bloom.tileSize = 8 * down;
	bloom.tilesX = ( w + bloom.tileSize - 1 ) / bloom.tileSize;
	bloom.tilesY = ( h + bloom.tileSize - 1 ) / bloom.tileSize;
	bloom.tileMask = (byte *)malloc( bloom.tilesX * bloom.tilesY );
	if ( !bloom.tileMask )
		return qfalse;
	bloom.emitTex = MakeTexture( GL_RGBA16F, w, h, GL_RGBA, GL_FLOAT, GL_LINEAR, NULL );
	bloom.sceneTex = MakeTexture( GL_RGBA8, w, h, GL_RGBA, GL_UNSIGNED_BYTE, GL_NEAREST, NULL );
	for ( int i = 0; i < 2; i++ )
		bloom.smallTex[i] = MakeTexture( GL_RGBA16F, bloom.smallW, bloom.smallH, GL_RGBA, GL_FLOAT, GL_LINEAR, NULL );

	// inverse film curve: tone -> log10(AP1)
	static float lut[BLOOM_LUT_SIZE * 4];
	{
		const int fine = 16384;
		int j = 0;
		float prevTone = FilmCurve( LUT_LOG_MIN ), prevLog = LUT_LOG_MIN;
		for ( int i = 0; i < BLOOM_LUT_SIZE; i++ ) {
			const float tone = LUT_TONE_MAX * i / ( BLOOM_LUT_SIZE - 1 );
			float lc = LUT_LOG_MAX;
			for ( ; j <= fine; j++ ) {
				const float l = LUT_LOG_MIN + ( LUT_LOG_MAX - LUT_LOG_MIN ) * j / fine;
				const float t = FilmCurve( l );
				if ( t >= tone ) {
					const float f = t > prevTone ? ( tone - prevTone ) / ( t - prevTone ) : 0.0f;
					lc = prevLog + f * ( l - prevLog );
					break;
				}
				prevTone = t;
				prevLog = l;
			}
			if ( tone <= FilmCurve( LUT_LOG_MIN ) )
				lc = LUT_LOG_MIN;
			lut[i * 4 + 0] = lut[i * 4 + 1] = lut[i * 4 + 2] = lc;
			lut[i * 4 + 3] = 1.0f;
		}
	}
	bloom.lutTex = MakeTexture( GL_RGBA32F, BLOOM_LUT_SIZE, 1, GL_RGBA, GL_FLOAT, GL_LINEAR, lut );

	bloom.emitFbo = MakeFbo( bloom.emitTex, bloom.depthTex, bloom.depthStencil );
	bloom.smallFbo[0] = MakeFbo( bloom.smallTex[0], 0, qfalse );
	bloom.smallFbo[1] = MakeFbo( bloom.smallTex[1], 0, qfalse );
	qglBindTexture( GL_TEXTURE_2D, 0 );
	qglClearColor( 0.0f, 0.0f, 0.0f, 0.0f );
	qglDisable( GL_SCISSOR_TEST );
	for ( int i = 0; i < 2; i++ ) {
		if ( bloom.smallFbo[i] ) {
			b_glBindFramebuffer( GL_FRAMEBUFFER, bloom.smallFbo[i] );
			qglClear( GL_COLOR_BUFFER_BIT );
		}
	}
	b_glBindFramebuffer( GL_FRAMEBUFFER, SceneFbo() );
	qglEnable( GL_SCISSOR_TEST );
	glState.currenttextures[glState.currenttmu] = 0;

	if ( !bloom.emitFbo || !bloom.smallFbo[0] || !bloom.smallFbo[1] || qglGetError() != GL_NO_ERROR ) {
		ri.Printf( PRINT_WARNING, "bloom: could not create buffers\n" );
		return qfalse;
	}
	return qtrue;
}

static void FreeSceneFbo( void ) {
	if ( scene.fbo ) b_glDeleteFramebuffers( 1, &scene.fbo );
	if ( scene.colorTex ) qglDeleteTextures( 1, &scene.colorTex );
	if ( scene.depthTex ) qglDeleteTextures( 1, &scene.depthTex );
	scene.fbo = scene.colorTex = scene.depthTex = 0;
	scene.width = scene.height = 0;
}

static qboolean MakeSceneFbo( int w, int h ) {
	FreeSceneFbo();
	GLint alphaBits = 0, samples = 0;
	b_glBindFramebuffer( GL_FRAMEBUFFER, 0 );
	qglGetIntegerv( GL_ALPHA_BITS, &alphaBits );
	qglGetIntegerv( 0x80A9 /* GL_SAMPLES */, &samples );
	if ( samples > 0 || glConfig.colorBits < 24 || glConfig.depthBits != 24 ) {
		ri.Printf( PRINT_DEVELOPER, "scene framebuffer not used (window: %d samples, %d colour and %d depth bits)\n",
			samples, glConfig.colorBits, glConfig.depthBits );
		return qfalse;
	}
	while ( qglGetError() != GL_NO_ERROR ) {}
	qglGenTextures( 1, &scene.colorTex );
	qglBindTexture( GL_TEXTURE_RECTANGLE_ARB, scene.colorTex );
	qglTexParameteri( GL_TEXTURE_RECTANGLE_ARB, GL_TEXTURE_MIN_FILTER, GL_NEAREST );
	qglTexParameteri( GL_TEXTURE_RECTANGLE_ARB, GL_TEXTURE_MAG_FILTER, GL_NEAREST );
	qglTexImage2D( GL_TEXTURE_RECTANGLE_ARB, 0, alphaBits > 0 ? GL_RGBA8 : GL_RGB8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL );
	qglBindTexture( GL_TEXTURE_RECTANGLE_ARB, 0 );
	scene.depthStencil = (qboolean)( glConfig.stencilBits == 8 );
	scene.depthTex = scene.depthStencil
		? MakeTexture( 0x88F0 /* GL_DEPTH24_STENCIL8 */, w, h, 0x84F9 /* GL_DEPTH_STENCIL */, 0x84FA /* GL_UNSIGNED_INT_24_8 */, GL_NEAREST, NULL )
		: MakeTexture( GL_DEPTH_COMPONENT24, w, h, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, GL_NEAREST, NULL );
	qglBindTexture( GL_TEXTURE_2D, 0 );
	glState.currenttextures[glState.currenttmu] = 0;
	b_glGenFramebuffers( 1, &scene.fbo );
	b_glBindFramebuffer( GL_FRAMEBUFFER, scene.fbo );
	b_glFramebufferTexture2D( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_RECTANGLE_ARB, scene.colorTex, 0 );
	b_glFramebufferTexture2D( GL_FRAMEBUFFER, scene.depthStencil ? 0x821A /* GL_DEPTH_STENCIL_ATTACHMENT */ : GL_DEPTH_ATTACHMENT,
		GL_TEXTURE_2D, scene.depthTex, 0 );
	const GLenum status = b_glCheckFramebufferStatus( GL_FRAMEBUFFER );
	b_glBindFramebuffer( GL_FRAMEBUFFER, 0 );
	if ( status != GL_FRAMEBUFFER_COMPLETE || qglGetError() != GL_NO_ERROR ) {
		ri.Printf( PRINT_WARNING, "scene framebuffer unavailable (0x%x): drawing to the window\n", status );
		FreeSceneFbo();
		return qfalse;
	}
	scene.width = w;
	scene.height = h;
	return qtrue;
}

// Start of a frame (RB_DrawBuffer, after the window's draw buffer is set): draw it into the scene
// framebuffer when that is in use.
void R_SceneFboBegin( void ) {
	scene.active = qfalse;
	if ( scene.state < 0 || !r_sceneFbo->integer || r_gammamethod->integer != GAMMA_POSTPROCESSING )
		return;
	if ( !scene.state )
		scene.state = ( qglActiveTextureARB && LoadGL() ) ? 1 : -1;
	if ( scene.state > 0 && ( scene.width != glConfig.vidWidth || scene.height != glConfig.vidHeight ) ) {
		if ( !MakeSceneFbo( glConfig.vidWidth, glConfig.vidHeight ) )
			scene.state = -1;
		else
			ri.Printf( PRINT_DEVELOPER, "drawing frames into a %dx%d framebuffer object\n", scene.width, scene.height );
	}
	if ( scene.state < 0 )
		return;
	b_glBindFramebuffer( GL_FRAMEBUFFER, scene.fbo );
	scene.active = qtrue;
}

// End of a frame's drawing (the gamma pass): back to the window. Returns the rectangle texture the
// frame was drawn into, or 0 if it was drawn into the window.
GLuint R_SceneFboFinish( void ) {
	if ( !scene.active )
		return 0;
	b_glBindFramebuffer( GL_FRAMEBUFFER, 0 );
	scene.active = qfalse;
	return scene.colorTex;
}

// Replaces the first `from` in buf with `to`.
static void StrReplace( char *buf, size_t size, const char *from, const char *to ) {
	char *at = strstr( buf, from );
	if ( !at )
		return;
	const size_t fl = strlen( from ), tl = strlen( to ), rest = strlen( at + fl );
	if ( ( at - buf ) + tl + rest + 1 > size )
		return;
	memmove( at + tl, at + fl, rest + 1 );
	memcpy( at, to, tl );
}

static qboolean BloomInit( void ) {
	if ( !qglActiveTextureARB || !LoadGL() )
		return qfalse;
	bloom.progDown = CompileProgram( "downsample", vsFullscreen, fsDown );
	bloom.progBlur = CompileProgram( "blur", vsBlur, fsBlur );
	bloom.progComposite = CompileProgram( "composite", vsBlur, fsComposite );
	{
		// the same, reading the scene framebuffer (a rectangle texture) at the pixel being written
		static char fsCompositeRect[16384];
		Q_strncpyz( fsCompositeRect, fsComposite, sizeof( fsCompositeRect ) );
		StrReplace( fsCompositeRect, sizeof( fsCompositeRect ), "#version 120\n", "#version 120\n#extension GL_ARB_texture_rectangle : enable\n" );
		StrReplace( fsCompositeRect, sizeof( fsCompositeRect ), "uniform sampler2D scene;", "uniform sampler2DRect scene;" );
		StrReplace( fsCompositeRect, sizeof( fsCompositeRect ), "texture2D( scene, uv )", "texture2DRect( scene, gl_FragCoord.xy )" );
		b_glTextureBarrier = ( void ( APIENTRY * )( void ) )WIN_GL_GetProcAddress( "glTextureBarrier" );
		if ( !b_glTextureBarrier )
			b_glTextureBarrier = ( void ( APIENTRY * )( void ) )WIN_GL_GetProcAddress( "glTextureBarrierNV" );
		bloom.progCompositeRect = b_glTextureBarrier ? CompileProgram( "composite (in place)", vsBlur, fsCompositeRect ) : 0;
	}
	bloom.progShow = CompileProgram( "debug", vsFullscreen, fsShow );
	bloom.progDecode = CompileProgram( "decode", vsDecode, fsDecode );
	if ( !bloom.progDown || !bloom.progBlur || !bloom.progComposite || !bloom.progShow || !bloom.progDecode )
		return qfalse;
	{
		// bloomField sources (optional: without them r_bloomField is 0 and the game draws another blade).
		// Their composite leaves the scene under the core and lerps to white by the core's coverage,
		// past the 0.004 every drawn pixel has.
		static const char *white = "	d = mix( d, vec3( 1.0 ), clamp( ( e.a - 0.004 ) / 0.996, 0.0, 1.0 ) );\n"
			"	gl_FragColor = vec4( pow( d / post.x, vec3( post.y ) ), 1.0 );\n";
		static const char *curve =
			"vec3 F( vec3 c ) { vec3 x = max( c - 0.004, 0.0 ); return ( x * ( 6.2 * x + 0.5 ) ) / ( x * ( 6.2 * x + 1.7 ) + 0.06 ); }\n"
			"vec3 Finv( vec3 y ) {\n"
			"	y = clamp( y, 0.0, 0.995 );\n"
			"	vec3 a = 6.2 * ( y - 1.0 ), b = 1.7 * y - 0.5, c = 0.06 * y;\n"
			"	return ( -b - sqrt( max( b * b - 4.0 * a * c, 0.0 ) ) ) / ( 2.0 * a ) + 0.004;\n"
			"}\n"
			"void main() {\n";
		static char fsCompositeField[16384], fsCompositeRectField[16384];
		Q_strncpyz( fsCompositeField, fsComposite, sizeof( fsCompositeField ) );
		StrReplace( fsCompositeField, sizeof( fsCompositeField ), "void main() {\n", curve );
		StrReplace( fsCompositeField, sizeof( fsCompositeField ), "	vec3 h = Tinv( s );\n", "	vec3 h = Finv( s );\n" );
		StrReplace( fsCompositeField, sizeof( fsCompositeField ), "T( h * ( 1.0 - e.a ) + e.rgb + b ) - T( h )", "F( h + e.rgb + b ) - F( h )" );
		StrReplace( fsCompositeField, sizeof( fsCompositeField ), "	gl_FragColor = vec4( pow( d / post.x, vec3( post.y ) ), 1.0 );\n", white );
		Q_strncpyz( fsCompositeRectField, fsCompositeField, sizeof( fsCompositeRectField ) );
		StrReplace( fsCompositeRectField, sizeof( fsCompositeRectField ), "#version 120\n", "#version 120\n#extension GL_ARB_texture_rectangle : enable\n" );
		StrReplace( fsCompositeRectField, sizeof( fsCompositeRectField ), "uniform sampler2D scene;", "uniform sampler2DRect scene;" );
		StrReplace( fsCompositeRectField, sizeof( fsCompositeRectField ), "texture2D( scene, uv )", "texture2DRect( scene, gl_FragCoord.xy )" );
		b_glBlendEquation = (PFNGLBLENDEQUATIONPROC)WIN_GL_GetProcAddress( "glBlendEquation" );
		if ( !b_glBlendEquation )
			b_glBlendEquation = (PFNGLBLENDEQUATIONPROC)WIN_GL_GetProcAddress( "glBlendEquationEXT" );
		if ( b_glBlendEquation ) {
			bloom.progField = CompileProgram( "field", vsDecode, fsField );
			bloom.progCompositeField = CompileProgram( "composite (field)", vsBlur, fsCompositeField );
			bloom.progCompositeRectField = b_glTextureBarrier ? CompileProgram( "composite (field, in place)", vsBlur, fsCompositeRectField ) : 0;
		}
		if ( !bloom.progField || !bloom.progCompositeField ) {
			ri.Printf( PRINT_WARNING, "bloom: no light sources computed from a distance (bloomField)\n" );
			ri.Cvar_Set( "r_bloomField", "0" );
		}
	}
	Invert3( SRGB_2_AP1, AP1_2_SRGB );
	ri.Printf( PRINT_ALL, "HDR bloom initialised (r_bloom %d)\n", r_bloom->integer );
	return qtrue;
}

void R_BloomRegisterCvars( void ) {
	r_bloom = ri.Cvar_Get( "r_bloom", "1", CVAR_ARCHIVE | CVAR_GLOBAL );
	r_bloomSigma = ri.Cvar_Get( "r_bloomSigma", "0.011", CVAR_ARCHIVE | CVAR_GLOBAL );	// blur radius, fraction of view height
	r_bloomGain = ri.Cvar_Get( "r_bloomGain", "0.75", CVAR_ARCHIVE | CVAR_GLOBAL );
	r_bloomEmitScale = ri.Cvar_Get( "r_bloomEmitScale", "64", CVAR_ARCHIVE | CVAR_GLOBAL );	// bloomOnly textures hold sqrt( emission / this )
	r_bloomDownsample = ri.Cvar_Get( "r_bloomDownsample", "2", CVAR_ARCHIVE | CVAR_GLOBAL );
	r_bloomDebug = ri.Cvar_Get( "r_bloomDebug", "0", CVAR_TEMP );
	r_bloomRect = ri.Cvar_Get( "r_bloomRect", "1", CVAR_TEMP );		// 0: every pass covers the whole view, 2: rectangles without tiles (for testing)
	r_bloomProfile = ri.Cvar_Get( "r_bloomProfile", "0", CVAR_TEMP );	// time each stage on the GPU (bloominfo prints it)
	r_bloomBlit = ri.Cvar_Get( "r_bloomBlit", "1", CVAR_TEMP );		// 0: copy the scene depth instead of blitting it (for testing)
	r_sceneFbo = ri.Cvar_Get( "r_sceneFbo", "1", CVAR_ARCHIVE | CVAR_GLOBAL | CVAR_LATCH );	// draw frames into a framebuffer object (with r_gammamethod 2)
	r_bloomInPlace = ri.Cvar_Get( "r_bloomInPlace", "0", CVAR_TEMP );	// 1: composite reads the scene framebuffer in place instead of a copy
	// tells the game module that bloomField stages are drawn (0 once the bloom pass finds it cannot)
	r_bloomField = ri.Cvar_Get( "r_bloomField", "1", CVAR_ROM );
	ri.Cvar_Set( "r_bloomField", "1" );
}

static void ProfShutdown( void );

void R_BloomShutdown( void ) {
	if ( bloom.state == BLOOM_OK ) {
		FreeBuffers();
		if ( bloom.progDown ) b_glDeleteProgram( bloom.progDown );
		if ( bloom.progBlur ) b_glDeleteProgram( bloom.progBlur );
		if ( bloom.progComposite ) b_glDeleteProgram( bloom.progComposite );
		if ( bloom.progCompositeRect ) b_glDeleteProgram( bloom.progCompositeRect );
		if ( bloom.progShow ) b_glDeleteProgram( bloom.progShow );
		if ( bloom.progDecode ) b_glDeleteProgram( bloom.progDecode );
		if ( bloom.progField ) b_glDeleteProgram( bloom.progField );
		if ( bloom.progCompositeField ) b_glDeleteProgram( bloom.progCompositeField );
		if ( bloom.progCompositeRectField ) b_glDeleteProgram( bloom.progCompositeRectField );
	}
	ProfShutdown();
	if ( scene.state > 0 )
		FreeSceneFbo();
	memset( &scene, 0, sizeof( scene ) );
	memset( &bloom, 0, sizeof( bloom ) );	// the GL context may be going away: start fresh next time
}

// r_bloomProfile: GPU timestamps between the stages of the pass, read back a few frames later so
// nothing waits on the GPU. Averages are printed by bloominfo.
#define PROF_STAGES		6		// copy depth, copy colour, emission, downsample, blur, composite
#define PROF_FRAMES		4
#ifndef GL_TIMESTAMP
#define GL_TIMESTAMP				0x8E28
#endif
#ifndef GL_QUERY_RESULT
#define GL_QUERY_RESULT				0x8866
#define GL_QUERY_RESULT_AVAILABLE	0x8867
#endif
typedef unsigned long long profTime_t;
static const char *profNames[PROF_STAGES] = { "copy depth", "copy colour", "emission", "downsample", "blur", "composite" };
static struct {
	qboolean	tried, ok;
	void		( APIENTRY *genQueries )( GLsizei, GLuint * );
	void		( APIENTRY *deleteQueries )( GLsizei, const GLuint * );
	void		( APIENTRY *queryCounter )( GLuint, GLenum );
	void		( APIENTRY *getQueryObjectiv )( GLuint, GLenum, GLint * );
	void		( APIENTRY *getQueryObjectui64v )( GLuint, GLenum, profTime_t * );
	GLuint		q[PROF_FRAMES][PROF_STAGES + 1];
	qboolean	pending[PROF_FRAMES];
	int			cur, mark;
	double		sum[PROF_STAGES];
	double		cpuSum;			// CPU time issuing the pass, microseconds
	int			cpuSamples;
	std::chrono::high_resolution_clock::time_point cpuStart;
	int			samples;
} prof;

static qboolean ProfStart( void ) {
	if ( !r_bloomProfile->integer )
		return qfalse;
	if ( !prof.tried ) {
		prof.tried = qtrue;
		prof.genQueries = ( void ( APIENTRY * )( GLsizei, GLuint * ) )WIN_GL_GetProcAddress( "glGenQueries" );
		prof.deleteQueries = ( void ( APIENTRY * )( GLsizei, const GLuint * ) )WIN_GL_GetProcAddress( "glDeleteQueries" );
		prof.queryCounter = ( void ( APIENTRY * )( GLuint, GLenum ) )WIN_GL_GetProcAddress( "glQueryCounter" );
		prof.getQueryObjectiv = ( void ( APIENTRY * )( GLuint, GLenum, GLint * ) )WIN_GL_GetProcAddress( "glGetQueryObjectiv" );
		prof.getQueryObjectui64v = ( void ( APIENTRY * )( GLuint, GLenum, profTime_t * ) )WIN_GL_GetProcAddress( "glGetQueryObjectui64v" );
		prof.ok = (qboolean)( prof.genQueries && prof.deleteQueries && prof.queryCounter && prof.getQueryObjectiv && prof.getQueryObjectui64v );
		if ( prof.ok )
			prof.genQueries( PROF_FRAMES * ( PROF_STAGES + 1 ), &prof.q[0][0] );
		else
			ri.Printf( PRINT_WARNING, "r_bloomProfile: no GL timer queries\n" );
	}
	if ( !prof.ok )
		return qfalse;
	// collect the oldest frame's timings if the GPU has finished them
	const int f = prof.cur;
	if ( prof.pending[f] ) {
		GLint avail = 0;
		prof.getQueryObjectiv( prof.q[f][PROF_STAGES], GL_QUERY_RESULT_AVAILABLE, &avail );
		if ( !avail )
			return qfalse;		// skip profiling this frame rather than wait
		profTime_t t[PROF_STAGES + 1];
		for ( int i = 0; i <= PROF_STAGES; i++ )
			prof.getQueryObjectui64v( prof.q[f][i], GL_QUERY_RESULT, &t[i] );
		for ( int i = 0; i < PROF_STAGES; i++ )
			prof.sum[i] += (double)( t[i + 1] - t[i] ) * 1e-3;	// microseconds
		prof.samples++;
		prof.pending[f] = qfalse;
	}
	prof.mark = 0;
	prof.queryCounter( prof.q[f][prof.mark++], GL_TIMESTAMP );
	prof.cpuStart = std::chrono::high_resolution_clock::now();
	return qtrue;
}

static void ProfMark( qboolean on ) {
	if ( on )
		prof.queryCounter( prof.q[prof.cur][prof.mark++], GL_TIMESTAMP );
}

static void ProfEnd( qboolean on ) {
	if ( !on )
		return;
	while ( prof.mark <= PROF_STAGES )		// stages that did not run (no blur) take no time
		prof.queryCounter( prof.q[prof.cur][prof.mark++], GL_TIMESTAMP );
	prof.cpuSum += std::chrono::duration<double, std::micro>( std::chrono::high_resolution_clock::now() - prof.cpuStart ).count();
	prof.cpuSamples++;
	prof.pending[prof.cur] = qtrue;
	prof.cur = ( prof.cur + 1 ) % PROF_FRAMES;
}

static void ProfShutdown( void ) {
	if ( prof.ok )
		prof.deleteQueries( PROF_FRAMES * ( PROF_STAGES + 1 ), &prof.q[0][0] );
	memset( &prof, 0, sizeof( prof ) );
}

void R_BloomInfo_f( void ) {
	static const char *states[] = { "not tried yet", "ready", "unavailable" };
	ri.Printf( PRINT_ALL, "HDR bloom: %s, r_bloom %d\n", states[bloom.state], r_bloom->integer );
	ri.Printf( PRINT_ALL, "  scene framebuffer: %s; in-place composite %s\n",
		scene.state > 0 ? va( "%dx%d", scene.width, scene.height ) : ( scene.state < 0 ? "not used" : "not tried yet" ),
		bloom.progCompositeRect ? "available" : "unavailable" );
	if ( bloom.state == BLOOM_OK && bloom.width )
		ri.Printf( PRINT_ALL, "  buffers %dx%d, blur %dx%d, sigma %.1f px, last pass frame %d: %d surfaces in %d rectangles (at most %d so far), %.1f%% of the screen, %.1f%% in tiles; depth %s\n",
			bloom.width, bloom.height, bloom.smallW, bloom.smallH, r_bloomSigma->value * bloom.height, bloom.frameUsed, bloom.surfaces, bloom.rects, bloom.maxRects, 100.0f * bloom.rectPixels / ( bloom.width * bloom.height ),
			100.0f * bloom.tilePixels / ( bloom.width * bloom.height ), bloom.blit > 0 ? "blitted" : "copied" );
	if ( prof.samples ) {
		double total = 0.0;
		ri.Printf( PRINT_ALL, "  GPU time per pass, average of %d (r_bloomProfile):\n", prof.samples );
		for ( int i = 0; i < PROF_STAGES; i++ ) {
			ri.Printf( PRINT_ALL, "    %-11s %7.1f us\n", profNames[i], prof.sum[i] / prof.samples );
			total += prof.sum[i] / prof.samples;
		}
		ri.Printf( PRINT_ALL, "    %-11s %7.1f us\n", "total", total );
		if ( prof.cpuSamples )
			ri.Printf( PRINT_ALL, "    %-11s %7.1f us (CPU time issuing the pass)\n", "cpu", prof.cpuSum / prof.cpuSamples );
		if ( ri.Cmd_Argc() > 1 && !Q_stricmp( ri.Cmd_Argv( 1 ), "reset" ) ) {
			memset( prof.sum, 0, sizeof( prof.sum ) );
			prof.samples = 0;
			prof.cpuSum = 0.0;
			prof.cpuSamples = 0;
		}
	} else if ( r_bloomProfile->integer ) {
		ri.Printf( PRINT_ALL, "  no GPU timings yet (r_bloomProfile 1 and a frame with bloom)\n" );
	}
}

static void BindUnit( int unit, GLuint tex ) {
	b_glActiveTexture( GL_TEXTURE0 + unit );
	qglBindTexture( GL_TEXTURE_2D, tex );
}

// a bloomField stage's vertex colour: its largest channel is the flicker over this
#define BLOOMFIELD_SHIMMER_MAX	1.25f

void RB_BloomBeginDecode( const shaderStage_t *stage ) {
	if ( bloom.state != BLOOM_OK )
		return;
	if ( stage->bloomField ) {
		const GLuint p = bloom.progField;
		if ( !p ) {
			qglColorMask( GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE );	// not drawn (r_bloomField 0)
			return;
		}
		b_glUseProgram( p );
		b_glUniform4f( b_glGetUniformLocation( p, "field" ), stage->bloomFieldParm[0], stage->bloomFieldParm[1],
			stage->bloomFieldParm[2], stage->bloomFieldParm[3] );
		b_glUniform2f( b_glGetUniformLocation( p, "kind" ), stage->bloomField == BLOOMFIELD_CORE ? 1.0f : 2.0f, BLOOMFIELD_SHIMMER_MAX );
		b_glBlendEquation( GL_MAX );	// the nearest piece's profile: no seams where pieces overlap
		return;
	}
	b_glUseProgram( bloom.progDecode );
	b_glUniform1i( b_glGetUniformLocation( bloom.progDecode, "tex" ), glState.currenttmu );
	b_glUniform1f( b_glGetUniformLocation( bloom.progDecode, "emitScale" ), r_bloomEmitScale->value );
}

void RB_BloomEndDecode( const shaderStage_t *stage ) {
	if ( bloom.state != BLOOM_OK )
		return;
	if ( stage->bloomField ) {
		if ( !bloom.progField ) {
			qglColorMask( GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE );
			return;
		}
		b_glBlendEquation( GL_FUNC_ADD );
	}
	b_glUseProgram( 0 );
}

// The bloom gain the view's bloomField sources ask for, or a negative number: there are none.
static float FieldBloomGain( const drawSurfsCommand_t *cmd ) {
	int entityNum, fogNum, dlighted;
	shader_t *shader;
	for ( int i = 0; i < cmd->numDrawSurfs; i++ ) {
		R_DecomposeSort( cmd->drawSurfs[i].sort, &entityNum, &shader, &fogNum, &dlighted );
		if ( shader->hasBloomField )
			return shader->bloomFieldGain > 0.0f ? shader->bloomFieldGain : 0.0f;
	}
	return -1.0f;
}

/*
Shader text for the hot-core blade's two light sources (cgame's cg_saberfield.c), so they need no file:
  saberfield/core  the white-hot core: gain 40, flat to 0.65 radii, weak channels lifted to 0.1 (white),
                   its strength easing to 0.036 of that as the swing behind the blade fades
  saberfield/glow  the glow round it: gain 2.9, falling by e every 1.2 radii, weak channels lifted to 0.15
Both ask for a bloom gain of 0.1: the glow is drawn, the bloom only softens it. A .shader file with
either name replaces it.
*/
const char *R_BloomField_ShaderText( const char *name ) {
	static char text[512];
	const char *field;

	if ( !Q_stricmp( name, "saberfield/core" ) )
		field = "core 40 0.35 0.1 0.036 0.1";
	else if ( !Q_stricmp( name, "saberfield/glow" ) )
		field = "glow 2.9 1.2 0.15 1 0.1";
	else
		return NULL;
	Com_sprintf( text, sizeof( text ), "{\n\tcull none\n\tnopicmip\n\tnomipmaps\n\t{\n\t\tmap $whiteimage\n"
		"\t\tblendFunc GL_ONE GL_ONE\n\t\trgbGen exactVertex\n\t\talphaGen vertex\n\t\tbloomField %s\n\t}\n}\n", field );
	return text;
}

static int CountBloomSurfaces( const drawSurfsCommand_t *cmd ) {
	int n = 0, entityNum, fogNum, dlighted;
	shader_t *shader;
	for ( int i = 0; i < cmd->numDrawSurfs; i++ ) {
		R_DecomposeSort( cmd->drawSurfs[i].sort, &entityNum, &shader, &fogNum, &dlighted );
		if ( shader->hasBloom )
			n++;
	}
	return n;
}

// Work rectangles, in window pixels (GL coordinates), aligned to the blur buffer's grid. Each covers
// some bloomOnly surfaces plus the reach of their glow; the set is kept disjoint, so every pixel's
// glow comes from the surfaces inside its own rectangle. Inside a rectangle the post passes run only
// on tiles within the glow's reach of a bloom triangle (a blade is long and thin, its rectangle
// mostly empty); the rest of the rectangle is cleared, which is what those passes would compute.
typedef struct {
	int		x0, y0, x1, y1;
} bloomRect_t;
typedef struct {
	float	x[3], y[3];			// window coordinates
} bloomTri_t;
typedef struct {
	int		x0, y0, x1, y1;		// window pixels
	int		rect;				// the work rectangle it lies in (its blur clamp)
} bloomPiece_t;

#define BLOOM_MAX_RECTS			16
#define BLOOM_MAX_POLY_VERTS	32
#define BLOOM_MAX_TRIS			2048
#define BLOOM_MAX_PIECES		4096

static bloomTri_t	bloomTris[BLOOM_MAX_TRIS];
// Each post pass covers only where its output can be non-zero: the downsample near the surfaces,
// the horizontal blur that widened sideways by the blur's reach, and the vertical blur and the
// composite the whole glow (both ways). Elsewhere in the rectangles the buffers are cleared.
enum { PIECES_DOWN, PIECES_HBLUR, PIECES_GLOW, NUM_PIECE_SETS };
static bloomPiece_t	bloomPieces[NUM_PIECE_SETS][BLOOM_MAX_PIECES];
static int			numBloomPieces[NUM_PIECE_SETS];

static qboolean RectEmpty( const bloomRect_t *r ) {
	return (qboolean)( r->x1 <= r->x0 || r->y1 <= r->y0 );
}

static qboolean RectsOverlap( const bloomRect_t *a, const bloomRect_t *b ) {
	return (qboolean)( a->x0 < b->x1 && b->x0 < a->x1 && a->y0 < b->y1 && b->y0 < a->y1 );
}

static void RectUnion( bloomRect_t *a, const bloomRect_t *b ) {
	if ( RectEmpty( b ) )
		return;
	if ( RectEmpty( a ) ) {
		*a = *b;
		return;
	}
	a->x0 = b->x0 < a->x0 ? b->x0 : a->x0;
	a->y0 = b->y0 < a->y0 ? b->y0 : a->y0;
	a->x1 = b->x1 > a->x1 ? b->x1 : a->x1;
	a->y1 = b->y1 > a->y1 ? b->y1 : a->y1;
}

static int RectArea( const bloomRect_t *r ) {
	return RectEmpty( r ) ? 0 : ( r->x1 - r->x0 ) * ( r->y1 - r->y0 );
}

// Adds rectangle r (with core c: the part its surfaces themselves cover) to the set, merging it with
// each rectangle it overlaps (again and again, as a union can reach further ones). With the set
// full, r joins the rectangle it grows least.
static int AddRect( bloomRect_t *set, bloomRect_t *cores, int n, bloomRect_t r, bloomRect_t c ) {
	for ( ;; ) {
		int i;
		for ( i = 0; i < n; i++ ) {
			if ( RectsOverlap( &set[i], &r ) )
				break;
		}
		if ( i == n ) {
			if ( n < BLOOM_MAX_RECTS ) {
				set[n] = r;
				cores[n] = c;
				return n + 1;
			}
			int bestGrowth = 0x7fffffff;
			for ( int j = 0; j < n; j++ ) {
				bloomRect_t u = set[j];
				RectUnion( &u, &r );
				const int growth = RectArea( &u ) - RectArea( &set[j] );
				if ( growth < bestGrowth ) {
					bestGrowth = growth;
					i = j;
				}
			}
		}
		RectUnion( &r, &set[i] );
		RectUnion( &c, &cores[i] );
		n--;
		set[i] = set[n];
		cores[i] = cores[n];
	}
}

static void AlignRect( bloomRect_t *r, int down ) {
	r->x0 = r->x0 / down * down;
	r->y0 = r->y0 / down * down;
	r->x1 = ( r->x1 + down - 1 ) / down * down;
	r->y1 = ( r->y1 + down - 1 ) / down * down;
	r->x1 = r->x1 > glConfig.vidWidth ? glConfig.vidWidth : r->x1;
	r->y1 = r->y1 > glConfig.vidHeight ? glConfig.vidHeight : r->y1;
}

// [x0 - grow, x1 + grow] x [y0 - grow, y1 + grow] in whole pixels, clamped to the view. Clamps in
// float first: a vertex just in front of the eye can project very far out.
static bloomRect_t GrowRect( float x0, float y0, float x1, float y1, int grow ) {
	const viewParms_t *vp = &backEnd.viewParms;
	const int vx0 = vp->viewportX, vy0 = vp->viewportY;
	const int vx1 = vp->viewportX + vp->viewportWidth, vy1 = vp->viewportY + vp->viewportHeight;
	const float fx0 = x0 - grow, fy0 = y0 - grow, fx1 = x1 + grow, fy1 = y1 + grow;
	bloomRect_t r;
	r.x0 = fx0 <= vx0 ? vx0 : ( fx0 >= vx1 ? vx1 : (int)floorf( fx0 ) );
	r.y0 = fy0 <= vy0 ? vy0 : ( fy0 >= vy1 ? vy1 : (int)floorf( fy0 ) );
	r.x1 = fx1 >= vx1 ? vx1 : ( fx1 <= vx0 ? vx0 : (int)ceilf( fx1 ) );
	r.y1 = fy1 >= vy1 ? vy1 : ( fy1 <= vy0 ? vy0 : (int)ceilf( fy1 ) );
	return r;
}

// The x extent of triangle t between heights ya and yb (a convex shape's extremes there are its
// corners inside the band and its edges' crossings of the band's lines).
static qboolean TriRowRange( const bloomTri_t *t, float ya, float yb, float *xmin, float *xmax ) {
	float lo = 1e30f, hi = -1e30f;
	for ( int i = 0; i < 3; i++ ) {
		const int j = ( i + 1 ) % 3;
		const float xi = t->x[i], yi = t->y[i], xj = t->x[j], yj = t->y[j];
		if ( yi >= ya && yi <= yb ) {
			lo = xi < lo ? xi : lo;
			hi = xi > hi ? xi : hi;
		}
		for ( int k = 0; k < 2; k++ ) {
			const float yl = k ? yb : ya;
			if ( ( yi < yl ) != ( yj < yl ) ) {
				const float x = xi + ( yl - yi ) * ( xj - xi ) / ( yj - yi );
				lo = x < lo ? x : lo;
				hi = x > hi ? x : hi;
			}
		}
	}
	*xmin = lo;
	*xmax = hi;
	return (qboolean)( lo <= hi );
}

// Marks (with `bit`) the tiles within rx horizontally and ry vertically of triangle t (the blur's
// footprint is a box).
static void MarkTri( const bloomTri_t *t, int rx, int ry, byte bit ) {
	const int T = bloom.tileSize;
	float ymin = t->y[0], ymax = t->y[0];
	for ( int i = 1; i < 3; i++ ) {
		ymin = t->y[i] < ymin ? t->y[i] : ymin;
		ymax = t->y[i] > ymax ? t->y[i] : ymax;
	}
	int ty0 = (int)floorf( ( ymin - ry ) / T ), ty1 = (int)floorf( ( ymax + ry ) / T );
	ty0 = ty0 < 0 ? 0 : ty0;
	ty1 = ty1 >= bloom.tilesY ? bloom.tilesY - 1 : ty1;
	for ( int ty = ty0; ty <= ty1; ty++ ) {
		float xmin, xmax;
		if ( !TriRowRange( t, (float)( ty * T - ry ), (float)( ( ty + 1 ) * T + ry ), &xmin, &xmax ) )
			continue;
		int tx0 = (int)floorf( ( xmin - rx ) / T ), tx1 = (int)floorf( ( xmax + rx ) / T );
		tx0 = tx0 < 0 ? 0 : tx0;
		tx1 = tx1 >= bloom.tilesX ? bloom.tilesX - 1 : tx1;
		byte *row = bloom.tileMask + ty * bloom.tilesX;
		for ( int tx = tx0; tx <= tx1; tx++ )
			row[tx] |= bit;
	}
}

// Pieces for one pass: per rectangle and tile row, the runs of tiles marked with `bit`, cut to the
// rectangle; a piece joins the one above when they span the same columns. False if they overflow.
static qboolean BuildPieces( const bloomRect_t *set, int n, byte bit, bloomPiece_t *pieces, int *numPieces ) {
	const int T = bloom.tileSize;
	int np = 0;
	for ( int i = 0; i < n; i++ ) {
		const bloomRect_t *r = &set[i];
		for ( int ty = r->y0 / T; ty * T < r->y1; ty++ ) {
			const byte *row = bloom.tileMask + ty * bloom.tilesX;
			const int txEnd = ( r->x1 - 1 ) / T;
			for ( int tx = r->x0 / T; tx <= txEnd; tx++ ) {
				if ( !( row[tx] & bit ) )
					continue;
				int run = tx;
				while ( run + 1 <= txEnd && ( row[run + 1] & bit ) )
					run++;
				bloomPiece_t pc;
				pc.x0 = tx * T > r->x0 ? tx * T : r->x0;
				pc.x1 = ( run + 1 ) * T < r->x1 ? ( run + 1 ) * T : r->x1;
				pc.y0 = ty * T > r->y0 ? ty * T : r->y0;
				pc.y1 = ( ty + 1 ) * T < r->y1 ? ( ty + 1 ) * T : r->y1;
				pc.rect = i;
				tx = run;
				int j;
				for ( j = np - 1; j >= 0 && pieces[j].rect == i && pieces[j].y1 >= pc.y0; j-- ) {
					bloomPiece_t *q = &pieces[j];
					if ( q->y1 == pc.y0 && q->x0 == pc.x0 && q->x1 == pc.x1 ) {
						q->y1 = pc.y1;
						break;
					}
				}
				if ( j >= 0 && pieces[j].rect == i && pieces[j].y1 == pc.y1 && pieces[j].x0 == pc.x0 && pieces[j].x1 == pc.x1 )
					continue;		// joined
				if ( np == BLOOM_MAX_PIECES )
					return qfalse;
				pieces[np++] = pc;
			}
		}
	}
	*numPieces = np;
	return qtrue;
}

// The work rectangles (and their cores) for this view's bloomOnly surfaces, `reach` pixels of glow
// around each poly, and the pieces of them the post passes cover. One rectangle over the whole view
// for surfaces that are not world polys (or have very many vertices), and for a negative reach
// (r_bloomRect 0).
static int BloomRects( const drawSurfsCommand_t *cmd, int reach, int down, bloomRect_t *set, bloomRect_t *cores ) {
	const viewParms_t *vp = &backEnd.viewParms;
	const float nearW = r_znear->value < 1.0f ? r_znear->value : 1.0f;
	int n = 0, numTris = 0;
	qboolean allTiles = qfalse;
	int entityNum, fogNum, dlighted;
	shader_t *shader;

	for ( int i = 0; i < cmd->numDrawSurfs; i++ ) {
		R_DecomposeSort( cmd->drawSurfs[i].sort, &entityNum, &shader, &fogNum, &dlighted );
		if ( !shader->hasBloom )
			continue;
		if ( reach < 0 || *cmd->drawSurfs[i].surface != SF_POLY || entityNum != ENTITYNUM_WORLD )
			goto whole;
		const srfPoly_t *poly = (const srfPoly_t *)cmd->drawSurfs[i].surface;
		if ( poly->numVerts > BLOOM_MAX_POLY_VERTS )
			goto whole;
		// Polys are not culled to the view: a saber behind the camera is here too. Clip each to the
		// part at least nearW in front of the eye (no closer than GL's near plane, so it keeps all
		// that is drawn) and project that.
		vec4_t clip[BLOOM_MAX_POLY_VERTS], kept[BLOOM_MAX_POLY_VERTS * 2];
		for ( int j = 0; j < poly->numVerts; j++ ) {
			vec4_t eye;
			R_TransformModelToClip( poly->verts[j].xyz, vp->world.modelMatrix, vp->projectionMatrix, eye, clip[j] );
		}
		int numKept = 0;
		for ( int j = 0; j < poly->numVerts; j++ ) {
			const float *a = clip[j], *b = clip[( j + 1 ) % poly->numVerts];
			const float da = a[3] - nearW, db = b[3] - nearW;
			if ( da >= 0.0f )
				Vector4Copy( a, kept[numKept++] );
			if ( ( da >= 0.0f ) != ( db >= 0.0f ) ) {
				const float t = da / ( da - db );
				for ( int k = 0; k < 4; k++ )
					kept[numKept][k] = a[k] + t * ( b[k] - a[k] );
				numKept++;
			}
		}
		if ( numKept < 3 )
			continue;		// behind the camera
		float px[BLOOM_MAX_POLY_VERTS * 2], py[BLOOM_MAX_POLY_VERTS * 2];
		float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
		for ( int j = 0; j < numKept; j++ ) {
			px[j] = vp->viewportX + ( 0.5f + 0.5f * kept[j][0] / kept[j][3] ) * vp->viewportWidth;
			py[j] = vp->viewportY + ( 0.5f + 0.5f * kept[j][1] / kept[j][3] ) * vp->viewportHeight;
			x0 = px[j] < x0 ? px[j] : x0;	x1 = px[j] > x1 ? px[j] : x1;
			y0 = py[j] < y0 ? py[j] : y0;	y1 = py[j] > y1 ? py[j] : y1;
		}
		bloomRect_t r = GrowRect( x0, y0, x1, y1, reach );
		if ( RectEmpty( &r ) )
			continue;		// off screen, glow included
		AlignRect( &r, down );
		bloomRect_t c = GrowRect( x0, y0, x1, y1, 2 );		// where it rasterizes, with a margin
		n = AddRect( set, cores, n, r, c );
		// the fan the poly is drawn as
		for ( int j = 1; j + 1 < numKept; j++ ) {
			if ( numTris == BLOOM_MAX_TRIS ) {
				allTiles = qtrue;
				break;
			}
			bloomTri_t *t = &bloomTris[numTris++];
			t->x[0] = px[0];	t->y[0] = py[0];
			t->x[1] = px[j];	t->y[1] = py[j];
			t->x[2] = px[j + 1];	t->y[2] = py[j + 1];
		}
	}
	if ( !n )
		return 0;
	if ( r_bloomRect->integer < 2 && !allTiles ) {		// r_bloomRect 2: rectangles without tiles
		const int T = bloom.tileSize;
		const int margin = 2 * down + 2;		// the downsample's footprint, and a pixel of slack
		for ( int i = 0; i < n; i++ ) {
			for ( int ty = set[i].y0 / T; ty * T < set[i].y1; ty++ )
				memset( bloom.tileMask + ty * bloom.tilesX + set[i].x0 / T, 0, ( set[i].x1 - 1 ) / T - set[i].x0 / T + 1 );
		}
		for ( int i = 0; i < numTris; i++ ) {
			MarkTri( &bloomTris[i], margin, margin, 1 << PIECES_DOWN );
			MarkTri( &bloomTris[i], reach, margin, 1 << PIECES_HBLUR );
			MarkTri( &bloomTris[i], reach, reach, 1 << PIECES_GLOW );
		}
		qboolean ok = qtrue;
		for ( int k = 0; k < NUM_PIECE_SETS && ok; k++ )
			ok = BuildPieces( set, n, (byte)( 1 << k ), bloomPieces[k], &numBloomPieces[k] );
		if ( ok )
			return n;
	}
	// every pass over the whole rectangles
	for ( int k = 0; k < NUM_PIECE_SETS; k++ ) {
		for ( int i = 0; i < n; i++ ) {
			bloomPieces[k][i].x0 = set[i].x0;	bloomPieces[k][i].y0 = set[i].y0;
			bloomPieces[k][i].x1 = set[i].x1;	bloomPieces[k][i].y1 = set[i].y1;
			bloomPieces[k][i].rect = i;
		}
		numBloomPieces[k] = n;
	}
	return n;

whole:
	set[0].x0 = vp->viewportX;	set[0].y0 = vp->viewportY;
	set[0].x1 = vp->viewportX + vp->viewportWidth;	set[0].y1 = vp->viewportY + vp->viewportHeight;
	AlignRect( &set[0], down );
	cores[0] = set[0];
	for ( int k = 0; k < NUM_PIECE_SETS; k++ ) {
		bloomPieces[k][0].x0 = set[0].x0;	bloomPieces[k][0].y0 = set[0].y0;
		bloomPieces[k][0].x1 = set[0].x1;	bloomPieces[k][0].y1 = set[0].y1;
		bloomPieces[k][0].rect = 0;
		numBloomPieces[k] = 1;
	}
	return 1;
}

// Quads over the pieces for the post passes, in clip space. The viewport covers a whole target of
// tw x th pixels, where a piece covers its window pixels / pdiv; it samples its window pixels / tdiv
// of a source of sw x sh texels. With bdiv, texture units 1 and 2 carry the texcoords of the edge
// texel centres of the piece's work rectangle in a buffer of bw x bh texels at 1/bdiv: the blur
// buffer, whose texels outside the rectangles hold earlier frames and must not be read, even by a
// bilinear footprint at the edge.
static void PieceQuads( const bloomPiece_t *pieces, int n, const bloomRect_t *rects, int pdiv, int tw, int th,
	int tdiv, int sw, int sh, int bdiv = 0, int bw = 1, int bh = 1 ) {
	qglBegin( GL_QUADS );
	for ( int i = 0; i < n; i++ ) {
		const bloomPiece_t *r = &pieces[i];
		const float x0 = 2.0f * ( r->x0 / pdiv ) / tw - 1.0f, x1 = 2.0f * ( r->x1 / pdiv ) / tw - 1.0f;
		const float y0 = 2.0f * ( r->y0 / pdiv ) / th - 1.0f, y1 = 2.0f * ( r->y1 / pdiv ) / th - 1.0f;
		const float u0 = (float)( r->x0 / tdiv ) / sw, u1 = (float)( r->x1 / tdiv ) / sw;
		const float v0 = (float)( r->y0 / tdiv ) / sh, v1 = (float)( r->y1 / tdiv ) / sh;
		if ( bdiv ) {
			const bloomRect_t *b = &rects[r->rect];
			const float b0 = (float)( b->x0 / bdiv ) / bw, b1 = (float)( b->x1 / bdiv ) / bw;
			const float c0 = (float)( b->y0 / bdiv ) / bh, c1 = (float)( b->y1 / bdiv ) / bh;
			qglMultiTexCoord2fARB( GL_TEXTURE1_ARB, b0 + 0.5f / bw, c0 + 0.5f / bh );
			qglMultiTexCoord2fARB( GL_TEXTURE2_ARB, b1 - 0.5f / bw, c1 - 0.5f / bh );
		}
		qglTexCoord2f( u0, v0 ); qglVertex2f( x0, y0 );
		qglTexCoord2f( u1, v0 ); qglVertex2f( x1, y0 );
		qglTexCoord2f( u1, v1 ); qglVertex2f( x1, y1 );
		qglTexCoord2f( u0, v1 ); qglVertex2f( x0, y1 );
	}
	qglEnd();
}

// Clears the work rectangles of the bound framebuffer (in its pixels: window pixels / div).
static void ClearRects( const bloomRect_t *rects, int n, int div ) {
	for ( int i = 0; i < n; i++ ) {
		const bloomRect_t *r = &rects[i];
		qglScissor( r->x0 / div, r->y0 / div, ( r->x1 - r->x0 ) / div, ( r->y1 - r->y0 ) / div );
		qglClear( GL_COLOR_BUFFER_BIT );
	}
}

void RB_BloomPass( const void *data ) {
	const drawSurfsCommand_t *cmd = (const drawSurfsCommand_t *)data;

	if ( !r_bloom->integer || ( backEnd.refdef.rdflags & RDF_NOWORLDMODEL ) || backEnd.viewParms.isPortal )
		return;
	if ( bloom.state == BLOOM_FAILED )
		return;

	// Shaders and buffers are made on the first 3D frame with r_bloom on (the map loading), not on
	// the first frame with a blade: compiling them then would stall the game as the saber comes out.
	if ( tess.numIndexes )
		RB_EndSurface();
	if ( bloom.state == BLOOM_UNTRIED ) {
		bloom.state = BloomInit() ? BLOOM_OK : BLOOM_FAILED;
		if ( bloom.state == BLOOM_FAILED ) {
			ri.Printf( PRINT_WARNING, "HDR bloom unavailable (needs OpenGL 2.0 shaders and framebuffer objects); r_bloom set to 0\n" );
			ri.Cvar_Set( "r_bloom", "0" );
			return;
		}
	}

	const int w = glConfig.vidWidth, h = glConfig.vidHeight;
	int down = r_bloomDownsample->integer < 1 ? 1 : ( r_bloomDownsample->integer > 4 ? 4 : r_bloomDownsample->integer );
	if ( bloom.width != w || bloom.height != h || bloom.down != down ) {
		if ( !MakeBuffers( w, h, down ) ) {
			bloom.state = BLOOM_FAILED;
			ri.Cvar_Set( "r_bloom", "0" );
			FreeBuffers();
			return;
		}
	}

	const int surfaces = CountBloomSurfaces( cmd );
	if ( !surfaces )
		return;

	if ( tess.numIndexes )
		RB_EndSurface();

	const int vh = backEnd.viewParms.viewportHeight;
	const float sigma = r_bloomSigma->value * vh / down;		// in blur buffer texels
	const float sigmaUsed = sigma > 30.0f ? 30.0f : sigma;
	// reach: the blur kernel (ceil(3 sigma) texels) plus the downsample footprint, in pixels
	const int reach = r_bloomRect->integer ? (int)ceilf( 3.0f * sigmaUsed ) * down + 2 * down + 2 : -1;
	bloomRect_t rects[BLOOM_MAX_RECTS], cores[BLOOM_MAX_RECTS];
	const int numRects = BloomRects( cmd, reach, down, rects, cores );
	if ( !numRects )
		return;		// every bloom surface is off screen or behind the camera

	const qboolean profiling = ProfStart();

	// 1. scene depth -> depth texture where the surfaces draw; scene colour -> scene texture over the
	// work rectangles
	// drawing into the scene framebuffer: depth test against its depth, composite in place
	const qboolean inScene = (qboolean)( scene.active && scene.width == w && scene.height == h );
	if ( inScene && ( !bloom.emitSceneFbo || bloom.emitSceneDepth != scene.depthTex ) ) {
		if ( bloom.emitSceneFbo )
			b_glDeleteFramebuffers( 1, &bloom.emitSceneFbo );
		bloom.emitSceneFbo = MakeFbo( bloom.emitTex, scene.depthTex, scene.depthStencil );
		bloom.emitSceneDepth = scene.depthTex;
	}
	const qboolean sceneDepth = (qboolean)( inScene && bloom.emitSceneFbo );
	// bloomField sources bring their own bloom gain and composite (white core); others use r_bloomGain
	const float fieldGain = FieldBloomGain( cmd );
	const qboolean field = (qboolean)( fieldGain >= 0.0f && bloom.progCompositeField );
	const qboolean inPlace = (qboolean)( inScene && ( field ? bloom.progCompositeRectField : bloom.progCompositeRect ) && r_bloomInPlace->integer );
	const GLuint emitFbo = sceneDepth ? bloom.emitSceneFbo : bloom.emitFbo;

	if ( !bloom.blit ) {
		b_glBlitFramebuffer = (PFNGLBLITFRAMEBUFFERPROC)WIN_GL_GetProcAddress( "glBlitFramebuffer" );
		bloom.blit = ( b_glBlitFramebuffer && bloom.depthStencil && r_bloomBlit->integer ) ? 1 : -1;
		while ( qglGetError() != GL_NO_ERROR ) {}
	}
	if ( bloom.blit > 0 && !sceneDepth ) {
		b_glBindFramebuffer( GL_READ_FRAMEBUFFER, SceneFbo() );
		b_glBindFramebuffer( GL_DRAW_FRAMEBUFFER, bloom.emitFbo );
		qglDisable( GL_SCISSOR_TEST );
		for ( int i = 0; i < numRects; i++ ) {
			const bloomRect_t *c = &cores[i];
			if ( !RectEmpty( c ) )
				b_glBlitFramebuffer( c->x0, c->y0, c->x1, c->y1, c->x0, c->y0, c->x1, c->y1, GL_DEPTH_BUFFER_BIT, GL_NEAREST );
		}
		qglEnable( GL_SCISSOR_TEST );
		b_glBindFramebuffer( GL_FRAMEBUFFER, SceneFbo() );
		if ( qglGetError() != GL_NO_ERROR ) {
			ri.Printf( PRINT_DEVELOPER, "bloom: depth blit failed, copying instead\n" );
			bloom.blit = -1;
		}
	}
	b_glActiveTexture( GL_TEXTURE0 );
	if ( bloom.blit < 0 && !sceneDepth ) {
		qglBindTexture( GL_TEXTURE_2D, bloom.depthTex );
		for ( int i = 0; i < numRects; i++ ) {
			const bloomRect_t *c = &cores[i];
			if ( !RectEmpty( c ) )
				qglCopyTexSubImage2D( GL_TEXTURE_2D, 0, c->x0, c->y0, c->x0, c->y0, c->x1 - c->x0, c->y1 - c->y0 );
		}
	}
	ProfMark( profiling );
	if ( !inPlace ) {
		qglBindTexture( GL_TEXTURE_2D, bloom.sceneTex );
		for ( int i = 0; i < numRects; i++ ) {
			const bloomRect_t *r = &rects[i];
			qglCopyTexSubImage2D( GL_TEXTURE_2D, 0, r->x0, r->y0, r->x0, r->y0, r->x1 - r->x0, r->y1 - r->y0 );
		}
	}
	glState.currenttextures[glState.currenttmu] = 0;
	ProfMark( profiling );

	// 2. bloomOnly surfaces -> float buffer, depth tested against the scene. Only the rectangles are
	// cleared: every surface lies inside them and nothing outside them is read.
	b_glBindFramebuffer( GL_FRAMEBUFFER, emitFbo );
	qglClearColor( 0.0f, 0.0f, 0.0f, 0.0f );
	ClearRects( rects, numRects, 1 );
	SetViewportAndScissor();
	g_bRenderBloomObjects = true;
	RB_RenderDrawSurfList( cmd->drawSurfs, cmd->numDrawSurfs );
	if ( tess.numIndexes )
		RB_EndSurface();
	g_bRenderBloomObjects = false;
	ProfMark( profiling );

	// 3. downsample and blur (the post passes work in clip space with identity matrices). Each blur
	// buffer is cleared over the rectangles first: the passes write only the tiles, and the rest
	// (zero glow) is read by the next pass.
	GL_State( GLS_DEPTHTEST_DISABLE );
	qglDisable( GL_CULL_FACE );
	glState.faceCulling = -1;
	qglMatrixMode( GL_PROJECTION );
	qglPushMatrix();
	qglLoadIdentity();
	qglMatrixMode( GL_MODELVIEW );
	qglPushMatrix();
	qglLoadIdentity();

	const int sw = bloom.smallW, sh = bloom.smallH;
	b_glBindFramebuffer( GL_FRAMEBUFFER, bloom.smallFbo[0] );
	qglViewport( 0, 0, sw, sh );
	ClearRects( rects, numRects, down );
	qglScissor( 0, 0, sw, sh );
	b_glUseProgram( bloom.progDown );
	b_glUniform1i( b_glGetUniformLocation( bloom.progDown, "src" ), 0 );
	b_glUniform2f( b_glGetUniformLocation( bloom.progDown, "texel" ), 0.25f * down / w, 0.25f * down / h );
	BindUnit( 0, bloom.emitTex );
	PieceQuads( bloomPieces[PIECES_DOWN], numBloomPieces[PIECES_DOWN], rects, down, sw, sh, 1, w, h );
	ProfMark( profiling );

	if ( sigma > 0.01f ) {
		b_glUseProgram( bloom.progBlur );
		b_glUniform1i( b_glGetUniformLocation( bloom.progBlur, "src" ), 0 );
		b_glUniform1f( b_glGetUniformLocation( bloom.progBlur, "sigma" ), sigmaUsed );
		const GLint dirLoc = b_glGetUniformLocation( bloom.progBlur, "dir" );
		for ( int pass = 0; pass < 2; pass++ ) {
			b_glBindFramebuffer( GL_FRAMEBUFFER, bloom.smallFbo[pass ^ 1] );
			if ( !pass ) {
				ClearRects( rects, numRects, down );
				qglScissor( 0, 0, sw, sh );
			}
			BindUnit( 0, bloom.smallTex[pass] );
			b_glUniform2f( dirLoc, pass ? 0.0f : 1.0f / sw, pass ? 1.0f / sh : 0.0f );
			const int k = pass ? PIECES_GLOW : PIECES_HBLUR;
			PieceQuads( bloomPieces[k], numBloomPieces[k], rects, down, sw, sh, down, sw, sh, down, sw, sh );
		}
	}
	ProfMark( profiling );

	// 4. composite onto the scene through the tonemapper (tiles only: elsewhere there is no glow)
	b_glBindFramebuffer( GL_FRAMEBUFFER, SceneFbo() );
	qglViewport( 0, 0, w, h );
	qglScissor( backEnd.viewParms.viewportX, backEnd.viewParms.viewportY, backEnd.viewParms.viewportWidth, vh );
	const float scale = field ? fieldGain : r_bloomGain->value;
	if ( r_bloomDebug->integer ) {
		b_glUseProgram( bloom.progShow );
		b_glUniform1i( b_glGetUniformLocation( bloom.progShow, "src" ), 0 );
		b_glUniform1f( b_glGetUniformLocation( bloom.progShow, "scale" ), 1.0f );
		if ( r_bloomDebug->integer == 1 ) {
			BindUnit( 0, bloom.emitTex );
			PieceQuads( bloomPieces[PIECES_GLOW], numBloomPieces[PIECES_GLOW], rects, 1, w, h, 1, w, h );
		} else {
			BindUnit( 0, bloom.smallTex[0] );
			PieceQuads( bloomPieces[PIECES_GLOW], numBloomPieces[PIECES_GLOW], rects, 1, w, h, down, sw, sh );
		}
	} else {
		float toeMatch, straightMatch, shoulderMatch;
		FilmConstants( &toeMatch, &straightMatch, &shoulderMatch );
		const GLuint p = field ? ( inPlace ? bloom.progCompositeRectField : bloom.progCompositeField )
			: ( inPlace ? bloom.progCompositeRect : bloom.progComposite );
		b_glUseProgram( p );
		b_glUniform1i( b_glGetUniformLocation( p, "scene" ), 0 );
		b_glUniform1i( b_glGetUniformLocation( p, "bloomTex" ), 1 );
		b_glUniform1i( b_glGetUniformLocation( p, "lut" ), 2 );
		b_glUniform1i( b_glGetUniformLocation( p, "emit" ), 3 );
		{
			// JK2MV maps the framebuffer to the display as min( fb^(1/gamma) * 2^overbright, 1 )
			// (post-process or hardware ramp); the tonemapper works on display values.
			const float k = (float)( 1 << tr.overbrightBits );
			const float g = r_gammamethod->integer == GAMMA_NONE ? 1.0f : r_gamma->value;
			b_glUniform2f( b_glGetUniformLocation( p, "post" ), k, g );
		}
		// the blur buffer is the screen at 1/down, rounded up: its texcoords are the scene's scaled
		b_glUniform2f( b_glGetUniformLocation( p, "bscale" ), (float)w / ( sw * down ), (float)h / ( sh * down ) );
		b_glUniform1f( b_glGetUniformLocation( p, "scale" ), scale );
		b_glUniformMatrix3fv( b_glGetUniformLocation( p, "s2a" ), 1, GL_TRUE, SRGB_2_AP1 );
		b_glUniformMatrix3fv( b_glGetUniformLocation( p, "a2s" ), 1, GL_TRUE, AP1_2_SRGB );
		GLint filmLoc = b_glGetUniformLocation( p, "film" );
		if ( filmLoc >= 0 ) {
			static PFNGLUNIFORM3FPROC b_glUniform3f;
			if ( !b_glUniform3f )
				b_glUniform3f = (PFNGLUNIFORM3FPROC)WIN_GL_GetProcAddress( "glUniform3f" );
			if ( b_glUniform3f )
				b_glUniform3f( filmLoc, toeMatch, straightMatch, shoulderMatch );
		}
		BindUnit( 3, bloom.emitTex );
		BindUnit( 2, bloom.lutTex );
		BindUnit( 1, bloom.smallTex[0] );
		if ( inPlace ) {
			// read the scene where it is: each pixel reads only itself, after a barrier
			BindUnit( 0, 0 );
			qglBindTexture( GL_TEXTURE_RECTANGLE_ARB, scene.colorTex );
			b_glTextureBarrier();
		} else {
			BindUnit( 0, bloom.sceneTex );
		}
		PieceQuads( bloomPieces[PIECES_GLOW], numBloomPieces[PIECES_GLOW], rects, 1, w, h, 1, w, h, down, sw, sh );
	}

	// restore the renderer's state
	b_glUseProgram( 0 );
	if ( inPlace ) {
		b_glActiveTexture( GL_TEXTURE0 );
		qglBindTexture( GL_TEXTURE_RECTANGLE_ARB, 0 );
	}
	BindUnit( 3, 0 );
	BindUnit( 2, 0 );
	BindUnit( 1, 0 );
	b_glActiveTexture( GL_TEXTURE0 );
	qglBindTexture( GL_TEXTURE_2D, 0 );
	glState.currenttmu = 0;
	glState.currenttextures[0] = glState.currenttextures[1] = 0;
	qglMatrixMode( GL_PROJECTION );
	qglPopMatrix();
	qglMatrixMode( GL_MODELVIEW );
	qglPopMatrix();
	SetViewportAndScissor();
	GL_State( GLS_DEFAULT );

	ProfEnd( profiling );
	bloom.frameUsed = tr.frameCount;
	bloom.surfaces = surfaces;
	bloom.rects = numRects;
	bloom.maxRects = numRects > bloom.maxRects ? numRects : bloom.maxRects;
	bloom.rectPixels = bloom.tilePixels = 0;
	for ( int i = 0; i < numRects; i++ )
		bloom.rectPixels += RectArea( &rects[i] );
	for ( int i = 0; i < numBloomPieces[PIECES_GLOW]; i++ ) {
		const bloomPiece_t *pc = &bloomPieces[PIECES_GLOW][i];
		bloom.tilePixels += ( pc->x1 - pc->x0 ) * ( pc->y1 - pc->y0 );
	}
}

#else	// DEDICATED

void R_BloomRegisterCvars( void ) {}
void R_BloomShutdown( void ) {}
void RB_BloomPass( const void *data ) {}
void R_BloomInfo_f( void ) {}
const char *R_BloomField_ShaderText( const char *name ) { return NULL; }

#endif
