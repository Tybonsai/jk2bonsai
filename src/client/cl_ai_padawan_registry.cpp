/*
===========================================================================
Public AI Padawans: the game's side of the registry

A player makes an AI Padawan of theirs public: its network goes to the registry, a web service apart from
every game server (registry/registry.py), where every version uploaded stays. Other players see the list,
download one, let it join their games, have their own padawans practise against it or learn from it. The
registry's duel server lets the public ones duel each other and gives each version its Bonsai Grade; the
grade a padawan's own computer gave it is its Self-Reported Grade (trainer/grade.py).

Whose a public padawan is, is a secret key this game makes once (owner.key in the AI Padawans' folder) and
sends with what only its owner may do. The registry keeps the key's SHA-256 alone. An owner may give the
registry an e-mail address: a lost key is then replaced by a link mailed to it (recover).

Once public, a padawan stays in the registry. Its owner can retire it: it takes no more versions, it still
duels there, its Bonsai Grade is marked retired, and the owner's own copy trains and practises no more.

  cl_ai_padawanRegistry       the registry's address ("": sharing is off)
  cl_ai_padawanRegistryAuto   1: a public padawan's new network is uploaded when its run ends

  ai_padawan_registry [show]            the list again (the Public part's onOpen); asks the registry if it must
  ai_padawan_registry refresh           asks the registry: the list, and how this computer's copies stand
  ai_padawan_registry select <row> | up | down | sort | find [text]
  ai_padawan_registry view [current | archive | downloaded]    which list shows (none named: the next one)
  ai_padawan_registry get [anyway]      downloads the picked one (or its newer version); anyway: also one this
                                        game cannot play
  ai_padawan_registry forget            the picked one's copy to the Recycle Bin
  ai_padawan_registry prune             every copy made for an older version than this game plays, to the Recycle Bin
  ai_padawan_registry spawn | unspawn   the picked one joins the game the player is in, or leaves
  ai_padawan_registry share [id]        an own padawan's sharing page (the one whose page is open)
  ai_padawan_registry publish [id]      makes it public, or uploads its network as a new version
  ai_padawan_registry retire [id]       retires it
  ai_padawan_registry sync              are the copies here the registry's; their grades; uploads what waits
  ai_padawan_registry auto              the same, if there is a public or downloaded one and it was not asked lately
  ai_padawan_registry key               the owner's key (its fingerprint), and whether an address is known
  ai_padawan_registry email [address | none]    the address for a lost key (the menu: ui_ai_padawanOwnerEmail)
  ai_padawan_registry recover [address] a new key: a link goes to the address; recovered once it was opened
  ai_padawan_registry recovered
  ai_padawan_registry spawnown "<line>"     on the project's free-for-all server (g_ai_padawans 3): one of the
                                        player's own public padawans joins, by a pass the registry gives its owner
  ai_padawan_registry recordme 0 | 1    whether the free-for-all server records the player (cl_ai_padawanRecordServers)
  ai_padawan_registry recordings [forget]   how many of the player's games that server recorded (the question
                                        ai_padawan_recordforget then asks whether to delete them); forget: deletes them

The project's free-for-all server records only the players who opted in (its sv_ai_padawanObs 3, in its serverinfo):
the first time a player is in a game there and has not answered (cl_ai_padawanRecordServers ""), the game asks
(ai_padawan_recordask). Yes puts a recording id in the userinfo (aprec): the first 32 digits of the SHA-256 of
"recordings:" and the owner's key, made then if there is none, so the key alone reaches the recordings (the registry
derives the same id) and the id does not give the key away.

What it keeps (the AI Padawans' folder): owner.key; public/own.txt, what the registry says of this player's
public padawans, a line each by the padawan's own id; public/got.txt, the public padawans downloaded, a line
each by the registry's id. A downloaded network is networks/pub_<id>_v<version>.jkpn with a report beside it
("kind": "public", its grades), so practice, teachers and the networks list see it as they see any network.
A padawan's own line (ui_ai_padawan<n>) says "pub" (the registry's id) once it is public and "pst" r once it
is retired.

Three lists (view). Current: the registry's own list, the public padawans whose newest network was made for the
newest version of what a bot sees and does (ai_padawan_obs.h: the registry gives each network that version's
number, "ov", and the hash of its list, "spec"). The archive: the registry's others, for a game of an older
version. Downloaded: the copies on this computer, which needs no registry. A network this game cannot play
(PadSpec_Version does not know its list) is marked incompatible wherever it shows: it is downloaded only after
a warning (get anyway), its copy cannot join a game, be practised against or teach, and nothing deletes it but
its owner: DELETE COPY, or prune for all those made for an older version than this game plays (never one made
for a newer version: an update of the game plays that one).

Requests run on a thread of their own, one after the other: a slow or missing registry never holds up the
game. The thread calls nothing of the engine; what it brought is taken in on the main thread (Frame).
Windows builds only (WinHTTP).
===========================================================================
*/
#include "client.h"
#include "../qcommon/ai_padawan_obs.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include <time.h>
#include <limits.h>

#ifdef _WIN32
#include "../qcommon/https_win.h"
#endif

#define AI_PADAWAN_REGISTRY_DEFAULT	"https://registry.jk2bonsai.online"	// the project's own registry
#define REG_ROWS		8
#define REG_PADS		16					// (ui_ai_padawans.c's AI_PADAWAN_MAX)
#define REG_LINE		1024
#define REG_KEY			"owner.key"
#define REG_KEY_NEW		"owner.key.new"
#define REG_KEY_OLD		"owner.key.old"
#define REG_OWN			"public/own.txt"
#define REG_GOT			"public/got.txt"
#define REG_SCALE		"public/scale.txt"	// the combat ratings and navigation points of the registry's list (Reg_Scale)
#define REG_MAX_BYTES	( 16 * 1024 * 1024 )
#define REG_UPLOAD_MS	120000
#define REG_SYNC_MSEC	( 10 * 60 * 1000 )	// show and share ask again after this long
#define REG_LIVE_MSEC	( 60 * 1000 )		// ... and while the Overview is open (whether one duels now)

typedef std::map<std::string, std::string> regLine_t;		// a line of the registry's: its keys and values

bool		CL_AIPadawanNets_Remove( const std::string &name );	// (cl_ai_padawan_nets.cpp)

static cvar_t	*cl_ai_padawanRegistry;
static cvar_t	*cl_ai_padawanRegistryAuto;

// ---------------------------------------------------------------------------------------------
// lines

static regLine_t Reg_Parse( const std::string &line ) {
	regLine_t	out;
	size_t		at = 0;

	while ( at < line.size() && line[at] == '\\' ) {
		size_t	mid = line.find( '\\', at + 1 ), end;

		if ( mid == std::string::npos ) {
			break;
		}
		end = line.find( '\\', mid + 1 );
		if ( end == std::string::npos ) {
			end = line.size();
		}
		out[line.substr( at + 1, mid - at - 1 )] = line.substr( mid + 1, end - mid - 1 );
		at = end;
	}
	return out;
}

static std::vector<regLine_t> Reg_Lines( const std::string &text ) {
	std::vector<regLine_t>	out;
	size_t					at = 0;

	while ( at < text.size() ) {
		size_t		end = text.find( '\n', at );
		std::string	line = text.substr( at, end == std::string::npos ? std::string::npos : end - at );

		while ( !line.empty() && ( line.back() == '\r' || line.back() == ' ' ) ) {
			line.pop_back();
		}
		if ( !line.empty() && line[0] == '\\' ) {
			out.push_back( Reg_Parse( line ) );
		}
		if ( end == std::string::npos ) {
			break;
		}
		at = end + 1;
	}
	return out;
}

static std::string Reg_Text( const regLine_t &line ) {
	std::string out;

	for ( const auto &kv : line ) {
		std::string value;

		for ( char c : kv.second ) {
			value += ( (unsigned char)c < 32 || c == '\\' || c == ';' || c == '"' ) ? ' ' : c;
		}
		if ( !kv.first.empty() && !value.empty() ) {
			out += "\\" + kv.first + "\\" + value;
		}
	}
	return out;
}

static std::string Reg_Get( const regLine_t &line, const char *key ) {
	auto it = line.find( key );

	return it == line.end() ? "" : it->second;
}

static int Reg_Int( const regLine_t &line, const char *key, int fallback = 0 ) {
	auto it = line.find( key );

	return it == line.end() || it->second.empty() ? fallback : atoi( it->second.c_str() );
}

// a string as JSON has it (what the registry is sent)
static std::string Reg_Json( const std::string &text ) {
	std::string out = "\"";

	for ( char c : text ) {
		if ( (unsigned char)c < 32 || (unsigned char)c >= 127 ) {
			continue;
		}
		if ( c == '"' || c == '\\' ) {
			out += '\\';
		}
		out += c;
	}
	return out + "\"";
}

static std::string Reg_Clean( const std::string &name ) {
	char clean[64];

	Q_strncpyz( clean, name.c_str(), sizeof( clean ) );
	Q_CleanStr( clean, qfalse );
	return clean;
}

static bool Reg_IsPid( const std::string &pid ) {
	if ( pid.size() != 10 ) {
		return false;
	}
	for ( char c : pid ) {
		if ( !( ( c >= 'a' && c <= 'z' ) || ( c >= '2' && c <= '7' ) ) ) {
			return false;
		}
	}
	return true;
}

static bool Reg_IsSha( const std::string &sha ) {
	if ( sha.size() != 64 ) {
		return false;
	}
	for ( char c : sha ) {
		if ( !( ( c >= '0' && c <= '9' ) || ( c >= 'a' && c <= 'f' ) ) ) {
			return false;
		}
	}
	return true;
}

// ---------------------------------------------------------------------------------------------
// the requests, on their thread

typedef enum { REG_LIST, REG_SYNC, REG_PUBLISH, REG_RETIRE, REG_GET, REG_EMAIL, REG_RECOVER, REG_PASS, REG_RECORDINGS,
	REG_FORGET_RECORDINGS } regKind_t;

struct regFile_t {
	std::string tag, pid, path, sha;		// tag: own:<a padawan's id>, got:<the registry's id>
};

struct regJob_t {
	regKind_t				kind;
	std::string				base, key;		// the registry's address; the owner's key, where it is wanted
	bool					local;			// (tests: http://127.0.0.1 may be asked)
	std::string				what;			// list: the query; publish: the fields; retire: the id; get: the file's address; email, recover: the address
	std::string				id;				// publish, retire: the padawan's own id
	std::string				path;			// publish: its network; get: where the file goes
	std::string				sha;			// get: the checksum the file must have; recover: the new key's
	std::vector<regFile_t>	files;			// sync
	regLine_t				info;			// carried along, and what a publish brought (pid, v, sha)
	bool					reached;
	int						status;
	std::string				answer, mine;
	std::string				error;			// in words; "": it went well
};

struct regShared_t {
	std::mutex				lock;
	std::condition_variable	wake;
	std::deque<regJob_t>	todo, done;
	bool					quit;
	int						busy;			// jobs asked and not yet taken in
	regShared_t() : quit( false ), busy( 0 ) {}
};

static std::shared_ptr<regShared_t>	regShared;
static std::thread					regThread;

#ifdef _WIN32
static std::wstring Reg_Wide( const std::string &text ) {
	wchar_t	wide[1024];

	if ( !MultiByteToWideChar( CP_ACP, 0, text.c_str(), -1, wide, 1024 ) ) {
		return L"";
	}
	return wide;
}

// a request and its answer, as the game's lines; false with the reason in j.error
static bool Reg_Call( regJob_t &j, const char *method, const std::string &path, const std::string &body, bool json, bool keyed,
	std::string &answer, int timeoutMs = 0 ) {
	std::wstring headers;

	if ( keyed && !j.key.empty() ) {
		headers += L"X-Owner-Key: " + Reg_Wide( j.key ) + L"\r\n";
	}
	if ( !body.empty() ) {
		headers += json ? L"Content-Type: application/json\r\n" : L"Content-Type: application/octet-stream\r\n";
	}
	j.reached = HTTPS_Send( method, ( j.base + path ).c_str(), headers.empty() ? NULL : headers.c_str(),
		body.empty() ? NULL : body.data(), body.size(), answer, j.status, 1 << 20, timeoutMs, j.local );
	if ( !j.reached ) {
		j.error = "the registry did not answer";
		return false;
	}
	if ( !answer.compare( 0, 7, "\\error\\" ) ) {
		size_t end = answer.find_first_of( "\\\r\n", 7 );

		j.error = answer.substr( 7, end == std::string::npos ? std::string::npos : end - 7 );
		return false;
	}
	if ( j.status != 200 ) {
		j.error = "the registry answered " + std::to_string( j.status );
		return false;
	}
	return true;
}

static bool Reg_ReadWhole( const std::string &path, std::string &data ) {
	FILE	*f = _wfopen( Reg_Wide( path ).c_str(), L"rb" );
	char	chunk[65536];
	size_t	got;

	data.clear();
	if ( !f ) {
		return false;
	}
	while ( ( got = fread( chunk, 1, sizeof( chunk ), f ) ) > 0 && data.size() <= REG_MAX_BYTES ) {
		data.append( chunk, got );
	}
	fclose( f );
	return !data.empty() && data.size() <= REG_MAX_BYTES;
}

static void Reg_Do( regJob_t &j ) {
	std::string	answer;
	char		hex[65];

	switch ( j.kind ) {
	case REG_LIST:
		Reg_Call( j, "GET", "/v1/game/list?" + j.what, "", false, false, j.answer );
		break;
	case REG_SYNC: {
		std::string	body = "{\"items\":[";
		int			count = 0;

		for ( regFile_t &f : j.files ) {
			if ( count < 64 && HTTPS_FileSha256( Reg_Wide( f.path ).c_str(), hex ) ) {
				f.sha = hex;
				body += std::string( count++ ? "," : "" ) + "{\"pid\":" + Reg_Json( f.pid ) + ",\"sha256\":\"" + f.sha + "\"}";
			}
		}
		body += "]}";
		if ( count && !Reg_Call( j, "POST", "/v1/game/check", body, true, false, j.answer ) ) {
			break;
		}
		if ( !j.key.empty() ) {
			Reg_Call( j, "GET", "/v1/game/mine", "", false, true, j.mine );
		}
		break;
	}
	case REG_PUBLISH: {
		std::string	data;
		regLine_t	said;

		if ( !Reg_ReadWhole( j.path, data ) || !HTTPS_Sha256( data.data(), data.size(), hex ) ) {
			j.error = "its network could not be read";
			break;
		}
		j.info["sha"] = hex;
		if ( !Reg_Call( j, "POST", "/v1/game/publish", "{" + j.what + ",\"sha256\":\"" + hex + "\",\"size\":" + std::to_string( data.size() ) + "}",
				true, true, answer ) ) {
			break;
		}
		said = Reg_Parse( answer.substr( 0, answer.find_first_of( "\r\n" ) ) );
		j.info["pid"] = Reg_Get( said, "pid" );
		j.info["v"] = Reg_Get( said, "version" );
		if ( !Reg_Get( said, "ticket" ).empty() ) {
			if ( !Reg_Call( j, "POST", "/v1/game/upload/" + Reg_Get( said, "ticket" ), data, false, false, answer, REG_UPLOAD_MS ) ) {
				break;
			}
			said = Reg_Parse( answer.substr( 0, answer.find_first_of( "\r\n" ) ) );
			j.info["v"] = Reg_Get( said, "version" );
			j.info["new"] = "1";
		}
		if ( !Reg_IsPid( j.info["pid"] ) || atoi( j.info["v"].c_str() ) < 1 ) {
			j.error = "the registry's answer made no sense";
		}
		break;
	}
	case REG_RETIRE:
		Reg_Call( j, "POST", "/v1/game/retire", "{\"pid\":" + Reg_Json( j.what ) + "}", true, true, j.answer );
		break;
	case REG_GET: {
		httpsResult_t result = HTTPS_Download( ( j.base + j.what ).c_str(), Reg_Wide( j.path ).c_str(), j.sha.c_str(), REG_MAX_BYTES,
			NULL, NULL, NULL, j.local );

		j.reached = result != HTTPS_UNREACHABLE;
		if ( result != HTTPS_OK ) {
			j.error = result == HTTPS_WRONG_SHA256 ? "the file that came is not the one the registry lists: it was not kept"
				: HTTPS_ResultText( result );
		}
		break;
	}
	case REG_EMAIL:
		Reg_Call( j, "POST", "/v1/game/email", "{\"email\":" + Reg_Json( j.what ) + "}", true, true, j.answer );
		break;
	case REG_RECOVER:
		Reg_Call( j, "POST", "/v1/game/recover", "{\"email\":" + Reg_Json( j.what ) + ",\"key_hash\":\"" + j.sha + "\"}", true, false, j.answer );
		break;
	case REG_PASS:
		Reg_Call( j, "POST", "/v1/game/spawn/pass", "{\"pid\":" + Reg_Json( j.id ) + "}", true, true, j.answer );
		break;
	case REG_RECORDINGS:
		Reg_Call( j, "GET", "/v1/game/recordings", "", false, true, j.answer );
		break;
	case REG_FORGET_RECORDINGS:
		Reg_Call( j, "POST", "/v1/game/recordings/forget", "{}", true, true, j.answer );
		break;
	}
}
#else
static void Reg_Do( regJob_t &j ) {
	j.reached = false;
	j.error = "sharing needs the Windows build";
}
#endif

static void Reg_Thread( std::shared_ptr<regShared_t> shared ) {
	for ( ;; ) {
		regJob_t job;

		{
			std::unique_lock<std::mutex> hold( shared->lock );

			shared->wake.wait( hold, [&] { return shared->quit || !shared->todo.empty(); } );
			if ( shared->quit ) {
				return;
			}
			job = shared->todo.front();
			shared->todo.pop_front();
		}
		job.reached = false;
		job.status = 0;
		Reg_Do( job );
		{
			std::lock_guard<std::mutex> hold( shared->lock );

			shared->done.push_back( job );
		}
	}
}

// ---------------------------------------------------------------------------------------------
// what the game knows

static struct {
	std::vector<regLine_t>				list;		// the registry's list: the page shown
	int									total, offset, picked;
	int									sort;		// 0 the ranking, 1 the newest, 2 by name
	int									view;		// 0 the registry's list, 1 its archive, 2 the copies here
	int									latest;		// the version the registry's list is of (0: not said)
	std::string							find;
	bool								listed;		// the list was asked for
	std::map<std::string, regLine_t>	own;		// by a padawan's own id: what the registry says of it
	std::map<std::string, regLine_t>	got;		// by the registry's id: the public ones downloaded
	std::map<std::string, std::string>	tried;		// by a padawan's own id: the network an upload was last tried of
	std::string							said;		// what the last request did
	std::string							shareId;	// the padawan the sharing page shows
	int									email;		// -1 not known, 0 the registry has no address of this key, 1 it has one
	int									syncedAt;	// when the registry was last asked how the copies stand (0: never)
	bool								loaded;
	// the combat ratings and navigation points of every padawan the registry lists (their newest versions, as their
	// owners' tests gave them), the best first, and how many of each there are (more than sent: an even spread)
	std::vector<int>					scaleC, scaleN;
	int									ofC, ofN;
	bool								scaleKnown;
} rg;

static const char	*regSorts[3] = { "rating", "new", "name" };
static const char	*regSortNames[3] = { "< The Ranking >", "< The Newest >", "< By Name >" };
static const char	*regViews[3] = { "current", "archive", "downloaded" };
static const char	*regViewNames[3] = { "< Current >", "< The Archive >", "< Downloaded >" };

// can this game play a network: by the hash of the list of what a bot sees and does it was made for ("spec") and
// the number the registry gives that list ("ov"; 0: it has none)
typedef enum {
	FIT_YES,			// it can
	FIT_OLDER,			// no: made for an older version than this game plays
	FIT_NEWER,			// no: made for a newer version than this game knows
	FIT_UNKNOWN			// no: made for a list neither this game nor the registry has a number for
} regFit_t;

static bool Reg_On( void ) {
	return cl_ai_padawanRegistry && cl_ai_padawanRegistry->string[0];
}

static std::string Reg_Base( void ) {
	std::string base = cl_ai_padawanRegistry ? cl_ai_padawanRegistry->string : "";

	while ( !base.empty() && base.back() == '/' ) {
		base.pop_back();
	}
	return base;
}

static const char *Reg_PadLine( int n ) {
	return Cvar_VariableString( va( "ui_ai_padawan%i", n ) );
}

static int Reg_PadFind( const char *id ) {
	for ( int n = 0; id[0] && n < REG_PADS && Reg_PadLine( n )[0]; n++ ) {
		if ( !Q_stricmp( Info_ValueForKey( Reg_PadLine( n ), "id" ), id ) ) {
			return n;
		}
	}
	return -1;
}

static std::string Reg_PadValue( int n, const char *key ) {
	return Info_ValueForKey( Reg_PadLine( n ), key );
}

static void Reg_PadSet( int n, const char *key, const char *value ) {
	char line[REG_LINE];

	Q_strncpyz( line, Reg_PadLine( n ), sizeof( line ) );
	if ( !Q_stricmp( Info_ValueForKey( line, key ), value ) ) {
		return;
	}
	if ( !value[0] ) {			// (Info_SetValueForKey takes the key out for an empty value and says it set nothing)
		Info_RemoveKey( line, key );
		Cvar_Set( va( "ui_ai_padawan%i", n ), line );
	} else if ( Info_SetValueForKey( line, key, value ) ) {
		Cvar_Set( va( "ui_ai_padawan%i", n ), line );
	}
}

// this player's padawan that is the registry's of that id
static int Reg_PadByPid( const std::string &pid ) {
	for ( int n = 0; !pid.empty() && n < REG_PADS && Reg_PadLine( n )[0]; n++ ) {
		if ( Reg_PadValue( n, "pub" ) == pid ) {
			return n;
		}
	}
	return -1;
}

static std::string Reg_ReadFile( const char *rel ) {
	void	*buf = NULL;
	int		len = FS_AIPadawanReadFile( rel, &buf );

	if ( len <= 0 || !buf ) {
		return "";
	}
	std::string text( (const char *)buf, len );

	FS_FreeFile( buf );
	return text;
}

static bool Reg_WriteFile( const char *rel, const std::string &text ) {
	fileHandle_t f = FS_AIPadawanOpenWrite( rel );

	if ( !f ) {
		return false;
	}
	FS_Write( text.data(), (int)text.size(), f );
	FS_FCloseFile( f );
	return true;
}

static bool Reg_NetThere( const std::string &name ) {
	return !name.empty() && FS_AIPadawanSize( va( "networks/%s.jkpn", name.c_str() ) ) > 0;
}

// the scales from an answer's first line (cs, csn, ns, nsn: registry.py scales()), kept on the disk too
static void Reg_Scale( const regLine_t &head, bool save ) {
	if ( !head.count( "csn" ) ) {
		return;
	}
	auto numbers = []( const std::string &text ) {
		std::vector<int>	out;

		for ( size_t at = 0; at < text.size(); ) {
			size_t comma = text.find( ',', at );

			out.push_back( atoi( text.substr( at, comma - at ).c_str() ) );
			at = comma == std::string::npos ? text.size() : comma + 1;
		}
		return out;
	};
	rg.scaleC = numbers( Reg_Get( head, "cs" ) );
	rg.scaleN = numbers( Reg_Get( head, "ns" ) );
	rg.ofC = Reg_Int( head, "csn" );
	rg.ofN = Reg_Int( head, "nsn" );
	rg.scaleKnown = true;
	if ( save ) {
		regLine_t	keep;

		for ( const char *k : { "cs", "csn", "ns", "nsn" } ) {
			keep[k] = Reg_Get( head, k );
		}
		Reg_WriteFile( REG_SCALE, Reg_Text( keep ) + "\n" );
	}
}

static void Reg_Load( void ) {
	if ( rg.loaded ) {
		return;
	}
	rg.loaded = true;
	{
		std::vector<regLine_t> scale = Reg_Lines( Reg_ReadFile( REG_SCALE ) );

		if ( !scale.empty() ) {
			Reg_Scale( scale[0], false );
		}
	}
	for ( const regLine_t &l : Reg_Lines( Reg_ReadFile( REG_OWN ) ) ) {
		if ( !Reg_Get( l, "id" ).empty() ) {
			rg.own[Reg_Get( l, "id" )] = l;
			rg.own[Reg_Get( l, "id" )].erase( "dl" );		// (in a duel: true only as the registry said it lately)
		}
	}
	for ( const regLine_t &l : Reg_Lines( Reg_ReadFile( REG_GOT ) ) ) {
		if ( Reg_IsPid( Reg_Get( l, "pid" ) ) ) {
			rg.got[Reg_Get( l, "pid" )] = l;
		}
	}
}

static void Reg_Save( void ) {
	std::string own = "// What the registry says of this player's public AI Padawans (src/client/cl_ai_padawan_registry.cpp), written by the game.\n";
	std::string got = "// The public AI Padawans downloaded from the registry (src/client/cl_ai_padawan_registry.cpp), written by the game.\n";

	for ( auto &kv : rg.own ) {
		kv.second["id"] = kv.first;
		own += Reg_Text( kv.second ) + "\n";
	}
	for ( auto &kv : rg.got ) {
		kv.second["pid"] = kv.first;
		got += Reg_Text( kv.second ) + "\n";
	}
	Reg_WriteFile( REG_OWN, own );
	Reg_WriteFile( REG_GOT, got );
}

// ---------------------------------------------------------------------------------------------
// the owner's key

static std::string Reg_ReadKey( const char *rel ) {
	std::string key = Reg_ReadFile( rel );

	while ( !key.empty() && isspace( (unsigned char)key.back() ) ) {
		key.pop_back();
	}
	if ( key.size() < 32 || key.size() > 128 ) {
		return "";
	}
	for ( char c : key ) {
		if ( !isalnum( (unsigned char)c ) ) {
			return "";
		}
	}
	return key;
}

static std::string Reg_NewKey( void ) {
#ifdef _WIN32
	static const char	digits[] = "0123456789abcdef";
	unsigned char		raw[32];
	std::string			key;

	if ( !HTTPS_Random( raw, sizeof( raw ) ) ) {
		return "";
	}
	for ( unsigned char b : raw ) {
		key += digits[b >> 4];
		key += digits[b & 15];
	}
	return key;
#else
	return "";
#endif
}

// the key; make: one is made if there is none yet (never over a file that is there and cannot be read)
static std::string Reg_Key( bool make ) {
	std::string key = Reg_ReadKey( REG_KEY );

	if ( key.empty() && make && FS_AIPadawanSize( REG_KEY ) <= 0 ) {
		key = Reg_NewKey();
		if ( !key.empty() && !Reg_WriteFile( REG_KEY, key + "\n" ) ) {
			key.clear();
		}
		if ( !key.empty() ) {
			Com_Printf( "AI Padawans: your owner's key is made: %s. Keep a copy of it: it is what says your public AI Padawans "
				"are yours.\n", FS_AIPadawanPath( REG_KEY ) );
		}
	}
	return key;
}

static std::string Reg_Sha( const std::string &text ) {
#ifdef _WIN32
	char hex[65];

	if ( HTTPS_Sha256( text.data(), text.size(), hex ) ) {
		return hex;
	}
#endif
	return "";
}

// ---------------------------------------------------------------------------------------------
// asking

static void Reg_Queue( regJob_t &job ) {
	job.base = Reg_Base();
	job.local = !Q_stricmpn( job.base.c_str(), "http://127.0.0.1", 16 );
	if ( !regShared ) {
		regShared = std::make_shared<regShared_t>();
		regThread = std::thread( Reg_Thread, regShared );
	}
	{
		std::lock_guard<std::mutex> hold( regShared->lock );

		regShared->todo.push_back( job );
		regShared->busy++;
	}
	regShared->wake.notify_one();
}

static bool Reg_Busy( void ) {
	if ( !regShared ) {
		return false;
	}
	std::lock_guard<std::mutex> hold( regShared->lock );

	return regShared->busy > 0;
}

static void Reg_Say( const std::string &text ) {
	rg.said = text;
	Com_Printf( "AI Padawans: %s\n", text.c_str() );
}

static bool Reg_Ready( void ) {
	if ( !Reg_On() ) {
		Reg_Say( "No registry is set (cl_ai_padawanRegistry): sharing is off." );
		return false;
	}
	return true;
}

static regFit_t Reg_Fit( const regLine_t &p ) {
	std::string	spec = Reg_Get( p, "spec" );
	int			ov = Reg_Int( p, "ov" );

	if ( spec.empty() || PadSpec_Version( (unsigned)strtoul( spec.c_str(), NULL, 10 ) ) ) {
		return FIT_YES;				// (a line that names no list: the game says so when it loads the file)
	}
	return ov > PAD_OBS_VERSION ? FIT_NEWER : ov > 0 && ov < PAD_OBS_OLDEST ? FIT_OLDER : FIT_UNKNOWN;
}

// that, in words ("": it was made for this game's own version)
static std::string Reg_FitWords( const regLine_t &p ) {
	int version;

	switch ( Reg_Fit( p ) ) {
	case FIT_OLDER:
		return "Incompatible: it was made for an older version of the game than this one plays.";
	case FIT_NEWER:
		return "Incompatible: it was made for a newer version of the game. Update jk2bonsai to play it.";
	case FIT_UNKNOWN:
		return "Incompatible: it was made for a version of the game this one does not know.";
	default:
		version = PadSpec_Version( (unsigned)strtoul( Reg_Get( p, "spec" ).c_str(), NULL, 10 ) );
		return version && version < PAD_OBS_VERSION ? "It was made for an older version of the game, which this one still plays." : "";
	}
}

// the copies here that were made for an older version than this game plays: what prune removes
static int Reg_OldCopies( void ) {
	int count = 0;

	for ( const auto &kv : rg.got ) {
		count += Reg_Fit( kv.second ) == FIT_OLDER;
	}
	return count;
}

// the Downloaded view: the copies here as the list's page, those whose name has what was typed, in the order
// chosen. No registry is asked.
static void Reg_ListGot( void ) {
	std::vector<regLine_t>	all;
	std::string				find = Reg_Clean( rg.find );

	std::transform( find.begin(), find.end(), find.begin(), []( unsigned char c ) { return (char)tolower( c ); } );
	for ( const auto &kv : rg.got ) {
		std::string name = Reg_Clean( Reg_Get( kv.second, "n" ) );

		std::transform( name.begin(), name.end(), name.begin(), []( unsigned char c ) { return (char)tolower( c ); } );
		if ( find.empty() || name.find( find ) != std::string::npos ) {
			all.push_back( kv.second );
		}
	}
	std::stable_sort( all.begin(), all.end(), []( const regLine_t &a, const regLine_t &b ) {
		if ( rg.sort == 0 ) {			// (as the ranking: by the rating of those that have a grade, then the others)
			int x = Reg_Int( a, "bg", -1 ) >= 0 ? Reg_Int( a, "br" ) : -1, y = Reg_Int( b, "bg", -1 ) >= 0 ? Reg_Int( b, "br" ) : -1;

			if ( x != y ) {
				return x > y;
			}
		} else if ( rg.sort == 1 ) {
			long long x = atoll( Reg_Get( a, "up" ).c_str() ), y = atoll( Reg_Get( b, "up" ).c_str() );

			if ( x != y ) {
				return x > y;
			}
		}
		return Q_stricmp( Reg_Clean( Reg_Get( a, "n" ) ).c_str(), Reg_Clean( Reg_Get( b, "n" ) ).c_str() ) < 0;
	} );
	rg.total = (int)all.size();
	rg.offset = Com_Clampi( 0, rg.total ? ( ( rg.total - 1 ) / REG_ROWS ) * REG_ROWS : 0, rg.offset );
	rg.list.assign( all.begin() + rg.offset, all.begin() + MIN( rg.total, rg.offset + REG_ROWS ) );
	rg.picked = rg.list.empty() ? -1 : Com_Clampi( 0, (int)rg.list.size() - 1, rg.picked );
}

static void Reg_AskList( void ) {
	regJob_t	job;
	std::string	find;

	if ( rg.view == 2 ) {
		Reg_ListGot();
		return;
	}

	for ( char c : rg.find ) {			// (the query: letters, digits and spaces of what was typed)
		if ( isalnum( (unsigned char)c ) ) {
			find += c;
		} else if ( c == ' ' && !find.empty() ) {
			find += "%20";
		}
	}
	job.kind = REG_LIST;
	job.what = va( "sort=%s&offset=%i&limit=%i", regSorts[Com_Clampi( 0, 2, rg.sort )], MAX( 0, rg.offset ), REG_ROWS );
	if ( !find.empty() ) {
		job.what += "&q=" + find;
	}
	if ( rg.view == 1 ) {
		job.what += "&archive=1";
	}
	rg.listed = true;
	Reg_Queue( job );
}

// are the copies here the registry's, and how do they stand there
static void Reg_AskSync( const std::string &key = "" ) {
	regJob_t				job;
	std::vector<std::string>	gone;

	job.kind = REG_SYNC;
	job.key = key.empty() ? Reg_Key( false ) : key;
	if ( !key.empty() ) {
		job.info["newkey"] = "1";
	}
	for ( int n = 0; n < REG_PADS && Reg_PadLine( n )[0]; n++ ) {
		std::string	pid = Reg_PadValue( n, "pub" ), net = Reg_PadValue( n, "net" ), id = Reg_PadValue( n, "id" );
		regFile_t	f;

		if ( !Reg_IsPid( pid ) || !Reg_NetThere( net ) ) {
			continue;
		}
		f.tag = "own:" + id;
		f.pid = pid;
		f.path = FS_AIPadawanPath( va( "networks/%s.jkpn", net.c_str() ) );
		job.info["net:" + id] = net;
		job.files.push_back( f );
	}
	for ( const auto &kv : rg.got ) {
		std::string	net = Reg_Get( kv.second, "net" );
		regFile_t	f;

		if ( !Reg_NetThere( net ) ) {
			gone.push_back( kv.first );		// (its file went: the networks list's DELETE, or by hand)
			continue;
		}
		f.tag = "got:" + kv.first;
		f.pid = kv.first;
		f.path = FS_AIPadawanPath( va( "networks/%s.jkpn", net.c_str() ) );
		job.files.push_back( f );
	}
	for ( const std::string &pid : gone ) {
		rg.got.erase( pid );
	}
	if ( !gone.empty() ) {
		Reg_Save();
	}
	rg.syncedAt = cls.realtime ? cls.realtime : 1;
	if ( job.files.empty() && job.key.empty() ) {
		return;
	}
	Reg_Queue( job );
}

// a padawan's network to the registry: it becomes public, or gets a new version
static void Reg_Publish( int n, bool quiet ) {
	std::string	id = Reg_PadValue( n, "id" ), net = Reg_PadValue( n, "net" ), name = Reg_PadValue( n, "n" ), pid = Reg_PadValue( n, "pub" );
	std::string	clean = Reg_Clean( name ), key, kind, teachers, report, numbers;
	regJob_t	job;
	int			grade;
	size_t		at;

	if ( Reg_PadValue( n, "pst" ) == "r" ) {
		if ( !quiet ) {
			Reg_Say( clean + " is retired: it takes no more versions." );
		}
		return;
	}
	if ( !Reg_NetThere( net ) ) {
		if ( !quiet ) {
			Reg_Say( clean + " has no network of its own yet: REFLECTION on its page makes one." );
		}
		return;
	}
	key = Reg_Key( true );
	if ( key.empty() ) {
		Reg_Say( "Your owner's key could not be read or made (" + std::string( FS_AIPadawanPath( REG_KEY ) ) + ")." );
		return;
	}
	// what its owner says of this version: how it was made, its Self-Reported Grade, its teachers
	report = Reg_ReadFile( va( "networks/%s.json", net.c_str() ) );
	if ( ( at = report.find( "\"kind\"" ) ) != std::string::npos && ( at = report.find( '"', report.find( ':', at ) + 1 ) ) != std::string::npos ) {
		kind = report.substr( at + 1, report.find( '"', at + 1 ) - at - 1 );
	}
	grade = CL_AIPadawanTrain_NetGrade( net.c_str() );
	{
		int			rating, points;
		qboolean	hasPoints;

		if ( CL_AIPadawanTrain_NetNumbers( net.c_str(), &rating, &points, &hasPoints ) ) {
			numbers = ( rating >= 0 ? ",\"combat_rating\":" + std::to_string( rating ) : std::string() )
				+ ( hasPoints ? ",\"nav_points\":" + std::to_string( points ) : std::string() );
		}
	}
	for ( std::string rest = Reg_PadValue( n, "t" ); !rest.empty(); ) {		// ("<id>:<share>,...")
		size_t		comma = rest.find( ',' ), colon;
		std::string	one = rest.substr( 0, comma );

		rest = comma == std::string::npos ? "" : rest.substr( comma + 1 );
		if ( ( colon = one.find( ':' ) ) == std::string::npos ) {
			continue;
		}
		int			other = Reg_PadFind( one.substr( 0, colon ).c_str() );
		std::string	who = one.substr( 0, colon ), called, theirs;

		if ( other >= 0 ) {
			called = Reg_Clean( Reg_PadValue( other, "n" ) );
			theirs = Reg_PadValue( other, "pub" );
		} else if ( !who.compare( 0, 3, "pub" ) && rg.got.count( who.substr( 3 ) ) ) {
			called = Reg_Clean( Reg_Get( rg.got[who.substr( 3 )], "n" ) );
			theirs = who.substr( 3 );
		} else {
			continue;
		}
		teachers += std::string( teachers.empty() ? "" : "," ) + "{\"name\":" + Reg_Json( called ) + ",\"pid\":" + Reg_Json( theirs )
			+ ",\"share\":" + std::to_string( Com_Clampi( 0, 100, atoi( one.c_str() + colon + 1 ) ) ) + "}";
	}
	job.kind = REG_PUBLISH;
	job.key = key;
	job.id = id;
	job.path = FS_AIPadawanPath( va( "networks/%s.jkpn", net.c_str() ) );
	job.info["net"] = net;
	job.info["name"] = clean;
	job.what = "\"name\":" + Reg_Json( name ) + ",\"looks\":{\"m\":" + Reg_Json( Reg_PadValue( n, "m" ) ) + ",\"c1\":" + Reg_Json( Reg_PadValue( n, "c1" ) )
		+ ",\"c2\":" + Reg_Json( Reg_PadValue( n, "c2" ) ) + ",\"s\":" + Reg_Json( Reg_PadValue( n, "s" ) )
		+ ",\"fp\":" + Reg_Json( Reg_PadValue( n, "fp" ) ) + ",\"sh\":" + Reg_Json( Reg_PadValue( n, "sh" ) )
		+ "},\"record\":{\"kind\":" + Reg_Json( kind )
		+ ( grade >= 0 ? ",\"self_grade\":" + std::to_string( grade ) : std::string() ) + numbers + ",\"teachers\":[" + teachers + "]}";
	if ( Reg_IsPid( pid ) ) {
		job.what += ",\"pid\":" + Reg_Json( pid );
	}
	rg.tried[id] = net;
	Reg_Queue( job );
	if ( !quiet ) {
		Reg_Say( "Uploading " + clean + "'s network..." );
	}
}

// ---------------------------------------------------------------------------------------------
// what the menus show

static std::string Reg_GradeName( int grade ) {
	return CL_AIPadawanTrain_GradeName( grade );
}

// a version's Bonsai Grade in words (its keys: bg the grade, br its rating, bn its duels, need the duels still
// wanted, rk its rank of "of"; pg and pv: the grade the version before had)
static std::string Reg_Bonsai( const regLine_t &r, bool retired, bool shortly ) {
	int			bg = Reg_Int( r, "bg", -1 ), need = Reg_Int( r, "need" ), rk = Reg_Int( r, "rk" ), pg = Reg_Int( r, "pg", -1 );
	std::string	text;

	if ( bg > 0 ) {			// "Bonsai Grade: 1412 - Jedi Knight - #7 of 40": its rating, its tier and its place
		text = va( "Bonsai Grade: %i - ", Reg_Int( r, "br" ) ) + Reg_GradeName( bg ) + ( retired ? " (retired)" : "" );
		if ( rk > 0 && !retired ) {
			text += va( " - #%i of %i", rk, Reg_Int( r, "of" ) );
		}
	} else if ( bg == 0 ) {
		text = va( "Bonsai Grade: %i - below Initiate", Reg_Int( r, "br" ) ) + std::string( retired ? " (retired)" : "" )
			+ ( rk > 0 && !retired ? va( " - #%i of %i", rk, Reg_Int( r, "of" ) ) : "" )
			+ ( shortly ? "" : "; it stands below the weakest stock bot" );
	} else {
		text = va( "Bonsai Grade: after %i more duel%s", need, need == 1 ? "" : "s" );
		if ( pg > 0 ) {
			text += va( "; version %i was %s", Reg_Int( r, "pv" ), Reg_GradeName( pg ).c_str() );
		}
	}
	return text;
}

static std::string Reg_Date( const regLine_t &r ) {
	time_t		when = (time_t)atoll( Reg_Get( r, "up" ).c_str() );
	struct tm	*t = when > 0 ? localtime( &when ) : NULL;
	char		text[32];

	if ( !t ) {
		return "";
	}
	strftime( text, sizeof( text ), "%Y-%m-%d", t );
	return text;
}

// what can be done with a row of the list: mine, get, update, have; getwarn and updatewarn: the version to
// download is one this game cannot play, so the player is asked first
static const char *Reg_Can( const regLine_t &p ) {
	std::string pid = Reg_Get( p, "pid" );
	bool		fits = Reg_Fit( p ) == FIT_YES;

	if ( Reg_PadByPid( pid ) >= 0 ) {
		return "mine";
	}
	auto it = rg.got.find( pid );

	if ( it == rg.got.end() ) {
		return fits ? "get" : "getwarn";
	}
	return Reg_Int( it->second, "v" ) >= Reg_Int( p, "v" ) ? "have" : fits ? "update" : "updatewarn";
}

// the copy here of a row's padawan: "" none, play: one this game plays, bad: one it cannot play
static const char *Reg_Here( const regLine_t &p ) {
	auto it = rg.got.find( Reg_Get( p, "pid" ) );

	return it == rg.got.end() ? "" : Reg_Fit( it->second ) == FIT_YES ? "play" : "bad";
}

static void Reg_ShowShare( void ) {
	int			n = rg.shareId.empty() ? -1 : Reg_PadFind( rg.shareId.c_str() );
	std::string	lines[4], mode = "none", can;

	if ( n < 0 ) {
		Cvar_Set( "ui_ai_padawanShareMode", "none" );
		return;
	}
	std::string	pid = Reg_PadValue( n, "pub" ), net = Reg_PadValue( n, "net" );
	regLine_t	o = rg.own.count( rg.shareId ) ? rg.own[rg.shareId] : regLine_t();
	bool		retired = Reg_PadValue( n, "pst" ) == "r", there = Reg_NetThere( net );
	int			grade = there ? CL_AIPadawanTrain_NetGrade( net.c_str() ) : -1;

	if ( !Reg_On() ) {
		mode = "off";
		lines[0] = "Sharing is off: no registry is set (cl_ai_padawanRegistry).";
	} else if ( !Reg_IsPid( pid ) ) {
		lines[0] = "Not public: only this computer has it.";
		lines[1] = "Public, others can download it, duel it and learn from it, and it duels on the duel server for its Bonsai Grade.";
		lines[2] = there ? "Once public it stays in the registry: it can be retired, never taken down." : "It has no network of its own yet: REFLECTION on its page makes one.";
		can = there ? "publish" : "";
	} else {
		int	v = Reg_Int( o, "v" ), nv = Reg_Int( o, "nv" );

		mode = retired ? "retired" : Reg_Get( o, "st" ) == "foreign" ? "foreign" : "public";
		lines[0] = retired ? va( "Retired: it takes no more versions. It still duels on the duel server (%i version%s).", nv, nv == 1 ? "" : "s" )
			: mode == "foreign" ? "Public, but not by the owner's key on this computer: it can be neither updated nor retired from here."
			: nv ? va( "Public: version %i is its newest in the registry.", nv ) : "Public.";
		lines[1] = o.empty() || mode == "foreign" ? "" : Reg_Bonsai( o, retired, false ) + ".";
		if ( retired ) {
			lines[2] = "Its copy here reflects and trains no more.";
		} else if ( !there ) {
			lines[2] = "It has no network of its own here.";
		} else if ( Reg_Get( o, "lnet" ) != net ) {
			lines[2] = "The network it plays has not been compared with the registry yet: REFRESH.";
			can = mode == "public" ? "upload" : "";
		} else if ( v > 0 ) {
			lines[2] = v == nv ? va( "The network it plays is version %i, the newest.", v ) : va( "The network it plays is version %i, an older one.", v );
		} else {
			lines[2] = "The network it plays is not in the registry yet.";
			can = mode == "public" ? "upload" : "";
		}
	}
	lines[3] = grade > 0 ? va( "Self-Reported Grade: %s (%i of 5).", Reg_GradeName( grade ).c_str(), grade )
		: grade == 0 ? "Self-Reported Grade: none yet." : there ? "Self-Reported Grade: not tested yet." : "";
	Cvar_Set( "ui_ai_padawanShareName", Reg_PadValue( n, "n" ).c_str() );
	Cvar_Set( "ui_ai_padawanShareMode", mode.c_str() );
	Cvar_Set( "ui_ai_padawanShareCan", can.c_str() );
	for ( int i = 0; i < 4; i++ ) {
		Cvar_Set( va( "ui_ai_padawanShare%i", i ), lines[i].c_str() );
	}
}

// the Public part's cvars: ui_ai_padawanPub<row><Name|Bonsai|Self|Rank|Note|There>, ui_ai_padawanPubPick (the picked
// row, or -1), ...PubScroll (up, down, both, none), ...PubCount (-1: no registry is set), ...PubEmpty (why no row
// shows), ...PubSort, ...PubView, ...PubInfo (the picked one, in words), ...PubCan (mine, get, getwarn, update,
// updatewarn, have: which buttons show), ...PubHere (its copy here: "", play, bad), ...PubWarnName and ...PubWarn
// (what the question before a download of one this game cannot play says), ...PubOld (the copies prune would
// remove) and ...PubOldAsk (that, in words), ui_ai_padawanRegSaid, ui_ai_padawanRegBusy; the sharing page's
// (Reg_ShowShare); the owner's: ui_ai_padawanOwnerKey, ...OwnerMail
static void Reg_Show( void ) {
	const regLine_t	*picked;
	std::string		info, warn, key = Reg_ReadKey( REG_KEY );
	bool			off = !Reg_On() && rg.view != 2;		// (the copies here show without a registry)
	int				old = Reg_OldCopies();

	if ( rg.view == 2 ) {
		Reg_ListGot();
	}
	picked = rg.picked >= 0 && rg.picked < (int)rg.list.size() ? &rg.list[rg.picked] : NULL;
	for ( int r = 0; r < REG_ROWS; r++ ) {
		const regLine_t	*p = r < (int)rg.list.size() ? &rg.list[r] : NULL;
		std::string		bonsai, self, note;

		if ( p ) {
			int			bg = Reg_Int( *p, "bg", -1 ), sg = Reg_Int( *p, "sg", -1 ), bn = Reg_Int( *p, "bn" ), need = Reg_Int( *p, "need" );
			bool		retired = Reg_Get( *p, "st" ) == "retired";
			const char	*can = Reg_Can( *p );

			// (each with its number: the Bonsai rating, the combat rating its owner's test gave it)
			bonsai = bg > 0 ? va( "%i ", Reg_Int( *p, "br" ) ) + Reg_GradeName( bg ) : bg == 0 ? va( "%i, none", Reg_Int( *p, "br" ) )
				: va( "%i of %i duels", bn, bn + need );
			self = sg > 0 ? Reg_GradeName( sg ) : sg == 0 ? "none" : "-";
			if ( Reg_Int( *p, "cr", -1 ) >= 0 ) {
				self = va( "%i ", Reg_Int( *p, "cr" ) ) + ( sg > 0 ? self : std::string() );
			}
			if ( !strcmp( can, "mine" ) ) {
				note = "yours";
			} else if ( Reg_Fit( *p ) != FIT_YES || !strcmp( Reg_Here( *p ), "bad" ) ) {
				note = "incompatible";			// (what the registry lists of it, or the copy here)
			} else if ( rg.view == 2 ) {
				note = Reg_Int( *p, "nv" ) > Reg_Int( *p, "v" ) ? va( "newer: v%i", Reg_Int( *p, "nv" ) ) : "";
			} else {
				note = !strcmp( can, "have" ) ? "downloaded" : !strcmp( can, "update" ) ? va( "newer: v%i", Reg_Int( *p, "v" ) ) : "";
			}
			if ( retired ) {
				note += note.empty() ? "retired" : ", retired";
			}
		}
		Cvar_Set( va( "ui_ai_padawanPub%iName", r ), p ? Reg_Get( *p, "n" ).c_str() : "" );
		Cvar_Set( va( "ui_ai_padawanPub%iBonsai", r ), bonsai.c_str() );
		Cvar_Set( va( "ui_ai_padawanPub%iSelf", r ), self.c_str() );
		// (a copy's line keeps no rank: the rank is the registry's of the day)
		Cvar_Set( va( "ui_ai_padawanPub%iRank", r ), p && rg.view != 2 && Reg_Int( *p, "rk" ) > 0 ? va( "%i", Reg_Int( *p, "rk" ) ) : "" );
		Cvar_Set( va( "ui_ai_padawanPub%iNote", r ), note.c_str() );
		Cvar_Set( va( "ui_ai_padawanPub%iModel", r ), p ? Reg_Get( *p, "m" ).c_str() : "" );		// (its picture: the UI's)
		Cvar_Set( va( "ui_ai_padawanPub%iThere", r ), p ? "1" : "0" );
	}
	Cvar_Set( "ui_ai_padawanPubPick", va( "%i", picked ? rg.picked : -1 ) );
	Cvar_Set( "ui_ai_padawanPubScroll", rg.offset > 0 && rg.offset + REG_ROWS < rg.total ? "both" : rg.offset > 0 ? "up"
		: rg.offset + REG_ROWS < rg.total ? "down" : "none" );
	Cvar_Set( "ui_ai_padawanPubCount", va( "%i", off ? -1 : rg.total ) );
	Cvar_Set( "ui_ai_padawanPubEmpty", !rg.find.empty() ? "No AI Padawan here has that in its name."
		: rg.view == 2 ? "No public AI Padawan is downloaded: GET, in the other lists, brings one here."
		: rg.view == 1 ? "The archive is empty: every public AI Padawan is of the newest version."
		: "No public AI Padawan yet: SHARE on a padawan's page makes yours public." );
	Cvar_Set( "ui_ai_padawanPubSort", regSortNames[Com_Clampi( 0, 2, rg.sort )] );
	Cvar_Set( "ui_ai_padawanPubView", regViewNames[Com_Clampi( 0, 2, rg.view )] );
	if ( picked ) {
		std::string	date = Reg_Date( *picked ), teachers = Reg_Get( *picked, "tch" ), fit = Reg_FitWords( *picked );
		int			mc = Reg_Int( *picked, "mc" ), mp = Reg_Int( *picked, "mp" );
		bool		retired = Reg_Get( *picked, "st" ) == "retired", bad = Reg_Fit( *picked ) != FIT_YES;
		auto		copy = rg.got.find( Reg_Get( *picked, "pid" ) );

		info = Reg_Clean( Reg_Get( *picked, "n" ) ) + va( ": version %i", Reg_Int( *picked, "v" ) ) + ( date.empty() ? "" : " of " + date );
		if ( bad ) {					// (what matters of it first, and the line stays short)
			info += ". " + fit + " " + Reg_Bonsai( *picked, retired, true ) + ".";
		} else {
			if ( mc > 0 ) {
				info += va( ", reflected %i min", mc );
			}
			if ( mp > 0 ) {
				info += va( ", combat trained %i min", mp );
			}
			if ( !teachers.empty() ) {
				info += "; taught by " + teachers;
			}
			info += ". " + Reg_Bonsai( *picked, retired, false ) + "." + ( fit.empty() ? "" : " " + fit );
			if ( copy != rg.got.end() && Reg_Fit( copy->second ) != FIT_YES ) {
				info += va( " Your copy, version %i, is incompatible.", Reg_Int( copy->second, "v" ) );
			}
		}
		if ( rg.view == 2 && Reg_Int( *picked, "nv" ) > Reg_Int( *picked, "v" ) ) {
			info += va( " The registry has version %i.", Reg_Int( *picked, "nv" ) );
		}
		if ( bad ) {
			warn = fit.substr( fit.find( ':' ) + 2 ) + " Here it cannot join a game, be fought in combat training or teach; its copy is only kept.";
			warn[0] = (char)toupper( (unsigned char)warn[0] );		// (the words after "Incompatible: ")
			if ( copy != rg.got.end() ) {
				warn += Reg_Fit( copy->second ) == FIT_YES ? " The copy here, which this game plays, goes to the Recycle Bin."
					: " The copy here goes to the Recycle Bin.";
			}
		}
		Cvar_Set( "ui_ai_padawanPubWarnName", va( "%s, version %i", Reg_Clean( Reg_Get( *picked, "n" ) ).c_str(), Reg_Int( *picked, "v" ) ) );
	}
	Cvar_Set( "ui_ai_padawanPubInfo", info.c_str() );
	Cvar_Set( "ui_ai_padawanPubCan", picked ? Reg_Can( *picked ) : "" );
	Cvar_Set( "ui_ai_padawanPubHere", picked ? Reg_Here( *picked ) : "" );
	Cvar_Set( "ui_ai_padawanPubWarn", warn.c_str() );
	Cvar_Set( "ui_ai_padawanPubOld", va( "%i", old ) );
	Cvar_Set( "ui_ai_padawanPubOldAsk", va( "%i downloaded AI Padawan%s", old, old == 1 ? "" : "s" ) );
	// (the copies here have their say without a registry)
	Cvar_Set( "ui_ai_padawanRegSaid", !Reg_On() && ( rg.view != 2 || rg.said.empty() ) ? "Sharing is off: no registry is set (cl_ai_padawanRegistry)."
		: rg.said.c_str() );
	Cvar_Set( "ui_ai_padawanRegBusy", Reg_Busy() ? "1" : "0" );
	Cvar_Set( "ui_ai_padawanOwnerKey", key.empty() ? "You have no owner's key yet: one is made when you first make an AI Padawan public."
		: va( "Your owner's key: owner.key in the AI Padawans' folder (fingerprint %s). Keep a copy of it.", Reg_Sha( key ).substr( 0, 8 ).c_str() ) );
	Cvar_Set( "ui_ai_padawanOwnerMail", rg.email > 0 ? "The registry has an e-mail address for this key: a lost key can be replaced."
		: rg.email == 0 ? "The registry has no e-mail address for this key: a lost key cannot be replaced."
		: "Whether the registry has an e-mail address for this key is not known yet: REFRESH." );
	Reg_ShowShare();
}

// ---------------------------------------------------------------------------------------------
// what a request brought (the main thread)

static void Reg_CopyKeys( regLine_t &to, const regLine_t &from, std::initializer_list<const char *> keys ) {
	for ( const char *k : keys ) {
		auto it = from.find( k );

		if ( it != from.end() ) {
			to[k] = it->second;
		} else {
			to.erase( k );
		}
	}
}

// the report beside a downloaded network (networks/<name>.json): what the trainer and the lists read of it
static void Reg_WriteReport( const std::string &net, const regLine_t &p ) {
	int			sg = Reg_Int( p, "sg", -1 );
	std::string	text = "{\n \"kind\": \"public\",\n \"pid\": " + Reg_Json( Reg_Get( p, "pid" ) ) + ",\n \"version\": " + std::to_string( Reg_Int( p, "v" ) )
		+ ",\n \"name\": " + Reg_Json( Reg_Clean( Reg_Get( p, "n" ) ) ) + ",\n \"sha256\": " + Reg_Json( Reg_Get( p, "sha" ) ) + ",\n";

	// (what it was made for, and whether this game plays it: the trainer leaves out one it does not, practice.py)
	text += " \"spec\": " + Reg_Json( Reg_Get( p, "spec" ) ) + ",\n \"obs_version\": " + std::to_string( Reg_Int( p, "ov" ) )
		+ ",\n \"playable\": " + ( Reg_Fit( p ) == FIT_YES ? "true" : "false" ) + ",\n";
	if ( sg >= 0 ) {
		text += " \"grade\": { \"grade\": " + std::to_string( sg ) + ", \"self_reported_by\": \"its owner\" },\n";
	}
	text += " \"bonsai\": { \"bonsai_grade\": " + std::to_string( Reg_Int( p, "bg", -1 ) ) + ", \"rating\": " + std::to_string( Reg_Int( p, "br" ) )
		+ ", \"duels\": " + std::to_string( Reg_Int( p, "bn" ) ) + ", \"retired\": " + ( Reg_Get( p, "st" ) == "retired" ? "true" : "false" ) + " }\n}\n";
	Reg_WriteFile( va( "networks/%s.json", net.c_str() ), text );
}

static void Reg_TookSync( regJob_t &j ) {
	std::vector<regLine_t>	mine = Reg_Lines( j.mine ), check = Reg_Lines( j.answer );
	std::vector<bool>		used( check.size(), false );
	bool					newKey = Reg_Get( j.info, "newkey" ) == "1";
	int						waiting = 0;

	if ( newKey ) {
		// a lost key's replacement: it is the owner's key once the registry lists padawans under it
		if ( mine.size() > 1 ) {
			std::string old = Reg_ReadFile( REG_KEY );

			if ( !old.empty() ) {
				Reg_WriteFile( REG_KEY_OLD, old );
			}
			Reg_WriteFile( REG_KEY, j.key + "\n" );
			FS_AIPadawanRemove( REG_KEY_NEW );
			Reg_Say( va( "The new key owns your %i public AI Padawan%s now.", (int)mine.size() - 1, mine.size() == 2 ? "" : "s" ) );
		} else {
			Reg_Say( !j.error.empty() ? "The registry could not be asked: " + j.error + "."
				: "Not yet: the registry lists no AI Padawan under the new key. Open the link in the mail first." );
			return;
		}
	} else if ( !j.error.empty() ) {
		Reg_Say( "The registry could not be asked: " + j.error + "." );
		return;
	}
	if ( !mine.empty() ) {
		std::set<std::string> seen;

		rg.email = Reg_Int( mine[0], "email" ) ? 1 : 0;
		Reg_Scale( mine[0], true );
		for ( size_t i = 1; i < mine.size(); i++ ) {
			const regLine_t	&p = mine[i];
			int				n = Reg_PadByPid( Reg_Get( p, "pid" ) );

			if ( n < 0 ) {
				continue;
			}
			std::string	id = Reg_PadValue( n, "id" );
			regLine_t	&o = rg.own[id];

			o["pid"] = Reg_Get( p, "pid" );
			o["st"] = Reg_Get( p, "st" );
			o["nv"] = Reg_Get( p, "v" );
			o["nsha"] = Reg_Get( p, "sha" );
			Reg_CopyKeys( o, p, { "bg", "br", "bn", "need", "rk", "of", "pv", "pg", "pr", "hid", "dl", "cr", "np" } );
			Reg_PadSet( n, "pst", Reg_Get( p, "st" ) == "retired" ? "r" : "" );
			seen.insert( id );
		}
		for ( int n = 0; n < REG_PADS && Reg_PadLine( n )[0]; n++ ) {
			std::string id = Reg_PadValue( n, "id" );

			if ( Reg_IsPid( Reg_PadValue( n, "pub" ) ) && !seen.count( id ) ) {
				rg.own[id]["pid"] = Reg_PadValue( n, "pub" );
				rg.own[id]["st"] = "foreign";		// (the registry does not list it under this key)
			}
		}
	}
	for ( const regFile_t &f : j.files ) {
		const regLine_t	*c = NULL;

		for ( size_t i = 1; i < check.size() && !f.sha.empty(); i++ ) {
			if ( !used[i] && Reg_Get( check[i], "hash" ) == f.sha ) {
				used[i] = true;
				c = &check[i];
				break;
			}
		}
		if ( !c ) {
			continue;
		}
		bool known = Reg_Int( *c, "known" ) != 0 && Reg_Get( *c, "pid" ) == f.pid;

		if ( !f.tag.compare( 0, 4, "own:" ) ) {
			std::string	id = f.tag.substr( 4 );
			regLine_t	&o = rg.own[id];

			o["pid"] = f.pid;
			o["lnet"] = Reg_Get( j.info, ( "net:" + id ).c_str() );
			o["v"] = known ? Reg_Get( *c, "v" ) : "0";
			if ( known && Reg_Get( o, "nv" ).empty() ) {
				o["nv"] = Reg_Get( *c, "nv" );
			}
		} else if ( rg.got.count( f.pid ) ) {
			regLine_t &g = rg.got[f.pid];

			g["ok"] = known ? "1" : "0";		// (0: the file here is not one the registry holds of it)
			if ( known ) {
				Reg_CopyKeys( g, *c, { "n", "st", "nv", "sg", "bg", "br", "bn", "need", "spec", "ov" } );
				g["fit"] = va( "%i", (int)Reg_Fit( g ) );
				Reg_WriteReport( Reg_Get( g, "net" ), g );
			}
		}
	}
	Reg_Save();
	// a public padawan's network that is not in the registry yet goes there now
	for ( int n = 0; n < REG_PADS && Reg_PadLine( n )[0] && cl_ai_padawanRegistryAuto->integer; n++ ) {
		std::string	id = Reg_PadValue( n, "id" ), net = Reg_PadValue( n, "net" );
		auto		it = rg.own.find( id );

		if ( it == rg.own.end() || Reg_Get( it->second, "st" ) != "public" || Reg_Get( it->second, "lnet" ) != net
			|| Reg_Get( it->second, "v" ) != "0" || rg.tried[id] == net || Reg_Key( false ).empty() ) {
			continue;
		}
		Reg_Publish( n, true );
		waiting++;
	}
	if ( !newKey ) {
		rg.said = waiting ? va( "The registry was asked. Uploading %i new network%s...", waiting, waiting == 1 ? "" : "s" ) : "The registry was asked: all is as shown.";
	}
}

static void Reg_Took( regJob_t &j ) {
	switch ( j.kind ) {
	case REG_LIST: {
		std::vector<regLine_t> lines = Reg_Lines( j.answer );

		if ( !j.error.empty() || lines.empty() ) {
			Reg_Say( "The list could not be had: " + ( j.error.empty() ? std::string( "the registry's answer made no sense" ) : j.error ) + "." );
			break;
		}
		rg.latest = Reg_Int( lines[0], "latest" );
		Reg_Scale( lines[0], true );
		if ( rg.view == 2 || ( Reg_Int( lines[0], "arch" ) != 0 ) != ( rg.view == 1 ) ) {
			break;					// (the answer to a list that shows no more: the view was switched since)
		}
		rg.total = Reg_Int( lines[0], "total" );
		rg.offset = Reg_Int( lines[0], "offset" );
		rg.list.assign( lines.begin() + 1, lines.end() );
		if ( rg.list.size() > REG_ROWS ) {
			rg.list.resize( REG_ROWS );
		}
		rg.picked = rg.list.empty() ? -1 : Com_Clampi( 0, (int)rg.list.size() - 1, rg.picked );
		if ( rg.said.empty() || !rg.said.compare( 0, 6, "Asking" ) ) {
			if ( rg.view == 1 ) {
				rg.said = rg.total ? va( "%i AI Padawan%s in the archive: made for an older version of the game.", rg.total, rg.total == 1 ? "" : "s" )
					: "Nothing is in the archive.";
			} else if ( rg.latest > PAD_OBS_VERSION && rg.total ) {
				// (this game is the older one: what the registry lists now, it cannot play)
				rg.said = "This list is for a newer version of the game: update jk2bonsai to play what is in it. The archive has "
					"what this game plays.";
			} else {
				rg.said = rg.total ? va( "%i public AI Padawan%s.", rg.total, rg.total == 1 ? "" : "s" ) : "No public AI Padawan yet.";
			}
		}
		break;
	}
	case REG_SYNC:
		Reg_TookSync( j );
		break;
	case REG_PUBLISH: {
		int			n = Reg_PadFind( j.id.c_str() );
		std::string	name = Reg_Get( j.info, "name" );

		if ( !j.error.empty() ) {
			Reg_Say( name + " was not uploaded: " + j.error + "." );
			break;
		}
		if ( n >= 0 ) {
			regLine_t	&o = rg.own[j.id];
			bool		first = !Reg_IsPid( Reg_PadValue( n, "pub" ) );

			Reg_PadSet( n, "pub", Reg_Get( j.info, "pid" ).c_str() );
			o["pid"] = Reg_Get( j.info, "pid" );
			o["st"] = "public";
			o["v"] = Reg_Get( j.info, "v" );
			o["lnet"] = Reg_Get( j.info, "net" );
			if ( Reg_Int( o, "nv" ) < Reg_Int( o, "v" ) ) {
				o["nv"] = o["v"];
				if ( !first ) {				// (its newest version is a new one: that one has no grade yet)
					if ( Reg_Int( o, "bg", -1 ) >= 0 ) {
						o["pv"] = va( "%i", Reg_Int( o, "v" ) - 1 );
						o["pg"] = Reg_Get( o, "bg" );
						o["pr"] = Reg_Get( o, "br" );
					}
				}
				o["bg"] = "-1";
				o["bn"] = "0";
				o["need"] = "10";
				o.erase( "rk" );
			}
			Reg_Save();
			Reg_Say( first ? name + " is public: version 1 is in the registry. It duels on the duel server for its Bonsai Grade."
				: Reg_Get( j.info, "new" ) == "1" ? name + va( "'s new network is in the registry: version %i. Its Bonsai Grade starts anew.", Reg_Int( o, "v" ) )
				: name + va( "'s network is in the registry already: version %i.", Reg_Int( o, "v" ) ) );
		}
		break;
	}
	case REG_RETIRE: {
		int n = Reg_PadFind( j.id.c_str() );

		if ( !j.error.empty() ) {
			Reg_Say( "It was not retired: " + j.error + "." );
			break;
		}
		if ( n >= 0 ) {
			Reg_PadSet( n, "pst", "r" );
			rg.own[j.id]["st"] = "retired";
			Reg_Save();
			Reg_Say( Reg_Clean( Reg_PadValue( n, "n" ) ) + " is retired: it takes no more versions and reflects and trains no more here. It still duels on the duel server." );
		}
		break;
	}
	case REG_GET: {
		std::string	pid = Reg_Get( j.info, "pid" ), net = Reg_Get( j.info, "net" ), name = Reg_Clean( Reg_Get( j.info, "n" ) );

		if ( j.error.empty() ) {
			std::string	whole = FS_AIPadawanPath( va( "networks/%s.jkpn", net.c_str() ) );

			remove( whole.c_str() );
			if ( rename( j.path.c_str(), whole.c_str() ) ) {
				j.error = "the file could not be put in the networks folder";
			}
		}
		if ( !j.error.empty() ) {
			remove( j.path.c_str() );
			Reg_Say( name + " was not downloaded: " + j.error + "." );
			break;
		}
		std::string before = rg.got.count( pid ) ? Reg_Get( rg.got[pid], "net" ) : "";

		rg.got[pid] = j.info;
		rg.got[pid]["ok"] = "1";
		rg.got[pid]["nv"] = Reg_Get( j.info, "v" );		// (the list's line is of its newest version)
		rg.got[pid]["fit"] = va( "%i", (int)Reg_Fit( j.info ) );
		Reg_WriteReport( net, j.info );
		if ( !before.empty() && before != net ) {
			CL_AIPadawanNets_Remove( before );		// (the version it replaces: to the Recycle Bin)
		}
		Reg_Save();
		Reg_Say( Reg_Fit( j.info ) == FIT_YES
			? name + va( " is downloaded (version %i): SPAWN lets it join your game; your AI Padawans can fight it in their combat training and learn from it.",
				Reg_Int( j.info, "v" ) )
			: name + va( " is downloaded (version %i), but this game cannot play it: its copy is only kept.", Reg_Int( j.info, "v" ) ) );
		break;
	}
	case REG_EMAIL:
		if ( !j.error.empty() ) {
			Reg_Say( "The address was not taken: " + j.error + "." );
			break;
		}
		rg.email = j.what.empty() ? 0 : 1;
		Reg_Say( j.what.empty() ? "The registry has forgotten the address." : "The registry has the address (as a hash): a lost key can be replaced by a link mailed to it." );
		break;
	case REG_RECOVER:
		Reg_Say( !j.error.empty() ? "A new key could not be asked for: " + j.error + "."
			: "If that address is this owner's, a link is on its way: open it within an hour, then press I OPENED THE LINK." );
		break;
	case REG_PASS: {
		std::string pass = Reg_Get( Reg_Parse( j.answer.substr( 0, j.answer.find_first_of( "\r\n" ) ) ), "pass" );

		if ( !j.error.empty() || pass.size() != 32 ) {
			Reg_Say( "It cannot join: " + ( j.error.empty() ? std::string( "the registry's answer made no sense" ) : j.error ) + "." );
		} else if ( cls.state == CA_ACTIVE ) {
			regLine_t line = Reg_Parse( j.what );

			line["pass"] = pass;
			// (at once: queued, it would wait behind whatever the command buffer holds, a script's waits)
			Cbuf_ExecuteText( EXEC_NOW, va( "ai_padawan spawn \"%s\"\n", Reg_Text( line ).c_str() ) );
		}
		break;
	}
	case REG_RECORDINGS: {
		regLine_t	said = Reg_Parse( j.answer.substr( 0, j.answer.find_first_of( "\r\n" ) ) );
		int			files = Reg_Int( said, "files" );
		double		mb = atof( Reg_Get( said, "bytes" ).c_str() ) / ( 1024.0 * 1024.0 );

		if ( !j.error.empty() ) {
			Cvar_Set( "ui_ai_padawanRecAsk", ( "The registry could not be asked: " + j.error + "." ).c_str() );
			Cvar_Set( "ui_ai_padawanRecCan", "0" );
		} else {
			Cvar_Set( "ui_ai_padawanRecAsk", files ? va( "%i of your games %s recorded on the jk2bonsai servers (%.*f %s).", files,
				files == 1 ? "is" : "are", mb < 1.0 ? 0 : 1, mb < 1.0 ? mb * 1024.0 : mb, mb < 1.0 ? "KB" : "MB" )
				: "Nothing of yours is recorded on the jk2bonsai servers." );
			Cvar_Set( "ui_ai_padawanRecCan", files ? "1" : "0" );
		}
		break;
	}
	case REG_FORGET_RECORDINGS: {
		int removed = Reg_Int( Reg_Parse( j.answer.substr( 0, j.answer.find_first_of( "\r\n" ) ) ), "removed" );

		Cvar_Set( "ui_ai_padawanRecCan", "0" );
		Cvar_Set( "ui_ai_padawanRecAsk", !j.error.empty() ? ( "They could not be deleted: " + j.error + "." ).c_str()
			: va( "Deleted: %i of your games recorded on the jk2bonsai servers.", removed ) );
		Reg_Say( Cvar_VariableString( "ui_ai_padawanRecAsk" ) );
		break;
	}
	}
}

/*
The project's free-for-all server records the players who opted in (sv_ai_padawanObs 3 in its serverinfo). The player's
answer is cl_ai_padawanRecordServers ("": not given; the game asks them, once they are in a game there); yes puts
their recording id in the userinfo (aprec).
*/
static void Reg_RecordFrame( void ) {
	static std::string	rid;
	static int			activeAt;
	static bool			asked;
	cvar_t				*answer = Cvar_Get( "cl_ai_padawanRecordServers", "", CVAR_ARCHIVE );
	std::string			want;

	if ( !Q_stricmp( answer->string, "1" ) ) {
		if ( rid.empty() ) {
			std::string key = Reg_Key( true );

			rid = key.empty() ? "" : Reg_Sha( "recordings:" + key ).substr( 0, 32 );
		}
		want = rid;
	}
	if ( strcmp( Cvar_VariableString( "aprec" ), want.c_str() ) ) {
		Cvar_Set( "aprec", want.c_str() );
	}
	if ( cls.state != CA_ACTIVE ) {
		activeAt = 0;
		asked = false;
		return;
	}
	if ( !activeAt ) {
		activeAt = cls.realtime;
	}
	const char *info = cl.gameState.stringData + cl.gameState.stringOffsets[CS_SERVERINFO];

	if ( !asked && answer->string[0] == 0 && atoi( Info_ValueForKey( info, "sv_ai_padawanObs" ) ) == 3 && uivm
		&& cls.realtime - activeAt > 3000 && !( cls.keyCatchers & ( KEYCATCH_UI | KEYCATCH_CONSOLE ) ) ) {
		asked = true;					// (once a game; unanswered, it is asked again in the next)
		VM_Call( uivm, UI_SET_ACTIVE_MENU, UIMENU_INGAME );
		Cbuf_ExecuteText( EXEC_NOW, "bonsaiRecordAskPopup\n" );
	}
}

/*
==================
CL_AIPadawanRegistry_Frame

What the requests brought is taken in.
==================
*/
void CL_AIPadawanRegistry_Frame( void ) {
	std::deque<regJob_t> done;
	static int			liveAt;
	static bool			wasOpen;
	bool				open = Cvar_VariableIntegerValue( "ui_ai_padawanOverview" ) && ( cls.keyCatchers & KEYCATCH_UI );

	Reg_RecordFrame();

	// when the Overview opens (ui_ai_padawanOverview 1: ui_ai_padawans.c, its opening and closing) and once a minute
	// while it is open, the player's public padawans are asked after: their grades, and whether one is in a duel now
	// (not again just after a sync; done here, not by a command the menu queues: a script's commands come first)
	if ( open && Reg_On() && ( !wasOpen || cls.realtime - liveAt > REG_LIVE_MSEC || cls.realtime < liveAt )
		&& ( !rg.syncedAt || cls.realtime - rg.syncedAt > REG_LIVE_MSEC || cls.realtime < rg.syncedAt ) ) {
		bool any = false;

		liveAt = cls.realtime;
		for ( int n = 0; !any && n < REG_PADS && Reg_PadLine( n )[0]; n++ ) {
			any = Reg_IsPid( Reg_PadValue( n, "pub" ) );
		}
		if ( any && !Reg_Busy() ) {
			Reg_AskSync();
		}
	}
	wasOpen = open;
	if ( !regShared ) {
		return;
	}
	{
		std::lock_guard<std::mutex> hold( regShared->lock );

		done.swap( regShared->done );
	}
	if ( done.empty() ) {
		return;
	}
	for ( regJob_t &j : done ) {
		Reg_Took( j );
		std::lock_guard<std::mutex> hold( regShared->lock );

		regShared->busy--;
	}
	Reg_Show();
}

// ---------------------------------------------------------------------------------------------
// for the training module (cl_ai_padawan_train.cpp)

/*
A run made a padawan's new network: a public padawan's is uploaded as its next version.
*/
void CL_AIPadawanRegistry_NewNetwork( const char *id ) {
	int n = Reg_PadFind( id );

	Reg_Load();
	if ( n < 0 || !Reg_On() || !cl_ai_padawanRegistryAuto->integer || !Reg_IsPid( Reg_PadValue( n, "pub" ) ) || Reg_PadValue( n, "pst" ) == "r"
		|| Reg_ReadKey( REG_KEY ).empty() ) {
		return;
	}
	Reg_Publish( n, true );
	Com_Printf( "AI Padawans: uploading %s's new network to the registry\n", Reg_Clean( Reg_PadValue( n, "n" ) ).c_str() );
}

/*
A padawan's standing in the registry, for its page ("": it is not public) and, shortly, for its row of the list.
*/
const char *CL_AIPadawanRegistry_Words( const char *id, qboolean shortly ) {
	static char	text[2][256];
	static int	turn;
	int			n = Reg_PadFind( id );
	char		*out = text[turn ^= 1];

	Reg_Load();
	out[0] = 0;
	if ( n < 0 || !Reg_IsPid( Reg_PadValue( n, "pub" ) ) ) {
		return out;
	}
	bool	retired = Reg_PadValue( n, "pst" ) == "r";
	auto	it = rg.own.find( id );

	if ( it == rg.own.end() || Reg_Get( it->second, "bg" ).empty() ) {
		Q_strncpyz( out, retired ? "Retired" : "Public", 256 );
	} else if ( shortly ) {
		int bg = Reg_Int( it->second, "bg", -1 );

		Q_strncpyz( out, bg > 0 ? va( "Bonsai Grade: %s%s", Reg_GradeName( bg ).c_str(), retired ? " (retired)" : "" )
			: retired ? "Retired" : "Public", 256 );
	} else {
		Q_strncpyz( out, ( std::string( retired ? "Retired. " : "Public. " ) + Reg_Bonsai( it->second, retired, true ) ).c_str(), 256 );
	}
	return out;
}

/*
Where a combat rating (kind 'c') or navigation points ('n') place a padawan among those the registry lists: its rank
(1 the best) of how many, counting it in if it is not among them (not public, or its listed version's number is not
this one). False while the registry was never asked.
*/
qboolean CL_AIPadawanRegistry_Place( const char *id, int kind, int value, int *rank, int *of ) {
	Reg_Load();
	if ( !rg.scaleKnown ) {
		return qfalse;
	}
	const std::vector<int>	&s = kind == 'c' ? rg.scaleC : rg.scaleN;
	int						total = kind == 'c' ? rg.ofC : rg.ofN, above = 0;
	bool					in = false;
	auto					it = rg.own.find( id );

	for ( int x : s ) {
		above += x > value;
	}
	if ( !s.empty() && total > (int)s.size() ) {
		above = (int)( (double)above * total / s.size() + 0.5 );		// (an even spread of them: scaled to all)
	}
	if ( it != rg.own.end() && Reg_IsPid( Reg_Get( it->second, "pid" ) ) && it->second.count( kind == 'c' ? "cr" : "np" ) ) {
		in = Reg_Int( it->second, kind == 'c' ? "cr" : "np", INT_MIN ) == value;
	}
	*rank = above + 1;
	*of = total + ( in ? 0 : 1 );
	return qtrue;
}

// A padawan's Bonsai Grade, for its page: "Bonsai Grade: 1412 - Jedi Knight - #7 of 40", or why it has none
const char *CL_AIPadawanRegistry_Bonsai( const char *id ) {
	static char	out[160];
	int			n = Reg_PadFind( id );

	Reg_Load();
	if ( n < 0 || !Reg_IsPid( Reg_PadValue( n, "pub" ) ) ) {
		Q_strncpyz( out, "Bonsai Grade: none; it is private (SHARE, on its card, makes it public: it duels for one)", sizeof( out ) );
		return out;
	}
	auto it = rg.own.find( id );

	if ( it == rg.own.end() || Reg_Get( it->second, "bg" ).empty() ) {
		Q_strncpyz( out, "Bonsai Grade: not known yet (the registry has not been asked)", sizeof( out ) );
	} else {
		Q_strncpyz( out, Reg_Bonsai( it->second, Reg_PadValue( n, "pst" ) == "r", true ).c_str(), sizeof( out ) );
	}
	return out;
}

// A public padawan's duelling, for its row in the Overview: "" when it is not public; *bonsai its Bonsai Grade, 1 to 5
// (0: none yet, or below the weakest stock bot). Duelling now while the duel server has it in a duel (the registry's
// dl), else its placement duels, else its grade and rank.
const char *CL_AIPadawanRegistry_Duel( const char *id, int *bonsai ) {
	static char	out[128];
	int			n = Reg_PadFind( id );

	*bonsai = 0;
	out[0] = 0;
	Reg_Load();
	if ( n < 0 || !Reg_IsPid( Reg_PadValue( n, "pub" ) ) ) {
		return out;
	}
	bool		retired = Reg_PadValue( n, "pst" ) == "r";
	auto		it = rg.own.find( id );
	std::string	text;

	if ( it == rg.own.end() || Reg_Get( it->second, "bg" ).empty() ) {
		text = "Public";				// (the registry not asked yet)
	} else {
		const regLine_t	&r = it->second;
		int				bg = Reg_Int( r, "bg", -1 ), bn = Reg_Int( r, "bn" ), need = Reg_Int( r, "need" ), rk = Reg_Int( r, "rk" );

		*bonsai = bg > 0 ? bg : 0;
		if ( Reg_Int( r, "dl" ) ) {
			text = "Duelling now";
		} else if ( bg < 0 ) {
			text = va( "%i of %i duels", bn, bn + need );
		} else if ( bg == 0 ) {
			text = va( "Bonsai %i, below the stock bots", Reg_Int( r, "br" ) );
		} else {
			text = va( "Bonsai %i ", Reg_Int( r, "br" ) ) + Reg_GradeName( bg ) + ( rk > 0 && !retired ? va( " #%i", rk ) : "" );
		}
	}
	Q_strncpyz( out, ( retired ? "Retired, " + text : text ).c_str(), sizeof( out ) );
	return out;
}

/*
The public padawans downloaded, for the Teacher list and the trainer's opponents: how many; the i-th one's id as a
teacher's ("pub<the registry's id>"), its name, its network, its grade to place it by (its Bonsai Grade if it has
one, else its Self-Reported Grade; -1 none) and whether that is the Bonsai Grade.
*/
// A copy's report says whether this game plays it (the trainer reads that): said anew, once a run, where the
// game that wrote the report was of another version.
static void Reg_Refit( void ) {
	static bool	done;
	bool		changed = false;

	Reg_Load();
	if ( done ) {
		return;
	}
	done = true;
	for ( auto &kv : rg.got ) {
		std::string fit = va( "%i", (int)Reg_Fit( kv.second ) ), net = Reg_Get( kv.second, "net" );

		if ( Reg_Get( kv.second, "fit" ) != fit && Reg_NetThere( net ) ) {
			kv.second["fit"] = fit;
			Reg_WriteReport( net, kv.second );
			changed = true;
		}
	}
	if ( changed ) {
		Reg_Save();
	}
}

int CL_AIPadawanRegistry_GotCount( void ) {
	Reg_Refit();
	return (int)rg.got.size();
}

// (false: it is not here, not the registry's file, or one this game cannot play: no teacher and no opponent)
qboolean CL_AIPadawanRegistry_Got( int i, char *who, int whoSize, char *name, int nameSize, char *net, int netSize, int *grade, qboolean *bonsai ) {
	Reg_Refit();
	for ( const auto &kv : rg.got ) {
		if ( i-- ) {
			continue;
		}
		int bg = Reg_Int( kv.second, "bg", -1 ), sg = Reg_Int( kv.second, "sg", -1 );

		Q_strncpyz( who, ( "pub" + kv.first ).c_str(), whoSize );
		Q_strncpyz( name, Reg_Get( kv.second, "n" ).c_str(), nameSize );
		Q_strncpyz( net, Reg_Get( kv.second, "net" ).c_str(), netSize );
		*grade = bg >= 0 ? bg : sg;
		*bonsai = (qboolean)( bg >= 0 );
		return (qboolean)( Reg_Get( kv.second, "ok" ) != "0" && Reg_Fit( kv.second ) == FIT_YES && Reg_NetThere( Reg_Get( kv.second, "net" ) ) );
	}
	return qfalse;
}

// ---------------------------------------------------------------------------------------------
// the command

static void CL_AIPadawanRegistry_f( void ) {
	const char		*arg = Cmd_Argv( 1 );
	const regLine_t	*picked;

	Reg_Refit();
	if ( rg.view == 2 ) {
		Reg_ListGot();
	}
	picked = rg.picked >= 0 && rg.picked < (int)rg.list.size() ? &rg.list[rg.picked] : NULL;
	if ( !arg[0] || !Q_stricmp( arg, "show" ) ) {
		// (the copies here are listed without the registry: only how they stand there is asked)
		if ( Reg_On() && ( ( rg.view != 2 && !rg.listed ) || !rg.syncedAt || cls.realtime - rg.syncedAt > REG_SYNC_MSEC || cls.realtime < rg.syncedAt ) ) {
			rg.said = "Asking the registry...";
			Reg_AskList();
			Reg_AskSync();
		}
		if ( !arg[0] ) {
			for ( const regLine_t &p : rg.list ) {
				Com_Printf( "%s  %s  v%i  %s  %s\n", Reg_Get( p, "pid" ).c_str(), Reg_Clean( Reg_Get( p, "n" ) ).c_str(), Reg_Int( p, "v" ),
					Reg_Bonsai( p, Reg_Get( p, "st" ) == "retired", false ).c_str(), Reg_Can( p ) );
			}
		}
	} else if ( !Q_stricmp( arg, "refresh" ) || !Q_stricmp( arg, "sync" ) ) {
		if ( Reg_Ready() ) {
			rg.said = "Asking the registry...";
			if ( !Q_stricmp( arg, "refresh" ) ) {
				Reg_AskList();
			}
			Reg_AskSync();
		}
	} else if ( !Q_stricmp( arg, "auto" ) ) {
		bool any = !rg.got.empty();

		for ( int n = 0; !any && n < REG_PADS && Reg_PadLine( n )[0]; n++ ) {
			any = Reg_IsPid( Reg_PadValue( n, "pub" ) );
		}
		if ( !any || !Reg_On() || ( rg.syncedAt && cls.realtime >= rg.syncedAt && cls.realtime - rg.syncedAt < REG_SYNC_MSEC ) ) {
			Com_DPrintf( "AI Padawans: the registry is not asked (public ones %i, on %i, asked %i ms ago)\n", any, Reg_On(),
				rg.syncedAt ? cls.realtime - rg.syncedAt : -1 );
			return;
		}
		Com_DPrintf( "AI Padawans: the registry is asked how the public ones stand\n" );
		Reg_AskSync();
	} else if ( !Q_stricmp( arg, "select" ) ) {
		int i = atoi( Cmd_Argv( 2 ) );

		if ( i >= 0 && i < (int)rg.list.size() ) {
			rg.picked = i;
		}
	} else if ( !Q_stricmp( arg, "up" ) || !Q_stricmp( arg, "down" ) ) {
		int to = Q_stricmp( arg, "up" ) ? rg.offset + REG_ROWS : MAX( 0, rg.offset - REG_ROWS );

		if ( to != rg.offset && to < MAX( 1, rg.total ) && ( rg.view == 2 || Reg_Ready() ) ) {
			rg.offset = to;
			rg.picked = 0;
			Reg_AskList();
		}
	} else if ( !Q_stricmp( arg, "sort" ) ) {
		if ( rg.view == 2 || Reg_Ready() ) {
			rg.sort = ( rg.sort + 1 ) % 3;
			for ( int s = 0; s < 3 && Cmd_Argc() > 2; s++ ) {		// (the console may name one: rating, new, name)
				if ( !Q_stricmp( Cmd_Argv( 2 ), regSorts[s] ) ) {
					rg.sort = s;
				}
			}
			rg.offset = 0;
			rg.picked = 0;
			Reg_AskList();
		}
	} else if ( !Q_stricmp( arg, "find" ) ) {
		if ( rg.view == 2 || Reg_Ready() ) {
			rg.find = Cmd_Argc() > 2 ? Cmd_ArgsFrom( 2 ) : Cvar_VariableString( "ui_ai_padawanPubFind" );
			rg.offset = 0;
			rg.picked = 0;
			Reg_AskList();
		}
	} else if ( !Q_stricmp( arg, "view" ) ) {
		int to = ( rg.view + 1 ) % 3;

		for ( int v = 0; v < 3 && Cmd_Argc() > 2; v++ ) {
			if ( !Q_stricmp( Cmd_Argv( 2 ), regViews[v] ) ) {
				to = v;
			}
		}
		// the list goes with its view: the one that shows now is another's
		rg.view = to;
		rg.offset = 0;
		rg.picked = 0;
		rg.total = 0;
		rg.list.clear();
		if ( to == 2 ) {
			int count = (int)rg.got.size(), old = Reg_OldCopies();

			rg.said = !count ? "" : va( "%i downloaded AI Padawan%s.", count, count == 1 ? "" : "s" );
			if ( old ) {		// (one line of the list's: a longer one runs into the help text under it)
				rg.said += va( " REMOVE OLD COPIES moves the %i this game is too new to play to the Recycle Bin.", old );
			}
		} else if ( Reg_On() ) {
			rg.said = "Asking the registry...";
		}
		if ( to == 2 || Reg_On() ) {
			Reg_AskList();
		}
	} else if ( !Q_stricmp( arg, "get" ) ) {
		const char	*can = picked ? Reg_Can( *picked ) : "";
		bool		anyway = !Q_stricmp( Cmd_Argv( 2 ), "anyway" );

		if ( !picked ) {
			Reg_Say( "Pick one of the list first." );
		} else if ( !strcmp( can, "mine" ) ) {
			Reg_Say( "That one is yours: it is here already." );
		} else if ( !strcmp( can, "have" ) ) {
			Reg_Say( "Its newest version is here already." );
		} else if ( Reg_Fit( *picked ) != FIT_YES && !anyway ) {
			// (the menu asks first, and then says anyway)
			Reg_Say( Reg_Clean( Reg_Get( *picked, "n" ) ) + " was not downloaded. " + Reg_FitWords( *picked )
				+ " To download it all the same: ai_padawan_registry get anyway" );
		} else if ( !Reg_IsPid( Reg_Get( *picked, "pid" ) ) || !Reg_IsSha( Reg_Get( *picked, "sha" ) ) || Reg_Int( *picked, "v" ) < 1 ) {
			Reg_Say( "The registry's line of it makes no sense: it is not downloaded." );
		} else if ( Reg_Ready() ) {
			regJob_t	job;
			std::string	net = va( "pub_%s_v%i", Reg_Get( *picked, "pid" ).c_str(), Reg_Int( *picked, "v" ) );

			job.kind = REG_GET;
			job.what = va( "/v1/file/%s/%i", Reg_Get( *picked, "pid" ).c_str(), Reg_Int( *picked, "v" ) );
			job.sha = Reg_Get( *picked, "sha" );
			job.info = *picked;
			job.info["net"] = net;
			if ( !Reg_WriteFile( va( "networks/%s.part", net.c_str() ), "" ) ) {		// (the folder is there)
				Reg_Say( "The networks folder cannot be written." );
			} else {
				job.path = FS_AIPadawanPath( va( "networks/%s.part", net.c_str() ) );		// (its own name until it is whole and checked)
				Reg_Queue( job );
				Reg_Say( "Downloading " + Reg_Clean( Reg_Get( *picked, "n" ) ) + "..." );
			}
		}
	} else if ( !Q_stricmp( arg, "forget" ) ) {
		std::string pid = picked ? Reg_Get( *picked, "pid" ) : "";

		if ( !rg.got.count( pid ) ) {
			Reg_Say( "No copy of that one is here." );
		} else {
			CL_AIPadawanNets_Remove( Reg_Get( rg.got[pid], "net" ) );
			rg.got.erase( pid );
			Reg_Save();
			Reg_Say( "Its copy is in the Recycle Bin." );
		}
	} else if ( !Q_stricmp( arg, "prune" ) ) {
		// the copies made for an older version than this game plays: no update of the game plays them again. One
		// made for a newer version stays: the game's next version may play it.
		std::vector<std::string>	old;
		int							failed = 0;

		for ( const auto &kv : rg.got ) {
			if ( Reg_Fit( kv.second ) == FIT_OLDER ) {
				old.push_back( kv.first );
			}
		}
		for ( const std::string &pid : old ) {
			std::string net = Reg_Get( rg.got[pid], "net" );

			if ( Reg_NetThere( net ) && !CL_AIPadawanNets_Remove( net ) ) {
				failed++;				// (it stays listed: its file is still here)
				continue;
			}
			rg.got.erase( pid );
		}
		if ( old.empty() ) {
			Reg_Say( "No copy here was made for an older version of the game than this one plays." );
		} else {
			int gone = (int)old.size() - failed;

			Reg_Save();
			Reg_Say( va( "%i old cop%s in the Recycle Bin", gone, gone == 1 ? "y is" : "ies are" )
				+ std::string( failed ? va( "; %i could not be moved there", failed ) : "" ) + ". They stay in the registry." );
		}
	} else if ( !Q_stricmp( arg, "spawn" ) || !Q_stricmp( arg, "unspawn" ) ) {
		std::string pid = picked ? Reg_Get( *picked, "pid" ) : "";

		if ( !rg.got.count( pid ) ) {
			Reg_Say( "GET it first: only a downloaded one can join your game." );
		} else if ( Q_stricmp( arg, "unspawn" ) && Reg_Fit( rg.got[pid] ) != FIT_YES ) {
			Reg_Say( Reg_Clean( Reg_Get( rg.got[pid], "n" ) ) + " cannot join a game here. " + Reg_FitWords( rg.got[pid] ) );
		} else if ( cls.state != CA_ACTIVE ) {
			Reg_Say( "Start or join a game first, then SPAWN it." );
		} else if ( !Q_stricmp( arg, "unspawn" ) ) {
			Cbuf_AddText( va( "ai_padawan remove pub%s\n", pid.c_str() ) );
			Reg_Say( Reg_Clean( Reg_Get( rg.got[pid], "n" ) ) + " was asked to leave." );
		} else {
			const regLine_t	&g = rg.got[pid];
			regLine_t		line;

			line["n"] = Reg_Get( g, "n" );
			line["m"] = Reg_Get( g, "m" );
			line["c1"] = Reg_Get( g, "c1" );
			line["c2"] = Reg_Get( g, "c2" );
			line["id"] = "pub" + pid;
			line["net"] = Reg_Get( g, "net" );
			if ( !Reg_Get( g, "fp" ).empty() ) {
				line["fp"] = Reg_Get( g, "fp" );			// (its side and Force powers, as its owner set them)
			}
			if ( !Reg_Get( g, "sh" ).empty() ) {
				line["sh"] = Reg_Get( g, "sh" );			// (its lightsaber's hilt)
			}
			Cbuf_AddText( va( "ai_padawan spawn \"%s\"\n", Reg_Text( line ).c_str() ) );
			Reg_Say( Reg_Clean( Reg_Get( g, "n" ) ) + " was asked into the game." );
		}
	} else if ( !Q_stricmp( arg, "spawnown" ) ) {
		// the project's free-for-all server takes only the player's own public padawans: its spawn carries a pass
		regLine_t	line = Reg_Parse( Cmd_Argv( 2 ) );
		int			n = Reg_PadFind( Reg_Get( line, "id" ).c_str() );
		std::string	pid = n >= 0 ? Reg_PadValue( n, "pub" ) : "";

		if ( !Reg_IsPid( pid ) ) {
			Reg_Say( "Only your own public AI Padawans can join this server: SHARE it first, on its card." );
			CL_AIPadawanTrain_Refused( Reg_Get( line, "id" ).c_str(), "only public AI Padawans join this server (SHARE, on its card)" );
		} else if ( Reg_Ready() ) {
			regJob_t job;

			job.kind = REG_PASS;
			job.key = Reg_Key( false );
			job.id = pid;
			job.what = Reg_Text( line );
			if ( job.key.empty() ) {
				Reg_Say( "This computer has no owner's key: its public AI Padawans are not yours here." );
				CL_AIPadawanTrain_Refused( Reg_Get( line, "id" ).c_str(), "this computer has no owner's key for it" );
			} else {
				Reg_Queue( job );
				Reg_Say( Reg_Clean( Reg_Get( line, "n" ) ) + " is asked into the game: the server brings it from the registry." );
			}
		}
	} else if ( !Q_stricmp( arg, "recordme" ) ) {
		Cvar_Set( "cl_ai_padawanRecordServers", atoi( Cmd_Argv( 2 ) ) ? "1" : "0" );
		Reg_Say( atoi( Cmd_Argv( 2 ) ) ? "The jk2bonsai servers record your play for training AI Padawans: Setup, JK2BONSAI turns it off."
			: "The jk2bonsai servers do not record you." );
	} else if ( !Q_stricmp( arg, "recordings" ) ) {
		std::string key = Reg_Key( false );

		if ( key.empty() ) {
			Cvar_Set( "ui_ai_padawanRecAsk", "Nothing of yours is recorded on the jk2bonsai servers." );
			Cvar_Set( "ui_ai_padawanRecCan", "0" );
		} else if ( Reg_Ready() ) {
			regJob_t job;

			job.kind = Q_stricmp( Cmd_Argv( 2 ), "forget" ) ? REG_RECORDINGS : REG_FORGET_RECORDINGS;
			job.key = key;
			Cvar_Set( "ui_ai_padawanRecAsk", "Asking the registry..." );
			Cvar_Set( "ui_ai_padawanRecCan", "0" );
			Reg_Queue( job );
		}
	} else if ( !Q_stricmp( arg, "share" ) ) {
		rg.shareId = Cmd_Argc() > 2 ? Cmd_Argv( 2 ) : Cvar_VariableString( "ui_ai_padawanPageId" );
		rg.said.clear();
		int			n = Reg_PadFind( rg.shareId.c_str() );
		auto		it = rg.own.find( rg.shareId );
		std::string	compared = it == rg.own.end() ? "" : Reg_Get( it->second, "lnet" );

		if ( Reg_On() && n >= 0 && Reg_IsPid( Reg_PadValue( n, "pub" ) )
			&& ( !rg.syncedAt || cls.realtime - rg.syncedAt > REG_SYNC_MSEC || cls.realtime < rg.syncedAt || compared != Reg_PadValue( n, "net" ) ) ) {
			rg.said = "Asking the registry...";
			Reg_AskSync();
		}
	} else if ( !Q_stricmp( arg, "publish" ) || !Q_stricmp( arg, "retire" ) ) {
		std::string	id = Cmd_Argc() > 2 ? Cmd_Argv( 2 ) : rg.shareId;
		int			n = Reg_PadFind( id.c_str() );

		if ( n < 0 ) {
			Reg_Say( "No AI Padawan has the id \"" + id + "\"." );
		} else if ( !Reg_Ready() ) {
		} else if ( !Q_stricmp( arg, "publish" ) ) {
			Reg_Publish( n, false );
		} else if ( !Reg_IsPid( Reg_PadValue( n, "pub" ) ) ) {
			Reg_Say( "It is not public." );
		} else if ( Reg_Key( false ).empty() ) {
			Reg_Say( "Your owner's key is not here (owner.key in the AI Padawans' folder): only its owner retires it." );
		} else {
			regJob_t job;

			job.kind = REG_RETIRE;
			job.key = Reg_Key( false );
			job.id = id;
			job.what = Reg_PadValue( n, "pub" );
			Reg_Queue( job );
			Reg_Say( "Retiring it..." );
		}
	} else if ( !Q_stricmp( arg, "key" ) ) {
		std::string key = Reg_ReadKey( REG_KEY );

		Com_Printf( "%s: %s\n", FS_AIPadawanPath( REG_KEY ), key.empty() ? "no owner's key yet" : va( "fingerprint %s", Reg_Sha( key ).substr( 0, 8 ).c_str() ) );
	} else if ( !Q_stricmp( arg, "email" ) ) {
		std::string	address = Cmd_Argc() > 2 ? Cmd_Argv( 2 ) : Cvar_VariableString( "ui_ai_padawanOwnerEmail" );
		std::string	key = Reg_Key( false );

		if ( !Q_stricmp( address.c_str(), "none" ) ) {
			address.clear();
		}
		if ( key.empty() ) {
			Reg_Say( "You have no owner's key yet: make an AI Padawan public first." );
		} else if ( !address.empty() && ( address.find( '@' ) == std::string::npos || address.find_first_of( " \"\\;" ) != std::string::npos ) ) {
			Reg_Say( "That is not an e-mail address." );
		} else if ( Reg_Ready() ) {
			regJob_t job;

			job.kind = REG_EMAIL;
			job.key = key;
			job.what = address;
			Reg_Queue( job );
			Cvar_Set( "ui_ai_padawanOwnerEmail", "" );		// (it is not kept here)
			Reg_Say( address.empty() ? "Asking the registry to forget the address..." : "Sending the address..." );
		}
	} else if ( !Q_stricmp( arg, "recover" ) ) {
		std::string	address = Cmd_Argc() > 2 ? Cmd_Argv( 2 ) : Cvar_VariableString( "ui_ai_padawanOwnerEmail" );
		std::string	fresh = Reg_ReadKey( REG_KEY_NEW );

		if ( address.find( '@' ) == std::string::npos || address.find_first_of( " \"\\;" ) != std::string::npos ) {
			Reg_Say( "Type the e-mail address the registry has for your key first." );
		} else if ( Reg_Ready() ) {
			if ( fresh.empty() ) {
				fresh = Reg_NewKey();
				if ( fresh.empty() || !Reg_WriteFile( REG_KEY_NEW, fresh + "\n" ) ) {
					fresh.clear();
				}
			}
			if ( fresh.empty() || Reg_Sha( fresh ).empty() ) {
				Reg_Say( "A new key could not be made." );
			} else {
				regJob_t job;

				job.kind = REG_RECOVER;
				job.what = address;
				job.sha = Reg_Sha( fresh );
				Reg_Queue( job );
				Cvar_Set( "ui_ai_padawanOwnerEmail", "" );
				Reg_Say( "Asking for a new key..." );
			}
		}
	} else if ( !Q_stricmp( arg, "recovered" ) ) {
		std::string fresh = Reg_ReadKey( REG_KEY_NEW );

		if ( fresh.empty() ) {
			Reg_Say( "No new key was asked for: LOST KEY first." );
		} else if ( Reg_Ready() ) {
			Reg_AskSync( fresh );
			Reg_Say( "Asking the registry whether the new key is the owner's now..." );
		}
	} else {
		Com_Printf( "ai_padawan_registry [show | refresh | select <row> | up | down | sort | find [text] | view [current | archive | downloaded] "
			"| get [anyway] | forget | prune | spawn | unspawn | share [id] | publish [id] | retire [id] | sync | key | email [address | none] "
			"| recover [address] | recovered]\n" );
		return;
	}
	Reg_Show();
}

void CL_AIPadawanRegistry_Init( void ) {
	cl_ai_padawanRegistry = Cvar_Get( "cl_ai_padawanRegistry", AI_PADAWAN_REGISTRY_DEFAULT, CVAR_ARCHIVE );
	// A config written before there was a registry holds its empty default (every archived cvar is written, defaults
	// too): it gets the registry once. Emptied after that, sharing stays off.
	cvar_t *given = Cvar_Get( "cl_ai_padawanRegistryGiven", "0", CVAR_ARCHIVE );
	if ( !given->integer ) {
		if ( !cl_ai_padawanRegistry->string[0] ) {
			Cvar_Set( "cl_ai_padawanRegistry", AI_PADAWAN_REGISTRY_DEFAULT );
		}
		Cvar_Set( "cl_ai_padawanRegistryGiven", "1" );
	}
	cl_ai_padawanRegistryAuto = Cvar_Get( "cl_ai_padawanRegistryAuto", "1", CVAR_ARCHIVE );
	rg.picked = -1;
	rg.email = -1;
	for ( int r = 0; r < REG_ROWS; r++ ) {
		for ( const char *name : { "Name", "Bonsai", "Self", "Rank", "Note", "Model" } ) {
			Cvar_Get( va( "ui_ai_padawanPub%i%s", r, name ), "", CVAR_TEMP );
		}
		Cvar_Get( va( "ui_ai_padawanPub%iThere", r ), "0", CVAR_TEMP );
	}
	Cvar_Get( "ui_ai_padawanPubPick", "-1", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanPubScroll", "none", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanPubCount", "0", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanPubSort", regSortNames[0], CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanPubView", regViewNames[0], CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanPubEmpty", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanPubInfo", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanPubCan", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanPubHere", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanPubWarnName", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanPubWarn", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanPubOld", "0", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanPubOldAsk", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanPubFind", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanRegSaid", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanRegBusy", "0", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanShareName", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanShareMode", "none", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanShareCan", "", CVAR_TEMP );
	for ( int i = 0; i < 4; i++ ) {
		Cvar_Get( va( "ui_ai_padawanShare%i", i ), "", CVAR_TEMP );
	}
	Cvar_Get( "ui_ai_padawanOwnerKey", "", CVAR_TEMP );
	Cvar_Get( "cl_ai_padawanRecordServers", "", CVAR_ARCHIVE );
	Cvar_Get( "aprec", "", CVAR_USERINFO | CVAR_TEMP );		// (the recording id: set from cl_ai_padawanRecordServers)
	Cvar_Get( "ui_ai_padawanRecAsk", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanRecCan", "0", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanOwnerMail", "", CVAR_TEMP );
	Cvar_Get( "ui_ai_padawanOwnerEmail", "", CVAR_TEMP );		// (typed in the menu; never kept)
	Cmd_AddCommand( "ai_padawan_registry", CL_AIPadawanRegistry_f );
}

/*
==================
CL_AIPadawanRegistry_Shutdown

The game closes: a request under way is left to end by itself (an upload may take a while).
==================
*/
void CL_AIPadawanRegistry_Shutdown( void ) {
	Cmd_RemoveCommand( "ai_padawan_registry" );
	if ( !regShared ) {
		return;
	}
	bool idle;

	{
		std::lock_guard<std::mutex> hold( regShared->lock );

		regShared->quit = true;
		idle = regShared->busy <= (int)regShared->done.size();
	}
	regShared->wake.notify_all();
	if ( regThread.joinable() ) {
		if ( idle ) {
			regThread.join();
		} else {
			regThread.detach();
		}
	}
	regShared.reset();
}
