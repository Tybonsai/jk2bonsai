/*
===========================================================================
The name editor

The EDIT NAME pop-up (ui/jk2mv/model/edit_name.txt), opened by a click on a menu's name field
(ui_shared.c). It shows the name as other players will see it, with a caret and a selection, and
under it three things to change it with:

  Emoji     every emoji by category (gfx/emoji/emoji.txt); a click puts one in. Typing its code,
            :fire:, does the same.
  Colour    the colour of the selected letters, or of what is typed next: any colour (ui_colour.c)
  Font      one font for the whole name

JK2 itself knows eight colours for a name (the codes ^0 to ^7) and no fonts. The name keeps such a
code wherever the colour changes, the nearest of the eight, which is what a player on another
engine sees (the line "Other engines see" shows that). The colours as chosen and the font go in the
userinfo's color1 after JK2's lightsaber colour, where every server passes them on:
"<number>f<font>n<rrggbb>..." (src/client/cl_names.cpp), one colour for each code of the name.

A name has NE_MAX characters as a server keeps it, and every colour code takes two of them and an
emoji its code's length: the pop-up counts them.

  ownerdraw UI_NAMEEDIT             all of it but the Done and Cancel buttons
  uiScript nameEdit start           reads the name (the menu's ui_Name) and its colours
  uiScript nameEdit done            keeps it: ui_Name, name and color1
  uiScript nameEdit panel <name>    emoji, colour, font or none
  uiScript nameEdit select <a> <b>  the letters from a up to b, as a drag does (test scripts)
  uiScript nameEdit colour <r> <g> <b>, font <0-3>, emoji <code>
===========================================================================
*/
#include "ui_local.h"

#define NE_MAX			35				// MAX_NETNAME - 1
#define NE_CODE			28				// an emoji's code with its colons and the end
#define NE_EMOJI		512
#define NE_CATS			16
#define NE_COLOURS		16				// colours a name can carry (NAME_STYLE_COLOURS of the engine)
#define NE_FONT			2
#define NE_SCALE		0.55f
#define NE_FONTS		4
#define NE_BOX			38.0f			// the name's box
#define NE_BAR			18.0f			// the buttons under it
#define NE_CELL			22.0f			// an emoji in the picker

typedef struct {
	char	text[NE_CODE];				// a character, or an emoji's code with its colons
	int		emoji;						// its number in the list + 1; 0: a character
	int		rgb[3];
} neElem_t;

// the eight colours of JK2's codes (g_color_table)
static const int	neTable[8][3] = {
	{ 0, 0, 0 }, { 255, 0, 0 }, { 0, 255, 0 }, { 255, 255, 0 }, { 0, 0, 255 }, { 0, 255, 255 }, { 255, 0, 255 }, { 255, 255, 255 }
};
// ... as the picker offers them (without black, which servers take out of a name)
static const int	neSwatches[7 * 3] = {
	255, 255, 255,  255, 0, 0,  255, 255, 0,  0, 255, 0,  0, 255, 255,  0, 0, 255,  255, 0, 255
};
// the fonts by name, as the renderer has them (tr_font.cpp, nameStyleFonts): 0 is the font of the text a name stands in
static const char	*neFontFiles[NE_FONTS] = { "", "ergoec", "anewhope", "ocr_a" };
static const char	*neFontLabels[NE_FONTS] = { "The game's own", "Ergo", "A New Hope", "OCR-A" };
static const char	*neFontNotes[NE_FONTS] = {
	"The font of wherever the name shows, as on other engines",
	"The menus' font, everywhere",
	"The font of the titles",
	"The font of the small print",
};

static neElem_t		neElems[NE_MAX + 1], neSaved[NE_MAX + 1];
static int			neCount, neSavedCount, neSavedCaret, neSavedAnchor;
static int			neCaret, neAnchor;				// the selection is between them
static int			neFont;
static int			neTyping[3] = { 255, 255, 255 };
static int			nePanel = 1;					// 0 none, 1 emoji, 2 colour, 3 font
static int			neCat, neScroll;
static qboolean		neDragging, neSelecting, neOnTop, neWaitUp;
static int			neDrawn, neNoteTime;
static const char	*neNote = "";
static colourPick_t	nePick;
static rectDef_t	neGrid;
static qhandle_t	neFontHandles[NE_FONTS];

static char			neEmojiName[NE_EMOJI][NE_CODE - 2];
static qhandle_t	neEmojiShader[NE_EMOJI];
static int			neEmojiCount;
static struct {
	char	name[16];
	int		first, count;
} neCats[NE_CATS];
static int			neCatCount;
static qboolean		neEmojiLoaded;

extern int MenuFontToHandle( int iMenuFont );

static void NE_Colour( vec4_t out, float r, float g, float b, float a ) {
	out[0] = r;
	out[1] = g;
	out[2] = b;
	out[3] = a;
}

static float NE_XF( void ) {
	return ( uiInfo.uiDC.glconfig.vidWidth > 0 && uiInfo.uiDC.glconfig.vidHeight > 0 )
		? ( uiInfo.uiDC.glconfig.vidHeight * (float)SCREEN_WIDTH ) / ( uiInfo.uiDC.glconfig.vidWidth * (float)SCREEN_HEIGHT ) : 1.0f;
}

static qboolean NE_CursorIn( float x, float y, float w, float h ) {
	float cx = uiInfo.uiDC.cursorx, cy = uiInfo.uiDC.cursory;

	return (qboolean)( cx >= x && cx < x + w && cy >= y && cy < y + h );
}

static void NE_Text( float x, float y, const vec4_t colour, const char *text ) {
	uiInfo.uiDC.drawText( x, y, NE_SCALE, colour, text, 0, 0, ITEM_TEXTSTYLE_NORMAL, NE_FONT );
}

static float NE_TextWidth( const char *text ) {
	return uiInfo.uiDC.textWidth( text, NE_SCALE, NE_FONT );
}

// text in a font of the renderer's, by its handle
static void NE_FontText( float x, float y, float scale, const vec4_t colour, const char *text, int font ) {
	UI_WideScreenMode( qtrue );
	trap_R_Font_DrawString( x * uiInfo.screenXFactorInv, y * uiInfo.screenYFactorInv, text, colour, font, -1, scale );
	UI_WideScreenMode( qfalse );
}

static float NE_FontWidth( const char *text, float scale, int font ) {
	float w;

	UI_WideScreenMode( qtrue );
	w = trap_R_Font_StrLenPixels( text, font, scale ) * uiInfo.screenXFactor;
	UI_WideScreenMode( qfalse );
	return w;
}

static float NE_FontHeight( float scale, int font ) {
	float h;

	UI_WideScreenMode( qtrue );
	h = trap_R_Font_HeightPixels( font, scale ) * uiInfo.screenYFactor;
	UI_WideScreenMode( qfalse );
	return h;
}

static int NE_FontHandle( int font ) {
	if ( font < 1 || font >= NE_FONTS ) {
		return MenuFontToHandle( NE_FONT );
	}
	if ( !neFontHandles[font] ) {
		neFontHandles[font] = trap_R_RegisterFont( neFontFiles[font] );
	}
	return neFontHandles[font] ? neFontHandles[font] : MenuFontToHandle( NE_FONT );
}

/*
===========================================================================
The emoji there are
===========================================================================
*/
static qboolean NE_NameChar( char c ) {
	return (qboolean)( ( c >= 'a' && c <= 'z' ) || ( c >= '0' && c <= '9' ) || c == '_' );
}

static int NE_FindEmoji( const char *name, int len ) {
	int i;

	if ( len < 1 || len >= NE_CODE - 2 ) {
		return -1;
	}
	for ( i = 0; i < neEmojiCount; i++ ) {
		if ( !Q_strncmp( neEmojiName[i], name, len ) && !neEmojiName[i][len] ) {
			return i;
		}
	}
	return -1;
}

static void NE_AddEmoji( const char *name ) {
	int len = (int)strlen( name ), i;

	if ( neEmojiCount >= NE_EMOJI || !neCatCount || len < 1 || len >= NE_CODE - 2 || NE_FindEmoji( name, len ) >= 0 ) {
		return;
	}
	for ( i = 0; i < len; i++ ) {
		if ( !NE_NameChar( name[i] ) ) {
			return;
		}
	}
	Q_strncpyz( neEmojiName[neEmojiCount], name, sizeof( neEmojiName[0] ) );
	neEmojiShader[neEmojiCount] = 0;
	neEmojiCount++;
	neCats[neCatCount - 1].count++;
}

static qboolean NE_AddCategory( const char *name ) {
	if ( neCatCount >= NE_CATS ) {
		return qfalse;
	}
	Q_strncpyz( neCats[neCatCount].name, name, sizeof( neCats[0].name ) );
	neCats[neCatCount].first = neEmojiCount;
	neCats[neCatCount].count = 0;
	neCatCount++;
	return qtrue;
}

// the categories of gfx/emoji/emoji.txt, then every picture there that none of them has
static void NE_LoadEmoji( void ) {
	static char		buf[16384];
	fileHandle_t	f;
	const char		*p, *token, *name;
	int				len, count, i;
	qboolean		more = qfalse;

	neEmojiLoaded = qtrue;
	neEmojiCount = 0;
	neCatCount = 0;
	len = trap_FS_FOpenFile( "gfx/emoji/emoji.txt", &f, FS_READ );
	if ( f ) {
		if ( len > 0 && len < (int)sizeof( buf ) ) {
			trap_FS_Read( buf, len, f );
			buf[len] = 0;
			p = buf;
			while ( p ) {
				token = COM_ParseExt( &p, qtrue );
				if ( !token[0] ) {
					break;
				}
				if ( Q_stricmp( token, "category" ) ) {
					continue;
				}
				token = COM_ParseExt( &p, qtrue );
				if ( !NE_AddCategory( token ) ) {
					break;
				}
				token = COM_ParseExt( &p, qtrue );		// {
				while ( p ) {
					token = COM_ParseExt( &p, qtrue );
					if ( !token[0] || token[0] == '}' ) {
						break;
					}
					NE_AddEmoji( token );
				}
			}
		}
		trap_FS_FCloseFile( f );
	}
	count = trap_FS_GetFileList( "gfx/emoji", ".tga", buf, sizeof( buf ) );
	for ( i = 0, name = buf; i < count; i++, name += len + 1 ) {
		char code[MAX_QPATH];

		len = (int)strlen( name );
		COM_StripExtension( name, code, sizeof( code ) );
		Q_strlwr( code );
		if ( !code[0] || (int)strlen( code ) >= NE_CODE - 2 || NE_FindEmoji( code, (int)strlen( code ) ) >= 0 ) {
			continue;
		}
		if ( !more ) {
			if ( !NE_AddCategory( neCatCount ? "More" : "Emoji" ) ) {
				break;
			}
			more = qtrue;
		}
		NE_AddEmoji( code );
	}
}

/*
===========================================================================
The name as letters and emoji, each with its colour
===========================================================================
*/
static int NE_Hex( char c ) {
	return ( c >= '0' && c <= '9' ) ? c - '0' : ( c >= 'a' && c <= 'f' ) ? c - 'a' + 10 : ( c >= 'A' && c <= 'F' ) ? c - 'A' + 10 : -1;
}

static qboolean NE_Same( const int a[3], const int b[3] ) {
	return (qboolean)( a[0] == b[0] && a[1] == b[1] && a[2] == b[2] );
}

static void NE_Copy( int to[3], const int from[3] ) {
	to[0] = from[0];
	to[1] = from[1];
	to[2] = from[2];
}

// the code of JK2's that is nearest a colour: white for a pale or dark one, else the one of its hue
static int NE_Nearest( const int rgb[3] ) {
	float	h = 0, s = 0, v = 0;
	int		turn;

	UI_Colour_ToHSV( rgb, &h, &s, &v );
	if ( s < 0.3f || v < 0.2f ) {
		return 7;
	}
	turn = (int)( h * 360.0f );
	if ( turn < 30 || turn >= 330 ) {
		return 1;
	}
	if ( turn < 90 ) {
		return 3;
	}
	if ( turn < 150 ) {
		return 2;
	}
	if ( turn < 210 ) {
		return 5;
	}
	return turn < 270 ? 4 : 6;
}

static void NE_Parse( const char *name, const char *color1 ) {
	int			listed[NE_COLOURS][3], numListed = 0, code = 0, cur[3], i, len;
	const char	*p = color1;

	while ( *p >= '0' && *p <= '9' ) {
		p++;
	}
	neFont = 0;
	if ( *p == 'f' && p[1] >= '1' && p[1] < '0' + NE_FONTS ) {
		neFont = p[1] - '0';
		p += 2;
	}
	if ( *p == 'n' ) {
		p++;
		while ( numListed < NE_COLOURS ) {
			int v[6];

			for ( i = 0; i < 6; i++ ) {
				v[i] = p[i] ? NE_Hex( p[i] ) : -1;
				if ( v[i] < 0 ) {
					break;
				}
			}
			if ( i < 6 ) {
				break;
			}
			listed[numListed][0] = v[0] * 16 + v[1];
			listed[numListed][1] = v[2] * 16 + v[3];
			listed[numListed][2] = v[4] * 16 + v[5];
			numListed++;
			p += 6;
		}
	}

	neCount = 0;
	NE_Copy( cur, neTable[7] );
	for ( p = name; *p && neCount < NE_MAX; ) {
		neElem_t *e = &neElems[neCount];

		if ( Q_IsColorString( p ) ) {
			NE_Copy( cur, code < numListed ? listed[code] : neTable[ColorIndex( p[1] )] );
			code++;
			p += 2;
			continue;
		}
		e->emoji = 0;
		if ( *p == ':' ) {
			for ( len = 0; len < NE_CODE - 3 && NE_NameChar( p[1 + len] ); len++ ) {
			}
			if ( p[1 + len] == ':' && ( i = NE_FindEmoji( p + 1, len ) ) >= 0 ) {
				Com_sprintf( e->text, sizeof( e->text ), ":%s:", neEmojiName[i] );
				e->emoji = i + 1;
				p += len + 2;
			}
		}
		if ( !e->emoji ) {
			e->text[0] = *p++;
			e->text[1] = 0;
		}
		NE_Copy( e->rgb, cur );
		neCount++;
	}
}

/*
The name as a server takes it and the rest for color1: a code where the colour changes (nothing
has a colour to change for an emoji or a space), "f<n>" for a font, and "n" with every colour as
chosen where one of them is not exactly its code's. Answers the name's length.
*/
static int NE_Encode( const neElem_t *elems, int count, int font, char *name, int nameSize, char *style, int styleSize ) {
	static const char	digits[] = "0123456789abcdef";
	int			cur[3], colours[NE_COLOURS][3], num = 0, i, k;
	qboolean	exact = qtrue;

	name[0] = 0;
	NE_Copy( cur, neTable[7] );
	for ( i = 0; i < count; i++ ) {
		const neElem_t *e = &elems[i];

		if ( !e->emoji && e->text[0] != ' ' && !NE_Same( e->rgb, cur ) ) {
			int code = NE_Nearest( e->rgb );

			Q_strcat( name, nameSize, va( "^%i", code ) );
			if ( num < NE_COLOURS ) {
				NE_Copy( colours[num], e->rgb );
				num++;
			}
			if ( !NE_Same( e->rgb, neTable[code] ) ) {
				exact = qfalse;
			}
			NE_Copy( cur, e->rgb );
		}
		Q_strcat( name, nameSize, e->text );
	}
	if ( style ) {
		style[0] = 0;
		if ( font > 0 && font < NE_FONTS ) {
			Q_strcat( style, styleSize, va( "f%i", font ) );
		}
		if ( !exact ) {
			char hex[8];

			Q_strcat( style, styleSize, "n" );
			for ( i = 0; i < num; i++ ) {			// (the QVM's sprintf has no %x)
				for ( k = 0; k < 3; k++ ) {
					hex[2 * k] = digits[colours[i][k] >> 4];
					hex[2 * k + 1] = digits[colours[i][k] & 15];
				}
				hex[6] = 0;
				Q_strcat( style, styleSize, hex );
			}
		}
	}
	return (int)strlen( name );
}

static int NE_Length( void ) {
	char name[NE_MAX * ( NE_CODE + 2 ) + 8];

	return NE_Encode( neElems, neCount, neFont, name, sizeof( name ), NULL, 0 );
}

static void NE_Save( void ) {
	memcpy( neSaved, neElems, sizeof( neSaved ) );
	neSavedCount = neCount;
	neSavedCaret = neCaret;
	neSavedAnchor = neAnchor;
}

static void NE_Restore( const char *why ) {
	memcpy( neElems, neSaved, sizeof( neElems ) );
	neCount = neSavedCount;
	neCaret = neSavedCaret;
	neAnchor = neSavedAnchor;
	neNote = why;
	neNoteTime = uiInfo.uiDC.realTime;
}

// the colour the picker shows and the next letter gets: the selection's first letter's, or the letter's before the caret
static void NE_CaretMoved( void ) {
	int from = neCaret < neAnchor ? neCaret : neAnchor;

	if ( neCaret != neAnchor ) {
		UI_Colour_Set( &nePick, neElems[from].rgb );
		return;
	}
	if ( neCaret > 0 ) {
		NE_Copy( neTyping, neElems[neCaret - 1].rgb );
	} else if ( neCount > 0 ) {
		NE_Copy( neTyping, neElems[0].rgb );
	}
	UI_Colour_Set( &nePick, neTyping );
}

static qboolean NE_DeleteSelection( void ) {
	int from = neCaret < neAnchor ? neCaret : neAnchor, to = neCaret < neAnchor ? neAnchor : neCaret;

	if ( from == to ) {
		return qfalse;
	}
	memmove( &neElems[from], &neElems[to], ( neCount - to ) * sizeof( neElems[0] ) );
	neCount -= to - from;
	neCaret = neAnchor = from;
	return qtrue;
}

// a character or an emoji (its number + 1) where the caret is, instead of the selection
static qboolean NE_Insert( const char *text, int emoji ) {
	neElem_t *e;

	NE_Save();
	NE_DeleteSelection();
	if ( neCount >= NE_MAX ) {
		NE_Restore( "The name is full." );
		return qfalse;
	}
	memmove( &neElems[neCaret + 1], &neElems[neCaret], ( neCount - neCaret ) * sizeof( neElems[0] ) );
	e = &neElems[neCaret];
	Q_strncpyz( e->text, text, sizeof( e->text ) );
	e->emoji = emoji;
	NE_Copy( e->rgb, neTyping );
	neCount++;
	neCaret++;
	neAnchor = neCaret;
	if ( NE_Length() > NE_MAX ) {
		NE_Restore( emoji ? "No room for it: an emoji takes its code's length of the name."
			: "The name is full: every colour and emoji takes some of its length." );
		return qfalse;
	}
	return qtrue;
}

static void NE_InsertEmoji( int index ) {
	if ( index >= 0 && index < neEmojiCount ) {
		NE_Insert( va( ":%s:", neEmojiName[index] ), index + 1 );
	}
}

// a colon was typed: the letters since the colon before it, if they are an emoji's code, become that emoji
static void NE_CodeTyped( void ) {
	char	code[NE_CODE];
	int		start, len = 0, i, found;

	for ( start = neCaret - 2; start >= 0; start-- ) {
		if ( neElems[start].emoji || !( NE_NameChar( neElems[start].text[0] ) || neElems[start].text[0] == ':' ) ) {
			return;
		}
		if ( neElems[start].text[0] == ':' ) {
			break;
		}
	}
	if ( start < 0 || neCaret - 2 - start >= NE_CODE - 2 ) {
		return;
	}
	for ( i = start + 1; i < neCaret - 1; i++ ) {
		code[len++] = neElems[i].text[0];
	}
	code[len] = 0;
	found = NE_FindEmoji( code, len );
	if ( found < 0 ) {
		return;
	}
	neAnchor = start;				// the code's letters, selected: the emoji instead of them
	NE_InsertEmoji( found );
}

static void NE_Type( int ch ) {
	char text[2];

	if ( ch < 32 || ch == 127 || ch > 255 || ch == '^' || ch == '"' || ch == '\\' || ch == ';' ) {
		return;				// colours are chosen here, not typed; the others end a setting or a userinfo value
	}
	if ( ch == ' ' && neCaret == 0 && neCaret == neAnchor ) {
		return;				// servers drop spaces at the start
	}
	text[0] = (char)ch;
	text[1] = 0;
	if ( NE_Insert( text, 0 ) && ch == ':' ) {
		NE_CodeTyped();
	}
}

static void NE_SetColour( const int rgb[3] ) {
	int from = neCaret < neAnchor ? neCaret : neAnchor, to = neCaret < neAnchor ? neAnchor : neCaret, i;

	NE_Copy( neTyping, rgb );
	if ( from == to ) {
		return;
	}
	NE_Save();
	for ( i = from; i < to; i++ ) {
		NE_Copy( neElems[i].rgb, rgb );
	}
	if ( NE_Length() > NE_MAX ) {
		NE_Restore( "No room for another colour: each change of colour takes two of the name's 35 characters." );
	}
}

static void NE_Open( void ) {
	char name[256], color1[256];

	if ( !neEmojiLoaded ) {
		NE_LoadEmoji();
	}
	trap_Cvar_VariableStringBuffer( "ui_Name", name, sizeof( name ) );
	if ( !name[0] ) {
		trap_Cvar_VariableStringBuffer( "name", name, sizeof( name ) );
	}
	trap_Cvar_VariableStringBuffer( "color1", color1, sizeof( color1 ) );
	NE_Parse( name, color1 );
	neCaret = neAnchor = neCount;
	neSelecting = qfalse;
	neDragging = qfalse;
	neScroll = 0;
	neNote = "";
	NE_Copy( neTyping, neTable[7] );
	NE_CaretMoved();
}

static void NE_Done( void ) {
	char	name[NE_MAX * ( NE_CODE + 2 ) + 8], style[32 + NE_COLOURS * 6];
	int		i;

	while ( neCount > 0 && !neElems[0].emoji && neElems[0].text[0] == ' ' ) {
		neCaret = 1;
		neAnchor = 0;
		NE_DeleteSelection();
	}
	for ( i = 0; i < neCount; i++ ) {
		if ( neElems[i].emoji || neElems[i].text[0] != ' ' ) {
			break;
		}
	}
	if ( i == neCount ) {
		return;					// nothing to call anyone: the name stays what it was
	}
	if ( NE_Encode( neElems, neCount, neFont, name, sizeof( name ), style, sizeof( style ) ) > NE_MAX ) {
		return;
	}
	trap_Cvar_Set( "ui_Name", name );
	trap_Cvar_Set( "name", name );
	UI_SetColor1( -1, style );
}

/*
===========================================================================
Drawing, and the mouse
===========================================================================
*/
static qboolean NE_Button( float x, float y, float w, const char *label, qboolean on, const vec4_t accent, qboolean active, qboolean pressed ) {
	qboolean	hover = (qboolean)( active && NE_CursorIn( x, y, w, NE_BAR ) );
	vec4_t		colour;

	if ( on ) {
		NE_Colour( colour, accent[0], accent[1], accent[2], 0.3f );
	} else {
		NE_Colour( colour, 1, 1, 1, hover ? 0.16f : 0.07f );
	}
	uiInfo.uiDC.fillRect( x, y, w, NE_BAR, colour );
	if ( on ) {
		NE_Colour( colour, accent[0], accent[1], accent[2], 0.9f );
	} else {
		NE_Colour( colour, 1, 1, 1, hover ? 0.6f : 0.3f );
	}
	uiInfo.uiDC.drawRect( x, y, w, NE_BAR, 1, colour );
	NE_Colour( colour, 1, 1, 1, on || hover ? 1.0f : 0.8f );
	NE_Text( x + ( w - NE_TextWidth( label ) ) * 0.5f, y + 3, colour, label );
	return (qboolean)( hover && pressed );
}

// the emoji of a category in rows, with a bar to scroll them where they are more than show
static void NE_DrawEmoji( float x, float y, float w, float h, const vec4_t accent, qboolean active, qboolean pressed ) {
	float	xf = NE_XF(), cellW = NE_CELL * xf, tx = x, gridY = y + 20, noteY = y + h - 12;
	vec4_t	colour, white;
	int		cols, rows, total, i, c, r, hover = -1;

	NE_Colour( white, 1, 1, 1, 1 );
	if ( !neCatCount ) {
		NE_Colour( colour, 1, 1, 1, 0.7f );
		NE_Text( x + 4, y + 24, colour, "There are no emoji in this game's packages." );
		return;
	}
	if ( neCat >= neCatCount ) {
		neCat = 0;
	}
	// the categories
	for ( i = 0; i < neCatCount; i++ ) {
		float		tw = NE_TextWidth( neCats[i].name ) + 10;
		qboolean	over = (qboolean)( active && !neDragging && NE_CursorIn( tx, y, tw, 16 ) );

		if ( over && pressed ) {
			neCat = i;
			neScroll = 0;
			trap_S_StartLocalSound( uiInfo.uiDC.Assets.menuEnterSound, CHAN_LOCAL_SOUND );
		}
		if ( i == neCat ) {
			NE_Colour( colour, accent[0], accent[1], accent[2], 1 );
			uiInfo.uiDC.fillRect( tx + 3, y + 15, tw - 6, 1, colour );
		} else {
			NE_Colour( colour, 1, 1, 1, over ? 1.0f : 0.65f );
		}
		NE_Text( tx + 5, y + 1, colour, neCats[i].name );
		tx += tw;
	}
	cols = (int)( ( w - 12 ) / cellW );
	if ( cols < 1 ) {
		cols = 1;
	}
	rows = (int)( ( noteY - 2 - gridY ) / NE_CELL );
	if ( rows < 1 ) {
		rows = 1;
	}
	total = ( neCats[neCat].count + cols - 1 ) / cols;
	neGrid.x = x;
	neGrid.y = gridY;
	neGrid.w = w;
	neGrid.h = rows * NE_CELL;
	UI_List_ScrollBar( x + w - 9, gridY, rows * NE_CELL, rows, total, &neScroll, &neDragging, accent, active );
	for ( r = 0; r < rows; r++ ) {
		for ( c = 0; c < cols; c++ ) {
			int		n = ( neScroll + r ) * cols + c, index;
			float	ex = x + c * cellW, ey = gridY + r * NE_CELL;

			if ( n >= neCats[neCat].count ) {
				break;
			}
			index = neCats[neCat].first + n;
			if ( !neEmojiShader[index] ) {
				neEmojiShader[index] = trap_R_RegisterShaderNoMip( va( "gfx/emoji/%s", neEmojiName[index] ) );
			}
			if ( active && !neDragging && NE_CursorIn( ex, ey, cellW, NE_CELL ) ) {
				hover = index;
				NE_Colour( colour, 1, 1, 1, 0.18f );
				uiInfo.uiDC.fillRect( ex, ey, cellW, NE_CELL, colour );
			}
			trap_R_SetColor( white );
			UI_DrawHandlePic( ex + 2 * xf, ey + 2, cellW - 4 * xf, NE_CELL - 4, neEmojiShader[index] );
			trap_R_SetColor( NULL );
		}
	}
	if ( hover >= 0 ) {
		// (letter by letter: the code in one piece would be drawn as its emoji)
		const char	*code = va( ":%s:", neEmojiName[hover] );
		float		cx = x + 4;
		char		one[2];

		NE_Colour( colour, 1, 1, 1, 0.8f );
		one[1] = 0;
		for ( i = 0; code[i]; i++ ) {
			one[0] = code[i];
			NE_Text( cx, noteY, colour, one );
			cx += NE_TextWidth( one );
		}
		if ( pressed ) {
			NE_InsertEmoji( hover );
			trap_S_StartLocalSound( uiInfo.uiDC.Assets.menuEnterSound, CHAN_LOCAL_SOUND );
		}
	} else {
		NE_Colour( colour, 1, 1, 1, 0.55f );
		NE_Text( x + 4, noteY, colour, "Click one to put it in. Typing its code between two colons does the same." );
	}
}

static void NE_DrawFonts( float x, float y, float w, const vec4_t accent, qboolean active, qboolean pressed ) {
	vec4_t	colour;
	int		i;

	for ( i = 0; i < NE_FONTS; i++ ) {
		float		ry = y + 4 + i * 28;
		qboolean	hover = (qboolean)( active && NE_CursorIn( x, ry, w, 26 ) );
		int			font = NE_FontHandle( i );

		if ( hover && pressed && neFont != i ) {
			neFont = i;
			trap_S_StartLocalSound( uiInfo.uiDC.Assets.menuEnterSound, CHAN_LOCAL_SOUND );
		}
		if ( neFont == i ) {
			NE_Colour( colour, accent[0], accent[1], accent[2], 0.22f );
			uiInfo.uiDC.fillRect( x, ry, w, 26, colour );
			NE_Colour( colour, accent[0], accent[1], accent[2], 1 );
			uiInfo.uiDC.fillRect( x, ry, 3, 26, colour );
		} else if ( hover ) {
			NE_Colour( colour, 1, 1, 1, 0.1f );
			uiInfo.uiDC.fillRect( x, ry, w, 26, colour );
		}
		NE_Colour( colour, 1, 1, 1, 1 );
		NE_FontText( x + 12, ry + ( 26 - NE_FontHeight( 0.8f, font ) ) * 0.5f, 0.8f, colour, neFontLabels[i], font );
		NE_Colour( colour, 1, 1, 1, 0.6f );
		NE_Text( x + w - 8 - NE_TextWidth( neFontNotes[i] ), ry + 8, colour, neFontNotes[i] );
	}
	NE_Colour( colour, 1, 1, 1, 0.55f );
	NE_Text( x + 4, y + 8 + NE_FONTS * 28, colour, "The whole name is in one font. Players on other engines see the game's own." );
}

void UI_NameEdit_Draw( float x, float y, float w, float h ) {
	static const char	*buttons[3] = { "Emoji", "Colour", "Font" };
	vec4_t		accent, colour;
	itemDef_t	*item = UI_List_Item( UI_NAMEEDIT, accent );
	qboolean	active = UI_List_Active(), down, pressed = UI_List_Pressed( &down ), selecting;
	float		widths[NE_MAX + 1], at[NE_MAX + 2], total = 0, scale = 1.0f, textH, tx, ty, barY, panelY, panelH, footY, bx;
	char		name[NE_MAX * ( NE_CODE + 2 ) + 8], one[2];
	const char	*text;
	int			font = NE_FontHandle( neFont ), i, from, to, length, cur[3];

	if ( item ) {
		x = item->window.rect.x;
		y = item->window.rect.y;
		w = item->window.rect.w;
		h = item->window.rect.h;
	}
	if ( !neEmojiLoaded ) {
		NE_LoadEmoji();
	}
	if ( uiInfo.uiDC.realTime - neDrawn > 500 ) {
		neSelecting = qfalse;
		neDragging = qfalse;
		neWaitUp = down;					// the click that opened the editor is not a click in it
	}
	neDrawn = uiInfo.uiDC.realTime;
	neOnTop = active;
	if ( neWaitUp ) {
		if ( !down ) {
			neWaitUp = qfalse;
		}
		active = qfalse;
		pressed = qfalse;
	}
	if ( !down || !active ) {
		neSelecting = qfalse;
	}
	selecting = neSelecting;

	// the name: as wide as it is, smaller where that is wider than the box
	for ( i = 0; i < neCount; i++ ) {
		widths[i] = NE_FontWidth( neElems[i].text, 1.0f, font );
		total += widths[i];
	}
	if ( total > w - 20 ) {
		scale = ( w - 20 ) / total;
	}
	at[0] = x + 10;
	for ( i = 0; i < neCount; i++ ) {
		at[i + 1] = at[i] + widths[i] * scale;
	}
	textH = NE_FontHeight( scale, font );
	ty = y + ( NE_BOX - textH ) * 0.5f;

	// the mouse in the box: the caret goes to the nearest place between two letters; a drag selects
	if ( active && ( ( pressed && NE_CursorIn( x, y, w, NE_BOX ) ) || selecting ) ) {
		float	mx = uiInfo.uiDC.cursorx, best = 99999.0f;
		int		place = 0;

		for ( i = 0; i <= neCount; i++ ) {
			float d = mx > at[i] ? mx - at[i] : at[i] - mx;

			if ( d < best ) {
				best = d;
				place = i;
			}
		}
		if ( place != neCaret || pressed ) {
			neCaret = place;
			if ( pressed && !trap_Key_IsDown( A_SHIFT ) ) {
				neAnchor = place;
			}
			NE_CaretMoved();
		}
		neSelecting = qtrue;
	}

	NE_Colour( colour, 0, 0, 0, 0.45f );
	uiInfo.uiDC.fillRect( x, y, w, NE_BOX, colour );
	NE_Colour( colour, accent[0], accent[1], accent[2], active ? 0.8f : 0.4f );
	uiInfo.uiDC.drawRect( x, y, w, NE_BOX, 1, colour );
	from = neCaret < neAnchor ? neCaret : neAnchor;
	to = neCaret < neAnchor ? neAnchor : neCaret;
	if ( from != to ) {
		NE_Colour( colour, accent[0], accent[1], accent[2], 0.38f );
		uiInfo.uiDC.fillRect( at[from], y + 4, at[to] - at[from], NE_BOX - 8, colour );
	}
	for ( i = 0; i < neCount; i++ ) {
		NE_Colour( colour, neElems[i].rgb[0] / 255.0f, neElems[i].rgb[1] / 255.0f, neElems[i].rgb[2] / 255.0f, 1 );
		NE_FontText( at[i], ty, scale, colour, neElems[i].text, font );
	}
	if ( !neCount ) {
		NE_Colour( colour, 1, 1, 1, 0.4f );
		NE_Text( x + 10, y + ( NE_BOX - 10 ) * 0.5f, colour, "Type your name" );
	}
	if ( active && ( ( uiInfo.uiDC.realTime / 400 ) & 1 || neSelecting ) ) {
		NE_Colour( colour, 1, 1, 1, 1 );
		uiInfo.uiDC.fillRect( at[neCaret] - 0.5f, y + 5, 1.5f, NE_BOX - 10, colour );
	}

	// the buttons, and how much of the name is used
	barY = y + NE_BOX + 6;
	bx = x;
	for ( i = 0; i < 3; i++ ) {
		if ( NE_Button( bx, barY, 64, buttons[i], (qboolean)( nePanel == i + 1 ), accent, active, pressed ) ) {
			nePanel = nePanel == i + 1 ? 0 : i + 1;
			trap_S_StartLocalSound( uiInfo.uiDC.Assets.menuEnterSound, CHAN_LOCAL_SOUND );
		}
		bx += 70;
	}
	length = NE_Encode( neElems, neCount, neFont, name, sizeof( name ), NULL, 0 );
	text = va( "%i/%i", length, NE_MAX );
	if ( length >= NE_MAX ) {
		NE_Colour( colour, 1, 0.55f, 0.35f, 1 );
	} else {
		NE_Colour( colour, 1, 1, 1, 0.75f );
	}
	NE_Text( x + w - NE_TextWidth( text ), barY + 3, colour, text );

	panelY = barY + NE_BAR + 6;
	footY = y + h - 12;
	panelH = footY - 6 - panelY;
	NE_Colour( colour, 1, 1, 1, 0.04f );
	uiInfo.uiDC.fillRect( x, panelY - 2, w, panelH + 2, colour );
	if ( nePanel == 1 ) {
		NE_DrawEmoji( x + 2, panelY, w - 4, panelH, accent, active, pressed );
	} else if ( nePanel == 2 ) {
		float	ph = panelH - 30 > 124 ? 124 : panelH - 30;
		int		result = UI_Colour_Panel( &nePick, x + 6, panelY + 6, w - 12, ph, COLOUR_BRIGHT, accent, active, neSwatches, 7 );

		if ( result ) {
			NE_SetColour( nePick.rgb );
		}
		if ( neNote[0] && uiInfo.uiDC.realTime - neNoteTime < 4000 ) {
			NE_Colour( colour, 1, 0.7f, 0.4f, 1 );
			NE_Text( x + 6, panelY + ph + 14, colour, neNote );
		} else {
			NE_Colour( colour, 1, 1, 1, 0.55f );
			NE_Text( x + 6, panelY + ph + 14, colour, from != to ? "The selected letters take the colour."
				: "Select letters with the mouse or Shift and the arrows, or pick the colour of what you type next." );
		}
	} else if ( nePanel == 3 ) {
		NE_DrawFonts( x + 2, panelY, w - 4, accent, active, pressed );
	}
	if ( nePanel != 2 && neNote[0] && uiInfo.uiDC.realTime - neNoteTime < 4000 ) {
		NE_Colour( colour, 0, 0, 0, 0.8f );
		uiInfo.uiDC.fillRect( x + 214, barY, w - 214 - 44, NE_BAR, colour );
		NE_Colour( colour, 1, 0.7f, 0.4f, 1 );
		UI_List_FitText( neNote, NE_SCALE, w - 222 - 44, name, sizeof( name ) );
		NE_Text( x + 218, barY + 3, colour, name );
	}

	// what a player on another engine sees: JK2's own colours, the emoji as their codes. Letter by
	// letter: nothing of it is drawn as an emoji or as this player's name
	NE_Colour( colour, 1, 1, 1, 0.6f );
	NE_Text( x, footY, colour, "Other engines see:" );
	tx = x + NE_TextWidth( "Other engines see:" ) + 6;
	NE_Copy( cur, neTable[7] );
	one[1] = 0;
	for ( i = 0; i < neCount; i++ ) {
		const neElem_t	*e = &neElems[i];
		const int		*shown;
		int				k;

		if ( !e->emoji && e->text[0] != ' ' && !NE_Same( e->rgb, cur ) ) {
			NE_Copy( cur, e->rgb );
		}
		shown = neTable[NE_Nearest( cur )];
		NE_Colour( colour, shown[0] / 255.0f, shown[1] / 255.0f, shown[2] / 255.0f, 1 );
		for ( k = 0; e->text[k]; k++ ) {
			one[0] = e->text[k];
			NE_Text( tx, footY, colour, one );
			tx += NE_TextWidth( one );
		}
	}
}

/*
===========================================================================
The keyboard, and what the menus call
===========================================================================
*/
static void NE_MoveCaret( int to, qboolean extend ) {
	if ( to < 0 ) {
		to = 0;
	}
	if ( to > neCount ) {
		to = neCount;
	}
	if ( !extend && neCaret != neAnchor && to != 0 && to != neCount ) {
		// an arrow with letters selected: to that end of them
		to = to < neCaret ? ( neCaret < neAnchor ? neCaret : neAnchor ) : ( neCaret < neAnchor ? neAnchor : neCaret );
	}
	neCaret = to;
	if ( !extend ) {
		neAnchor = to;
	}
	NE_CaretMoved();
}

qboolean UI_NameEdit_KeyEvent( int key, qboolean down ) {
	qboolean shift;

	if ( uiInfo.uiDC.realTime - neDrawn > 200 || !neOnTop ) {
		return qfalse;
	}
	if ( key & K_CHAR_FLAG ) {
		int ch = key & ~K_CHAR_FLAG;

		if ( ch == 1 ) {					// Ctrl+A: all of it
			neAnchor = 0;
			neCaret = neCount;
			NE_CaretMoved();
		} else if ( ch == 8 ) {				// Backspace
			if ( !NE_DeleteSelection() && neCaret > 0 ) {
				neAnchor = neCaret - 1;
				NE_DeleteSelection();
			}
			NE_CaretMoved();
		} else {
			NE_Type( ch );
		}
		return qtrue;
	}
	if ( ( key == A_MWHEELUP || key == A_MWHEELDOWN ) && nePanel == 1
		&& Rect_ContainsPoint( &neGrid, uiInfo.uiDC.cursorx, uiInfo.uiDC.cursory ) ) {
		if ( down ) {
			neScroll += key == A_MWHEELUP ? -1 : 1;		// (the bar keeps it in the list)
			if ( neScroll < 0 ) {
				neScroll = 0;
			}
		}
		return qtrue;
	}
	shift = (qboolean)( trap_Key_IsDown( A_SHIFT ) || trap_Key_IsDown( A_SHIFT2 ) );
	switch ( key ) {
	case A_CURSOR_LEFT:
	case A_CURSOR_RIGHT:
	case A_HOME:
	case A_END:
	case A_DELETE:
	case A_ENTER:
	case A_KP_ENTER:
	case A_BACKSPACE:
		break;
	default:
		return qfalse;
	}
	if ( !down ) {
		return qtrue;
	}
	switch ( key ) {
	case A_CURSOR_LEFT:
		NE_MoveCaret( neCaret - 1, shift );
		break;
	case A_CURSOR_RIGHT:
		NE_MoveCaret( neCaret + 1, shift );
		break;
	case A_HOME:
		NE_MoveCaret( 0, shift );
		break;
	case A_END:
		NE_MoveCaret( neCount, shift );
		break;
	case A_DELETE:
		if ( !NE_DeleteSelection() && neCaret < neCount ) {
			neAnchor = neCaret + 1;
			NE_DeleteSelection();
		}
		NE_CaretMoved();
		break;
	case A_ENTER:
	case A_KP_ENTER:
		NE_Done();
		Menus_CloseByName( "edit_name" );
		break;
	default:
		break;				// Backspace comes as a character too
	}
	return qtrue;
}

void UI_NameEdit_Script( const char **args ) {
	const char	*what = "", *arg = "";
	int			a = 0, b = 0, rgb[3];

	if ( !String_Parse( args, &what ) ) {
		return;
	}
	if ( !Q_stricmp( what, "start" ) ) {
		NE_Open();
		neDrawn = 0;						// (opened anew, however soon after it closed: see neWaitUp)
		nePick.drawn = 0;
	} else if ( !Q_stricmp( what, "done" ) ) {
		NE_Done();
	} else if ( !Q_stricmp( what, "panel" ) ) {
		if ( String_Parse( args, &arg ) ) {
			nePanel = !Q_stricmp( arg, "emoji" ) ? 1 : !Q_stricmp( arg, "colour" ) ? 2 : !Q_stricmp( arg, "font" ) ? 3 : 0;
		}
	} else if ( !Q_stricmp( what, "select" ) ) {
		if ( Int_Parse( args, &a ) && Int_Parse( args, &b ) ) {
			neAnchor = a < 0 ? 0 : ( a > neCount ? neCount : a );
			neCaret = b < 0 ? 0 : ( b > neCount ? neCount : b );
			NE_CaretMoved();
		}
	} else if ( !Q_stricmp( what, "colour" ) ) {
		if ( Int_Parse( args, &rgb[0] ) && Int_Parse( args, &rgb[1] ) && Int_Parse( args, &rgb[2] ) ) {
			for ( a = 0; a < 3; a++ ) {
				rgb[a] = rgb[a] < 0 ? 0 : ( rgb[a] > 255 ? 255 : rgb[a] );
			}
			NE_SetColour( rgb );
			UI_Colour_Set( &nePick, rgb );
		}
	} else if ( !Q_stricmp( what, "font" ) ) {
		if ( Int_Parse( args, &a ) && a >= 0 && a < NE_FONTS ) {
			neFont = a;
		}
	} else if ( !Q_stricmp( what, "emoji" ) ) {
		if ( String_Parse( args, &arg ) ) {
			NE_InsertEmoji( NE_FindEmoji( arg, (int)strlen( arg ) ) );
		}
	}
}
