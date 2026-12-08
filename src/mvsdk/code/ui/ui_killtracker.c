/*
===========================================================================
The kill tracker's records in the menus

The engine keeps the records (src/client/cl_killtracker.cpp): for every other player met, by name,
the kills, the deaths and the duels won and lost. This file shows them as a table in a pop-up
(ui/jk2mv/model/killtracker.txt, opened from the game settings):

  ownerdraw UI_KT_TABLE   a heading for every column (a click sorts by it, another turns the order
                          round), a row for every opponent with a bar to scroll, and the totals
                          under them

  uiScript killTracker reset    forget every record

  ui_killTrackerSort      what the table is sorted by: the column (1 the opponent's name, 2 kills,
                          3 deaths, 4 kills for every death, 5 duels won), negative for the other
                          way round than its usual (names from A, numbers from the most)

As the playlist's, the item's outlinecolor is the colour of what is on (the heading sorted by),
and the mouse is read as the table is drawn.
===========================================================================
*/
#include "ui_local.h"

#define KT_UI_MAX		2048
#define KT_FONT			2
#define KT_SCALE		0.6f
#define KT_HEAD			18.0f
#define KT_ROW			16.0f
#define KT_FOOT			20.0f
#define KT_COLS			5

typedef struct {
	char	name[48];				// with its colours
	char	clean[40];				// without: what it sorts by
	int		kills, deaths, won, lost;
} ktRow_t;

static const char	*ktHeads[KT_COLS] = { "Opponent", "Kills", "Deaths", "K/D", "Duels" };
static const float	ktWidths[KT_COLS] = { 0, 52, 58, 56, 70 };		// the first has what the others leave

static ktRow_t		ktRows[KT_UI_MAX];
static int			ktOrder[KT_UI_MAX];
static int			ktCount, ktScroll, ktShown;
static int			ktSortCol = 1, ktSortValue;
static qboolean		ktSortDown = qtrue, ktSortCvar;
static int			ktDrawn, ktRead;		// when the table was last drawn, and its records last read
static qboolean		ktDragging;
static rectDef_t	ktRect;

// kills for every death, in hundredths
static int KT_Ratio( int kills, int deaths ) {
	return kills * 100 / ( deaths > 0 ? deaths : 1 );
}

static int QDECL KT_Compare( const void *a, const void *b ) {
	const ktRow_t	*ra = &ktRows[*(const int *)a], *rb = &ktRows[*(const int *)b];
	int				d = 0;

	switch ( ktSortCol ) {
	case 1:
		d = ra->kills - rb->kills;
		break;
	case 2:
		d = ra->deaths - rb->deaths;
		break;
	case 3:
		d = KT_Ratio( ra->kills, ra->deaths ) - KT_Ratio( rb->kills, rb->deaths );
		break;
	case 4:
		d = ra->won - rb->won;
		if ( !d ) {
			d = rb->lost - ra->lost;
		}
		break;
	}
	if ( !d ) {
		d = Q_stricmp( ra->clean, rb->clean );
		return ktSortCol == 0 && ktSortDown ? -d : d;
	}
	return ktSortDown ? -d : d;
}

static void KT_Sort( void ) {
	int i;

	for ( i = 0; i < ktCount; i++ ) {
		ktOrder[i] = i;
	}
	qsort( ktOrder, ktCount, sizeof( ktOrder[0] ), KT_Compare );
}

// what ui_killTrackerSort says, sorted that way when it changed
static void KT_SortBy( void ) {
	int n, col;

	if ( !ktSortCvar ) {
		trap_Cvar_Register( NULL, "ui_killTrackerSort", "2", CVAR_ARCHIVE );
		ktSortCvar = qtrue;
	}
	n = (int)trap_Cvar_VariableValue( "ui_killTrackerSort" );
	if ( n == ktSortValue ) {
		return;
	}
	col = ( n < 0 ? -n : n ) - 1;
	if ( col < 0 || col >= KT_COLS ) {
		col = 1;
		n = 2;
		trap_Cvar_Set( "ui_killTrackerSort", "2" );
	}
	ktSortValue = n;
	ktSortCol = col;
	ktSortDown = (qboolean)( ( n > 0 ) == ( col != 0 ) );
	KT_Sort();
}

static void KT_Read( void ) {
	char	info[MAX_INFO_STRING];
	int		i, count = trap_KT_Get( 0, 0, info, sizeof( info ) );

	ktCount = 0;
	for ( i = 0; i < count && ktCount < KT_UI_MAX; i++ ) {
		ktRow_t *r = &ktRows[ktCount];

		if ( !trap_KT_Get( 1, i, info, sizeof( info ) ) ) {
			break;
		}
		Q_strncpyz( r->name, Info_ValueForKey( info, "n" ), sizeof( r->name ) );
		Q_strncpyz( r->clean, r->name, sizeof( r->clean ) );
		Q_CleanStr( r->clean, qfalse );
		r->kills = atoi( Info_ValueForKey( info, "k" ) );
		r->deaths = atoi( Info_ValueForKey( info, "d" ) );
		r->won = atoi( Info_ValueForKey( info, "w" ) );
		r->lost = atoi( Info_ValueForKey( info, "l" ) );
		ktCount++;
	}
	KT_Sort();
	ktRead = uiInfo.uiDC.realTime;
}

static void KT_Colour( vec4_t out, float r, float g, float b, float a ) {
	out[0] = r;
	out[1] = g;
	out[2] = b;
	out[3] = a;
}

static qboolean KT_CursorIn( float x, float y, float w, float h ) {
	float cx = uiInfo.uiDC.cursorx, cy = uiInfo.uiDC.cursory;

	return (qboolean)( cx >= x && cx < x + w && cy >= y && cy < y + h );
}

static void KT_Text( float x, float y, const vec4_t colour, const char *text ) {
	uiInfo.uiDC.drawText( x, y, KT_SCALE, colour, text, 0, 0, ITEM_TEXTSTYLE_NORMAL, KT_FONT );
}

// text that ends at right
static void KT_TextRight( float right, float y, const vec4_t colour, const char *text ) {
	KT_Text( right - uiInfo.uiDC.textWidth( text, KT_SCALE, KT_FONT ), y, colour, text );
}

// a record's numbers, each ending at its column's right edge
static void KT_Numbers( const float *rights, float y, const vec4_t colour, int kills, int deaths, int won, int lost ) {
	int ratio = KT_Ratio( kills, deaths );

	KT_TextRight( rights[1], y, colour, va( "%i", kills ) );
	KT_TextRight( rights[2], y, colour, va( "%i", deaths ) );
	KT_TextRight( rights[3], y, colour, va( "%i.%02i", ratio / 100, ratio % 100 ) );
	KT_TextRight( rights[4], y, colour, va( "%i - %i", won, lost ) );
}

void UI_KillTracker_Draw( float x, float y, float w, float h ) {
	vec4_t		accent, colour, white;
	itemDef_t	*item = UI_List_Item( UI_KT_TABLE, accent );
	qboolean	active = UI_List_Active(), pressed = UI_List_Pressed( NULL );
	float		rights[KT_COLS], lefts[KT_COLS], listW, rowsY, footY, xf;
	char		text[96];
	int			i, r, kills = 0, deaths = 0, won = 0, lost = 0;

	if ( item ) {
		x = item->window.rect.x;
		y = item->window.rect.y;
		w = item->window.rect.w;
		h = item->window.rect.h;
	}
	if ( uiInfo.uiDC.realTime - ktDrawn > 500 ) {
		KT_Read();
		ktScroll = 0;
		ktDragging = qfalse;
	} else if ( uiInfo.uiDC.realTime - ktRead > 2000 ) {
		KT_Read();							// a kill while it shows
	}
	KT_SortBy();
	ktDrawn = uiInfo.uiDC.realTime;
	ktRect.x = x;
	ktRect.y = y;
	ktRect.w = w;
	ktRect.h = h;
	KT_Colour( white, 1, 1, 1, 1 );
	xf = ( uiInfo.uiDC.glconfig.vidWidth > 0 && uiInfo.uiDC.glconfig.vidHeight > 0 )
		? ( uiInfo.uiDC.glconfig.vidHeight * (float)SCREEN_WIDTH ) / ( uiInfo.uiDC.glconfig.vidWidth * (float)SCREEN_HEIGHT ) : 1.0f;

	// the columns, from the right: the numbers have their widths, the name the rest
	listW = w - 12;							// room for the bar to scroll with, there or not
	rights[KT_COLS - 1] = x + listW - 6;
	for ( i = KT_COLS - 1; i > 0; i-- ) {
		lefts[i] = rights[i] - ktWidths[i];
		rights[i - 1] = lefts[i];
	}
	lefts[0] = x + 6;
	rights[0] -= 8;

	rowsY = y + KT_HEAD;
	footY = y + h - KT_FOOT;
	ktShown = (int)( ( footY - rowsY ) / KT_ROW );
	if ( ktShown < 1 ) {
		ktShown = 1;
	}

	// the headings: a click sorts
	for ( i = 0; i < KT_COLS; i++ ) {
		float		hx = i ? lefts[i] : x, hw = ( i ? rights[i] : rights[0] + 8 ) - hx;
		qboolean	hover = (qboolean)( active && !ktDragging && KT_CursorIn( hx, y, hw, KT_HEAD ) );
		float		tw = uiInfo.uiDC.textWidth( ktHeads[i], KT_SCALE, KT_FONT );
		float		tx = i ? rights[i] - tw : lefts[0];

		if ( hover && pressed ) {
			// the other way round, or by this one its usual way
			trap_Cvar_Set( "ui_killTrackerSort", va( "%i", ktSortCol == i ? -ktSortValue : i + 1 ) );
			KT_SortBy();
			trap_S_StartLocalSound( uiInfo.uiDC.Assets.menuEnterSound, CHAN_LOCAL_SOUND );
		}
		if ( ktSortCol == i ) {
			// which way: a small arrowhead of three lines before the heading
			float	ax = tx - 9 * xf, ay = y + 7;
			int		line;

			KT_Colour( colour, accent[0], accent[1], accent[2], 1 );
			for ( line = 0; line < 3; line++ ) {
				float lw = ( ktSortDown ? 5 - 2 * line : 1 + 2 * line ) * xf;

				uiInfo.uiDC.fillRect( ax + ( 5 * xf - lw ) * 0.5f, ay + line, lw, 1, colour );
			}
		} else {
			KT_Colour( colour, 1, 1, 1, hover ? 1.0f : 0.7f );
		}
		KT_Text( tx, y + 1, colour, ktHeads[i] );
	}
	KT_Colour( colour, 1, 1, 1, 0.25f );
	uiInfo.uiDC.fillRect( x, rowsY - 1, w, 1, colour );

	UI_List_ScrollBar( x + w - 9, rowsY, ktShown * KT_ROW, ktShown, ktCount, &ktScroll, &ktDragging, accent, active );

	for ( r = 0; r < ktShown && ktScroll + r < ktCount; r++ ) {
		const ktRow_t	*row = &ktRows[ktOrder[ktScroll + r]];
		float			ry = rowsY + r * KT_ROW;

		if ( active && !ktDragging && KT_CursorIn( x, ry, listW, KT_ROW ) ) {
			KT_Colour( colour, 1, 1, 1, 0.09f );
			uiInfo.uiDC.fillRect( x, ry, listW, KT_ROW, colour );
		}
		UI_List_FitText( row->name, KT_SCALE, rights[0] - lefts[0], text, sizeof( text ) );
		KT_Text( lefts[0], ry, white, text );
		KT_Numbers( rights, ry, white, row->kills, row->deaths, row->won, row->lost );
	}
	if ( !ktCount ) {
		const char *none = trap_Cvar_VariableValue( "cl_killTracker" )
			? "Nothing yet: kills and deaths against other players show here."
			: "The kill tracker is off. Turn it on in the game settings.";

		KT_Colour( colour, 1, 1, 1, 0.7f );
		KT_Text( x + ( w - uiInfo.uiDC.textWidth( none, KT_SCALE, KT_FONT ) ) * 0.5f, rowsY + 24, colour, none );
	}

	// the totals
	for ( i = 0; i < ktCount; i++ ) {
		kills += ktRows[i].kills;
		deaths += ktRows[i].deaths;
		won += ktRows[i].won;
		lost += ktRows[i].lost;
	}
	KT_Colour( colour, 1, 1, 1, 0.25f );
	uiInfo.uiDC.fillRect( x, footY, w, 1, colour );
	KT_Colour( colour, accent[0], accent[1], accent[2], 1 );
	Com_sprintf( text, sizeof( text ), "Total, %i opponent%s", ktCount, ktCount == 1 ? "" : "s" );
	KT_Text( lefts[0], footY + 3, colour, text );
	KT_Numbers( rights, footY + 3, colour, kills, deaths, won, lost );
}

// the wheel over the table
qboolean UI_KillTracker_KeyEvent( int key, qboolean down ) {
	if ( ( key == A_MWHEELUP || key == A_MWHEELDOWN ) && uiInfo.uiDC.realTime - ktDrawn < 200
		&& Rect_ContainsPoint( &ktRect, uiInfo.uiDC.cursorx, uiInfo.uiDC.cursory ) ) {
		if ( down ) {
			ktScroll += key == A_MWHEELUP ? -3 : 3;
			if ( ktScroll > ktCount - ktShown ) {
				ktScroll = ktCount - ktShown;
			}
			if ( ktScroll < 0 ) {
				ktScroll = 0;
			}
		}
		return qtrue;
	}
	return qfalse;
}

// uiScript killTracker reset
void UI_KillTracker_Script( const char *what ) {
	if ( !Q_stricmp( what, "reset" ) ) {
		trap_Cmd_ExecuteText( EXEC_NOW, "killtracker reset\n" );
		KT_Read();
		ktScroll = 0;
	}
}
