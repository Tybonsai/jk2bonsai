/*
AI Padawans: the players they know.

AI Padawans learn to fight from people: this computer's own player (client/cl_ai_padawan.cpp, on
any server) and the players of the games it hosts with Record Games on (server/sv_record.cpp, whose
<recording>.players says who played in each). A player is known by name on a server: the same name
in another game may be the same person or another, so before two games of a name are one player's,
the user is asked (the pop-up Players Seen, Setup, JK2BONSAI): the same player, not the same, not
sure, or always the same (a name trusted on that server).

ai_padawan/profiles.txt (under the home folder) keeps what was seen, a session for each time a
player played under a name, and the user's answers. The players are worked out from those every
time, in the order the sessions were played, so an answer taken back (undo) undoes what followed
from it. The players worked out are written in the same file for the trainer (profile lines).

Bots are never learned from, and the player of this computer counts in a game it hosts only through
its own recording. A session of less than 30 seconds of play is not kept. Nothing leaves this
computer.

  ai_padawan_players                   the pop-up: what was seen, and the next question
  ai_padawan_players show              reads new recordings' players and sets the pop-up's cvars
  ai_padawan_players answer <same|notsame|unsure|always>
  ai_padawan_players undo              takes back the last answer
  ai_padawan_players list              every player and their sessions
  ai_padawan_players blend [new]       the chosen AI Padawan's blend (ui_ai_padawanBlend) in words
                                       (ui_ai_padawanBlendText); new: another, drawn at random
  ai_padawan_players people [<page>|next|prev]
                                       the people a new AI Padawan can copy (ADD in the AI Padawans tab,
                                       ui/jk2mv/model/ai_padawan_add.txt), a page of 8: this computer's player
                                       first, then the others, the longest played first.
                                       ui_ai_padawanPerson<i> says who (name, where, how long),
                                       ui_ai_padawanPersonRow<i> 1 where there is one (0: none),
                                       ui_ai_padawanPersonOn<i> 1 for the one chosen, ui_ai_padawanPeoplePage
                                       which page ("1-8 of 12"), ui_ai_padawanPeopleMore 1 with more pages
  ai_padawan_players pick <i>          the person of row i of the page: ui_ai_padawanAddWho (their id),
                                       ui_ai_padawanAddWhoName (their name)

A blend is whose style an AI Padawan plays in (the server's sv_ai_padawan.cpp): players by their
profile ids with weights, "me:55,s3:30,-:15", "-" no player's (how people play in general). A new
one takes one to four players, the players seen longer likelier and weighing more, and no other
player above a third (the rest is no player's): a blend, not anyone's copy. This computer's own
player may weigh anything up to all of it.
*/

#include "client.h"

#include <string>
#include <vector>
#include <set>
#include <algorithm>
#include <ctime>
#include <cmath>

#define STORE_FILE		"profiles.txt"		// in the AI Padawans' folder
#define LEAST_PLAYED	30000					// milliseconds: a session of less play is not kept
#define OWN_KEY			"me"
#define HOSTED_SERVER	"this computer"
#define BLEND_MOST		4						// players in a new blend
#define BLEND_CAP		33						// percent: the most another player weighs in a blend
#define BLEND_NOBODY	"-"						// no player's style

typedef struct {
	std::string	id, kind, file, key, name, model;
	int			client, from, to, played;
	long long	real;
} plSession_t;

typedef struct {
	std::string what, a, b;
} plAnswer_t;

typedef struct {
	std::string			id, key, name;
	std::vector<int>	sessions;
	qboolean			trusted, provisional;
	int					played;
	long long			last;
} plProfile_t;

static struct {
	qboolean					loaded;
	int							nextId;
	std::vector<plSession_t>	sessions;
	std::vector<plAnswer_t>		answers;
	std::vector<std::string>	scanned;
	// worked out from those
	std::vector<plProfile_t>	profiles;
	int							asking, askAgainst;		// the session asked about, the player it may be (-1: none)
	int							questions;
} pl;

// ---------------------------------------------------------------------------------------------
// the file

static std::vector<std::string> Pl_Tokens( const std::string &line ) {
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

static void Pl_Load( void ) {
	fileHandle_t	f;
	int				len;
	std::string		text;

	if ( pl.loaded ) {
		return;
	}
	pl.loaded = qtrue;
	pl.nextId = 1;
	pl.sessions.clear();
	pl.answers.clear();
	pl.scanned.clear();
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
		std::vector<std::string>	t = Pl_Tokens( text.substr( at, nl == std::string::npos ? std::string::npos : nl - at ) );

		at = nl == std::string::npos ? text.size() : nl + 1;
		if ( t.empty() ) {
			continue;
		}
		if ( t[0] == "next" && t.size() >= 2 ) {
			pl.nextId = atoi( t[1].c_str() );
		} else if ( t[0] == "scanned" && t.size() >= 2 ) {
			pl.scanned.push_back( t[1] );
		} else if ( t[0] == "session" && t.size() >= 12 ) {
			plSession_t s;

			s.id = t[1];
			s.kind = t[2];
			s.file = t[3];
			s.client = atoi( t[4].c_str() );
			s.from = atoi( t[5].c_str() );
			s.to = atoi( t[6].c_str() );
			s.played = atoi( t[7].c_str() );
			s.real = atoll( t[8].c_str() );
			s.key = t[9];
			s.name = t[10];
			s.model = t[11];
			pl.sessions.push_back( s );
		} else if ( t[0] == "answer" && t.size() >= 3 ) {
			pl.answers.push_back( { t[1], t[2], t.size() >= 4 ? t[3] : "" } );
		}
	}
}

static void Pl_Save( void ) {
	fileHandle_t f = FS_AIPadawanOpenWrite( STORE_FILE );

	if ( !f ) {
		Com_Printf( S_COLOR_YELLOW "AI Padawans: " STORE_FILE " cannot be written\n" );
		return;
	}
	FS_Printf( f, "// The players AI Padawans know (src/client/cl_ai_padawan_players.cpp), written by the game. It stays on this "
		"computer.\n// session: id, kind, file, client, the game's time from and to, milliseconds played, when (seconds since 1970), "
		"key, name, character\n// answer: same <session> <player> | notsame <session> <player> | unsure <session> | always <player>\n"
		"// profile (worked out from the rest): id, name, key, milliseconds played, trusted, waiting for an answer, sessions\n" );
	FS_Printf( f, "next %i\n", pl.nextId );
	for ( const std::string &s : pl.scanned ) {
		FS_Printf( f, "scanned \"%s\"\n", s.c_str() );
	}
	for ( const plSession_t &s : pl.sessions ) {
		FS_Printf( f, "session %s %s \"%s\" %i %i %i %i %lld \"%s\" \"%s\" \"%s\"\n", s.id.c_str(), s.kind.c_str(), s.file.c_str(),
			s.client, s.from, s.to, s.played, s.real, s.key.c_str(), s.name.c_str(), s.model.c_str() );
	}
	for ( const plAnswer_t &a : pl.answers ) {
		FS_Printf( f, "answer %s %s%s%s\n", a.what.c_str(), a.a.c_str(), a.b.empty() ? "" : " ", a.b.c_str() );
	}
	for ( const plProfile_t &p : pl.profiles ) {
		std::string ids;

		for ( int i : p.sessions ) {
			ids += " " + pl.sessions[i].id;
		}
		FS_Printf( f, "profile %s \"%s\" \"%s\" %i %i %i sessions%s\n", p.id.c_str(), p.name.c_str(), p.key.c_str(), p.played,
			p.trusted ? 1 : 0, p.provisional ? 1 : 0, ids.c_str() );
	}
	FS_FCloseFile( f );
}

// ---------------------------------------------------------------------------------------------
// the players, worked out from the sessions and the answers

static long long Pl_End( const plSession_t &s ) {
	return s.real + ( s.to > s.from ? ( s.to - s.from ) / 1000 : s.played / 1000 );
}

// were they playing at the same time (then they are not one person)?
static qboolean Pl_Together( const plSession_t &s, const plProfile_t &p ) {
	for ( int i : p.sessions ) {
		const plSession_t &o = pl.sessions[i];

		if ( s.real < Pl_End( o ) && o.real < Pl_End( s ) ) {
			return qtrue;
		}
	}
	return qfalse;
}

static void Pl_Join( plProfile_t &p, int i ) {
	p.sessions.push_back( i );
	p.played += pl.sessions[i].played;
	p.last = std::max( p.last, pl.sessions[i].real );
}

static void Pl_Derive( void ) {
	std::vector<int>				order;
	std::set<std::string>			always;
	std::set<std::pair<std::string, std::string>>	notSame;
	std::vector<const plAnswer_t *>	answerOf( pl.sessions.size(), (const plAnswer_t *)NULL );
	size_t							i;

	pl.profiles.clear();
	pl.asking = pl.askAgainst = -1;
	pl.questions = 0;
	for ( const plAnswer_t &a : pl.answers ) {
		if ( a.what == "always" ) {
			always.insert( a.a );
		} else if ( a.what == "notsame" ) {
			notSame.insert( { a.a, a.b } );
		}
	}
	for ( i = 0; i < pl.sessions.size(); i++ ) {
		order.push_back( (int)i );
		for ( const plAnswer_t &a : pl.answers ) {
			if ( ( a.what == "same" || a.what == "unsure" ) && a.a == pl.sessions[i].id ) {
				answerOf[i] = &a;				// (the last one)
			}
		}
	}
	std::stable_sort( order.begin(), order.end(), []( int a, int b ) { return pl.sessions[a].real < pl.sessions[b].real; } );

	for ( int idx : order ) {
		const plSession_t	&s = pl.sessions[idx];
		const plAnswer_t	*ans = answerOf[idx];
		std::vector<int>	maybe;
		int					target = -1;

		if ( s.kind == "own" ) {
			for ( i = 0; i < pl.profiles.size() && pl.profiles[i].id != OWN_KEY; i++ ) {
			}
			if ( i == pl.profiles.size() ) {
				plProfile_t me = {};

				me.id = me.key = OWN_KEY;
				me.name = "You";
				me.trusted = qtrue;
				pl.profiles.push_back( me );
			}
			Pl_Join( pl.profiles[i], idx );
			continue;
		}
		for ( i = 0; i < pl.profiles.size(); i++ ) {
			const plProfile_t &p = pl.profiles[i];

			if ( p.key == s.key && !p.provisional && !notSame.count( { s.id, p.id } ) && !Pl_Together( s, p ) ) {
				maybe.push_back( (int)i );
			}
		}
		if ( ans && ans->what == "same" ) {
			for ( int m : maybe ) {
				if ( pl.profiles[m].id == ans->b ) {
					target = m;
				}
			}
		}
		if ( target < 0 && !( ans && ans->what == "unsure" ) ) {
			for ( int m : maybe ) {
				if ( pl.profiles[m].trusted ) {
					target = m;
					break;
				}
			}
		}
		if ( target >= 0 ) {
			Pl_Join( pl.profiles[target], idx );
			continue;
		}
		{
			plProfile_t p = {};

			p.id = s.id;
			p.key = s.key;
			p.name = s.name;
			p.trusted = (qboolean)always.count( s.id );
			if ( ans && ans->what == "unsure" ) {
				p.provisional = qtrue;				// its own, until more is known; not asked again
			} else if ( !maybe.empty() ) {
				int best = maybe[0];

				for ( int m : maybe ) {
					if ( pl.profiles[m].played > pl.profiles[best].played ) {
						best = m;
					}
				}
				p.provisional = qtrue;
				pl.questions++;
				if ( pl.asking < 0 ) {
					pl.asking = idx;
					pl.askAgainst = best;
				}
			}
			Pl_Join( p, idx );
			pl.profiles.push_back( p );
		}
	}
}

// ---------------------------------------------------------------------------------------------
// new sessions

static std::string Pl_Clean( const char *name ) {
	char clean[MAX_STRING_CHARS];

	Q_strncpyz( clean, name, sizeof( clean ) );
	Q_CleanStr( clean, qfalse );
	return clean;
}

static std::string Pl_Key( const char *server, const std::string &clean ) {
	std::string key = std::string( server ) + ";";

	for ( char c : clean ) {
		key += (char)tolower( (unsigned char)c );
	}
	return key;
}

// what the games this computer hosted and recorded say of who played (hosted/<name>.players)
static qboolean Pl_Scan( void ) {
	const char	**files;
	int			n, i;
	qboolean	changed = qfalse;

	files = FS_AIPadawanList( "hosted", ".players", &n );
	for ( i = 0; i < n; i++ ) {
		std::string	name = files[i], text, recording;
		void		*data;
		int			len;

		if ( std::find( pl.scanned.begin(), pl.scanned.end(), name ) != pl.scanned.end() ) {
			continue;
		}
		len = FS_AIPadawanReadFile( va( "hosted/%s", name.c_str() ), &data );
		if ( len < 0 || !data ) {
			continue;
		}
		text.assign( (const char *)data, len );
		FS_FreeFile( data );
		pl.scanned.push_back( name );
		changed = qtrue;
		recording = "hosted/" + name.substr( 0, name.size() - strlen( ".players" ) ) + ".svrec";
		for ( size_t at = 0; at < text.size(); ) {
			size_t						nl = text.find( '\n', at );
			std::vector<std::string>	t = Pl_Tokens( text.substr( at, nl == std::string::npos ? std::string::npos : nl - at ) );
			plSession_t					s;

			at = nl == std::string::npos ? text.size() : nl + 1;
			// player <client> <from> <to> <played> <bot> <local> <real> "<name>" "<model>"
			if ( t.size() < 10 || t[0] != "player" || atoi( t[5].c_str() ) || atoi( t[6].c_str() ) || atoi( t[4].c_str() ) < LEAST_PLAYED ) {
				continue;					// bots are not learned from; this computer's player has its own recording
			}
			s.id = va( "s%i", pl.nextId++ );
			s.kind = "hosted";
			s.file = recording;
			s.client = atoi( t[1].c_str() );
			s.from = atoi( t[2].c_str() );
			s.to = atoi( t[3].c_str() );
			s.played = atoi( t[4].c_str() );
			s.real = atoll( t[7].c_str() );
			s.name = Pl_Clean( t[8].c_str() );
			s.key = Pl_Key( HOSTED_SERVER, s.name );
			s.model = t[9];
			if ( s.name.empty() ) {
				continue;
			}
			pl.sessions.push_back( s );
		}
	}
	Sys_FreeFileList( files );
	return changed;
}

// a recording of this computer's own player is finished (cl_ai_padawan.cpp)
void CL_AIPadawanPlayers_AddOwn( const char *file, int client, int from, int to, int played, long long real ) {
	plSession_t s;

	Pl_Load();
	s.id = va( "s%i", pl.nextId++ );
	s.kind = "own";
	s.file = file;
	s.client = client;
	s.from = from;
	s.to = to;
	s.played = played;
	s.real = real;
	s.key = OWN_KEY;
	s.name = Pl_Clean( Cvar_VariableString( "name" ) );
	s.model = Cvar_VariableString( "model" );
	pl.sessions.push_back( s );
	Pl_Derive();
	Pl_Save();
}

// ---------------------------------------------------------------------------------------------
// the pop-up

static std::string Pl_Duration( int msec ) {
	int minutes = msec / 60000;

	if ( msec < 60000 ) {
		return va( "%i seconds", msec / 1000 );
	}
	if ( minutes < 60 ) {
		return va( "%i minute%s", minutes, minutes == 1 ? "" : "s" );
	}
	return va( "%i h %02i min", minutes / 60, minutes % 60 );
}

static std::string Pl_Date( long long real ) {
	static const char	*months[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
	time_t				t = (time_t)real;
	struct tm			*tm = localtime( &t );

	if ( !tm ) {
		return "?";
	}
	return va( "%i %s, %02i:%02i", tm->tm_mday, months[tm->tm_mon % 12], tm->tm_hour, tm->tm_min );
}

static std::string Pl_Looks( const std::string &model ) {
	std::string m = model.substr( 0, model.find( '/' ) );

	if ( !Q_stricmpn( m.c_str(), "cc_", 3 ) ) {					// the character creator's
		return "a created character";
	}
	return m.empty() ? "?" : m;
}

// a file's size, as people read it
static std::string Pl_Bytes( long long bytes ) {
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
static int Pl_Files( const char *folder, const char *ext, long long &bytes ) {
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
static void Pl_Sizes( void ) {
	long long	own = 0, hosted = 0, nets = 0;
	int			ownFiles, hostedFiles, netFiles, len;
	char		name[MAX_QPATH];
	std::string	text;

	ownFiles = Pl_Files( "me", ".obs", own );
	hostedFiles = Pl_Files( "hosted", ".svrec", hosted );
	Pl_Files( "hosted", ".obs", hosted );				// (what a game's players saw, made from a recording)
	netFiles = Pl_Files( "networks", ".jkpn", nets );
	text = va( "Kept for training: your play, %i game%s (%s); games you hosted, %i (%s).", ownFiles, ownFiles == 1 ? "" : "s",
		Pl_Bytes( own ).c_str(), hostedFiles, Pl_Bytes( hosted ).c_str() );
	Q_strncpyz( name, Cvar_VariableString( "sv_ai_padawanNet" ), sizeof( name ) );
	COM_StripExtension( name, name, sizeof( name ) );
	len = 0;
	if ( name[0] && !strchr( name, '/' ) && !strchr( name, '\\' ) && !strstr( name, ".." ) ) {
		len = (int)FS_AIPadawanSize( va( "networks/%s.jkpn", name ) );
	}
	if ( len > 0 ) {
		// (its numbers are 4 bytes each; the names and sizes around them are a few KB)
		text += va( " Network in use: %s, %s, about %s numbers learned.", name, Pl_Bytes( len ).c_str(),
			len >= 4000000 ? va( "%.1f million", len / 4.0e6 ) : va( "%i thousand", len / 4000 ) );
	} else if ( netFiles ) {
		text += va( " No network in use; %i trained here (%s).", netFiles, Pl_Bytes( nets ).c_str() );
	} else {
		text += " No network trained yet.";
	}
	Cvar_Set( "ui_ai_padawanSizes", text.c_str() );
}

static void Pl_Show( void ) {
	int		own = 0, others = 0, othersPlayed = 0;
	char	line[MAX_STRING_CHARS];

	for ( const plProfile_t &p : pl.profiles ) {
		if ( p.id == OWN_KEY ) {
			own = p.played;
		} else {
			others++;
			othersPlayed += p.played;
		}
	}
	Com_sprintf( line, sizeof( line ), "Your own play: %s. Players in games you hosted: %i (%s).", own ? Pl_Duration( own ).c_str() : "none yet",
		others, Pl_Duration( othersPlayed ).c_str() );
	Cvar_Set( "ui_ai_padawanPlayers", line );
	Pl_Sizes();
	Cvar_Set( "ui_ai_padawanAskCount", va( "%i", pl.questions ) );
	if ( pl.asking >= 0 ) {
		const plSession_t	&s = pl.sessions[pl.asking];
		const plProfile_t	&p = pl.profiles[pl.askAgainst];
		const plSession_t	&first = pl.sessions[p.sessions[0]];

		Cvar_Set( "ui_ai_padawanAskTitle", pl.questions > 1 ? va( "Same player? (%i to answer)", pl.questions ) : "Same player?" );
		Com_sprintf( line, sizeof( line ), "%s played in a game you hosted on %s, for %s, as %s.", s.name.c_str(), Pl_Date( s.real ).c_str(),
			Pl_Duration( s.played ).c_str(), Pl_Looks( s.model ).c_str() );
		Cvar_Set( "ui_ai_padawanAsk1", line );
		Com_sprintf( line, sizeof( line ), "Is it the %s of %i earlier game%s (%s, last on %s, as %s)?", p.name.c_str(),
			(int)p.sessions.size(), p.sessions.size() == 1 ? "" : "s", Pl_Duration( p.played ).c_str(), Pl_Date( p.last ).c_str(),
			Pl_Looks( first.model ).c_str() );
		Cvar_Set( "ui_ai_padawanAsk2", line );
	} else {
		Cvar_Set( "ui_ai_padawanAskTitle", "Nothing to ask" );
		Cvar_Set( "ui_ai_padawanAsk1", pl.sessions.empty() ? "No player has been seen yet." : "Every player seen is sorted out." );
		Cvar_Set( "ui_ai_padawanAsk2", "" );
	}
	line[0] = 0;
	if ( !pl.answers.empty() ) {
		const plAnswer_t	&a = pl.answers.back();
		std::string			who = a.a;

		for ( const plSession_t &s : pl.sessions ) {
			if ( s.id == a.a ) {
				who = s.name + " of " + Pl_Date( s.real );
			}
		}
		if ( a.what == "same" ) {
			Com_sprintf( line, sizeof( line ), "Your last answer: %s is the player you knew.", who.c_str() );
		} else if ( a.what == "notsame" ) {
			Com_sprintf( line, sizeof( line ), "Your last answer: %s is not the player you knew.", who.c_str() );
		} else if ( a.what == "unsure" ) {
			Com_sprintf( line, sizeof( line ), "Your last answer: not sure of %s.", who.c_str() );
		} else if ( a.what == "always" ) {
			Com_sprintf( line, sizeof( line ), "Your last answer: that name is always the same player." );
		}
	}
	Cvar_Set( "ui_ai_padawanUndo", line );
	Cvar_Set( "ui_ai_padawanCanUndo", line[0] ? "1" : "0" );	// the menu's hideCvar cannot test for an empty value
}

// ---------------------------------------------------------------------------------------------
// the people a new AI Padawan can copy

#define PEOPLE_PAGE		8

static int	plPeoplePage;

// this computer's player first (there even with no play recorded yet), then the others, the longest played first
static std::vector<plProfile_t> Pl_People( void ) {
	std::vector<plProfile_t>	people;
	plProfile_t					me = {};

	me.id = me.key = OWN_KEY;
	me.name = "You";
	for ( const plProfile_t &p : pl.profiles ) {
		if ( p.id == OWN_KEY ) {
			me = p;
		} else {
			people.push_back( p );
		}
	}
	std::stable_sort( people.begin(), people.end(), []( const plProfile_t &a, const plProfile_t &b ) { return a.played > b.played; } );
	people.insert( people.begin(), me );
	return people;
}

static void Pl_ShowPeople( void ) {
	std::vector<plProfile_t>	people = Pl_People();
	std::string					chosen = Cvar_VariableString( "ui_ai_padawanAddWho" );
	int							pages = ( (int)people.size() + PEOPLE_PAGE - 1 ) / PEOPLE_PAGE;

	plPeoplePage = Com_Clampi( 0, pages - 1, plPeoplePage );
	for ( int i = 0; i < PEOPLE_PAGE; i++ ) {
		size_t at = (size_t)( plPeoplePage * PEOPLE_PAGE + i );

		if ( at >= people.size() ) {
			Cvar_Set( va( "ui_ai_padawanPerson%i", i ), "" );
			Cvar_Set( va( "ui_ai_padawanPersonRow%i", i ), "0" );
			Cvar_Set( va( "ui_ai_padawanPersonOn%i", i ), "0" );
			continue;
		}
		const plProfile_t	&p = people[at];
		std::string			text;

		if ( p.id == OWN_KEY ) {
			text = p.played ? "You: " + Pl_Duration( p.played ) + " of your play" : "You: none of your play recorded yet";
		} else {
			std::string where = p.key.substr( 0, p.key.find( ';' ) );

			text = p.name + ", in games " + ( where == HOSTED_SERVER ? std::string( "you hosted" ) : "on " + where ) + ": "
				+ Pl_Duration( p.played );
		}
		Cvar_Set( va( "ui_ai_padawanPerson%i", i ), text.c_str() );
		Cvar_Set( va( "ui_ai_padawanPersonRow%i", i ), "1" );
		Cvar_Set( va( "ui_ai_padawanPersonOn%i", i ), p.id == chosen ? "1" : "0" );
	}
	Cvar_Set( "ui_ai_padawanPeoplePage", va( "%i-%i of %i", plPeoplePage * PEOPLE_PAGE + 1,
		std::min( (int)people.size(), ( plPeoplePage + 1 ) * PEOPLE_PAGE ), (int)people.size() ) );
	Cvar_Set( "ui_ai_padawanPeopleMore", pages > 1 ? "1" : "0" );
}

// a person in words, for a padawan's page: "you, 10 minutes of your play recorded", "Kenobi, 99 minutes of their play
// recorded" (a person no longer known: "a player forgotten")
std::string CL_AIPadawanPlayers_Person( const char *id ) {
	Pl_Load();
	Pl_Derive();
	for ( const plProfile_t &p : Pl_People() ) {
		if ( p.id == id ) {
			if ( p.id == OWN_KEY ) {
				return p.played ? "you, " + Pl_Duration( p.played ) + " of your play recorded" : "you (none of your play recorded yet)";
			}
			return p.name + ", " + Pl_Duration( p.played ) + " of their play recorded";
		}
	}
	return "a player forgotten";
}

static void Pl_Pick( int i ) {
	std::vector<plProfile_t>	people = Pl_People();
	size_t						at = (size_t)( plPeoplePage * PEOPLE_PAGE + i );

	if ( i < 0 || i >= PEOPLE_PAGE || at >= people.size() ) {
		return;
	}
	Cvar_Set( "ui_ai_padawanAddWho", people[at].id.c_str() );
	Cvar_Set( "ui_ai_padawanAddWhoName", people[at].id == OWN_KEY ? "" : people[at].name.c_str() );
	Pl_ShowPeople();
}

// ---------------------------------------------------------------------------------------------
// blends

// a number from 0 up to 1, of its own sequence (rand() is left alone: what a recorded game replays may use it)
static float Pl_Random( void ) {
	static unsigned	state;

	if ( !state ) {
		state = (unsigned)time( NULL ) ^ ( (unsigned)Sys_Milliseconds() << 8 ) ^ 0x9E3779B9u;
		state = state ? state : 1;
	}
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;
	return ( state >> 8 ) / 16777216.0f;
}

// a new blend, drawn at random from the players known (not those waiting for an answer)
static std::string Pl_NewBlend( void ) {
	std::vector<int>	pool, pick;
	std::vector<float>	chance, weight;
	int					i, k, want, mostPlayed = 1, nobody = 0;
	float				total = 0;
	std::string			out;

	for ( i = 0; i < (int)pl.profiles.size(); i++ ) {
		if ( !pl.profiles[i].provisional && pl.profiles[i].played > 0 ) {
			pool.push_back( i );
			mostPlayed = pl.profiles[i].played > mostPlayed ? pl.profiles[i].played : mostPlayed;
		}
	}
	if ( pool.empty() ) {
		return "";
	}
	want = 1 + (int)( Pl_Random() * ( pool.size() < BLEND_MOST ? pool.size() : BLEND_MOST ) );
	// the players: those seen longer likelier (the square root of the time, so a little seen still has a chance)
	for ( k = 0; k < want; k++ ) {
		float sum = 0, at;

		chance.clear();
		for ( int j : pool ) {
			chance.push_back( std::find( pick.begin(), pick.end(), j ) != pick.end() ? 0.0f : sqrtf( (float)pl.profiles[j].played ) );
			sum += chance.back();
		}
		if ( sum <= 0 ) {
			break;
		}
		at = Pl_Random() * sum;
		for ( i = 0; i < (int)pool.size(); i++ ) {
			at -= chance[i];
			if ( at < 0 || i == (int)pool.size() - 1 ) {
				if ( chance[i] > 0 ) {
					pick.push_back( pool[i] );
				}
				break;
			}
		}
	}
	// their weights: at random, more for the players seen longer
	for ( int j : pick ) {
		float w = ( 0.05f - logf( 1.0f - Pl_Random() * 0.999f ) ) * ( 0.5f + 0.5f * sqrtf( (float)pl.profiles[j].played / mostPlayed ) );

		weight.push_back( w );
		total += w;
	}
	for ( i = 0; i < (int)pick.size(); i++ ) {
		int percent = (int)( weight[i] / total * 100.0f + 0.5f );

		if ( pl.profiles[pick[i]].id != OWN_KEY && percent > BLEND_CAP ) {
			nobody += percent - BLEND_CAP;			// a blend, not another player's copy
			percent = BLEND_CAP;
		}
		if ( percent > 0 ) {
			out += va( "%s%s:%i", out.empty() ? "" : ",", pl.profiles[pick[i]].id.c_str(), percent );
		}
	}
	if ( nobody > 0 ) {
		out += va( "%s" BLEND_NOBODY ":%i", out.empty() ? "" : ",", nobody );
	}
	return out;
}

// a blend in words: "you 55%, Kenobi 30%, players in general 15%"
static std::string Pl_BlendText( const std::string &blend ) {
	std::vector<std::pair<std::string, float>>	parts;
	std::string									out;
	float										total = 0;

	for ( size_t at = 0; at < blend.size(); ) {
		size_t		end = blend.find( ',', at ), colon;
		std::string	part = blend.substr( at, end == std::string::npos ? std::string::npos : end - at ), who;

		at = end == std::string::npos ? blend.size() : end + 1;
		colon = part.find( ':' );
		float w = colon == std::string::npos ? 1.0f : (float)atof( part.c_str() + colon + 1 );

		who = part.substr( 0, colon );
		if ( w <= 0 ) {
			continue;
		}
		if ( who == BLEND_NOBODY ) {
			who = "players in general";
		} else if ( who == OWN_KEY ) {
			who = "you";
		} else {
			std::string name = "a player forgotten";

			for ( const plProfile_t &p : pl.profiles ) {
				if ( p.id == who ) {
					name = p.name;
				}
			}
			who = name;
		}
		parts.push_back( { who, w } );
		total += w;
	}
	if ( parts.empty() ) {
		return "Fights like players in general: no player's style yet.";
	}
	for ( const auto &part : parts ) {
		out += va( "%s%s %i%%", out.empty() ? "Fights like " : ", ", part.first.c_str(), (int)( part.second / total * 100.0f + 0.5f ) );
	}
	return out + ".";
}

static void Pl_Blend( qboolean reroll ) {
	std::string blend = Cvar_VariableString( "ui_ai_padawanBlend" );

	if ( reroll ) {
		blend = Pl_NewBlend();
		Cvar_Set( "ui_ai_padawanBlend", blend.c_str() );
	}
	Cvar_Set( "ui_ai_padawanBlendText", Pl_BlendText( blend ).c_str() );
}

static void Pl_Answer( const char *what ) {
	if ( pl.asking < 0 ) {
		Com_Printf( "AI Padawans: there is nothing to answer\n" );
		return;
	}
	const std::string &s = pl.sessions[pl.asking].id, &p = pl.profiles[pl.askAgainst].id;

	if ( !Q_stricmp( what, "same" ) ) {
		pl.answers.push_back( { "same", s, p } );
	} else if ( !Q_stricmp( what, "notsame" ) ) {
		pl.answers.push_back( { "notsame", s, p } );
	} else if ( !Q_stricmp( what, "unsure" ) ) {
		pl.answers.push_back( { "unsure", s, "" } );
	} else if ( !Q_stricmp( what, "always" ) ) {
		pl.answers.push_back( { "same", s, p } );
		pl.answers.push_back( { "always", p, "" } );
	} else {
		Com_Printf( "ai_padawan_players answer same | notsame | unsure | always\n" );
	}
}

static void Pl_List( void ) {
	for ( const plProfile_t &p : pl.profiles ) {
		Com_Printf( "%s %s (%s): %s in %i session%s%s%s\n", p.id.c_str(), p.name.c_str(), p.key.c_str(), Pl_Duration( p.played ).c_str(),
			(int)p.sessions.size(), p.sessions.size() == 1 ? "" : "s", p.trusted ? ", always this name" : "",
			p.provisional ? ", waiting for an answer" : "" );
		for ( int i : p.sessions ) {
			const plSession_t &s = pl.sessions[i];

			Com_Printf( "    %s %s %s, %s, %s client %i\n", s.id.c_str(), s.kind.c_str(), Pl_Date( s.real ).c_str(),
				Pl_Duration( s.played ).c_str(), s.file.c_str(), s.client );
		}
	}
	Com_Printf( "%i player%s, %i question%s to answer\n", (int)pl.profiles.size(), pl.profiles.size() == 1 ? "" : "s", pl.questions,
		pl.questions == 1 ? "" : "s" );
}

static void CL_AIPadawanPlayers_f( void ) {
	const char *what = Cmd_Argv( 1 );

	Pl_Load();
	if ( Pl_Scan() ) {
		Pl_Derive();
		Pl_Save();
	} else {
		Pl_Derive();
	}
	if ( !Q_stricmp( what, "answer" ) ) {
		size_t before = pl.answers.size();

		Pl_Answer( Cmd_Argv( 2 ) );
		if ( pl.answers.size() != before ) {
			Pl_Derive();
			Pl_Save();
		}
	} else if ( !Q_stricmp( what, "undo" ) ) {
		if ( !pl.answers.empty() ) {
			if ( pl.answers.back().what == "always" ) {
				pl.answers.pop_back();					// (always is said with its same)
			}
			pl.answers.pop_back();
			Pl_Derive();
			Pl_Save();
		}
	} else if ( !Q_stricmp( what, "list" ) ) {
		Pl_List();
	} else if ( !Q_stricmp( what, "blend" ) ) {
		Pl_Blend( (qboolean)!Q_stricmp( Cmd_Argv( 2 ), "new" ) );
		return;
	} else if ( !Q_stricmp( what, "people" ) ) {
		const char *page = Cmd_Argv( 2 );

		plPeoplePage = !Q_stricmp( page, "next" ) ? plPeoplePage + 1 : !Q_stricmp( page, "prev" ) ? plPeoplePage - 1
			: page[0] ? atoi( page ) - 1 : plPeoplePage;
		Pl_ShowPeople();
		return;
	} else if ( !Q_stricmp( what, "pick" ) ) {
		Pl_Pick( atoi( Cmd_Argv( 2 ) ) );
		return;
	} else if ( what[0] && Q_stricmp( what, "show" ) ) {
		Com_Printf( "ai_padawan_players [show | answer <same | notsame | unsure | always> | undo | list | blend [new] | people [<page> | next "
			"| prev] | pick <row>]\n" );
	}
	Pl_Show();
	if ( !what[0] ) {
		if ( cls.state == CA_ACTIVE && uivm ) {
			VM_Call( uivm, UI_SET_ACTIVE_MENU, UIMENU_INGAME );
		}
		Cbuf_ExecuteText( EXEC_NOW, "bonsaiPlayersPopup\n" );
	}
}

void CL_AIPadawanPlayers_Init( void ) {
	Cvar_Get( "ui_ai_padawanPlayers", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanAskCount", "0", CVAR_TEMP );		// the pop-up's buttons stay hidden until it is shown
	Cvar_Get( "ui_ai_padawanCanUndo", "0", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanBlendText", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanSizes", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanAddWho", "me", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanAddWhoName", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanPeoplePage", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanPeopleMore", "0", CVAR_TEMP );
	for ( int i = 0; i < PEOPLE_PAGE; i++ ) {
		Cvar_Get( va( "ui_ai_padawanPerson%i", i ), "", CVAR_TEMP );
		Cvar_Get( va( "ui_ai_padawanPersonRow%i", i ), "0", CVAR_TEMP );
		Cvar_Get( va( "ui_ai_padawanPersonOn%i", i ), "0", CVAR_TEMP );
	}
	Cmd_AddCommand( "ai_padawan_players", CL_AIPadawanPlayers_f );
}

void CL_AIPadawanPlayers_Shutdown( void ) {
	Cmd_RemoveCommand( "ai_padawan_players" );
}
