/*
===========================================================================
Player profiles

A profile is what the PLAYER page sets: the name (with its colours and font), the character and the
lightsaber's colour. Up to PROFILE_MAX of them are kept, in the settings ui_profile0 to
ui_profile15, each a line of keys and values:

  n   name            m   model            c1  color1            c2  color2
  ca  ui_cc_applied (the custom character last applied, the character grid's first tile)
  sh  saberhilt (the lightsaber's hilt, 0-3)

ui_profile is the number of the one in use. There is nothing to save: whatever of those settings
changes belongs to the profile in use at once (looked at a few times a second while a menu shows).
Choosing another in the page's Profile list (a dropdown list of the settings named ui_profile<n>:
ui_shared.c, dropCvars) puts its values in the settings. The profiles are kept in a row from 0, and
the first time the settings as they are become the first.

  uiScript profile new               another profile, a copy of the one in use, and uses it
                                     (and opens the name editor: its name tells it from the others)
  uiScript profile rename            opens the name editor (edit_name) for the profile in use
  uiScript profile askDelete         opens the pop-up that asks (ui/jk2mv/model/profiles.txt), where
                                     there is more than one profile
  uiScript profile delete            forgets the profile in use; the one before it is used
  uiScript profile deleteCharacter   forgets the custom character: the grid's first tile is empty
                                     again, and a player wearing it wears the default

While the AI Padawan list is open (ui_ai_padawans.c) the same settings are an AI Padawan's: the profile in use keeps what
it had and gets it back when the list closes (UI_Profiles_Line, _ApplyLine, _Sync, _Restore).
===========================================================================
*/
#include "ui_local.h"

#define PROFILE_MAX		16
#define PROFILE_SIZE	1024
#define PROFILE_KEYS	6
#define PROFILE_CHECK	250				// msec between two looks at the settings

static const char	*profileKeys[PROFILE_KEYS] = { "n", "m", "c1", "c2", "ca", "sh" };
static const char	*profileCvars[PROFILE_KEYS] = { "name", "model", "color1", "color2", "ui_cc_applied", "saberhilt" };

static qboolean		profilesReady;
static int			profileCurrent = -1, profileChecked;

static void Profile_Get( int n, char *out, int size ) {
	trap_Cvar_VariableStringBuffer( va( "ui_profile%i", n ), out, size );
}

static int Profile_Count( void ) {
	char	value[PROFILE_SIZE];
	int		n;

	for ( n = 0; n < PROFILE_MAX; n++ ) {
		Profile_Get( n, value, sizeof( value ) );
		if ( !value[0] ) {
			break;
		}
	}
	return n;
}

// the settings as they are, as a profile's line
void UI_Profiles_Line( char *out, int size ) {
	char	value[256];
	int		i, k;

	out[0] = 0;
	for ( i = 0; i < PROFILE_KEYS; i++ ) {
		trap_Cvar_VariableStringBuffer( profileCvars[i], value, sizeof( value ) );
		for ( k = 0; value[k]; k++ ) {
			if ( value[k] == '\\' || value[k] == ';' || value[k] == '"' ) {
				value[k] = '.';				// (what such a line cannot hold)
			}
		}
		if ( value[0] ) {
			Q_strcat( out, size, va( "\\%s\\%s", profileKeys[i], value ) );
		}
	}
	if ( !out[0] ) {
		Q_strncpyz( out, "\\n\\Padawan", size );
	}
}

// a line's values into the settings
void UI_Profiles_ApplyLine( const char *line ) {
	char		value[256];
	const char	*slash;
	int			i;

	if ( !line[0] ) {
		return;
	}
	for ( i = 0; i < PROFILE_KEYS; i++ ) {
		Q_strncpyz( value, Info_ValueForKey( line, profileKeys[i] ), sizeof( value ) );
		if ( !value[0] && i < 2 ) {
			continue;						// no name or no model: what there is stays
		}
		trap_Cvar_Set( profileCvars[i], value[0] ? value : ( i == 2 || i == 3 ) ? "4" : i == 5 ? "0" : "" );
	}
	// what goes with them: the page's own copy of the name, the model for team games, the saber
	// colour the menus show, and the character the Custom Character screen opens with
	trap_Cvar_VariableStringBuffer( "name", value, sizeof( value ) );
	trap_Cvar_Set( "ui_Name", value );
	trap_Cvar_VariableStringBuffer( "model", value, sizeof( value ) );
	trap_Cvar_Set( "team_model", value );
	UI_SaberColorChanged();
	Q_strncpyz( value, Info_ValueForKey( line, "ca" ), sizeof( value ) );
	slash = strchr( value, '/' );
	if ( !Q_stricmpn( value, "cc_", 3 ) && slash ) {
		trap_Cvar_Set( "ui_cc_skin", slash + 1 );
		value[slash - value] = 0;
		trap_Cvar_Set( "ui_cc_code", value + 3 );
	}
}

// a profile's values into the settings
static void Profile_Apply( int n ) {
	char	line[PROFILE_SIZE];

	Profile_Get( n, line, sizeof( line ) );
	UI_Profiles_ApplyLine( line );
}

static void Profile_Use( int n ) {
	profileCurrent = n;
	trap_Cvar_Set( "ui_profile", va( "%i", n ) );
}

/*
Called while a menu shows. The first time: the settings as they are become the first profile.
After that: another profile was chosen in the list, or the settings changed and the profile in use
takes them.
*/
void UI_Profiles_Frame( void ) {
	char	line[PROFILE_SIZE], now[PROFILE_SIZE];
	int		n, count;

	if ( !profilesReady ) {
		trap_Cvar_Register( NULL, "ui_profile", "0", CVAR_ARCHIVE | CVAR_GLOBAL );
		for ( n = 0; n < PROFILE_MAX; n++ ) {
			trap_Cvar_Register( NULL, va( "ui_profile%i", n ), "", CVAR_ARCHIVE | CVAR_GLOBAL );
		}
		profilesReady = qtrue;
		profileCurrent = -1;
	} else if ( uiInfo.uiDC.realTime - profileChecked < PROFILE_CHECK && uiInfo.uiDC.realTime >= profileChecked ) {
		return;
	}
	profileChecked = uiInfo.uiDC.realTime;

	if ( UI_AIPadawans_Frame() ) {
		return;								// the settings are an AI Padawan's for now: the profile in use keeps its own
	}
	count = Profile_Count();
	n = (int)trap_Cvar_VariableValue( "ui_profile" );
	if ( !count ) {
		UI_Profiles_Line( now, sizeof( now ) );
		trap_Cvar_Set( "ui_profile0", now );
		Profile_Use( 0 );
		return;
	}
	if ( n < 0 || n >= count ) {
		n = profileCurrent >= 0 && profileCurrent < count ? profileCurrent : 0;
		Profile_Use( n );
	}
	if ( profileCurrent < 0 ) {
		profileCurrent = n;					// the first look: the settings are as that profile left them, or newer
	} else if ( n != profileCurrent ) {
		profileCurrent = n;					// another was chosen
		Profile_Apply( n );
		return;
	}
	Profile_Get( n, line, sizeof( line ) );
	UI_Profiles_Line( now, sizeof( now ) );
	if ( strcmp( line, now ) ) {
		trap_Cvar_Set( va( "ui_profile%i", n ), now );
	}
}

// what was changed just now is the profile's in use
void UI_Profiles_Sync( void ) {
	profileChecked = 0;
	UI_Profiles_Frame();
}

// the profile in use into the settings again
void UI_Profiles_Restore( void ) {
	int n = (int)trap_Cvar_VariableValue( "ui_profile" );

	if ( n < 0 || n >= Profile_Count() ) {
		n = 0;
	}
	Profile_Apply( n );
	profileCurrent = n;
}

void UI_Profiles_Script( const char **args ) {
	const char	*what = "";
	char		line[PROFILE_SIZE], value[256];
	int			n, count;

	if ( !String_Parse( args, &what ) || UI_AIPadawans_Editing() ) {
		return;
	}
	profileChecked = 0;
	UI_Profiles_Frame();					// what was changed just now is the profile's in use
	count = Profile_Count();
	if ( !Q_stricmp( what, "new" ) ) {
		if ( count >= PROFILE_MAX ) {
			return;
		}
		UI_Profiles_Line( line, sizeof( line ) );
		trap_Cvar_Set( va( "ui_profile%i", count ), line );
		Profile_Use( count );
		Menus_OpenByName( "edit_name" );	// (a profile is told from the others by its name: the new one's, at once)
	} else if ( !Q_stricmp( what, "rename" ) ) {
		Menus_OpenByName( "edit_name" );	// (the name editor edits ui_Name: the profile's in use)
	} else if ( !Q_stricmp( what, "askDelete" ) ) {
		if ( count > 1 ) {
			trap_Cvar_VariableStringBuffer( "name", value, sizeof( value ) );
			trap_Cvar_Set( "ui_profileName", value );
			Menus_OpenByName( "profile_delete" );
		}
	} else if ( !Q_stricmp( what, "delete" ) ) {
		if ( count < 2 || profileCurrent < 0 || profileCurrent >= count ) {
			return;
		}
		for ( n = profileCurrent; n < count - 1; n++ ) {
			Profile_Get( n + 1, line, sizeof( line ) );
			trap_Cvar_Set( va( "ui_profile%i", n ), line );
		}
		trap_Cvar_Set( va( "ui_profile%i", count - 1 ), "" );
		n = profileCurrent > 0 ? profileCurrent - 1 : 0;
		Profile_Use( n );
		Profile_Apply( n );
	} else if ( !Q_stricmp( what, "deleteCharacter" ) ) {
		trap_Cvar_VariableStringBuffer( "model", value, sizeof( value ) );
		if ( !Q_stricmpn( value, "cc_", 3 ) ) {
			trap_Cvar_Set( "model", "kyle/default" );
			trap_Cvar_Set( "team_model", "kyle/default" );
		}
		trap_Cvar_Set( "ui_cc_applied", "" );
		trap_Cvar_Set( "ui_cc_code", "" );
		trap_Cvar_Set( "ui_cc_skin", "" );
	}
}
