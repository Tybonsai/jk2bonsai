/*
===========================================================================
The AI Padawans' networks: the list in the MY PLAY DATA part's NETWORKS pop-up (ai_padawan_networks.txt,
menu ai_padawan_networks), to pick the one that plays them, delete one, or prune old ones.

Every network the trainer made is in the AI Padawans' folder, networks/<name>.jkpn, with its report
<name>.json (trainer/train.py): how often its likeliest choice was the player's on play it did not
learn from (held_right), the same for always choosing the commonest (always_most_common), and the
steps of play it learned from (50 ms each). A network PRACTICE made (trainer/practice.py) has no
choices to be right about: its report says "kind": "practice" and the stock bots' skill it was kept at
(kept_skill); the list says it was practised. One network plays every AI Padawan: sv_ai_padawanNet,
from the next map. Deleting moves a network and its report to the Recycle Bin (Windows); the network
in use is never deleted.

  ai_padawan_nets [show]                 the list again (the pop-up's onOpen)
  ai_padawan_nets select <row>           pick a row of the list
  ai_padawan_nets up | down              scroll the list
  ai_padawan_nets use                    the picked network plays the AI Padawans from the next map
  ai_padawan_nets delete                 the picked network to the Recycle Bin
  ai_padawan_nets prune                  the networks the prune settings remove, to the Recycle Bin
  ai_padawan_nets keep | older | poor | after   the next value of a prune setting

  cl_ai_padawanNetKeep        prune: networks after the newest this many (0: no matter how many)
  cl_ai_padawanNetOlder       prune: networks older than this many days (0: no matter how old)
  cl_ai_padawanNetPoor        prune: networks that did no better than always choosing the commonest
  cl_ai_padawanNetPruneAfter  prune that way when training made a new network

Prune removes a network that any of its settings name; the network in use always stays, and so does
the network each Custom Padawan plays (its line's "net"). A padawan's own networks
(pad_<id>_<date>_<time>, its history) are counted apart: Keep keeps the newest few of each padawan's.
===========================================================================
*/
#include "client.h"

#include <algorithm>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#endif

#define NET_ROWS		6

static cvar_t	*cl_ai_padawanNetKeep;
static cvar_t	*cl_ai_padawanNetOlder;
static cvar_t	*cl_ai_padawanNetPoor;
static cvar_t	*cl_ai_padawanNetPruneAfter;

typedef struct {
	std::string	name;			// without .jkpn
	time_t		when;			// from the name (padawan_<date>_<time>), else the file's time
	long long	bytes;			// the network and its report
	int			right;			// percent of its choices right on play kept back, -1: no report
	int			guess;			// the same for always choosing the commonest, -1: no report
	int			minutes;		// of play it learned from, -1: no report
	int			practised;		// practice made it: the stock bots' skill it was kept at; -1: copied from play
} net_t;

static struct {
	std::vector<net_t>	nets;		// newest first
	int					picked;		// index in nets, -1: none
	int					top;		// the first row shown
	std::string			said;		// what the last command did
} nl;

static const int		keepValues[] = { 0, 1, 2, 3, 5, 10, 20 };
static const int		olderValues[] = { 0, 1, 7, 30 };

static const char *Net_InUse( void ) {
	return Cvar_VariableString( "sv_ai_padawanNet" );
}

// the Custom Padawan that plays the network (its line's "net"; the lines: ui_ai_padawan0 to 15), its name
// without colours; "" if none does
static std::string Net_PadawanOf( const std::string &name ) {
	for ( int n = 0; n < 16; n++ ) {
		const char *line = Cvar_VariableString( va( "ui_ai_padawan%i", n ) );

		if ( !line[0] ) {
			break;
		}
		if ( !Q_stricmp( Info_ValueForKey( line, "net" ), name.c_str() ) ) {
			char clean[64];

			Q_strncpyz( clean, Info_ValueForKey( line, "n" ), sizeof( clean ) );
			Q_CleanStr( clean, qfalse );
			return clean[0] ? clean : "an AI Padawan";
		}
	}
	return "";
}

// what Keep counts a network among: a padawan's own (pad_<id>_), or the rest
static std::string Net_Group( const std::string &name ) {
	size_t at;

	if ( Q_stricmpn( name.c_str(), "pad_", 4 ) || ( at = name.find( '_', 4 ) ) == std::string::npos ) {
		return "";
	}
	return name.substr( 0, at + 1 );
}

// a number after "key": in a report (the trainer's json)
static double Net_Number( const std::string &text, size_t from, size_t to, const char *key ) {
	size_t at = text.find( va( "\"%s\":", key ), from );

	if ( at == std::string::npos || at >= to ) {
		return -1;
	}
	return atof( text.c_str() + at + strlen( key ) + 3 );
}

// a block "key": { ... } of a report
static bool Net_Block( const std::string &text, const char *key, size_t &from, size_t &to ) {
	from = text.find( va( "\"%s\": {", key ) );
	if ( from == std::string::npos ) {
		return false;
	}
	to = text.find( '}', from );
	return to != std::string::npos;
}

// how often its choices were right (and always the commonest's) as train.py says it in its status: the
// average over the choices that vary (those the commonest does not already get 99% of the time)
static void Net_Report( net_t &n ) {
	void		*buf;
	int			len = FS_AIPadawanReadFile( va( "networks/%s.json", n.name.c_str() ), &buf );
	size_t		rf, rt, bf, bt;
	static const char *keys[] = { "forward", "right", "up", "yaw", "pitch", "gencmd", "weapon", "forcesel", "buttons" };
	double		right = 0, guess = 0, steps;
	int			count = 0;

	n.right = n.guess = n.minutes = n.practised = -1;
	if ( len <= 0 ) {
		return;
	}
	std::string text( (const char *)buf, len );
	FS_FreeFile( buf );
	n.bytes += len;
	steps = Net_Number( text, 0, text.size(), "steps" );
	if ( steps >= 0 ) {
		n.minutes = (int)( steps * 0.05 / 60.0 + 0.5 );
	}
	if ( text.find( "\"kind\": \"practice\"" ) != std::string::npos || text.find( "\"kind\": \"combat\"" ) != std::string::npos ) {
		n.practised = MAX( 0, (int)Net_Number( text, 0, text.size(), "kept_skill" ) );
		return;
	}
	if ( !Net_Block( text, "held_right", rf, rt ) || !Net_Block( text, "always_most_common", bf, bt ) ) {
		return;
	}
	for ( const char *k : keys ) {
		double r = Net_Number( text, rf, rt, k ), b = Net_Number( text, bf, bt, k );

		if ( r >= 0 && b >= 0 && b < 0.99 ) {
			right += r;
			guess += b;
			count++;
		}
	}
	if ( count ) {
		n.right = (int)( right / count * 100 + 0.5 );
		n.guess = (int)( guess / count * 100 + 0.5 );
	}
}

static bool Net_Newer( const net_t &a, const net_t &b ) {
	return a.when != b.when ? a.when > b.when : a.name > b.name;
}

// the networks in the folder, newest first; toPicked: the list scrolled to show the picked one
static void Net_Scan( bool toPicked = false ) {
	int			count, i;
	const char	**files = FS_AIPadawanList( "networks", ".jkpn", &count );
	std::string	picked = nl.picked >= 0 && nl.picked < (int)nl.nets.size() ? nl.nets[nl.picked].name : "";

	nl.nets.clear();
	for ( i = 0; i < count; i++ ) {
		net_t		n;
		char		stem[MAX_QPATH];
		struct tm	t;
		struct stat	st;

		COM_StripExtension( files[i], stem, sizeof( stem ) );
		n.name = stem;
		n.bytes = FS_AIPadawanSize( va( "networks/%s", files[i] ) );
		memset( &t, 0, sizeof( t ) );
		std::string	group = Net_Group( stem );
		const char	*dated = group.empty() ? stem : stem + group.size() - 1;		// (pad_<id>_<date>_<time>: from the _ before the date)

		if ( sscanf( stem, "padawan_%4d%2d%2d_%2d%2d%2d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec ) == 6
			|| sscanf( stem, "practice_%4d%2d%2d_%2d%2d%2d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec ) == 6
			|| ( !group.empty() && sscanf( dated, "_%4d%2d%2d_%2d%2d%2d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec ) == 6 ) ) {
			t.tm_year -= 1900;
			t.tm_mon -= 1;
			t.tm_isdst = -1;
			n.when = mktime( &t );
		} else {
			n.when = stat( FS_AIPadawanPath( va( "networks/%s", files[i] ) ), &st ) ? 0 : st.st_mtime;
		}
		Net_Report( n );
		nl.nets.push_back( n );
	}
	if ( files ) {
		Sys_FreeFileList( files );
	}
	std::sort( nl.nets.begin(), nl.nets.end(), Net_Newer );

	// the same one picked as before, else the one in use, else the newest
	nl.picked = nl.nets.empty() ? -1 : 0;
	for ( i = 0; i < (int)nl.nets.size(); i++ ) {
		if ( !Q_stricmp( nl.nets[i].name.c_str(), picked.c_str() ) ) {
			nl.picked = i;
			break;
		}
		if ( picked.empty() && !Q_stricmp( nl.nets[i].name.c_str(), Net_InUse() ) ) {
			nl.picked = i;
		}
	}
	if ( toPicked && nl.picked >= 0 && ( nl.picked < nl.top || nl.picked >= nl.top + NET_ROWS ) ) {
		nl.top = nl.picked - NET_ROWS / 2;
	}
	nl.top = Com_Clampi( 0, MAX( 0, (int)nl.nets.size() - NET_ROWS ), nl.top );
}

static bool Net_Poor( const net_t &n ) {
	return n.right >= 0 && n.right <= n.guess;
}

// would prune remove it (the settings as they are now)
static bool Net_Pruned( int i ) {
	const net_t	&n = nl.nets[i];

	std::string	group = Net_Group( n.name );
	int			rank = 0;

	if ( !Q_stricmp( n.name.c_str(), Net_InUse() ) || !Net_PadawanOf( n.name ).empty() || !Q_stricmpn( n.name.c_str(), "pub_", 4 ) ) {
		return false;		// (pub_: a public AI Padawan's, downloaded; the Public part's REMOVE COPY takes it away)
	}
	for ( int j = 0; j < i; j++ ) {				// (newer ones of its group)
		rank += Net_Group( nl.nets[j].name ) == group;
	}
	return ( cl_ai_padawanNetKeep->integer > 0 && rank >= cl_ai_padawanNetKeep->integer )
		|| ( cl_ai_padawanNetOlder->integer > 0 && n.when > 0 && time( NULL ) - n.when > cl_ai_padawanNetOlder->integer * 86400LL )
		|| ( cl_ai_padawanNetPoor->integer && Net_Poor( n ) );
}

static std::string Net_Bytes( long long b ) {
	return b >= 1000000 ? va( "%.1f MB", b / 1.0e6 ) : va( "%i KB", (int)( ( b + 999 ) / 1000 ) );
}

// the network to the Recycle Bin with its report (Windows; elsewhere deleted)
static bool Net_Remove( const std::string &name ) {
	std::string	net = FS_AIPadawanPath( va( "networks/%s.jkpn", name.c_str() ) );
	std::string	report = FS_AIPadawanPath( va( "networks/%s.json", name.c_str() ) );
	struct stat	st;

#ifdef _WIN32
	std::string		both = net + '\0';
	SHFILEOPSTRUCTA	op;

	if ( !stat( report.c_str(), &st ) ) {
		both += report + '\0';
	}
	both += '\0';
	memset( &op, 0, sizeof( op ) );
	op.wFunc = FO_DELETE;
	op.pFrom = both.c_str();
	op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
	return SHFileOperationA( &op ) == 0 && !op.fAnyOperationsAborted && stat( net.c_str(), &st );
#else
	remove( report.c_str() );
	return remove( net.c_str() ) == 0;
#endif
}

static std::string Net_When( const net_t &n ) {
	char		text[64];
	struct tm	*t = n.when > 0 ? localtime( &n.when ) : NULL;

	if ( !t ) {
		return n.name;
	}
	strftime( text, sizeof( text ), "%Y-%m-%d %H:%M", t );
	return text;
}

// the pop-up's cvars: ui_ai_padawanNet<row><When|Right|Mins|Size|Note>, ui_ai_padawanNetPick (the picked row,
// or -1), ui_ai_padawanNetScroll (up, down, both or none), the prune settings' values and what pruning removes
static void Net_Show( void ) {
	int			r, removes = 0;
	long long	removesBytes = 0;
	const char	*inUse = Net_InUse();

	for ( r = 0; r < NET_ROWS; r++ ) {
		int			i = nl.top + r;
		const net_t	*n = i < (int)nl.nets.size() ? &nl.nets[i] : NULL;

		Cvar_Set( va( "ui_ai_padawanNet%iWhen", r ), n ? Net_When( *n ).c_str() : "" );
		Cvar_Set( va( "ui_ai_padawanNet%iRight", r ), n ? ( n->right >= 0 ? va( "%i%%", n->right ) : "-" ) : "" );
		Cvar_Set( va( "ui_ai_padawanNet%iMins", r ), n ? ( n->minutes >= 0 ? va( "%i min", n->minutes ) : "-" ) : "" );
		Cvar_Set( va( "ui_ai_padawanNet%iSize", r ), n ? Net_Bytes( n->bytes ).c_str() : "" );
		std::string	padawan = n ? Net_PadawanOf( n->name ) : "";

		Cvar_Set( va( "ui_ai_padawanNet%iNote", r ), !n ? "" : !Q_stricmp( n->name.c_str(), inUse ) ? "IN USE"
			: !padawan.empty() ? va( "plays %s", padawan.c_str() ) : !Q_stricmpn( n->name.c_str(), "pub_", 4 ) ? "public, downloaded"
			: n->practised >= 0 ? "combat trained" : Net_Poor( *n ) ? "no better than guessing" : "" );
		Cvar_Set( va( "ui_ai_padawanNet%iThere", r ), n ? "1" : "0" );
	}
	Cvar_Set( "ui_ai_padawanNetPick", va( "%i", nl.picked >= nl.top && nl.picked < nl.top + NET_ROWS ? nl.picked - nl.top : -1 ) );
	Cvar_Set( "ui_ai_padawanNetScroll", nl.top > 0 && nl.top + NET_ROWS < (int)nl.nets.size() ? "both"
		: nl.top > 0 ? "up" : nl.top + NET_ROWS < (int)nl.nets.size() ? "down" : "none" );
	Cvar_Set( "ui_ai_padawanNetCount", va( "%i", (int)nl.nets.size() ) );

	Cvar_Set( "ui_ai_padawanNetKeep", cl_ai_padawanNetKeep->integer > 0 ? va( "< %i >", cl_ai_padawanNetKeep->integer ) : "< off >" );
	Cvar_Set( "ui_ai_padawanNetOlder", cl_ai_padawanNetOlder->integer <= 0 ? "< off >" : cl_ai_padawanNetOlder->integer == 1 ? "< 1 day >"
		: cl_ai_padawanNetOlder->integer == 7 ? "< 1 week >" : cl_ai_padawanNetOlder->integer == 30 ? "< 1 month >"
		: va( "< %i days >", cl_ai_padawanNetOlder->integer ) );
	Cvar_Set( "ui_ai_padawanNetPoor", cl_ai_padawanNetPoor->integer ? "< On >" : "< Off >" );
	Cvar_Set( "ui_ai_padawanNetAfter", cl_ai_padawanNetPruneAfter->integer ? "< On >" : "< Off >" );
	for ( r = 0; r < (int)nl.nets.size(); r++ ) {
		if ( Net_Pruned( r ) ) {
			removes++;
			removesBytes += nl.nets[r].bytes;
		}
	}
	Cvar_Set( "ui_ai_padawanNetPrune", removes ? va( "This removes %i network%s (%s).", removes, removes == 1 ? "" : "s", Net_Bytes( removesBytes ).c_str() )
		: "This removes nothing now." );
	Cvar_Set( "ui_ai_padawanNetSaid", nl.said.c_str() );
}

// (for a padawan deleted: client/cl_ai_padawan_train.cpp)
bool CL_AIPadawanNets_Remove( const std::string &name ) {
	return Net_Remove( name );
}

// the networks the prune settings name, to the Recycle Bin; how many went
static int Net_Prune( long long &bytes ) {
	std::vector<std::string>	gone;
	int							i, failed = 0;

	bytes = 0;
	for ( i = 0; i < (int)nl.nets.size(); i++ ) {
		if ( Net_Pruned( i ) ) {
			if ( Net_Remove( nl.nets[i].name ) ) {
				gone.push_back( nl.nets[i].name );
				bytes += nl.nets[i].bytes;
			} else {
				failed++;
			}
		}
	}
	for ( const std::string &g : gone ) {
		Com_Printf( "AI Padawans: network %s to the Recycle Bin\n", g.c_str() );
	}
	if ( failed ) {
		Com_Printf( S_COLOR_YELLOW "AI Padawans: %i network%s could not be removed\n", failed, failed == 1 ? "" : "s" );
	}
	return (int)gone.size();
}

static void Net_Next( cvar_t *cv, const int *values, int count ) {
	int i;

	for ( i = 0; i < count && values[i] != cv->integer; i++ ) {
	}
	Cvar_Set( cv->name, va( "%i", values[( i + 1 ) % count] ) );		// (a value not in the list: the first)
}

static void CL_AIPadawanNets_f( void ) {
	const char	*arg = Cmd_Argv( 1 );
	const net_t	*n;

	Net_Scan( !arg[0] || !Q_stricmp( arg, "show" ) );
	n = nl.picked >= 0 ? &nl.nets[nl.picked] : NULL;
	if ( !arg[0] || !Q_stricmp( arg, "show" ) ) {
		nl.said = "DELETE moves a network to the Recycle Bin; the one in use stays.";
		for ( const net_t &each : nl.nets ) {
			if ( each.practised >= 0 ) {
				Com_Printf( "%s  %s  combat trained, kept at skill %i of the stock bots, %s of play, %s%s\n", each.name.c_str(),
					Net_When( each ).c_str(), each.practised, each.minutes >= 0 ? va( "%i min", each.minutes ) : "-",
					Net_Bytes( each.bytes ).c_str(), !Q_stricmp( each.name.c_str(), Net_InUse() ) ? "  IN USE" : "" );
				continue;
			}
			Com_Printf( "%s  %s  %s right (%s guessing), %s of play, %s%s\n", each.name.c_str(), Net_When( each ).c_str(),
				each.right >= 0 ? va( "%i%%", each.right ) : "-", each.guess >= 0 ? va( "%i%%", each.guess ) : "-",
				each.minutes >= 0 ? va( "%i min", each.minutes ) : "-", Net_Bytes( each.bytes ).c_str(),
				!Q_stricmp( each.name.c_str(), Net_InUse() ) ? "  IN USE" : "" );
		}
	} else if ( !Q_stricmp( arg, "select" ) ) {
		int i = nl.top + atoi( Cmd_Argv( 2 ) );

		if ( i >= 0 && i < (int)nl.nets.size() ) {
			nl.picked = i;
		}
	} else if ( !Q_stricmp( arg, "up" ) ) {
		nl.top = MAX( 0, nl.top - NET_ROWS );
	} else if ( !Q_stricmp( arg, "down" ) ) {
		nl.top = MIN( MAX( 0, (int)nl.nets.size() - NET_ROWS ), nl.top + NET_ROWS );
	} else if ( !Q_stricmp( arg, "use" ) ) {
		if ( n ) {
			Cvar_Set( "sv_ai_padawanNet", n->name.c_str() );
			nl.said = va( "The network of %s plays your AI Padawans from the next map.", Net_When( *n ).c_str() );
			Com_Printf( "AI Padawans: %s plays them from the next map (sv_ai_padawanNet)\n", n->name.c_str() );
		}
	} else if ( !Q_stricmp( arg, "delete" ) ) {
		if ( !n ) {
		} else if ( !Q_stricmp( n->name.c_str(), Net_InUse() ) ) {
			nl.said = "That one plays your AI Padawans: USE another first.";
		} else if ( !Net_PadawanOf( n->name ).empty() ) {
			nl.said = va( "That one plays %s: give it another first.", Net_PadawanOf( n->name ).c_str() );
		} else {
			std::string when = Net_When( *n ), name = n->name;

			nl.said = Net_Remove( name ) ? va( "The network of %s is in the Recycle Bin.", when.c_str() )
				: va( "The network of %s could not be removed.", when.c_str() );
			Com_Printf( "AI Padawans: %s\n", nl.said.c_str() );
			Net_Scan();
		}
	} else if ( !Q_stricmp( arg, "prune" ) ) {
		long long	bytes;
		int			gone = Net_Prune( bytes );

		nl.said = gone ? va( "%i network%s (%s) went to the Recycle Bin.", gone, gone == 1 ? "" : "s", Net_Bytes( bytes ).c_str() )
			: "Nothing to prune.";
		Net_Scan();
	} else if ( !Q_stricmp( arg, "keep" ) ) {
		Net_Next( cl_ai_padawanNetKeep, keepValues, ARRAY_LEN( keepValues ) );
	} else if ( !Q_stricmp( arg, "older" ) ) {
		Net_Next( cl_ai_padawanNetOlder, olderValues, ARRAY_LEN( olderValues ) );
	} else if ( !Q_stricmp( arg, "poor" ) ) {
		Cvar_Set( cl_ai_padawanNetPoor->name, cl_ai_padawanNetPoor->integer ? "0" : "1" );
	} else if ( !Q_stricmp( arg, "after" ) ) {
		Cvar_Set( cl_ai_padawanNetPruneAfter->name, cl_ai_padawanNetPruneAfter->integer ? "0" : "1" );
	} else {
		Com_Printf( "ai_padawan_nets [show | select <row> | up | down | use | delete | prune | keep | older | poor | after]\n" );
		return;
	}
	Net_Show();
}

/*
==================
CL_AIPadawanNets_Trained

Training made a new network, now in use: with Prune After Each Training, the rest are pruned.
==================
*/
void CL_AIPadawanNets_Trained( void ) {
	long long	bytes;
	int			gone;

	if ( !cl_ai_padawanNetPruneAfter || !cl_ai_padawanNetPruneAfter->integer ) {
		return;
	}
	Net_Scan();
	gone = Net_Prune( bytes );
	if ( gone ) {
		Com_Printf( "AI Padawans: pruned %i network%s (%s) after training\n", gone, gone == 1 ? "" : "s", Net_Bytes( bytes ).c_str() );
	}
	Net_Scan();
	Net_Show();
}

void CL_AIPadawanNets_Init( void ) {
	cl_ai_padawanNetKeep = Cvar_Get( "cl_ai_padawanNetKeep", "3", CVAR_ARCHIVE );
	cl_ai_padawanNetOlder = Cvar_Get( "cl_ai_padawanNetOlder", "0", CVAR_ARCHIVE );
	cl_ai_padawanNetPoor = Cvar_Get( "cl_ai_padawanNetPoor", "1", CVAR_ARCHIVE );
	cl_ai_padawanNetPruneAfter = Cvar_Get( "cl_ai_padawanNetPruneAfter", "0", CVAR_ARCHIVE );
	nl.picked = -1;
	nl.top = 0;
	Cmd_AddCommand( "ai_padawan_nets", CL_AIPadawanNets_f );
}

void CL_AIPadawanNets_Shutdown( void ) {
	Cmd_RemoveCommand( "ai_padawan_nets" );
}
