/*
jk2bonsaitrainer.exe: trains the network that plays AI Padawans, in the background, with an icon in
the taskbar's notification area. The game starts it (the AI Padawans' tab, TRAIN; ai_padawan_train) and it
keeps going when the game quits.

  jk2bonsaitrainer.exe train [--kind copy|practice|navigation] [--from <network>] [--basepath <game>] [--gpu cpu|cuda] [--minutes <m>]
                             [--python <python.exe>] [--manifest <runtime.txt>] [--data <folder>] [--trainer <folder>]
                             [--get-only] [--no-icon] [--padawan <id>] [--person <player>] [--args "<train.py options>"]
                             [--queued]

A Custom Padawan's own run (--padawan, its id): its network is named after it (pad_<id>_<date>_<time>),
the status says whose it is, a copy run carries on from --from and learns most from --person; --args
passes the run's options (maps, stock bots, training partners, patience) to train.py as they are.

The queue (training/queue.txt): one run at a time. The game writes each run it asks for there, a line
of the arguments above, and starts this program with --queued if it is not running; this program runs
the queue's first, then the next, until it is empty (read again after each run, so a run asked for while
one goes waits its turn, also with the game closed). The game's STOP ends the run going (the next one
starts); the icon's Stop ends it and empties the queue.

Three kinds of run (--kind): copy (REFLECTION, 5 minutes by default) learns from the players' play; practice
(COMBAT TRAINING, 60 minutes by default) and navigation (NAVIGATION TRAINING, 60 too) have the network --from (a
name in networks/) play games on servers without a window, this program's jk2bonsai.exe with the game's folder
(--basepath, by default this program's), and learn from how they went.

1. One at a time: a second start while one runs ends at once.
2. The trainer is Python with PyTorch. The first time, what trainer/runtime.txt lists is downloaded
   into the AI Padawans' folder (ai_padawan/runtime): Python's embeddable package and the wheels
   train.py needs, torch for the processor (cpu) or for an NVIDIA graphics card (cuda). Each file is
   checked against its size and SHA-256 in the list before it is unpacked; addresses are https only
   (http only to this computer, for tests). --python uses another Python instead (no download).
3. It runs trainer/train.py on everything the game knows (--data ai_padawan), at low priority, its
   output to training/train.log; train.py and the practice servers it starts are in a job that ends
   with this program. train.py writes training/status.txt, which the game and this icon
   show; this program writes it while it downloads, and when something fails before train.py runs.
4. The icon says how far it is (hovering); its menu stops training (training/stop: nothing is
   written, the network in use stays) or opens the folder. At the end a Windows notice says what came of it.

Every run ends with the test that gives the new network its Self-Reported Grade (trainer/grade.py): games on
servers without a window too, so every run is given this program's jk2bonsai.exe and the game's folder.

status.txt: "key value" lines. state: downloading (done, total: bytes), starting, training, paused,
writing, grading (grading: games done/of), done (out: the new network's file in networks/), nothing (nothing to learn from yet), failed
(message: why), stopped (asked to stop: nothing written), ready (--get-only: downloaded).
*/

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include <unzip.h>			// minizip
#include "mv_setup.h"
#include "https_win.h"		// the downloads, shared with the updater

#define WIDEN2( x )			L##x
#define WIDEN( x )			WIDEN2( x )
#define WM_TRAY				( WM_APP + 1 )
#define WM_FINISHED			( WM_APP + 2 )
#define WM_RUNDONE			( WM_APP + 3 )		// a run ended and another of the queue starts: its notice
#define ID_STOP				101
#define ID_OPEN				102
#define TIMER_STATUS		1
#define TIMER_QUIT			2

static std::wstring			installDir, dataDir, trainerDir, pythonExe, manifestPath, gpu = L"cpu";
static double				minutes;				// --minutes; 0: the kind's own
static std::wstring			kind = L"copy", fromNet, gameBase;	// --basepath: the game's folder (its base folder); by default this one
static std::wstring			padawan, person, trainArgs;	// --padawan, --person: a Custom Padawan's own run; --args: train.py's options
static bool					getOnly;			// --get-only: the runtime, no training (tests)
static bool					noIcon;				// --no-icon: no icon and no notice (tests)
static std::atomic<bool>	cancelDownload( false );
static std::atomic<bool>	stopAll( false );		// the icon's Stop: this run and the queue
static HWND					window;
static NOTIFYICONDATAW		tray;
static UINT					taskbarCreated;		// Explorer started again: the icon is added again
static std::wstring			endTitle, endText;

// ---------------------------------------------------------------------------------------------
// text and files

static std::wstring Wide( const std::string &s ) {
	int				n = MultiByteToWideChar( CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0 );
	std::wstring	w( n, 0 );

	MultiByteToWideChar( CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n );
	return w;
}

static std::string Utf8( const std::wstring &w ) {
	int			n = WideCharToMultiByte( CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL );
	std::string	s( n, 0 );

	WideCharToMultiByte( CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, NULL, NULL );
	return s;
}

static bool Exists( const std::wstring &path ) {
	return GetFileAttributesW( path.c_str() ) != INVALID_FILE_ATTRIBUTES;
}

static void MakeFolders( const std::wstring &folder ) {
	for ( size_t at = 3; at <= folder.size(); at++ ) {
		if ( at == folder.size() || folder[at] == L'\\' || folder[at] == L'/' ) {
			CreateDirectoryW( folder.substr( 0, at ).c_str(), NULL );
		}
	}
}

static std::string ReadText( const std::wstring &path ) {
	std::string	text;
	FILE		*f = _wfopen( path.c_str(), L"rb" );
	char		buf[4096];
	size_t		n;

	if ( f ) {
		while ( ( n = fread( buf, 1, sizeof( buf ), f ) ) > 0 ) {
			text.append( buf, n );
		}
		fclose( f );
	}
	return text;
}

static bool WriteText( const std::wstring &path, const std::string &text ) {
	std::wstring	tmp = path + L".tmp";
	FILE			*f = _wfopen( tmp.c_str(), L"wb" );

	if ( !f ) {
		return false;
	}
	fwrite( text.data(), 1, text.size(), f );
	fclose( f );
	for ( int i = 0; i < 40; i++ ) {			// (the game may be reading it at that moment)
		if ( MoveFileExW( tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING ) ) {
			return true;
		}
		Sleep( 50 );
	}
	return false;
}

// a folder and all in it
static void RemoveTree( const std::wstring &folder ) {
	WIN32_FIND_DATAW	fd;
	HANDLE				h = FindFirstFileW( ( folder + L"\\*" ).c_str(), &fd );

	if ( h != INVALID_HANDLE_VALUE ) {
		do {
			std::wstring name = fd.cFileName, path = folder + L"\\" + name;

			if ( name == L"." || name == L".." ) {
				continue;
			}
			if ( fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ) {
				RemoveTree( path );
			} else {
				SetFileAttributesW( path.c_str(), FILE_ATTRIBUTE_NORMAL );
				DeleteFileW( path.c_str() );
			}
		} while ( FindNextFileW( h, &fd ) );
		FindClose( h );
	}
	RemoveDirectoryW( folder.c_str() );
}

// ---------------------------------------------------------------------------------------------
// status.txt

static std::wstring StatusPath( void ) {
	return dataDir + L"\\training\\status.txt";
}

static std::map<std::string, std::string> ReadStatus( void ) {
	std::map<std::string, std::string>	v;
	std::string							text = ReadText( StatusPath() );

	for ( size_t at = 0; at < text.size(); ) {
		size_t		nl = text.find( '\n', at );
		std::string	line = text.substr( at, nl == std::string::npos ? std::string::npos : nl - at );

		at = nl == std::string::npos ? text.size() : nl + 1;
		while ( !line.empty() && ( line.back() == '\r' || line.back() == ' ' ) ) {
			line.pop_back();	// "message " (an empty value) becomes "message": look for the space after this
		}
		size_t		sp = line.find( ' ' );
		if ( !line.empty() ) {
			v[line.substr( 0, sp )] = sp == std::string::npos ? "" : line.substr( sp + 1 );
		}
	}
	return v;
}

static void WriteStatus( const std::map<std::string, std::string> &v ) {
	std::string text;

	for ( const auto &kv : v ) {
		std::string value = kv.second;

		for ( char &c : value ) {
			if ( c == '\n' || c == '\r' ) {
				c = ' ';
			}
		}
		text += kv.first + " " + value + "\n";
	}
	MakeFolders( dataDir + L"\\training" );
	WriteText( StatusPath(), text );
}

static void Status( const char *state, const std::string &message, long long done = 0, long long total = 0 ) {
	std::map<std::string, std::string> v;

	v["state"] = state;
	v["kind"] = kind == L"practice" ? "practice" : kind == L"navigation" ? "navigation" : "copy";
	if ( !padawan.empty() ) {
		v["padawan"] = Utf8( padawan );
	}
	v["message"] = message;
	v["pid"] = std::to_string( GetCurrentProcessId() );
	if ( total ) {
		v["done"] = std::to_string( done );
		v["total"] = std::to_string( total );
	}
	WriteStatus( v );
}

// ---------------------------------------------------------------------------------------------
// the runtime: runtime.txt's files, downloaded and unpacked

typedef struct {
	std::string	part, name, sha, url;
	long long	bytes;
} item_t;

static std::vector<item_t> ReadManifest( std::string &why ) {
	std::vector<item_t>	items;
	std::string			text = ReadText( manifestPath );

	if ( text.empty() ) {
		why = "the list of what the trainer needs (trainer/runtime.txt) is missing";
		return items;
	}
	for ( size_t at = 0; at < text.size(); ) {
		size_t	nl = text.find( '\n', at );
		char	part[32], name[260], sha[80], url[1024];
		long long bytes;

		std::string line = text.substr( at, nl == std::string::npos ? std::string::npos : nl - at );
		at = nl == std::string::npos ? text.size() : nl + 1;
		if ( line.empty() || line[0] == '/' || line[0] == '#' ) {
			continue;
		}
		if ( sscanf( line.c_str(), "%31s %259s %lld %79s %1023s", part, name, &bytes, sha, url ) == 5 ) {
			items.push_back( { part, name, sha, url, bytes } );
		}
	}
	if ( items.empty() ) {
		why = "trainer/runtime.txt lists nothing";
	}
	return items;
}

static bool Wanted( const item_t &it ) {
	return it.part == "python" || it.part == "wheel" || Wide( it.part ) == gpu;
}

// the names of what is unpacked in runtime/, one per line
static std::wstring InstalledPath( void ) {
	return dataDir + L"\\runtime\\installed.txt";
}

static bool Installed( const std::string &name ) {
	std::string text = "\n" + ReadText( InstalledPath() );

	return text.find( "\n" + name + "\n" ) != std::string::npos;
}

static void SetInstalled( const std::string &name, bool on ) {
	std::string text = ReadText( InstalledPath() ), out;

	for ( size_t at = 0; at < text.size(); ) {
		size_t		nl = text.find( '\n', at );
		std::string	line = text.substr( at, nl == std::string::npos ? std::string::npos : nl - at );

		at = nl == std::string::npos ? text.size() : nl + 1;
		if ( !line.empty() && line != name ) {
			out += line + "\n";
		}
	}
	if ( on ) {
		out += name + "\n";
	}
	WriteText( InstalledPath(), out );
}

// how a download goes (HTTPS_Download's progress, on this thread)
typedef struct {
	const item_t	*item;
	long long		before, total;		// the bytes of the downloads before this one, and of all of them
	DWORD			lastSaid;
} progress_t;

static void Progress( long long have, long long, void *context ) {
	progress_t *p = (progress_t *)context;

	if ( GetTickCount() - p->lastSaid > 1000 ) {
		p->lastSaid = GetTickCount();
		if ( GetFileAttributesW( ( dataDir + L"\\training\\stop" ).c_str() ) != INVALID_FILE_ATTRIBUTES ) {
			cancelDownload = true;		// the game's STOP
		}
		Status( "downloading", p->item->name, p->before + have, p->total );
	}
}

// the item to path, its size and SHA-256 the list's (src/qcommon/https_win.cpp: https only, or http to this
// computer for the tests); done: the bytes of all downloads so far
static bool Download( const item_t &it, const std::wstring &path, long long &done, long long total, std::string &why ) {
	progress_t		p = { &it, done, total, 0 };
	httpsResult_t	r = HTTPS_Download( it.url.c_str(), path.c_str(), it.sha.c_str(), it.bytes, Progress, &p, &cancelDownload, true );

	switch ( r ) {
	case HTTPS_OK:				break;
	case HTTPS_UNREACHABLE:		why = "could not download " + it.name + " (no internet connection, or the address is gone)"; break;
	case HTTPS_CANCELLED:		why = "stopped"; break;
	case HTTPS_TOO_BIG:			why = it.name + " is not what the list says (larger)"; break;
	case HTTPS_WRONG_SHA256:	why = it.name + " is not what the list says (its SHA-256 differs)"; break;
	case HTTPS_CUT_OFF:			why = "the download of " + it.name + " was cut off"; break;
	case HTTPS_SAVE_FAILED:		why = "could not write " + Utf8( path ) + " (is the disk full?)"; break;
	default:					why = HTTPS_ResultText( r ); break;
	}
	if ( r == HTTPS_OK ) {
		done += it.bytes;
	}
	return r == HTTPS_OK;
}

// minizip reads the zip through _wfopen, so a folder with any name works
static voidpf Z_Open( voidpf, const void *name, int ) {
	return _wfopen( Wide( (const char *)name ).c_str(), L"rb" );
}
static uLong Z_Read( voidpf, voidpf f, void *buf, uLong n ) { return (uLong)fread( buf, 1, n, (FILE *)f ); }
static uLong Z_Write( voidpf, voidpf, const void *, uLong ) { return 0; }
static ZPOS64_T Z_Tell( voidpf, voidpf f ) { return (ZPOS64_T)_ftelli64( (FILE *)f ); }
static long Z_Seek( voidpf, voidpf f, ZPOS64_T at, int how ) {
	return _fseeki64( (FILE *)f, (long long)at, how == ZLIB_FILEFUNC_SEEK_SET ? SEEK_SET : how == ZLIB_FILEFUNC_SEEK_END ? SEEK_END : SEEK_CUR );
}
static int Z_Close( voidpf, voidpf f ) { return fclose( (FILE *)f ); }
static int Z_Error( voidpf, voidpf f ) { return ferror( (FILE *)f ); }

// every file of the zip into the folder
static bool Unzip( const std::wstring &zip, const std::wstring &folder, std::string &why ) {
	static char				buf[1 << 16];
	zlib_filefunc64_def		ff = { Z_Open, Z_Read, Z_Write, Z_Tell, Z_Seek, Z_Close, Z_Error, NULL };
	std::string				zipName = Utf8( zip );
	unzFile					z = unzOpen2_64( zipName.c_str(), &ff );
	bool					ok = true;

	if ( !z ) {
		why = "could not open " + zipName;
		return false;
	}
	for ( int r = unzGoToFirstFile( z ); r == UNZ_OK && ok; r = unzGoToNextFile( z ) ) {
		char			name[1024];
		unz_file_info64	info;
		std::wstring	out;
		FILE			*f;
		int				n;

		if ( unzGetCurrentFileInfo64( z, &info, name, sizeof( name ), NULL, 0, NULL, 0 ) != UNZ_OK ) {
			ok = false;
			break;
		}
		if ( strstr( name, ".." ) || name[0] == '/' || name[0] == '\\' || strchr( name, ':' ) ) {
			continue;									// (never outside the folder)
		}
		out = folder + L"\\" + Wide( name );
		for ( wchar_t &c : out ) {
			if ( c == L'/' ) {
				c = L'\\';
			}
		}
		if ( out.back() == L'\\' ) {
			MakeFolders( out.substr( 0, out.size() - 1 ) );
			continue;
		}
		MakeFolders( out.substr( 0, out.rfind( L'\\' ) ) );
		if ( unzOpenCurrentFile( z ) != UNZ_OK || !( f = _wfopen( out.c_str(), L"wb" ) ) ) {
			why = "could not unpack " + std::string( name );
			ok = false;
			break;
		}
		while ( ( n = unzReadCurrentFile( z, buf, sizeof( buf ) ) ) > 0 ) {
			if ( fwrite( buf, 1, n, f ) != (size_t)n ) {
				n = -1;
				break;
			}
		}
		fclose( f );
		if ( unzCloseCurrentFile( z ) != UNZ_OK || n < 0 ) {
			why = "could not unpack " + std::string( name ) + " (is the disk full?)";
			ok = false;
		}
	}
	unzClose( z );
	return ok;
}

// the embeddable Python reads its paths from python3xx._pth: the wheels' folder too
static void AddSitePackages( const std::wstring &runtime ) {
	WIN32_FIND_DATAW	fd;
	HANDLE				h = FindFirstFileW( ( runtime + L"\\*._pth" ).c_str(), &fd );

	if ( h == INVALID_HANDLE_VALUE ) {
		return;
	}
	std::wstring	pth = runtime + L"\\" + fd.cFileName;
	std::string		text = ReadText( pth );

	FindClose( h );
	if ( text.find( "Lib\\site-packages" ) == std::string::npos ) {
		if ( !text.empty() && text.back() != '\n' ) {
			text += "\r\n";
		}
		WriteText( pth, text + "Lib\\site-packages\r\n" );
	}
}

static bool Runtime( std::string &why ) {
	std::vector<item_t>	items = ReadManifest( why ), need;
	std::wstring		runtime = dataDir + L"\\runtime", site = runtime + L"\\Lib\\site-packages", downloads = runtime + L"\\downloads";
	long long			total = 0, done = 0;

	if ( items.empty() ) {
		return false;
	}
	for ( const item_t &it : items ) {
		if ( Wanted( it ) && !Installed( it.name ) ) {
			need.push_back( it );
			total += it.bytes;
		}
	}
	if ( need.empty() ) {
		return true;
	}
	MakeFolders( site );
	MakeFolders( downloads );
	for ( const item_t &it : need ) {
		std::wstring file = downloads + L"\\" + Wide( it.name );

		Status( "downloading", it.name, done, total );
		if ( !Download( it, file, done, total, why ) ) {
			return false;
		}
		if ( it.part == "cpu" || it.part == "cuda" ) {
			// the other kind of torch first goes
			for ( const item_t &other : items ) {
				if ( ( other.part == "cpu" || other.part == "cuda" ) && other.part != it.part ) {
					SetInstalled( other.name, false );
				}
			}
			RemoveTree( site + L"\\torch" );
			RemoveTree( site + L"\\functorch" );
			RemoveTree( site + L"\\torchgen" );
		}
		Status( "downloading", "unpacking " + it.name, done, total );
		if ( !Unzip( file, it.part == "python" ? runtime : site, why ) ) {
			DeleteFileW( file.c_str() );
			return false;
		}
		DeleteFileW( file.c_str() );
		if ( it.part == "python" ) {
			AddSitePackages( runtime );
		}
		SetInstalled( it.name, true );
	}
	RemoveDirectoryW( downloads.c_str() );
	return true;
}

// ---------------------------------------------------------------------------------------------
// the run

static std::string LastLine( const std::wstring &log ) {
	std::string text = ReadText( log );

	while ( !text.empty() && ( text.back() == '\n' || text.back() == '\r' || text.back() == ' ' ) ) {
		text.pop_back();
	}
	size_t nl = text.find_last_of( '\n' );
	return nl == std::string::npos ? text : text.substr( nl + 1 );
}

static std::wstring Quote( const std::wstring &s ) {
	return L"\"" + s + L"\"";
}

// One of a run's arguments (on the command line, or a line of the queue): qtrue if it was one, i moved past its value.
static bool RunArg( const std::wstring &a, const std::wstring &next, int &i ) {
	std::wstring *to = a == L"--from" ? &fromNet : a == L"--padawan" ? &padawan : a == L"--person" ? &person
		: a == L"--args" ? &trainArgs : NULL;

	if ( next.empty() ) {
		return false;
	}
	if ( to ) {
		*to = next;
	} else if ( a == L"--minutes" ) {
		minutes = _wtof( next.c_str() ) > 0 ? _wtof( next.c_str() ) : minutes;
	} else if ( a == L"--kind" ) {
		kind = next == L"practice" ? L"practice" : next == L"navigation" ? L"navigation" : L"copy";
	} else {
		return false;
	}
	i++;
	return true;
}

// The queue (training/queue.txt): a run a line, in the arguments of a run (--kind, --minutes, --from, --padawan,
// --person, --args "<train.py's options>"), written by the game. Takes the first as the next run; false if none.
static bool NextQueued( void ) {
	std::wstring	path = dataDir + L"\\training\\queue.txt";
	std::string		text = ReadText( path ), first, rest;
	size_t			at = 0;

	while ( at < text.size() && first.empty() ) {
		size_t nl = text.find( '\n', at );

		first = text.substr( at, nl == std::string::npos ? std::string::npos : nl - at );
		while ( !first.empty() && ( first.back() == '\r' || first.back() == ' ' ) ) {
			first.pop_back();
		}
		at = nl == std::string::npos ? text.size() : nl + 1;
	}
	if ( first.empty() ) {
		DeleteFileW( path.c_str() );
		return false;
	}
	rest = text.substr( at );
	if ( rest.find_first_not_of( " \r\n" ) == std::string::npos ) {
		DeleteFileW( path.c_str() );
	} else {
		WriteText( path, rest );
	}
	kind = L"copy";
	minutes = 0;
	fromNet.clear();
	padawan.clear();
	person.clear();
	trainArgs.clear();
	cancelDownload = false;

	int		argc;
	LPWSTR	*argv = CommandLineToArgvW( ( L"queue " + Wide( first ) ).c_str(), &argc );

	for ( int i = 1; argv && i < argc; i++ ) {
		RunArg( argv[i], i + 1 < argc ? argv[i + 1] : L"", i );
	}
	if ( argv ) {
		LocalFree( argv );
	}
	if ( minutes <= 0 ) {
		minutes = kind != L"copy" ? 60 : 5;
	}
	return true;
}

// Runs one run (the settings of the run: kind, minutes, fromNet, padawan, person, trainArgs); its end said in
// endTitle and endText.
static void Work( void ) {
	std::string							why;
	std::wstring						training = dataDir + L"\\training", log = training + L"\\train.log";
	std::wstring						python = pythonExe.empty() ? dataDir + L"\\runtime\\python.exe" : pythonExe;
	std::map<std::string, std::string>	st;
	STARTUPINFOW						si;
	PROCESS_INFORMATION					pi;
	SECURITY_ATTRIBUTES					sa = { sizeof( sa ), NULL, TRUE };
	HANDLE								out;
	DWORD								code = 1;

	MakeFolders( training );
	DeleteFileW( ( training + L"\\stop" ).c_str() );
	Status( "starting", "" );		// (at once: the game sees a run going, not the last one's end)
	if ( pythonExe.empty() && !Runtime( why ) ) {
		Status( cancelDownload ? "stopped" : "failed", why );
		endTitle = L"AI Padawans: training did not start";
		endText = Wide( why );
		return;
	}
	if ( getOnly ) {
		Status( "ready", "" );
		endTitle = L"AI Padawans: the trainer is ready";
		endText = L"It was downloaded.";
		return;
	}
	if ( cancelDownload ) {
		Status( "stopped", "" );
		endTitle = L"AI Padawans: training stopped";
		endText = L"It was stopped before it began.";
		return;
	}
	Status( "starting", "" );
	std::wstring cmd = Quote( python ) + L" -I -u " + Quote( trainerDir + L"\\train.py" ) + L" --data " + Quote( dataDir )
		+ L" --out-dir " + Quote( dataDir + L"\\networks" ) + L" --status " + Quote( training + L"\\status.txt" )
		+ L" --stop-file " + Quote( training + L"\\stop" ) + L" --pause-file " + Quote( training + L"\\pause" )
		+ L" --minutes " + std::to_wstring( minutes ) + L" --kind " + kind;
	if ( !padawan.empty() ) {
		cmd += L" --padawan " + Quote( padawan );		// a Custom Padawan's own run: its file is named after it
	}
	if ( !person.empty() && kind != L"practice" ) {		// (navigation: its person's goals and maps)
		cmd += L" --person " + Quote( person );
	}
	if ( !fromNet.empty() && kind == L"copy" ) {
		cmd += L" --from " + Quote( fromNet );			// (copy: carry on from the padawan's own network)
	}
	if ( !trainArgs.empty() ) {
		cmd += L" " + trainArgs;						// the run's options (maps, bots, partners, ...), as train.py takes them
	}
	// the servers of practice and of the grade's test (every run ends with it): this program's engine, with the
	// game's own folder for the maps
	cmd += L" --engine " + Quote( installDir + L"\\jk2bonsai.exe" ) + L" --basepath "
		+ Quote( gameBase.empty() ? installDir : gameBase );
	if ( kind != L"copy" && !fromNet.empty() ) {
		cmd += L" --from " + Quote( fromNet );
	}
	MakeFolders( dataDir + L"\\networks" );
	out = CreateFileW( log.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL );
	memset( &si, 0, sizeof( si ) );
	si.cb = sizeof( si );
	si.dwFlags = STARTF_USESTDHANDLES;
	si.hStdOutput = si.hStdError = out;
	si.hStdInput = GetStdHandle( STD_INPUT_HANDLE );
	SetEnvironmentVariableW( L"PYTHONNOUSERSITE", L"1" );
	SetEnvironmentVariableW( L"PYTHONIOENCODING", L"utf-8" );
	if ( !CreateProcessW( NULL, &cmd[0], NULL, NULL, TRUE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS | CREATE_SUSPENDED,
			NULL, trainerDir.c_str(), &si, &pi ) ) {
		CloseHandle( out );
		why = "the trainer's Python could not be started";
		Status( "failed", why );
		endTitle = L"AI Padawans: training failed";
		endText = Wide( why );
		return;
	}
	// in a job that ends when this program does: train.py, and the practice servers it starts (which would
	// otherwise go on playing nobody's games)
	if ( HANDLE job = CreateJobObjectW( NULL, NULL ) ) {
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim;

		memset( &lim, 0, sizeof( lim ) );
		lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		SetInformationJobObject( job, JobObjectExtendedLimitInformation, &lim, sizeof( lim ) );
		AssignProcessToJobObject( job, pi.hProcess );		// (the handle is left open: closed when this program ends)
	}
	ResumeThread( pi.hThread );
	CloseHandle( pi.hThread );
	WaitForSingleObject( pi.hProcess, INFINITE );
	GetExitCodeProcess( pi.hProcess, &code );
	CloseHandle( pi.hProcess );
	CloseHandle( out );

	st = ReadStatus();
	if ( code == 0 && st["state"] == "done" ) {
		// training/finished.txt: "<padawan or -> <network file>" a line, each run's new network, which the game
		// takes up (and empties) whenever it reads it: the status is the next run's a moment later
		std::wstring	finished = training + L"\\finished.txt";
		std::string		line = ( padawan.empty() ? std::string( "-" ) : Utf8( padawan ) ) + " " + st["out"] + "\n";

		WriteText( finished, ReadText( finished ) + line );
		endTitle = kind == L"practice" ? L"AI Padawans: combat training is over, a new network is ready"
			: kind == L"navigation" ? L"AI Padawans: navigation training is over, a new network is ready" : L"AI Padawans: a new network is ready";
		endText = L"Your AI Padawans play with it from the next map (" + Wide( st["out"] ) + L").";
	} else if ( code == 2 ) {
		endTitle = L"AI Padawans: nothing to train from yet";
		endText = Wide( st["message"] );
	} else if ( code == 3 ) {
		endTitle = kind == L"practice" ? L"AI Padawans: combat training stopped" : kind == L"navigation"
			? L"AI Padawans: navigation training stopped" : L"AI Padawans: training stopped";
		endText = L"Your AI Padawans keep the network they had.";
	} else {
		if ( st["state"] != "failed" ) {
			Status( "failed", LastLine( log ) );
			st = ReadStatus();
		}
		endTitle = kind == L"practice" ? L"AI Padawans: combat training failed" : kind == L"navigation"
			? L"AI Padawans: navigation training failed" : L"AI Padawans: training failed";
		endText = Wide( st["message"] ) + L" (ai_padawan\\training\\train.log)";
	}
}

// ---------------------------------------------------------------------------------------------
// how the run is improving: training/rounds.jsonl (train.py's Status.round), a line a round of combat or
// navigation training and one every 10 seconds of a reflection; the icon draws the last of its number as a little
// chart with an arrow (up and green: better than at the start; down and red: worse), the tooltip says it in words

static std::vector<double> RoundValues( void ) {
	std::string			text = ReadText( dataDir + L"\\training\\rounds.jsonl" ), key;
	std::vector<double>	vals;
	size_t				at = 0, end;
	const char			*want = kind == L"practice" ? "\"kind\": \"combat\"" : kind == L"navigation" ? "\"kind\": \"navigation\""
						  : "\"kind\": \"copy\"";

	key = kind == L"copy" ? "\"right\":" : "\"score\":";
	while ( ( end = text.find( '\n', at ) ) != std::string::npos ) {
		std::string	line = text.substr( at, end - at );
		size_t		k = line.find( key );

		at = end + 1;
		if ( line.find( want ) != std::string::npos && k != std::string::npos ) {
			const char *v = line.c_str() + k + key.size();

			while ( *v == ' ' ) {
				v++;
			}
			if ( ( *v >= '0' && *v <= '9' ) || *v == '-' || *v == '.' ) {
				vals.push_back( atof( v ) * ( kind == L"copy" ? 100 : 1 ) );
			}
		}
	}
	return vals;
}

// -1 worse than at the start, 1 better, 0 about the same (the last three against the first: one round jumps about)
static int RoundTrend( const std::vector<double> &vals, double *now ) {
	size_t	last = vals.size() < 3 ? vals.size() : 3;
	double	sum = 0, scale;

	for ( size_t i = vals.size() - last; i < vals.size(); i++ ) {
		sum += vals[i];
	}
	*now = last ? sum / last : 0;
	if ( vals.size() < 2 ) {
		return 0;
	}
	scale = fabs( vals[0] ) > 1 ? fabs( vals[0] ) : 1;
	return fabs( *now - vals[0] ) < 0.005 * scale ? 0 : *now > vals[0] ? 1 : -1;
}

static void Pixel( unsigned *px, int size, int x, int y, unsigned argb ) {
	if ( x >= 0 && y >= 0 && x < size && y < size ) {
		px[y * size + x] = argb;
	}
}

// the picture: a dark square, the last values as bars, and the arrow in the top right corner (premultiplied ARGB)
static void DrawRounds( unsigned *px, int size, const std::vector<double> &vals ) {
	size_t	first = vals.size() > 12 ? vals.size() - 12 : 0, n = vals.size() - first;
	double	lo = 1e30, hi = -1e30, now;
	int		trend = RoundTrend( vals, &now ), x, y;
	int		chartTop = size * 7 / 16, chartBottom = size - 1 - size / 16;
	unsigned colour = trend > 0 ? 0xff3cdc5a : trend < 0 ? 0xffeb4b3c : 0xffe6e6e6;

	for ( y = 0; y < size; y++ ) {
		for ( x = 0; x < size; x++ ) {
			bool corner = ( x == 0 || x == size - 1 ) && ( y == 0 || y == size - 1 );

			px[y * size + x] = corner ? 0 : 0xff1c222c;
		}
	}
	for ( size_t i = first; i < vals.size(); i++ ) {
		lo = vals[i] < lo ? vals[i] : lo;
		hi = vals[i] > hi ? vals[i] : hi;
	}
	if ( n > 0 ) {
		double	bw = ( size - 2.0 ) / ( n < 4 ? 4 : n );

		for ( size_t i = 0; i < n; i++ ) {
			double		f = hi > lo ? ( vals[first + i] - lo ) / ( hi - lo ) : 0.5;
			int			top = chartBottom - (int)( ( chartBottom - chartTop ) * ( 0.15 + 0.85 * f ) );
			unsigned	bar = i == n - 1 ? 0xff8cd9ff : 0xff3f6f8f;
			int			x0 = 1 + (int)( i * bw ), x1 = 1 + (int)( ( i + 1 ) * bw ) - ( bw >= 3 ? 1 : 0 );

			for ( x = x0; x < x1 || x == x0; x++ ) {
				for ( y = top; y <= chartBottom; y++ ) {
					Pixel( px, size, x, y, bar );
				}
			}
		}
	}
	// the arrow: a triangle in the top right quarter, or a dash when it is about the same
	{
		int ax = size * 3 / 4 - 1, ay = size / 8, h = size / 4 > 3 ? size / 4 : 3;

		if ( !trend ) {
			for ( x = ax - h / 2 - 1; x <= ax + h / 2 + 1; x++ ) {
				Pixel( px, size, x, ay + h / 2, colour );
				Pixel( px, size, x, ay + h / 2 + 1, colour );
			}
		} else {
			for ( int row = 0; row <= h; row++ ) {
				int half = trend > 0 ? row : h - row;

				for ( x = ax - half; x <= ax + half; x++ ) {
					Pixel( px, size, x, ay + row, colour );
				}
			}
		}
	}
}

// an icon of the picture (NULL: none)
static HICON RoundsIcon( const std::vector<double> &vals, int size ) {
	BITMAPV5HEADER	bh;
	void			*bits = NULL;
	HDC				dc = GetDC( NULL );
	HBITMAP			colour, mask;
	ICONINFO		ii;
	HICON			icon;

	memset( &bh, 0, sizeof( bh ) );
	bh.bV5Size = sizeof( bh );
	bh.bV5Width = size;
	bh.bV5Height = -size;				// (top down)
	bh.bV5Planes = 1;
	bh.bV5BitCount = 32;
	bh.bV5Compression = BI_BITFIELDS;
	bh.bV5RedMask = 0x00ff0000;
	bh.bV5GreenMask = 0x0000ff00;
	bh.bV5BlueMask = 0x000000ff;
	bh.bV5AlphaMask = 0xff000000;
	colour = CreateDIBSection( dc, (BITMAPINFO *)&bh, DIB_RGB_COLORS, &bits, NULL, 0 );
	ReleaseDC( NULL, dc );
	if ( !colour || !bits ) {
		return NULL;
	}
	DrawRounds( (unsigned *)bits, size, vals );
	mask = CreateBitmap( size, size, 1, 1, NULL );
	memset( &ii, 0, sizeof( ii ) );
	ii.fIcon = TRUE;
	ii.hbmColor = colour;
	ii.hbmMask = mask;
	icon = CreateIconIndirect( &ii );
	DeleteObject( colour );
	DeleteObject( mask );
	return icon;
}

// --draw-icon <rounds.jsonl's folder's data folder> <out.bmp> <copy|practice|navigation>: the picture, 64 pixels, for a look
static int DrawIconTest( const std::wstring &data, const std::wstring &out, const std::wstring &forKind ) {
	std::vector<unsigned>	px( 64 * 64 );
	BITMAPFILEHEADER		fh;
	BITMAPINFOHEADER		ih;
	FILE					*f = NULL;

	dataDir = data;
	kind = forKind;
	DrawRounds( px.data(), 64, RoundValues() );
	memset( &fh, 0, sizeof( fh ) );
	memset( &ih, 0, sizeof( ih ) );
	ih.biSize = sizeof( ih );
	ih.biWidth = 64;
	ih.biHeight = -64;
	ih.biPlanes = 1;
	ih.biBitCount = 32;
	fh.bfType = 0x4d42;
	fh.bfOffBits = sizeof( fh ) + sizeof( ih );
	fh.bfSize = fh.bfOffBits + (DWORD)( px.size() * 4 );
	if ( _wfopen_s( &f, out.c_str(), L"wb" ) || !f ) {
		return 1;
	}
	fwrite( &fh, sizeof( fh ), 1, f );
	fwrite( &ih, sizeof( ih ), 1, f );
	fwrite( px.data(), 4, px.size(), f );
	fclose( f );
	return 0;
}

static size_t			iconRounds;			// rounds the icon was drawn for (0: the game's own icon)
static HICON			roundsIcon, gameIcon;

// the icon again when there is a round more
static void ShowRounds( const std::vector<double> &vals ) {
	HICON icon;

	if ( noIcon || vals.size() == iconRounds ) {
		return;
	}
	if ( vals.empty() ) {				// (a new run: the game's icon until its first round)
		iconRounds = 0;
		tray.uFlags = NIF_ICON;
		tray.hIcon = gameIcon;
		Shell_NotifyIconW( NIM_MODIFY, &tray );
		return;
	}
	iconRounds = vals.size();
	icon = RoundsIcon( vals, GetSystemMetrics( SM_CXSMICON ) );
	if ( !icon ) {
		return;
	}
	tray.uFlags = NIF_ICON;
	tray.hIcon = icon;
	Shell_NotifyIconW( NIM_MODIFY, &tray );
	if ( roundsIcon ) {
		DestroyIcon( roundsIcon );
	}
	roundsIcon = icon;
}

// "score 1.20 a minute â–² +0.70 since its start"
static std::wstring RoundsWords( const std::vector<double> &vals ) {
	double	now;
	int		trend = RoundTrend( vals, &now );
	wchar_t	t[96];

	if ( vals.empty() ) {
		return L"";
	}
	if ( kind == L"copy" ) {
		swprintf( t, ARRAYSIZE( t ), L", %.1f%% as you %s %+.1f", now, trend > 0 ? L"\x25b2" : trend < 0 ? L"\x25bc" : L"=", now - vals[0] );
	} else {
		swprintf( t, ARRAYSIZE( t ), L", score %.2f %s %+.2f since the start", now, trend > 0 ? L"\x25b2" : trend < 0 ? L"\x25bc" : L"=",
			now - vals[0] );
	}
	return t;
}

// ---------------------------------------------------------------------------------------------
// the icon

static std::wstring Tooltip( void ) {
	std::map<std::string, std::string>	v = ReadStatus();
	const std::string					&s = v["state"];
	wchar_t								t[128];
	std::vector<double>					vals;

	if ( s == "downloading" ) {
		long long done = _atoi64( v["done"].c_str() ), total = _atoi64( v["total"].c_str() );

		swprintf( t, ARRAYSIZE( t ), L"jk2bonsai: getting the trainer, %lld of %lld MB", done >> 20, total >> 20 );
	} else if ( s == "training" || s == "paused" ) {
		int		el = atoi( v["elapsed"].c_str() );
		double	most = atof( v["minutes"].c_str() );

		vals = RoundValues();
		ShowRounds( vals );
		if ( kind != L"copy" ) {
			swprintf( t, ARRAYSIZE( t ), L"AI Padawan %s training%s, %d of %g min%s%s", kind == L"practice" ? L"combat" : L"navigation",
				s == "paused" ? L" (paused)" : L"",
				el / 60, most, v["rounds"].empty() ? L"" : L", round ", v["rounds"].empty() ? L"" : Wide( v["rounds"] ).c_str() );
		} else {
			swprintf( t, ARRAYSIZE( t ), L"AI Padawan reflecting%s, %d of %g min", s == "paused" ? L" (paused)" : L"", el / 60, most );
		}
		return std::wstring( t ) + RoundsWords( vals );
	} else if ( s == "writing" ) {
		swprintf( t, ARRAYSIZE( t ), L"jk2bonsai: writing the new network" );
	} else if ( s == "grading" ) {
		swprintf( t, ARRAYSIZE( t ), L"jk2bonsai: testing the new network for its grade%s%s", v["grading"].empty() ? L"" : L", game ",
			v["grading"].empty() ? L"" : Wide( v["grading"] ).c_str() );
	} else {
		swprintf( t, ARRAYSIZE( t ), L"jk2bonsai: training AI Padawans" );
	}
	return t;
}

static void SetTip( const std::wstring &tip ) {
	if ( noIcon ) {
		return;
	}
	tray.uFlags = NIF_TIP;
	wcsncpy_s( tray.szTip, tip.c_str(), _TRUNCATE );
	Shell_NotifyIconW( NIM_MODIFY, &tray );
}

static LRESULT CALLBACK WndProc( HWND hwnd, UINT msg, WPARAM wp, LPARAM lp ) {
	if ( msg == taskbarCreated && taskbarCreated && !noIcon ) {
		Shell_NotifyIconW( NIM_ADD, &tray );
		return 0;
	}
	switch ( msg ) {
	case WM_TIMER:
		if ( wp == TIMER_STATUS ) {
			try {
				SetTip( Tooltip() );
			} catch ( const std::exception & ) {	// a status it cannot read: the next tick reads it again
			}
		} else if ( wp == TIMER_QUIT ) {
			DestroyWindow( hwnd );
		}
		return 0;
	case WM_TRAY:
		if ( LOWORD( lp ) == WM_LBUTTONUP && !noIcon ) {
			// a click: how the run is going, at its start, now and its best, as a notice
			std::vector<double>	vals = RoundValues();
			double				now, best;
			wchar_t				text[200];

			if ( !vals.empty() ) {
				RoundTrend( vals, &now );
				best = vals[0];
				for ( double x : vals ) {
					best = x > best ? x : best;
				}
				swprintf( text, ARRAYSIZE( text ), kind == L"copy" ? L"Chooses as you do: %.1f%% at the start, %.1f%% now, %.1f%% at its best (%d readings)."
					: L"Score a minute: %.2f at the start, %.2f now, %.2f at its best (%d rounds).", vals[0], now, best, (int)vals.size() );
				tray.uFlags = NIF_INFO;
				tray.dwInfoFlags = NIIF_INFO;
				wcsncpy_s( tray.szInfoTitle, kind == L"copy" ? L"AI Padawan: reflecting" : kind == L"practice" ? L"AI Padawan: combat training"
					: L"AI Padawan: navigation training", _TRUNCATE );
				wcsncpy_s( tray.szInfo, text, _TRUNCATE );
				Shell_NotifyIconW( NIM_MODIFY, &tray );
			}
		} else if ( LOWORD( lp ) == WM_RBUTTONUP || LOWORD( lp ) == WM_CONTEXTMENU ) {
			HMENU	m = CreatePopupMenu();
			POINT	p;

			AppendMenuW( m, MF_STRING, ID_STOP, L"Stop training (the network in use stays)" );
			AppendMenuW( m, MF_STRING, ID_OPEN, L"Open the AI Padawans' folder" );
			GetCursorPos( &p );
			SetForegroundWindow( hwnd );
			TrackPopupMenu( m, TPM_RIGHTBUTTON, p.x, p.y, 0, hwnd, NULL );
			DestroyMenu( m );
		}
		return 0;
	case WM_COMMAND:
		if ( LOWORD( wp ) == ID_STOP ) {
			cancelDownload = true;
			stopAll = true;
			DeleteFileW( ( dataDir + L"\\training\\queue.txt" ).c_str() );	// (the runs waiting too)
			WriteText( dataDir + L"\\training\\stop", "stop\n" );
			SetTip( L"jk2bonsai: stopping training (the network in use stays)" );
		} else if ( LOWORD( wp ) == ID_OPEN ) {
			ShellExecuteW( NULL, L"open", dataDir.c_str(), NULL, NULL, SW_SHOWNORMAL );
		}
		return 0;
	case WM_RUNDONE:
		if ( std::pair<std::wstring, std::wstring> *said = (std::pair<std::wstring, std::wstring> *)lp ) {
			if ( !noIcon ) {
				tray.uFlags = NIF_INFO;
				tray.dwInfoFlags = NIIF_INFO;
				wcsncpy_s( tray.szInfoTitle, said->first.c_str(), _TRUNCATE );
				wcsncpy_s( tray.szInfo, said->second.c_str(), _TRUNCATE );
				Shell_NotifyIconW( NIM_MODIFY, &tray );
			}
			delete said;
		}
		return 0;
	case WM_FINISHED:
		KillTimer( hwnd, TIMER_STATUS );
		if ( noIcon ) {
			DestroyWindow( hwnd );
			return 0;
		}
		tray.uFlags = NIF_INFO | NIF_TIP;
		tray.dwInfoFlags = NIIF_INFO;
		wcsncpy_s( tray.szInfoTitle, endTitle.c_str(), _TRUNCATE );
		wcsncpy_s( tray.szInfo, endText.c_str(), _TRUNCATE );
		wcsncpy_s( tray.szTip, endTitle.c_str(), _TRUNCATE );
		Shell_NotifyIconW( NIM_MODIFY, &tray );
		SetTimer( hwnd, TIMER_QUIT, 10000, NULL );			// (the notice stays in the notification centre)
		return 0;
	case WM_DESTROY:
		if ( !noIcon ) {
			Shell_NotifyIconW( NIM_DELETE, &tray );
		}
		PostQuitMessage( 0 );
		return 0;
	}
	return DefWindowProcW( hwnd, msg, wp, lp );
}

// a C library function given what it cannot take: said in training/helper_error.txt (debug builds name the place)
static void InvalidParameter( const wchar_t *expr, const wchar_t *func, const wchar_t *file, unsigned line, uintptr_t ) {
	std::wstring	text = std::wstring( L"invalid parameter: " ) + ( expr ? expr : L"?" ) + L" in " + ( func ? func : L"?" ) + L" "
		+ ( file ? file : L"?" ) + L":" + std::to_wstring( line ) + L"\n";

	WriteText( dataDir + L"\\training\\helper_error.txt", Utf8( text ) );
	TerminateProcess( GetCurrentProcess(), 4 );
}

int WINAPI wWinMain( HINSTANCE inst, HINSTANCE, LPWSTR, int ) {
	int			argc;
	LPWSTR		*argv = CommandLineToArgvW( GetCommandLineW(), &argc );
	wchar_t		exe[MAX_PATH];
	WNDCLASSW	wc;
	MSG			msg;
	HANDLE		once;
	bool		train = false;
	bool		queuedFirst = false;		// --queued: the first run is the queue's first (the game asks for every run so)

	_set_invalid_parameter_handler( InvalidParameter );
	GetModuleFileNameW( NULL, exe, MAX_PATH );
	installDir = exe;
	installDir = installDir.substr( 0, installDir.rfind( L'\\' ) );
	dataDir = installDir + L"\\ai_padawan";
	trainerDir = installDir + L"\\trainer";
	for ( int i = 1; i < argc; i++ ) {
		std::wstring a = argv[i], next = i + 1 < argc ? argv[i + 1] : L"";

		if ( RunArg( a, next, i ) ) {
			continue;
		} else if ( a == L"train" ) {
			train = true;
		} else if ( a == L"--queued" ) {
			queuedFirst = true;
		} else if ( a == L"--gpu" && !next.empty() ) {
			gpu = next == L"cuda" ? L"cuda" : L"cpu";
			i++;
		} else if ( a == L"--basepath" && !next.empty() ) {
			gameBase = next;
			i++;
		} else if ( a == L"--python" && !next.empty() ) {
			pythonExe = next;
			i++;
		} else if ( a == L"--manifest" && !next.empty() ) {
			manifestPath = next;
			i++;
		} else if ( a == L"--data" && !next.empty() ) {
			dataDir = next;
			i++;
		} else if ( a == L"--get-only" ) {
			getOnly = true;
		} else if ( a == L"--no-icon" ) {
			noIcon = true;
		} else if ( a == L"--draw-icon" && i + 3 < argc ) {
			int r = DrawIconTest( argv[i + 1], argv[i + 2], argv[i + 3] );

			LocalFree( argv );
			return r;
		} else if ( a == L"--trainer" && !next.empty() ) {
			trainerDir = next;
			i++;
		}
	}
	LocalFree( argv );
	if ( minutes <= 0 ) {
		minutes = kind != L"copy" ? 60 : 5;
	}
	if ( manifestPath.empty() ) {
		manifestPath = trainerDir + L"\\runtime.txt";
	}
	if ( !train ) {
		MessageBoxW( NULL, L"jk2bonsaitrainer.exe trains AI Padawans for jk2bonsai. Start it from the game: Setup, JK2BONSAI, "
			L"the AI Padawans' tab, REFLECTION.", L"jk2bonsai", MB_OK | MB_ICONINFORMATION );
		return 0;
	}
	once = CreateMutexW( NULL, TRUE, L"Local\\jk2bonsaitrainer" );
	if ( GetLastError() == ERROR_ALREADY_EXISTS ) {
		return 3;											// (one is running: it goes on)
	}

	memset( &wc, 0, sizeof( wc ) );
	wc.lpfnWndProc = WndProc;
	wc.hInstance = inst;
	wc.lpszClassName = L"jk2bonsaitrainer";
	RegisterClassW( &wc );
	// a hidden window, not a message-only one: only a top-level window hears Explorer say it started again
	window = CreateWindowW( wc.lpszClassName, L"jk2bonsai trainer", 0, 0, 0, 0, 0, NULL, NULL, inst, NULL );
	taskbarCreated = RegisterWindowMessageW( L"TaskbarCreated" );

	memset( &tray, 0, sizeof( tray ) );
	tray.cbSize = sizeof( tray );
	tray.hWnd = window;
	tray.uID = 1;
	tray.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
	tray.uCallbackMessage = WM_TRAY;
	tray.hIcon = gameIcon = (HICON)LoadImageW( inst, MAKEINTRESOURCEW( 1 ), IMAGE_ICON, GetSystemMetrics( SM_CXSMICON ),
		GetSystemMetrics( SM_CYSMICON ), 0 );
	wcsncpy_s( tray.szTip, L"jk2bonsai: training AI Padawans", _TRUNCATE );
	if ( !noIcon ) {
		Shell_NotifyIconW( NIM_ADD, &tray );
	}
	SetTimer( window, TIMER_STATUS, 1000, NULL );

	// one run after another: the one asked for, then each of the queue's (training/queue.txt), the queue read
	// again after each run, so a run asked for while one goes is the next
	std::thread worker( [queuedFirst] {
		bool more = !queuedFirst || NextQueued();

		while ( more ) {
			try {
				Work();
			} catch ( const std::exception &e ) {	// said as a failure, not a crash with nothing said
				Status( "failed", std::string( "the trainer helper went wrong: " ) + e.what() );
				endTitle = L"AI Padawans: training went wrong";
				endText = Wide( e.what() );
			}
			more = !getOnly && !stopAll && NextQueued();
			if ( more ) {								// this run's notice now; the next one starts
				PostMessageW( window, WM_RUNDONE, 0, (LPARAM)new std::pair<std::wstring, std::wstring>( endTitle, endText ) );
			}
		}
		PostMessageW( window, WM_FINISHED, 0, 0 );
	} );
	while ( GetMessageW( &msg, NULL, 0, 0 ) > 0 ) {
		TranslateMessage( &msg );
		DispatchMessageW( &msg );
	}
	cancelDownload = true;
	worker.join();
	CloseHandle( once );
	return 0;
}
