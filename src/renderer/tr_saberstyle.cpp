/*
The saber style's blade (cgame's cg_saberstyle.c) in any colour.

The blade's layers are textures baked per colour, already tonemapped (fins, the swing's sheet, cross
discs, the bloom's strips); a package ships them for six colours. A colour is two there, the blade's
outer and inner one, and everything before the tonemapper is linear in them: emission = a x outer +
b x inner, with a and b numbers per texel that no colour changes. The package holds those numbers
too (gfx/effects/sabers/style/param/<layer>.sbp), and this makes a colour's textures from them:

    shader and image  saberrgb/<rrggbb>/<layer>   (fin_m0, sheet_m2, cross, bloom_t3l1k, bloom_still4m1,
                                                   emit_fin_m0, emit_sheet_m0 ...: the shipped sets' names)

Neither has a file. cgame registers the shaders for a player whose saber colour is one of his own
(userinfo color2 "x<rrggbb>"), when r_saberRGB says this renderer makes them; elsewhere it draws
the nearest of the six.

A file: "SBSP", int32 kind, width, height, channels, four float32, then height x width x channels
float16, little endian.
  kind 0  premultiplied, tonemapped: rgb = film(a outer + b inner), alpha         (sheet, cross)
  kind 1  one fin of five, screen blended: rgb = share5(a outer + b inner), alpha
  kind 3  a bloom strip of a swing: rgb = 1 - exp(-depth(H) own / H)
  kind 4  the still blade's bloom: (film(C + B) - film(C)) / (1 - film(C)), its core filled in
emit_<layer> is the same file as the engine's bloom wants it: rgb = sqrt(emission / 64).

param/colors.dat, text: a line of six numbers for each shipped colour, its outer and its inner colour
(red, green and blue, 0 to 1). A colour of a player's own that is one of them is drawn with the same
two, and so looks the same as the shipped textures; any other has its hue at full strength as its
outer colour and BLADE_LIFT.
*/

#include "tr_local.h"

#ifndef DEDICATED

#define BLADE_PARAMS	"gfx/effects/sabers/style/param/"
#define BLADE_NAME		"saberrgb/"	// then <rrggbb>/<layer>
#define BLADE_NAME_LEN	9
#define BLADE_SHIPPED	8			// colours of param/colors.dat, at most
#define BLADE_LIFT		0.05		// the inner colour: this share of the way from the colour to white
#define BLADE_FIN_SHARE	5.0f
#define BLADE_EMIT_SCALE	64.0f
#define BLADE_DEPTH_STEPS	2000		// the bloom's depth table: 0, then this many steps from 0.001 to 200
#define BLADE_CORE_ROWS	2			// the still bloom's core fill: texels along the blade and across it
#define BLADE_CORE_COLS	4

typedef struct {
	int		kind, width, height, channels;
	float	extra[4];
	float	*data;
} bladeParam_t;

static double	bladeToAP1[3][3] = { { 0.61319, 0.33951, 0.04737 }, { 0.07021, 0.91634, 0.01345 }, { 0.02062, 0.10957, 0.86961 } };
static double	bladeFromAP1[3][3];
static const double bladeLuma[3] = { 0.2722287168, 0.6740817658, 0.0536895174 };
static qboolean	bladeReady;
// the shipped colours' outer and inner colour (param/colors.dat)
static double	bladeShipped[BLADE_SHIPPED][2][3];
static int		bladeNumShipped;
static cvar_t	*r_saberRGB;

static void Blade_Setup( void ) {
	// the inverse of bladeToAP1
	double	(*m)[3] = bladeToAP1;
	char	*raw, *at;
	double	det = m[0][0] * ( m[1][1] * m[2][2] - m[1][2] * m[2][1] ) - m[0][1] * ( m[1][0] * m[2][2] - m[1][2] * m[2][0] )
		+ m[0][2] * ( m[1][0] * m[2][1] - m[1][1] * m[2][0] );
	int		i, j;

	for ( i = 0; i < 3; i++ ) {
		for ( j = 0; j < 3; j++ ) {
			int a = ( j + 1 ) % 3, b = ( j + 2 ) % 3, c = ( i + 1 ) % 3, d = ( i + 2 ) % 3;

			bladeFromAP1[i][j] = ( m[a][c] * m[b][d] - m[a][d] * m[b][c] ) / det;
		}
	}
	// the shipped colours: numbers, six to a colour (read here with strtod: this runs while a shader or an
	// image is being loaded, whose name is the common parser's token)
	bladeNumShipped = 0;
	if ( ri.FS_ReadFile( BLADE_PARAMS "colors.dat", (void **)&raw ) > 0 && raw ) {
		for ( at = raw; bladeNumShipped < BLADE_SHIPPED; bladeNumShipped++ ) {
			for ( i = 0; i < 6; i++ ) {
				char	*next;
				double	value = strtod( at, &next );

				if ( next == at ) {
					break;
				}
				bladeShipped[bladeNumShipped][i / 3][i % 3] = value;
				at = next;
			}
			if ( i < 6 ) {
				break;
			}
		}
		ri.FS_FreeFile( raw );
	}
	bladeReady = qtrue;
}

void R_SaberStyle_Init( void ) {
	// (read by cgame: this renderer makes saberrgb/ shaders)
	r_saberRGB = ri.Cvar_Get( "r_saberRGB", "1", CVAR_ROM );
	ri.Cvar_Set( "r_saberRGB", "1" );
	bladeReady = qfalse;		// the packages may have changed: read the shipped colours again
}

// a filmic tone curve: slope 0.88, toe 0.55, shoulder 0.26, white clip 0.04 (as the bloom's, tr_bloom.cpp)
static double Blade_Curve( double x ) {
	static const double slope = 0.88, toe = 0.55, shoulder = 0.26, black = 0.0, white = 0.04;
	const double toeScale = 1 + black - toe, shoulderScale = 1 + white - shoulder;
	const double bt = ( 0.18 + black ) / toeScale - 1;
	const double toeMatch = log10( 0.18 ) - 0.5 * log( ( 1 + bt ) / ( 1 - bt ) ) * ( toeScale / slope );
	const double straightMatch = ( 1 - toe ) / slope - toeMatch;
	const double shoulderMatch = shoulder / slope - straightMatch;
	double	logc = log10( x > 1e-10 ? x : 1e-10 );
	double	straight = slope * ( logc + straightMatch );
	double	t0 = -black + ( 2 * toeScale ) / ( 1 + exp( ( -2 * slope / toeScale ) * ( logc - toeMatch ) ) );
	double	s0 = ( 1 + white ) - ( 2 * shoulderScale ) / ( 1 + exp( ( 2 * slope / shoulderScale ) * ( logc - shoulderMatch ) ) );
	double	t;

	if ( logc >= toeMatch ) {
		t0 = straight;
	}
	if ( logc <= shoulderMatch ) {
		s0 = straight;
	}
	t = ( logc - toeMatch ) / ( shoulderMatch - toeMatch );
	t = t < 0 ? 0 : ( t > 1 ? 1 : t );
	if ( shoulderMatch < toeMatch ) {
		t = 1 - t;		// (the default settings start the shoulder below the toe)
	}
	t = ( 3 - 2 * t ) * t * t;
	return t0 + ( s0 - t0 ) * t;
}

// linear scene colour -> display sRGB: the filmic curve in ACES AP1, as the bloom's tonemapper (tr_bloom.cpp)
static void Blade_Film( const double in[3], double out[3] ) {
	double	ap1[3], tone[3], y;
	int		i;

	for ( i = 0; i < 3; i++ ) {
		ap1[i] = bladeToAP1[i][0] * in[0] + bladeToAP1[i][1] * in[1] + bladeToAP1[i][2] * in[2];
		if ( ap1[i] < 0 ) {
			ap1[i] = 0;
		}
	}
	y = ap1[0] * bladeLuma[0] + ap1[1] * bladeLuma[1] + ap1[2] * bladeLuma[2];
	for ( i = 0; i < 3; i++ ) {
		tone[i] = Blade_Curve( y + ( ap1[i] - y ) * 0.96 );
	}
	y = tone[0] * bladeLuma[0] + tone[1] * bladeLuma[1] + tone[2] * bladeLuma[2];
	for ( i = 0; i < 3; i++ ) {
		tone[i] = y + ( tone[i] - y ) * 0.93;
	}
	for ( i = 0; i < 3; i++ ) {
		double v = bladeFromAP1[i][0] * tone[0] + bladeFromAP1[i][1] * tone[1] + bladeFromAP1[i][2] * tone[2];

		v = v < 0 ? 0 : ( v > 1 ? 1 : v );
		out[i] = v <= 0.0031308 ? 12.92 * v : 1.055 * pow( v, 1 / 2.4 ) - 0.055;
	}
}

// the optical depth a screen blend adds up in: -ln(1 - film)
static void Blade_Depth( const double in[3], double out[3] ) {
	double	t[3];
	int		i;

	Blade_Film( in, t );
	for ( i = 0; i < 3; i++ ) {
		double left = 1 - t[i];

		out[i] = -log( left > 1.0 / 1024 ? left : 1.0 / 1024 );
	}
}

static float Blade_Half( unsigned short h ) {
	int		exponent = ( h >> 10 ) & 31, mantissa = h & 1023;
	float	value;

	if ( exponent == 0 ) {
		value = (float)ldexp( (double)mantissa, -24 );
	} else if ( exponent == 31 ) {
		value = 0;		// (no infinities in these files)
	} else {
		value = (float)ldexp( (double)( mantissa + 1024 ), exponent - 25 );
	}
	return ( h & 0x8000 ) ? -value : value;
}

static qboolean Blade_Read( const char *layer, bladeParam_t *p ) {
	byte	*raw;
	int		length = ri.FS_ReadFile( va( BLADE_PARAMS "%s.sbp", layer ), (void **)&raw );
	int		i, count;

	if ( length < 36 || !raw ) {
		if ( raw ) {
			ri.FS_FreeFile( raw );
		}
		return qfalse;
	}
	if ( memcmp( raw, "SBSP", 4 ) ) {
		ri.FS_FreeFile( raw );
		return qfalse;
	}
	p->kind = LittleLong( *(int *)( raw + 4 ) );
	p->width = LittleLong( *(int *)( raw + 8 ) );
	p->height = LittleLong( *(int *)( raw + 12 ) );
	p->channels = LittleLong( *(int *)( raw + 16 ) );
	for ( i = 0; i < 4; i++ ) {
		p->extra[i] = LittleFloat( *(float *)( raw + 20 + 4 * i ) );
	}
	count = p->width * p->height * p->channels;
	if ( p->width < 1 || p->height < 1 || p->width > 1024 || p->height > 1024 || p->channels < 3 || p->channels > 4
		|| length < 36 + 2 * count ) {
		ri.FS_FreeFile( raw );
		return qfalse;
	}
	p->data = (float *)ri.Malloc( count * sizeof( float ), TAG_TEMP_WORKSPACE, qfalse );
	for ( i = 0; i < count; i++ ) {
		p->data[i] = Blade_Half( (unsigned short)( raw[36 + 2 * i] | ( raw[37 + 2 * i] << 8 ) ) );
	}
	ri.FS_FreeFile( raw );
	return qtrue;
}

/*
"saberrgb/<rrggbb>/<layer>" (an extension is ignored): the colour's outer and inner colour and the
layer's name.
*/
static qboolean Blade_ParseName( const char *name, double outer[3], double inner[3], char *layer, int layerSize ) {
	int		i, value[3];
	double	top = 0;
	char	*dot;

	if ( Q_stricmpn( name, BLADE_NAME, BLADE_NAME_LEN ) || strlen( name ) < BLADE_NAME_LEN + 8 || name[BLADE_NAME_LEN + 6] != '/' ) {
		return qfalse;
	}
	if ( !bladeReady ) {
		Blade_Setup();
	}
	name += BLADE_NAME_LEN;
	for ( i = 0; i < 3; i++ ) {
		int	k, v = 0;

		for ( k = 0; k < 2; k++ ) {
			char c = name[2 * i + k];

			if ( c >= '0' && c <= '9' ) {
				v = v * 16 + c - '0';
			} else if ( c >= 'a' && c <= 'f' ) {
				v = v * 16 + c - 'a' + 10;
			} else if ( c >= 'A' && c <= 'F' ) {
				v = v * 16 + c - 'A' + 10;
			} else {
				return qfalse;
			}
		}
		value[i] = v;
		if ( v > top ) {
			top = v;
		}
	}
	for ( i = 0; i < 3; i++ ) {		// the hue at full strength (black: white)
		outer[i] = top > 0 ? value[i] / top : 1.0;
		inner[i] = outer[i] + BLADE_LIFT * ( 1.0 - outer[i] );
	}
	for ( i = 0; i < bladeNumShipped; i++ ) {		// one of the shipped colours, whatever its strength there?
		const double	*o = bladeShipped[i][0];
		double			most = o[0] > o[1] ? ( o[0] > o[2] ? o[0] : o[2] ) : ( o[1] > o[2] ? o[1] : o[2] );
		int				k;

		for ( k = 0; k < 3 && most > 0 && fabs( o[k] / most - outer[k] ) < 0.02; k++ ) {
		}
		if ( k == 3 ) {
			for ( k = 0; k < 3; k++ ) {
				outer[k] = bladeShipped[i][0][k];
				inner[k] = bladeShipped[i][1][k];
			}
			break;
		}
	}
	Q_strncpyz( layer, name + 7, layerSize );
	dot = strrchr( layer, '.' );
	if ( dot ) {
		*dot = 0;
	}
	for ( i = 0; layer[i]; i++ ) {
		if ( !( ( layer[i] >= 'a' && layer[i] <= 'z' ) || ( layer[i] >= '0' && layer[i] <= '9' ) || layer[i] == '_' ) ) {
			return qfalse;
		}
	}
	return (qboolean)( layer[0] != 0 );
}

/*
Shader text for a saberrgb/ shader: the stages the shipped sets' shaders have.
*/
const char *R_SaberStyle_ShaderText( const char *name ) {
	static char	text[512];
	double		outer[3], inner[3];
	char		layer[32];
	const char	*blend, *extra = "";

	if ( !Blade_ParseName( name, outer, inner, layer, sizeof( layer ) ) ) {
		return NULL;
	}
	if ( !Q_stricmpn( layer, "emit_", 5 ) ) {
		// HDR emission for the engine's bloom: not scaled by the overbright identityLight, drawn only into its buffer
		blend = "GL_ONE GL_ONE_MINUS_SRC_ALPHA\n\t\trgbGen exactVertex\n\t\talphaGen vertex";
		extra = "\t\tbloomOnly\n";
	} else if ( !Q_stricmpn( layer, "sheet_", 6 ) || !Q_stricmp( layer, "cross" ) ) {
		blend = "GL_ONE GL_ONE_MINUS_SRC_ALPHA\n\t\trgbGen vertex\n\t\talphaGen vertex";
	} else {
		blend = "GL_ONE GL_ONE_MINUS_SRC_COLOR\n\t\trgbGen vertex";
	}
	Com_sprintf( text, sizeof( text ), "{\n\tcull none\n\tnopicmip\n\tnomipmaps\n\t{\n\t\tclampmap %s\n\t\tblendFunc %s\n%s\t}\n}\n",
		name, blend, extra );
	return text;
}

static byte Blade_Byte( double v ) {
	v = v * 255.0 + 0.5;
	return (byte)( v < 0 ? 0 : ( v > 255 ? 255 : v ) );
}

/*
R_LoadImage for saberrgb/ names. Leaves *pic NULL for anything it cannot make.
*/
void R_SaberStyle_LoadImage( const char *name, byte **pic, int *width, int *height, pixelFormat_t *format ) {
	double		outer[3], inner[3];
	char		layer[32];
	qboolean	emit;
	bladeParam_t	p;
	byte		*out;
	int			x, y, i, c, w, h, repeat;

	*pic = NULL;
	if ( !Blade_ParseName( name, outer, inner, layer, sizeof( layer ) ) ) {
		return;
	}
	emit = (qboolean)!Q_stricmpn( layer, "emit_", 5 );
	if ( !Blade_Read( emit ? layer + 5 : layer, &p ) ) {
		ri.Printf( PRINT_WARNING, "saber style: no layer %s\n", layer );
		return;
	}
	w = p.width;
	h = p.height;
	repeat = w == 1 ? 4 : 1;		// the sheet is one column
	out = (byte *)ri.Malloc( w * repeat * h * 4, TAG_IMAGE_T, qfalse );

	if ( p.kind == 0 || p.kind == 1 ) {
		for ( i = 0; i < w * h; i++ ) {
			const float	*t = p.data + i * p.channels;
			double		P[3], rgb[3], alpha = t[2] < 0 ? 0 : ( t[2] > 1 ? 1 : t[2] );

			for ( c = 0; c < 3; c++ ) {
				P[c] = t[0] * outer[c] + t[1] * inner[c];
			}
			if ( emit ) {
				for ( c = 0; c < 3; c++ ) {
					double v = P[c] / BLADE_EMIT_SCALE;

					rgb[c] = sqrt( v < 0 ? 0 : ( v > 1 ? 1 : v ) );
				}
			} else if ( p.kind == 1 ) {
				// one of five overlapping fins: a fifth of the depth of five times its light
				double n[3], d[3];

				for ( c = 0; c < 3; c++ ) {
					n[c] = BLADE_FIN_SHARE * P[c];
				}
				Blade_Depth( n, d );
				for ( c = 0; c < 3; c++ ) {
					rgb[c] = 1 - exp( -d[c] / BLADE_FIN_SHARE );
				}
			} else {
				Blade_Film( P, rgb );
			}
			for ( x = 0; x < repeat; x++ ) {
				byte *o = out + ( i * repeat + x ) * 4;

				o[0] = Blade_Byte( rgb[0] );
				o[1] = Blade_Byte( rgb[1] );
				o[2] = Blade_Byte( rgb[2] );
				o[3] = Blade_Byte( alpha );
			}
		}
	} else if ( p.channels >= 4 ) {
		double	b0[3], top;
		int		best = 0;

		// where the bloom is strongest: its hue, and the channel its strength is counted in
		for ( c = 0; c < 3; c++ ) {
			b0[c] = p.extra[0] * outer[c] + p.extra[1] * inner[c];
			if ( b0[c] > b0[best] ) {
				best = c;
			}
		}
		top = b0[best] > 1e-9 ? b0[best] : 1e-9;
		if ( p.kind == 3 ) {
			double	*table = (double *)ri.Malloc( ( BLADE_DEPTH_STEPS + 1 ) * 3 * sizeof( double ), TAG_TEMP_WORKSPACE, qfalse );
			double	*xs = (double *)ri.Malloc( ( BLADE_DEPTH_STEPS + 1 ) * sizeof( double ), TAG_TEMP_WORKSPACE, qfalse );
			const double	span = log( 200.0 / 1e-3 );

			for ( i = 0; i <= BLADE_DEPTH_STEPS; i++ ) {
				double v[3];

				xs[i] = i ? 1e-3 * exp( span * ( i - 1 ) / ( BLADE_DEPTH_STEPS - 1 ) ) : 0.0;
				for ( c = 0; c < 3; c++ ) {
					v[c] = xs[i] * b0[c] / top;
				}
				Blade_Depth( v, table + 3 * i );
			}
			for ( i = 0; i < w * h; i++ ) {
				const float	*t = p.data + i * p.channels;
				double		H = t[0] * outer[best] + t[1] * inner[best];
				double		own = t[2] * outer[best] + t[3] * inner[best];
				double		share = H > 1e-6 ? own / H : 0.0, f;
				int			k;
				byte		*o = out + i * 4;

				// the table's place for H: straight between its entries, as the baker reads it
				if ( H <= 0 ) {
					k = 0;
					f = 0;
				} else if ( H < 1e-3 ) {
					k = 0;
					f = H / 1e-3;
				} else {
					double at = log( H / 1e-3 ) / span * ( BLADE_DEPTH_STEPS - 1 );

					k = 1 + (int)at;
					if ( k >= BLADE_DEPTH_STEPS ) {
						k = BLADE_DEPTH_STEPS - 1;
					}
					f = ( H - xs[k] ) / ( xs[k + 1] - xs[k] );
					f = f < 0 ? 0 : ( f > 1 ? 1 : f );
				}
				for ( c = 0; c < 3; c++ ) {
					double depth = table[3 * k + c] + f * ( table[3 * ( k + 1 ) + c] - table[3 * k + c] );

					o[c] = Blade_Byte( 1 - exp( -depth * share ) );
				}
				o[3] = 0;
			}
			ri.Free( xs );
			ri.Free( table );
		} else {
			// the still blade: what the bloom adds over the tonemapped blade, as a screen blend. Where the
			// blade's core is white already that is 0 / 0: the ridge around the core is spread inward there.
			float	*disp = (float *)ri.Malloc( w * h * 3 * sizeof( float ), TAG_TEMP_WORKSPACE, qfalse );
			float	*fill = (float *)ri.Malloc( w * h * 3 * sizeof( float ), TAG_TEMP_WORKSPACE, qfalse );
			float	*temp = (float *)ri.Malloc( w * h * 3 * sizeof( float ), TAG_TEMP_WORKSPACE, qfalse );
			float	*weight = (float *)ri.Malloc( w * h * sizeof( float ), TAG_TEMP_WORKSPACE, qfalse );
			static const double	sigma[2] = { 0.7, 1.2 };		// rows, columns
			int		pass;

			for ( i = 0; i < w * h; i++ ) {
				const float	*t = p.data + i * p.channels;
				double		C[3], CB[3], T0[3], T1[3], most = 0, wg;

				for ( c = 0; c < 3; c++ ) {
					C[c] = t[0] * outer[c] + t[1] * inner[c];
					CB[c] = C[c] + t[2] * outer[c] + t[3] * inner[c];
				}
				Blade_Film( C, T0 );
				Blade_Film( CB, T1 );
				for ( c = 0; c < 3; c++ ) {
					double left = 1 - T0[c], d = ( T1[c] - T0[c] ) / ( left > 1e-3 ? left : 1e-3 );

					disp[i * 3 + c] = (float)( d < 0 ? 0 : ( d > 1 ? 1 : d ) );
					if ( T0[c] > most ) {
						most = T0[c];
					}
				}
				wg = ( 1 - most ) / 0.6;
				wg = wg < 0 ? 0 : ( wg > 1 ? 1 : wg );
				weight[i] = (float)( wg * wg );
			}
			// the largest value around, then a light blur (rows, then columns)
			for ( y = 0; y < h; y++ ) {
				for ( x = 0; x < w; x++ ) {
					for ( c = 0; c < 3; c++ ) {
						float	m = 0;
						int		dy, dx;

						for ( dy = -BLADE_CORE_ROWS; dy <= BLADE_CORE_ROWS; dy++ ) {
							int yy = y + dy < 0 ? 0 : ( y + dy >= h ? h - 1 : y + dy );

							for ( dx = -BLADE_CORE_COLS; dx <= BLADE_CORE_COLS; dx++ ) {
								int		xx = x + dx < 0 ? 0 : ( x + dx >= w ? w - 1 : x + dx );
								float	v = disp[( yy * w + xx ) * 3 + c];

								if ( v > m ) {
									m = v;
								}
							}
						}
						fill[( y * w + x ) * 3 + c] = m;
					}
				}
			}
			for ( pass = 0; pass < 2; pass++ ) {
				int		radius = (int)( 4.0 * sigma[pass] + 0.5 ), k;
				double	kernel[16], sum = 0;
				float	*src = pass ? temp : fill, *dst = pass ? fill : temp;

				for ( k = -radius; k <= radius; k++ ) {
					kernel[k + radius] = exp( -0.5 * k * k / ( sigma[pass] * sigma[pass] ) );
					sum += kernel[k + radius];
				}
				for ( y = 0; y < h; y++ ) {
					for ( x = 0; x < w; x++ ) {
						for ( c = 0; c < 3; c++ ) {
							double acc = 0;

							for ( k = -radius; k <= radius; k++ ) {
								int yy = pass ? y : y + k, xx = pass ? x + k : x;

								yy = yy < 0 ? 0 : ( yy >= h ? h - 1 : yy );
								xx = xx < 0 ? 0 : ( xx >= w ? w - 1 : xx );
								acc += kernel[k + radius] * src[( yy * w + xx ) * 3 + c];
							}
							dst[( y * w + x ) * 3 + c] = (float)( acc / sum );
						}
					}
				}
			}
			for ( i = 0; i < w * h; i++ ) {
				byte *o = out + i * 4;

				for ( c = 0; c < 3; c++ ) {
					float d = disp[i * 3 + c], f = fill[i * 3 + c] > d ? fill[i * 3 + c] : d;

					o[c] = Blade_Byte( weight[i] * d + ( 1 - weight[i] ) * f );
				}
				o[3] = 0;
			}
			ri.Free( weight );
			ri.Free( temp );
			ri.Free( fill );
			ri.Free( disp );
		}
	} else {
		memset( out, 0, w * repeat * h * 4 );
	}
	ri.Free( p.data );
	*pic = out;
	*width = w * repeat;
	*height = h;
	*format = PXF_RGBA;
}

#else

void R_SaberStyle_Init( void ) {}
const char *R_SaberStyle_ShaderText( const char *name ) { return NULL; }

#endif // !DEDICATED
