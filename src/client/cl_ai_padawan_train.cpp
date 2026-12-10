/*
===========================================================================
Training AI Padawans from the game.

The game starts jk2bonsaitrainer.exe (src/trainer/trainer.cpp), beside it, which downloads what
the trainer runs on the first time (Python and PyTorch, on the player's yes), runs trainer/train.py
on the AI Padawans' folder and shows an icon by the clock until it is done, so a run goes on after
the game is closed. Both say how far it is in the folder's training/status.txt ("key value"
lines: state, elapsed, minutes, right, out, message, pid), which the game reads twice a second:
the MY PLAY DATA part shows it (ui_ai_padawanTrain, and ui_ai_padawanTrainMode for its buttons). When a
run is done, its network plays AI Padawans from the next map (sv_ai_padawanNet), told once on the
screen; a run that ended after the game was closed is taken up at the next start.

A run is of one of two kinds (status.txt's kind): TRAIN copies the players' play; PRACTICE has the
network in use play games against the stock bots, older versions of itself and other networks, on
servers without a window, and learn from how they went (docs/ai-padawan-practice.md).

A Custom Padawan (its line, ui_ai_padawan<n>, ui_mvsdk's ui_ai_padawans.c) has a network of its own,
its "net" (networks/pad_<id>_<date>_<time>.jkpn): made when it is created, a copy of the base network
(the newest TRAIN made for everyone, else the one in use, else the newest practised), then trained
toward the player it copies ("who": "me", this computer's player) and practised.
Its earlier versions stay in networks/ as its history. Spawn sends its "net": each padawan in a game
plays its own.

One run goes at a time. Each run asked for is a line of training/queue.txt (the helper's arguments of
a run); the helper is started with --queued when it is not running and runs the queue's runs one after
the other, also with the game closed. Each run's new network is a line of training/finished.txt
("<padawan or -> <file>"), which the game takes up when it reads it: a padawan's becomes its "net".
ui_ai_padawanRun<n> says what the padawan of line n is doing: Idle, Waiting (2nd in line), Training 40%,
Practising: round 12, skill 3; ui_ai_padawanRowBusy<n> 1 when not Idle (the list shows it in another
colour); ui_ai_padawanRowName<n> its name and ui_ai_padawanRow<n> 1 (0: no padawan
there), for the AI Padawans tab's list.

  ai_padawan_train              train now, everyone's network (asks first if the trainer was never downloaded)
  ai_padawan_train practice     practise now, the network in use (the same question first)
  ai_padawan_train padawan <id> train|practice|navigate   a padawan's run (it waits its turn if one goes)
  ai_padawan_train cpu|cuda     the answer: download the trainer for the processor or an NVIDIA
                                graphics card, then run what waits
  ai_padawan_train cancel       no download (and nothing waits)
  ai_padawan_train stop [<id>]  stop the run going (the next waiting one starts); with a padawan's
                                id: its run, going or waiting
  ai_padawan_train takeout <id> a padawan's waiting runs out of the queue
  ai_padawan_train queue        what waits
  ai_padawan_train status       what training/status.txt says
  ai_padawan_own <id>           a padawan's network and its history
  ai_padawan_own <id> new [<network>]   a new network of its own: a copy of the base network (or of that one)
  ai_padawan_own <id> use <network>     it plays that one from its next game (one of its history)

  cl_ai_padawanTrainAfterGame   1: a run starts when a game you played ends (on leaving
                                it, or closing the game), if the trainer is there
  cl_ai_padawanTrainPause       1: training waits while you are in a game (training/pause,
                                renewed every 10 s: train.py ignores one older than 30 s)
  cl_ai_padawanTrainMinutes     how long a run trains at most (-1: cl_ai_padawanTrainCustom's minutes, 1 to 1440)
  cl_ai_padawanPracticeMinutes  how long a practice run plays at most (60; -1: cl_ai_padawanPracticeCustom's)
  cl_ai_padawanNavigateMinutes  how long NAVIGATION TRAINING plays at most (60; -1: cl_ai_padawanNavigateCustom's)
  cl_ai_padawanTrainGpu         cpu or cuda: what the trainer was downloaded for (the answer)
  cl_ai_padawanTrainPython      (development) a python.exe with torch to run train.py with: no download
===========================================================================
*/
#include "client.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <functional>
#include <map>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

#define TRAIN_STATUS	"training/status.txt"
#define TRAIN_PAUSE		"training/pause"
#define TRAIN_STOP		"training/stop"
#define TRAIN_QUEUE		"training/queue.txt"
#define TRAIN_FINISHED	"training/finished.txt"
#define TRAIN_FINISHED_TAKEN "training/finished.taken"
#define TRAIN_MAPS		"training/maps.txt"
#define TRAIN_LAUNCH_MSEC 5000
#define PAD_MAX			16				// (ui_ai_padawans.c's AI_PADAWAN_MAX and AI_PADAWAN_SIZE)
#define PAD_LINE		1024
#define PAD_TEACHERS	4				// teachers a padawan's line holds at most
#define PAD_TEACH_LIST	48				// the options' Teacher list (ui_ai_padawanTeach<n>)
#define TRAIN_READ_MSEC	500
#define TRAIN_PAUSE_MSEC 10000
#define TRAIN_SHOW_MSEC	5000
#define TRAIN_SHOW_FADE	800

static cvar_t	*cl_ai_padawanTrainAfterGame;
static cvar_t	*cl_ai_padawanReflectPadawans;	// REFLECT NOW then reflects the padawans that copy you (each keeps its training)
static cvar_t	*cl_ai_padawanTrainPause;
static cvar_t	*cl_ai_padawanTrainMinutes;
static cvar_t	*cl_ai_padawanPracticeMinutes;
static cvar_t	*cl_ai_padawanNavigateMinutes;

// a run's kind: REFLECTION (the trainer's --kind copy), COMBAT TRAINING (practice) or NAVIGATION TRAINING (navigation)
enum { RUN_REFLECT, RUN_COMBAT, RUN_NAVIGATE };

static const char *Run_Kind( int run ) {
	return run == RUN_COMBAT ? "practice" : run == RUN_NAVIGATE ? "navigation" : "copy";
}

static const char *Run_Word( int run ) {
	return run == RUN_COMBAT ? "combat training" : run == RUN_NAVIGATE ? "navigation training" : "reflection";
}

// the kind of the run a status (training/status.txt) is of
static int Run_Of( const std::string &kind ) {
	return kind == "practice" ? RUN_COMBAT : kind == "navigation" ? RUN_NAVIGATE : RUN_REFLECT;
}
static cvar_t	*cl_ai_padawanTrainGpu;
static cvar_t	*cl_ai_padawanTrainApplied;
static cvar_t	*cl_ai_padawanTrainPython;

static struct {
	int			nextRead;			// cls.realtime of the next look at the status
	int			asking;				// 0, or the download question: 1 processor only, 2 with an NVIDIA card
	int			askedRun;			// the question was asked for a run of this kind (RUN_*)
	qboolean	running;			// a run is going (the status says so and its program is there)
	qboolean	newPlay;			// a game ended since the last run started (Train After Each Game)
	qboolean	pauseWritten;		// training/pause is ours
	int			pauseRenewed;		// cls.realtime it was written
	std::string	pending;			// a new network, in use from the next map
	std::string	announced;			// the network told about on the screen
	int			shownAt;			// cls.realtime it was told; 0: nothing to tell
	char		shown[128];
	int			launched;			// cls.realtime the helper was last started
	std::string	runPadawan;			// the padawan the run going is for ("" everyone's)
	qboolean	gaveOwn;			// the padawans without a network of their own were given one (once a start)
	int			pageNext;			// cls.realtime of the next look at the page's files (its network, history)
	std::string	teachFor;			// the padawan the options' Teacher list was filled for (Pad_ShowTeachers)
	std::vector<std::string> teachWho;	// ... who each of its rows is ("" the first: none)
	int			teachPick, teachShare;	// ... and what it showed then
} tr;

static void Train_Set( const char *name, const char *value );

// ---------------------------------------------------------------------------------------------

static std::map<std::string, std::string> Train_ReadStatus( void ) {
	std::map<std::string, std::string>	v;
	void								*data;
	int									len = FS_AIPadawanReadFile( TRAIN_STATUS, &data );

	if ( len <= 0 || !data ) {
		return v;
	}
	std::string text( (const char *)data, len );
	FS_FreeFile( data );
	for ( size_t at = 0; at < text.size(); ) {
		size_t		nl = text.find( '\n', at );
		std::string	line = text.substr( at, nl == std::string::npos ? std::string::npos : nl - at );

		at = nl == std::string::npos ? text.size() : nl + 1;
		while ( !line.empty() && ( line.back() == '\r' || line.back() == ' ' ) ) {
			line.pop_back();
		}
		size_t sp = line.find( ' ' );
		if ( !line.empty() ) {
			v[line.substr( 0, sp )] = sp == std::string::npos ? "" : line.substr( sp + 1 );
		}
	}
	return v;
}

static qboolean Train_Going( const std::string &state ) {
	return (qboolean)( state == "starting" || state == "downloading" || state == "training" || state == "paused" || state == "writing"
		|| state == "grading" );
}

#ifdef _WIN32
// the folder this program is in, with a \ at the end
static void Train_ProgramFolder( char *out, int size ) {
	char	*slash;

	out[0] = '\0';
	if ( GetModuleFileNameA( NULL, out, size ) ) {
		slash = strrchr( out, '\\' );
		if ( slash ) {
			slash[1] = '\0';
		}
	}
}

// whether the process that last wrote the status is still there: the helper, or the python.exe running train.py
static qboolean Train_Alive( int pid ) {
	HANDLE	h;
	DWORD	code = 0, len;
	char	image[MAX_OSPATH];
	BOOL	ok;

	if ( pid <= 0 ) {
		return qfalse;
	}
	h = OpenProcess( PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid );
	if ( !h ) {
		return qfalse;
	}
	len = sizeof( image );
	ok = GetExitCodeProcess( h, &code ) && code == STILL_ACTIVE && QueryFullProcessImageNameA( h, 0, image, &len );
	CloseHandle( h );
	if ( !ok ) {
		return qfalse;
	}
	Q_strlwr( image );		// (a number used again by another program is not the run)
	return (qboolean)( strstr( image, "jk2bonsaitrainer" ) || strstr( image, "python" ) );
}

// a graphics card PyTorch's CUDA build can train on
static qboolean Train_HasNvidia( void ) {
	DISPLAY_DEVICEA	dd;

	for ( DWORD i = 0; ; i++ ) {
		memset( &dd, 0, sizeof( dd ) );
		dd.cb = sizeof( dd );
		if ( !EnumDisplayDevicesA( NULL, i, &dd, 0 ) ) {
			return qfalse;
		}
		char nvidia[] = "NVIDIA";

		if ( Q_stristr( dd.DeviceString, nvidia ) ) {
			return qtrue;
		}
	}
}

// what the download would be (trainer/runtime.txt): Python and the wheels, with the torch for cpu or cuda
static long long Train_DownloadBytes( const char *kind ) {
	char		path[MAX_OSPATH], line[2048], part[32], name[260];
	long long	bytes, total = 0;
	FILE		*f;

	Train_ProgramFolder( path, sizeof( path ) );
	Q_strcat( path, sizeof( path ), "trainer\\runtime.txt" );
	f = fopen( path, "r" );
	if ( !f ) {
		return 0;
	}
	while ( fgets( line, sizeof( line ), f ) ) {
		if ( sscanf( line, "%31s %259s %lld", part, name, &bytes ) == 3
			&& ( !strcmp( part, "python" ) || !strcmp( part, "wheel" ) || !strcmp( part, kind ) ) ) {
			total += bytes;
		}
	}
	fclose( f );
	return total;
}
#endif

static const char *Train_Size( long long bytes ) {
	return bytes >= ( 1000LL << 20 ) ? va( "%.1f GB", bytes / (double)( 1 << 30 ) ) : va( "%i MB", (int)( ( bytes + ( 1 << 19 ) ) >> 20 ) );
}

// the trainer is there to run, without a download
static qboolean Train_Ready( void ) {
	if ( cl_ai_padawanTrainPython->string[0] ) {
		return qtrue;
	}
	return (qboolean)( cl_ai_padawanTrainGpu->string[0] && FS_AIPadawanSize( "runtime/python.exe" ) > 0 );
}

static void Train_RemovePause( void ) {
	if ( tr.pauseWritten ) {
		FS_AIPadawanRemove( TRAIN_PAUSE );
		tr.pauseWritten = qfalse;
	}
}

static float Train_Minutes( int run ) {
	cvar_t	*minutes = run == RUN_COMBAT ? cl_ai_padawanPracticeMinutes : run == RUN_NAVIGATE ? cl_ai_padawanNavigateMinutes
		: cl_ai_padawanTrainMinutes;

	if ( minutes->value < 0 ) {			// Custom: its own number of minutes, 1 to a day
		float custom = Cvar_VariableValue( run == RUN_COMBAT ? "cl_ai_padawanPracticeCustom" : run == RUN_NAVIGATE
			? "cl_ai_padawanNavigateCustom" : "cl_ai_padawanTrainCustom" );

		return custom < 1 ? 1.0f : custom > 1440 ? 1440.0f : custom;
	}
	return minutes->value > 0 ? minutes->value : run != RUN_REFLECT ? 60.0f : 10.0f;
}

// ---------------------------------------------------------------------------------------------
// the queue (training/queue.txt): a run a line, in the helper's arguments of a run (src/trainer/trainer.cpp)

static std::vector<std::string> Train_QueueLines( void ) {
	std::vector<std::string>	lines;
	void						*data;
	int							len = FS_AIPadawanReadFile( TRAIN_QUEUE, &data );

	if ( len > 0 && data ) {
		std::string text( (const char *)data, len );

		for ( size_t at = 0; at < text.size(); ) {
			size_t		nl = text.find( '\n', at );
			std::string	line = text.substr( at, nl == std::string::npos ? std::string::npos : nl - at );

			at = nl == std::string::npos ? text.size() : nl + 1;
			while ( !line.empty() && ( line.back() == '\r' || line.back() == ' ' ) ) {
				line.pop_back();
			}
			if ( !line.empty() ) {
				lines.push_back( line );
			}
		}
	}
	if ( data ) {
		FS_FreeFile( data );
	}
	return lines;
}

static void Train_WriteQueue( const std::vector<std::string> &lines ) {
	fileHandle_t f;

	if ( lines.empty() ) {
		FS_AIPadawanRemove( TRAIN_QUEUE );
		return;
	}
	f = FS_AIPadawanOpenWrite( TRAIN_QUEUE );
	if ( f ) {
		for ( const std::string &l : lines ) {
			FS_Printf( f, "%s\n", l.c_str() );
		}
		FS_FCloseFile( f );
	}
}

// the padawan a run of the queue is for ("" for everyone's)
static std::string Train_LinePadawan( const std::string &line ) {
	size_t at = line.find( "--padawan " );

	if ( at == std::string::npos ) {
		return "";
	}
	at += 10;
	return line.substr( at, line.find( ' ', at ) - at );
}

// starts the helper on the queue; it says how far it is in the status from then on
static qboolean Train_Launch( void ) {
#ifdef _WIN32
	char				folder[MAX_OSPATH], cmd[MAX_OSPATH * 4];
	STARTUPINFOA		si;
	PROCESS_INFORMATION	pi;
	const char			*gpu = !Q_stricmp( cl_ai_padawanTrainGpu->string, "cuda" ) ? "cuda" : "cpu";

	tr.launched = cls.realtime;
	Train_ProgramFolder( folder, sizeof( folder ) );
	// the practice servers play on the game's own data (fs_basepath)
	Com_sprintf( cmd, sizeof( cmd ), "\"%sjk2bonsaitrainer.exe\" train --queued --gpu %s --data \"%s\" --basepath \"%s\"", folder,
		gpu, FS_AIPadawanRoot(), Cvar_VariableString( "fs_basepath" ) );
	if ( cl_ai_padawanTrainPython->string[0] ) {
		Q_strcat( cmd, sizeof( cmd ), va( " --python \"%s\"", cl_ai_padawanTrainPython->string ) );
	}
	memset( &si, 0, sizeof( si ) );
	si.cb = sizeof( si );
	memset( &pi, 0, sizeof( pi ) );
	// out of the game's job, if it has one: the run goes on after the game is closed
	if ( !CreateProcessA( NULL, cmd, NULL, NULL, FALSE, CREATE_BREAKAWAY_FROM_JOB, NULL, folder, &si, &pi )
		&& !CreateProcessA( NULL, cmd, NULL, NULL, FALSE, 0, NULL, folder, &si, &pi ) ) {
		Com_Printf( S_COLOR_YELLOW "AI Padawans: the trainer could not be started (%sjk2bonsaitrainer.exe)\n", folder );
		return qfalse;
	}
	CloseHandle( pi.hThread );
	CloseHandle( pi.hProcess );
	tr.running = qtrue;
	tr.nextRead = cls.realtime + 2000;		// (the helper writes its first status)
	Cvar_Set( "ui_ai_padawanTrainMode", "stop" );
	return qtrue;
#else
	Com_Printf( "Training from the game is on Windows; elsewhere run trainer/train.py --data %s\n", FS_AIPadawanRoot() );
	return qfalse;
#endif
}

// a run into the queue (line: its arguments); the helper is started if it is not running (after the download
// question, the first time). One run goes at a time (D3): the others wait their turn.
static qboolean Train_Queue( const std::string &line, int run, const char *what ) {
	std::vector<std::string> lines = Train_QueueLines();

	lines.push_back( line );
	Train_WriteQueue( lines );
	tr.newPlay = qfalse;
	if ( tr.running ) {
		Com_Printf( "AI Padawans: %s waits its turn (%i in line)\n", what, (int)lines.size() );
		return qtrue;
	}
	if ( !Train_Ready() ) {
#ifdef _WIN32
		tr.asking = Train_HasNvidia() ? 2 : 1;		// (the queue waits for the answer)
		tr.askedRun = run;
		return qtrue;
#endif
	}
	tr.asking = 0;
	if ( !Train_Launch() ) {
		return qfalse;
	}
	Com_Printf( "AI Padawans: %s, in the background (the icon by the clock)\n", what );
	Cvar_Set( "ui_ai_padawanTrain", run == RUN_COMBAT ? "Combat training is starting." : run == RUN_NAVIGATE
		? "Navigation training is starting." : "Reflection is starting." );
	return qtrue;
}

// TRAIN or PRACTICE of the base network (MY PLAY DATA's REFLECT NOW; practice from the console): practice carries on from the network in use
static qboolean Train_Start( qboolean practice ) {
	const char	*net = Cvar_VariableString( "sv_ai_padawanNet" );
	const int	run = practice ? RUN_COMBAT : RUN_REFLECT;
	std::string	line = va( "--kind %s --minutes %g", Run_Kind( run ), Train_Minutes( run ) );

	if ( practice && net[0] && !strchr( net, '"' ) && !strchr( net, ' ' ) ) {
		line += va( " --from %s", net );
	}
	return Train_Queue( line, run, va( "%s, up to %g minutes", practice ? "combat training" : "reflecting", Train_Minutes( run ) ) );
}

// ---------------------------------------------------------------------------------------------
// the Custom Padawans' own networks (their lines: ui_ai_padawan0 to 15, ui_mvsdk's ui_ai_padawans.c; "net" the
// network it plays with, "who" the player it copies)

static const char *Pad_Line( int n ) {
	return Cvar_VariableString( va( "ui_ai_padawan%i", n ) );
}

static int Pad_Find( const char *id ) {
	for ( int n = 0; id[0] && n < PAD_MAX && Pad_Line( n )[0]; n++ ) {
		if ( !Q_stricmp( Info_ValueForKey( Pad_Line( n ), "id" ), id ) ) {
			return n;
		}
	}
	return -1;
}

static std::string Pad_Value( int n, const char *key ) {
	return Info_ValueForKey( Pad_Line( n ), key );
}

static void Pad_SetValue( int n, const char *key, const char *value ) {
	char line[PAD_LINE];

	Q_strncpyz( line, Pad_Line( n ), sizeof( line ) );
	if ( !value[0] ) {
		// (Info_SetValueForKey takes the key out for an empty value and says it set nothing)
		if ( Info_ValueForKey( line, key )[0] ) {
			Info_RemoveKey( line, key );
			Cvar_Set( va( "ui_ai_padawan%i", n ), line );
		}
	} else if ( Info_SetValueForKey( line, key, value ) ) {
		Cvar_Set( va( "ui_ai_padawan%i", n ), line );
	}
}

// the player a padawan copies: this computer's player, "me" (a line of an older version could name a player of a
// game this computer hosted; those are learned from no more)
static std::string Pad_Who( int n ) {
	(void)n;
	return "me";
}

static bool Pad_NetThere( const std::string &name ) {
	return !name.empty() && FS_AIPadawanSize( va( "networks/%s.jkpn", name.c_str() ) ) > 0;
}

// the networks of the folder whose names start so, newest first (the names end in the date and time)
static std::vector<std::string> Pad_Networks( const char *prefix ) {
	std::vector<std::string>	names;
	int							count;
	const char					**files = FS_AIPadawanList( "networks", ".jkpn", &count );

	for ( int i = 0; i < count; i++ ) {
		char stem[MAX_QPATH];

		COM_StripExtension( files[i], stem, sizeof( stem ) );
		if ( !Q_stricmpn( stem, prefix, (int)strlen( prefix ) ) ) {
			names.push_back( stem );
		}
	}
	if ( files ) {
		Sys_FreeFileList( files );
	}
	std::sort( names.begin(), names.end(), []( const std::string &a, const std::string &b ) { return a > b; } );
	return names;
}

// the network a new padawan starts from (D2): the newest TRAIN made for everyone, else the one in use, else the
// newest practised one; "" if there is none yet
static std::string Pad_BaseNetwork( void ) {
	std::vector<std::string>	base = Pad_Networks( "padawan_" ), practised;
	std::string					inUse = Cvar_VariableString( "sv_ai_padawanNet" );

	if ( !base.empty() ) {
		return base[0];
	}
	if ( Pad_NetThere( inUse ) ) {
		return inUse;
	}
	practised = Pad_Networks( "practice_" );
	return practised.empty() ? "" : practised[0];
}

// a padawan's first network: a copy of from (the base network if ""), named after it; its name, or "" if none
static std::string Pad_NewNetwork( int n, std::string from ) {
	std::string		id = Pad_Value( n, "id" ), to;
	void			*data;
	int				len;
	fileHandle_t	f;
	char			stamp[32];
	time_t			now = time( NULL );

	if ( from.empty() ) {
		from = Pad_BaseNetwork();
	}
	if ( id.empty() || !Pad_NetThere( from ) ) {
		return "";
	}
	strftime( stamp, sizeof( stamp ), "%Y%m%d_%H%M%S", localtime( &now ) );
	to = va( "pad_%s_%s", id.c_str(), stamp );
	len = FS_AIPadawanReadFile( va( "networks/%s.jkpn", from.c_str() ), &data );
	if ( len <= 0 || !data ) {
		return "";
	}
	f = FS_AIPadawanOpenWrite( va( "networks/%s.jkpn", to.c_str() ) );
	if ( !f ) {
		FS_FreeFile( data );
		return "";
	}
	len = FS_Write( data, len, f ) == len ? len : -1;
	FS_FCloseFile( f );
	FS_FreeFile( data );
	if ( len < 0 ) {
		FS_AIPadawanRemove( va( "networks/%s.jkpn", to.c_str() ) );
		return "";
	}
	f = FS_AIPadawanOpenWrite( va( "networks/%s.json", to.c_str() ) );		// (its report: where it came from)
	if ( f ) {
		FS_Printf( f, "{\"kind\": \"start\", \"from\": \"%s\", \"padawan\": \"%s\", \"person\": \"%s\"}\n", from.c_str(), id.c_str(),
			Pad_Who( n ).c_str() );
		FS_FCloseFile( f );
	}
	Pad_SetValue( n, "net", to.c_str() );
	return to;
}

// each padawan without a network of its own (one made before they had them, 0.5.x): a copy of the network it played
// with (sv_ai_padawanNet), else of the base network, as its first; none there: it plays the network in use until it trains
static void Pad_GiveOwn( void ) {
	std::string inUse = Cvar_VariableString( "sv_ai_padawanNet" );

	for ( int n = 0; n < PAD_MAX && Pad_Line( n )[0]; n++ ) {
		if ( Pad_Value( n, "net" ).empty() && !Pad_Value( n, "id" ).empty() ) {
			std::string made = Pad_NewNetwork( n, Pad_NetThere( inUse ) ? inUse : "" );

			if ( !made.empty() ) {
				Com_Printf( "AI Padawans: %s has a network of its own now, %s (a copy of the one it played with)\n",
					Pad_Value( n, "n" ).c_str(), made.c_str() );
			}
		}
	}
}

// a setting's value kept to what may go on the trainer's command line: letters, digits and _ - . , * (nothing that
// could end the quoted --args or start another option)
static std::string Pad_Clean( const char *value ) {
	std::string out;

	for ( const char *c = value; *c; c++ ) {
		if ( *c == '-' && ( out.empty() || out.back() == ',' ) ) {
			continue;				// (no word starting with - : the trainer would take it for an option)
		}
		if ( isalnum( (unsigned char)*c ) || strchr( "_-.,*", *c ) ) {
			out += *c;
		}
	}
	return out;
}

static int Pad_Clamp( const char *cvar, int low, int high ) {
	int v = Cvar_VariableIntegerValue( cvar );

	return v < low ? low : v > high ? high : v;
}

// an option with a Custom choice (-1): its own number then, low to high; a value of the list as it is (0 to high:
// Never, None)
static int Pad_Choice( const char *cvar, const char *custom, int low, int high ) {
	return Cvar_VariableValue( cvar ) < 0 ? Pad_Clamp( custom, low, high ) : Pad_Clamp( cvar, 0, high );
}

// The game's maps, for a practice to choose from (trainer/practice.py, game_maps: the trainer sees only the game's
// folder, not where Jedi Knight II's own data is): a line a map, "<map> <bot routes 0|1> <free for all 0|1>", free for
// all as the arenas' files say (scripts/*.arena; a map none names counts as free for all, as the menus have it).
static void Pad_WriteMaps( void ) {
	std::map<std::string, int>	ffa;		// the arenas' maps: 1 free for all
	const char					**files;
	int							count;
	fileHandle_t				f;

	files = FS_ListFiles( "scripts", ".arena", &count );
	for ( int i = 0; files && i <= count; i++ ) {
		const char	*name = i < count ? va( "scripts/%s", files[i] ) : "scripts/arenas.txt";
		void		*data;
		int			len = FS_ReadFile( name, &data );

		if ( len <= 0 || !data ) {
			continue;
		}
		std::string text( (const char *)data, len );
		FS_FreeFile( data );
		for ( size_t at = text.find( '{' ); at != std::string::npos; at = text.find( '{', at + 1 ) ) {
			size_t		end = text.find( '}', at );
			std::string	entry = text.substr( at, end == std::string::npos ? std::string::npos : end - at ), map, type;

			std::transform( entry.begin(), entry.end(), entry.begin(), ::tolower );
			for ( const char *key : { "map", "type" } ) {
				size_t k = entry.find( std::string( key ) + " " ), q1, q2;

				while ( k != std::string::npos && k > 0 && !isspace( (unsigned char)entry[k - 1] ) && entry[k - 1] != '{' ) {
					k = entry.find( std::string( key ) + " ", k + 1 );
				}
				if ( k == std::string::npos || ( q1 = entry.find( '"', k ) ) == std::string::npos
					|| ( q2 = entry.find( '"', q1 + 1 ) ) == std::string::npos ) {
					continue;
				}
				( *key == 'm' ? map : type ) = entry.substr( q1 + 1, q2 - q1 - 1 );
			}
			if ( !map.empty() ) {
				ffa[map] = type.empty() || ( " " + type + " " ).find( " ffa " ) != std::string::npos;
			}
		}
	}
	if ( files ) {
		FS_FreeFileList( files );
	}
	files = FS_ListFiles( "maps", ".bsp", &count );
	f = FS_AIPadawanOpenWrite( TRAIN_MAPS );
	for ( int i = 0; f && files && i < count; i++ ) {
		char map[MAX_QPATH];

		if ( strchr( files[i], '/' ) || strchr( files[i], '\\' ) ) {
			continue;
		}
		COM_StripExtension( files[i], map, sizeof( map ) );
		Q_strlwr( map );
		FS_Printf( f, "%s %i %i\n", map, FS_ReadFile( va( "botroutes/%s.wnt", map ), NULL ) > 0,
			ffa.count( map ) ? ffa[map] : 1 );
	}
	if ( f ) {
		FS_FCloseFile( f );
	}
	if ( files ) {
		FS_FreeFileList( files );
	}
}

// ---------------------------------------------------------------------------------------------
// A padawan's teachers: other padawans it learns from beside its person's play (trainer/teachers.py). Its line's
// "t" holds them, "<who>:<share in percent>" with commas between; who is another padawan's id. The options of TRAIN
// and PRACTICE choose one (the settings list's page aiteach: ui_ai_padawanTeachPick, a row of ui_ai_padawanTeach<n>,
// and ui_ai_padawanTeachShare); ai_padawan_own <id> teacher sets any.

struct padTeacher_t {
	std::string	who;
	int			share;
};

static int			Pad_NetGrade( const std::string &name );
static const char	*Pad_GradeName( int grade );

static std::vector<padTeacher_t> Pad_ReadTeachers( const std::string &text ) {
	std::vector<padTeacher_t> out;

	for ( size_t at = 0; at < text.size() && out.size() < PAD_TEACHERS; ) {
		size_t			comma = text.find( ',', at );
		std::string		part = text.substr( at, comma == std::string::npos ? std::string::npos : comma - at );
		size_t			colon = part.rfind( ':' );
		padTeacher_t	t;

		at = comma == std::string::npos ? text.size() : comma + 1;
		t.who = part.substr( 0, colon );
		t.share = colon == std::string::npos ? 50 : Com_Clampi( 0, 100, atoi( part.c_str() + colon + 1 ) );
		if ( !t.who.empty() && t.share > 0 && t.who.find_first_of( " \\;\"" ) == std::string::npos ) {
			out.push_back( t );
		}
	}
	return out;
}

static std::vector<padTeacher_t> Pad_Teachers( int n ) {
	return Pad_ReadTeachers( Pad_Value( n, "t" ) );
}

// a downloaded public AI Padawan as a teacher or an opponent (who: pub<the registry's id>): is it here, and its
// name, network and grade (cl_ai_padawan_registry.cpp)
static bool Pad_PublicOne( const std::string &who, std::string *name, std::string *net, int *grade, bool *bonsai ) {
	for ( int i = 0; i < CL_AIPadawanRegistry_GotCount(); i++ ) {
		char		id[32], called[64], file[64];
		int			g;
		qboolean	b, ok = CL_AIPadawanRegistry_Got( i, id, sizeof( id ), called, sizeof( called ), file, sizeof( file ), &g, &b );

		if ( Q_stricmp( id, who.c_str() ) ) {
			continue;
		}
		if ( name ) *name = called;
		if ( net ) *net = ok ? file : "";
		if ( grade ) *grade = g;
		if ( bonsai ) *bonsai = b != qfalse;
		return true;
	}
	return false;
}

// a teacher's network, the one it plays with: "" if it has none (or it is no padawan of the list any more); a teacher
// is another padawan of the player's (its id) or a downloaded public one (pub<the registry's id>)
static std::string Pad_TeacherNet( const std::string &who ) {
	int			k = Pad_Find( who.c_str() );
	std::string	net = k >= 0 ? Pad_Value( k, "net" ) : "";

	if ( k < 0 ) {
		Pad_PublicOne( who, NULL, &net, NULL, NULL );
	}
	return Pad_NetThere( net ) ? net : "";
}

// a teacher's name without its colours ("" if it is no padawan of the list any more)
static std::string Pad_TeacherName( const std::string &who ) {
	int			k = Pad_Find( who.c_str() );
	char		clean[64];
	std::string	name;

	if ( k < 0 && !Pad_PublicOne( who, &name, NULL, NULL, NULL ) ) {
		return "";
	}
	Q_strncpyz( clean, k >= 0 ? Pad_Value( k, "n" ).c_str() : name.c_str(), sizeof( clean ) );
	Q_CleanStr( clean, qfalse );
	return clean;
}

// its teachers as train.py takes them: " --teachers <network>:<share>,..." (those with a network), or ""
static std::string Pad_TeachArgs( int n ) {
	std::string list, id = Pad_Value( n, "id" );

	for ( const padTeacher_t &t : Pad_Teachers( n ) ) {
		std::string net = Pad_TeacherNet( t.who );

		if ( net.empty() || !Q_stricmp( t.who.c_str(), id.c_str() ) ) {
			continue;
		}
		list += va( "%s%s:%i", list.empty() ? "" : ",", net.c_str(), t.share );
	}
	return list.empty() ? "" : " --teachers " + list;
}

// its teachers in words, for its page: "Its teacher: Kenobi (40%)", "" without one
static std::string Pad_TeachWords( int n ) {
	std::string list;
	int			count = 0;

	for ( const padTeacher_t &t : Pad_Teachers( n ) ) {
		std::string name = Pad_TeacherName( t.who );

		if ( name.empty() ) {
			continue;
		}
		list += va( "%s%s (%i%%%s)", count ? ", " : "", name.c_str(), t.share, Pad_TeacherNet( t.who ).empty() ? ", no network yet" : "" );
		count++;
	}
	return !count ? "" : ( count == 1 ? "Its teacher: " : "Its teachers: " ) + list;
}

// the options' Teacher list for that padawan: None, then every other padawan with a network (its grade beside its
// name); the row and the share shown are its first teacher's
static void Pad_ShowTeachers( int n ) {
	std::vector<padTeacher_t>	now = Pad_Teachers( n );
	int							i;

	tr.teachWho.clear();
	tr.teachWho.push_back( "" );
	tr.teachPick = 0;
	Cvar_Set( "ui_ai_padawanTeach0", "\\n\\None" );
	for ( int k = 0; k < PAD_MAX && Pad_Line( k )[0] && (int)tr.teachWho.size() < PAD_TEACH_LIST; k++ ) {
		std::string who = Pad_Value( k, "id" ), net = Pad_TeacherNet( who ), name = Pad_TeacherName( who );
		int			grade;

		if ( k == n || who.empty() || net.empty() || name.empty() ) {
			continue;
		}
		grade = Pad_NetGrade( net );
		if ( !now.empty() && !Q_stricmp( now[0].who.c_str(), who.c_str() ) ) {
			tr.teachPick = (int)tr.teachWho.size();
		}
		Cvar_Set( va( "ui_ai_padawanTeach%i", (int)tr.teachWho.size() ), va( "\\n\\%s%s", name.c_str(),
			grade > 0 ? va( " (%s)", Pad_GradeName( grade ) ) : "" ) );
		tr.teachWho.push_back( who );
	}
	// the public AI Padawans downloaded: each with the grade it is placed by (its Bonsai Grade, or its owner's word)
	for ( int g = 0; g < CL_AIPadawanRegistry_GotCount() && (int)tr.teachWho.size() < PAD_TEACH_LIST; g++ ) {
		char		who[32], called[64], file[64];
		int			grade;
		qboolean	bonsai;

		if ( !CL_AIPadawanRegistry_Got( g, who, sizeof( who ), called, sizeof( called ), file, sizeof( file ), &grade, &bonsai ) ) {
			continue;
		}
		Q_CleanStr( called, qfalse );
		if ( !now.empty() && !Q_stricmp( now[0].who.c_str(), who ) ) {
			tr.teachPick = (int)tr.teachWho.size();
		}
		Cvar_Set( va( "ui_ai_padawanTeach%i", (int)tr.teachWho.size() ), va( "\\n\\%s (public%s)", called,
			grade > 0 ? va( ", %s%s", bonsai ? "Bonsai Grade " : "", Pad_GradeName( grade ) ) : "" ) );
		tr.teachWho.push_back( who );
	}
	for ( i = (int)tr.teachWho.size(); i < PAD_TEACH_LIST; i++ ) {
		Train_Set( va( "ui_ai_padawanTeach%i", i ), "" );
	}
	// (the shares the row offers: 20, 40, 60, 80, 100, and Custom: -1, its own percent)
	tr.teachShare = tr.teachPick ? Com_Clampi( 1, 100, now[0].share ) : 40;
	Cvar_Set( "ui_ai_padawanTeachPick", va( "%i", tr.teachPick ) );
	Cvar_Set( "ui_ai_padawanTeachShare", tr.teachShare % 20 ? "-1" : va( "%i", tr.teachShare ) );
	Cvar_Set( "ui_ai_padawanTeachShareCustom", va( "%i", tr.teachShare ) );
	tr.teachFor = Pad_Value( n, "id" );
}

// what the options' Teacher rows say now is that padawan's teacher (if they were filled for it, and changed: teachers
// set another way, several or a share between the row's, stay while the rows are left as they were)
static void Pad_TakeTeacher( int n ) {
	int pick = Cvar_VariableIntegerValue( "ui_ai_padawanTeachPick" );
	int share = Pad_Choice( "ui_ai_padawanTeachShare", "ui_ai_padawanTeachShareCustom", 1, 100 );

	if ( tr.teachFor.empty() || Q_stricmp( tr.teachFor.c_str(), Pad_Value( n, "id" ).c_str() ) ) {
		return;
	}
	if ( pick < 0 || pick >= (int)tr.teachWho.size() ) {
		pick = 0;
	}
	if ( pick == tr.teachPick && ( !pick || share == tr.teachShare ) ) {
		return;
	}
	Pad_SetValue( n, "t", pick ? va( "%s:%i", tr.teachWho[pick].c_str(), share ) : "" );
	tr.teachPick = pick;
	tr.teachShare = share;
}

// a training's Force Rules (its options' Force Rules row: cl_ai_padawanCombatForce, cl_ai_padawanNavigateForce) as
// train.py takes them: Host Game's (0: Force Rules there, g_forcePowerDisable, g_forcePowerFixed, g_weaponDisable), the
// training's own (1, the default: as our servers, Jump, Saber Attack and Saber Defence at 3, every other power off,
// sabers only), or the padawan's own Force powers (2: no power fixed or off; sabers only as the training's own rules
// say). Its own Force powers (fp in its line) go along each time: what a rule leaves to a player's choice is its own.
static std::string Pad_ForceArgs( int n, const char *kind ) {
	std::string	fixed, fp = Pad_Value( n, "fp" );
	int			mode = Cvar_VariableIntegerValue( va( "cl_ai_padawan%sForce", kind ) ), disabled = 0, saber;

	saber = Cvar_VariableIntegerValue( va( "cl_ai_padawan%sSaberOnly", kind ) ) != 0;
	if ( mode == 0 ) {
		disabled = Cvar_VariableIntegerValue( "g_forcePowerDisable" );
		fixed = Cvar_VariableString( "g_forcePowerFixed" );
		saber = Cvar_VariableIntegerValue( "g_weaponDisable" ) != 0;
	} else if ( mode == 1 ) {
		disabled = Cvar_VariableIntegerValue( va( "cl_ai_padawan%sForceDisable", kind ) );
		fixed = Cvar_VariableString( va( "cl_ai_padawan%sForceFixed", kind ) );
	}
	if ( fixed.empty() || fixed.find_first_not_of( "0123" ) != std::string::npos ) {
		fixed = "0";
	}
	std::string a = va( " --force-disable %i --force-fixed %s --saber-only %i", disabled, fixed.c_str(), saber );
	if ( !fp.empty() && fp.size() < 32 && fp.find_first_not_of( "0123456789-" ) == std::string::npos ) {
		a += " --fp " + fp;
	}
	return a;
}

// a padawan's practice options (the practice pop-up, ui/jk2mv/model/ai_padawan_options.txt: the settings list's page
// aipractice) as train.py takes them (trainer/practice.py): where, the stock bots, its partners (the Force Rules:
// Pad_ForceArgs)
static std::string Pad_PracticeArgs( void ) {
	std::string	mode = Cvar_VariableString( "cl_ai_padawanPracticeMaps" ), maps;

	if ( mode == "one" ) {
		maps = Pad_Clean( Cvar_VariableString( "cl_ai_padawanPracticeMap" ) );
	} else if ( mode == "list" ) {
		maps = Pad_Clean( Cvar_VariableString( "cl_ai_padawanPracticeMapList" ) );
	} else if ( mode == "ffa" ) {
		maps = "*ffa";				// (every free-for-all map with bot routes: practice.py reads the game's files)
	}
	if ( maps.empty() || maps.find_first_not_of( ",*" ) == std::string::npos ) {
		maps = "*played";			// (the maps of its person's recorded play)
	}
	std::string a = va( "--maps %s --stock %i", maps.c_str(), Pad_Choice( "cl_ai_padawanPracticeStock", "cl_ai_padawanPracticeStockCustom", 0, 12 ) );
	if ( Cvar_VariableIntegerValue( "cl_ai_padawanPracticeSkill" ) > 0 ) {
		a += va( " --skill %i --skill-fixed", Pad_Clamp( "cl_ai_padawanPracticeSkill", 1, 5 ) );
	}
	a += va( " --vs-padawans %i --older %i --others %i", Cvar_VariableIntegerValue( "cl_ai_padawanPracticeVsPadawans" ) != 0,
		Cvar_VariableIntegerValue( "cl_ai_padawanPracticeVsOlder" ) != 0, Cvar_VariableIntegerValue( "cl_ai_padawanPracticeVsNetworks" ) != 0 );
	a += va( " --public %i", Cvar_VariableIntegerValue( "cl_ai_padawanPracticeVsPublic" ) != 0 );
	return a;
}

// a padawan's navigation training options (the pop-up NAVIGATION TRAINING opens, the settings list's pages ainavigate and
// aimaps): where (combat training's rows), the share of drills; the stock bots of its ordinary games are combat
// training's, no training partners (its games are for getting about); its own Force Rules (Pad_ForceArgs)
static std::string Pad_NavigateArgs( void ) {
	std::string a = Pad_PracticeArgs();
	size_t		cut = a.find( " --skill" );

	if ( cut == std::string::npos ) {
		cut = a.find( " --vs-padawans" );
	}
	return a.substr( 0, cut ) + " --vs-padawans 0 --older 0 --others 0 --public 0"
		+ va( " --drills %g", Pad_Choice( "cl_ai_padawanNavigateDrills", "cl_ai_padawanNavigateDrillsCustom", 0, 100 ) / 100.0 );
}

// a padawan's training options (the train pop-up: the settings list's page aitrain) as train.py takes them: when it
// stops (what it learns from is its person's play, the player's own, and its teachers')
static std::string Pad_TrainArgs( void ) {
	return va( "--patience %i", Pad_Choice( "cl_ai_padawanTrainPatience", "cl_ai_padawanTrainPatienceCustom", 1, 120 ) );
}

// a padawan's run into the queue: REFLECTION carries on from its own network toward the player it copies, COMBAT
// and NAVIGATION TRAINING carry on from its own network; each with its options (the pop-ups their buttons open first)
static void Pad_Run( int n, int run ) {
	std::string	id = Pad_Value( n, "id" ), net = Pad_Value( n, "net" ), who = Pad_Who( n ), name = Pad_Value( n, "n" );
	char		clean[64];

	Q_strncpyz( clean, name.c_str(), sizeof( clean ) );
	Q_CleanStr( clean, qfalse );
	for ( const std::string &l : Train_QueueLines() ) {
		if ( !Q_stricmp( Train_LinePadawan( l ).c_str(), id.c_str() ) ) {
			Com_Printf( "AI Padawans: %s waits its turn already (ai_padawan_train takeout %s takes it out)\n", clean, id.c_str() );
			return;
		}
	}
	if ( tr.running && !Q_stricmp( tr.runPadawan.c_str(), id.c_str() ) ) {
		Com_Printf( "AI Padawans: %s is training already\n", clean );
		return;
	}
	if ( Pad_Value( n, "pst" ) == "r" ) {
		// retired from the registry (cl_ai_padawan_registry.cpp): its copy here learns no more
		Q_strncpyz( tr.shown, va( "AI Padawans: %s is retired: it reflects and trains no more", clean ), sizeof( tr.shown ) );
		tr.shownAt = cls.realtime;
		Com_Printf( "AI Padawans: %s is retired from the registry: it reflects and trains no more\n", clean );
		return;
	}
	if ( !Pad_NetThere( net ) ) {
		net = Pad_NewNetwork( n, "" );			// (none yet, or it went: the base network's copy; none at all: from scratch)
	}
	std::string line = va( "--kind %s --minutes %g --padawan %s", Run_Kind( run ), Train_Minutes( run ), id.c_str() );

	if ( who.find_first_of( " \"" ) == std::string::npos ) {
		line += " --person " + who;			// (practice: its person's maps)
	}
	if ( !net.empty() ) {
		line += " --from " + net;
	}
	line += " --args \"" + ( run == RUN_COMBAT ? Pad_PracticeArgs() + Pad_ForceArgs( n, "Combat" )
		: run == RUN_NAVIGATE ? Pad_NavigateArgs() + Pad_ForceArgs( n, "Navigate" ) : Pad_TrainArgs() ) + Pad_TeachArgs( n ) + "\"";
	if ( run != RUN_REFLECT ) {
		Pad_WriteMaps();
	}
	Train_Queue( line, run, va( "%s of %s, up to %g minutes", Run_Word( run ), clean, Train_Minutes( run ) ) );
}

// a new network a run made (training/finished.txt, "<padawan or -> <file>" a line): a padawan's is its own at
// once (from its next game); everyone's plays from the next map
static void Train_TakeFinished( void ) {
	std::string	from, taken;
	void		*data;
	int			len;

	if ( FS_AIPadawanSize( TRAIN_FINISHED ) < 0 ) {
		return;
	}
	from = FS_AIPadawanPath( TRAIN_FINISHED );
	taken = FS_AIPadawanPath( TRAIN_FINISHED_TAKEN );
	remove( taken.c_str() );
	if ( rename( from.c_str(), taken.c_str() ) ) {		// (the helper writes a new one meanwhile, never into this)
		return;
	}
	len = FS_AIPadawanReadFile( TRAIN_FINISHED_TAKEN, &data );
	std::string text = len > 0 && data ? std::string( (const char *)data, len ) : "";
	if ( data ) {
		FS_FreeFile( data );
	}
	FS_AIPadawanRemove( TRAIN_FINISHED_TAKEN );
	for ( size_t at = 0; at < text.size(); ) {
		size_t		nl = text.find( '\n', at ), sp;
		std::string	l = text.substr( at, nl == std::string::npos ? std::string::npos : nl - at ), who, net;

		at = nl == std::string::npos ? text.size() : nl + 1;
		while ( !l.empty() && ( l.back() == '\r' || l.back() == ' ' ) ) {
			l.pop_back();
		}
		if ( ( sp = l.find( ' ' ) ) == std::string::npos ) {
			continue;
		}
		who = l.substr( 0, sp );
		net = l.substr( sp + 1, l.rfind( '.' ) > sp ? l.rfind( '.' ) - sp - 1 : std::string::npos );
		if ( who == "-" ) {
			if ( Q_stricmp( net.c_str(), cl_ai_padawanTrainApplied->string ) ) {
				tr.pending = net;
				if ( tr.announced != net ) {
					tr.announced = net;
					Q_strncpyz( tr.shown, "AI Padawans: a new network is ready, it plays them from the next map", sizeof( tr.shown ) );
					tr.shownAt = cls.realtime;
					Com_Printf( "AI Padawans: training made the network %s; it plays them from the next map\n", net.c_str() );
				}
			}
			continue;
		}
		int n = Pad_Find( who.c_str() );

		if ( n >= 0 && Pad_NetThere( net ) ) {
			char clean[64];

			Q_strncpyz( clean, Pad_Value( n, "n" ).c_str(), sizeof( clean ) );
			Q_CleanStr( clean, qfalse );
			Pad_SetValue( n, "net", net.c_str() );
			Q_strncpyz( tr.shown, va( "AI Padawans: %s has a new network, from its next game", clean ), sizeof( tr.shown ) );
			tr.shownAt = cls.realtime;
			Com_Printf( "AI Padawans: %s plays the network %s from its next game\n", clean, net.c_str() );
			CL_AIPadawanRegistry_NewNetwork( who.c_str() );		// (a public padawan's: its next version)
		}
	}
}

// each padawan's row in the tab's list: its name (ui_ai_padawanRowName<n>) and what it is doing (ui_ai_padawanRun<n>):
// Idle, Waiting (2nd in line), Training 40%, Practising: round 12, skill 3; "" for a row with no padawan
std::string	CL_AIPadawanPlay_Person( void );		// (cl_ai_padawan_play.cpp)
bool		CL_AIPadawanNets_Remove( const std::string &name );	// (cl_ai_padawan_nets.cpp)

// what a padawan is doing: Idle, Waiting (2nd in line), Training 40%, Practising: round 12, skill 3; run says which
// (0 idle, 1 waiting, 2 running, 3 idle after a run that failed: the text says why)
static std::string Pad_State( const std::string &id, std::map<std::string, std::string> &v, const std::vector<std::string> &lines, int *run ) {
	*run = 0;
	if ( tr.running && !Q_stricmp( v["padawan"].c_str(), id.c_str() ) ) {
		double el = atof( v["elapsed"].c_str() ), mins = atof( v["minutes"].c_str() );

		*run = 2;
		if ( v["state"] == "grading" ) {		// (its run's last part: the test that gives its Self-Reported Grade)
			return va( "Testing its grade%s", v["grading"].empty() ? "" : va( ": game %s", v["grading"].c_str() ) );
		}
		if ( v["kind"] == "practice" ) {
			return va( "Combat training: round %i%s", atoi( v["rounds"].c_str() ), v["skill"].empty() ? "" : va( ", skill %s", v["skill"].c_str() ) );
		}
		if ( v["kind"] == "navigation" ) {
			return va( "Navigation training: round %i", atoi( v["rounds"].c_str() ) );
		}
		return va( "Reflecting %i%%", mins > 0 ? Com_Clampi( 0, 100, (int)( el / ( mins * 60 ) * 100 ) ) : 0 );
	}
	for ( size_t i = 0; i < lines.size(); i++ ) {
		if ( !Q_stricmp( Train_LinePadawan( lines[i] ).c_str(), id.c_str() ) ) {
			int place = (int)i + ( tr.running ? 2 : 1 );

			*run = 1;
			return i == 0 && !tr.running ? "Waiting" : va( "Waiting (%i%s in line)", place, place == 2 ? "nd" : place == 3 ? "rd" : "th" );
		}
	}
	// its last run went wrong (training/status.txt keeps that until the next run starts): said, with why, not Idle
	if ( !tr.running && v["state"] == "failed" && !Q_stricmp( v["padawan"].c_str(), id.c_str() ) ) {
		*run = 3;
		return va( "Its last %s failed: %s", Run_Word( Run_Of( v["kind"] ) ),
			v["message"].empty() ? "see ai_padawan/training/train.log" : v["message"].c_str() );
	}
	return "Idle";
}

static std::string Pad_Named( std::string text );

// a network's date in words: pad_<id>_20261206_221005 is 6 Dec 2026, 22:10
static std::string Pad_NetDate( const std::string &name ) {
	static const char	*months[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
	size_t				at = name.size() >= 15 ? name.size() - 15 : std::string::npos;
	int					y, mo, d, h, mi, s;

	if ( at == std::string::npos || sscanf( name.c_str() + at, "%4d%2d%2d_%2d%2d%2d", &y, &mo, &d, &h, &mi, &s ) != 6 || mo < 1 || mo > 12 ) {
		return name;
	}
	return va( "%i %s %i, %02i:%02i", d, months[mo - 1], y, h, mi );
}

// what made a network, from its report (networks/<name>.json): "a copy of the base network", "training", "practice"
static std::string Pad_NetKind( const std::string &name ) {
	fileHandle_t	f;
	int				len = FS_AIPadawanOpenRead( va( "networks/%s.json", name.c_str() ), &f );
	std::string		text;
	size_t			at;

	if ( !f ) {
		return "";
	}
	if ( len > 0 && len < 1 << 20 ) {
		text.resize( len );
		FS_Read( &text[0], len, f );
	}
	FS_FCloseFile( f );
	at = text.find( "\"kind\"" );
	if ( at == std::string::npos ) {
		return "";
	}
	at = text.find( '"', text.find( ':', at ) + 1 );
	std::string kind = at == std::string::npos ? "" : text.substr( at + 1, text.find( '"', at + 1 ) - at - 1 ), from;

	if ( kind == "start" && ( at = text.find( "\"from\"" ) ) != std::string::npos
		&& ( at = text.find( '"', text.find( ':', at ) + 1 ) ) != std::string::npos ) {
		from = text.substr( at + 1, text.find( '"', at + 1 ) - at - 1 );
	}
	if ( kind == "start" ) {		// (a copy: of the base network, or of the network chosen in ADD)
		return from.empty() || !Q_stricmpn( from.c_str(), "padawan_", 8 ) ? "a copy of the base network"
			: !Q_stricmpn( from.c_str(), "practice_", 9 ) ? "a copy of a combat-trained network of " + Pad_NetDate( from )
			: !Q_stricmpn( from.c_str(), "pad_", 4 ) ? ( Pad_Named( from ) == from ? std::string( "a copy of a former padawan's network" )
				: "a copy of a network of " + Pad_Named( from ) + "'s" ) : "a copy of " + from;
	}
	// (whole-network practice, before COMBAT TRAINING, wrote "practice")
	return kind == "combat" ? "combat training" : kind == "practice" ? "combat training (whole network)"
		: kind == "navigation" ? "navigation training" : kind == "copy" ? "reflection" : kind;
}

// A network's Self-Reported Grade, from its report (networks/<name>.json, "grade": { "grade": <0 to 5>, ... }, written
// by the trainer's grade.py after the test a run ends with): the highest skill of the stock bots it beat; -1 if it
// was never tested. Looked at again every few seconds at most (the list asks for every padawan's, often).
static int Pad_NetGrade( const std::string &name ) {
	static std::map<std::string, std::pair<int, int>>	known;		// name: (when read, the grade)
	fileHandle_t	f;
	std::string		text;
	size_t			at;
	int				len, grade = -1;

	if ( name.empty() ) {
		return -1;
	}
	auto it = known.find( name );
	if ( it != known.end() && cls.realtime - it->second.first < 5000 && cls.realtime >= it->second.first ) {
		return it->second.second;
	}
	len = FS_AIPadawanOpenRead( va( "networks/%s.json", name.c_str() ), &f );
	if ( f ) {
		if ( len > 0 && len < 1 << 20 ) {
			text.resize( len );
			FS_Read( &text[0], len, f );
		}
		FS_FCloseFile( f );
	}
	// the report's "grade" is the test's own report; its "grade" inside is the number
	for ( at = text.find( "\"grade\"" ); at != std::string::npos; at = text.find( "\"grade\"", at + 1 ) ) {
		size_t	value = text.find_first_not_of( " \t\r\n", text.find( ':', at ) + 1 );

		if ( value != std::string::npos && text[value] == '{' ) {
			size_t	inner = text.find( "\"grade\"", value );

			if ( inner != std::string::npos && ( inner = text.find( ':', inner ) ) != std::string::npos ) {
				grade = Com_Clampi( 0, 5, atoi( text.c_str() + inner + 1 ) );
			}
			break;
		}
	}
	if ( known.size() > 256 ) {
		known.clear();
	}
	known[name] = std::make_pair( cls.realtime, grade );
	return grade;
}

// a grade as the stock bots' skill it beat is named: Initiate, Padawan, Jedi, Jedi Knight, Jedi Master
static const char *Pad_GradeName( int grade ) {
	static const char	*names[6] = { "", "Initiate", "Padawan", "Jedi", "Jedi Knight", "Jedi Master" };

	return names[Com_Clampi( 0, 5, grade )];
}

// (for the registry: client/cl_ai_padawan_registry.cpp)
int CL_AIPadawanTrain_NetGrade( const char *net ) {
	return Pad_NetThere( net ) ? Pad_NetGrade( net ) : -1;
}

const char *CL_AIPadawanTrain_GradeName( int grade ) {
	return Pad_GradeName( grade );
}

struct padLevels_t;
static padLevels_t Pad_NetLevels( const std::string &net );
static void Pad_NetNumbers( const std::string &net, int *rating, int *points, qboolean *hasPoints );

// a network's test's combat rating (-1 none) and navigation points (for the registry's record)
qboolean CL_AIPadawanTrain_NetNumbers( const char *net, int *rating, int *points, qboolean *hasPoints ) {
	if ( !Pad_NetThere( net ) ) {
		return qfalse;
	}
	Pad_NetNumbers( net, rating, points, hasPoints );
	return qtrue;
}

// the networks practice names (pad_<id>_<date>_<time>) as the padawans they are of
static std::string Pad_Named( std::string text ) {
	for ( int n = 0; n < PAD_MAX && Pad_Line( n )[0]; n++ ) {
		std::string	mark = "pad_" + Pad_Value( n, "id" ) + "_";
		char		clean[64];
		size_t		at;

		Q_strncpyz( clean, Pad_Value( n, "n" ).c_str(), sizeof( clean ) );
		Q_CleanStr( clean, qfalse );
		while ( mark.size() > 5 && ( at = text.find( mark ) ) != std::string::npos ) {
			size_t end = at + mark.size();

			while ( end < text.size() && ( isdigit( (unsigned char)text[end] ) || text[end] == '_' ) ) {
				end++;
			}
			text.replace( at, end - at, clean );
		}
	}
	return text;
}

#define PAD_STARTS		24			// networks ai_padawan_own starts offers to start a padawan from

// ai_padawan_own starts: the networks a new padawan can start from (for the console: the menus' Create New AI Padawan
// starts it from the base network), the base network first, then every network the folder has, the newest first (TRAIN's
// for everyone, practice's, the padawans' own, those of 0.5.x): ui_ai_padawanStart<i>, "\n\<what it is>\net\<name>"
// (net empty: the base network); ui_ai_padawanAddStart the one chosen (ai_padawan_own <id> new <name> takes its name)
static void Pad_ShowStarts( void ) {
	std::vector<std::string>	all = Pad_Networks( "" );
	std::string					base = Pad_BaseNetwork(), inUse = Cvar_VariableString( "sv_ai_padawanNet" );
	int							i = 1;

	// the newest first: the names end in the date and time, whatever comes before
	std::sort( all.begin(), all.end(), []( const std::string &a, const std::string &b ) {
		return ( a.size() >= 15 ? a.substr( a.size() - 15 ) : a ) > ( b.size() >= 15 ? b.substr( b.size() - 15 ) : b );
	} );
	Cvar_Set( "ui_ai_padawanStart0", base.empty() ? "\\n\\None yet: it plays with the network in use until it reflects\\net\\"
		: va( "\\n\\The base network (%s)\\net\\", Pad_NetDate( base ).c_str() ) );
	for ( const std::string &name : all ) {
		std::string	kind = Pad_NetKind( name ), label;

		if ( i >= PAD_STARTS || name.find_first_of( "\\;\"" ) != std::string::npos ) {
			continue;
		}
		std::string	whose = Pad_Named( name );		// (unchanged: of a padawan no longer there)

		label = Pad_NetDate( name ) + ( Q_stricmpn( name.c_str(), "pad_", 4 ) ? "" : whose == name ? ", a former padawan's" : ", " + whose + "'s" )
			+ ( kind.empty() ? "" : ", " + kind ) + ( name == inUse ? " (in use)" : "" );
		for ( char &c : label ) {
			if ( c == '\\' || c == ';' || c == '"' ) {
				c = ' ';
			}
		}
		Cvar_Set( va( "ui_ai_padawanStart%i", i++ ), va( "\\n\\%s\\net\\%s", label.c_str(), name.c_str() ) );
	}
	for ( ; i < PAD_STARTS; i++ ) {
		Cvar_Set( va( "ui_ai_padawanStart%i", i ), "" );
	}
	Cvar_Set( "ui_ai_padawanAddStart", "0" );
}

/*
What a padawan's network file holds beside its copy (trainer/network.py, "parts"; read from its header): its intent
model (REFLECTION learns it: when its person fights), its goals (REFLECTION too: what its person does out of a
fight), its combat specialist (COMBAT TRAINING) and its navigation specialist (NAVIGATION TRAINING); only those it
has are named. "" for no file.
*/
static std::string Pad_NetParts( const std::string &name ) {
	fileHandle_t	f;
	int				len = name.empty() ? -1 : FS_AIPadawanOpenRead( va( "networks/%s.jkpn", name.c_str() ), &f );
	unsigned		head[3] = { 0, 0, 0 };
	std::string		header;
	qboolean		intent, goals, combat, navigation;

	if ( len < 0 || !f ) {
		return "";
	}
	if ( len >= 12 && FS_Read( head, 12, f ) == 12 && head[2] > 0 && head[2] <= 4096 && (int)head[2] <= len - 12 ) {
		header.resize( head[2] );
		FS_Read( &header[0], (int)head[2], f );
	}
	FS_FCloseFile( f );
	header = "\n" + header;
	intent = (qboolean)( header.find( "\nintent." ) != std::string::npos );
	goals = (qboolean)( header.find( "\ngoals." ) != std::string::npos );
	combat = (qboolean)( header.find( "\ncombat 1" ) != std::string::npos );
	navigation = (qboolean)( header.find( "\nnavigation 1" ) != std::string::npos );
	return va( " Its parts: copy%s%s%s%s.", intent ? ", intent model" : "", goals ? ", goals" : "", combat ? ", combat specialist" : "",
		navigation ? ", navigation specialist" : "" );
}

// a top-level text of a network's report (networks/<name>.json): "kind", "from"; "" if none
static std::string Pad_ReportText( const std::string &name, const char *key ) {
	fileHandle_t	f;
	int				len = name.empty() ? -1 : FS_AIPadawanOpenRead( va( "networks/%s.json", name.c_str() ), &f );
	std::string		text;
	size_t			at;

	if ( len < 0 || !f ) {
		return "";
	}
	if ( len > 0 && len < 1 << 20 ) {
		text.resize( len );
		FS_Read( &text[0], len, f );
	}
	FS_FCloseFile( f );
	at = text.find( va( "\"%s\"", key ) );
	if ( at == std::string::npos || ( at = text.find( ':', at ) ) == std::string::npos
		|| ( at = text.find_first_not_of( " \t\r\n", at + 1 ) ) == std::string::npos || text[at] != '"' ) {
		return "";
	}
	std::string	value = text.substr( at + 1, text.find( '"', at + 1 ) - at - 1 );
	size_t		slash = value.find_last_of( "/\\" );

	if ( slash != std::string::npos ) {
		value = value.substr( slash + 1 );
	}
	if ( value.size() > 5 && !Q_stricmp( value.c_str() + value.size() - 5, ".jkpn" ) ) {
		value.resize( value.size() - 5 );
	}
	return value;
}

// the run that made a network's specialist (kind "combat" or "navigation"), or its copy's whole-network practice
// ("practice"): followed back through the runs that keep it (reflection, the other training); "" if none
static std::string Pad_MadeBy( const std::string &net, const char *kind ) {
	std::string	at = net;

	for ( int depth = 0; depth < 32 && !at.empty(); depth++ ) {
		std::string	k = Pad_ReportText( at, "kind" );

		if ( k == kind ) {
			return at;
		}
		if ( k != "combat" && k != "navigation" && k != "copy" ) {
			return "";
		}
		at = Pad_ReportText( at, "from" );
	}
	return "";
}

// what REFLECTION does to a padawan's network: what it learns again from its person's play, what it keeps
static std::string Pad_ReflectKeeps( const std::string &net ) {
	std::string	parts = Pad_NetParts( net ), kept, day;
	qboolean	combat = (qboolean)( parts.find( "combat specialist" ) != std::string::npos );
	qboolean	navigation = (qboolean)( parts.find( "navigation specialist" ) != std::string::npos );
	std::string	practised = combat ? "" : Pad_MadeBy( net, "practice" );
	auto		when = [&]( const std::string &made ) {
		std::string	d = made.empty() ? "" : Pad_NetDate( made );
		size_t		comma = d.find( ',' );
		return d.empty() || d == made ? std::string() : " (" + d.substr( 0, comma ) + ")";
	};

	if ( combat ) {
		kept = "its combat specialist" + when( Pad_MadeBy( net, "combat" ) );
	}
	if ( !practised.empty() ) {
		kept = "its combat training" + when( practised ) + ", which becomes its combat specialist";
	}
	if ( navigation ) {
		kept += ( kept.empty() ? "" : " and " ) + std::string( "its navigation specialist" ) + when( Pad_MadeBy( net, "navigation" ) );
	}
	return "It learns its copy, when it fights and where it goes again from your play. "
		+ ( kept.empty() ? std::string( "It has no combat or navigation training to keep." ) : "It keeps " + kept + "." );
}

// ---------------------------------------------------------------------------------------------
// The stats tables (the menu module draws them: ownerdraw UI_AIP_TABLE, ui_ai_padawans.c). A table is cvars:
// <prefix>Head, its columns "<name>@<width>|..." (width 0: what the others leave), and <prefix>0 to <prefix>7, a row
// each, its cells "|" apart. A cell ending ~u is better than the row it is compared with (green, an arrow up), ~d
// worse (red, down), ~s the same; a cell starting # is a little chart of the values after it (0 to 99, "," apart).
//   ui_ai_padawanLive     its run as it goes (the page): each number at the start, now and its best, and its trend
//   ui_ai_padawanPastR    its last reflections (the REFLECTION pop-up)
//   ui_ai_padawanPastC    its last combat trainings (the COMBAT TRAINING pop-up)
//   ui_ai_padawanPastN    its last navigation trainings (the NAVIGATION TRAINING pop-up)
//   ui_ai_padawanLevels   its networks' combat and navigation levels, the newest first (the page)
//   ui_ai_padawanCmp      a network against the one in use (the page's networks list, as the mouse is over one)

#define TABLE_ROWS		8

static std::string Pad_ReadText( const char *path ) {
	fileHandle_t	f;
	int				len = FS_AIPadawanOpenRead( path, &f );
	std::string		text;

	if ( len < 0 || !f ) {
		return "";
	}
	if ( len > 0 && len < 1 << 20 ) {
		text.resize( len );
		FS_Read( &text[0], len, f );
	}
	FS_FCloseFile( f );
	return text;
}

// where the value of "key": starts in a JSON text (the first such key: a string "key" that is a value is passed by), or npos
static size_t Json_Value( const std::string &t, const char *key ) {
	std::string	quoted = va( "\"%s\"", key );
	size_t		at = 0;

	while ( ( at = t.find( quoted, at ) ) != std::string::npos ) {
		size_t colon = t.find_first_not_of( " \t\r\n", at + quoted.size() );

		if ( colon != std::string::npos && t[colon] == ':' ) {
			return t.find_first_not_of( " \t\r\n", colon + 1 );
		}
		at += quoted.size();
	}
	return std::string::npos;
}

// the number after "key": in a JSON text, false if there is none (or null)
static bool Json_Num( const std::string &t, const char *key, double *out ) {
	size_t at = Json_Value( t, key );

	if ( at == std::string::npos
		|| !( ( t[at] >= '0' && t[at] <= '9' ) || t[at] == '-' || t[at] == '.' ) ) {
		return false;
	}
	*out = atof( t.c_str() + at );
	return true;
}

// the string after "key": in a JSON text, "" if none (escapes kept as they are)
static std::string Json_Str( const std::string &t, const char *key ) {
	size_t	at = Json_Value( t, key ), end;

	if ( at == std::string::npos || t[at] != '"' ) {
		return "";
	}
	for ( end = at + 1; end < t.size() && !( t[end] == '"' && t[end - 1] != '\\' ); end++ ) {
	}
	return t.substr( at + 1, end - at - 1 );
}

// the keys of a JSON object ("{...}"), its own only (not those of the objects in it), in their order
static std::vector<std::string> Json_Keys( const std::string &obj ) {
	std::vector<std::string>	keys;
	int							depth = 0;

	for ( size_t i = 0; i < obj.size(); i++ ) {
		char c = obj[i];

		if ( c == '"' ) {
			size_t end = i + 1;

			while ( end < obj.size() && !( obj[end] == '"' && obj[end - 1] != '\\' ) ) {
				end++;
			}
			size_t after = obj.find_first_not_of( " \t\r\n", end + 1 );

			if ( depth == 1 && after != std::string::npos && obj[after] == ':' ) {
				keys.push_back( obj.substr( i + 1, end - i - 1 ) );
			}
			i = end;
		} else if ( c == '{' || c == '[' ) {
			depth++;
		} else if ( c == '}' || c == ']' ) {
			depth--;
		}
	}
	return keys;
}

// the object after "key": in a JSON text ("{...}"), "" if none
static std::string Json_Obj( const std::string &t, const char *key ) {
	size_t	at = Json_Value( t, key ), i;
	int		depth = 0;
	bool	quoted = false;

	if ( at == std::string::npos || t[at] != '{' ) {
		return "";
	}
	for ( i = at; i < t.size(); i++ ) {
		if ( quoted ) {
			quoted = !( t[i] == '"' && t[i - 1] != '\\' );
		} else if ( t[i] == '"' ) {
			quoted = true;
		} else if ( t[i] == '{' ) {
			depth++;
		} else if ( t[i] == '}' && --depth == 0 ) {
			return t.substr( at, i - at + 1 );
		}
	}
	return "";
}

// a network's levels, from the test every run ends with (its report's "grade": grade.py): -1 untested
struct padLevels_t {
	int		combat = -1, nav = -1;
	int		rating = -1;						// its combat rating, on the Bonsai Grade's scale (-1: its test had none)
	int		points = 0;							// its navigation points (hasPoints: its test measured them)
	bool	hasPoints = false;
	double	kills = -1, deaths = -1, dealt = -1, places = -1, toTarget = -1, stuck = -1, falls = -1;
};

static padLevels_t Pad_NetLevels( const std::string &net ) {
	static std::map<std::string, std::pair<int, padLevels_t>>	known;		// name: (when read, its levels)
	padLevels_t	l;
	double		v;

	auto it = known.find( net );
	if ( it != known.end() && cls.realtime - it->second.first < 5000 && cls.realtime >= it->second.first ) {
		return it->second.second;
	}
	std::string grade = Json_Obj( Pad_ReadText( va( "networks/%s.json", net.c_str() ) ), "grade" );

	if ( !grade.empty() && Json_Num( grade, "grade", &v ) ) {
		std::string	combat = Json_Obj( grade, "combat" ), nav = Json_Obj( grade, "navigation" );

		l.combat = Com_Clampi( 0, 5, (int)v );
		if ( !combat.empty() && Json_Num( combat, "rating", &v ) && v >= 0 ) {
			l.rating = (int)v;
		}
		if ( !combat.empty() ) {
			Json_Num( combat, "kills_per_game", &l.kills );
			Json_Num( combat, "deaths_per_game", &l.deaths );
			Json_Num( combat, "dealt_per_min", &l.dealt );
		}
		if ( !nav.empty() && Json_Num( nav, "level", &v ) ) {
			l.nav = Com_Clampi( 0, 5, (int)v );
			if ( Json_Num( nav, "points", &v ) || ( Json_Num( nav, "score", &v ) && ( v *= 100, true ) ) ) {
				l.points = (int)floor( v + 0.5 );		// (its points: its getting-about score times 100, older reports' too)
				l.hasPoints = true;
			}
			Json_Num( nav, "arrivals_per_min", &l.places );
			Json_Num( nav, "seconds_to_target", &l.toTarget );
			Json_Num( nav, "stucks_per_hour", &l.stuck );
			Json_Num( nav, "falls_per_hour", &l.falls );
		}
	}
	if ( known.size() > 256 ) {
		known.clear();
	}
	known[net] = std::make_pair( cls.realtime, l );
	return l;
}

static std::string Pad_Num( double v, int decimals ) {
	return v < -0.5 && decimals >= 0 ? "-" : va( "%.*f", decimals < 0 ? -decimals : decimals, v );
}

// a number a run measured, which can be below zero (a score): never "-"
static std::string Pad_Measured( double v, int decimals ) {
	return va( "%.*f", decimals < 0 ? -decimals : decimals, v );
}

// ~u better, ~d worse, ~s the same (by a hair: the same)
static const char *Pad_Dir( double now, double then, bool higherBetter ) {
	double	scale = fabs( then ) > 1 ? fabs( then ) : 1;

	if ( fabs( now - then ) < 0.005 * scale ) {
		return "~s";
	}
	return ( now > then ) == higherBetter ? "~u" : "~d";
}

// a little chart of the last values, each 0 to 99 between their least and most
static std::string Pad_Spark( const std::vector<double> &vals ) {
	size_t		first = vals.size() > 30 ? vals.size() - 30 : 0;
	double		lo = 1e30, hi = -1e30;
	std::string	out = "#";

	for ( size_t i = first; i < vals.size(); i++ ) {
		lo = vals[i] < lo ? vals[i] : lo;
		hi = vals[i] > hi ? vals[i] : hi;
	}
	for ( size_t i = first; i < vals.size(); i++ ) {
		out += va( "%s%i", i == first ? "" : ",", hi > lo ? (int)( ( vals[i] - lo ) / ( hi - lo ) * 99 + 0.5 ) : 50 );
	}
	return out;
}

static void Pad_Table( const char *prefix, const std::string &head, const std::vector<std::string> &rows ) {
	Train_Set( va( "%sHead", prefix ), rows.empty() ? "" : head.c_str() );
	for ( int i = 0; i < TABLE_ROWS; i++ ) {
		Train_Set( va( "%s%i", prefix, i ), i < (int)rows.size() ? rows[i].c_str() : "" );
	}
}

// the run going now, from training/rounds.jsonl (train.py's Status.round): a row a number it is judged by
static void Pad_LiveTable( const std::string &kind ) {
	struct metric_t { const char *label, *unit; int decimals; bool higher; std::function<double( const std::string & )> get; };
	auto num = []( const std::string &l, const char *k ) { double v = 0; Json_Num( l, k, &v ); return v; };
	auto per = [num]( const std::string &l, const char *k, double scale ) {
		double m = num( l, "minutes" );
		return m > 0 ? num( l, k ) / m * scale : 0.0;
	};
	std::vector<metric_t>	metrics;
	std::string				text = Pad_ReadText( "training/rounds.jsonl" ), want = kind == "practice" ? "combat" : kind;
	std::vector<std::string> lines, rows;
	size_t					at = 0, end;

	while ( ( end = text.find( '\n', at ) ) != std::string::npos ) {
		std::string l = text.substr( at, end - at );

		if ( l.find( va( "\"kind\": \"%s\"", want.c_str() ) ) != std::string::npos ) {
			lines.push_back( l );
		}
		at = end + 1;
	}
	if ( want == "combat" ) {
		metrics = {
			{ "Score a minute", "", 2, true, [num]( const std::string &l ) { return num( l, "score" ); } },
			{ "Kills a minute", "", 2, true, [per]( const std::string &l ) { return per( l, "kills", 1 ); } },
			{ "Deaths a minute", "", 2, false, [per]( const std::string &l ) { return per( l, "deaths", 1 ); } },
			{ "Damage a minute", "", 0, true, [num]( const std::string &l ) { return num( l, "dealt_per_min" ); } },
			{ "Stock bots' skill", "", 0, true, [num]( const std::string &l ) { return num( l, "skill" ); } } };
	} else if ( want == "navigation" ) {
		metrics = {
			{ "Getting about", "", 2, true, [num]( const std::string &l ) { return num( l, "score" ); } },
			{ "Places reached a minute", "", 2, true, [per]( const std::string &l ) { return per( l, "arrivals", 1 ); } },
			{ "Stuck an hour", "", 0, false, [per]( const std::string &l ) { return per( l, "stucks", 60 ); } },
			{ "Falls an hour", "", 0, false, [per]( const std::string &l ) { return per( l, "falls", 60 ); } },
			{ "New places a round", "", 0, true, [num]( const std::string &l ) { return num( l, "explored" ); } },
			{ "Force jump heights a round", "", 0, true, [num]( const std::string &l ) { return num( l, "force_heights" ); } } };
	} else {
		metrics = {
			{ "Chooses as you do", "%", 1, true, [num]( const std::string &l ) { return num( l, "right" ) * 100; } },
			{ "Error on play it has not seen", "", 3, false, [num]( const std::string &l ) { return num( l, "loss" ); } } };
	}
	if ( lines.empty() ) {
		Pad_Table( "ui_ai_padawanLive", "", rows );
		return;
	}
	for ( const metric_t &m : metrics ) {
		std::vector<double>	vals;
		double				best, now = 0;
		size_t				last = lines.size() > 3 ? 3 : lines.size();

		for ( const std::string &l : lines ) {
			vals.push_back( m.get( l ) );
		}
		best = vals[0];
		for ( double v : vals ) {
			best = ( v > best ) == m.higher ? v : best;
		}
		for ( size_t i = vals.size() - last; i < vals.size(); i++ ) {
			now += vals[i] / last;			// (the last three rounds: one round alone jumps about)
		}
		rows.push_back( va( "%s|%s%s|%s%s%s|%s%s|%s", m.label, Pad_Measured( vals[0], m.decimals ).c_str(), m.unit,
			Pad_Measured( now, m.decimals ).c_str(), m.unit, vals.size() > 1 ? Pad_Dir( now, vals[0], m.higher ) : "",
			Pad_Measured( best, m.decimals ).c_str(), m.unit, Pad_Spark( vals ).c_str() ) );
	}
	if ( want == "copy" ) {
		double since = 0;

		Json_Num( lines.back(), "since_best", &since );
		rows.push_back( since < 60 ? "Still improving|||yes~u|" : va( "Still improving|||no better for %i min~s|", (int)( since / 60 ) ) );
	}
	Pad_Table( "ui_ai_padawanLive", va( "%s@0|Start@54|Now@66|Best@54|Trend@84",
		want == "combat" ? "Combat training" : want == "navigation" ? "Navigation training" : "Reflection" ), rows );
}

// "10 Dec 13:10" of a network's name
static std::string Pad_ShortDate( const std::string &net ) {
	std::string	d = Pad_NetDate( net );
	size_t		year = d.find( ' ', d.find( ' ' ) + 1 ), comma = d.find( ',' );

	return year == std::string::npos || comma == std::string::npos ? d : d.substr( 0, year ) + d.substr( comma + 1 );
}

static std::string Pad_LevelCell( int level ) {
	return level < 0 ? "-" : va( "%i", level );
}

static void Pad_NetNumbers( const std::string &net, int *rating, int *points, qboolean *hasPoints ) {
	padLevels_t l = Pad_NetLevels( net );

	*rating = l.rating;
	*points = l.points;
	*hasPoints = l.hasPoints && l.nav >= 0 ? qtrue : qfalse;
}

// a network's combat and navigation as the tables show them: its rating and points, else (older reports) its level
static std::string Pad_CombatCell( const padLevels_t &l ) {
	return l.rating >= 0 ? va( "%i", l.rating ) : Pad_LevelCell( l.combat );
}

static std::string Pad_NavCell( const padLevels_t &l ) {
	return l.hasPoints && l.nav >= 0 ? va( "%i", l.points ) : Pad_LevelCell( l.nav );
}

// its last runs of each kind (the options' pop-ups) and its networks' levels (the page), from their reports
static void Pad_PastTables( int n ) {
	std::vector<std::string>	nets = Pad_Networks( va( "pad_%s_", Pad_Value( n, "id" ).c_str() ) ), r, c, nv, lv;
	struct past_t { std::string net, report; padLevels_t lv; };
	std::vector<past_t>			copies, combats, navs, all;

	for ( const std::string &net : nets ) {
		past_t		p = { net, Pad_ReadText( va( "networks/%s.json", net.c_str() ) ), Pad_NetLevels( net ) };
		std::string	kind = Pad_ReportText( net, "kind" );

		if ( kind == "copy" && copies.size() < 6 ) {
			copies.push_back( p );
		} else if ( ( kind == "combat" || kind == "practice" ) && combats.size() < 6 ) {
			combats.push_back( p );
		} else if ( kind == "navigation" && navs.size() < 6 ) {
			navs.push_back( p );
		}
		if ( all.size() < 7 ) {
			all.push_back( p );
		}
	}
	auto dir = []( const std::vector<past_t> &list, size_t i, std::function<double( const past_t & )> get, bool higher ) {
		double now = get( list[i] ), then;

		if ( i + 1 >= list.size() || now < -900 || ( then = get( list[i + 1] ) ) < -900 ) {		// (-999: not in its report)
			return "";
		}
		return Pad_Dir( now, then, higher );
	};
	auto num = []( const past_t &p, const char *k ) { double v = -999; Json_Num( p.report, k, &v ); return v; };
	// (the arrows: by its rating and points; an older report without a rating has none)
	auto combatLv = []( const past_t &p ) { return p.lv.rating < 0 ? -999.0 : (double)p.lv.rating; };
	auto navLv = []( const past_t &p ) { return p.lv.nav < 0 || !p.lv.hasPoints ? -999.0 : (double)p.lv.points; };

	for ( size_t i = 0; i < copies.size() && i < 5; i++ ) {
		auto right = [num]( const past_t &p ) { double v = num( p, "held_right" ); return v < 0 ? -999 : v * 100; };

		r.push_back( va( "%s|%s%%%s|%s%s|%s%s", Pad_ShortDate( copies[i].net ).c_str(), Pad_Num( right( copies[i] ), 1 ).c_str(),
			dir( copies, i, right, true ), Pad_CombatCell( copies[i].lv ).c_str(), dir( copies, i, combatLv, true ),
			Pad_NavCell( copies[i].lv ).c_str(), dir( copies, i, navLv, true ) ) );
	}
	for ( size_t i = 0; i < combats.size() && i < 5; i++ ) {
		auto score = [num]( const past_t &p ) { return num( p, "kept_score" ); };
		auto skill = [num]( const past_t &p ) { return num( p, "kept_skill" ); };

		// (each cell its own string first: va's buffers are few, and the lookups here use them too)
		std::string	scoreCell = score( combats[i] ) < -900 ? std::string( "-" ) : std::string( va( "%+.2f", score( combats[i] ) ) );

		c.push_back( va( "%s|%s|%s%s|%s%s|%s%s", Pad_ShortDate( combats[i].net ).c_str(), Pad_Num( num( combats[i], "minutes" ), 0 ).c_str(),
			scoreCell.c_str(), dir( combats, i, score, true ),
			Pad_Num( skill( combats[i] ), 0 ).c_str(), dir( combats, i, skill, true ),
			Pad_CombatCell( combats[i].lv ).c_str(), dir( combats, i, combatLv, true ) ) );
	}
	for ( size_t i = 0; i < navs.size() && i < 5; i++ ) {
		auto places = [num]( const past_t &p ) { return num( p, "arrivals_per_min" ); };
		auto stuck = [num]( const past_t &p ) { return num( p, "stucks_per_hour" ); };

		nv.push_back( va( "%s|%s|%s%s|%s%s|%s%s", Pad_ShortDate( navs[i].net ).c_str(), Pad_Num( num( navs[i], "minutes" ), 0 ).c_str(),
			Pad_Num( places( navs[i] ), 2 ).c_str(), dir( navs, i, places, true ), Pad_Num( stuck( navs[i] ), 0 ).c_str(),
			dir( navs, i, stuck, false ), Pad_NavCell( navs[i].lv ).c_str(), dir( navs, i, navLv, true ) ) );
	}
	for ( size_t i = 0; i < all.size(); i++ ) {
		std::string	made = Pad_NetKind( all[i].net );

		if ( !made.empty() ) {
			made[0] = (char)toupper( made[0] );
		}
		lv.push_back( va( "%s|%s|%s%s|%s%s", Pad_ShortDate( all[i].net ).c_str(), made.c_str(),
			Pad_CombatCell( all[i].lv ).c_str(), dir( all, i, combatLv, true ),
			Pad_NavCell( all[i].lv ).c_str(), dir( all, i, navLv, true ) ) );
	}
	Pad_Table( "ui_ai_padawanPastR", "Its reflections@0|Chooses as you do@96|Combat@74|Navigation@92", r );
	Pad_Table( "ui_ai_padawanPastC", "Its combat trainings@0|Minutes@52|Score a minute@84|Bots' skill@64|Combat@74", c );
	Pad_Table( "ui_ai_padawanPastN", "Its navigation trainings@0|Minutes@52|Places a minute@86|Stuck an hour@80|Navigation@92", nv );
	// the levels of the network in use on each map it was tested on (grade.py's by_map: its last run's maps, older
	// maps' levels carried from the networks before it), under its networks: the newest tested first
	if ( !all.empty() ) {
		std::string	byMap = Json_Obj( Json_Obj( Pad_ReadText( va( "networks/%s.json", Pad_Value( n, "net" ).c_str() ) ), "grade" ), "by_map" );
		std::vector<std::pair<std::string, std::string>> maps;		// (when tested, its row)

		for ( const std::string &name : Json_Keys( byMap ) ) {
			std::string	one = Json_Obj( byMap, name.c_str() ), tested = Json_Str( one, "tested" );
			double		cl = -1, nl = -1, cr = -1, np = 0;
			bool		hasNp;

			Json_Num( Json_Obj( one, "combat" ), "level", &cl );
			Json_Num( Json_Obj( one, "navigation" ), "level", &nl );
			Json_Num( Json_Obj( one, "combat" ), "rating", &cr );
			hasNp = Json_Num( Json_Obj( one, "navigation" ), "points", &np );
			// (its "tested" is "YYYY-MM-DD HH:MM": the month, day and time shown)
			std::string	when = tested.size() >= 16 ? tested.substr( 5, 11 ) : tested;

			maps.push_back( std::make_pair( tested, std::string( name ) + "|" + when + "|"
				+ ( cr >= 0 ? std::string( va( "%i", (int)cr ) ) : Pad_LevelCell( (int)cl ) ) + "|"
				+ ( hasNp && nl >= 0 ? std::string( va( "%i", (int)np ) ) : Pad_LevelCell( (int)nl ) ) ) );
		}
		std::stable_sort( maps.begin(), maps.end(), []( const std::pair<std::string, std::string> &a, const std::pair<std::string, std::string> &b ) {
			return a.first > b.first;
		} );
		if ( !maps.empty() ) {
			size_t	show = (std::min)( maps.size(), (size_t)4 );

			lv.resize( (std::min)( lv.size(), (size_t)( TABLE_ROWS - 1 - show ) ) );
			lv.push_back( "=By map (the one in use)|Tested|Combat|Navigation" );
			for ( size_t i = 0; i < show; i++ ) {
				lv.push_back( maps[i].second );
			}
		}
	}
	Pad_Table( "ui_ai_padawanLevels", "Its networks@0|Made by@150|Combat@74|Navigation@92", lv );
}

// its levels in words (the page), and how its last run changed them
/*
Its combat and navigation as the page says them: a number, its tier's name and its place among the padawans the
registry lists ("Combat: 1340 - Jedi - #3 of 41", "Navigation: 260 points - Scout - #5 of 30"). The combat rating is
on the Bonsai Grade's scale (the stock bots of skill 1 to 5 at 800 to 1600: trainer/grade.py), its tier how many of
them it reaches; the navigation points are its getting-about score times 100, its tier the navigation level. A network
whose report has no rating (tested before there were ratings) says its level, as it did.
*/
static void Pad_ShowLevels( const std::string &id, const std::string &net ) {
	static const char	*navNames[6] = { "none yet", "Lost", "Wanderer", "Pathfinder", "Scout", "Pathmaster" };
	padLevels_t			l = Pad_NetLevels( net );
	std::string			from = Pad_ReportText( net, "from" ), kind = Pad_NetKind( net ), change;
	auto				place = [&id]( int what, int value ) -> std::string {
		int rank, of;

		return CL_AIPadawanRegistry_Place( id.c_str(), what, value, &rank, &of ) ? va( " - #%i of %i", rank, of ) : "";
	};
	std::string			combat = l.combat < 0 ? std::string( "not tested yet (its next run tests it)" )
		: l.rating >= 0 ? va( "%i - %s", l.rating, l.combat ? Pad_GradeName( l.combat ) : "below Initiate" ) + place( 'c', l.rating )
		: std::string( l.combat ? Pad_GradeName( l.combat ) : "none yet" ) + " (level " + std::to_string( l.combat ) + " of 5)";
	std::string			nav = l.nav < 0 ? std::string( "not tested yet (its next run tests it)" )
		: l.hasPoints ? va( "%i points - %s", l.points, l.nav ? navNames[l.nav] : "below Lost" ) + place( 'n', l.points )
		: std::string( navNames[l.nav] ) + " (level " + std::to_string( l.nav ) + " of 5)";

	Train_Set( "ui_ai_padawanPageLevels", l.combat < 0 ? "Combat and Navigation: not tested yet (its next run tests them)."
		: ( "Combat: " + combat + "    Navigation: " + nav ).c_str() );
	Train_Set( "ui_ai_padawanPageCombat", ( "Combat: " + combat ).c_str() );		// (each on a line of its own on the page)
	Train_Set( "ui_ai_padawanPageNav", ( "Navigation: " + nav ).c_str() );
	if ( !from.empty() && Pad_NetThere( from ) && l.combat >= 0 ) {
		padLevels_t	was = Pad_NetLevels( from );
		std::string	parts;

		if ( was.rating >= 0 && l.rating >= 0 ) {			// (its rating and points where both have them, else levels)
			if ( was.rating != l.rating ) {
				parts += va( "Combat %i -> %i", was.rating, l.rating );
			}
		} else if ( was.combat >= 0 && was.combat != l.combat ) {
			parts += va( "Combat level %i -> %i", was.combat, l.combat );
		}
		if ( was.hasPoints && l.hasPoints && was.nav >= 0 && l.nav >= 0 ) {
			if ( was.points != l.points ) {
				parts += ( parts.empty() ? "" : ", " ) + std::string( va( "Navigation %i -> %i", was.points, l.points ) );
			}
		} else if ( was.nav >= 0 && l.nav >= 0 && was.nav != l.nav ) {
			parts += ( parts.empty() ? "" : ", " ) + std::string( va( "Navigation level %i -> %i", was.nav, l.nav ) );
		}
		if ( !parts.empty() ) {
			change = va( "Its %s (%s) changed them: %s.", kind.c_str(), Pad_ShortDate( net ).c_str(), parts.c_str() );
		} else if ( was.combat >= 0 ) {
			change = va( "Its %s (%s) kept them as they were.", kind.c_str(), Pad_ShortDate( net ).c_str() );
		}
	}
	Train_Set( "ui_ai_padawanPageLevelsWhy", change.c_str() );
	// (-1 fell, 1 rose, 0 neither: the line's colour)
	{
		padLevels_t	was = Pad_NetLevels( from );
		bool		fell = was.rating >= 0 && l.rating >= 0 ? l.rating < was.rating : l.combat < was.combat;

		fell = fell || ( was.hasPoints && l.hasPoints ? l.points < was.points : l.nav >= 0 && l.nav < was.nav );
		Train_Set( "ui_ai_padawanPageLevelsDir", change.find( "->" ) == std::string::npos ? "0" : fell ? "-1" : "1" );
	}
}

// a network against the one in use, as the mouse is over it in the page's network list (ui_dropHover, ui_shared.c
// "Dropdown lists": "<the list's cvar> <its value>"): a row a number, the one in use's, this one's and whether this
// one's is better (higher is better but for deaths, falls and the time to a place)
#define NET_LIST		32			// networks the page's list offers (ui_ai_padawanNet<n>)

static void Pad_CmpTable( void ) {
	static std::string	shown;
	const char			*hover = Cvar_VariableString( "ui_dropHover" );
	std::string			want, net = Cvar_VariableString( "ui_ai_padawanCmpNet" ), other;
	std::vector<std::string> rows;
	int					i;

	if ( !Q_stricmpn( hover, "ui_ai_padawanNetPick ", 21 ) && ( i = atoi( hover + 21 ) ) >= 0 && i < NET_LIST ) {
		other = Info_ValueForKey( Cvar_VariableString( va( "ui_ai_padawanNet%i", i ) ), "n" );
	}
	want = other.empty() ? "" : other + "|" + net;
	if ( want == shown ) {
		return;
	}
	shown = want;
	Train_Set( "ui_ai_padawanCmpShow", other.empty() ? "0" : "1" );
	if ( other.empty() ) {
		Pad_Table( "ui_ai_padawanCmp", "", rows );
		return;
	}
	padLevels_t	a = Pad_NetLevels( net ), b = Pad_NetLevels( other );
	auto row = [&rows]( const char *label, double now, double then, int decimals, bool higher ) {
		rows.push_back( va( "%s|%s|%s%s", label, Pad_Num( then, decimals ).c_str(), Pad_Num( now, decimals ).c_str(),
			now < -0.5 || then < -0.5 ? "" : Pad_Dir( now, then, higher ) ) );
	};
	row( "Combat level", b.combat, a.combat, 0, true );
	row( "Navigation level", b.nav, a.nav, 0, true );
	row( "Kills a game", b.kills, a.kills, 2, true );
	row( "Deaths a game", b.deaths, a.deaths, 2, false );
	row( "Damage a minute", b.dealt, a.dealt, 0, true );
	row( "Places a minute", b.places, a.places, 2, true );
	row( "Falls an hour", b.falls, a.falls, 0, false );
	Pad_Table( "ui_ai_padawanCmp", other == net ? "The one in use@0|In use@44|This@44"
		: va( "%s@0|In use@44|This@44", Pad_ShortDate( other ).c_str() ), rows );
}

static int Pad_SpawnRule( int *perPlayer );
static bool Pad_InGame( const std::string &id );
static std::string Pad_SpawnedText( const std::string &id, int rule, bool in );
static std::string Pad_LeagueText( const std::string &id, int *bonsai );

#define PAGE_HISTORY	6			// networks a padawan's page lists
#define PAGE_PROGRESS	4			// lines of progress

// the padawan's page (ui/jk2mv/model/ai_padawan_page.txt), for the one shown (ui_ai_padawanPageId): ui_ai_padawanPageName,
// ...Who (the person it copies), ...Net (its network), ...State and ...Run (idle, wait, run, or ask while the download
// question is asked: which buttons and parts show),
// ...Prog<i> (while it runs), ...Hist<i> with ...HistRow<i> and ...HistUse<i> (1: USE shows), ...HistNet<i> (the name)
static void Pad_ShowPage( std::map<std::string, std::string> &v, qboolean full ) {
	static const char	*runs[4] = { "idle", "wait", "run", "idle" };	// (3: its last run failed: idle again)
	std::string			id = Cvar_VariableString( "ui_ai_padawanPageId" ), net;
	int					n = id.empty() ? -1 : Pad_Find( id.c_str() ), run, i;
	std::string			prog[PAGE_PROGRESS];

	if ( n < 0 ) {
		Train_Set( "ui_ai_padawanPageRun", "none" );
		return;
	}
	net = Pad_Value( n, "net" );
	Train_Set( "ui_ai_padawanPageName", Pad_Value( n, "n" ).c_str() );
	Train_Set( "ui_ai_padawanPageState", Pad_State( id, v, Train_QueueLines(), &run ).c_str() );
	// (ask: the download question shows there; retired: it is retired from the registry, and neither trains nor practises)
	Train_Set( "ui_ai_padawanPageRun", tr.asking ? "ask" : ( run == 0 || run == 3 ) && Pad_Value( n, "pst" ) == "r" ? "retired" : runs[run] );
	// its run as it goes, a table (and none while it is not running, or being tested)
	if ( run == 2 && v["state"] != "grading" ) {
		Pad_LiveTable( v["kind"] );
	} else {
		Pad_Table( "ui_ai_padawanLive", "", std::vector<std::string>() );
	}
	// its league and whether it is in the player's game (its card's lines too)
	{
		int	perPlayer, bonsai = 0, rule = Pad_SpawnRule( &perPlayer );

		Train_Set( "ui_ai_padawanPageLeague", ( "League: " + Pad_LeagueText( id, &bonsai ) ).c_str() );
		Train_Set( "ui_ai_padawanPageSpawned", ( "Spawned: " + Pad_SpawnedText( id, rule, Pad_InGame( id ) ) ).c_str() );
	}
	if ( run == 2 ) {
		int el = atoi( v["elapsed"].c_str() ) / 60, mins = (int)atof( v["minutes"].c_str() );

		// the map its games are on now, and the maps they are picked from, the ones now in yellow (status.txt's map
		// and rotation, trainer/practice.py)
		auto Pad_MapLine = []( std::map<std::string, std::string> &st, const char *more ) -> std::string {
			std::string now = st["map"], line, rot = st["rotation"];
			std::vector<std::string> on;
			size_t at = 0;

			while ( at <= now.size() && !now.empty() ) {
				size_t comma = now.find( ',', at );
				std::string m = now.substr( at, comma == std::string::npos ? std::string::npos : comma - at );

				while ( !m.empty() && m[0] == ' ' ) m.erase( 0, 1 );
				if ( !m.empty() ) on.push_back( m );
				if ( comma == std::string::npos ) break;
				at = comma + 1;
			}
			line = "Map now: " + ( now.empty() ? std::string( "starting" ) : now ) + ".";
			if ( !rot.empty() ) {
				std::string shown;

				at = 0;
				while ( at <= rot.size() ) {
					size_t comma = rot.find( ',', at );
					std::string m = rot.substr( at, comma == std::string::npos ? std::string::npos : comma - at );

					while ( !m.empty() && m[0] == ' ' ) m.erase( 0, 1 );
					if ( !m.empty() ) {
						bool isNow = std::find( on.begin(), on.end(), m ) != on.end();

						shown += ( shown.empty() ? "" : ", " ) + ( isNow ? "^3" + m + "^7" : m );
					}
					if ( comma == std::string::npos ) break;
					at = comma + 1;
				}
				line += " Rotation: " + shown + ".";
			}
			return line + more;
		};

		if ( v["state"] == "grading" ) {
			prog[0] = va( "Its %s is done and its new network written.", Run_Word( Run_Of( v["kind"] ) ) );
			prog[1] = va( "Testing its levels on each map of its run: duels with a stock bot at each skill, then drills%s.",
				v["grading"].empty() ? "" : va( ", game %s", v["grading"].c_str() ) );
			prog[2] = "Lightsabers only; Force Jump, Saber Attack and Saber Defend at their highest.";
		} else if ( v["kind"] == "navigation" ) {
			prog[0] = va( "Navigation training for %i of %i minutes: %i round%s of games and drills played.", el, mins,
				atoi( v["rounds"].c_str() ), atoi( v["rounds"].c_str() ) == 1 ? "" : "s" );
			prog[1] = Pad_MapLine( v, "" );
			if ( !v["score"].empty() ) {
				prog[2] = va( "Score (places reached less stuck and dying, a minute): %s now, %s at the start%s%s.", v["score"].c_str(),
					v["first"].empty() ? "-" : v["first"].c_str(), v["best"].empty() ? "" : "; the best so far: ", v["best"].c_str() );
			}
			if ( !v["versus"].empty() ) {
				prog[3] = v["versus"] + ".";
			}
		} else if ( v["kind"] == "practice" ) {
			prog[0] = va( "Combat training for %i of %i minutes: %i round%s of games played.", el, mins, atoi( v["rounds"].c_str() ),
				atoi( v["rounds"].c_str() ) == 1 ? "" : "s" );
			prog[1] = Pad_MapLine( v, v["skill"].empty() ? "" : va( " Stock bots' skill: %s.", v["skill"].c_str() ) );
			if ( !v["score"].empty() ) {
				prog[2] = va( "Score (kills less deaths a minute): %s now, %s at the start%s%s.", v["score"].c_str(),
					v["first"].empty() ? "-" : v["first"].c_str(), v["best"].empty() ? "" : "; the best so far: ", v["best"].c_str() );
			}
			if ( !v["versus"].empty() ) {
				prog[3] = "Against each: " + Pad_Named( v["versus"] ) + ".";
			}
		} else {
			int right = v["right"].empty() ? -1 : (int)( atof( v["right"].c_str() ) * 100 + 0.5f );

			prog[0] = va( "Reflecting for %i of %i minutes on what was recorded of you.", el, mins );
			if ( right >= 0 ) {
				prog[1] = va( "It does what you did %i%% of the time.", right );
			}
		}
	}
	for ( i = 0; i < PAGE_PROGRESS; i++ ) {
		Train_Set( va( "ui_ai_padawanPageProg%i", i ), prog[i].c_str() );
	}
	if ( !full ) {
		return;
	}
	// what changes only now and then: who it copies, its network and their history (files looked at)
	Train_Set( "ui_ai_padawanPageWho", ( "It copies " + CL_AIPadawanPlay_Person() + "." + Pad_NetParts( net ) ).c_str() );
	Train_Set( "ui_ai_padawanReflectKeeps", Pad_ReflectKeeps( net ).c_str() );
	Pad_PastTables( n );
	Pad_ShowLevels( id, net );
	Train_Set( "ui_ai_padawanPageTeach", Pad_TeachWords( n ).c_str() );
	Train_Set( "ui_ai_padawanPagePublic", CL_AIPadawanRegistry_Words( id.c_str(), qfalse ) );
	Train_Set( "ui_ai_padawanPageBonsai", CL_AIPadawanRegistry_Bonsai( id.c_str() ) );
	{
		int grade = Pad_NetThere( net ) ? Pad_NetGrade( net ) : -1;

		Train_Set( "ui_ai_padawanPageGrade", grade > 0 ? va( "Self-Reported Grade: %s (%i of 5)", Pad_GradeName( grade ), grade )
			: grade == 0 ? "Self-Reported Grade: none yet; it beat no stock bot in its test."
			: "Self-Reported Grade: not tested yet; its next run tests it." );
	}
	if ( !Pad_NetThere( net ) ) {
		Train_Set( "ui_ai_padawanPageNet", "Its network: none of its own yet; it plays with the network in use." );
	} else {
		std::string kind = Pad_NetKind( net );

		// (6 Dec 2026, 23:19, a copy of the base network / made by practice)
		Train_Set( "ui_ai_padawanPageNet", va( "Its network: %s%s%s.", Pad_NetDate( net ).c_str(), kind.empty() ? ""
			: !Q_stricmpn( kind.c_str(), "a copy", 6 ) ? ", " : ", made by ", kind.c_str() ) );
	}
	std::vector<std::string> history = Pad_Networks( va( "pad_%s_", id.c_str() ) );

	for ( i = 0; i < PAGE_HISTORY; i++ ) {
		bool			there = run != 2 && !tr.asking && i < (int)history.size();	// (its progress or the question shows there)
		bool			inUse = there && !Q_stricmp( history[i].c_str(), net.c_str() );
		std::string		kind = there ? Pad_NetKind( history[i] ) : "";

		Train_Set( va( "ui_ai_padawanHist%i", i ), there ? va( "%s%s%s%s", Pad_NetDate( history[i] ).c_str(), kind.empty() ? "" : ", ",
			kind.c_str(), inUse ? "  (in use)" : "" ) : "" );
		Train_Set( va( "ui_ai_padawanHistRow%i", i ), there ? "1" : "0" );
		Train_Set( va( "ui_ai_padawanHistUse%i", i ), there && !inUse ? "1" : "0" );
		Train_Set( va( "ui_ai_padawanHistNet%i", i ), there ? history[i].c_str() : "" );
	}
	Train_Set( "ui_ai_padawanHistMore", run != 2 && (int)history.size() > PAGE_HISTORY ? va( "and %i older", (int)history.size() - PAGE_HISTORY ) : "" );

	// its networks as a list to choose from (the page's netPick, a dropdown list: dropCvars "ui_ai_padawanNet"), the
	// newest first, each with its levels; the one in use chosen. Choosing another puts it in use (ai_padawan_own page usepick)
	int pick = -1;

	for ( i = 0; i < NET_LIST; i++ ) {
		std::string line;

		if ( i < (int)history.size() ) {
			padLevels_t	l = Pad_NetLevels( history[i] );
			std::string	kind = Pad_NetKind( history[i] );

			if ( !Q_stricmp( history[i].c_str(), net.c_str() ) ) {
				pick = i;
			}
			if ( !Q_stricmpn( kind.c_str(), "a copy", 6 ) ) {
				kind = "copy";
			} else if ( kind.size() > 9 && !Q_stricmp( kind.c_str() + kind.size() - 9, " training" ) ) {
				kind.resize( kind.size() - 9 );
			}
			std::string	levels = l.combat < 0 ? std::string( ", not tested" )
				: std::string( ", C" ) + std::to_string( l.combat ) + " N" + ( l.nav < 0 ? std::string( "-" ) : std::to_string( l.nav ) );

			line = va( "\\n\\%s\\l\\%s, %s%s", history[i].c_str(), Pad_ShortDate( history[i] ).c_str(), kind.c_str(), levels.c_str() );
		}
		Train_Set( va( "ui_ai_padawanNet%i", i ), line.c_str() );
	}
	Train_Set( "ui_ai_padawanNetPick", va( "%i", pick ) );
	Train_Set( "ui_ai_padawanCmpNet", net.c_str() );
	Train_Set( "ui_ai_padawanNetCount", va( "%i", (int)history.size() ) );
	Pad_CmpTable();
}

// whether the game the player is in takes their AI Padawans: a server of this game whose g_ai_padawans (in its
// serverinfo since 0.8.2; an older one has the default, 1) lets every player (2) or the one whose computer runs it (1)
// the server's g_ai_padawans where it takes this player's AI Padawans (3: only their own public ones, by a pass from
// the registry: the project's free-for-all server), 0 where it takes none; perPlayer: how many of one player's at once
static int Pad_SpawnRule( int *perPlayer ) {
	*perPlayer = 4;
	if ( cls.state != CA_ACTIVE ) {
		return 0;
	}
	const char	*info = cl.gameState.stringData + cl.gameState.stringOffsets[CS_SERVERINFO];

	if ( !Info_ValueForKey( info, "jk2bonsai" )[0] ) {
		return 0;
	}
	const char	*rule = Info_ValueForKey( info, "g_ai_padawans" );
	const char	*most = Info_ValueForKey( info, "g_ai_padawansPerPlayer" );
	int			r = rule[0] ? atoi( rule ) : 1;

	*perPlayer = most[0] ? atoi( most ) : 4;
	return r >= 2 || ( r == 1 && com_sv_running->integer && clc.serverAddress.type == NA_LOOPBACK ) ? r : 0;
}

// how many of the player's AI Padawans are in the game they are in
static int Pad_InGameCount( void ) {
	int count = 0;

	for ( int i = 0; cls.state == CA_ACTIVE && i < MAX_CLIENTS; i++ ) {
		const char	*cs = cl.gameState.stringData + cl.gameState.stringOffsets[CS_PLAYERS + i];

		if ( cs[0] && Info_ValueForKey( cs, "apd" )[0] && atoi( Info_ValueForKey( cs, "apo" ) ) == clc.clientNum ) {
			count++;
		}
	}
	return count;
}

// whether one of the player's AI Padawans is in the game they are in (a bot's configstring names its padawan's id and
// its owner's client number, apd and apo: game/g_client.c)
static bool Pad_InGame( const std::string &id ) {
	if ( cls.state != CA_ACTIVE ) {
		return false;
	}
	for ( int i = 0; i < MAX_CLIENTS; i++ ) {
		const char	*cs = cl.gameState.stringData + cl.gameState.stringOffsets[CS_PLAYERS + i];

		if ( cs[0] && !Q_stricmp( Info_ValueForKey( cs, "apd" ), id.c_str() ) && atoi( Info_ValueForKey( cs, "apo" ) ) == clc.clientNum ) {
			return true;
		}
	}
	return false;
}

// The spawns asked for (the Overview's spawn icon: ai_padawan_own <id> spawning) and what came of them: a padawan's
// Spawned line says "Spawning..." from the click until it is in the game, or why the server would not take it
// (aip_refused, game/g_ai_padawan.c), or that nothing came of it in a minute.
#define SPAWN_WAIT_MSEC		60000
#define SPAWN_SAID_MSEC		20000

struct padSpawn_t {
	int			since;
	std::string	why;			// the server's refusal, "" none (yet)
};
static std::map<std::string, padSpawn_t>	padSpawns;

void CL_AIPadawanTrain_Refused( const char *id, const char *why ) {
	char clean[256];

	Q_strncpyz( clean, why, sizeof( clean ) );
	Q_CleanStr( clean, qfalse );
	padSpawns[id] = { cls.realtime, clean[0] ? clean : "the server would not take it" };
}

// a padawan's Spawned line: in the game the player is in, on its way, refused, or not in it
static std::string Pad_SpawnedText( const std::string &id, int rule, bool in ) {
	auto	it = padSpawns.find( id );

	if ( in ) {
		if ( it != padSpawns.end() ) {
			padSpawns.erase( it );
		}
		return "In your game";
	}
	if ( it != padSpawns.end() ) {
		int	age = cls.realtime - it->second.since;

		if ( !it->second.why.empty() && age >= 0 && age < SPAWN_SAID_MSEC ) {
			return "Can't join: " + it->second.why;
		}
		if ( it->second.why.empty() && age >= 0 && age < SPAWN_WAIT_MSEC && cls.state == CA_ACTIVE ) {
			return "Spawning...";
		}
		if ( it->second.why.empty() && age >= 0 && age < SPAWN_WAIT_MSEC + SPAWN_SAID_MSEC && cls.state == CA_ACTIVE ) {
			return "Didn't join: the server did not answer";
		}
		padSpawns.erase( it );
	}
	if ( cls.state != CA_ACTIVE ) {
		return "Not spawned: you are not in a game";
	}
	return rule ? "Not in your game" : "Not spawned: this server takes no AI Padawans";
}

// a padawan's League line: the AI Padawan duel server's league, once it is public
static std::string Pad_LeagueText( const std::string &id, int *bonsai ) {
	std::string	duel = CL_AIPadawanRegistry_Duel( id.c_str(), bonsai );

	return duel.empty() ? "Private: not in the league (SHARE, on its card)" : duel == "Public" ? "Public: waiting for duels" : duel;
}

static void Pad_ShowStates( std::map<std::string, std::string> &v ) {
	std::vector<std::string>	lines = Train_QueueLines();
	bool						ended = false;		// (the list ends at the first empty line, as ui_ai_padawans.c reads it)
	int							perPlayer;
	int							rule = Pad_SpawnRule( &perPlayer );
	bool						canSpawn = rule != 0 && Pad_InGameCount() < perPlayer;

	for ( int n = 0; n < PAD_MAX; n++ ) {
		std::string	id, text;

		ended = ended || !Pad_Line( n )[0];
		id = ended ? "" : Pad_Value( n, "id" );
		if ( id.empty() ) {
			Train_Set( va( "ui_ai_padawanRun%i", n ), "" );
			Train_Set( va( "ui_ai_padawanRowTrain%i", n ), "" );
			Train_Set( va( "ui_ai_padawanRowLeague%i", n ), "" );
			Train_Set( va( "ui_ai_padawanRowSpawned%i", n ), "" );
			Train_Set( va( "ui_ai_padawanRowName%i", n ), "" );
			Train_Set( va( "ui_ai_padawanRow%i", n ), "0" );
			Train_Set( va( "ui_ai_padawanRowBusy%i", n ), "0" );
			Train_Set( va( "ui_ai_padawanRowPublic%i", n ), "0" );
			Train_Set( va( "ui_ai_padawanRowBonsai%i", n ), "0" );
			Train_Set( va( "ui_ai_padawanRowSpawn%i", n ), "" );		// (no row: neither icon, lit or greyed)
			Train_Set( va( "ui_ai_padawanRowRemove%i", n ), "" );
			continue;
		}
		Train_Set( va( "ui_ai_padawanRow%i", n ), "1" );
		int run;

		Train_Set( va( "ui_ai_padawanRowName%i", n ), Pad_Value( n, "n" ).c_str() );
		text = Pad_State( id, v, lines, &run );
		if ( run == 3 ) {		// (its page says why)
			text = va( "Its last %s failed: see its page", Run_Word( Run_Of( v["kind"] ) ) );
		}
		// its training, then its duelling once it is public (its Bonsai Grade is the icon beside its name); a padawan
		// that is not public: its Self-Reported Grade, once its network was tested
		int			bonsai = 0;
		std::string	duel = CL_AIPadawanRegistry_Duel( id.c_str(), &bonsai );

		if ( !duel.empty() ) {
			text += " - " + duel;
		} else if ( run == 0 ) {
			std::string	net = Pad_Value( n, "net" );
			int			grade = Pad_NetThere( net ) ? Pad_NetGrade( net ) : -1;

			padLevels_t	l = Pad_NetThere( net ) ? Pad_NetLevels( net ) : padLevels_t();

			if ( l.rating >= 0 ) {						// (its combat rating and tier: "Combat 1340 Jedi")
				text += va( " - Combat %i%s%s", l.rating, grade > 0 ? " " : "", grade > 0 ? Pad_GradeName( grade ) : "" );
			} else if ( grade > 0 ) {
				text += va( " - Grade: %s", Pad_GradeName( grade ) );
			} else if ( grade == 0 ) {
				text += " - Grade: none yet";
			}
		}
		Train_Set( va( "ui_ai_padawanRun%i", n ), text.c_str() );
		Train_Set( va( "ui_ai_padawanRowBusy%i", n ), run == 1 || run == 2 ? "1" : run == 3 ? "2" : "0" );
		Train_Set( va( "ui_ai_padawanRowPublic%i", n ), CL_AIPadawanRegistry_Words( id.c_str(), qtrue )[0] ? "1" : "0" );
		Train_Set( va( "ui_ai_padawanRowBonsai%i", n ), va( "%i", bonsai ) );
		// the icons: into the game the player is in (lit where its server takes it and it is not in yet), out of it
		// (lit while it is in)
		bool	in = Pad_InGame( id );

		// (on the project's free-for-all server, g_ai_padawans 3: only a public one, by a pass from the registry)
		bool	ok = canSpawn && !in && ( rule != 3 || CL_AIPadawanRegistry_Words( id.c_str(), qtrue )[0] );

		Train_Set( va( "ui_ai_padawanRowSpawn%i", n ), ok ? "1" : "0" );
		Train_Set( va( "ui_ai_padawanRowRemove%i", n ), in ? "1" : "0" );
		// the three lines of its card: its training, its league, whether it is in the player's game
		std::string	training = Pad_State( id, v, lines, &run );

		Train_Set( va( "ui_ai_padawanRowTrain%i", n ), ( run == 3 ? std::string( "Last run failed: see its page" ) : training ).c_str() );
		Train_Set( va( "ui_ai_padawanRowLeague%i", n ), Pad_LeagueText( id, &bonsai ).c_str() );
		Train_Set( va( "ui_ai_padawanRowSpawned%i", n ), Pad_SpawnedText( id, rule, in ).c_str() );
	}
}

// ai_padawan_own <id> [new [network] | history | use <network>]: a padawan's own networks;
// ai_padawan_own <id> teacher <who:share,... | none>: its teachers (who: another padawan's id; share: percent);
// teachers: the options' Teacher list for it; teach: what those rows say now is its teacher
static void Pad_Own( void ) {
	const char	*id = Cmd_Argv( 1 ), *what = Cmd_Argv( 2 );
	int			n = Pad_Find( id );
	std::string	net;

	if ( !Q_stricmp( id, "starts" ) ) {
		Pad_ShowStarts();			// (ADD's Starts From list)
		return;
	}
	if ( n >= 0 && !Q_stricmp( what, "spawning" ) ) {
		// the Overview's spawn icon was clicked: its card says so in the same frame
		padSpawns[Pad_Value( n, "id" )] = { cls.realtime, "" };
		Cvar_Set( va( "ui_ai_padawanRowSpawned%i", n ), "Spawning..." );
		if ( !Q_stricmp( Cvar_VariableString( "ui_ai_padawanPageId" ), Pad_Value( n, "id" ).c_str() ) ) {
			Cvar_Set( "ui_ai_padawanPageSpawned", "Spawned: Spawning..." );
		}
		return;
	}
	if ( !Q_stricmp( id, "page" ) && !Q_stricmp( what, "usepick" ) ) {
		// the page's network list: the one chosen
		int			pick = Cvar_VariableIntegerValue( "ui_ai_padawanNetPick" );
		std::string	name = pick >= 0 && pick < NET_LIST ? Info_ValueForKey( Cvar_VariableString( va( "ui_ai_padawanNet%i", pick ) ), "n" ) : "";

		if ( !name.empty() && Q_stricmp( name.c_str(), Cvar_VariableString( "ui_ai_padawanCmpNet" ) ) ) {
			Cbuf_ExecuteText( EXEC_NOW, va( "ai_padawan_own %s use %s\n", Cvar_VariableString( "ui_ai_padawanPageId" ), name.c_str() ) );
		}
		return;
	}
	if ( !Q_stricmp( id, "page" ) && !Q_stricmp( what, "use" ) ) {
		// USE on the page: the network of its history's row
		std::string name = Cvar_VariableString( va( "ui_ai_padawanHistNet%i", Com_Clampi( 0, PAGE_HISTORY - 1, atoi( Cmd_Argv( 3 ) ) ) ) );

		if ( !name.empty() ) {
			Cbuf_ExecuteText( EXEC_NOW, va( "ai_padawan_own %s use %s\n", Cvar_VariableString( "ui_ai_padawanPageId" ), name.c_str() ) );
		}
		return;
	}
	if ( n < 0 ) {
		Com_Printf( "ai_padawan_own <padawan's id> [new [network] | history | use <network> | teacher <id:share,...|none> | page | delete], ai_padawan_own page use "
			"<row>: no AI Padawan has the id \"%s\"\n", id );
		return;
	}
	net = Pad_Value( n, "net" );
	if ( !Q_stricmp( what, "page" ) ) {
		std::map<std::string, std::string> v = Train_ReadStatus();

		Cvar_Set( "ui_ai_padawanPageId", id );
		Pad_ShowPage( v, qtrue );
		tr.pageNext = cls.realtime + 1000;
		return;
	}
	if ( !Q_stricmp( what, "teachers" ) ) {
		Pad_ShowTeachers( n );
		return;
	}
	if ( !Q_stricmp( what, "teach" ) ) {
		Pad_TakeTeacher( n );
		return;
	}
	if ( !Q_stricmp( what, "teacher" ) ) {
		std::string list;

		for ( const padTeacher_t &t : Pad_ReadTeachers( Q_stricmp( Cmd_Argv( 3 ), "none" ) ? Cmd_Argv( 3 ) : "" ) ) {
			if ( ( Pad_Find( t.who.c_str() ) < 0 && !Pad_PublicOne( t.who, NULL, NULL, NULL, NULL ) ) || !Q_stricmp( t.who.c_str(), id ) ) {
				Com_Printf( "AI Padawans: %s is not another AI Padawan's id (a downloaded public one's: pub<its id>): left out\n", t.who.c_str() );
				continue;
			}
			list += va( "%s%s:%i", list.empty() ? "" : ",", t.who.c_str(), t.share );
		}
		Pad_SetValue( n, "t", list.c_str() );
		tr.teachFor.clear();					// (the options' rows are filled anew before they count again)
		Com_Printf( "AI Padawans: %s\n", list.empty() ? "it has no teacher: it learns from its person alone"
			: ( Pad_TeachWords( n ) + ", from its next reflection or combat training" ).c_str() );
		return;
	}
	if ( !Q_stricmp( what, "delete" ) ) {
		// the padawan and its networks (to the Recycle Bin); a run of it is stopped or taken out first
		std::vector<std::string>	nets = Pad_Networks( va( "pad_%s_", id ) );
		std::string					name = Pad_Value( n, "n" );
		int							gone = 0, count;
		char						clean[64];

		if ( tr.running && !Q_stricmp( tr.runPadawan.c_str(), id ) ) {
			Com_Printf( "AI Padawans: it trains now: STOP it first (ai_padawan_train stop %s)\n", id );
			return;
		}
		Cbuf_ExecuteText( EXEC_NOW, va( "ai_padawan_train takeout %s\n", id ) );
		for ( const std::string &h : nets ) {
			gone += CL_AIPadawanNets_Remove( h ) ? 1 : 0;
		}
		for ( count = 0; count < PAD_MAX && Pad_Line( count )[0]; count++ ) {
		}
		for ( int k = n; k < count - 1; k++ ) {
			Cvar_Set( va( "ui_ai_padawan%i", k ), Pad_Line( k + 1 ) );
		}
		Cvar_Set( va( "ui_ai_padawan%i", count - 1 ), "" );
		if ( (int)Cvar_VariableValue( "ui_ai_padawan" ) >= count - 1 ) {
			Cvar_Set( "ui_ai_padawan", va( "%i", count > 1 ? count - 2 : 0 ) );
		}
		Cvar_Set( "ui_ai_padawanPageId", "" );
		Q_strncpyz( clean, name.c_str(), sizeof( clean ) );
		Q_CleanStr( clean, qfalse );
		Com_Printf( "AI Padawans: %s is deleted; %i network%s went to the Recycle Bin\n", clean, gone, gone == 1 ? "" : "s" );
		return;
	}
	if ( !Q_stricmp( what, "new" ) ) {
		std::string made = Pad_NewNetwork( n, Cmd_Argv( 3 ) );

		Com_Printf( made.empty() ? "AI Padawans: no network to start it from yet: it plays with the network in use until it reflects\n"
			: "AI Padawans: its own network is %s\n", made.c_str() );
	} else if ( !Q_stricmp( what, "use" ) ) {
		if ( !Pad_NetThere( Cmd_Argv( 3 ) ) ) {
			Com_Printf( "AI Padawans: there is no network %s\n", Cmd_Argv( 3 ) );
			return;
		}
		Pad_SetValue( n, "net", Cmd_Argv( 3 ) );
		Com_Printf( "AI Padawans: it plays %s from its next game\n", Cmd_Argv( 3 ) );
	} else {
		std::vector<std::string> history = Pad_Networks( va( "pad_%s_", Pad_Value( n, "id" ).c_str() ) );

		Com_Printf( "%s: copies %s, plays %s\n", Pad_Value( n, "n" ).c_str(), Pad_Who( n ).c_str(), net.empty() ? "the network in use" : net.c_str() );
		if ( !Pad_Teachers( n ).empty() ) {
			Com_Printf( "  %s\n", Pad_TeachWords( n ).c_str() );
		}
		for ( const std::string &h : history ) {
			Com_Printf( "  %s%s\n", h.c_str(), !Q_stricmp( h.c_str(), net.c_str() ) ? "  IN USE" : "" );
		}
	}
}

static void CL_AIPadawanOwn_f( void ) {
	std::map<std::string, std::string> v;

	Pad_Own();
	v = Train_ReadStatus();
	Pad_ShowStates( v );		// (the list's rows at once: a padawan made or deleted, a network used)
	tr.nextRead = 0;
}

// ---------------------------------------------------------------------------------------------

// a cvar of the menus, set only when it changes (each set is said in a developer's log)
static void Train_Set( const char *name, const char *value ) {
	if ( strcmp( Cvar_VariableString( name ), value ) ) {
		Cvar_Set( name, value );
	}
}

// what the Training part says about training, and which of its buttons show
static void Train_Show( std::map<std::string, std::string> &v ) {
	const std::string	&s = v["state"];
	const char			*mode = "train", *text;
	const int			kind = Run_Of( v["kind"] );
	qboolean			practice = (qboolean)( kind != RUN_REFLECT );		// (combat or navigation training: games, not copying)
	const char			*Run = kind == RUN_COMBAT ? "Combat training" : kind == RUN_NAVIGATE ? "Navigation training" : "Reflection";
	const char			*run = Run_Word( kind );
	int					right = v["right"].empty() ? -1 : (int)( atof( v["right"].c_str() ) * 100 + 0.5f );

#ifndef _WIN32
	Cvar_Set( "ui_ai_padawanTrainMode", "" );
	Cvar_Set( "ui_ai_padawanTrain", "Training from the game is on Windows; elsewhere run trainer/train.py." );
	return;
#else
	if ( tr.asking ) {
		long long cpu = Train_DownloadBytes( "cpu" ), cuda = Train_DownloadBytes( "cuda" );

		mode = tr.asking == 2 ? "asknv" : "ask";
		text = tr.asking == 2
			? va( "The trainer is downloaded once (Python, PyTorch): %s to train on the processor, or %s to train "
				"much faster on your NVIDIA graphics card.", Train_Size( cpu ), Train_Size( cuda ) )
			: va( "The trainer is downloaded once (Python, PyTorch, %s) and trains on the processor. Download it?", Train_Size( cpu ) );
	} else if ( tr.running && FS_AIPadawanSize( TRAIN_STOP ) >= 0 ) {
		// STOP was asked (here or on the icon): said at once, though the trainer ends a moment later (between batches)
		mode = "stopping";
		text = va( "Stopping the %s: your AI Padawans keep the network they have.", run );
	} else if ( tr.running && s == "downloading" ) {
		mode = "stop";
		text = va( "Getting the trainer: %s of %s.", Train_Size( _atoi64( v["done"].c_str() ) ), Train_Size( _atoi64( v["total"].c_str() ) ) );
	} else if ( tr.running && practice && ( s == "training" || s == "paused" ) ) {
		int el = atoi( v["elapsed"].c_str() ), rounds = atoi( v["rounds"].c_str() );

		mode = "stop";
		text = va( "%s%s: %i of %g minutes, %i round%s of games%s. STOP ends it, keeping the network you have.", Run,
			s == "paused" ? " (waiting while you play)" : "", el / 60, atof( v["minutes"].c_str() ), rounds, rounds == 1 ? "" : "s",
			v["skill"].empty() || kind == RUN_NAVIGATE ? "" : va( ", against stock bots of skill %s", v["skill"].c_str() ) );
	} else if ( tr.running && ( s == "training" || s == "paused" ) ) {
		int el = atoi( v["elapsed"].c_str() );

		mode = "stop";
		text = va( "Reflecting%s: %i of %g minutes%s. STOP ends it, keeping the network you have.", s == "paused" ? " (waiting while you play)" : "",
			el / 60, atof( v["minutes"].c_str() ), right >= 0 ? va( ", %i%% of its choices right", right ) : "" );
	} else if ( tr.running && s == "writing" ) {
		mode = "stop";
		text = va( "%s: writing the new network.", Run );
	} else if ( tr.running && s == "grading" ) {
		mode = "stop";
		text = va( "%s is done: testing the new network against the stock bots for its grade%s.", Run,
			v["grading"].empty() ? "" : va( " (game %s)", v["grading"].c_str() ) );
	} else if ( tr.running ) {
		mode = "stop";
		text = va( "%s is starting.", Run );
	} else if ( Train_Going( s ) ) {
		text = va( "The last %s ended without finishing (the trainer was closed). %s starts again.", run,
			kind == RUN_COMBAT ? "COMBAT TRAINING" : kind == RUN_NAVIGATE ? "NAVIGATION TRAINING" : "REFLECTION" );
	} else if ( s == "done" && !v["out"].empty() && !Q_stricmpn( v["out"].c_str(), "pad_", 4 ) ) {
		// a padawan's run (its page, the queue): its own next network, which plays that padawan, not the base network
		std::string	net = v["out"].substr( 0, v["out"].rfind( '.' ) );
		std::string	who = Pad_Named( net );

		text = who == net ? va( "The last %s was of a padawan no longer there.", run )
			: va( "The last %s was %s's: it made its next network (%s)%s, which plays %s.", run, who.c_str(), Pad_NetDate( net ).c_str(),
				practice ? "" : right >= 0 ? va( " with %i%% of its choices right", right ) : "", who.c_str() );
	} else if ( s == "done" && !v["out"].empty() ) {
		std::string	net = v["out"].substr( 0, v["out"].rfind( '.' ) );
		qboolean	inUse = (qboolean)( !Q_stricmp( Cvar_VariableString( "sv_ai_padawanNet" ), net.c_str() ) );

		int			y, mo, d, h, mi;
		char		when[64];

		// (padawan_<date>_<time>, practice_<date>_<time>: the menus' font has no _, so the date in words)
		if ( sscanf( net.c_str(), "padawan_%4d%2d%2d_%2d%2d", &y, &mo, &d, &h, &mi ) == 5
			|| sscanf( net.c_str(), "practice_%4d%2d%2d_%2d%2d", &y, &mo, &d, &h, &mi ) == 5 ) {
			Com_sprintf( when, sizeof( when ), " (%04d-%02d-%02d %02d:%02d)", y, mo, d, h, mi );
		} else {
			Com_sprintf( when, sizeof( when ), " (%s)", net.c_str() );
		}
		text = va( "The last %s%s made a network%s: %s.", run, when,
			practice ? "" : right >= 0 ? va( " with %i%% of its choices right", right ) : "",
			inUse ? "it plays your AI Padawans" : "it plays them from the next map" );
	} else if ( s == "nothing" ) {
		text = va( "Nothing to %s yet: %s", practice ? "train" : "reflect on", v["message"].c_str() );
	} else if ( s == "failed" ) {
		text = va( "The last %s went wrong: %s", run, v["message"].empty() ? "see ai_padawan/training/train.log" : v["message"].c_str() );
	} else if ( s == "stopped" ) {
		text = va( "The last %s was stopped: your AI Padawans keep the network they had.", run );
	} else {
		int	copying = 0;

		for ( int n = 0; n < PAD_MAX && Pad_Line( n )[0]; n++ ) {
			copying += Pad_Value( n, "pst" ) != "r" && Pad_Who( n ) == "me";
		}
		text = cl_ai_padawanReflectPadawans->integer && copying
			? va( "REFLECT NOW builds the network new AI Padawans start from, from your recordings, then reflects your %i "
				"padawan%s that copy you: each keeps its combat and navigation training. Up to %g minutes each, in the background.",
				copying, copying == 1 ? "" : "s", Train_Minutes( qfalse ) )
			: va( "REFLECT NOW builds the network new AI Padawans start from, from your recordings, up to %g minutes in the "
				"background. It changes none of your padawans%s.", Train_Minutes( qfalse ),
				copying ? " (Then Reflect My AI Padawans below does)" : "" );
	}
	Train_Set( "ui_ai_padawanTrainMode", mode );
	Train_Set( "ui_ai_padawanTrain", text );
#endif
}

/*
==================
CL_AIPadawanTrain_Frame

Twice a second: the run's status for the Training part, the pause while playing, a new network to use,
and a run after a game.
==================
*/
void CL_AIPadawanTrain_Frame( void ) {
	Pad_CmpTable();
	if ( cls.realtime < tr.nextRead && cls.realtime >= tr.nextRead - 10000 ) {
		return;
	}
	tr.nextRead = cls.realtime + TRAIN_READ_MSEC;

	std::map<std::string, std::string> v = Train_ReadStatus();
	const std::string &s = v["state"];
#ifdef _WIN32
	tr.running = (qboolean)( Train_Going( s ) && Train_Alive( atoi( v["pid"].c_str() ) ) );
#else
	tr.running = qfalse;
#endif
	tr.runPadawan = tr.running ? v["padawan"] : "";

	// runs that ended (also while the game was closed): their networks
	Train_TakeFinished();

	// padawans from before they had networks of their own (0.5.x): the one they played with becomes their first
	if ( !tr.gaveOwn ) {
		tr.gaveOwn = qtrue;
		Pad_GiveOwn();
	}

	// runs waiting and no helper (it was closed, or a run was asked for as one ended): it is started again
	if ( !tr.running && !tr.asking && ( !tr.launched || cls.realtime - tr.launched > TRAIN_LAUNCH_MSEC ) && Train_Ready()
		&& !Train_QueueLines().empty() ) {
		Train_Launch();
	}

	// Pause Training While Playing: the file is there while a game is
	if ( tr.running && cl_ai_padawanTrainPause->integer && cls.state == CA_ACTIVE && !clc.demoplaying ) {
		if ( !tr.pauseWritten || cls.realtime - tr.pauseRenewed > TRAIN_PAUSE_MSEC ) {
			fileHandle_t f = FS_AIPadawanOpenWrite( TRAIN_PAUSE );

			if ( f ) {
				FS_Printf( f, "the game is being played\n" );
				FS_FCloseFile( f );
				tr.pauseWritten = qtrue;
				tr.pauseRenewed = cls.realtime;
			}
		}
	} else {
		Train_RemovePause();
	}

	// a new network for everyone: used from the next map (now, if no game is going); a padawan's run's is its
	// own (finished.txt). (The status is read too for a run of an older helper, which wrote no finished.txt.)
	if ( s == "done" && !v["out"].empty() && v["padawan"].empty() ) {
		std::string net = v["out"].substr( 0, v["out"].rfind( '.' ) );

		if ( Q_stricmp( net.c_str(), cl_ai_padawanTrainApplied->string ) ) {
			tr.pending = net;
			if ( tr.announced != net ) {
				tr.announced = net;
				Q_strncpyz( tr.shown, "AI Padawans: a new network is ready, it plays them from the next map", sizeof( tr.shown ) );
				tr.shownAt = cls.realtime;
				Com_Printf( "AI Padawans: training made the network %s; it plays them from the next map\n", net.c_str() );
			}
		}
	}
	if ( !tr.pending.empty() && cls.state != CA_ACTIVE ) {
		Cvar_Set( "sv_ai_padawanNet", tr.pending.c_str() );
		Cvar_Set( "cl_ai_padawanTrainApplied", tr.pending.c_str() );
		tr.pending.clear();
		CL_AIPadawanNets_Trained();		// (Prune After Each Training)
	}

	// Train After Each Game: once out of the game
	if ( tr.newPlay && cl_ai_padawanTrainAfterGame->integer && cls.state == CA_DISCONNECTED && !com_sv_running->integer
		&& !tr.running && Train_Ready() ) {
		Train_Start( qfalse );
	}
	Train_Show( v );
	Pad_ShowStates( v );
	if ( Cvar_VariableString( "ui_ai_padawanPageId" )[0] ) {
		qboolean full = (qboolean)( cls.realtime >= tr.pageNext || cls.realtime < tr.pageNext - 1000 );

		Pad_ShowPage( v, full );
		if ( full ) {
			tr.pageNext = cls.realtime + 1000;
		}
	}
}

/*
==================
CL_AIPadawanTrain_NewPlay

A game this computer's player played (on a server, or one it hosted) was recorded to its end.
==================
*/
void CL_AIPadawanTrain_NewPlay( void ) {
	tr.newPlay = qtrue;
}

/*
==================
CL_AIPadawanTrain_Draw

The new network, told on the screen for a few seconds in a game, as the music player's track.
==================
*/
void CL_AIPadawanTrain_Draw( void ) {
	vec4_t	colour = { 0.75f, 0.85f, 1.0f, 1.0f };
	float	scale = 0.7f * cls.glconfig.vidHeight / 480.0f;
	int		msec = cls.realtime - tr.shownAt, font, width;

	if ( !tr.shownAt || msec < 0 || msec > TRAIN_SHOW_MSEC ) {
		return;
	}
	if ( msec > TRAIN_SHOW_MSEC - TRAIN_SHOW_FADE ) {
		colour[3] = (float)( TRAIN_SHOW_MSEC - msec ) / TRAIN_SHOW_FADE;
	}
	font = re.RegisterFont( "ergoec" );
	width = re.Font_StrLenPixels( tr.shown, font, scale, cls.xadjust, cls.yadjust );
	re.Font_DrawString( ( cls.glconfig.vidWidth - width ) / 2, (int)( 48 * cls.glconfig.vidHeight / 480.0f ), tr.shown, colour,
		font | (int)0x80000000 /* STYLE_DROPSHADOW */, -1, scale, cls.xadjust, cls.yadjust );
}

static void CL_AIPadawanTrain_f( void ) {
	const char *arg = Cmd_Argv( 1 );

	tr.nextRead = 0;		// (the status read again at the next frame)
	if ( !Q_stricmp( arg, "stop" ) ) {
		fileHandle_t	f;
		const char		*id = Cmd_Argv( 2 );

		tr.asking = 0;
		if ( id[0] && Q_stricmp( tr.runPadawan.c_str(), id ) ) {		// a padawan's run that waits: taken out
			Cbuf_ExecuteText( EXEC_NOW, va( "ai_padawan_train takeout %s\n", id ) );
			return;
		}
		if ( !tr.running ) {
			Com_Printf( "AI Padawans: no training is going\n" );
			return;
		}
		f = FS_AIPadawanOpenWrite( TRAIN_STOP );
		if ( f ) {
			FS_Printf( f, "stopped in the game\n" );
			FS_FCloseFile( f );
		}
		Com_Printf( "AI Padawans: training stops; the network in use stays%s\n", Train_QueueLines().empty() ? "" : " (the next run waiting starts)" );
	} else if ( !Q_stricmp( arg, "takeout" ) ) {
		std::vector<std::string>	lines = Train_QueueLines(), kept;
		const char					*id = Cmd_Argv( 2 );

		for ( const std::string &l : lines ) {
			if ( Q_stricmp( Train_LinePadawan( l ).c_str(), id ) ) {
				kept.push_back( l );
			}
		}
		Train_WriteQueue( kept );
		Com_Printf( "AI Padawans: %i run%s taken out of the queue\n", (int)( lines.size() - kept.size() ), lines.size() - kept.size() == 1 ? "" : "s" );
	} else if ( !Q_stricmp( arg, "queue" ) ) {
		std::vector<std::string> lines = Train_QueueLines();

		Com_Printf( "%s: %s\n", FS_AIPadawanPath( TRAIN_QUEUE ), lines.empty() ? "nothing waits" : "" );
		for ( const std::string &l : lines ) {
			Com_Printf( "  %s\n", l.c_str() );
		}
	} else if ( !Q_stricmp( arg, "cancel" ) ) {
		tr.asking = 0;
		if ( !tr.running ) {
			Train_WriteQueue( std::vector<std::string>() );		// (no download: nothing can run)
		}
	} else if ( !Q_stricmp( arg, "status" ) ) {
		std::map<std::string, std::string> v = Train_ReadStatus();

		Com_Printf( "%s: %s\n", FS_AIPadawanPath( TRAIN_STATUS ), v.empty() ? "nothing (no training yet)" : "" );
		for ( auto &kv : v ) {
			Com_Printf( "  %s %s\n", kv.first.c_str(), kv.second.c_str() );
		}
		Com_Printf( "%s\n", Cvar_VariableString( "ui_ai_padawanTrain" ) );
	} else if ( !Q_stricmp( arg, "cpu" ) || !Q_stricmp( arg, "cuda" ) ) {
		tr.asking = 0;
		Cvar_Set( "cl_ai_padawanTrainGpu", Q_stricmp( arg, "cuda" ) ? "cpu" : "cuda" );
		if ( !tr.running ) {
			Train_Launch();			// (the runs asked for wait in the queue)
		}
	} else if ( !Q_stricmp( arg, "padawan" ) ) {
		int			n = Pad_Find( Cmd_Argv( 2 ) );
		const char	*what = Cmd_Argv( 3 );

		if ( n < 0 || ( Q_stricmp( what, "train" ) && Q_stricmp( what, "practice" ) && Q_stricmp( what, "navigate" ) ) ) {
			Com_Printf( "ai_padawan_train padawan <padawan's id> train|practice|navigate%s\n", n < 0 ? ": no AI Padawan has that id" : "" );
			return;
		}
		Pad_Run( n, !Q_stricmp( what, "practice" ) ? RUN_COMBAT : !Q_stricmp( what, "navigate" ) ? RUN_NAVIGATE : RUN_REFLECT );
	} else if ( !arg[0] || !Q_stricmp( arg, "start" ) ) {
		// REFLECT NOW (MY PLAY DATA): the base network new padawans start from, then, with Then Reflect My AI
		// Padawans, each padawan that copies you, from its own network (its combat and navigation training kept)
		if ( Train_Start( qfalse ) && cl_ai_padawanReflectPadawans->integer ) {
			for ( int n = 0; n < PAD_MAX && Pad_Line( n )[0]; n++ ) {
				if ( Pad_Value( n, "pst" ) != "r" && Pad_Who( n ) == "me" ) {
					Pad_Run( n, RUN_REFLECT );
				}
			}
		}
	} else if ( !Q_stricmp( arg, "practice" ) ) {
		Train_Start( qtrue );			// (the base network's COMBAT TRAINING: the console's only, since MY PLAY DATA)
	} else {
		Com_Printf( "ai_padawan_train [start | practice | padawan <id> train|practice|navigate | stop [<id>] | takeout <id> | queue | cpu | cuda | cancel | status]\n" );
		return;
	}
	CL_AIPadawanTrain_Frame();
}

void CL_AIPadawanTrain_Init( void ) {
	cl_ai_padawanTrainAfterGame = Cvar_Get( "cl_ai_padawanTrainAfterGame", "0", CVAR_ARCHIVE );
	cl_ai_padawanReflectPadawans = Cvar_Get( "cl_ai_padawanReflectPadawans", "0", CVAR_ARCHIVE );
	cl_ai_padawanTrainPause = Cvar_Get( "cl_ai_padawanTrainPause", "0", CVAR_ARCHIVE );
	cl_ai_padawanTrainMinutes = Cvar_Get( "cl_ai_padawanTrainMinutes", "10", CVAR_ARCHIVE );
	cl_ai_padawanPracticeMinutes = Cvar_Get( "cl_ai_padawanPracticeMinutes", "60", CVAR_ARCHIVE );
	cl_ai_padawanNavigateMinutes = Cvar_Get( "cl_ai_padawanNavigateMinutes", "60", CVAR_ARCHIVE );
	Cvar_Get( "cl_ai_padawanNavigateCustom", "90", CVAR_ARCHIVE );
	Cvar_Get( "cl_ai_padawanNavigateDrills", "30", CVAR_ARCHIVE );		// (percent of its games)
	Cvar_Get( "cl_ai_padawanTrainCustom", "45", CVAR_ARCHIVE );		// (Custom: ...Minutes -1)
	Cvar_Get( "cl_ai_padawanPracticeCustom", "90", CVAR_ARCHIVE );
	// a padawan's practice and training options (Pad_PracticeArgs, Pad_TrainArgs)
	Cvar_Get( "cl_ai_padawanPracticeMaps", "played", CVAR_ARCHIVE );
	Cvar_Get( "cl_ai_padawanPracticeMap", "ffa_bespin", CVAR_ARCHIVE );
	Cvar_Get( "cl_ai_padawanPracticeMapList", "", CVAR_ARCHIVE );
	Cvar_Get( "cl_ai_padawanPracticeStock", "2", CVAR_ARCHIVE );
	Cvar_Get( "cl_ai_padawanPracticeSkill", "0", CVAR_ARCHIVE );
	Cvar_Get( "cl_ai_padawanPracticeVsPadawans", "1", CVAR_ARCHIVE );
	Cvar_Get( "cl_ai_padawanPracticeVsOlder", "1", CVAR_ARCHIVE );
	Cvar_Get( "cl_ai_padawanPracticeVsNetworks", "1", CVAR_ARCHIVE );
	Cvar_Get( "cl_ai_padawanPracticeVsPublic", "1", CVAR_ARCHIVE );
	// each training's Force Rules (Pad_ForceArgs): 0 Host Game's, 1 the training's own (as our servers: Jump, Saber
	// Attack and Saber Defence fixed at 3, every other power off, sabers only), 2 the padawan's own Force powers
	for ( const char *kind : { "Combat", "Navigate" } ) {
		Cvar_Get( va( "cl_ai_padawan%sForce", kind ), "1", CVAR_ARCHIVE );
		Cvar_Get( va( "cl_ai_padawan%sForceDisable", kind ), "163837", CVAR_ARCHIVE );
		Cvar_Get( va( "cl_ai_padawan%sForceFixed", kind ), "030000000000000330", CVAR_ARCHIVE );
		Cvar_Get( va( "cl_ai_padawan%sSaberOnly", kind ), "1", CVAR_ARCHIVE );
	}
	Cvar_Get( "cl_ai_padawanTrainPatience", "3", CVAR_ARCHIVE );
	// (the options' Custom values: a choice of -1 takes these)
	Cvar_Get( "cl_ai_padawanTrainPatienceCustom", "15", CVAR_ARCHIVE );
	Cvar_Get( "cl_ai_padawanNavigateDrillsCustom", "40", CVAR_ARCHIVE );
	Cvar_Get( "cl_ai_padawanPracticeStockCustom", "8", CVAR_ARCHIVE );
	cl_ai_padawanTrainGpu = Cvar_Get( "cl_ai_padawanTrainGpu", "", CVAR_ARCHIVE );
	cl_ai_padawanTrainApplied = Cvar_Get( "cl_ai_padawanTrainApplied", "", CVAR_ARCHIVE );
	cl_ai_padawanTrainPython = Cvar_Get( "cl_ai_padawanTrainPython", "", CVAR_ARCHIVE );
	Cvar_Get( "ui_ai_padawanTrain", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanTrainMode", "", CVAR_TEMP );
	for ( int n = 0; n < PAD_MAX; n++ ) {
		Cvar_Get( va( "ui_ai_padawanRun%i", n ), "", CVAR_TEMP );
		Cvar_Get( va( "ui_ai_padawanRowTrain%i", n ), "", CVAR_TEMP );		// its card's three lines (Pad_ShowStates)
		Cvar_Get( va( "ui_ai_padawanRowLeague%i", n ), "", CVAR_TEMP );
		Cvar_Get( va( "ui_ai_padawanRowSpawned%i", n ), "", CVAR_TEMP );
		Cvar_Get( va( "ui_ai_padawanRowName%i", n ), "", CVAR_TEMP );
		Cvar_Get( va( "ui_ai_padawanRow%i", n ), "0", CVAR_TEMP );
		Cvar_Get( va( "ui_ai_padawanRowBusy%i", n ), "0", CVAR_TEMP );		// 1 its run goes or waits, 2 its last one failed
		Cvar_Get( va( "ui_ai_padawanRowPublic%i", n ), "0", CVAR_TEMP );	// 1 public: the globe beside its name
		Cvar_Get( va( "ui_ai_padawanRowBonsai%i", n ), "0", CVAR_TEMP );	// its Bonsai Grade, 1 to 5 (0 none yet): the bonsai
		Cvar_Get( va( "ui_ai_padawanRowSpawn%i", n ), "", CVAR_TEMP );	// 1 the spawn icon is lit, 0 greyed, "" no row
		Cvar_Get( va( "ui_ai_padawanRowRemove%i", n ), "", CVAR_TEMP );	// 1 the remove icon is lit
	}
	Cvar_Get( "ui_ai_padawanAddStart", "0", CVAR_TEMP );	// ADD's Starts From (Pad_ShowStarts)
	for ( int i = 0; i < PAD_STARTS; i++ ) {
		Cvar_Get( va( "ui_ai_padawanStart%i", i ), "", CVAR_TEMP );
	}
	Cvar_Get( "ui_ai_padawanPageId", "", CVAR_TEMP );		// the padawan's page (Pad_ShowPage)
	Cvar_Get( "ui_ai_padawanPageGrade", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanPageBonsai", "", CVAR_TEMP );	// its Bonsai Grade and rank, or why it has none
	Cvar_Get( "ui_ai_padawanPageCombat", "", CVAR_TEMP );	// its Combat Level, a line of its own
	Cvar_Get( "ui_ai_padawanPageNav", "", CVAR_TEMP );		// its Navigation Level	// its network's Self-Reported Grade, in words
	Cvar_Get( "ui_ai_padawanPageTeach", "", CVAR_TEMP );	// its teachers, in words
	Cvar_Get( "ui_ai_padawanPagePublic", "", CVAR_TEMP );	// its standing in the registry, in words
	Cvar_Get( "ui_ai_padawanTeachPick", "0", CVAR_TEMP );	// the options' Teacher rows (Pad_ShowTeachers)
	Cvar_Get( "ui_ai_padawanTeachShare", "40", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanTeachShareCustom", "40", CVAR_TEMP );
	for ( int i = 0; i < PAD_TEACH_LIST; i++ ) {
		Cvar_Get( va( "ui_ai_padawanTeach%i", i ), "", CVAR_TEMP );
	}
	Cvar_Get( "ui_ai_padawanPageRun", "none", CVAR_TEMP );
	for ( const char *name : { "Name", "Who", "Net", "State" } ) {
		Cvar_Get( va( "ui_ai_padawanPage%s", name ), "", CVAR_TEMP );
	}
	for ( int i = 0; i < PAGE_PROGRESS; i++ ) {
		Cvar_Get( va( "ui_ai_padawanPageProg%i", i ), "", CVAR_TEMP );
	}
	for ( int i = 0; i < PAGE_HISTORY; i++ ) {
		Cvar_Get( va( "ui_ai_padawanHist%i", i ), "", CVAR_TEMP );
		Cvar_Get( va( "ui_ai_padawanHistRow%i", i ), "0", CVAR_TEMP );
		Cvar_Get( va( "ui_ai_padawanHistUse%i", i ), "0", CVAR_TEMP );
		Cvar_Get( va( "ui_ai_padawanHistNet%i", i ), "", CVAR_TEMP );
	}
	Cvar_Get( "ui_ai_padawanHistMore", "", CVAR_TEMP );
	for ( int i = 0; i < NET_LIST; i++ ) {
		Cvar_Get( va( "ui_ai_padawanNet%i", i ), "", CVAR_TEMP );		// the page's network list: \n\<name>\l\<label>
	}
	Cvar_Get( "ui_ai_padawanNetPick", "-1", CVAR_TEMP );		// the one in use in that list
	Cvar_Get( "ui_ai_padawanNetCount", "0", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanCmpNet", "", CVAR_TEMP );			// the network in use (the comparison's)
	Cvar_Get( "ui_ai_padawanCmpShow", "0", CVAR_TEMP );		// 1: the mouse is over a network of the list
	{
		// the tables (ownerdraw 322): a head and rows each
		static const char *tables[] = { "ui_ai_padawanLive", "ui_ai_padawanPastR", "ui_ai_padawanPastC", "ui_ai_padawanPastN",
										"ui_ai_padawanCmp", "ui_ai_padawanLevels" };

		for ( const char *table : tables ) {
			Cvar_Get( va( "%sHead", table ), "", CVAR_TEMP );
			for ( int i = 0; i < TABLE_ROWS; i++ ) {
				Cvar_Get( va( "%s%i", table, i ), "", CVAR_TEMP );
			}
		}
	}
	Cvar_Get( "ui_ai_padawanPageLevels", "", CVAR_TEMP );		// its levels in words, and what changed them
	Cvar_Get( "ui_ai_padawanPageLevelsWhy", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanPageLevelsDir", "0", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanPageLeague", "", CVAR_TEMP );		// its League and Spawned statuses (the page)
	Cvar_Get( "ui_ai_padawanPageSpawned", "", CVAR_TEMP );
	Cmd_AddCommand( "ai_padawan_train", CL_AIPadawanTrain_f );
	Cmd_AddCommand( "ai_padawan_own", CL_AIPadawanOwn_f );
	FS_AIPadawanRemove( TRAIN_PAUSE );		// (left by a game that did not close as it should)
}

/*
==================
CL_AIPadawanTrain_Shutdown

The game closes: training goes on without waiting; with Train After Each Game, a game that just
ended starts a run.
==================
*/
void CL_AIPadawanTrain_Shutdown( void ) {
	Train_RemovePause();
	if ( cl_ai_padawanTrainAfterGame && tr.newPlay && cl_ai_padawanTrainAfterGame->integer && !tr.running && Train_Ready() ) {
		Train_Start( qfalse );
	}
	Cmd_RemoveCommand( "ai_padawan_train" );
	Cmd_RemoveCommand( "ai_padawan_own" );
}
