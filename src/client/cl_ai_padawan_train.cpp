/*
===========================================================================
Training AI Padawans from the game.

The game starts jk2bonsaitrainer.exe (src/trainer/trainer.cpp), beside it, which downloads what
the trainer runs on the first time (Python and PyTorch, on the player's yes), runs trainer/train.py
on the AI Padawans' folder and shows an icon by the clock until it is done, so a run goes on after
the game is closed. Both say how far it is in the folder's training/status.txt ("key value"
lines: state, elapsed, minutes, right, out, message, pid), which the game reads twice a second:
Players Seen shows it (ui_ai_padawanTrain, and ui_ai_padawanTrainMode for its buttons). When a
run is done, its network plays AI Padawans from the next map (sv_ai_padawanNet), told once on the
screen; a run that ended after the game was closed is taken up at the next start.

A run is of one of two kinds (status.txt's kind): TRAIN copies the players' play; PRACTICE has the
network in use play games against the stock bots, older versions of itself and its own blends, on
servers without a window, and learn from how they went (docs/ai-padawan-practice.md).

  ai_padawan_train              train now (asks first if the trainer was never downloaded)
  ai_padawan_train practice     practise now (the same question first)
  ai_padawan_train cpu|cuda     the answer: download the trainer for the processor or an NVIDIA
                                graphics card, then train (or practise, if that was asked)
  ai_padawan_train cancel       no download
  ai_padawan_train stop         stop: nothing is written, the network in use stays
  ai_padawan_train status       what training/status.txt says

  cl_ai_padawanTrainAfterGame   1: a run starts when a game you played or hosted ends (on leaving
                                it, or closing the game), if the trainer is there
  cl_ai_padawanTrainPause       1: training waits while you are in a game (training/pause,
                                renewed every 10 s: train.py ignores one older than 30 s)
  cl_ai_padawanTrainMinutes     how long a run trains at most
  cl_ai_padawanPracticeMinutes  how long a practice run plays at most (60)
  cl_ai_padawanTrainGpu         cpu or cuda: what the trainer was downloaded for (the answer)
  cl_ai_padawanTrainPython      (development) a python.exe with torch to run train.py with: no download
===========================================================================
*/
#include "client.h"

#include <map>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

#define TRAIN_STATUS	"training/status.txt"
#define TRAIN_PAUSE		"training/pause"
#define TRAIN_STOP		"training/stop"
#define TRAIN_READ_MSEC	500
#define TRAIN_PAUSE_MSEC 10000
#define TRAIN_SHOW_MSEC	5000
#define TRAIN_SHOW_FADE	800

static cvar_t	*cl_ai_padawanTrainAfterGame;
static cvar_t	*cl_ai_padawanTrainPause;
static cvar_t	*cl_ai_padawanTrainMinutes;
static cvar_t	*cl_ai_padawanPracticeMinutes;
static cvar_t	*cl_ai_padawanTrainGpu;
static cvar_t	*cl_ai_padawanTrainApplied;
static cvar_t	*cl_ai_padawanTrainPython;

static struct {
	int			nextRead;			// cls.realtime of the next look at the status
	int			asking;				// 0, or the download question: 1 processor only, 2 with an NVIDIA card
	qboolean	askedPractice;		// the question was asked for a practice run
	qboolean	running;			// a run is going (the status says so and its program is there)
	qboolean	newPlay;			// a game ended since the last run started (Train After Each Game)
	qboolean	pauseWritten;		// training/pause is ours
	int			pauseRenewed;		// cls.realtime it was written
	std::string	pending;			// a new network, in use from the next map
	std::string	announced;			// the network told about on the screen
	int			shownAt;			// cls.realtime it was told; 0: nothing to tell
	char		shown[128];
} tr;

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
	return (qboolean)( state == "starting" || state == "downloading" || state == "training" || state == "paused" || state == "writing" );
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

static float Train_Minutes( qboolean practice ) {
	if ( practice ) {
		return cl_ai_padawanPracticeMinutes->value > 0 ? cl_ai_padawanPracticeMinutes->value : 60.0f;
	}
	return cl_ai_padawanTrainMinutes->value > 0 ? cl_ai_padawanTrainMinutes->value : 10.0f;
}

// starts the helper; it says how far it is in the status from then on. practice: a practice run, from
// the network in use (the newest, when none is)
static qboolean Train_Start( qboolean practice ) {
#ifdef _WIN32
	char				folder[MAX_OSPATH], cmd[MAX_OSPATH * 4];
	STARTUPINFOA		si;
	PROCESS_INFORMATION	pi;
	const char			*gpu = !Q_stricmp( cl_ai_padawanTrainGpu->string, "cuda" ) ? "cuda" : "cpu";
	const char			*net = Cvar_VariableString( "sv_ai_padawanNet" );

	Train_ProgramFolder( folder, sizeof( folder ) );
	Com_sprintf( cmd, sizeof( cmd ), "\"%sjk2bonsaitrainer.exe\" train --kind %s --gpu %s --minutes %g --data \"%s\"", folder,
		practice ? "practice" : "copy", gpu, Train_Minutes( practice ), FS_AIPadawanRoot() );
	if ( practice ) {
		// the servers it plays on: the game's own data (fs_basepath), and the network in use to start from
		Q_strcat( cmd, sizeof( cmd ), va( " --basepath \"%s\"", Cvar_VariableString( "fs_basepath" ) ) );
		if ( net[0] && !strchr( net, '"' ) ) {
			Q_strcat( cmd, sizeof( cmd ), va( " --from \"%s\"", net ) );
		}
	}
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
	Com_Printf( "AI Padawans: %s, up to %g minutes, in the background (the icon by the clock)\n",
		practice ? "practising" : "training", Train_Minutes( practice ) );
	tr.running = qtrue;
	tr.newPlay = qfalse;
	tr.nextRead = cls.realtime + 2000;		// (the helper writes its first status)
	Cvar_Set( "ui_ai_padawanTrainMode", "stop" );
	Cvar_Set( "ui_ai_padawanTrain", practice ? "Practice is starting." : "Training is starting." );
	return qtrue;
#else
	Com_Printf( "Training from the game is on Windows; elsewhere run trainer/train.py --data %s\n", FS_AIPadawanRoot() );
	return qfalse;
#endif
}

// ---------------------------------------------------------------------------------------------

// a cvar of Players Seen, set only when it changes (each set is said in a developer's log)
static void Train_Set( const char *name, const char *value ) {
	if ( strcmp( Cvar_VariableString( name ), value ) ) {
		Cvar_Set( name, value );
	}
}

// what Players Seen says about training, and which of its buttons show
static void Train_Show( std::map<std::string, std::string> &v ) {
	const std::string	&s = v["state"];
	const char			*mode = "train", *text;
	qboolean			practice = (qboolean)( v["kind"] == "practice" );
	const char			*Run = practice ? "Practice" : "Training", *run = practice ? "practice" : "training";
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
		text = va( "Practising%s: %i of %g minutes, %i round%s of games%s. STOP ends it, keeping the network you have.",
			s == "paused" ? " (waiting while you play)" : "", el / 60, atof( v["minutes"].c_str() ), rounds, rounds == 1 ? "" : "s",
			v["skill"].empty() ? "" : va( ", against stock bots of skill %s", v["skill"].c_str() ) );
	} else if ( tr.running && ( s == "training" || s == "paused" ) ) {
		int el = atoi( v["elapsed"].c_str() );

		mode = "stop";
		text = va( "Training%s: %i of %g minutes%s. STOP ends it, keeping the network you have.", s == "paused" ? " (waiting while you play)" : "",
			el / 60, atof( v["minutes"].c_str() ), right >= 0 ? va( ", %i%% of its choices right", right ) : "" );
	} else if ( tr.running && s == "writing" ) {
		mode = "stop";
		text = va( "%s: writing the new network.", Run );
	} else if ( tr.running ) {
		mode = "stop";
		text = va( "%s is starting.", Run );
	} else if ( Train_Going( s ) ) {
		text = va( "The last %s ended without finishing (the trainer was closed). %s starts again.", run, practice ? "PRACTICE" : "TRAIN" );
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
		text = va( "Nothing to %s yet: %s", practice ? "practise" : "train on", v["message"].c_str() );
	} else if ( s == "failed" ) {
		text = va( "The last %s went wrong: %s", run, v["message"].empty() ? "see ai_padawan/training/train.log" : v["message"].c_str() );
	} else if ( s == "stopped" ) {
		text = va( "The last %s was stopped: your AI Padawans keep the network they had.", run );
	} else {
		text = va( "TRAIN teaches your AI Padawans from all of this, up to %g minutes; PRACTICE has them play games of their own and "
			"learn from them, up to %g minutes. Both run in the background (an icon by the clock).", Train_Minutes( qfalse ), Train_Minutes( qtrue ) );
	}
	Train_Set( "ui_ai_padawanTrainMode", mode );
	Train_Set( "ui_ai_padawanTrain", text );
#endif
}

/*
==================
CL_AIPadawanTrain_Frame

Twice a second: the run's status for Players Seen, the pause while playing, a new network to use,
and a run after a game.
==================
*/
void CL_AIPadawanTrain_Frame( void ) {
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

	// a new network: used from the next map (now, if no game is going)
	if ( s == "done" && !v["out"].empty() ) {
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
}

/*
==================
CL_AIPadawanTrain_NewPlay

A game this computer's player played, or one it hosted, was recorded to its end.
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
		fileHandle_t f;

		tr.asking = 0;
		if ( !tr.running ) {
			Com_Printf( "AI Padawans: no training is going\n" );
			return;
		}
		f = FS_AIPadawanOpenWrite( TRAIN_STOP );
		if ( f ) {
			FS_Printf( f, "stopped in the game\n" );
			FS_FCloseFile( f );
		}
		Com_Printf( "AI Padawans: training stops; the network in use stays\n" );
	} else if ( !Q_stricmp( arg, "cancel" ) ) {
		tr.asking = 0;
	} else if ( !Q_stricmp( arg, "status" ) ) {
		std::map<std::string, std::string> v = Train_ReadStatus();

		Com_Printf( "%s: %s\n", FS_AIPadawanPath( TRAIN_STATUS ), v.empty() ? "nothing (no training yet)" : "" );
		for ( auto &kv : v ) {
			Com_Printf( "  %s %s\n", kv.first.c_str(), kv.second.c_str() );
		}
		Com_Printf( "%s\n", Cvar_VariableString( "ui_ai_padawanTrain" ) );
	} else if ( tr.running ) {
		Com_Printf( "AI Padawans: training is going already (ai_padawan_train stop stops it)\n" );
	} else if ( !Q_stricmp( arg, "cpu" ) || !Q_stricmp( arg, "cuda" ) ) {
		tr.asking = 0;
		Cvar_Set( "cl_ai_padawanTrainGpu", Q_stricmp( arg, "cuda" ) ? "cpu" : "cuda" );
		Train_Start( tr.askedPractice );
	} else if ( !arg[0] || !Q_stricmp( arg, "start" ) || !Q_stricmp( arg, "practice" ) ) {
		qboolean practice = (qboolean)!Q_stricmp( arg, "practice" );

		if ( Train_Ready() ) {
			tr.asking = 0;
			Train_Start( practice );
		} else {
#ifdef _WIN32
			tr.asking = Train_HasNvidia() ? 2 : 1;
			tr.askedPractice = practice;
#else
			Train_Start( practice );
#endif
		}
	} else {
		Com_Printf( "ai_padawan_train [start | practice | cpu | cuda | cancel | stop | status]\n" );
	}
	CL_AIPadawanTrain_Frame();
}

void CL_AIPadawanTrain_Init( void ) {
	cl_ai_padawanTrainAfterGame = Cvar_Get( "cl_ai_padawanTrainAfterGame", "0", CVAR_ARCHIVE );
	cl_ai_padawanTrainPause = Cvar_Get( "cl_ai_padawanTrainPause", "0", CVAR_ARCHIVE );
	cl_ai_padawanTrainMinutes = Cvar_Get( "cl_ai_padawanTrainMinutes", "10", CVAR_ARCHIVE );
	cl_ai_padawanPracticeMinutes = Cvar_Get( "cl_ai_padawanPracticeMinutes", "60", CVAR_ARCHIVE );
	cl_ai_padawanTrainGpu = Cvar_Get( "cl_ai_padawanTrainGpu", "", CVAR_ARCHIVE );
	cl_ai_padawanTrainApplied = Cvar_Get( "cl_ai_padawanTrainApplied", "", CVAR_ARCHIVE );
	cl_ai_padawanTrainPython = Cvar_Get( "cl_ai_padawanTrainPython", "", CVAR_ARCHIVE );
	Cvar_Get( "ui_ai_padawanTrain", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanTrainMode", "", CVAR_TEMP );
	Cmd_AddCommand( "ai_padawan_train", CL_AIPadawanTrain_f );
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
}
