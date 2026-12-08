/*
===========================================================================
The music player in the menus

The engine plays the music and knows what plays (src/client/snd_dma.cpp, "THE MUSIC PLAYER"): it
says so in read-only cvars (s_musicTitle, s_musicTime, s_musicLength, s_musicState, s_musicQueue)
and takes the commands musicnext, musicprev, musicpause and musicseek <seconds>; shuffle and repeat
are its settings s_musicShuffle and s_musicRepeat, and the player's own playlist is the tracks in
s_musicPlaylist0..11 with | between them. This file is what the menus show of it:

  ownerdraw UI_MUSIC_BAR       the player: shuffle, previous, play or pause, next, repeat, the time
                               and a line to seek on. An item 30 or more high is the bar of a menu
                               (the track's name on the left, what plays on the right); a lower one
                               is a row of a settings page.
  ownerdraw UI_MUSIC_TITLE     the name of the track that plays, as a row's value
  ownerdraw UI_MUSIC_PLAYLIST  every track with a tick box: the playlist, in its pop-up
                               (ui/jk2mv/model/music_playlist.txt)

An item's outlinecolor is the colour of what is on (shuffle, repeat, the line as it is sought on),
for a theme to set; without one it is this file's. A menu named main or ingame that has no bar of
its own gets one along the bottom of the screen (UI_Music_PaintOverlay): the stock menus need no
change for it, and a theme places its own by having the item.

The mouse is read as the bar is drawn (the button's state and the cursor), as the character
creator's ownerdraws do.
===========================================================================
*/
#include "ui_local.h"

extern menuDef_t *uiPaintingMenu;

enum {
	MI_SHUFFLE,
	MI_PREV,
	MI_PLAY,
	MI_PAUSE,
	MI_NEXT,
	MI_REPEAT,
	MI_REPEAT_ONE,
	MI_DOT,
	MI_COUNT
};

static const char	*musicIconNames[MI_COUNT] = {
	"gfx/music/shuffle", "gfx/music/prev", "gfx/music/play", "gfx/music/pause",
	"gfx/music/next", "gfx/music/repeat", "gfx/music/repeat_one", "gfx/music/dot"
};
static qhandle_t	musicIcons[MI_COUNT];

static const vec4_t	musicAccent = { 0.42f, 0.74f, 1.0f, 1.0f };		// what is on, where the item names no colour

#define MUSIC_FONT			2
#define MUSIC_OVERLAY_Y		446.0f			// the bar a menu gets without asking: along the bottom,
#define MUSIC_OVERLAY_H		34.0f
#define MUSIC_OVERLAY_MAIN_X	252.0f		// and on the main menu to the right of JK2's EXIT

typedef struct {
	char	title[64];
	int		time, length;					// seconds
	int		state;							// 0 nothing plays, 1 playing, 2 paused
	int		queue;							// tracks to go through, 0: the menu's or the map's own music
	int		shuffle, repeat;
} musicState_t;

// the mouse button, once a frame
static struct {
	int			time;
	qboolean	down, pressed;
} mm;

static int		musicSeekOwner;				// the bar whose line is being dragged (0: none)
static float	musicSeekFrac;
static int		musicSeekSent;				// when a seek was last asked for: its place shows until the engine's does

static int		musicOverlayTime;			// when the bar along the bottom was last drawn,
static qboolean	musicOverlayActive;			// whether it took the mouse,
static float	musicOverlayX;				// and where it began

void UI_Music_Init( void ) {
	int i;

	for ( i = 0; i < MI_COUNT; i++ ) {
		musicIcons[i] = trap_R_RegisterShaderNoMip( musicIconNames[i] );
	}
	memset( &mm, 0, sizeof( mm ) );
	musicSeekOwner = 0;
}

static void Music_Colour( vec4_t out, float r, float g, float b, float a ) {
	out[0] = r;
	out[1] = g;
	out[2] = b;
	out[3] = a;
}

// a height on the screen as a width of the menus' 640: they are stretched over the screen, and an
// icon should be as wide as it is high
static float Music_XF( void ) {
	float w = uiInfo.uiDC.glconfig.vidWidth, h = uiInfo.uiDC.glconfig.vidHeight;

	if ( w <= 0 || h <= 0 ) {
		return 1.0f;
	}
	return ( h * SCREEN_WIDTH ) / ( w * SCREEN_HEIGHT );
}

static void Music_Icon( float cx, float cy, float size, int icon, const vec4_t colour ) {
	float w = size * Music_XF();

	trap_R_SetColor( colour );
	UI_DrawHandlePic( cx - w * 0.5f, cy - size * 0.5f, w, size, musicIcons[icon] );
	trap_R_SetColor( NULL );
}

static void Music_Mouse( void ) {
	qboolean down;

	if ( mm.time == uiInfo.uiDC.realTime ) {
		return;
	}
	down = (qboolean)!!trap_Key_IsDown( A_MOUSE1 );
	if ( uiInfo.uiDC.realTime - mm.time > 250 ) {
		mm.down = down;						// nothing of the player was shown: a button held since is no click
		musicSeekOwner = 0;
	}
	mm.pressed = (qboolean)( down && !mm.down );
	mm.down = down;
	mm.time = uiInfo.uiDC.realTime;
}

static qboolean Music_CursorIn( float x, float y, float w, float h ) {
	float cx = uiInfo.uiDC.cursorx, cy = uiInfo.uiDC.cursory;

	return (qboolean)( cx >= x && cx < x + w && cy >= y && cy < y + h );
}

static void Music_Read( musicState_t *s ) {
	trap_Cvar_VariableStringBuffer( "s_musicTitle", s->title, sizeof( s->title ) );
	s->time = (int)trap_Cvar_VariableValue( "s_musicTime" );
	s->length = (int)trap_Cvar_VariableValue( "s_musicLength" );
	s->state = (int)trap_Cvar_VariableValue( "s_musicState" );
	s->queue = (int)trap_Cvar_VariableValue( "s_musicQueue" );
	s->shuffle = (int)trap_Cvar_VariableValue( "s_musicShuffle" );
	s->repeat = (int)trap_Cvar_VariableValue( "s_musicRepeat" );
	if ( s->repeat < 0 || s->repeat > 2 ) {
		s->repeat = 1;
	}
}

static void Music_Time( int seconds, char *out, int size ) {
	if ( seconds < 0 ) {
		seconds = 0;
	}
	Com_sprintf( out, size, "%i:%02i", seconds / 60, seconds % 60 );
}

// the text, or as much of it as fits with ... after it
static void Music_Fit( const char *text, float scale, float maxWidth, char *out, int size ) {
	char	test[128];
	int		len;

	Q_strncpyz( out, text, size );
	if ( uiInfo.uiDC.textWidth( out, scale, MUSIC_FONT ) <= maxWidth ) {
		return;
	}
	for ( len = strlen( out ) - 1; len > 0; len-- ) {
		out[len] = 0;
		if ( out[len - 1] == ' ' ) {
			continue;
		}
		Com_sprintf( test, sizeof( test ), "%s...", out );
		if ( uiInfo.uiDC.textWidth( test, scale, MUSIC_FONT ) <= maxWidth ) {
			Q_strncpyz( out, test, size );
			return;
		}
	}
	out[0] = 0;
}

static void Music_Text( float x, float y, float scale, const vec4_t colour, const char *text ) {
	uiInfo.uiDC.drawText( x, y, scale, colour, text, 0, 0, ITEM_TEXTSTYLE_NORMAL, MUSIC_FONT );
}

static qboolean Music_InMatch( void ) {
	uiClientState_t cs;

	trap_GetClientState( &cs );
	return (qboolean)( cs.connState == CA_ACTIVE );
}

/*
What plays: the menus' music out of a match and the match's in one, each the player's choice of its
own (the menu's or the map's), the playlist, all of Jedi Knight II's, the player's own files, or one track.
*/
static const char *Music_SourceCvar( void ) {
	return Music_InMatch() ? "s_matchMusic" : "s_menuMusic";
}

static qboolean Music_PlaylistHasTracks( void ) {
	char	chunk[16];
	int		i;

	for ( i = 0; i < 12; i++ ) {
		trap_Cvar_VariableStringBuffer( va( "s_musicPlaylist%i", i ), chunk, sizeof( chunk ) );
		if ( chunk[0] ) {
			return qtrue;
		}
	}
	return qfalse;
}

static qboolean Music_HasOwnFiles( void ) {
	char buf[64];

	return (qboolean)( trap_FS_GetFileList( "music/custom", "mp3", buf, sizeof( buf ) ) > 0
		|| trap_FS_GetFileList( "music/custom", "wav", buf, sizeof( buf ) ) > 0 );
}

static const char *Music_SourceLabel( void ) {
	char choice[MAX_QPATH];

	trap_Cvar_VariableStringBuffer( Music_SourceCvar(), choice, sizeof( choice ) );
	if ( !choice[0] ) {
		return Music_InMatch() ? "The Map's Own" : "The Menu's Own";
	}
	if ( !Q_stricmp( choice, "*playlist" ) ) {
		return "My Playlist";
	}
	if ( !Q_stricmp( choice, "*jk2" ) ) {
		return "All Jedi Knight II";
	}
	if ( !Q_stricmp( choice, "*own" ) ) {
		return "My Own Files";
	}
	return "One Track";
}

// the next of the choices that have something to play
static void Music_NextSource( void ) {
	static const char	*sources[4] = { "", "*playlist", "*jk2", "*own" };
	char				choice[MAX_QPATH];
	int					i, at = 0;

	trap_Cvar_VariableStringBuffer( Music_SourceCvar(), choice, sizeof( choice ) );
	for ( i = 0; i < 4; i++ ) {
		if ( !Q_stricmp( choice, sources[i] ) ) {
			at = i;
		}
	}
	for ( i = 1; i <= 4; i++ ) {
		int next = ( at + i ) % 4;

		if ( ( next == 1 && !Music_PlaylistHasTracks() ) || ( next == 3 && !Music_HasOwnFiles() ) ) {
			continue;
		}
		trap_Cvar_Set( Music_SourceCvar(), sources[next] );
		return;
	}
}

static void Music_Tip( float cx, float top, float left, float right, const char *text ) {
	vec4_t	back, white;
	float	scale = 0.5f;
	float	w = uiInfo.uiDC.textWidth( text, scale, MUSIC_FONT ) + 8;
	float	x = cx - w * 0.5f;

	if ( x + w > right ) {
		x = right - w;
	}
	if ( x < left ) {
		x = left;
	}
	Music_Colour( back, 0, 0, 0, 0.88f );
	Music_Colour( white, 1, 1, 1, 1 );
	uiInfo.uiDC.fillRect( x, top - 13, w, 12, back );
	Music_Text( x + 4, top - 13, scale, white, text );
}

/*
The player in a rectangle. wide: a menu's bar, the track's name on the left, the buttons in the
middle over the line, what plays on the right. Otherwise one row: the buttons, then the line.
*/
static void Music_DrawBar( float x, float y, float w, float h, const vec4_t accent, qboolean active, qboolean wide ) {
	static const int	order[5] = { MI_SHUFFLE, MI_PREV, MI_PLAY, MI_NEXT, MI_REPEAT };
	musicState_t		s;
	vec4_t				colour, white, dim;
	char				text[128], shown[128];
	const char			*tip = NULL;
	float				xf = Music_XF();
	float				size, step, cx, cy, pcy, px0, px1, frac, tipX = 0, timeScale = 0.5f, titleScale = 0.7f, timeW, th;
	int					i, owner = 1 + (int)x + 1000 * (int)y;
	qboolean			seekable, overLine, canPlay;

	Music_Mouse();
	Music_Read( &s );
	Music_Colour( white, 1, 1, 1, 1 );
	Music_Colour( dim, 1, 1, 1, 0.55f );
	canPlay = (qboolean)( s.state != 0 || s.queue > 0 );
	Music_Time( 0, text, sizeof( text ) );
	timeW = uiInfo.uiDC.textWidth( "00:00", timeScale, MUSIC_FONT );
	th = uiInfo.uiDC.textHeight( "0", timeScale, MUSIC_FONT );

	if ( wide ) {
		qboolean narrow = (qboolean)( w < 500 );		// beside something else on the bottom line

		size = 13;
		step = 30 * xf;
		cx = x + w * ( narrow ? 0.54f : 0.5f );
		cy = y + h * 0.36f;
		pcy = y + h * 0.78f;
		px0 = cx - w * ( narrow ? 0.15f : 0.19f );
		px1 = cx + w * ( narrow ? 0.15f : 0.19f );
		titleScale = narrow ? 0.6f : 0.7f;
	} else {
		size = 11;
		step = 19 * xf;
		cx = x + 6 * xf + step * 2.5f;
		cy = pcy = y + h * 0.5f;
		px0 = x + 6 * xf + step * 5 + timeW + 8;
		px1 = x + w - timeW - 10;
	}

	// the buttons
	for ( i = 0; i < 5; i++ ) {
		int			icon = order[i];
		float		bx = cx + ( i - 2 ) * step;
		float		bs = size;
		qboolean	enabled, on = qfalse, hover;

		switch ( icon ) {
		case MI_SHUFFLE:
			enabled = (qboolean)( s.queue > 1 );
			on = (qboolean)( s.shuffle != 0 );
			break;
		case MI_NEXT:
			enabled = (qboolean)( s.queue > 1 );
			break;
		case MI_REPEAT:
			enabled = (qboolean)( s.queue > 0 );
			on = (qboolean)( s.repeat != 0 );
			if ( s.repeat == 2 ) {
				icon = MI_REPEAT_ONE;
			}
			break;
		case MI_PLAY:
			enabled = qtrue;				// with nothing playing it starts what would play here
			bs = size * 1.3f;
			if ( s.state == 1 ) {
				icon = MI_PAUSE;
			}
			break;
		default:
			enabled = canPlay;
			break;
		}
		hover = (qboolean)( active && enabled && !musicSeekOwner
			&& Music_CursorIn( bx - step * 0.5f, cy - size * 0.75f, step, size * 1.5f ) );
		if ( !enabled ) {
			Music_Colour( colour, 1, 1, 1, 0.2f );
		} else if ( on ) {
			Music_Colour( colour, accent[0], accent[1], accent[2], hover ? 1.0f : 0.9f );
		} else {
			Music_Colour( colour, 1, 1, 1, hover || order[i] == MI_PLAY ? 1.0f : 0.68f );
		}
		if ( hover ) {
			bs *= 1.12f;
		}
		Music_Icon( bx, cy, bs, icon, colour );
		if ( on && enabled ) {
			Music_Icon( bx, cy + size * 0.5f + 3, 2.6f, MI_DOT, colour );
		}
		if ( !hover ) {
			continue;
		}
		tipX = bx;
		switch ( order[i] ) {
		case MI_SHUFFLE:
			tip = s.shuffle ? "Shuffle: on" : "Shuffle: off";
			if ( mm.pressed ) {
				trap_Cvar_Set( "s_musicShuffle", s.shuffle ? "0" : "1" );
			}
			break;
		case MI_PREV:
			tip = "Previous";
			if ( mm.pressed ) {
				trap_Cmd_ExecuteText( EXEC_INSERT, "musicprev\n" );
			}
			break;
		case MI_PLAY:
			tip = s.state == 1 ? "Pause" : "Play";
			if ( mm.pressed ) {
				trap_Cmd_ExecuteText( EXEC_INSERT, "musicpause\n" );
			}
			break;
		case MI_NEXT:
			tip = "Next";
			if ( mm.pressed ) {
				trap_Cmd_ExecuteText( EXEC_INSERT, "musicnext\n" );
			}
			break;
		default:
			tip = s.repeat == 2 ? "Repeat: one track" : s.repeat ? "Repeat: all" : "Repeat: off";
			if ( mm.pressed ) {
				trap_Cvar_Set( "s_musicRepeat", va( "%i", ( s.repeat + 1 ) % 3 ) );
			}
			break;
		}
	}

	// the line: how far the track is, and a press or a drag on it seeks
	seekable = (qboolean)( active && s.length > 0 && s.state != 0 && px1 > px0 + 10 );
	overLine = (qboolean)( seekable && Music_CursorIn( px0 - 3, pcy - 6, px1 - px0 + 6, 12 ) );
	if ( overLine && mm.pressed && !musicSeekOwner ) {
		musicSeekOwner = owner;
	}
	frac = s.length > 0 ? (float)s.time / s.length : 0;
	if ( musicSeekOwner == owner ) {
		musicSeekFrac = ( uiInfo.uiDC.cursorx - px0 ) / ( px1 - px0 );
		musicSeekFrac = musicSeekFrac < 0 ? 0 : musicSeekFrac > 1 ? 1 : musicSeekFrac;
		if ( !mm.down || !seekable ) {
			if ( seekable ) {
				trap_Cmd_ExecuteText( EXEC_INSERT, va( "musicseek %i\n", (int)( musicSeekFrac * s.length ) ) );
				musicSeekSent = uiInfo.uiDC.realTime;
			}
			musicSeekOwner = 0;
		}
		frac = musicSeekFrac;
	} else if ( musicSeekSent && uiInfo.uiDC.realTime - musicSeekSent < 500 ) {
		frac = musicSeekFrac;
	} else {
		musicSeekSent = 0;
	}
	frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
	if ( px1 > px0 + 10 ) {
		Music_Colour( colour, 1, 1, 1, 0.22f );
		uiInfo.uiDC.fillRect( px0, pcy - 1, px1 - px0, 2, colour );
		if ( overLine || musicSeekOwner == owner ) {
			Music_Colour( colour, accent[0], accent[1], accent[2], 1 );
		} else {
			Music_Colour( colour, 1, 1, 1, s.state ? 0.85f : 0.3f );
		}
		uiInfo.uiDC.fillRect( px0, pcy - 1, ( px1 - px0 ) * frac, 2, colour );
		if ( overLine || musicSeekOwner == owner ) {
			Music_Icon( px0 + ( px1 - px0 ) * frac, pcy, 7, MI_DOT, white );
		}
		Music_Time( s.length > 0 ? (int)( frac * s.length + 0.5f ) : s.time, text, sizeof( text ) );
		Music_Text( px0 - 6 - uiInfo.uiDC.textWidth( text, timeScale, MUSIC_FONT ), pcy - th * 0.5f - 1, timeScale, dim, text );
		if ( s.length > 0 ) {
			Music_Time( s.length, text, sizeof( text ) );
		} else {
			Q_strncpyz( text, "-:--", sizeof( text ) );
		}
		Music_Text( px1 + 6, pcy - th * 0.5f - 1, timeScale, dim, text );
	}

	if ( wide ) {
		const char	*label = Music_SourceLabel();
		float		left = x + 12, right = x + w - 12;
		float		room = ( cx - 2.5f * step ) - left - 10;
		float		lw;
		qboolean	hover;

		// the track, and whose music it is
		Music_Fit( s.state ? s.title : "Nothing plays", titleScale, room, shown, sizeof( shown ) );
		Music_Text( left, y + h * 0.10f, titleScale, s.state ? white : dim, shown );
		Com_sprintf( text, sizeof( text ), "%s%s", Music_InMatch() ? "Match Music" : "Menu Music", s.state == 2 ? ", paused" : "" );
		Music_Text( left, y + h * 0.58f, 0.5f, dim, text );

		// what plays: a click goes to the next choice
		lw = uiInfo.uiDC.textWidth( label, 0.6f, MUSIC_FONT );
		hover = (qboolean)( active && !musicSeekOwner && Music_CursorIn( right - lw - 6, y + 2, lw + 12, h - 4 ) );
		Music_Text( right - uiInfo.uiDC.textWidth( "PLAYING FROM", 0.42f, MUSIC_FONT ), y + h * 0.12f, 0.42f, dim, "PLAYING FROM" );
		if ( hover ) {
			Music_Colour( colour, accent[0], accent[1], accent[2], 1 );
		} else {
			Music_Colour( colour, 1, 1, 1, 0.9f );
		}
		Music_Text( right - lw, y + h * 0.46f, 0.6f, colour, label );
		if ( hover ) {
			tip = "Click: play from something else";
			tipX = right - lw * 0.5f;
			if ( mm.pressed ) {
				Music_NextSource();
			}
		}
	}

	if ( tip ) {
		Music_Tip( tipX, y + ( wide ? 2 : 1 ), x + 2, x + w - 2, tip );
	}
}

static qboolean Music_PaintingActive( void );
static void Music_ItemAccent( const itemDef_t *item, vec4_t accent );

static itemDef_t *Music_Item( int ownerDraw ) {
	menuDef_t	*menu = uiPaintingMenu;
	int			i;

	for ( i = 0; menu && i < menu->itemCount; i++ ) {
		if ( menu->items[i]->window.ownerDraw == ownerDraw && ( menu->items[i]->window.flags & WINDOW_VISIBLE ) ) {
			return menu->items[i];
		}
	}
	return NULL;
}

static qboolean Music_MenuHasBar( menuDef_t *menu ) {
	int i;

	for ( i = 0; menu && i < menu->itemCount; i++ ) {
		if ( menu->items[i]->window.ownerDraw == UI_MUSIC_BAR ) {
			return qtrue;
		}
	}
	return qfalse;
}

/*
===========================================================================
The playlist: every track that can be played (the list "music" of the engine's settings file, then
the player's own files), each with a tick box. A tick puts it in s_musicPlaylist0..11, in the
order shown here; the engine takes the change as it is made.
===========================================================================
*/
#define PL_MAX			512
#define PL_CVARS		12
#define PL_CHUNK		700					// characters in one cvar: a line of the config holds 1024
#define PL_ROW			16.0f
#define PL_FOOT			16.0f				// the line under the list: how many are in

static char		plLabels[PL_MAX][64];
static char		plTracks[PL_MAX][MAX_QPATH];
static qboolean	plOn[PL_MAX];
static int		plCount, plScroll, plRows;
static int		plDrawn;					// when it was last shown: read again when it shows after a while
static qboolean	plFull, plDragging;
static rectDef_t plRect;

static void Playlist_Add( const char *label, const char *track ) {
	if ( plCount >= PL_MAX ) {
		return;
	}
	Q_strncpyz( plLabels[plCount], label, sizeof( plLabels[0] ) );
	Q_strncpyz( plTracks[plCount], track, sizeof( plTracks[0] ) );
	plOn[plCount++] = qfalse;
}

static void Playlist_Load( void ) {
	static const char	*extensions[2] = { "mp3", "wav" };
	static char			files[8192];
	const char			**labels, **values;
	int					i, e, n;

	plCount = 0;
	plFull = qfalse;
	n = EngineList_Entries( "music", &labels, &values );
	for ( i = 0; i < n; i++ ) {
		Playlist_Add( labels[i], values[i] );
	}
	for ( e = 0; e < 2; e++ ) {
		char *name = files;

		n = trap_FS_GetFileList( "music/custom", extensions[e], files, sizeof( files ) );
		for ( i = 0; i < n; i++ ) {
			char label[64];

			COM_StripExtension( name, label, sizeof( label ) );
			Playlist_Add( label, va( "music/custom/%s", name ) );
			name += strlen( name ) + 1;
		}
	}
	for ( i = 0; i < PL_CVARS; i++ ) {
		char	chunk[1024], *track, *bar;

		trap_Cvar_VariableStringBuffer( va( "s_musicPlaylist%i", i ), chunk, sizeof( chunk ) );
		for ( track = chunk; track && track[0]; track = bar ) {
			bar = strchr( track, '|' );
			if ( bar ) {
				*bar++ = 0;
			}
			for ( n = 0; n < plCount; n++ ) {
				if ( !Q_stricmp( plTracks[n], track ) ) {
					plOn[n] = qtrue;
					break;
				}
			}
		}
	}
}

static void Playlist_Save( void ) {
	char	chunk[PL_CHUNK + MAX_QPATH + 2];
	int		i, c = 0;

	chunk[0] = 0;
	plFull = qfalse;
	for ( i = 0; i < plCount; i++ ) {
		if ( !plOn[i] ) {
			continue;
		}
		if ( plFull ) {
			plOn[i] = qfalse;				// no room for it
			continue;
		}
		if ( strlen( chunk ) + strlen( plTracks[i] ) + 1 > PL_CHUNK ) {
			if ( c == PL_CVARS - 1 ) {
				plFull = qtrue;
				plOn[i] = qfalse;
				continue;
			}
			trap_Cvar_Set( va( "s_musicPlaylist%i", c++ ), chunk );
			chunk[0] = 0;
		}
		if ( chunk[0] ) {
			Q_strcat( chunk, sizeof( chunk ), "|" );
		}
		Q_strcat( chunk, sizeof( chunk ), plTracks[i] );
	}
	trap_Cvar_Set( va( "s_musicPlaylist%i", c++ ), chunk );
	for ( ; c < PL_CVARS; c++ ) {
		trap_Cvar_Set( va( "s_musicPlaylist%i", c ), "" );
	}
}

/*
The bar a list is scrolled with: 7 wide at x, as high as the list's rows. Drawn only when there is
more than the rows show (the answer); dragging it moves *scroll. Also for the kill tracker's table.
*/
qboolean UI_List_ScrollBar( float x, float y, float h, int rows, int count, int *scroll, qboolean *dragging,
		const vec4_t accent, qboolean active ) {
	vec4_t	colour;
	float	thumbH, thumbY;

	Music_Mouse();
	if ( count <= rows || rows < 1 ) {
		*dragging = qfalse;
		*scroll = 0;
		return qfalse;
	}
	thumbH = h * rows / count;
	if ( thumbH < 14 ) {
		thumbH = 14;
	}
	if ( active && mm.pressed && Music_CursorIn( x - 2, y, 11, h ) ) {
		*dragging = qtrue;
	}
	if ( *dragging && ( !mm.down || !active ) ) {
		*dragging = qfalse;
	}
	if ( *dragging ) {
		float at = ( uiInfo.uiDC.cursory - y - thumbH * 0.5f ) / ( h - thumbH );

		*scroll = (int)( at * ( count - rows ) + 0.5f );
	}
	if ( *scroll > count - rows ) {
		*scroll = count - rows;
	}
	if ( *scroll < 0 ) {
		*scroll = 0;
	}
	thumbY = y + ( h - thumbH ) * *scroll / ( count - rows );
	Music_Colour( colour, 1, 1, 1, 0.1f );
	uiInfo.uiDC.fillRect( x, y, 7, h, colour );
	if ( *dragging || ( active && Music_CursorIn( x - 2, y, 11, h ) ) ) {
		Music_Colour( colour, accent[0], accent[1], accent[2], 0.95f );
	} else {
		Music_Colour( colour, 1, 1, 1, 0.45f );
	}
	uiInfo.uiDC.fillRect( x, thumbY, 7, thumbH, colour );
	return qtrue;
}

// the mouse button for a list drawn this frame: whether it went down just now, and whether it is down
qboolean UI_List_Pressed( qboolean *down ) {
	Music_Mouse();
	if ( down ) {
		*down = mm.down;
	}
	return mm.pressed;
}

// the visible item of the menu being painted that has an ownerdraw, and the colour of what is on in it
itemDef_t *UI_List_Item( int ownerDraw, vec4_t accent ) {
	itemDef_t *item = Music_Item( ownerDraw );

	Music_ItemAccent( item, accent );
	return item;
}

// whether the menu being painted has the mouse
qboolean UI_List_Active( void ) {
	return Music_PaintingActive();
}

void UI_List_FitText( const char *text, float scale, float maxWidth, char *out, int size ) {
	Music_Fit( text, scale, maxWidth, out, size );
}

static void Playlist_Fresh( void ) {
	if ( !plCount || uiInfo.uiDC.realTime - plDrawn > 500 ) {
		Playlist_Load();
		plScroll = 0;
	}
	plDrawn = uiInfo.uiDC.realTime;
}

static void Playlist_Clamp( void ) {
	if ( plScroll > plCount - plRows ) {
		plScroll = plCount - plRows;
	}
	if ( plScroll < 0 ) {
		plScroll = 0;
	}
}

static void Music_DrawPlaylist( float x, float y, float w, float h, const vec4_t accent, qboolean active ) {
	vec4_t	colour, white;
	char	text[96];
	float	xf = Music_XF();
	float	listW = w, box = 9, boxW = box * xf;
	int		r, in = 0;

	Music_Mouse();
	Playlist_Fresh();
	plRect.x = x;
	plRect.y = y;
	plRect.w = w;
	plRect.h = h;
	plRows = (int)( ( h - PL_FOOT ) / PL_ROW );
	if ( plRows < 1 ) {
		plRows = 1;
	}
	Playlist_Clamp();
	Music_Colour( white, 1, 1, 1, 1 );

	// the bar to scroll with
	if ( UI_List_ScrollBar( x + w - 9, y, plRows * PL_ROW, plRows, plCount, &plScroll, &plDragging, accent, active ) ) {
		listW = w - 12;
	}

	for ( r = 0; r < plRows && plScroll + r < plCount; r++ ) {
		int			i = plScroll + r;
		float		ry = y + r * PL_ROW;
		float		by = ry + ( PL_ROW - box ) * 0.5f;
		qboolean	hover = (qboolean)( active && !plDragging && Music_CursorIn( x, ry, listW, PL_ROW ) );

		if ( hover ) {
			Music_Colour( colour, 1, 1, 1, 0.09f );
			uiInfo.uiDC.fillRect( x, ry, listW, PL_ROW, colour );
			if ( mm.pressed ) {
				plOn[i] = (qboolean)!plOn[i];
				Playlist_Save();
			}
		}
		Music_Colour( colour, 1, 1, 1, plOn[i] || hover ? 0.95f : 0.55f );
		uiInfo.uiDC.fillRect( x + 6, by, boxW, 1, colour );
		uiInfo.uiDC.fillRect( x + 6, by + box - 1, boxW, 1, colour );
		uiInfo.uiDC.fillRect( x + 6, by, xf, box, colour );
		uiInfo.uiDC.fillRect( x + 6 + boxW - xf, by, xf, box, colour );
		if ( plOn[i] ) {
			Music_Colour( colour, accent[0], accent[1], accent[2], 1 );
			uiInfo.uiDC.fillRect( x + 6 + 2 * xf, by + 2, boxW - 4 * xf, box - 4, colour );
		}
		Music_Fit( plLabels[i], 0.6f, listW - boxW - 22, text, sizeof( text ) );
		Music_Colour( colour, 1, 1, 1, plOn[i] ? 1.0f : 0.72f );
		Music_Text( x + 6 + boxW + 8, ry, 0.6f, colour, text );
	}

	for ( r = 0; r < plCount; r++ ) {
		in += plOn[r] ? 1 : 0;
	}
	if ( plFull ) {
		Com_sprintf( text, sizeof( text ), "The playlist is full: %i tracks", in );
	} else {
		Com_sprintf( text, sizeof( text ), "%i of %i tracks in the playlist", in, plCount );
	}
	Music_Colour( colour, 1, 1, 1, 0.7f );
	Music_Text( x + 6, y + h - PL_FOOT + 3, 0.55f, colour, text );
}

// uiScript musicPlaylist all | none
void UI_Music_Script( const char *what ) {
	int i;

	Playlist_Fresh();
	for ( i = 0; i < plCount; i++ ) {
		plOn[i] = (qboolean)!Q_stricmp( what, "all" );
	}
	Playlist_Save();
}

/*
===========================================================================
What the menus call
===========================================================================
*/
static qboolean Music_PaintingActive( void ) {
	return (qboolean)( uiPaintingMenu && uiPaintingMenu == Menu_GetFocused() && !Dropdown_Showing() );
}

static void Music_ItemAccent( const itemDef_t *item, vec4_t accent ) {
	if ( item && item->window.outlineColor[3] > 0 ) {
		memcpy( accent, item->window.outlineColor, sizeof( vec4_t ) );
	} else {
		memcpy( accent, musicAccent, sizeof( vec4_t ) );
	}
}

// x and y are the item's place, or with a label its value's; textY is the label's own offset
void UI_Music_DrawOwner( int ownerDraw, float x, float y, float w, float h, float textY, float scale, vec4_t color, int iMenuFont ) {
	itemDef_t	*item = Music_Item( ownerDraw );
	vec4_t		accent;
	float		right = x + w;

	if ( !musicIcons[MI_PLAY] ) {
		UI_Music_Init();
	}
	Music_ItemAccent( item, accent );
	if ( item ) {
		right = item->window.rect.x + item->window.rect.w;
	}
	switch ( ownerDraw ) {
	case UI_MUSIC_BAR:
		if ( item ) {
			x = item->window.rect.x;
		}
		Music_DrawBar( x, y, right - x, h, accent, Music_PaintingActive(), (qboolean)( h >= 30 ) );
		break;
	case UI_MUSIC_TITLE:
		{
			musicState_t	s;
			char			text[96], shown[96];

			Music_Read( &s );
			if ( !s.state ) {
				Q_strncpyz( text, "Nothing", sizeof( text ) );
			} else {
				Com_sprintf( text, sizeof( text ), "%s%s", s.title, s.state == 2 ? " (paused)" : "" );
			}
			Music_Fit( text, scale, right - x - 4, shown, sizeof( shown ) );
			uiInfo.uiDC.drawText( x, y + textY, scale, color, shown, 0, 0, ITEM_TEXTSTYLE_NORMAL, iMenuFont );
		}
		break;
	case UI_MUSIC_PLAYLIST:
		if ( item ) {
			x = item->window.rect.x;
		}
		Music_DrawPlaylist( x, y, right - x, h, accent, Music_PaintingActive() );
		break;
	}
}

// after every menu, under an open dropdown list: the bar of a main or in-game menu that has none
void UI_Music_PaintOverlay( void ) {
	menuDef_t	*base, *focused = Menu_GetFocused();
	vec4_t		colour;
	qboolean	active;
	float		x;

	base = Menus_FindByName( "main" );
	if ( !base || !( base->window.flags & WINDOW_VISIBLE ) ) {
		base = Menus_FindByName( "ingame" );
	}
	if ( !base || !( base->window.flags & WINDOW_VISIBLE ) || Music_MenuHasBar( base ) ) {
		return;
	}
	if ( Menus_FullScreenOver( base ) ) {
		return;								// a page over it
	}
	if ( !musicIcons[MI_PLAY] ) {
		UI_Music_Init();
	}
	// the menu itself takes the mouse, and in a match a page of it does where the page is not
	active = (qboolean)( !Dropdown_Showing() && ( focused == base || !focused
		|| ( base->fullScreen == qfalse && !Rect_ContainsPoint( &focused->window.rect, uiInfo.uiDC.cursorx, uiInfo.uiDC.cursory ) ) ) );
	x = base->fullScreen ? MUSIC_OVERLAY_MAIN_X : 0;
	Music_Colour( colour, 0, 0, 0, 0.62f );
	uiInfo.uiDC.fillRect( x, MUSIC_OVERLAY_Y, SCREEN_WIDTH - x, MUSIC_OVERLAY_H, colour );
	Music_Colour( colour, 1, 1, 1, 0.14f );
	uiInfo.uiDC.fillRect( x, MUSIC_OVERLAY_Y, SCREEN_WIDTH - x, 1, colour );
	if ( x > 0 ) {
		uiInfo.uiDC.fillRect( x, MUSIC_OVERLAY_Y, Music_XF(), MUSIC_OVERLAY_H, colour );
	}
	Music_DrawBar( x, MUSIC_OVERLAY_Y, SCREEN_WIDTH - x, MUSIC_OVERLAY_H, musicAccent, active, qtrue );
	musicOverlayX = x;
	musicOverlayTime = uiInfo.uiDC.realTime;
	musicOverlayActive = active;
}

/*
Keys the player takes before the menus see them: a click on the bar along the bottom (to a page of
the in-game menu it would be a click beside it, which closes the page) and the wheel over the playlist.
*/
qboolean UI_Music_KeyEvent( int key, qboolean down ) {
	if ( key == A_MOUSE1 && musicOverlayActive && uiInfo.uiDC.realTime - musicOverlayTime < 200
		&& uiInfo.uiDC.cursory >= MUSIC_OVERLAY_Y && uiInfo.uiDC.cursorx >= musicOverlayX ) {
		return qtrue;
	}
	if ( ( key == A_MWHEELUP || key == A_MWHEELDOWN ) && uiInfo.uiDC.realTime - plDrawn < 200
		&& Rect_ContainsPoint( &plRect, uiInfo.uiDC.cursorx, uiInfo.uiDC.cursory ) ) {
		if ( down ) {
			plScroll += key == A_MWHEELUP ? -3 : 3;
			Playlist_Clamp();
		}
		return qtrue;
	}
	return qfalse;
}
