/*
The character creator: player models joined from parts.

A player model named cc_<code> does not exist as files. <code> is a row of two-character part ids
("00" is an empty slot); an odd character at the end (the single outfit
colour of the first version) is ignored. When anything under models/players/cc_<code>/ is read:

  model.glm        is built here from models/players/_ccparts/tags.glm (the bolt tags, always
                   first) and <id>.glm for every id in the code. All parts are skinned to the same
                   skeleton, so joining is concatenating their surfaces and renumbering them.
  model_*.skin     is the parts' <id>.skin files, one after another: every part in its own colours.
                   A created character with chosen colours uses a colour skin instead, which the
                   renderer makes (src/renderer/tr_charcolors.cpp; cgame picks it, BG_PlayerSkinPath).
  icon_<skin>.jpg  is the portrait captured in the creator's screen when the character was applied
                   (CC_SavePortrait: one small file per character and colours in the home folder),
                   or the creator's own picture where there is none yet: another player's character,
                   whose portrait the client then makes here as the creator would (CC_WantedPortrait,
                   cl_scrn.cpp SCR_MakePortrait) when this PC has the parts.
  anything else    (sounds.cfg, ...) is read from models/players/_ccparts/ instead.

A feminine character's code ends in "f" after its part ids (an odd length past the 17 of the first
version's eight slots and colour digit). It wears the female body's version of a part where there is
one (<id>_f.glm and <id>_f.skin: same materials, so the same images and colours), and its sounds.cfg
is sounds_f.cfg, a female voice: cgame takes the gender from that file.

Heads stop at the neck's base. Their skirt of chest skin is <head>_k.glm and <head>_k.skin (for a
feminine character the female body's head's, <head>_kf), joined only under a torso that leaves the
neck's base open ("slot tors open" in its .ccm: the bare torso, round and V necks). A torso without
skin of its own ("slot tors open cloth") wears <head>_c, the same skirt set in under the skin's
surface up to its rim: under cloth alone the rim has nothing to meet.

Renderer, cgame and game then see an ordinary model, on every client and on the server, without the
combinations existing on disk.
*/

#include "../qcommon/q_shared.h"
#include "qcommon.h"

#include <deque>
#include <map>
#include <set>
#include <string>
#include <vector>

#define CC_PREFIX		"models/players/cc_"
#define CC_PARTS		"models/players/_ccparts/"
#define CC_MAX_PARTS	16
#define CC_PORTRAITS	"models/players/_ccp/"

// GLM layout (mdxmHeader_t and friends), as byte offsets: the structures are plain little-endian ints
#define GLM_NUMLODS			144
#define GLM_OFSLODS			148
#define GLM_NUMSURFACES		152
#define GLM_OFSHIERARCHY	156
#define GLM_OFSEND			160
#define GLM_HEADER			164
#define HIER_FIXED			144		// name[64], flags, shader[64], shaderIndex, parentIndex, numChildren
#define SURF_INDEX			4		// mdxmSurface_t::thisSurfaceIndex
#define SURF_OFSHEADER		8
#define SURF_OFSEND			36

static int CC_Int( const byte *p ) {
	int v;
	memcpy( &v, p, sizeof( v ) );
	return LittleLong( v );
}

static void CC_Put( std::vector<byte> &out, int at, int value ) {
	value = LittleLong( value );
	memcpy( &out[at], &value, sizeof( value ) );
}

static void CC_Append( std::vector<byte> &out, int value ) {
	value = LittleLong( value );
	const byte *p = (const byte *)&value;
	out.insert( out.end(), p, p + sizeof( value ) );
}

/*
Splits models/players/cc_<code>/<leaf>. Returns qfalse for any other path.
*/
static qboolean CC_Split( const char *qpath, char *code, int codeSize, const char **leaf ) {
	const char *start, *slash;

	if ( Q_stricmpn( qpath, CC_PREFIX, (int)strlen( CC_PREFIX ) ) ) {
		return qfalse;
	}
	start = qpath + strlen( CC_PREFIX );
	slash = strchr( start, '/' );
	if ( !slash || slash == start || slash - start >= codeSize ) {
		return qfalse;
	}
	Q_strncpyz( code, start, (int)( slash - start ) + 1 );
	Q_strlwr( code );
	*leaf = slash + 1;
	return qtrue;
}

/*
The part ids of a code, in order, without empty slots and without anything that is not an id.
*/
static int CC_Ids( const char *code, char ids[CC_MAX_PARTS][3] ) {
	int count = 0;
	size_t len = strlen( code );

	for ( size_t i = 0; i + 1 < len && count < CC_MAX_PARTS; i += 2 ) {
		if ( !isalnum( (unsigned char)code[i] ) || !isalnum( (unsigned char)code[i + 1] ) ) {
			return 0;
		}
		if ( code[i] == '0' && code[i + 1] == '0' ) {
			continue;
		}
		ids[count][0] = code[i];
		ids[count][1] = code[i + 1];
		ids[count][2] = 0;
		count++;
	}
	return count;
}

static qboolean CC_Feminine( const char *code ) {
	size_t len = strlen( code );

	return (qboolean)( len > 17 && ( len & 1 ) && code[len - 1] == 'f' );
}

/*
A part's file: for a feminine character the female body's version where there is one.
*/
static int CC_ReadPartFile( const char *code, const char *id, const char *ext, void **buf ) {
	int len = -1;

	if ( CC_Feminine( code ) && Q_stricmp( id, "tags" ) ) {
		len = FS_ReadFile( va( CC_PARTS "%s_f.%s", id, ext ), buf );
		if ( len > 0 && *buf ) {
			return len;
		}
		if ( *buf ) {
			FS_FreeFile( *buf );
			*buf = NULL;
		}
	}
	return FS_ReadFile( va( CC_PARTS "%s.%s", id, ext ), buf );
}

#define CC_SLOT_TORS	3			// the torso's place in the code (head hair helm tors ...)

/*
The skirt's file name, "<head>_k", "<head>_c" or "<head>_b", when the code's torso leaves the neck's
base open (its .ccm reads "slot tors open": the bare torso, round and V necks): the head's skirt of
chest skin is worn under it; "_c", set in up to its rim, under a torso without skin of its own ("slot
tors open cloth"); "_b" under one that is skin alone ("slot tors open bare": the bare torso, the male
body's), whose coarser levels of detail are fitted to that torso's top edge corner on corner (under
"_k", set in deeper there for the sake of cloth, the edge stood out of the shoulders as a point at a
distance). Heads stop at the neck's base, since the skirt showed through torsos that sit close on it.
NULL otherwise.
*/
/*
The head whose skirt a head without one of its own wears: the "skirt <head id>" line of the parts
package's defaults.cfg. qfalse where the package names none. (Read without the shared parser: a
caller of the file system may be in the middle of using it.)
*/
static qboolean CC_FallbackSkirtHead( char id[3] ) {
	void		*buf = NULL;
	qboolean	found = qfalse;

	if ( FS_ReadFile( CC_PARTS "defaults.cfg", &buf ) <= 0 || !buf ) {
		return qfalse;
	}
	for ( const char *p = (const char *)buf; p && *p; p = strchr( p, '\n' ) ) {
		while ( *p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' ) {
			p++;
		}
		if ( !Q_stricmpn( p, "skirt", 5 ) && ( p[5] == ' ' || p[5] == '\t' ) ) {
			for ( p += 5; *p == ' ' || *p == '\t'; p++ ) {
			}
			if ( p[0] > ' ' && p[1] > ' ' && (unsigned char)p[2] <= ' ' ) {
				id[0] = p[0];
				id[1] = p[1];
				id[2] = 0;
				found = qtrue;
			}
			break;
		}
	}
	FS_FreeFile( buf );
	return found;
}

static const char *CC_SkirtHead( const char *code, char name[8] ) {
	void		*buf = NULL;
	qboolean	open, cloth, bare;

	if ( strlen( code ) < 2 * CC_SLOT_TORS + 2 || ( code[0] == '0' && code[1] == '0' ) ) {
		return NULL;
	}
	if ( FS_ReadFile( va( CC_PARTS "%c%c.ccm", code[2 * CC_SLOT_TORS], code[2 * CC_SLOT_TORS + 1] ), &buf ) <= 0 || !buf ) {
		return NULL;
	}
	open = (qboolean)( strstr( (const char *)buf, "slot tors open" ) != NULL );
	cloth = (qboolean)( strstr( (const char *)buf, "slot tors open cloth" ) != NULL );
	bare = (qboolean)( strstr( (const char *)buf, "slot tors open bare" ) != NULL && !CC_Feminine( code ) );
	FS_FreeFile( buf );
	if ( !open ) {
		return NULL;
	}
	name[0] = code[0];
	name[1] = code[1];
	name[2] = '_';
	name[3] = cloth ? 'c' : bare ? 'b' : 'k';
	name[4] = 0;
	if ( bare && FS_ReadFile( va( CC_PARTS "%s.glm", name ), NULL ) <= 0 ) {
		name[3] = 'k';								// (a parts package from before "_b": the skirt for skin and cloth)
		if ( FS_ReadFile( va( CC_PARTS "%s.glm", name ), NULL ) <= 0 ) {
			name[3] = 'b';							// (a head without a skirt: the package's fallback, below)
		}
	}
	// A head made for another body, or cut from a whole one, has no skirt of its own: under an open
	// torso there was nothing between its neck and the torso's top edge, and the wall behind showed
	// through. It wears the skirt of the head the package names for that, in the character's skin tone.
	if ( FS_ReadFile( va( CC_PARTS "%s.glm", name ), NULL ) <= 0 ) {
		char	other[3];

		if ( !CC_FallbackSkirtHead( other ) ) {
			return NULL;
		}
		name[0] = other[0];
		name[1] = other[1];
	}
	return name;
}

struct ccSurface_t {
	const byte	*info;				// its mdxmSurfHierarchy_t
	const byte	*lod[8];			// its mdxmSurface_t per LOD
	int			size[8];
};

/*
Checks one part file and lists its surfaces. Returns the number of LODs, 0 if the file is unusable.
*/
static int CC_ReadPart( const byte *glm, int len, std::vector<ccSurface_t> &surfaces ) {
	if ( len < GLM_HEADER || memcmp( glm, "2LGM", 4 ) ) {
		return 0;
	}
	int numLods = CC_Int( glm + GLM_NUMLODS );
	int numSurfaces = CC_Int( glm + GLM_NUMSURFACES );
	int ofsLods = CC_Int( glm + GLM_OFSLODS );

	if ( numLods < 1 || numLods > 8 || numSurfaces < 1 || numSurfaces > 1024 || ofsLods <= 0 || ofsLods >= len
		|| GLM_HEADER + numSurfaces * 4 > len ) {
		return 0;
	}
	size_t first = surfaces.size();
	for ( int i = 0; i < numSurfaces; i++ ) {
		int ofs = GLM_HEADER + CC_Int( glm + GLM_HEADER + i * 4 );
		if ( ofs < 0 || ofs + HIER_FIXED > len ) {
			return 0;
		}
		ccSurface_t s;
		memset( &s, 0, sizeof( s ) );
		s.info = glm + ofs;
		surfaces.push_back( s );
	}
	int lod = ofsLods;
	for ( int l = 0; l < numLods; l++ ) {
		if ( lod + 4 + numSurfaces * 4 > len ) {
			return 0;
		}
		int table = lod + 4;
		for ( int i = 0; i < numSurfaces; i++ ) {
			int ofs = table + CC_Int( glm + table + i * 4 );
			if ( ofs < 0 || ofs + 40 > len ) {
				return 0;
			}
			int size = CC_Int( glm + ofs + SURF_OFSEND );
			if ( size < 40 || ofs + size > len ) {
				return 0;
			}
			surfaces[first + i].lod[l] = glm + ofs;
			surfaces[first + i].size[l] = size;
		}
		lod += CC_Int( glm + lod );
	}
	return numLods;
}

/*
Builds the joined model. Returns qfalse when no part could be read.
*/
static qboolean CC_BuildModel( const char *code, std::vector<byte> &out ) {
	char ids[CC_MAX_PARTS][3];
	int numIds = CC_Ids( code, ids );
	std::vector<void *> files;
	std::vector<ccSurface_t> surfaces;
	const byte *header = NULL;
	int numLods = 8;
	int bodies = 0;
	char skirtHead[8];
	const char *skirt = CC_SkirtHead( code, skirtHead );

	for ( int i = -1; i < numIds + ( skirt ? 1 : 0 ); i++ ) {
		void *buf = NULL;
		int len = i == numIds ? FS_ReadFile( va( CC_PARTS "%s%s.glm", skirt, CC_Feminine( code ) ? "f" : "" ), &buf )	// the head's skirt
			: CC_ReadPartFile( code, i < 0 ? "tags" : ids[i], "glm", &buf );
		if ( i == numIds && ( len <= 0 || !buf ) ) {
			if ( buf ) {
				FS_FreeFile( buf );
			}
			continue;									// (a head without one)
		}
		if ( len <= 0 || !buf ) {
			if ( i >= 0 ) {
				Com_DPrintf( "cc_%s: part %s is not installed\n", code, ids[i] );
			}
			continue;
		}
		files.push_back( buf );
		size_t before = surfaces.size();
		int lods = CC_ReadPart( (const byte *)buf, len, surfaces );
		if ( !lods ) {
			surfaces.resize( before );
			Com_Printf( S_COLOR_YELLOW "cc_%s: part %s is not a usable model\n", code,
				i < 0 ? "tags" : i == numIds ? "(the head's skirt)" : ids[i] );
			continue;
		}
		if ( !header ) {
			header = (const byte *)buf;
		}
		if ( lods < numLods ) {
			numLods = lods;
		}
		if ( i >= 0 ) {
			bodies++;
		}
	}
	if ( bodies && header && !surfaces.empty() ) {
		int num = (int)surfaces.size();

		out.assign( header, header + GLM_HEADER );
		out.resize( GLM_HEADER + num * 4 );
		for ( int i = 0; i < num; i++ ) {					// surface 0 is the root, the rest its children
			CC_Put( out, GLM_HEADER + i * 4, (int)out.size() - GLM_HEADER );
			out.insert( out.end(), surfaces[i].info, surfaces[i].info + HIER_FIXED - 12 );
			CC_Append( out, 0 );							// shaderIndex
			CC_Append( out, i ? 0 : -1 );					// parentIndex
			CC_Append( out, i ? 0 : num - 1 );				// numChildren
			if ( !i ) {
				for ( int c = 1; c < num; c++ ) {
					CC_Append( out, c );
				}
			}
		}
		int ofsLods = (int)out.size();
		for ( int l = 0; l < numLods; l++ ) {
			int lod = (int)out.size();
			out.resize( lod + 4 + num * 4 );
			for ( int i = 0; i < num; i++ ) {
				int at = (int)out.size();
				CC_Put( out, lod + 4 + i * 4, at - ( lod + 4 ) );
				out.insert( out.end(), surfaces[i].lod[l], surfaces[i].lod[l] + surfaces[i].size[l] );
				CC_Put( out, at + SURF_INDEX, i );
				CC_Put( out, at + SURF_OFSHEADER, -at );
			}
			CC_Put( out, lod, (int)out.size() - lod );
		}
		CC_Put( out, GLM_NUMLODS, numLods );
		CC_Put( out, GLM_OFSLODS, ofsLods );
		CC_Put( out, GLM_NUMSURFACES, num );
		CC_Put( out, GLM_OFSHIERARCHY, GLM_HEADER + num * 4 );
		CC_Put( out, GLM_OFSEND, (int)out.size() );
	}
	for ( size_t i = 0; i < files.size(); i++ ) {
		FS_FreeFile( files[i] );
	}
	return (qboolean)!out.empty();
}

static qboolean CC_BuildSkin( const char *code, std::vector<byte> &out ) {
	char ids[CC_MAX_PARTS][3];
	int numIds = CC_Ids( code, ids );

	char skirtHead[8];
	const char *skirt = CC_SkirtHead( code, skirtHead );

	for ( int i = 0; i < numIds + ( skirt ? 1 : 0 ); i++ ) {
		void *buf = NULL;
		int len = i == numIds ? FS_ReadFile( va( CC_PARTS "%s%s.skin", skirt, CC_Feminine( code ) ? "f" : "" ), &buf )
			: CC_ReadPartFile( code, ids[i], "skin", &buf );
		if ( len > 0 && buf ) {
			out.insert( out.end(), (const byte *)buf, (const byte *)buf + len );
			if ( out.back() != '\n' ) {
				out.push_back( '\n' );
			}
		}
		if ( buf ) {
			FS_FreeFile( buf );
		}
	}
	return (qboolean)!out.empty();
}

/*
The file a created character's portrait is kept in: models/players/_ccp/<code>_<colours' hash>.jpg
under base/ in the home folder, whatever game folder is in use. The colour code can be 36
characters, which with the part code is more than a path may have: it goes in as a hash.
*/
static unsigned CC_SkinHash( const char *skin, int skinLen ) {
	unsigned	hash = 2166136261u;

	if ( skinLen == 9 && skin[0] == '~' ) {		// a hash already (CC_IconName)
		char hex[9];

		Q_strncpyz( hex, skin + 1, sizeof( hex ) );
		return (unsigned)strtoul( hex, NULL, 16 );
	}
	for ( int i = 0; i < skinLen; i++ ) {
		hash = ( hash ^ (byte)tolower( (byte)skin[i] ) ) * 16777619u;
	}
	return hash;
}

static qboolean CC_PortraitPath( const char *code, const char *skin, int skinLen, char *out, int outSize ) {
	char		lower[MAX_QPATH];

	if ( !code[0] || strlen( code ) > 30 || skinLen <= 0 ) {
		return qfalse;
	}
	Q_strncpyz( lower, code, sizeof( lower ) );
	Q_strlwr( lower );
	Com_sprintf( out, outSize, CC_PORTRAITS "%s_%08x.jpg", lower, CC_SkinHash( skin, skinLen ) );
	return qtrue;
}

/*
Portraits wanted: a created character whose portrait is asked for and that has none kept here (another
player's, or an AI Padawan made on another PC). The name the portrait is read under has only its colours'
hash, so each name CC_IconName gives is remembered with the character it is of ("cc_<code>/<skin>"); when
reading it finds no portrait, that character is wanted, once a session. The client draws and keeps it
(cl_scrn.cpp SCR_MakePortrait, which takes them one by one: CC_WantedPortrait).
*/
static std::map<std::string, std::string>	ccIconOf;		// the portrait's name, lower case and without extension -> "cc_<code>/<skin>"
static std::deque<std::string>				ccWanted;
static std::set<std::string>				ccAsked;

static std::string CC_IconKey( const char *name, int len ) {
	std::string key( name, len );

	for ( char &ch : key ) {
		ch = (char)tolower( (byte)ch );
	}
	return key;
}

static void CC_IconSeen( const char *hashed, const char *name, const char *slash, const char *skin, int skinLen ) {
	const char	*dot = strchr( hashed + ( slash - name ), '.' );
	std::string	key = CC_IconKey( hashed, dot ? (int)( dot - hashed ) : (int)strlen( hashed ) );

	if ( ccIconOf.size() < 4096 && !ccIconOf.count( key ) ) {
		const char *model = name + strlen( "models/players/" );

		ccIconOf[key] = std::string( model, slash - model ) + "/" + std::string( skin, skinLen );
	}
}

static void CC_PortraitMissing( const char *code, const char *leaf ) {
	const char	*dot = strchr( leaf, '.' );
	char		name[MAX_QPATH];

	Com_sprintf( name, sizeof( name ), CC_PREFIX "%s/%.*s", code, dot ? (int)( dot - leaf ) : (int)strlen( leaf ), leaf );
	auto it = ccIconOf.find( CC_IconKey( name, (int)strlen( name ) ) );
	if ( it != ccIconOf.end() && !ccAsked.count( it->second ) && ccAsked.size() < 1024 ) {
		ccAsked.insert( it->second );
		ccWanted.push_back( it->second );
	}
}

// the next created character whose portrait is wanted ("cc_<code>/<skin>"), or qfalse
qboolean CC_WantedPortrait( char *model, int size ) {
	if ( ccWanted.empty() ) {
		return qfalse;
	}
	Q_strncpyz( model, ccWanted.front().c_str(), size );
	ccWanted.pop_front();
	return qtrue;
}

/*
The name a created character's portrait is drawn under. Game code asks for
models/players/cc_<code>/icon_<skin>, and the skin is the colour code: with more than four chosen
colours that is past the 63 characters a picture's name may have, and nothing was drawn. The
renderer asks under models/players/cc_<code>/icon_~<the skin's hash> instead (always 55
characters with a 21 character code), which the file reading here understands. Team skins keep
their names. Returns qfalse for any other name.
*/
qboolean CC_IconName( const char *name, char *out, int outSize ) {
	const char	*slash, *skin, *dot;
	int			len;

	if ( !name || Q_stricmpn( name, CC_PREFIX, (int)strlen( CC_PREFIX ) ) ) {
		return qfalse;
	}
	slash = strchr( name + strlen( CC_PREFIX ), '/' );
	if ( !slash || Q_stricmpn( slash + 1, "icon_", 5 ) ) {
		return qfalse;
	}
	skin = slash + 6;
	dot = strchr( skin, '.' );
	len = dot ? (int)( dot - skin ) : (int)strlen( skin );
	if ( len <= 0 || skin[0] == '~' || ( len == 3 && !Q_stricmpn( skin, "red", 3 ) ) || ( len == 4 && !Q_stricmpn( skin, "blue", 4 ) )
		|| skin - name > outSize - 16 ) {
		return qfalse;
	}
	Com_sprintf( out, outSize, "%.*s~%08x%s", (int)( skin - name ), name, CC_SkinHash( skin, len ), dot ? dot : "" );
	CC_IconSeen( out, name, slash, skin, len );
	return qtrue;
}

/*
"cc_<code>/<skin>", the way the model cvar names a created character -> its portrait's file.
*/
static qboolean CC_PortraitOfModel( const char *model, char *out, int outSize ) {
	char		code[MAX_QPATH];
	const char	*slash = strchr( model, '/' );

	if ( Q_stricmpn( model, "cc_", 3 ) || !slash || slash - model - 3 >= (int)sizeof( code ) ) {
		return qfalse;
	}
	Q_strncpyz( code, model + 3, (int)( slash - model - 3 ) + 1 );
	return CC_PortraitPath( code, slash + 1, (int)strlen( slash + 1 ), out, outSize );
}

/*
Keeps a portrait (a JPEG) for the created character "cc_<code>/<skin>". The renderer calls this
with what it captured from the creator's screen (tr_backend.cpp RB_CC_Portrait).
*/
void CC_SavePortrait( const char *model, const byte *jpg, int len ) {
	char			path[MAX_QPATH];
	fileHandle_t	f;

	if ( !jpg || len <= 0 || !CC_PortraitOfModel( model, path, sizeof( path ) ) ) {
		return;
	}
	f = FS_SV_FOpenFileWrite( va( BASEGAME "/%s", path ) );
	if ( !f ) {
		Com_Printf( "Character creator: could not write the portrait %s\n", path );
		return;
	}
	FS_Write( jpg, len, f );
	FS_FCloseFile( f );
	Com_DPrintf( "Character creator: portrait of %s kept as %s\n", model, path );
}

/*
The portrait kept for models/players/cc_<code>/icon_<skin>.jpg, read from the home folder itself
(not through the search paths: it is this player's own file, whatever the server allows).
Returns -1 when there is none.
*/
static int CC_ReadPortrait( const char *code, const char *leaf, void **buffer ) {
	char			path[MAX_QPATH];
	const char		*dot = strrchr( leaf, '.' );
	fileHandle_t	f = 0;
	int				len;

	if ( Q_stricmpn( leaf, "icon_", 5 ) || !dot || Q_stricmp( dot, ".jpg" )
		|| !CC_PortraitPath( code, leaf + 5, (int)( dot - leaf - 5 ), path, sizeof( path ) ) ) {
		return -1;
	}
	if ( !FS_SV_FileExists( va( BASEGAME "/%s", path ) ) ) {
		return -1;
	}
	len = FS_SV_FOpenFileRead( va( BASEGAME "/%s", path ), &f );
	if ( !f || len <= 0 ) {
		if ( f ) {
			FS_FCloseFile( f );
		}
		return -1;
	}
	if ( buffer ) {
		byte *buf = (byte *)Z_Malloc( len + 1, TAG_FILESYS, qfalse );

		FS_Read( buf, len, f );
		buf[len] = 0;
		*buffer = buf;
	}
	FS_FCloseFile( f );
	return len;
}

/*
For a path under a joined model that is not built here: the path of the shared file to use.
*/
static void CC_SharedPath( const char *code, const char *leaf, char *out, int outSize ) {
	size_t len = strlen( leaf );

	// sounds.cfg, sounds_default.cfg, sounds_<skin>.cfg: a feminine character's voice is female
	if ( CC_Feminine( code ) && !Q_stricmpn( leaf, "sounds", 6 ) && len > 4 && !Q_stricmp( leaf + len - 4, ".cfg" ) ) {
		Com_sprintf( out, outSize, CC_PARTS "sounds_f.cfg" );
	} else if ( !Q_stricmpn( leaf, "icon_", 5 ) && Q_stricmpn( leaf, "icon_red.", 9 ) && Q_stricmpn( leaf, "icon_blue.", 10 )
		&& strchr( leaf, '.' ) ) {
		// icon_<colour code>: a stock cgame asks for the portrait by skin, and the skin is the colours
		Com_sprintf( out, outSize, CC_PARTS "icon_default%s", strchr( leaf, '.' ) );
	} else {
		Com_sprintf( out, outSize, CC_PARTS "%s", leaf );
	}
}

qboolean CC_RedirectPath( const char *qpath, char *out, int outSize ) {
	char code[MAX_QPATH];
	const char *leaf;

	if ( !CC_Split( qpath, code, sizeof( code ), &leaf ) ) {
		return qfalse;
	}
	CC_SharedPath( code, leaf, out, outSize );
	return qtrue;
}

/*
FS_ReadFile for paths under a joined model. Returns -2 when qpath is not one (the caller reads it
normally), otherwise the length or -1 as FS_ReadFile does.
*/
int CC_ReadFile( const char *qpath, void **buffer ) {
	char code[MAX_QPATH];
	char redirect[MAX_QPATH];
	const char *leaf;
	std::vector<byte> out;
	qboolean built;

	if ( !CC_Split( qpath, code, sizeof( code ), &leaf ) ) {
		return -2;
	}
	if ( !Q_stricmp( leaf, "model.glm" ) ) {
		built = CC_BuildModel( code, out );
	} else if ( !Q_stricmpn( leaf, "model_", 6 ) && strlen( leaf ) > 5 && !Q_stricmp( leaf + strlen( leaf ) - 5, ".skin" ) ) {
		built = CC_BuildSkin( code, out );
	} else {
		int len = CC_ReadPortrait( code, leaf, buffer );

		if ( len > 0 ) {
			return len;
		}
		if ( !Q_stricmpn( leaf, "icon_~", 6 ) ) {
			CC_PortraitMissing( code, leaf );	// (none kept here: the client makes one)
		}
		CC_SharedPath( code, leaf, redirect, sizeof( redirect ) );
		return FS_ReadFile( redirect, buffer );
	}
	if ( !built ) {
		if ( buffer ) {
			*buffer = NULL;
		}
		return -1;
	}
	if ( buffer ) {
		byte *buf = (byte *)Z_Malloc( (int)out.size() + 1, TAG_FILESYS, qfalse );
		memcpy( buf, &out[0], out.size() );
		buf[out.size()] = 0;
		*buffer = buf;
	}
	return (int)out.size();
}
