/*
AI Padawans' folder: what older versions kept elsewhere is moved into it, once, at start.

Everything AI Padawans record and make is in one folder, fs_aiPadawanPath (files.cpp, "AI PADAWANS'
FOLDER"). Older versions kept a hosted game's recording in <home>/<mod>/recordings, a network in
<home>/<mod>/ai_padawan, and this computer's player's play and profiles.txt in <home>/ai_padawan, where
<home> could be the documents folder. Those files are moved (not copied) into hosted/, networks/,
me/ and profiles.txt of the folder; a name already taken there gets _2, _3 and so on. profiles.txt
names each session's file: those names are rewritten to the files' new places. fs_aiPadawanMigrate 0
(set on the command line) moves nothing: the trainer's practice servers run with a folder of their own.
*/

#include "q_shared.h"
#include "qcommon.h"

#include <algorithm>
#include <cstdio>
#include <initializer_list>
#include <string>
#include <vector>
#include <utility>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

static int											mig_moved;
static std::vector<std::pair<std::string, std::string>>	mig_fields;		// a session's old file field, its new one
static std::vector<std::pair<std::string, std::string>>	mig_scanned;	// a .players file's old name, its new one

static std::string Mig_Norm( const char *path ) {
	std::string s = path;

	for ( char &c : s ) {
		if ( c == '\\' ) {
			c = '/';
		}
	}
	while ( s.size() > 1 && s.back() == '/' ) {
		s.pop_back();
	}
	return s;
}

// the folder's own path, links and junctions followed (Windows); as given when it is not there
static std::string Mig_Real( const std::string &path ) {
#ifdef _WIN32
	HANDLE	h = CreateFileA( path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
				FILE_FLAG_BACKUP_SEMANTICS, NULL );
	char	real[MAX_OSPATH];
	DWORD	len = 0;

	if ( h != INVALID_HANDLE_VALUE ) {
		len = GetFinalPathNameByHandleA( h, real, sizeof( real ), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS );
		CloseHandle( h );
	}
	if ( len > 0 && len < sizeof( real ) ) {
		return !strncmp( real, "\\\\?\\", 4 ) ? real + 4 : real;
	}
#endif
	return path;
}

// one folder, however it is written: a folder reached through a link or junction (as a worktree's .local) is the
// same as its target, else the start would "move" its files onto themselves under new names
static bool Mig_Same( const std::string &a, const std::string &b ) {
	return !Q_stricmp( Mig_Norm( a.c_str() ).c_str(), Mig_Norm( b.c_str() ).c_str() )
		|| !Q_stricmp( Mig_Norm( Mig_Real( a ).c_str() ).c_str(), Mig_Norm( Mig_Real( b ).c_str() ).c_str() );
}

static bool Mig_EndsWith( const std::string &s, const char *end ) {
	size_t n = strlen( end );

	return s.size() > n && !Q_stricmp( s.c_str() + s.size() - n, end );
}

// the files of a folder (not its folders) whose names end in one of the extensions
static std::vector<std::string> Mig_List( const std::string &dir, std::initializer_list<const char *> exts ) {
	std::vector<std::string>	out;
	const char					**files;
	int							n, i;

	files = Sys_ListFiles( dir.c_str(), "", NULL, &n, qfalse );
	for ( i = 0; i < n; i++ ) {
		for ( const char *e : exts ) {
			if ( Mig_EndsWith( files[i], e ) ) {
				out.push_back( files[i] );
				break;
			}
		}
	}
	Sys_FreeFileList( files );
	return out;
}

static bool Mig_Move( const std::string &from, const std::string &rel ) {
	char to[MAX_OSPATH];

	Q_strncpyz( to, FS_AIPadawanPath( rel.c_str() ), sizeof( to ) );
	if ( FS_CreatePath( to ) || rename( from.c_str(), to ) ) {
		Com_Printf( S_COLOR_YELLOW "AI Padawans: %s could not be moved to %s\n", from.c_str(), to );
		return false;
	}
	mig_moved++;
	return true;
}

// name.ext, or name_2.ext, name_3.ext ... the first not in the folder
static std::string Mig_FreeName( const char *sub, const std::string &name ) {
	size_t		dot = name.find( '.' );
	std::string	stem = name.substr( 0, dot ), ext = dot == std::string::npos ? "" : name.substr( dot );

	for ( int k = 2; FS_AIPadawanSize( ( std::string( sub ) + "/" + stem + ext ).c_str() ) >= 0; k++ ) {
		stem = name.substr( 0, dot ) + "_" + std::to_string( k );
	}
	return stem + ext;
}

// a recordings folder of an older version: each game's files (one name, several extensions) to hosted/
static void Mig_Recordings( const std::string &dir, const std::string &mod ) {
	static const char *const	kinds[] = { ".svrec", ".players", ".obs", ".live.obs", ".states.svrec" };
	std::vector<std::string>	files = Mig_List( dir, { ".svrec", ".players", ".obs" } );
	std::vector<std::string>	stems;

	for ( const std::string &f : files ) {
		std::string stem = f.substr( 0, f.find( '.' ) );

		if ( std::find( stems.begin(), stems.end(), stem ) == stems.end() ) {
			stems.push_back( stem );
		}
	}
	for ( const std::string &stem : stems ) {
		std::string	to = stem;

		for ( int k = 2;; k++ ) {									// a name none of the game's files have in hosted/
			bool taken = false;

			for ( const char *e : kinds ) {
				taken = taken || FS_AIPadawanSize( ( "hosted/" + to + e ).c_str() ) >= 0;
			}
			if ( !taken ) {
				break;
			}
			to = stem + "_" + std::to_string( k );
		}
		for ( const std::string &f : files ) {
			if ( f.substr( 0, f.find( '.' ) ) == stem ) {
				Mig_Move( dir + "/" + f, "hosted/" + to + f.substr( stem.size() ) );
			}
		}
		mig_fields.push_back( { mod + "/recordings/" + stem + ".svrec", "hosted/" + to + ".svrec" } );
		if ( to != stem ) {
			mig_scanned.push_back( { stem + ".players", to + ".players" } );
		}
	}
}

// profiles.txt's file names to the files' new places
static void Mig_Profiles( void ) {
	void		*data;
	int			len = FS_AIPadawanReadFile( "profiles.txt", &data );
	std::string	text, out;
	bool		changed = false;

	if ( len <= 0 || !data ) {
		return;
	}
	text.assign( (const char *)data, len );
	FS_FreeFile( data );
	for ( size_t at = 0; at < text.size(); ) {
		size_t		nl = text.find( '\n', at );
		std::string	line = text.substr( at, nl == std::string::npos ? std::string::npos : nl + 1 - at );
		size_t		q1 = line.find( '"' ), q2 = q1 == std::string::npos ? q1 : line.find( '"', q1 + 1 );

		at = nl == std::string::npos ? text.size() : nl + 1;
		if ( q2 != std::string::npos && !line.compare( 0, 8, "session " ) ) {
			std::string	field = line.substr( q1 + 1, q2 - q1 - 1 ), to = field;
			size_t		rec = Mig_Norm( field.c_str() ).find( "/recordings/" );

			if ( !Q_stricmpn( field.c_str(), "ai_padawan/me/", 14 ) ) {
				to = field.substr( strlen( "ai_padawan/" ) );
			} else if ( rec != std::string::npos ) {
				to = "hosted/" + field.substr( rec + strlen( "/recordings/" ) );
			}
			for ( const auto &m : mig_fields ) {				// (a file that got another name)
				if ( Mig_Same( m.first, field ) ) {
					to = m.second;
				}
			}
			if ( to != field ) {
				line.replace( q1 + 1, q2 - q1 - 1, to );
				changed = true;
			}
		} else if ( q2 != std::string::npos && !line.compare( 0, 8, "scanned " ) ) {
			std::string field = line.substr( q1 + 1, q2 - q1 - 1 );

			for ( const auto &m : mig_scanned ) {
				if ( m.first == field ) {						// (both: which folder's game was scanned is not known)
					line += "scanned \"" + m.second + "\"\n";
					changed = true;
				}
			}
		}
		out += line;
	}
	if ( changed ) {
		fileHandle_t f = FS_AIPadawanOpenWrite( "profiles.txt" );

		if ( f ) {
			FS_Write( out.data(), (int)out.size(), f );
			FS_FCloseFile( f );
			Com_Printf( "AI Padawans: profiles.txt now names the files' new places\n" );
		}
	}
}

void AIPad_Migrate( void ) {
	std::vector<std::string>	bases;
	std::string					root = FS_AIPadawanRoot();

	mig_moved = 0;
	mig_fields.clear();
	mig_scanned.clear();
	// a program started with a folder of its own for a while (the trainer's practice servers) moves nothing
	// into it: the player's own folder would be emptied into that one
	if ( !Cvar_Get( "fs_aiPadawanMigrate", "1", CVAR_INIT )->integer ) {
		return;
	}
	for ( const char *cv : { "fs_homepath", "fs_basepath" } ) {
		std::string b = Cvar_VariableString( cv );
		bool		seen = b.empty();

		for ( const std::string &o : bases ) {
			seen = seen || Mig_Same( o, b );
		}
		if ( !seen ) {
			bases.push_back( b );
		}
	}
	for ( const std::string &base : bases ) {
		const char	**dirs;
		int			n, i;

		// each mod's folder: its recordings and networks
		dirs = Sys_ListFiles( base.c_str(), "/", NULL, &n, qfalse );
		for ( i = 0; i < n; i++ ) {
			std::string	mod = dirs[i], dir = base + "/" + mod;

			if ( mod == "." || mod == ".." || Mig_Same( dir, root ) ) {
				continue;
			}
			Mig_Recordings( dir + "/recordings", mod );
			if ( !Q_stricmp( mod.c_str(), "ai_padawan" ) ) {
				continue;										// (the older own folder: below)
			}
			for ( const std::string &f : Mig_List( dir + "/ai_padawan", { ".jkpn", ".json" } ) ) {
				std::string to = Mig_FreeName( "networks", f );

				if ( Mig_Move( dir + "/ai_padawan/" + f, "networks/" + to ) && to != f ) {
					Com_Printf( "AI Padawans: the network %s of %s is now networks/%s\n", f.c_str(), mod.c_str(), to.c_str() );
				}
			}
		}
		Sys_FreeFileList( dirs );

		// this computer's player's play and profiles, when the folder is elsewhere
		std::string own = base + "/ai_padawan";

		if ( Mig_Same( own, root ) ) {
			continue;
		}
		for ( const std::string &f : Mig_List( own + "/me", { ".obs" } ) ) {
			std::string to = Mig_FreeName( "me", f );

			if ( Mig_Move( own + "/me/" + f, "me/" + to ) ) {
				mig_fields.push_back( { "ai_padawan/me/" + f, "me/" + to } );
			}
		}
		if ( FS_AIPadawanSize( "profiles.txt" ) < 0 ) {
			FILE *f = fopen( ( own + "/profiles.txt" ).c_str(), "rb" );

			if ( f ) {
				fclose( f );
				Mig_Move( own + "/profiles.txt", "profiles.txt" );
			}
		}
	}
	Mig_Profiles();
	if ( mig_moved ) {
		Com_Printf( "AI Padawans: %i file%s of older versions moved into %s\n", mig_moved, mig_moved == 1 ? "" : "s", root.c_str() );
	}
}
