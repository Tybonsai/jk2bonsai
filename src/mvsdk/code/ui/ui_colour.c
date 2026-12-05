/*
===========================================================================
The colour picker

A colour chosen as in a painting program: a round disc (the hue around it, paler toward the
middle), a bar for the brightness beside it, a slider with its number for each of red, green and
blue and of hue, saturation and brightness, and some given colours to start from. All of them show
the same colour: moving one moves the others.

UI_Colour_Panel draws one in a rectangle and reads the mouse as it does (the menu system gives an
owner draw no mouse events of its own). Two things use it:

  ownerdraw UI_COLOUR_SABER   the lightsaber's colour (the SABER COLOR pop-up): without the
                              brightness, a blade is always at full strength; JK2's six colours
                              to start from. It moves ui_saberR, G and B, which the swatch there
                              (ui_main.c, UI_SABERSWATCH) writes to the userinfo.
  the name editor             the colour of the selected letters (ui_nameedit.c)

The disc is the picture gfx/colour/disc (tools/ui-art/make_colour_disc.py), darkened to the
brightness chosen.
===========================================================================
*/
#include "ui_local.h"

#define CP_FONT			2
#define CP_SCALE		0.55f
#define CP_ROW			15.0f
#define CP_BAR			9.0f			// the brightness bar's width
#define CP_STEPS		24				// the pieces a bar's colours are drawn in
#define CP_SWATCH		13.0f

static qhandle_t	cpDisc, cpDot;

static void CP_Colour( vec4_t out, float r, float g, float b, float a ) {
	out[0] = r;
	out[1] = g;
	out[2] = b;
	out[3] = a;
}

// menu units across for one down that is as long on the screen
static float CP_XF( void ) {
	return ( uiInfo.uiDC.glconfig.vidWidth > 0 && uiInfo.uiDC.glconfig.vidHeight > 0 )
		? ( uiInfo.uiDC.glconfig.vidHeight * (float)SCREEN_WIDTH ) / ( uiInfo.uiDC.glconfig.vidWidth * (float)SCREEN_HEIGHT ) : 1.0f;
}

static qboolean CP_CursorIn( float x, float y, float w, float h ) {
	float cx = uiInfo.uiDC.cursorx, cy = uiInfo.uiDC.cursory;

	return (qboolean)( cx >= x && cx < x + w && cy >= y && cy < y + h );
}

static float CP_Clamp( float v ) {
	return v < 0 ? 0 : ( v > 1 ? 1 : v );
}

// hue (a turn, 0 to 1), saturation and brightness (0 to 1) as red, green and blue (0 to 255)
void UI_Colour_FromHSV( float h, float s, float v, int rgb[3] ) {
	float	f, p, q, t, r, g, b;
	int		i;

	h -= (int)h;
	if ( h < 0 ) {
		h += 1.0f;
	}
	h *= 6.0f;
	i = (int)h;
	f = h - i;
	p = v * ( 1.0f - s );
	q = v * ( 1.0f - s * f );
	t = v * ( 1.0f - s * ( 1.0f - f ) );
	switch ( i % 6 ) {
	case 0:		r = v; g = t; b = p; break;
	case 1:		r = q; g = v; b = p; break;
	case 2:		r = p; g = v; b = t; break;
	case 3:		r = p; g = q; b = v; break;
	case 4:		r = t; g = p; b = v; break;
	default:	r = v; g = p; b = q; break;
	}
	rgb[0] = (int)( r * 255.0f + 0.5f );
	rgb[1] = (int)( g * 255.0f + 0.5f );
	rgb[2] = (int)( b * 255.0f + 0.5f );
}

// the other way. A grey has no hue and black no saturation: those stay what they were
void UI_Colour_ToHSV( const int rgb[3], float *h, float *s, float *v ) {
	int		max = rgb[0] > rgb[1] ? ( rgb[0] > rgb[2] ? rgb[0] : rgb[2] ) : ( rgb[1] > rgb[2] ? rgb[1] : rgb[2] );
	int		min = rgb[0] < rgb[1] ? ( rgb[0] < rgb[2] ? rgb[0] : rgb[2] ) : ( rgb[1] < rgb[2] ? rgb[1] : rgb[2] );
	float	d = (float)( max - min ), hue;

	*v = max / 255.0f;
	if ( max == 0 ) {
		return;
	}
	*s = d / max;
	if ( max == min ) {
		return;
	}
	if ( max == rgb[0] ) {
		hue = ( rgb[1] - rgb[2] ) / d;
	} else if ( max == rgb[1] ) {
		hue = 2.0f + ( rgb[2] - rgb[0] ) / d;
	} else {
		hue = 4.0f + ( rgb[0] - rgb[1] ) / d;
	}
	hue /= 6.0f;
	if ( hue < 0 ) {
		hue += 1.0f;
	}
	*h = hue;
}

void UI_Colour_Set( colourPick_t *p, const int rgb[3] ) {
	p->rgb[0] = rgb[0];
	p->rgb[1] = rgb[1];
	p->rgb[2] = rgb[2];
	UI_Colour_ToHSV( rgb, &p->h, &p->s, &p->v );
	p->hold = 0;
}

static void CP_Text( float x, float y, const vec4_t colour, const char *text ) {
	uiInfo.uiDC.drawText( x, y, CP_SCALE, colour, text, 0, 0, ITEM_TEXTSTYLE_NORMAL, CP_FONT );
}

// a round mark: dark around the colour it stands on
static void CP_Mark( float cx, float cy, float size, const int rgb[3] ) {
	vec4_t	colour;
	float	xf = CP_XF();

	CP_Colour( colour, 0, 0, 0, 0.9f );
	trap_R_SetColor( colour );
	UI_DrawHandlePic( cx - ( size + 3 ) * xf * 0.5f, cy - ( size + 3 ) * 0.5f, ( size + 3 ) * xf, size + 3, cpDot );
	CP_Colour( colour, 1, 1, 1, 1 );
	trap_R_SetColor( colour );
	UI_DrawHandlePic( cx - ( size + 1 ) * xf * 0.5f, cy - ( size + 1 ) * 0.5f, ( size + 1 ) * xf, size + 1, cpDot );
	CP_Colour( colour, rgb[0] / 255.0f, rgb[1] / 255.0f, rgb[2] / 255.0f, 1 );
	trap_R_SetColor( colour );
	UI_DrawHandlePic( cx - ( size - 2 ) * xf * 0.5f, cy - ( size - 2 ) * 0.5f, ( size - 2 ) * xf, size - 2, cpDot );
	trap_R_SetColor( NULL );
}

// what a slider's value is in the colour as it is: 0 to 1
static float CP_SliderAt( const colourPick_t *p, int n ) {
	switch ( n ) {
	case 0:
	case 1:
	case 2:
		return p->rgb[n] / 255.0f;
	case 3:
		return p->h;
	case 4:
		return p->s;
	default:
		return p->v;
	}
}

// the colour with slider n at t
static void CP_SliderColour( const colourPick_t *p, int n, float t, qboolean bright, int rgb[3] ) {
	rgb[0] = p->rgb[0];
	rgb[1] = p->rgb[1];
	rgb[2] = p->rgb[2];
	switch ( n ) {
	case 0:
	case 1:
	case 2:
		rgb[n] = (int)( t * 255.0f + 0.5f );
		break;
	case 3:
		UI_Colour_FromHSV( t, 1.0f, 1.0f, rgb );		// the hues as they are, whatever is chosen
		break;
	case 4:
		UI_Colour_FromHSV( p->h, t, bright ? p->v : 1.0f, rgb );
		break;
	default:
		UI_Colour_FromHSV( p->h, p->s, t, rgb );
		break;
	}
}

/*
Draws the picker in the rectangle and moves it with the mouse. swatches: numSwatches colours, three
numbers each. Answers 0, 1 when the colour changed, or 2 and a swatch's number when that was clicked
(the colour is the swatch's then).
*/
int UI_Colour_Panel( colourPick_t *p, float x, float y, float w, float h, int flags, const vec4_t accent, qboolean active,
		const int *swatches, int numSwatches ) {
	static const char	*labels[6] = { "R", "G", "B", "H", "S", "V" };
	static const int	tops[6] = { 255, 255, 255, 360, 100, 100 };
	qboolean	bright = (qboolean)( ( flags & COLOUR_BRIGHT ) != 0 ), down, pressed;
	float		xf = CP_XF(), discH, discW, cx, cy, sx, trackX, trackW, rowsY, swY, mx, my;
	vec4_t		colour;
	int			rows = bright ? 6 : 5, result = 0, i, n, rgb[3], full[3];

	if ( !cpDisc ) {
		cpDisc = trap_R_RegisterShaderNoMip( "gfx/colour/disc" );
		cpDot = trap_R_RegisterShaderNoMip( "gfx/music/dot" );
	}
	pressed = UI_List_Pressed( &down );
	if ( uiInfo.uiDC.realTime - p->drawn > 250 ) {
		p->hold = 0;					// it was not showing: nothing is held,
		p->waitUp = down;				// and the click that brought it up is not a click in it
	}
	p->drawn = uiInfo.uiDC.realTime;
	if ( p->waitUp ) {
		if ( !down ) {
			p->waitUp = qfalse;
		}
		active = qfalse;
		pressed = qfalse;
	}
	if ( !down || !active ) {
		p->hold = 0;
	}
	mx = uiInfo.uiDC.cursorx;
	my = uiInfo.uiDC.cursory;

	// where everything is
	discH = h;
	discW = discH * xf;
	cx = x + discW * 0.5f;
	cy = y + discH * 0.5f;
	sx = x + discW + 8;
	if ( bright ) {
		sx += CP_BAR + 8;
	}
	trackX = sx + 12;
	trackW = x + w - 28 - trackX;
	rowsY = y + ( h - rows * CP_ROW - 6 - CP_SWATCH ) * 0.5f;
	if ( rowsY < y ) {
		rowsY = y;
	}
	swY = rowsY + rows * CP_ROW + 6;

	// what the mouse takes hold of
	if ( active && pressed && !p->hold ) {
		float dx = ( mx - cx ) / ( discW * 0.5f ), dy = ( my - cy ) / ( discH * 0.5f );

		if ( dx * dx + dy * dy <= 1.08f ) {
			p->hold = 1;
		} else if ( bright && CP_CursorIn( x + discW + 5, y, CP_BAR + 6, discH ) ) {
			p->hold = 2;
		} else {
			for ( i = 0; i < rows; i++ ) {
				if ( CP_CursorIn( trackX - 4, rowsY + i * CP_ROW, trackW + 8, CP_ROW ) ) {
					p->hold = 3 + i;
				}
			}
			for ( i = 0; i < numSwatches; i++ ) {
				if ( CP_CursorIn( sx + i * ( CP_SWATCH + 3 ) * xf, swY, CP_SWATCH * xf, CP_SWATCH ) ) {
					UI_Colour_Set( p, &swatches[i * 3] );
					result = 2 + i;
				}
			}
		}
	}
	// ... and moves
	if ( p->hold == 1 ) {
		float dx = ( mx - cx ) / ( discW * 0.5f ), dy = ( my - cy ) / ( discH * 0.5f );
		float r = sqrt( dx * dx + dy * dy );

		if ( r > 0.001f ) {
			p->h = atan2( -dy, dx ) / ( 2.0f * M_PI );
			if ( p->h < 0 ) {
				p->h += 1.0f;
			}
		}
		p->s = r > 1.0f ? 1.0f : r;
		if ( !bright ) {
			p->v = 1.0f;
		}
		UI_Colour_FromHSV( p->h, p->s, p->v, p->rgb );
		result = 1;
	} else if ( p->hold == 2 ) {
		p->v = CP_Clamp( 1.0f - ( my - y ) / discH );
		UI_Colour_FromHSV( p->h, p->s, p->v, p->rgb );
		result = 1;
	} else if ( p->hold >= 3 ) {
		float t = CP_Clamp( ( mx - trackX ) / trackW );

		n = p->hold - 3;
		if ( n < 3 ) {
			p->rgb[n] = (int)( t * 255.0f + 0.5f );
			UI_Colour_ToHSV( p->rgb, &p->h, &p->s, &p->v );
		} else {
			if ( n == 3 ) {
				p->h = t > 0.9999f ? 0.9999f : t;
			} else if ( n == 4 ) {
				p->s = t;
			} else {
				p->v = t;
			}
			if ( !bright ) {
				p->v = 1.0f;
			}
			UI_Colour_FromHSV( p->h, p->s, p->v, p->rgb );
		}
		result = 1;
	}

	// the disc, as bright as the colour is
	CP_Colour( colour, bright ? p->v : 1.0f, bright ? p->v : 1.0f, bright ? p->v : 1.0f, 1 );
	trap_R_SetColor( colour );
	UI_DrawHandlePic( x, y, discW, discH, cpDisc );
	trap_R_SetColor( NULL );
	CP_Mark( cx + cos( p->h * 2.0f * M_PI ) * p->s * discW * 0.5f, cy - sin( p->h * 2.0f * M_PI ) * p->s * discH * 0.5f, 8, p->rgb );

	// the brightness: from the colour at its full down to black
	if ( bright ) {
		float bx = x + discW + 8, stepH = discH / CP_STEPS;

		UI_Colour_FromHSV( p->h, p->s, 1.0f, full );
		for ( i = 0; i < CP_STEPS; i++ ) {
			float t = 1.0f - ( i + 0.5f ) / CP_STEPS;

			CP_Colour( colour, full[0] / 255.0f * t, full[1] / 255.0f * t, full[2] / 255.0f * t, 1 );
			uiInfo.uiDC.fillRect( bx, y + i * stepH, CP_BAR, stepH + 0.5f, colour );
		}
		CP_Colour( colour, 1, 1, 1, 0.35f );
		uiInfo.uiDC.drawRect( bx - 1, y - 1, CP_BAR + 2, discH + 2, 1, colour );
		CP_Colour( colour, 0, 0, 0, 0.9f );
		uiInfo.uiDC.fillRect( bx - 3, y + ( 1.0f - p->v ) * discH - 2.5f, CP_BAR + 6, 5, colour );
		CP_Colour( colour, 1, 1, 1, 1 );
		uiInfo.uiDC.fillRect( bx - 2, y + ( 1.0f - p->v ) * discH - 1.5f, CP_BAR + 4, 3, colour );
	}

	// the sliders: each bar shows what moving it gives
	for ( n = 0; n < rows; n++ ) {
		float		ry = rowsY + n * CP_ROW, at = CP_SliderAt( p, n ), stepW = trackW / CP_STEPS, kx;
		qboolean	hover = (qboolean)( p->hold == 3 + n || ( active && !p->hold && CP_CursorIn( trackX - 4, ry, trackW + 8, CP_ROW ) ) );
		const char	*number;

		CP_Colour( colour, 1, 1, 1, hover ? 1.0f : 0.75f );
		CP_Text( sx, ry + 1, colour, labels[n] );
		for ( i = 0; i < CP_STEPS; i++ ) {
			CP_SliderColour( p, n, ( i + 0.5f ) / CP_STEPS, bright, rgb );
			CP_Colour( colour, rgb[0] / 255.0f, rgb[1] / 255.0f, rgb[2] / 255.0f, 1 );
			uiInfo.uiDC.fillRect( trackX + i * stepW, ry + 4, stepW + 0.5f, 7, colour );
		}
		CP_Colour( colour, 1, 1, 1, hover ? 0.7f : 0.3f );
		uiInfo.uiDC.drawRect( trackX - 1, ry + 3, trackW + 2, 9, 1, colour );
		kx = trackX + at * trackW;
		CP_Colour( colour, 0, 0, 0, 0.9f );
		uiInfo.uiDC.fillRect( kx - 2.5f, ry + 1, 5, 13, colour );
		if ( hover ) {
			CP_Colour( colour, accent[0], accent[1], accent[2], 1 );
		} else {
			CP_Colour( colour, 1, 1, 1, 1 );
		}
		uiInfo.uiDC.fillRect( kx - 1.5f, ry + 2, 3, 11, colour );
		number = va( "%i", (int)( at * tops[n] + 0.5f ) );
		CP_Colour( colour, 1, 1, 1, hover ? 1.0f : 0.75f );
		CP_Text( x + w - uiInfo.uiDC.textWidth( number, CP_SCALE, CP_FONT ), ry + 1, colour, number );
	}

	// the given colours
	for ( i = 0; i < numSwatches; i++ ) {
		const int	*sw = &swatches[i * 3];
		float		bx = sx + i * ( CP_SWATCH + 3 ) * xf;
		qboolean	is = (qboolean)( sw[0] == p->rgb[0] && sw[1] == p->rgb[1] && sw[2] == p->rgb[2] );
		qboolean	hover = (qboolean)( active && !p->hold && CP_CursorIn( bx, swY, CP_SWATCH * xf, CP_SWATCH ) );

		CP_Colour( colour, sw[0] / 255.0f, sw[1] / 255.0f, sw[2] / 255.0f, 1 );
		uiInfo.uiDC.fillRect( bx, swY, CP_SWATCH * xf, CP_SWATCH, colour );
		if ( is ) {
			CP_Colour( colour, accent[0], accent[1], accent[2], 1 );
		} else {
			CP_Colour( colour, 1, 1, 1, hover ? 0.9f : 0.35f );
		}
		uiInfo.uiDC.drawRect( bx - 1, swY - 1, CP_SWATCH * xf + 2, CP_SWATCH + 2, 1, colour );
	}
	return result;
}

/*
The lightsaber's colour. The three numbers are ui_saberR, G and B, as the pop-up's script reads them
from the userinfo; the swatch above it writes them back when they move. One of JK2's six is that
colour as JK2 has it, not a colour of the player's own.
*/
void UI_Colour_DrawSaber( float x, float y, float w, float h ) {
	static colourPick_t	pick;
	vec4_t		accent;
	itemDef_t	*item = UI_List_Item( UI_COLOUR_SABER, accent );
	int			rgb[3], six[NUM_SABER_COLORS * 3], i, result;

	if ( item ) {
		x = item->window.rect.x;
		y = item->window.rect.y;
		w = item->window.rect.w;
		h = item->window.rect.h;
	}
	rgb[0] = (int)( trap_Cvar_VariableValue( "ui_saberR" ) + 0.5f );
	rgb[1] = (int)( trap_Cvar_VariableValue( "ui_saberG" ) + 0.5f );
	rgb[2] = (int)( trap_Cvar_VariableValue( "ui_saberB" ) + 0.5f );
	for ( i = 0; i < 3; i++ ) {
		rgb[i] = rgb[i] < 0 ? 0 : ( rgb[i] > 255 ? 255 : rgb[i] );
	}
	if ( rgb[0] != pick.rgb[0] || rgb[1] != pick.rgb[1] || rgb[2] != pick.rgb[2] ) {
		int hold = pick.hold;

		UI_Colour_Set( &pick, rgb );		// set by the pop-up's script, or typed
		pick.hold = hold;
	}
	for ( i = 0; i < NUM_SABER_COLORS; i++ ) {
		UI_SaberSixColor( i, &six[i * 3] );
	}
	result = UI_Colour_Panel( &pick, x, y, w, h, 0, accent, UI_List_Active(), six, NUM_SABER_COLORS );
	if ( result >= 2 ) {
		UI_SaberPreset( result - 2 );
	} else if ( result == 1 ) {
		trap_Cvar_SetValue( "ui_saberR", pick.rgb[0] );
		trap_Cvar_SetValue( "ui_saberG", pick.rgb[1] );
		trap_Cvar_SetValue( "ui_saberB", pick.rgb[2] );
	}
}
