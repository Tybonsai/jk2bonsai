/*
AI Padawans: the player's own play.

An AI Padawan learns to fight from the player whose it is: this computer's own player, whose play
client/cl_ai_padawan.cpp records on any server (Record My Play). ai_padawan/profiles.txt (under the
home folder) keeps a session for each of those recordings, and the player worked out from them for
the trainer (its one profile line, "me": trainer/corpus.py). Nothing here leaves this computer.

Other people's play is not learned from: an AI Padawan of someone else's comes as a public one
(client/cl_ai_padawan_registry.cpp), to fight or to be taught by. What an older version kept in the
file of the players of games this computer hosted, and the answers about them, is left out when
the file is read and gone from it the next time it is written.

  ai_padawan_play            what is kept, in the console
  ai_padawan_play show       sets what the MY PLAY DATA part shows of it (ui_ai_padawanSizes)
  ai_padawan_play list       every recording kept of the player's play
*/

#include "client.h"

#include <string>
#include <vector>
#include <ctime>

#define STORE_FILE		"profiles.txt"		// in the AI Padawans' folder
#define OWN_KEY			"me"

typedef struct {
	std::string	id, file, name, model;
	int			client, from, to, played;
	long long	real;
} playSession_t;

static struct {
	qboolean					loaded;
	qboolean					stale;			// the file holds what is kept no more: written again when next shown
	int							nextId;
	std::vector<playSession_t>	sessions;
} play;

// ---------------------------------------------------------------------------------------------
// the file

static std::vector<std::string> Play_Tokens( const std::string &line ) {
	std::vector<std::string>	out;
	size_t						i = 0;

	while ( i < line.size() ) {
		if ( line[i] == ' ' || line[i] == '\t' || line[i] == '\r' ) {
			i++;
		} else if ( line[i] == '/' && i + 1 < line.size() && line[i + 1] == '/' ) {
			break;
		} else if ( line[i] == '"' ) {
			size_t end = line.find( '"', i + 1 );

			if ( end == std::string::npos ) {
				end = line.size();
			}
			out.push_back( line.substr( i + 1, end - i - 1 ) );
			i = end + 1;
		} else {
			size_t end = line.find_first_of( " \t\r", i );

			if ( end == std::string::npos ) {
				end = line.size();
			}
			out.push_back( line.substr( i, end - i ) );
			i = end;
		}
	}
	return out;
}

static void Play_Load( void ) {
	fileHandle_t	f;
	int				len;
	std::string		text;

	if ( play.loaded ) {
		return;
	}
	play.loaded = qtrue;
	play.stale = qfalse;
	play.nextId = 1;
	play.sessions.clear();
	len = FS_AIPadawanOpenRead( STORE_FILE, &f );
	if ( !f ) {
		return;
	}
	if ( len > 0 ) {
		text.resize( len );
		FS_Read( &text[0], len, f );
	}
	FS_FCloseFile( f );
	for ( size_t at = 0; at < text.size(); ) {
		size_t						nl = text.find( '\n', at );
		std::vector<std::string>	t = Play_Tokens( text.substr( at, nl == std::string::npos ? std::string::npos : nl - at ) );

		at = nl == std::string::npos ? text.size() : nl + 1;
		if ( t.empty() ) {
			continue;
		}
		if ( t[0] == "next" && t.size() >= 2 ) {
			play.nextId = atoi( t[1].c_str() );
		} else if ( t[0] == "session" && t.size() >= 12 ) {
			playSession_t s;

			if ( t[2] != "own" ) {
				play.stale = qtrue;				// (a player of a game this computer hosted: learned from no more)
				continue;
			}
			s.id = t[1];
			s.file = t[3];
			s.client = atoi( t[4].c_str() );
			s.from = atoi( t[5].c_str() );
			s.to = atoi( t[6].c_str() );
			s.played = atoi( t[7].c_str() );
			s.real = atoll( t[8].c_str() );
			s.name = t[10];
			s.model = t[11];
			play.sessions.push_back( s );
		} else if ( t[0] == "answer" || t[0] == "scanned" || ( t[0] == "profile" && t.size() >= 2 && t[1] != OWN_KEY ) ) {
			play.stale = qtrue;
		}
	}
}

static int Play_Played( void ) {
	int played = 0;

	for ( const playSession_t &s : play.sessions ) {
		played += s.played;
	}
	return played;
}

static void Play_Save( void ) {
	fileHandle_t f = FS_AIPadawanOpenWrite( STORE_FILE );

	if ( !f ) {
		Com_Printf( S_COLOR_YELLOW "AI Padawans: " STORE_FILE " cannot be written\n" );
		return;
	}
	FS_Printf( f, "// The player's own play, for the AI Padawans to learn from (src/client/cl_ai_padawan_play.cpp), written by the game. "
		"It stays on this computer.\n// session: id, kind, file, client, the game's time from and to, milliseconds played, when (seconds "
		"since 1970), key, name, character\n// profile (worked out from the sessions): id, name, key, milliseconds played, 1, 0, sessions\n" );
	FS_Printf( f, "next %i\n", play.nextId );
	for ( const playSession_t &s : play.sessions ) {
		FS_Printf( f, "session %s own \"%s\" %i %i %i %i %lld \"" OWN_KEY "\" \"%s\" \"%s\"\n", s.id.c_str(), s.file.c_str(),
			s.client, s.from, s.to, s.played, s.real, s.name.c_str(), s.model.c_str() );
	}
	if ( !play.sessions.empty() ) {
		std::string ids;

		for ( const playSession_t &s : play.sessions ) {
			ids += " " + s.id;
		}
		FS_Printf( f, "profile " OWN_KEY " \"You\" \"" OWN_KEY "\" %i 1 0 sessions%s\n", Play_Played(), ids.c_str() );
	}
	FS_FCloseFile( f );
	play.stale = qfalse;
}

// a recording of this computer's own player is finished (cl_ai_padawan.cpp)
void CL_AIPadawanPlay_AddOwn( const char *file, int client, int from, int to, int played, long long real ) {
	playSession_t	s;
	char			clean[MAX_STRING_CHARS];

	Play_Load();
	Q_strncpyz( clean, Cvar_VariableString( "name" ), sizeof( clean ) );
	Q_CleanStr( clean, qfalse );
	s.id = va( "s%i", play.nextId++ );
	s.file = file;
	s.client = client;
	s.from = from;
	s.to = to;
	s.played = played;
	s.real = real;
	s.name = clean;
	s.model = Cvar_VariableString( "model" );
	play.sessions.push_back( s );
	Play_Save();
}

// ---------------------------------------------------------------------------------------------
// what is kept, in words

static std::string Play_Duration( int msec ) {
	int minutes = msec / 60000;

	if ( msec < 60000 ) {
		return va( "%i seconds", msec / 1000 );
	}
	if ( minutes < 60 ) {
		return va( "%i minute%s", minutes, minutes == 1 ? "" : "s" );
	}
	return va( "%i h %02i min", minutes / 60, minutes % 60 );
}

static std::string Play_Date( long long real ) {
	static const char	*months[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
	time_t				t = (time_t)real;
	struct tm			*tm = localtime( &t );

	if ( !tm ) {
		return "?";
	}
	return va( "%i %s, %02i:%02i", tm->tm_mday, months[tm->tm_mon % 12], tm->tm_hour, tm->tm_min );
}

// a file's size, as people read it
static std::string Play_Bytes( long long bytes ) {
	if ( bytes < 1024 * 1024 ) {
		return va( "%i KB", (int)( ( bytes + 1023 ) / 1024 ) );
	}
	if ( bytes < 1024LL * 1024 * 1024 ) {
		return va( "%.1f MB", bytes / ( 1024.0 * 1024.0 ) );
	}
	return va( "%.2f GB", bytes / ( 1024.0 * 1024.0 * 1024.0 ) );
}

// the files with the extension in a folder of the AI Padawans' folder, and their bytes (a game's
// .states.svrec is counted in the bytes, not as a game)
static int Play_Files( const char *folder, const char *ext, long long &bytes ) {
	const char	**files;
	int			n, i, count = 0;
	long long	len;

	files = FS_AIPadawanList( folder, ext, &n );
	for ( i = 0; i < n; i++ ) {
		len = FS_AIPadawanSize( va( "%s/%s", folder, files[i] ) );
		if ( len < 0 ) {
			continue;
		}
		bytes += len;
		if ( !strstr( files[i], ".states." ) ) {
			count++;
		}
	}
	Sys_FreeFileList( files );
	return count;
}

// how much play there is to learn from, and the network that learned from it (ui_ai_padawanSizes)
static void Play_Sizes( void ) {
	long long	own = 0, hosted = 0, nets = 0;
	int			ownFiles, hostedFiles, netFiles, len, played = Play_Played();
	char		name[MAX_QPATH];
	std::string	text;

	ownFiles = Play_Files( "me", ".obs", own );
	hostedFiles = Play_Files( "hosted", ".svrec", hosted );
	Play_Files( "hosted", ".obs", hosted );				// (what an older version made from a recording)
	netFiles = Play_Files( "networks", ".jkpn", nets );
	text = va( "Kept for reflection: your play, %s in %i game%s (%s).", played ? Play_Duration( played ).c_str() : "none yet",
		ownFiles, ownFiles == 1 ? "" : "s", Play_Bytes( own ).c_str() );
	if ( hostedFiles ) {
		// (sv_gameRecord's, and what an older version's Record Games left: played back, not learned from)
		text += va( " Recordings of hosted games, not reflected on: %i (%s).", hostedFiles, Play_Bytes( hosted ).c_str() );
	}
	Q_strncpyz( name, Cvar_VariableString( "sv_ai_padawanNet" ), sizeof( name ) );
	COM_StripExtension( name, name, sizeof( name ) );
	len = 0;
	if ( name[0] && !strchr( name, '/' ) && !strchr( name, '\\' ) && !strstr( name, ".." ) ) {
		len = (int)FS_AIPadawanSize( va( "networks/%s.jkpn", name ) );
	}
	if ( len > 0 ) {
		// (its numbers are 4 bytes each; the names and sizes around them are a few KB)
		text += va( " Network in use: %s, %s, about %s numbers learned.", name, Play_Bytes( len ).c_str(),
			len >= 4000000 ? va( "%.1f million", len / 4.0e6 ) : va( "%i thousand", len / 4000 ) );
	} else if ( netFiles ) {
		text += va( " No network in use; %i trained here (%s).", netFiles, Play_Bytes( nets ).c_str() );
	} else {
		text += " No network trained yet.";
	}
	Cvar_Set( "ui_ai_padawanSizes", text.c_str() );
}

// the player an AI Padawan of this computer's copies, in words, for its page: "you, 10 minutes of your play recorded"
std::string CL_AIPadawanPlay_Person( void ) {
	int played;

	Play_Load();
	played = Play_Played();
	return played ? "you, " + Play_Duration( played ) + " of your play recorded" : "you (none of your play recorded yet)";
}

static void CL_AIPadawanPlay_f( void ) {
	const char *what = Cmd_Argv( 1 );

	Play_Load();
	if ( play.stale ) {
		Play_Save();
	}
	if ( !Q_stricmp( what, "list" ) ) {
		for ( const playSession_t &s : play.sessions ) {
			Com_Printf( "    %s %s, %s, %s\n", s.id.c_str(), Play_Date( s.real ).c_str(), Play_Duration( s.played ).c_str(), s.file.c_str() );
		}
		Com_Printf( "%i recording%s of your play, %s\n", (int)play.sessions.size(), play.sessions.size() == 1 ? "" : "s",
			Play_Duration( Play_Played() ).c_str() );
		return;
	}
	if ( what[0] && Q_stricmp( what, "show" ) ) {
		Com_Printf( "ai_padawan_play [show | list]\n" );
		return;
	}
	Play_Sizes();
	if ( !what[0] ) {
		Com_Printf( "%s\n", Cvar_VariableString( "ui_ai_padawanSizes" ) );
	}
}

void CL_AIPadawanPlay_Init( void ) {
	Cvar_Get( "ui_ai_padawanSizes", "", CVAR_TEMP );
	Cmd_AddCommand( "ai_padawan_play", CL_AIPadawanPlay_f );
}

void CL_AIPadawanPlay_Shutdown( void ) {
	Cmd_RemoveCommand( "ai_padawan_play" );
}
