/*
===========================================================================
Names in colours and a font of their own

A name's colour codes (^1 to ^7) are all that other engines know. This engine lets a player give
each colour code of the name any colour, and the name a font. That rides in the userinfo's color1,
JK2's saber colour: a digit, of which JK2 reads the number at the start and which every server
passes on whole to every client (c1 of the players' config strings). After the digit:

	f<1-3>			the name's font (the renderer's nameStyleFonts)
	n<rrggbb>...	a colour for each colour code of the name, in their order

"4f2nff8800a0c0ff" is saber colour 4, font 2, the first code orange and the second pale blue.
A player on another engine sees the name in the codes' own colours, which the name editor of the
menus chooses as the nearest (ui_nameedit.c).

This file reads that for every player of the server, and for the player at this PC from the
settings (the name in use, and those of the saved profiles the menus list: ui_profile0 to 15, each
a line of keys with the name in n and its color1 in c1), and hands the list to the renderer, which
draws those names that way wherever they stand in a text (tr_font.cpp, RE_Font_SetNameStyles).
===========================================================================
*/
#include "client.h"

#define NAMES_PROFILES		16					// ui_profile0 to ui_profile15
#define NAMES_PROFILE_CHECK	250					// msec between two looks at them

static qboolean	namesChanged = qtrue;
static char		namesOwnName[64], namesOwnColor[MAX_CVAR_VALUE_STRING];
static unsigned	namesProfilesSum;
static int		namesProfilesTime;

static int Names_Hex( char c ) {
	return ( c >= '0' && c <= '9' ) ? c - '0' : ( c >= 'a' && c <= 'f' ) ? c - 'a' + 10 : ( c >= 'A' && c <= 'F' ) ? c - 'A' + 10 : -1;
}

// a name and its color1: the style, if there is more to it than the name says
static qboolean Names_Parse( const char *name, const char *color1, nameStyle_t *style ) {
	const char *p = color1;

	Com_Memset( style, 0, sizeof( *style ) );
	if ( !name[0] || strlen( name ) >= sizeof( style->name ) ) {
		return qfalse;
	}
	Q_strncpyz( style->name, name, sizeof( style->name ) );
	while ( *p >= '0' && *p <= '9' ) {
		p++;
	}
	if ( *p == 'f' && p[1] >= '1' && p[1] < '0' + NAME_STYLE_FONTS ) {
		style->font = p[1] - '0';
		p += 2;
	}
	if ( *p == 'n' ) {
		p++;
		while ( style->numColours < NAME_STYLE_COLOURS ) {
			int i, v[6];

			for ( i = 0; i < 6; i++ ) {
				v[i] = p[i] ? Names_Hex( p[i] ) : -1;
				if ( v[i] < 0 ) {
					break;
				}
			}
			if ( i < 6 ) {
				break;
			}
			style->colours[style->numColours][0] = (byte)( v[0] * 16 + v[1] );
			style->colours[style->numColours][1] = (byte)( v[2] * 16 + v[3] );
			style->colours[style->numColours][2] = (byte)( v[4] * 16 + v[5] );
			style->numColours++;
			p += 6;
		}
	}
	return (qboolean)( style->numColours > 0 || style->font > 0 );
}

// a player's config string or the player's own settings changed
void CL_Names_Changed( void ) {
	namesChanged = qtrue;
}

void CL_Names_Frame( void ) {
	nameStyle_t	styles[MAX_CLIENTS + 1 + NAMES_PROFILES];
	char		name[64], color[MAX_CVAR_VALUE_STRING], profile[1024];
	int			i, count = 0;

	if ( !cls.rendererStarted || !re.Font_SetNameStyles ) {
		return;
	}
	Cvar_VariableStringBuffer( "name", name, sizeof( name ) );
	Cvar_VariableStringBuffer( "color1", color, sizeof( color ) );
	if ( strcmp( name, namesOwnName ) || strcmp( color, namesOwnColor ) ) {
		Q_strncpyz( namesOwnName, name, sizeof( namesOwnName ) );
		Q_strncpyz( namesOwnColor, color, sizeof( namesOwnColor ) );
		namesChanged = qtrue;
	}
	if ( cls.realtime - namesProfilesTime >= NAMES_PROFILE_CHECK || cls.realtime < namesProfilesTime ) {
		unsigned sum = 0;

		namesProfilesTime = cls.realtime;
		for ( i = 0; i < NAMES_PROFILES; i++ ) {
			const char *p;

			Cvar_VariableStringBuffer( va( "ui_profile%i", i ), profile, sizeof( profile ) );
			for ( p = profile; *p; p++ ) {
				sum = sum * 31 + (byte)*p;
			}
			sum = sum * 31 + 1;
		}
		if ( sum != namesProfilesSum ) {
			namesProfilesSum = sum;
			namesChanged = qtrue;
		}
	}
	if ( !namesChanged ) {
		return;
	}
	namesChanged = qfalse;

	// the player's own name as the settings have it: the menus show it before any server does
	if ( Names_Parse( name, color, &styles[count] ) ) {
		count++;
	}
	if ( cls.state >= CA_PRIMED ) {
		for ( i = 0; i < MAX_CLIENTS; i++ ) {
			const char *cs = cl.gameState.stringData + cl.gameState.stringOffsets[CS_PLAYERS + i];

			if ( !cs[0] ) {
				continue;
			}
			Q_strncpyz( name, Info_ValueForKey( cs, "n" ), sizeof( name ) );
			Q_strncpyz( color, Info_ValueForKey( cs, "c1" ), sizeof( color ) );
			if ( Names_Parse( name, color, &styles[count] ) ) {
				count++;
			}
		}
	}
	for ( i = 0; i < NAMES_PROFILES; i++ ) {
		Cvar_VariableStringBuffer( va( "ui_profile%i", i ), profile, sizeof( profile ) );
		if ( !profile[0] ) {
			continue;
		}
		Q_strncpyz( name, Info_ValueForKey( profile, "n" ), sizeof( name ) );
		Q_strncpyz( color, Info_ValueForKey( profile, "c1" ), sizeof( color ) );
		if ( Names_Parse( name, color, &styles[count] ) ) {
			count++;
		}
	}
	re.Font_SetNameStyles( count, styles );
}
