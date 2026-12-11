/*
AI Padawans: a network presses a bot's keys.

A bot's input reaches the server from the game code's bot code (BOTLIB_USER_COMMAND). For a bot
that is an AI Padawan (its userinfo has the key ai_padawan), with a network loaded
(sv_ai_padawanNet), the server gives the game code the network's input instead. Nothing else of the
bot changes: it is the same client, moved by the same game code, from a usercmd_t.

What it sees (an observation) and what it does (an action) are made in qcommon/ai_padawan_obs.cpp,
every 50 ms of the game (a step), only from what a client is sent in a snapshot: the server makes
them after each frame from the state a snapshot would hold, and a client makes the same for its own
player (client/cl_ai_padawan.cpp). They are made for every player, human or bot, and written to a
file when asked (sv_ai_padawanObs, gamereplay <name> observe): that file is what a network is
trained on, so it learns from exactly what it will be given in a game.

The network is a file (ai_padawan/<name>.jkpn): tensors by name, and the widths of its layers. Its
arithmetic is below (Net_Forward): small layers over the bot's own state and over each thing
around it, a weighing of those things (attention), a recurrent layer that remembers, and one
number for each choice it has. trainer/network.py does the same in Python.

A network of kind A2 also has a style for each player it learned from (tensor "style", whose rows
the header's "styles" names: "me" is the player whose AI Padawan the network is, client/
cl_ai_padawan_play.cpp). An AI Padawan plays in its network's own style, the row "me"; a network
without that row is given no style (zeros: how people play in general, which the trainer learns a
fifth of the play with). Networks of older versions can have more rows, of the players of games
their computer hosted: they are read and left unused.

A recording (sv_record.cpp) holds the inputs the network gave, so a replay needs no network and
is the same game whatever became of the file.

Networks are in networks/ of the AI Padawans' folder (fs_aiPadawanPath), recordings in hosted/.

  sv_ai_padawanNet <name>     the network that plays AI Padawans (networks/<name>.jkpn); empty: the bot code
  sv_ai_padawanTemp <t>       how freely it chooses: 1 as it learned, towards 0 always its first choice
  sv_ai_padawanObs 1          a recorded game's observations go to hosted/<name>.live.obs
  sv_ai_padawanIntent <name>  an intent model (networks/<name>.jkpn, kind I1, trainer/intent.py) scores every
                              player whose step is observed: its score and whether its working setting has
                              the player in combat go in the observations file (intent, combat). Nothing
                              plays by it yet.
  sv_ai_padawanObs 2          the same, only of the AI Padawans sv_ai_padawanNet's network plays
  sv_ai_padawanObsFile <f>    (with sv_ai_padawanObs) each level's go to this file of the AI Padawans'
                              folder instead, recorded or not; who is who is in <f without .obs>.clients
  sv_ai_padawanObs 3          only the players who opted in (the project's free-for-all server), each to a
                              file of their own: recordings/<their recording id>/<date>_<time>_<map>.obs (a
                              stretch of less than 10 s is not kept). A game that opts in puts its recording
                              id in its userinfo (aprec: client/cl_ai_padawan_registry.cpp); nothing else of
                              the game is recorded. In the serverinfo, so a game knows to ask its player.
  an AI Padawan's ai_padawan_net (its line's "net"): a network of its own, from networks/
  ai_padawan_net              what is loaded
  ai_padawan_net random <name> [seed] [H E heads G]
                              writes a network of random weights (for tests)
*/

#include "server.h"

#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include <algorithm>
#include <ctime>

#include "../qcommon/ai_padawan_obs.h"
#include "../qcommon/ai_padawan_intent.h"
#include "../qcommon/ai_padawan_walk.h"
#include "../qcommon/ai_padawan_goals.h"
#include "../qcommon/ai_padawan_perception.h"

#define NET_MAGIC		"JKPN"
#define NET_VERSION		1
#define NET_FOLDER		"networks"		// in the AI Padawans' folder
#define NET_EXT			".jkpn"
// ---------------------------------------------------------------------------------------------
// the network

typedef struct {
	int					in, out;
	std::vector<float>	w, b;		// w: out rows of in
} padLinear_t;

/*
A padawan's file may hold more than its copy of its master (the tensors without a prefix, all an older
engine reads): its combat specialist (the same network, tensors "combat.<name>", header "combat 1"), its
intent model ("intent.<name>", header lines "intent.<key>"; ai_padawan_intent.h), its goals model
("goals.<name>", "goals.<key>"; ai_padawan_goals.h) and its navigation specialist (the same network taking
a goal too, "navigation.<name>", header "navigation 1" and "navigation.goal <numbers>"). With an intent
model, its working setting and its goals say, step by step, which part chooses (trainer/network.py check):
in combat the combat specialist, going somewhere the navigation specialist, otherwise the copy.
A padawan of kind A4 (docs/ai-padawan.md "Version 4") has the same parts, each reading what perception (kind P1,
ai_padawan_perception.h; the file its header's "perception" names) made of the step in place of what a bot sees,
and an intent model of kind I2 (it reads perception's numbers too).
*/
typedef struct padNet_s {
	qboolean			loaded;
	char				name[MAX_QPATH];
	int					H, E, heads, G, D;		// D: the numbers of a style (kind A2; 0 for A1)
	int					goalIn;					// a navigation specialist's goal inputs (0: none)
	int					version;				// of what a bot sees, that it was made for (an older one: the first numbers)
	int					selfFloats, selfCats, entFloats, entCats;
	int					selfIn, entIn;
	qboolean			perceived;				// kind A4: it reads perception's numbers (padNetIn_t)
	char				perceptionId[32];
	std::shared_ptr<padPerception_t>	perception;	// (A4) the perception it was made with
	std::vector<std::string>	styles;		// the profile ids of the style table's rows
	std::vector<float>	style;
	int					embDim[T_COUNT];
	std::vector<float>	emb[T_COUNT];
	padLinear_t			self0, self1, ent0, ent1, query, trunk, head0, head1;
	std::vector<float>	gruWih, gruWhh, gruBih, gruBhh;
	int					serial;		// which load this is (a client's style and memory are made again for a new one)
	std::shared_ptr<struct padNet_s>	combat;	// its combat specialist (NULL: none)
	std::shared_ptr<struct padNet_s>	navigation;	// its navigation specialist (NULL: none)
	padIntent_t			intent;		// its intent model (intent.loaded: it has one)
	padGoals_t			goals;		// its goals model (goals.loaded: it has one)
} padNet_t;

static padNet_t		net;				// sv_ai_padawanNet's: it plays every AI Padawan that names none of its own
static int			netSerial;			// counts the networks loaded
// the networks AI Padawans name (their userinfo's ai_padawan_net), loaded when first wanted in a level
static std::unordered_map<std::string, padNet_t>	nets;

static void Linear_Run( const padLinear_t &l, const float *x, float *y, qboolean relu ) {
	int				i, j;
	const float		*w = l.w.data();

	for ( i = 0; i < l.out; i++, w += l.in ) {
		float sum = l.b[i];

		for ( j = 0; j < l.in; j++ ) {
			sum += w[j] * x[j];
		}
		y[i] = relu && sum < 0 ? 0 : sum;
	}
}

static float Sigmoid( float x ) {
	return 1.0f / ( 1.0f + expf( -x ) );
}

// what a network reads of a step: what a bot sees (Net_In), or for kind A4 what perception made of it
typedef struct {
	const float	*selfF;
	const int	*selfC;
	const float	*entF[PAD_SLOTS];
	const int	*entC[PAD_SLOTS];
	const int	*there;
} padNetIn_t;

static padNetIn_t Net_In( const padObs_t &o ) {
	padNetIn_t in;

	in.selfF = o.selfF;
	in.selfC = o.selfC;
	for ( int k = 0; k < PAD_SLOTS; k++ ) {
		in.entF[k] = o.entF[k];
		in.entC[k] = o.entC[k];
	}
	in.there = o.there;
	return in;
}

/*
One step: what it sees and what it remembered (hidden, G numbers, changed) to a number for each
choice (logits, PAD_LOGITS of them). goal: a navigation specialist's goal inputs (net.goalIn of them).
*/
static void Net_Forward( const padNet_t &net, const padNetIn_t &o, const float *style, float *hidden, float *logits,
	const float *goal = NULL ) {
	std::vector<float>	in, hs( net.H ), tmp, e( PAD_SLOTS * net.E ), q( net.heads * net.E ), cat, x( net.H ), gi, gh, y;
	int					i, j, k, h, n = 0;
	const int			E = net.E, G = net.G;

	// its own state (a network made for an older version: the numbers there were then, the first of each part)
	in.assign( o.selfF, o.selfF + net.selfFloats );
	for ( i = 0; i < net.selfCats; i++ ) {
		int t = padSelfCats[i].table, d = net.embDim[t];
		const float *row = &net.emb[t][(size_t)o.selfC[i] * d];

		in.insert( in.end(), row, row + d );
	}
	tmp.resize( net.H );
	Linear_Run( net.self0, in.data(), tmp.data(), qtrue );
	Linear_Run( net.self1, tmp.data(), hs.data(), qtrue );

	// each thing around it
	tmp.resize( E );
	for ( k = 0; k < PAD_SLOTS; k++ ) {
		if ( !o.there[k] ) {
			continue;
		}
		in.assign( o.entF[k], o.entF[k] + net.entFloats );
		for ( i = 0; i < net.entCats; i++ ) {
			int t = padEntCats[i].table, d = net.embDim[t];
			const float *row = &net.emb[t][(size_t)o.entC[k][i] * d];

			in.insert( in.end(), row, row + d );
		}
		Linear_Run( net.ent0, in.data(), tmp.data(), qtrue );
		Linear_Run( net.ent1, tmp.data(), &e[k * E], qtrue );
		n++;
	}

	// weighed by what its own state asks for (each head asks its own question), and the most of each
	cat.assign( hs.begin(), hs.end() );
	cat.resize( net.H + net.heads * E + E + net.D + net.goalIn, 0.0f );
	if ( n ) {
		float	*pooled = &cat[net.H], *most = &cat[net.H + net.heads * E];
		float	scale = 1.0f / sqrtf( (float)E );
		qboolean first = qtrue;

		Linear_Run( net.query, hs.data(), q.data(), qfalse );
		for ( h = 0; h < net.heads; h++ ) {
			float score[PAD_SLOTS], top = -1e30f, sum = 0;

			for ( k = 0; k < PAD_SLOTS; k++ ) {
				if ( !o.there[k] ) {
					continue;
				}
				score[k] = 0;
				for ( j = 0; j < E; j++ ) {
					score[k] += q[h * E + j] * e[k * E + j];
				}
				score[k] *= scale;
				top = score[k] > top ? score[k] : top;
			}
			for ( k = 0; k < PAD_SLOTS; k++ ) {
				if ( o.there[k] ) {
					score[k] = expf( score[k] - top );
					sum += score[k];
				}
			}
			for ( k = 0; k < PAD_SLOTS; k++ ) {
				if ( o.there[k] ) {
					float a = score[k] / sum;

					for ( j = 0; j < E; j++ ) {
						pooled[h * E + j] += a * e[k * E + j];
					}
				}
			}
		}
		for ( k = 0; k < PAD_SLOTS; k++ ) {
			if ( !o.there[k] ) {
				continue;
			}
			for ( j = 0; j < E; j++ ) {
				if ( first || e[k * E + j] > most[j] ) {
					most[j] = e[k * E + j];
				}
			}
			first = qfalse;
		}
	}
	// the style it plays in (kind A2)
	for ( i = 0; i < net.D && style; i++ ) {
		cat[net.H + net.heads * E + E + i] = style[i];
	}
	// where a navigation specialist is going
	for ( i = 0; i < net.goalIn && goal; i++ ) {
		cat[net.H + net.heads * E + E + net.D + i] = goal[i];
	}
	Linear_Run( net.trunk, cat.data(), x.data(), qtrue );

	// what it remembers (a gated recurrent unit; the gates in the order reset, update, new)
	gi.resize( 3 * G );
	gh.resize( 3 * G );
	for ( i = 0; i < 3 * G; i++ ) {
		float a = net.gruBih[i], b = net.gruBhh[i];
		const float *wi = &net.gruWih[(size_t)i * net.H], *wh = &net.gruWhh[(size_t)i * G];

		for ( j = 0; j < net.H; j++ ) {
			a += wi[j] * x[j];
		}
		for ( j = 0; j < G; j++ ) {
			b += wh[j] * hidden[j];
		}
		gi[i] = a;
		gh[i] = b;
	}
	for ( i = 0; i < G; i++ ) {
		float r = Sigmoid( gi[i] + gh[i] );
		float z = Sigmoid( gi[G + i] + gh[G + i] );
		float c = tanhf( gi[2 * G + i] + r * gh[2 * G + i] );

		hidden[i] = ( 1.0f - z ) * c + z * hidden[i];
	}

	// its choices
	cat.assign( hidden, hidden + G );
	cat.insert( cat.end(), x.begin(), x.end() );
	y.resize( net.H );
	Linear_Run( net.head0, cat.data(), y.data(), qtrue );
	Linear_Run( net.head1, y.data(), logits, qfalse );
}

static qboolean Net_Linear( padTensors_t &all, const char *name, int in, int out, padLinear_t &l, std::string &why ) {
	auto w = all.find( va( "%s.w", name ) );
	auto b = all.find( va( "%s.b", name ) );

	if ( w == all.end() || b == all.end() || w->second.first.size() != 2 || w->second.first[0] != out
		|| w->second.first[1] != in || b->second.first.size() != 1 || b->second.first[0] != out ) {
		why = va( "%s is not %i by %i", name, out, in );
		return qfalse;
	}
	l.in = in;
	l.out = out;
	l.w.swap( w->second.second );
	l.b.swap( b->second.second );
	return qtrue;
}

static qboolean Net_Vector( padTensors_t &all, const char *name, int rows, int cols, std::vector<float> &v, std::string &why ) {
	auto t = all.find( name );
	size_t want = (size_t)rows * ( cols ? cols : 1 );

	if ( t == all.end() || t->second.second.size() != want || (int)t->second.first.size() != ( cols ? 2 : 1 )
		|| t->second.first[0] != rows ) {
		why = va( "%s is not %i%s", name, rows, cols ? va( " by %i", cols ) : "" );
		return qfalse;
	}
	v.swap( t->second.second );
	return qtrue;
}

static qboolean Net_Build( padNet_t &net, padTensors_t &all, const std::string &styles, std::string &why );

// the file: "JKPN", a version, a header of text lines, the number of tensors, then each: its name, its shape, its numbers
static qboolean Net_Parse( padNet_t &net, const byte *data, int len, std::string &why ) {
	padTensors_t	all;
	const byte		*p = data, *end = data + len;
	unsigned		version, headerLen, count, i, hash = 0;
	int				H = 0, E = 0, heads = 0, G = 0, D = 0, combat = 0, navigation = 0, goalIn = 0;
	qboolean		hasIntent = qfalse, hasGoals = qfalse;
	char			arch[32] = "", perception[32] = "";
	std::string		header, styles;
	padTensors_t	fought, going;

	auto get32 = [&]( unsigned &v ) {
		if ( end - p < 4 ) {
			return false;
		}
		memcpy( &v, p, 4 );
		p += 4;
		return true;
	};

	if ( len < 12 || memcmp( p, NET_MAGIC, 4 ) ) {
		why = "it is not a network file";
		return qfalse;
	}
	p += 4;
	if ( !get32( version ) || version != NET_VERSION || !get32( headerLen ) || headerLen > (unsigned)( end - p ) ) {
		why = "it is of another version";
		return qfalse;
	}
	header.assign( (const char *)p, headerLen );
	p += headerLen;
	for ( size_t at = 0; at < header.size(); ) {
		size_t		nl = header.find( '\n', at );
		std::string	line = header.substr( at, nl == std::string::npos ? std::string::npos : nl - at );

		sscanf( line.c_str(), "arch %31s", arch );
		sscanf( line.c_str(), "spec %u", &hash );
		sscanf( line.c_str(), "H %i", &H );
		sscanf( line.c_str(), "E %i", &E );
		sscanf( line.c_str(), "heads %i", &heads );
		sscanf( line.c_str(), "G %i", &G );
		sscanf( line.c_str(), "D %i", &D );
		sscanf( line.c_str(), "combat %i", &combat );
		sscanf( line.c_str(), "navigation %i", &navigation );
		sscanf( line.c_str(), "navigation.goal %i", &goalIn );
		sscanf( line.c_str(), "perception %31s", perception );
		if ( !line.compare( 0, 7, "styles " ) ) {
			styles = line.substr( 7 );
		}
		hasIntent = (qboolean)( hasIntent || !line.compare( 0, 7, "intent." ) );
		hasGoals = (qboolean)( hasGoals || !line.compare( 0, 6, "goals." ) );
		if ( nl == std::string::npos ) {
			break;
		}
		at = nl + 1;
	}
	if ( strcmp( arch, "A1" ) && strcmp( arch, "A2" ) && strcmp( arch, "A4" ) ) {
		why = "this engine does not know its kind of network";
		return qfalse;
	}
	net.perceived = (qboolean)!strcmp( arch, "A4" );
	if ( !strcmp( arch, "A1" ) || ( net.perceived && styles.empty() ) ) {
		D = 0;
		styles.clear();
	} else if ( D < 1 || D > 256 ) {
		why = "its styles have no size";
		return qfalse;
	}
	net.version = PadSpec_Version( hash );
	if ( !net.version ) {
		why = "it was made for another version of what a bot sees and does";
		return qfalse;
	}
	Q_strncpyz( net.perceptionId, perception, sizeof( net.perceptionId ) );
	if ( net.perceived ) {
		// kind A4: perception's numbers, no named ones
		if ( net.version < 4 || !perception[0] ) {
			why = "it is of kind A4 without version 4 or a perception";
			return qfalse;
		}
		net.selfFloats = PAD_PERC_SELF;
		net.selfCats = 0;
		net.entFloats = PAD_PERC_ENT;
		net.entCats = 0;
	} else {
		net.selfFloats = net.version >= 4 ? SF_COUNT : net.version >= 3 ? SF_COUNT_V3 : SF_COUNT_V2;
		net.selfCats = net.version >= 3 ? SC_COUNT : SC_COUNT_V2;
		net.entFloats = net.version >= 3 ? EF_COUNT : EF_COUNT_V2;
		net.entCats = EC_COUNT;
	}
	if ( H < 1 || H > 4096 || E < 1 || E > 4096 || heads < 1 || heads > 16 || G < 1 || G > 4096 ) {
		why = "its sizes are not sizes";
		return qfalse;
	}
	if ( !get32( count ) || count > 512 ) {
		why = "it is cut off";
		return qfalse;
	}
	for ( i = 0; i < count; i++ ) {
		unsigned			nameLen, dims, d, total = 1;
		std::string			name;
		std::vector<int>	shape;

		if ( !get32( nameLen ) || nameLen > 64 || nameLen > (unsigned)( end - p ) ) {
			why = "it is cut off";
			return qfalse;
		}
		name.assign( (const char *)p, nameLen );
		p += nameLen;
		if ( !get32( dims ) || dims < 1 || dims > 2 ) {
			why = "it is cut off";
			return qfalse;
		}
		for ( d = 0; d < dims; d++ ) {
			unsigned n;

			if ( !get32( n ) || n < 1 || n > 65536 ) {
				why = "it is cut off";
				return qfalse;
			}
			shape.push_back( (int)n );
			total *= n;
		}
		if ( total > 64u * 1024 * 1024 || (size_t)( end - p ) < (size_t)total * 4 ) {
			why = "it is cut off";
			return qfalse;
		}
		auto &tensor = all[name];
		tensor.first = shape;
		tensor.second.resize( total );
		memcpy( tensor.second.data(), p, (size_t)total * 4 );
		p += (size_t)total * 4;
		for ( float f : tensor.second ) {
			if ( !( f > -1e6f && f < 1e6f ) ) {
				why = va( "%s holds a number that is not one", name.c_str() );
				return qfalse;
			}
		}
	}

	net.H = H;
	net.E = E;
	net.heads = heads;
	net.G = G;
	net.D = D;
	net.goalIn = 0;
	net.combat.reset();
	net.navigation.reset();
	net.intent.loaded = qfalse;
	net.goals.loaded = qfalse;
	if ( navigation && ( goalIn < 1 || goalIn > 64 ) ) {
		why = "its navigation specialist's goal has no size";
		return qfalse;
	}
	for ( auto it = all.begin(); it != all.end(); ) {
		if ( !it->first.compare( 0, 7, "combat." ) ) {
			fought[it->first.substr( 7 )].swap( it->second );
			it = all.erase( it );
		} else if ( !it->first.compare( 0, 11, "navigation." ) ) {
			going[it->first.substr( 11 )].swap( it->second );
			it = all.erase( it );
		} else {
			++it;
		}
	}
	if ( !Net_Build( net, all, styles, why ) ) {
		return qfalse;
	}
	for ( int which = 0; which < 2; which++ ) {
		if ( !( which ? navigation : combat ) ) {
			continue;
		}
		auto c = std::make_shared<padNet_t>();

		c->version = net.version;
		c->selfFloats = net.selfFloats;
		c->selfCats = net.selfCats;
		c->entFloats = net.entFloats;
		c->entCats = net.entCats;
		c->perceived = net.perceived;
		Q_strncpyz( c->perceptionId, net.perceptionId, sizeof( c->perceptionId ) );
		c->H = H;
		c->E = E;
		c->heads = heads;
		c->G = G;
		c->D = D;
		c->goalIn = which ? goalIn : 0;
		if ( !Net_Build( *c, which ? going : fought, styles, why ) ) {
			why = ( which ? "its navigation specialist: " : "its combat specialist: " ) + why;
			return qfalse;
		}
		( which ? net.navigation : net.combat ) = c;
	}
	if ( hasIntent && !PadIntent_Take( net.intent, header, "intent.", all, why ) ) {
		why = "its intent model: " + why;
		return qfalse;
	}
	if ( hasIntent && ( net.intent.inputs > PAD_INTENT_INPUTS ) != (bool)net.perceived ) {
		why = "its intent model is not of its kind (A4 has one of kind I2, and only it)";
		return qfalse;
	}
	if ( hasIntent && net.perceived && strcmp( net.intent.perception, net.perceptionId ) ) {
		why = "its intent model was made with another perception";
		return qfalse;
	}
	if ( hasGoals && !PadGoals_Take( net.goals, header, "goals.", all, why ) ) {
		why = "its goals model: " + why;
		return qfalse;
	}
	return qtrue;
}

// a network of a file's tensors (Net_Parse; its sizes and version set): the tables and layers
static qboolean Net_Build( padNet_t &net, padTensors_t &all, const std::string &styles, std::string &why ) {
	const int	H = net.H, E = net.E, heads = net.heads, G = net.G, D = net.D;
	int			t;

	net.styles.clear();
	for ( size_t at = 0; at < styles.size(); ) {
		size_t end = styles.find( ' ', at );

		end = end == std::string::npos ? styles.size() : end;
		if ( end > at ) {
			net.styles.push_back( styles.substr( at, end - at ) );
		}
		at = end + 1;
	}
	if ( D && !Net_Vector( all, "style", (int)net.styles.size(), D, net.style, why ) ) {
		return qfalse;
	}
	net.selfIn = net.selfFloats;
	net.entIn = net.entFloats;
	for ( t = 0; t < T_COUNT; t++ ) {
		auto		table = all.find( va( "emb.%s", padTables[t].name ) );
		qboolean	used = qfalse;
		int			c;

		for ( c = 0; c < net.selfCats; c++ ) {
			used = (qboolean)( used || padSelfCats[c].table == t );
		}
		for ( c = 0; c < net.entCats; c++ ) {
			used = (qboolean)( used || padEntCats[c].table == t );
		}
		net.embDim[t] = 0;
		net.emb[t].clear();
		if ( !used ) {
			continue;					// (a table of a later version)
		}
		if ( table == all.end() || table->second.first.size() != 2 || table->second.first[0] != padTables[t].size ) {
			why = va( "emb.%s is not a table of %i", padTables[t].name, padTables[t].size );
			return qfalse;
		}
		net.embDim[t] = table->second.first[1];
		net.emb[t].swap( table->second.second );
	}
	for ( t = 0; t < net.selfCats; t++ ) {
		net.selfIn += net.embDim[padSelfCats[t].table];
	}
	for ( t = 0; t < net.entCats; t++ ) {
		net.entIn += net.embDim[padEntCats[t].table];
	}
	return (qboolean)( Net_Linear( all, "self.0", net.selfIn, H, net.self0, why )
		&& Net_Linear( all, "self.1", H, H, net.self1, why )
		&& Net_Linear( all, "ent.0", net.entIn, E, net.ent0, why )
		&& Net_Linear( all, "ent.1", E, E, net.ent1, why )
		&& Net_Linear( all, "query", H, heads * E, net.query, why )
		&& Net_Linear( all, "trunk", H + heads * E + E + D + net.goalIn, H, net.trunk, why )
		&& Net_Vector( all, "gru.wih", 3 * G, H, net.gruWih, why )
		&& Net_Vector( all, "gru.whh", 3 * G, G, net.gruWhh, why )
		&& Net_Vector( all, "gru.bih", 3 * G, 0, net.gruBih, why )
		&& Net_Vector( all, "gru.bhh", 3 * G, 0, net.gruBhh, why )
		&& Net_Linear( all, "head.0", G + H, H, net.head0, why )
		&& Net_Linear( all, "head.1", H, PAD_LOGITS, net.head1, why ) );
}

static cvar_t	*sv_ai_padawanNet;
static cvar_t	*sv_ai_padawanNetLoaded;
static cvar_t	*sv_ai_padawanTemp;
static cvar_t	*sv_ai_padawanObs;
static cvar_t	*sv_ai_padawanObsFile;
static cvar_t	*sv_ai_padawanIntent;
static cvar_t	*sv_ai_padawanDrill;	// 1: the AI Padawans sv_ai_padawanNet plays go where drills send them
static padIntent_t	intent;			// sv_ai_padawanIntent's
static std::shared_ptr<padPerception_t>	intentPerception;	// (kind I2) the perception it reads
static padWalk_t	walkMap;		// this level's walking map (ai_padawan_walk.h)

/*
sv_ai_padawanNetLoaded tells the game code that the server plays AI Padawans (it leaves them alone):
when sv_ai_padawanNet's network or one an AI Padawan names is loaded.
*/
static void Net_Announce( void ) {
	qboolean any = net.loaded;

	for ( const auto &n : nets ) {
		any = (qboolean)( any || n.second.loaded );
	}
	if ( sv_ai_padawanNetLoaded->integer != (int)any ) {
		Cvar_Set( "sv_ai_padawanNetLoaded", any ? "1" : "0" );
	}
}

/*
The perceptions padawans of kind A4 (and intent models of kind I2) were made with, by id: from the AI Padawans'
networks folder (networks/perception_<id>.jkpn), else as the game ships it (ai_padawan/perception_<id>.jkpn in
its data). Read again with the networks.
*/
static std::unordered_map<std::string, std::shared_ptr<padPerception_t>>	perceptions;

static std::shared_ptr<padPerception_t> Perception_Get( const char *id, std::string &why ) {
	void		*data = NULL;
	int			len;
	qboolean	shipped = qfalse;

	auto at = perceptions.find( id );
	if ( at != perceptions.end() ) {
		return at->second;
	}
	if ( !id[0] || strchr( id, '/' ) || strchr( id, '\\' ) || strstr( id, ".." ) ) {
		why = "it names no perception";
		return NULL;
	}
	len = FS_AIPadawanReadFile( va( NET_FOLDER "/perception_%s" NET_EXT, id ), &data );
	if ( len <= 0 || !data ) {
		len = FS_ReadFile( va( "ai_padawan/perception_%s" NET_EXT, id ), &data );
		shipped = qtrue;
	}
	if ( len <= 0 || !data ) {
		why = va( "the perception %s it was made with is not here", id );
		return NULL;
	}
	auto p = std::make_shared<padPerception_t>();
	qboolean ok = PadPerception_Parse( *p, (const byte *)data, len, why );
	FS_FreeFile( data );
	if ( ok && strcmp( p->id, id ) ) {
		why = va( "perception_%s" NET_EXT " is another perception (%s)", id, p->id[0] ? p->id : "no id" );
		ok = qfalse;
	}
	if ( !ok ) {
		why = va( "its perception %s: %s", id, why.c_str() );
		return NULL;
	}
	Q_strncpyz( p->name, id, sizeof( p->name ) );
	Com_Printf( "AI Padawans: the perception %s (%s)\n", id, shipped ? "the game's" : "of the networks folder" );
	perceptions[id] = p;
	return p;
}

// a padawan of kind A4: the perception it was made with, for it and its specialists (qfalse: it is not here)
static qboolean Net_Perception( padNet_t &n, std::string &why ) {
	if ( !n.perceived ) {
		return qtrue;
	}
	n.perception = Perception_Get( n.perceptionId, why );
	for ( padNet_t *part : { n.combat.get(), n.navigation.get() } ) {
		if ( part ) {
			part->perception = n.perception;
		}
	}
	return (qboolean)( n.perception != NULL );
}

// a network of the networks folder, by its name (without .jkpn); who: what it is for, in what is printed
static void Net_LoadFile( padNet_t &n, const char *wanted, const char *who ) {
	void		*data;
	int			len;
	std::string	why;
	char		name[MAX_QPATH];

	n.loaded = qfalse;
	Q_strncpyz( name, wanted, sizeof( name ) );
	COM_StripExtension( name, name, sizeof( name ) );
	if ( !name[0] || strchr( name, '/' ) || strchr( name, '\\' ) || strstr( name, ".." ) ) {
		return;
	}
	len = FS_AIPadawanReadFile( va( NET_FOLDER "/%s" NET_EXT, name ), &data );
	if ( len <= 0 || !data ) {
		Com_Printf( S_COLOR_YELLOW "AI Padawans: there is no network " NET_FOLDER "/%s" NET_EXT ": the bot code plays %s\n", name, who );
		return;
	}
	if ( Net_Parse( n, (const byte *)data, len, why ) && Net_Perception( n, why ) ) {
		n.loaded = qtrue;
		n.serial = ++netSerial;
		Q_strncpyz( n.name, name, sizeof( n.name ) );
		for ( padNet_t *part : { n.combat.get(), n.navigation.get() } ) {
			if ( part ) {
				part->loaded = qtrue;
				part->serial = ++netSerial;
				Q_strncpyz( part->name, name, sizeof( part->name ) );
			}
		}
		Com_Printf( "AI Padawans: the network %s plays %s (%i KB%s%s%s%s%s%s%s)\n", name, who, len / 1024,
			n.perceived ? va( ", on perception %s", n.perceptionId ) : "",
			n.D ? va( ", the styles of %i players", (int)n.styles.size() ) : "",
			n.version < PAD_OBS_VERSION ? va( ", made for version %i of what a bot sees", n.version ) : "",
			n.intent.loaded ? va( ", its intent model (combat at %.3f)", n.intent.on ) : "",
			n.combat ? ( n.intent.loaded ? ", its combat specialist in combat" : ", a combat specialist it has no intent model for" ) : "",
			n.goals.loaded ? ( n.intent.loaded ? ", its goals" : ", goals it has no intent model for" ) : "",
			n.navigation ? ( n.intent.loaded && n.goals.loaded ? ", its navigation specialist going places"
				: ", a navigation specialist it has no goals for" ) : "" );
	} else {
		Com_Printf( S_COLOR_YELLOW "AI Padawans: the network %s is not used: %s\n", name, why.c_str() );
	}
	FS_FreeFile( data );
}

// sv_ai_padawanNet's network; and those AI Padawans name are read again when wanted (a level's start, a new setting)
static void Net_Load( void ) {
	sv_ai_padawanNet->modified = qfalse;
	nets.clear();
	perceptions.clear();
	Net_LoadFile( net, sv_ai_padawanNet->string, "them" );
	Net_Announce();
}

// sv_ai_padawanIntent's intent model (read again when the setting changes, and at a level's start)
static void Intent_Load( void ) {
	void		*data;
	int			len;
	std::string	why;
	char		name[MAX_QPATH];

	sv_ai_padawanIntent->modified = qfalse;
	intent.loaded = qfalse;
	Q_strncpyz( name, sv_ai_padawanIntent->string, sizeof( name ) );
	COM_StripExtension( name, name, sizeof( name ) );
	if ( !name[0] || strchr( name, '/' ) || strchr( name, '\\' ) || strstr( name, ".." ) ) {
		return;
	}
	len = FS_AIPadawanReadFile( va( NET_FOLDER "/%s" NET_EXT, name ), &data );
	if ( len <= 0 || !data ) {
		Com_Printf( S_COLOR_YELLOW "AI Padawans: there is no intent model " NET_FOLDER "/%s" NET_EXT "\n", name );
		return;
	}
	intentPerception.reset();
	if ( PadIntent_Parse( intent, (const byte *)data, len, why ) && intent.inputs > PAD_INTENT_INPUTS
		&& !( intentPerception = Perception_Get( intent.perception, why ) ) ) {
		intent.loaded = qfalse;
		Com_Printf( S_COLOR_YELLOW "AI Padawans: the intent model %s is not used: %s\n", name, why.c_str() );
	} else if ( intent.loaded ) {
		Q_strncpyz( intent.name, name, sizeof( intent.name ) );
		Com_Printf( "AI Padawans: the intent model %s scores the players (combat at %.3f, %i wide)\n", name, intent.on, intent.width );
	} else {
		Com_Printf( S_COLOR_YELLOW "AI Padawans: the intent model %s is not used: %s\n", name, why.c_str() );
	}
	FS_FreeFile( data );
}

// ---------------------------------------------------------------------------------------------
// each client: its step, what it pressed, what the network remembers for it

// where it is going (its goal's target) and the way there; and what it knows of the level: where it last
// knew each player to be, and the things to pick up it has seen
typedef struct {
	int					num;				// the entity
	double				at[3];
	int					index;				// its item (bg_itemlist's row: the entity's modelindex)
	qboolean			gone;				// it saw it taken
	int					leftUntil;			// reached (taken, or nothing it could take): not chosen again till then
} padItemSeen_t;

#define NAV_LOST_MSEC	2000			// hunt: out of sight this long, they are lost (not one frame behind a pillar)
#define NAV_ITEM_LEAVE	15000			// how long an item reached is left alone (one it cannot take stays there)

typedef struct {
	int					goal;				// the goal its target is for (PG_*; -1: none)
	qboolean			drill;				// a drill's target (sv_ai_padawanDrill)
	double				target[3];
	int					enemy;				// hunt: the player it is after (-1: a place)
	int					item;				// item: the entity it is going for (-1: none)
	qboolean			fleeing;			// escape: from players it knew of when it chose
	qboolean			done;				// hunt: found; escape: safe (no more arrivals until that ends)
	int					chosen;				// when the target was chosen (the game's time)
	int					foundTime;			// hunt: when an enemy was last in sight near enough
	int					nextWay;			// when the route is found again
	std::vector<int>	path;
	padWay_t			way;
	double				best;				// the fewest seconds left so far, and when
	int					bestTime;
	int					event;				// PGE_* of this step
	struct { int time; double at[3]; } known[MAX_CLIENTS];
	std::vector<padItemSeen_t>	items;
	unsigned			rng;
} padNav_t;

typedef struct {
	qboolean	stepOn;				// a step is under way: obs is what it saw as it began
	int			stepStart;
	padObs_t	obs;
	padInput_t	input;				// what it pressed since
	qboolean	bot, driven;		// (as the step began)
	qboolean	haveAct, haveLogits, fresh;
	padAct_t	act;
	float		logits[PAD_LOGITS];
	std::vector<float>	hidden;
	unsigned	rng;
	int			lastCmdTime;
	qboolean	haveAngles;
	float		cmdAngles[2];		// where its input looks (pitch, yaw), turned on from input to input as a mouse turns it
	padMemory_t	memory;				// where it last saw each player
	padMemory_t	memoryOld;			// the same, for a network made for an older version (which hears nothing)
	padObs_t	obsOld;				// what such a network is given
	int			hiddenNet;			// the network its memory (hidden) is of
	const padNet_t	*netNow;		// the network that plays it in this step (NULL: none)
	std::string	netName;			// its name
	qboolean	dumpThis;			// its step is written to the observations file
	int			styleNet;			// the network its style is of (kind A2)
	std::vector<float>	style;
	std::vector<float>	hiddenCombat;	// what its network's combat specialist remembers (it runs every step, as the copy does)
	int			styleNetCombat;
	std::vector<float>	styleCombat;
	padIntentMemory_t	intentMemory;	// its last steps, for the intent model's inputs and working setting
	std::vector<float>	hiddenNav;		// what its navigation specialist remembers (it runs every step too)
	int			styleNetNav;
	std::vector<float>	styleNav;
	padNav_t	nav;				// where it is going
	// what perception (kind P1) makes of its steps, for a padawan of kind A4 or an intent model of kind I2: its
	// memories of the others (this game's only), what it understood of this step, and that as a mode reads it
	const padPerception_t	*percOf;	// the perception its memories are of (NULL: none yet)
	char					tuneSaid[24];	// its intent model's tuning the developer was told of (ai_padawan_iv)
	padPercState_t	perc;
	padSeen_t		seen;
	float			pSelf[PAD_PERC_SELF];
	float			pEnt[PAD_SLOTS][PAD_PERC_ENT];
} padClient_t;

static struct {
	padClient_t		clients[MAX_CLIENTS];
	int				frameTime;			// the game's time: the last frame's
	padFile_t		*dump;
	usercmd_t		replayCmd[MAX_CLIENTS];
	qboolean		replayHas[MAX_CLIENTS];
	// the damage each player did to other players in this level (health and shield they lost while it was
	// their last attacker), and their health and shield after the frame before
	int				dealt[MAX_CLIENTS];
	int				life[MAX_CLIENTS];
	qboolean		haveLife[MAX_CLIENTS];
	// the same for each player it hurt, since its last step (an observation's dealtTo, then set to 0)
	int				dealtTo[MAX_CLIENTS][MAX_CLIENTS];
	// who the players of the observations file are (written beside it as <name>.clients)
	std::string		dumpClients[MAX_CLIENTS];
	// sv_ai_padawanObs 3: each opted-in player's own file, and the recording id it is under
	padFile_t		*own[MAX_CLIENTS];
	std::string		ownRid[MAX_CLIENTS];
} pad;

// a bot, as the game code has it (in a replay nobody is at the other end of any client)
static qboolean Pad_IsBot( int num ) {
	const sharedEntity_t *ent = SV_GentityNum( num );

	return (qboolean)( ent && ( ent->r.svFlags & SVF_BOT ) );
}

static qboolean Pad_IsPadawan( int num ) {
	return (qboolean)( Pad_IsBot( num ) && Info_ValueForKey( svs.clients[num].userinfo, "ai_padawan" )[0] );
}

static qboolean Pad_Playing( int num ) {
	const playerState_t *ps;

	if ( num < 0 || num >= sv_maxclients->integer || svs.clients[num].state != CS_ACTIVE ) {
		return qfalse;
	}
	ps = SV_GameClientNum( num );
	return (qboolean)( ps->persistant[PERS_TEAM] != TEAM_SPECTATOR && ps->pm_type != PM_SPECTATOR
		&& ps->pm_type != PM_INTERMISSION && ps->pm_type != PM_SPINTERMISSION );
}

// a server's entities as a client would be sent them, once a frame
static std::vector<const entityState_t *>	padEnts;

static void Pad_Entities( void ) {
	int i;

	padEnts.clear();
	for ( i = 0; i < sv.num_entities; i++ ) {
		const sharedEntity_t *ent = SV_GentityNum( i );

		if ( ent->r.linked && !( ent->r.svFlags & SVF_NOCLIENT ) ) {
			padEnts.push_back( &ent->s );
		}
	}
}

/*
What a client sees now, made from what its snapshot would hold (ai_padawan_obs.cpp): the client's
own game does the same for its player, from the snapshot it was sent.
*/
static void Pad_Observe( int num, padMemory_t &memory, padObs_t &o, int version ) {
	padView_t	v;
	byte		areaBits[MAX_MAP_AREA_BYTES];
	vec3_t		eye;
	int			i;

	v.time = pad.frameTime;
	v.gametype = sv_gametype ? sv_gametype->integer : 0;
	v.ps = SV_GameClientNum( num );
	v.ents = padEnts.data();
	v.numEnts = (int)padEnts.size();
	VectorCopy( v.ps->origin, eye );
	eye[2] += v.ps->viewheight;
	memset( areaBits, 0, sizeof( areaBits ) );
	CM_WriteAreaBits( areaBits, CM_LeafArea( CM_PointLeafnum( eye ) ) );
	v.areaBits = areaBits;
	for ( i = 0; i < MAX_CLIENTS; i++ ) {
		v.team[i] = i < sv_maxclients->integer && sv.configstrings[CS_PLAYERS + i] ? PadObs_Team( sv.configstrings[CS_PLAYERS + i] ) : -1;
	}
	v.map = sv_mapname->string;
	PadObs_Make( v, memory, o, version );
	o.tally[PT_DEALT] = pad.dealt[num];
	if ( version == PAD_OBS_VERSION ) {
		// the damage it did to each player it sees since its last step (what a client cannot know)
		for ( i = 0; i < PAD_SLOTS; i++ ) {
			if ( o.there[i] && o.who[i] >= 0 && o.who[i] < MAX_CLIENTS ) {
				o.dealtTo[i] = pad.dealtTo[num][o.who[i]];
			}
		}
		memset( pad.dealtTo[num], 0, sizeof( pad.dealtTo[num] ) );
	}
}
// ---------------------------------------------------------------------------------------------
// actions


static float Pad_Random( padClient_t &pc ) {
	pc.rng ^= pc.rng << 13;
	pc.rng ^= pc.rng >> 17;
	pc.rng ^= pc.rng << 5;
	return ( pc.rng >> 8 ) * ( 1.0f / 16777216.0f );
}

// the network's numbers to an action: each choice by its chance
static void Pad_Choose( padClient_t &pc, const float *logits, padAct_t &a ) {
	const float	temp = sv_ai_padawanTemp->value;
	int			h, i, at = 0;

	memset( &a, 0, sizeof( a ) );
	for ( h = 0; h < AH_COUNT; h++ ) {
		const float	*l = logits + at;
		int			n = padHeads[h].size, best = 0;

		for ( i = 1; i < n; i++ ) {
			if ( l[i] > l[best] ) {
				best = i;
			}
		}
		if ( temp > 0.01f ) {
			float chance[64], sum = 0, r;

			for ( i = 0; i < n; i++ ) {
				chance[i] = expf( ( l[i] - l[best] ) / temp );
				sum += chance[i];
			}
			r = Pad_Random( pc ) * sum;
			for ( i = 0; i < n - 1 && r >= chance[i]; i++ ) {
				r -= chance[i];
			}
			best = i;
		}
		a.choice[h] = best;
		at += n;
	}
	for ( i = 0; i < PAD_BUTTONS; i++ ) {
		float l = logits[at + i];

		a.button[i] = temp > 0.01f ? Pad_Random( pc ) < Sigmoid( l / temp ) : l > 0;
	}
	a.yaw = padYaw[a.choice[AH_YAW]];
	a.pitch = padPitch[a.choice[AH_PITCH]];
}

// ---------------------------------------------------------------------------------------------
// the observations file (ai_padawan_obs.cpp): what every player saw and pressed

/*
Beside an observations file, <name>.clients: a line for each player that has steps in it, as they were
when their first step was written: client "<name>" bot <0/1> padawan <its id, - if none> net <the
network that played it, - if none>. The trainer tells the AI Padawans it is learning from the others by it.
*/
#define OWN_MIN_STEPS	200		// 10 s of steps: a shorter stretch is not kept

// a player's opted-in recording id (aprec: 32 lowercase hexadecimal digits), "" if they did not opt in
static std::string Own_Rid( int num ) {
	const char *rid = Info_ValueForKey( svs.clients[num].userinfo, "aprec" );
	int			i;

	for ( i = 0; i < 32; i++ ) {
		if ( !( ( rid[i] >= '0' && rid[i] <= '9' ) || ( rid[i] >= 'a' && rid[i] <= 'f' ) ) ) {
			return "";
		}
	}
	return rid[32] ? "" : std::string( rid );
}

static void Own_Close( int num ) {
	if ( pad.own[num] ) {
		char	name[MAX_OSPATH];
		int		steps;

		Q_strncpyz( name, PadFile_Name( pad.own[num] ), sizeof( name ) );
		steps = PadFile_Close( pad.own[num] );
		if ( steps < OWN_MIN_STEPS ) {
			FS_AIPadawanRemove( name );
		} else {
			Com_Printf( "AI Padawans: %i steps of an opted-in player are in %s\n", steps, name );
		}
	}
	pad.own[num] = NULL;
	pad.ownRid[num].clear();
}

// a step of an opted-in player, to their own file (opened at their first step of a level)
static void Own_Step( int num, const padClient_t &pc, int stepMsec, const padAct_t &a ) {
	std::string rid = Own_Rid( num );

	if ( pad.own[num] && pad.ownRid[num] != rid ) {
		Own_Close( num );
	}
	if ( rid.empty() ) {
		return;
	}
	if ( !pad.own[num] ) {
		char		when[32], name[MAX_OSPATH];
		time_t		now = time( NULL );
		struct tm	*t = gmtime( &now );

		strftime( when, sizeof( when ), "%Y%m%d_%H%M%S", t ? t : gmtime( &now ) );
		Com_sprintf( name, sizeof( name ), "recordings/%s/%s_%s_%i.obs", rid.c_str(), when, sv_mapname->string, num );
		pad.own[num] = PadFile_Open( FS_AIPadawanOpenWrite( name ), name, va( "source server\nmap %s\nopted in\n", sv_mapname->string ) );
		if ( !pad.own[num] ) {
			return;
		}
		pad.ownRid[num] = rid;
	}
	PadFile_Step( pad.own[num], pc.stepStart, num, 0, stepMsec, pc.obs, a, NULL );
}

static void Dump_Close( void ) {
	for ( int i = 0; i < MAX_CLIENTS; i++ ) {
		Own_Close( i );
	}
	if ( pad.dump ) {
		char			name[MAX_OSPATH];
		int				steps, i;
		fileHandle_t	f;

		Q_strncpyz( name, PadFile_Name( pad.dump ), sizeof( name ) );
		steps = PadFile_Close( pad.dump );
		Com_Printf( "AI Padawans: %i steps of what was seen and pressed are in %s\n", steps, name );
		COM_StripExtension( name, name, sizeof( name ) );
		Q_strcat( name, sizeof( name ), ".clients" );
		f = FS_AIPadawanOpenWrite( name );
		for ( i = 0; f && i < MAX_CLIENTS; i++ ) {
			if ( !pad.dumpClients[i].empty() ) {
				FS_Write( pad.dumpClients[i].data(), (int)pad.dumpClients[i].size(), f );
			}
		}
		if ( f ) {
			FS_FCloseFile( f );
		}
	}
	for ( std::string &s : pad.dumpClients ) {
		s.clear();
	}
	pad.dump = NULL;
}

// a userinfo value as one word of a .clients line
static std::string Dump_Word( const char *value, qboolean quoted ) {
	std::string out;

	for ( const char *c = value; *c; c++ ) {
		out += ( *c == '"' || *c == '\n' || *c == '\r' || ( !quoted && *c == ' ' ) ) ? '_' : *c;
	}
	return out.empty() && !quoted ? "-" : out;
}

void SV_AIPadawan_ObserveTo( const char *name ) {
	Dump_Close();
	if ( !name || !name[0] ) {
		return;
	}
	pad.dump = PadFile_Open( FS_AIPadawanOpenWrite( name ), name, va( "source server\nmap %s\n", sv_mapname->string ) );
	if ( !pad.dump ) {
		Com_Printf( S_COLOR_YELLOW "AI Padawans: %s cannot be written\n", name );
	}
}

/*
A step that is over: what was pressed. A network's bot's choices are what the network chose, exactly
(the trainer learns from its choices; what was pressed is the same but for rounding), and its turn what
its inputs turned, as a replay of the recording works it out.
*/
static void Dump_Step( int num, const padClient_t &pc, int stepMsec ) {
	padAct_t a;

	PadInput_Pressed( pc.input, stepMsec, a );
	if ( pc.driven && pc.haveAct ) {
		memcpy( a.choice, pc.act.choice, sizeof( a.choice ) );
		memcpy( a.button, pc.act.button, sizeof( a.button ) );
	}
	if ( sv_ai_padawanObs->integer == 3 ) {
		Own_Step( num, pc, stepMsec, a );
		return;
	}
	if ( !pad.dump ) {
		return;
	}
	if ( pad.dumpClients[num].empty() ) {
		const char *ui = svs.clients[num].userinfo;

		pad.dumpClients[num] = va( "%i \"%s\" bot %i padawan %s net %s\n", num,
			Dump_Word( Info_ValueForKey( ui, "name" ), qtrue ).c_str(), pc.bot ? 1 : 0,
			Dump_Word( Info_ValueForKey( ui, "ai_padawan" ), qfalse ).c_str(),
			pc.driven ? Dump_Word( pc.netName.c_str(), qfalse ).c_str() : "-" );
	}
	PadFile_Step( pad.dump, pc.stepStart, num, ( pc.bot ? PAD_FLAG_BOT : 0 ) | ( pc.driven ? PAD_FLAG_NETWORK : 0 ), stepMsec,
		pc.obs, a, pc.haveLogits ? pc.logits : NULL );
}
// ---------------------------------------------------------------------------------------------
// the game's frames

// ---------------------------------------------------------------------------------------------
// who played in a recorded game: written beside the recording (<name>.players) when it ends, for the
// record (nothing of the game reads it: other people's play is not learned from). A line for each time a client played
// under one name: when (the game's time and the computer's clock), how long it played, whether it is
// a bot or this computer's own player, its name and character.

typedef struct {
	qboolean	on;
	int			from, played;
	long long	real;
	qboolean	bot, local;
	char		name[64];
	char		model[MAX_QPATH];
} padSegment_t;

static struct {
	qboolean					on;
	int							lastTime;
	padSegment_t				now[MAX_CLIENTS];
	std::vector<std::string>	lines;
} seen;

static void Seen_Close( int num, int time ) {
	padSegment_t &s = seen.now[num];

	if ( s.on && ( s.played > 0 || s.bot ) ) {
		seen.lines.push_back( va( "player %i %i %i %i %i %i %lld \"%s\" \"%s\"\n", num, s.from, time, s.played, s.bot ? 1 : 0,
			s.local ? 1 : 0, s.real, s.name, s.model ) );
	}
	s.on = qfalse;
}

// after each frame of a recorded game
static void Seen_Frame( int time ) {
	int i;

	if ( !seen.on ) {
		return;
	}
	for ( i = 0; i < sv_maxclients->integer && i < MAX_CLIENTS; i++ ) {
		const client_t	*cl = &svs.clients[i];
		padSegment_t	&s = seen.now[i];
		qboolean		active = (qboolean)( cl->state == CS_ACTIVE );
		const char		*name = active ? Info_ValueForKey( cl->userinfo, "name" ) : "";
		char			clean[64];
		char			*c;

		Q_strncpyz( clean, name, sizeof( clean ) );
		for ( c = clean; *c; c++ ) {
			if ( *c == '"' || *c == '\n' || *c == '\r' ) {
				*c = '\'';
			}
		}
		if ( s.on && ( !active || strcmp( clean, s.name ) ) ) {
			Seen_Close( i, time );
		}
		if ( active && !s.on ) {
			memset( &s, 0, sizeof( s ) );
			s.on = qtrue;
			s.from = time;
			s.real = (long long)::time( NULL );
			s.bot = Pad_IsBot( i );
			s.local = (qboolean)( cl->netchan.remoteAddress.type == NA_LOOPBACK );
			Q_strncpyz( s.name, clean, sizeof( s.name ) );
			Q_strncpyz( s.model, Info_ValueForKey( cl->userinfo, "model" ), sizeof( s.model ) );
			for ( c = s.model; *c; c++ ) {
				if ( *c == '"' ) {
					*c = '\'';
				}
			}
		}
		if ( s.on && Pad_Playing( i ) && seen.lastTime && time > seen.lastTime ) {
			s.played += time - seen.lastTime;
		}
	}
	seen.lastTime = time;
}

// a recording begins (sv_record.cpp)
void SV_AIPadawan_RecordingBegins( void ) {
	memset( seen.now, 0, sizeof( seen.now ) );
	seen.lines.clear();
	seen.lastTime = 0;
	seen.on = (qboolean)!SV_Replay_Active();
}

// a recording ends (sv_record.cpp): who played in it, beside it
void SV_AIPadawan_RecordingEnds( const char *recording ) {
	char			name[MAX_OSPATH];
	fileHandle_t	f;
	int				i;

	if ( !seen.on ) {
		return;
	}
	for ( i = 0; i < MAX_CLIENTS; i++ ) {
		Seen_Close( i, seen.lastTime );
	}
	seen.on = qfalse;
	Q_strncpyz( name, recording, sizeof( name ) );
	COM_StripExtension( name, name, sizeof( name ) );
	Q_strcat( name, sizeof( name ), ".players" );
	f = FS_AIPadawanOpenWrite( name );
	if ( !f ) {
		return;
	}
	FS_Printf( f, "// who played in %s: client, the game's time from and to, milliseconds played, a bot, this "
		"computer's own player, when (seconds since 1970), name, character\n", recording );
	for ( const std::string &line : seen.lines ) {
		FS_Write( line.data(), (int)line.size(), f );
	}
	FS_FCloseFile( f );
	if ( !seen.lines.empty() ) {
		CL_AIPadawanTrain_NewPlay();		// (a game with this computer's client: Train After Each Game)
	}
	seen.lines.clear();
}

/*
An AI Padawan's style (kind A2): its network's own, the row "me" (the player whose AI Padawan the
network is); zeros where the network has no such row (how people play in general).
*/
static const float *Pad_Style( int &styleNet, std::vector<float> &style, const padNet_t &net ) {
	if ( !net.D ) {
		return NULL;
	}
	if ( styleNet == net.serial && (int)style.size() == net.D ) {
		return style.data();
	}
	styleNet = net.serial;
	style.assign( net.D, 0.0f );
	for ( size_t r = 0; r < net.styles.size(); r++ ) {
		if ( net.styles[r] == "me" ) {
			for ( int j = 0; j < net.D; j++ ) {
				style[j] = net.style[r * net.D + j];
			}
			break;
		}
	}
	return style.data();
}

/*
The network that plays an AI Padawan: the one its userinfo names (ai_padawan_net; read when first wanted
in a level), else sv_ai_padawanNet's; a network it names that is not there or not usable: sv_ai_padawanNet's.
*/
static const padNet_t *Pad_NetFor( int num ) {
	const char *want = Info_ValueForKey( svs.clients[num].userinfo, "ai_padawan_net" );

	if ( want[0] ) {
		auto it = nets.find( want );

		if ( it == nets.end() ) {
			padNet_t	&n = nets[want];
			std::string	who = Info_ValueForKey( svs.clients[num].userinfo, "name" );

			Net_LoadFile( n, want, who.c_str() );
			Net_Announce();
			it = nets.find( want );
		}
		if ( it->second.loaded ) {
			return &it->second;
		}
	}
	return net.loaded ? &net : NULL;
}

/*
After each frame: the damage players did to each other. A player's health and shield that went down
since the frame before count for their last attacker (the game's PERS_ATTACKER), if that was another
player. The trainer's reward for damage done is worked out from it (the tally in an observations file).
*/
static void Pad_Damage( void ) {
	int i;

	for ( i = 0; i < sv_maxclients->integer && i < MAX_CLIENTS; i++ ) {
		const playerState_t	*ps;
		int					life, by;

		if ( !Pad_Playing( i ) ) {
			pad.haveLife[i] = qfalse;
			continue;
		}
		ps = SV_GameClientNum( i );
		life = MAX( 0, ps->stats[STAT_HEALTH] ) + MAX( 0, ps->stats[STAT_ARMOR] );
		by = ps->persistant[PERS_ATTACKER];
		if ( pad.haveLife[i] && life < pad.life[i] && by >= 0 && by < MAX_CLIENTS && by != i ) {
			pad.dealt[by] += pad.life[i] - life;
			pad.dealtTo[by][i] += pad.life[i] - life;
		}
		pad.life[i] = life;
		pad.haveLife[i] = qtrue;
	}
}

// ---------------------------------------------------------------------------------------------
// going places: each goal's target, from what it knows, and the way there (the navigation specialist's goal
// inputs). Targets: hunt, the nearest enemy it knows of (else where one was last known, else the place that
// shows most of the map); escape, a place away from the enemies it knows of; item, a thing to pick up it has
// seen (health when hurt, shields when low); roam, a far place people stayed and saw others from; a drill's
// (sv_ai_padawanDrill), a height only a Force jump reaches (one players reached, or a ledge found above where they
// stood that nobody has), a high place reached by a jump, a place that shows much, or the edge of what it sees.

#define NAV_RECALL		30000		// a player last known this long ago is still looked for there
#define NAV_WAY_MSEC	500			// the route is found again this often (along it in between)
#define NAV_STUCK_MSEC	3000		// no nearer for this long: stuck, and a new target
#define NAV_ROAM_MSEC	20000		// a place it roams to is chosen again after this long
#define NAV_NEAR		96.0		// at a place
#define NAV_FOUND		512.0		// a player it hunts is found in sight this near
#define NAV_SAFE		1024.0		// this far from every enemy it knows of: escaped
#define NAV_LOOK		1536.0		// the farthest an exploration target is

static double Nav_Dist( const double *a, const double *b ) {
	double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];

	return sqrt( x * x + y * y + z * z );
}

static double Nav_Uniform( unsigned &s ) {
	s ^= s << 13;
	s ^= s >> 17;
	s ^= s << 5;
	return ( s >> 8 ) / 16777216.0;
}

static qboolean Nav_Enemy( int self, int other ) {
	if ( other == self || !Pad_Playing( other ) ) {
		return qfalse;
	}
	if ( sv_gametype && sv_gametype->integer >= GT_TEAM ) {
		return (qboolean)( SV_GameClientNum( self )->persistant[PERS_TEAM] != SV_GameClientNum( other )->persistant[PERS_TEAM] );
	}
	return qtrue;
}

// an item's kind: 1 shields, 2 health, 0 anything else (bg_itemlist's rows)
static int Nav_ItemKind( int index ) {
	return index == 1 || index == 2 ? 1 : index == 3 ? 2 : 0;
}

// the farthest it can see along the floor in a few directions: a place at the edge of what it sees
static void Nav_Explore( padNav_t &nav, const playerState_t *ps, double out[3] ) {
	vec3_t	eye, end;
	double	bestLen = -1, bestYaw = 0;
	trace_t	tr;

	VectorCopy( ps->origin, eye );
	eye[2] += 16;
	for ( int k = 0; k < 12; k++ ) {
		double yaw = Nav_Uniform( nav.rng ) * 2 * M_PI;

		end[0] = eye[0] + (float)( cos( yaw ) * NAV_LOOK );
		end[1] = eye[1] + (float)( sin( yaw ) * NAV_LOOK );
		end[2] = eye[2];
		CM_BoxTrace( &tr, eye, end, vec3_origin, vec3_origin, 0, CONTENTS_SOLID | CONTENTS_PLAYERCLIP, qfalse );
		double len = tr.startsolid ? 0 : tr.fraction * NAV_LOOK;
		if ( len > bestLen ) {
			bestLen = len;
			bestYaw = yaw;
		}
	}
	bestLen = bestLen - 48 > 128 ? bestLen - 48 : 128;
	out[0] = ps->origin[0] + cos( bestYaw ) * bestLen;
	out[1] = ps->origin[1] + sin( bestYaw ) * bestLen;
	out[2] = ps->origin[2];
}

// ledges above where players stood that a Force jump reaches and nobody has (the walking map has no cell there): found
// once a map, the first time a drill wants one. From rows of the walking map (at most NAV_LEDGE_ROWS of them, spread
// over it), in 8 directions and 3 distances: the floor under a point up to NAV_LEDGE_UP above, a rise of NAV_LEDGE_MIN
// or more, room for a player to stand, a clear way straight up from the row and across to it, no sky, lava or slime.
#define NAV_LEDGE_ROWS	600
#define NAV_LEDGE_MIN	100.0		// (ai_padawan_walk.cpp WALK_FORCE_RISE)
#define NAV_LEDGE_UP	400.0		// (Jump 3 reaches about 418)
#define NAV_LEDGE_MAX	256

static std::string					ledgeMap;		// the map they were found for
static std::vector<std::array<double, 3>>	ledges;			// where a player stands on each (its origin)

static void Nav_FindLedges( void ) {
	static const vec3_t	mins = { -15, -15, -24 }, maxs = { 15, 15, 40 }, thin = { -15, -15, 0 }, thinMax = { 15, 15, 1 };
	static const double	dists[3] = { 96, 176, 272 };
	const int			n = (int)walkMap.steps.size(), stride = n > NAV_LEDGE_ROWS ? n / NAV_LEDGE_ROWS : 1;
	std::unordered_map<long long, char>	taken;
	const int			mask = CONTENTS_SOLID | CONTENTS_PLAYERCLIP;

	ledgeMap = walkMap.map;
	ledges.clear();
	for ( int r = 0; r < n && (int)ledges.size() < NAV_LEDGE_MAX; r += stride ) {
		const double	*p = &walkMap.mean[3 * r];
		vec3_t			from, up;
		trace_t			tr;
		double			room;

		VectorSet( from, (float)p[0], (float)p[1], (float)p[2] );
		VectorSet( up, from[0], from[1], from[2] + (float)NAV_LEDGE_UP );
		CM_BoxTrace( &tr, from, up, mins, maxs, 0, mask, qfalse );
		if ( tr.startsolid ) {
			continue;
		}
		room = tr.fraction * NAV_LEDGE_UP;					// (how high it can rise here)
		if ( room < NAV_LEDGE_MIN + 16 ) {
			continue;
		}
		for ( int d = 0; d < 8; d++ ) {
			double yaw = d * M_PI / 4;

			for ( int k = 0; k < 3; k++ ) {
				vec3_t	top, down, stand, high;
				trace_t	fl, box, across;

				VectorSet( top, (float)( p[0] + cos( yaw ) * dists[k] ), (float)( p[1] + sin( yaw ) * dists[k] ), (float)( p[2] + room - 8 ) );
				VectorSet( down, top[0], top[1], (float)( p[2] + NAV_LEDGE_MIN - 24 ) );
				CM_BoxTrace( &fl, top, down, thin, thinMax, 0, mask, qfalse );
				if ( fl.startsolid || fl.allsolid || fl.fraction >= 1.0f || fl.plane.normal[2] < 0.7f || ( fl.surfaceFlags & SURF_SKY ) ) {
					continue;
				}
				VectorSet( stand, fl.endpos[0], fl.endpos[1], fl.endpos[2] + 25 );		// (a player's origin standing there)
				double rise = stand[2] - p[2];
				if ( rise < NAV_LEDGE_MIN || rise > room ) {
					continue;
				}
				CM_BoxTrace( &box, stand, stand, mins, maxs, 0, mask, qfalse );
				if ( box.startsolid || box.allsolid || ( CM_PointContents( stand, 0 ) & ( CONTENTS_LAVA | CONTENTS_SLIME ) ) ) {
					continue;
				}
				VectorSet( high, from[0], from[1], stand[2] + 8 );				// (across at the top of the jump)
				VectorSet( top, stand[0], stand[1], stand[2] + 8 );
				CM_BoxTrace( &across, high, top, mins, maxs, 0, mask, qfalse );
				if ( across.startsolid || across.fraction < 1.0f ) {
					continue;
				}
				double	sp[3] = { stand[0], stand[1], stand[2] };
				int		c[3] = { (int)floor( sp[0] / 64.0 ), (int)floor( sp[1] / 64.0 ), (int)floor( sp[2] / 48.0 ) };
				long long key = ( ( (long long)( c[0] + 1048576 ) * 2097152 ) + ( c[1] + 1048576 ) ) * 2097152 + ( c[2] + 1048576 );
				int		near = PadWalk_Nearest( walkMap, sp );

				if ( taken.count( key ) || ( near >= 0 && fabs( walkMap.mean[3 * near + 2] - sp[2] ) < 48
					&& Nav_Dist( &walkMap.mean[3 * near], sp ) < 128 ) ) {
					continue;								// (players stood there: the walking map has it)
				}
				taken[key] = 1;
				ledges.push_back( { sp[0], sp[1], sp[2] } );
			}
		}
	}
	Com_DPrintf( "AI Padawans: %i ledges a Force jump reaches on %s, nobody stood on\n", (int)ledges.size(), ledgeMap.c_str() );
}

// a height for a drill that only a Force jump reaches: a row of the walking map one was made to, or a ledge nobody
// stood on, between 256 and 2048 units away, the nearer more likely (false: none)
static bool Nav_ForceHeight( padNav_t &nav, const double origin[3], double out[3] ) {
	std::vector<const double *>	all;

	if ( ledgeMap != walkMap.map ) {
		Nav_FindLedges();
	}
	for ( int r = 0; r < (int)walkMap.forceHigh.size(); r++ ) {
		if ( walkMap.forceHigh[r] ) {
			all.push_back( &walkMap.mean[3 * r] );
		}
	}
	for ( const std::array<double, 3> &l : ledges ) {
		all.push_back( l.data() );
	}
	const double	*best = NULL;
	double			bestScore = 0;

	for ( int t = 0; t < 24 && !all.empty(); t++ ) {
		const double	*at = all[(int)( Nav_Uniform( nav.rng ) * all.size() ) % all.size()];
		double			d = Nav_Dist( at, origin );

		if ( d < 256 || d > 2048 ) {
			continue;
		}
		double score = Nav_Uniform( nav.rng ) - d / 4096.0;
		if ( !best || score > bestScore ) {
			best = at;
			bestScore = score;
		}
	}
	if ( !best ) {
		return false;
	}
	memcpy( out, best, 3 * sizeof( double ) );
	return true;
}

// a random row of the walking map at least this far, the best of a few by score (-1: none)
template<typename F> static int Nav_Row( padNav_t &nav, const double origin[3], double far, int tries, F score ) {
	const int	n = (int)walkMap.steps.size();
	int			best = -1;
	double		bestScore = 0;

	for ( int t = 0; t < tries && n; t++ ) {
		int r = (int)( Nav_Uniform( nav.rng ) * n ) % n;

		if ( Nav_Dist( &walkMap.mean[3 * r], origin ) < far ) {
			continue;
		}
		double v = score( r );
		if ( best < 0 || v > bestScore ) {
			best = r;
			bestScore = v;
		}
	}
	return best;
}

// the enemies it knows of now (PAD_REMEMBER) or lately (NAV_RECALL), nearest first
static void Nav_Known( int self, const padNav_t &nav, int within, const double origin[3], std::vector<int> &out ) {
	out.clear();
	for ( int j = 0; j < sv_maxclients->integer && j < MAX_CLIENTS; j++ ) {
		if ( nav.known[j].time && pad.frameTime - nav.known[j].time <= within && Nav_Enemy( self, j ) ) {
			out.push_back( j );
		}
	}
	std::sort( out.begin(), out.end(), [&]( int a, int b ) {
		double da = Nav_Dist( nav.known[a].at, origin ), db = Nav_Dist( nav.known[b].at, origin );
		return da != db ? da < db : a < b;
	} );
}

static void Nav_Pick( int self, padNav_t &nav, const playerState_t *ps, const double origin[3] ) {
	std::vector<int>	near;
	const qboolean		map = (qboolean)( walkMap.loaded && walkMap.steps.size() >= 50 );

	nav.enemy = nav.item = -1;
	nav.fleeing = nav.done = qfalse;
	nav.chosen = nav.bestTime = pad.frameTime;
	nav.best = HUGE_VAL;
	nav.nextWay = 0;
	nav.event |= PGE_NEW;
	if ( nav.drill ) {
		double r = Nav_Uniform( nav.rng );
		int row = -1;

		if ( map && r < 0.40 && Nav_ForceHeight( nav, origin, nav.target ) ) {	// a height only a Force jump reaches
			return;
		}
		if ( map && r < 0.60 ) {				// a high place, reached by a jump
			row = Nav_Row( nav, origin, 384, 64, [&]( int i ) { return walkMap.high[i] + Nav_Uniform( nav.rng ); } );
			row = row >= 0 && walkMap.high[row] ? row : -1;
		} else if ( map && r < 0.80 && !walkMap.vantage.empty() ) {	// a place that shows much of the map
			int top = (int)walkMap.vantage.size() / 10 > 8 ? (int)walkMap.vantage.size() / 10 : 8;
			for ( int t = 0; t < 8 && row < 0; t++ ) {
				int v = walkMap.vantage[(int)( Nav_Uniform( nav.rng ) * top ) % ( top < (int)walkMap.vantage.size() ? top : (int)walkMap.vantage.size() )];
				row = Nav_Dist( &walkMap.mean[3 * v], origin ) >= 384 ? v : -1;
			}
		} else if ( map && r < 0.92 ) {			// anywhere far
			row = Nav_Row( nav, origin, 768, 8, [&]( int ) { return Nav_Uniform( nav.rng ); } );
		}
		if ( row >= 0 ) {
			memcpy( nav.target, &walkMap.mean[3 * row], sizeof( nav.target ) );
		} else {
			Nav_Explore( nav, ps, nav.target );	// the edge of what it sees (all there is on a map nobody walked)
		}
		return;
	}
	switch ( nav.goal ) {
	case PG_HUNT:
		Nav_Known( self, nav, NAV_RECALL, origin, near );
		if ( !near.empty() ) {
			std::vector<int> now;

			Nav_Known( self, nav, PAD_REMEMBER, origin, now );
			nav.enemy = now.empty() ? -1 : now[0];		// one it knows of now, else the place one was last known
			memcpy( nav.target, nav.known[now.empty() ? near[0] : now[0]].at, sizeof( nav.target ) );
			return;
		}
		if ( map && !walkMap.vantage.empty() ) {
			int best = -1;

			for ( size_t k = 0; k < walkMap.vantage.size() && k < 8; k++ ) {
				int v = walkMap.vantage[k];
				if ( Nav_Dist( &walkMap.mean[3 * v], origin ) >= 384
					&& ( best < 0 || Nav_Dist( &walkMap.mean[3 * v], origin ) < Nav_Dist( &walkMap.mean[3 * best], origin ) ) ) {
					best = v;
				}
			}
			if ( best >= 0 ) {
				memcpy( nav.target, &walkMap.mean[3 * best], sizeof( nav.target ) );
				return;
			}
		}
		Nav_Explore( nav, ps, nav.target );
		return;
	case PG_ESCAPE:
		Nav_Known( self, nav, PAD_REMEMBER, origin, near );
		nav.fleeing = (qboolean)!near.empty();
		if ( near.empty() ) {
			Nav_Known( self, nav, NAV_RECALL, origin, near );
		}
		if ( near.empty() ) {
			Nav_Explore( nav, ps, nav.target );
			return;
		}
		if ( map ) {
			int		best = -1;
			double	bestAway = 0;

			for ( int r = 0; r < (int)walkMap.steps.size(); r++ ) {
				const double	*at = &walkMap.mean[3 * r];
				double			d = Nav_Dist( at, origin ), away = HUGE_VAL;

				if ( d < 256 || d > 1024 ) {
					continue;
				}
				for ( int j : near ) {
					double e = Nav_Dist( at, nav.known[j].at );
					away = e < away ? e : away;
				}
				if ( best < 0 || away > bestAway ) {
					best = r;
					bestAway = away;
				}
			}
			if ( best >= 0 ) {
				memcpy( nav.target, &walkMap.mean[3 * best], sizeof( nav.target ) );
				return;
			}
		}
		{
			// away from where they are, as far as it can see that way
			vec3_t	eye, end;
			trace_t	tr;
			double	dx = 0, dy = 0, len;

			for ( int j : near ) {
				dx += origin[0] - nav.known[j].at[0];
				dy += origin[1] - nav.known[j].at[1];
			}
			len = sqrt( dx * dx + dy * dy );
			if ( len < 1 ) {
				Nav_Explore( nav, ps, nav.target );
				return;
			}
			VectorCopy( ps->origin, eye );
			eye[2] += 16;
			end[0] = eye[0] + (float)( dx / len * NAV_SAFE );
			end[1] = eye[1] + (float)( dy / len * NAV_SAFE );
			end[2] = eye[2];
			CM_BoxTrace( &tr, eye, end, vec3_origin, vec3_origin, 0, CONTENTS_SOLID | CONTENTS_PLAYERCLIP, qfalse );
			len = tr.startsolid ? 128 : tr.fraction * NAV_SAFE - 48 > 128 ? tr.fraction * NAV_SAFE - 48 : 128;
			double f = len / sqrt( dx * dx + dy * dy );
			nav.target[0] = origin[0] + dx * f;
			nav.target[1] = origin[1] + dy * f;
			nav.target[2] = origin[2];
		}
		return;
	case PG_ITEM: {
		const int	health = ps->stats[STAT_HEALTH], armor = ps->stats[STAT_ARMOR];
		double		bestScore = 0;
		int			best = -1;

		for ( size_t k = 0; k < nav.items.size(); k++ ) {
			const padItemSeen_t	&it = nav.items[k];
			int					kind = Nav_ItemKind( it.index );
			double				want = kind == 2 ? ( health < 60 ? 3 : 1 ) : kind == 1 ? ( armor < 50 ? 3 : 1 ) : 0.3;
			double				score = Nav_Dist( it.at, origin ) / want;

			if ( !it.gone && it.leftUntil <= pad.frameTime && ( best < 0 || score < bestScore ) ) {
				best = (int)k;
				bestScore = score;
			}
		}
		if ( best >= 0 ) {
			nav.item = nav.items[best].num;
			memcpy( nav.target, nav.items[best].at, sizeof( nav.target ) );
			return;
		}
	}
		// (none known: it looks round as it would roaming)
	default: {
		int row = map ? Nav_Row( nav, origin, 768, 32, [&]( int r ) {
			double v = log( 1.0 + walkMap.steps[r] ) * 0.5 + 2.0 * PadWalk_Sight( walkMap, r );
			std::vector<int> last;

			Nav_Known( self, nav, NAV_RECALL, origin, last );
			for ( int j : last ) {
				if ( Nav_Dist( &walkMap.mean[3 * r], nav.known[j].at ) < 768 ) {
					v += 1.0;					// where it last knew of someone
					break;
				}
			}
			return v;
		} ) : -1;

		if ( row >= 0 ) {
			memcpy( nav.target, &walkMap.mean[3 * row], sizeof( nav.target ) );
		} else {
			Nav_Explore( nav, ps, nav.target );
		}
		return;
	}
	}
}

/*
A step of its goal (PG_*; drill: a drill's): what it knows of the level, its target and the way there, as
the navigation specialist's goal inputs (o.goalF; zeros without a goal of its own), where it is going
(o.goalTo) and what happened to its target (o.goalEvent).
*/
static void Nav_Step( int self, padClient_t &pc, int goal, qboolean drill ) {
	padNav_t			&nav = pc.nav;
	padObs_t			&o = pc.obs;
	const playerState_t	*ps = SV_GameClientNum( self );
	const int			now = pad.frameTime;
	const double		origin[3] = { ps->origin[0], ps->origin[1], ps->origin[2] };
	std::vector<int>	near;
	int					j, k;

	nav.event = 0;
	// what it knows: where players were (its memory: seen or heard), the things to pick up it saw
	for ( j = 0; j < MAX_CLIENTS; j++ ) {
		if ( pc.memory.seen[j].time ) {
			nav.known[j].time = pc.memory.seen[j].time;
			for ( k = 0; k < 3; k++ ) {
				nav.known[j].at[k] = pc.memory.seen[j].origin[k];
			}
		}
	}
	for ( k = 0; k < PAD_SLOTS; k++ ) {
		if ( !o.there[k] || o.entC[k][EC_ETYPE] != ET_ITEM || o.who[k] < MAX_CLIENTS ) {
			continue;
		}
		const sharedEntity_t	*ent = SV_GentityNum( o.who[k] );
		padItemSeen_t			*it = NULL;

		for ( padItemSeen_t &i : nav.items ) {
			it = i.num == o.who[k] ? &i : it;
		}
		if ( !it ) {
			nav.items.push_back( padItemSeen_t() );
			it = &nav.items.back();
		}
		it->num = o.who[k];
		it->index = ent->s.modelindex;
		it->gone = (qboolean)( ( ent->s.eFlags & EF_ITEMPLACEHOLDER ) != 0 );
		for ( j = 0; j < 3; j++ ) {
			it->at[j] = ent->r.currentOrigin[j];
		}
	}
	for ( padItemSeen_t &it : nav.items ) {
		if ( !it.gone && Nav_Dist( it.at, origin ) < 384 ) {
			const sharedEntity_t *ent = SV_GentityNum( it.num );

			if ( !ent->r.linked || ( ent->r.svFlags & SVF_NOCLIENT ) || ( ent->s.eFlags & ( EF_NODRAW | EF_ITEMPLACEHOLDER ) )
				|| ent->s.eType != ET_ITEM ) {
				it.gone = qtrue;				// near enough to see it was taken
			}
		}
	}

	if ( goal < 0 || goal > PG_ROAM ) {
		nav.goal = -1;							// idle or fighting: no target
		nav.drill = qfalse;
		return;
	}
	if ( goal != nav.goal || drill != nav.drill ) {
		nav.goal = goal;
		nav.drill = drill;
		Nav_Pick( self, nav, ps, origin );
	}

	// its target now, and whether it got there
	const double	flat = sqrt( ( nav.target[0] - origin[0] ) * ( nav.target[0] - origin[0] )
		+ ( nav.target[1] - origin[1] ) * ( nav.target[1] - origin[1] ) );
	const qboolean	there = (qboolean)( flat < NAV_NEAR && fabs( nav.target[2] - origin[2] ) < 64 );
	qboolean		again = qfalse;

	if ( nav.drill || goal == PG_ROAM ) {
		if ( there ) {
			nav.event |= PGE_ARRIVED;
			again = qtrue;
		} else if ( now - nav.chosen >= NAV_ROAM_MSEC ) {
			again = qtrue;
		}
	} else if ( goal == PG_HUNT ) {
		if ( nav.enemy >= 0 && nav.known[nav.enemy].time && now - nav.known[nav.enemy].time <= NAV_RECALL
			&& Nav_Enemy( self, nav.enemy ) ) {
			memcpy( nav.target, nav.known[nav.enemy].at, sizeof( nav.target ) );
		}
		qboolean found = qfalse;
		for ( j = 0; j < sv_maxclients->integer && j < MAX_CLIENTS; j++ ) {
			if ( pc.memory.seen[j].time == now && Nav_Enemy( self, j ) ) {
				const double at[3] = { pc.memory.seen[j].origin[0], pc.memory.seen[j].origin[1], pc.memory.seen[j].origin[2] };
				found = (qboolean)( found || Nav_Dist( at, origin ) < NAV_FOUND );
			}
		}
		if ( found ) {
			nav.foundTime = now;
		}
		if ( found && !nav.done ) {
			// (one in sight as the hunt began was not found by it: no arrival)
			nav.event |= now > nav.chosen ? PGE_ARRIVED : 0;
			nav.done = qtrue;
		} else if ( !found && nav.done && now - nav.foundTime >= NAV_LOST_MSEC ) {
			again = qtrue;						// lost them a while: hunt again
		} else if ( !nav.done && nav.enemy < 0 && now >= nav.nextWay ) {
			Nav_Known( self, nav, PAD_REMEMBER, origin, near );
			again = (qboolean)( !near.empty() || there );	// someone to go after now, or the place was reached
		}
	} else if ( goal == PG_ESCAPE ) {
		Nav_Known( self, nav, PAD_REMEMBER, origin, near );
		qboolean safe = qtrue;
		for ( int e : near ) {
			safe = (qboolean)( safe && Nav_Dist( nav.known[e].at, origin ) >= NAV_SAFE );
		}
		if ( nav.fleeing && safe && !nav.done ) {
			nav.event |= PGE_ARRIVED;
			nav.done = qtrue;
		} else if ( !safe && ( nav.done || !nav.fleeing ) ) {
			again = qtrue;						// found again, or someone to get away from now
		} else if ( there ) {
			nav.event |= nav.fleeing ? 0 : PGE_ARRIVED;
			again = qtrue;
		} else if ( now >= nav.nextWay && nav.fleeing && !nav.done ) {
			double	was[3], best = nav.best;
			int		bestTime = nav.bestTime, chosen = nav.chosen;

			memcpy( was, nav.target, sizeof( was ) );
			Nav_Pick( self, nav, ps, origin );	// where is away changes as they move
			nav.event &= ~PGE_NEW;
			nav.chosen = chosen;
			if ( Nav_Dist( was, nav.target ) < 128 ) {
				memcpy( nav.target, was, sizeof( was ) );	// (the same place: its progress so far still counts)
				nav.best = best;
				nav.bestTime = bestTime;
			}
		}
	} else if ( goal == PG_ITEM ) {
		padItemSeen_t *it = NULL;

		for ( padItemSeen_t &i : nav.items ) {
			it = i.num == nav.item ? &i : it;
		}
		if ( ( it && ( flat < 64 || ( it->gone && flat < 160 ) ) ) || ( !it && there ) ) {
			nav.event |= PGE_ARRIVED;
			again = qtrue;
			if ( it ) {
				it->leftUntil = now + NAV_ITEM_LEAVE;
			}
		} else if ( it && it->gone ) {
			again = qtrue;						// someone else took it
		}
	}
	if ( again ) {
		Nav_Pick( self, nav, ps, origin );
	}

	// the way there: the route found again every NAV_WAY_MSEC, along it in between
	if ( now >= nav.nextWay ) {
		PadWalk_Way( walkMap, origin, nav.target, nav.way, &nav.path );
		nav.nextWay = now + NAV_WAY_MSEC;
	} else {
		PadWalk_Along( walkMap, nav.path, origin, nav.target, nav.way );
	}
	if ( !nav.done ) {
		if ( nav.way.seconds < nav.best - 0.2 ) {
			nav.best = nav.way.seconds;
			nav.bestTime = now;
		} else if ( now - nav.bestTime >= NAV_STUCK_MSEC ) {
			nav.event |= PGE_STUCK;				// no nearer for a while: something else
			Nav_Pick( self, nav, ps, origin );
			PadWalk_Way( walkMap, origin, nav.target, nav.way, &nav.path );
			nav.nextWay = now + NAV_WAY_MSEC;
		}
	}
	PadWalk_GoalInputs( goal, origin, o.selfF[SF_MAPYAW_SIN], o.selfF[SF_MAPYAW_COS], nav.way, o.goalF );
	for ( k = 0; k < 3; k++ ) {
		o.goalTo[k] = (float)nav.target[k];
	}
	o.goalTo[3] = (float)nav.way.seconds;
	o.goalEvent = nav.event;
}

static void Nav_Clear( padNav_t &nav, int num ) {
	nav.goal = -1;
	nav.drill = qfalse;
	nav.path.clear();
	nav.items.clear();
	memset( nav.known, 0, sizeof( nav.known ) );
	nav.rng = 0x2545F491u ^ ( (unsigned)( num + 1 ) * 2654435761u );
}

/*
Between two frames of the game: for each client that plays, the step that is over is written (if
observations are), and when a new one begins what it sees now is kept, and the network chooses.
sv_ai_padawanObs 2 writes only the AI Padawans sv_ai_padawanNet's network plays (practice: the one
being learned), not the players, the stock bots or AI Padawans with networks of their own.
*/
static void Pad_Steps( void ) {
	const qboolean	replay = SV_Replay_Following();
	const int		now = pad.frameTime;
	int				i;

	if ( !replay && sv_ai_padawanNet->modified ) {
		Net_Load();
	}
	if ( sv_ai_padawanIntent->modified ) {
		Intent_Load();
		for ( i = 0; i < MAX_CLIENTS; i++ ) {
			pad.clients[i].intentMemory.have = qfalse;
		}
	}
	Pad_Entities();
	for ( i = 0; i < sv_maxclients->integer && i < MAX_CLIENTS; i++ ) {
		padClient_t		&pc = pad.clients[i];
		qboolean		playing = Pad_Playing( i ), drive, write;
		const padNet_t	*n;

		if ( pad.own[i] && ( svs.clients[i].state < CS_CONNECTED || pad.ownRid[i] != Own_Rid( i ) ) ) {
			Own_Close( i );					// (they left, or opted out: what they played so far is kept)
		}
		if ( pc.stepOn && ( !playing || now - pc.stepStart >= PAD_STEP_MSEC || now < pc.stepStart ) ) {
			if ( pc.dumpThis && pc.input.cmds > 0 && now > pc.stepStart ) {
				Dump_Step( i, pc, now - pc.stepStart );
			}
			pc.stepOn = qfalse;
		}
		if ( !playing ) {
			pc.haveAct = qfalse;
			pc.hidden.clear();
			pc.nav.goal = -1;
			if ( svs.clients[i].state < CS_CONNECTED ) {
				Nav_Clear( pc.nav, i );			// (someone else may play this slot next)
				pc.percOf = NULL;
				pc.tuneSaid[0] = 0;
				for ( int j = 0; j < MAX_CLIENTS; j++ ) {
					if ( i < PAD_PERC_CLIENTS ) {	// (and the others' memories of this one are of someone else)
						pad.clients[j].perc.known[i] = qfalse;
						memset( pad.clients[j].perc.mem[i], 0, sizeof( pad.clients[j].perc.mem[i] ) );
					}
				}
			}
			memset( pad.dealtTo[i], 0, sizeof( pad.dealtTo[i] ) );
			continue;
		}
		if ( pc.stepOn ) {
			continue;
		}
		pc.bot = Pad_IsBot( i );
		n = !replay && Pad_IsPadawan( i ) ? Pad_NetFor( i ) : NULL;
		drive = (qboolean)( n != NULL );
		// (a replay has the game's own sv_ai_padawanNetLoaded: its AI Padawans were the network's as they are now)
		pc.driven = (qboolean)( drive || ( replay && sv_ai_padawanNetLoaded->integer && Pad_IsPadawan( i ) ) );
		pc.netNow = n;
		pc.netName = n ? n->name : "";
		pc.haveLogits = qfalse;
		pc.haveAct = qfalse;
		if ( sv_ai_padawanObs->integer == 3 ) {
			write = (qboolean)( !replay && !pc.bot && !Own_Rid( i ).empty() );
		} else {
			write = (qboolean)( pad.dump && ( sv_ai_padawanObs->integer != 2 || n == &net ) );
		}
		pc.dumpThis = write;
		if ( !drive && !write ) {
			pc.hidden.clear();
			memset( pad.dealtTo[i], 0, sizeof( pad.dealtTo[i] ) );
			continue;
		}
		pc.stepOn = qtrue;
		pc.stepStart = now;
		PadInput_Begin( pc.input );
		Pad_Observe( i, pc.memory, pc.obs, PAD_OBS_VERSION );
		// whether it is in combat: by its network's own intent model, else by sv_ai_padawanIntent's
		const padIntent_t *im = n && n->intent.loaded ? &n->intent : intent.loaded ? &intent : NULL;
		int goal = -1;
		// what perception makes of the step (kind A4's, else a kind I2 intent model's): once, for every part
		const padPerception_t *pp = n && n->perceived ? n->perception.get()
			: im == &intent && intent.inputs > PAD_INTENT_INPUTS ? intentPerception.get() : NULL;
		if ( pp ) {
			if ( pc.percOf != pp ) {
				PadPerception_Clear( pc.perc );
				pc.percOf = pp;
			}
			PadPerception_Step( *pp, pc.obs, pc.perc, pc.seen );
		}
		if ( im ) {
			float		x[PAD_INTENT_MOST];
			qboolean	hit = PadIntent_Inputs( pc.intentMemory, pc.obs, now, x );

			if ( im->inputs > PAD_INTENT_INPUTS ) {
				if ( pp ) {
					PadPerception_Inputs( pc.seen, pc.obs, x + PAD_INTENT_INPUTS );
				} else {
					memset( x + PAD_INTENT_INPUTS, 0, sizeof( float ) * ( PAD_INTENT_MOST - PAD_INTENT_INPUTS ) );
				}
			}

			// (a padawan's own intent model of kind I2: as its owner tuned it, its userinfo's ai_padawan_iv)
			padIntentTune_t	tune;
			const qboolean	tuned = (qboolean)( im == &n->intent && im->inputs > PAD_INTENT_INPUTS
				&& PadIntent_Tune( Info_ValueForKey( svs.clients[i].userinfo, "ai_padawan_iv" ), tune ) );

			if ( tuned && Q_stricmp( pc.tuneSaid, Info_ValueForKey( svs.clients[i].userinfo, "ai_padawan_iv" ) ) ) {
				Q_strncpyz( pc.tuneSaid, Info_ValueForKey( svs.clients[i].userinfo, "ai_padawan_iv" ), sizeof( pc.tuneSaid ) );
				Com_DPrintf( "AI Padawan %s: fights a threat over %i%%, its master's habits count %i%%, holds %i steps, ends after %i steps (-1: as learnt)\n",
					svs.clients[i].name, (int)( tune.threat * 100 + 0.5f ), (int)( tune.habits * 100 + 0.5f ), tune.hold, tune.release );
			}
			pc.obs.intent = PadIntent_Score( *im, x );
			pc.obs.combat = PadIntent_Combat( *im, pc.intentMemory, pc.obs.intent, hit, tuned ? &tune : NULL, x ) ? 1 : 0;
			// and what it is doing: its goals (with its own intent model)
			if ( n && n->goals.loaded && im == &n->intent ) {
				float in[PAD_GOALS_INPUTS];

				PadGoals_Inputs( pc.intentMemory, pc.obs, x, in );
				goal = PadGoals_Choose( n->goals, pc.intentMemory, in, (qboolean)( pc.obs.combat == 1 ) );
			}
		}
		// a drill: out of a fight it goes where the drill sends it (NAVIGATION TRAINING's learners)
		const qboolean drill = (qboolean)( n && n == &net && n->navigation && sv_ai_padawanDrill->integer
			&& pc.obs.combat != 1 && goal != PG_ESCAPE );
		if ( drill ) {
			goal = PG_ROAM;
		}
		pc.obs.goal = goal;
		if ( n && n->navigation ) {
			Nav_Step( i, pc, goal, drill );
		}
		if ( drive ) {
			padNetIn_t seen = Net_In( pc.obs );

			if ( n->perceived && pp ) {
				// kind A4: what perception made of the step, the same for each part
				PadPerception_Perceived( pc.seen, pc.pSelf, pc.pEnt );
				seen.selfF = pc.pSelf;
				for ( int k = 0; k < PAD_SLOTS; k++ ) {
					seen.entF[k] = pc.pEnt[k];
				}
			} else if ( n->version < 3 ) {
				// what a network made for version 2 saw: nothing heard, so a memory of its own (one made for version 3
				// reads the first numbers of each part of this step's, which are the same)
				Pad_Observe( i, pc.memoryOld, pc.obsOld, n->version );
				seen = Net_In( pc.obsOld );
			}
			if ( (int)pc.hidden.size() != n->G || pc.hiddenNet != n->serial ) {
				pc.hidden.assign( n->G, 0.0f );
				pc.hiddenCombat.assign( n->G, 0.0f );
				pc.hiddenNav.assign( n->G, 0.0f );
				pc.hiddenNet = n->serial;
				pc.rng = 0x9E3779B9u ^ ( (unsigned)( i + 1 ) * 7919u ) ^ (unsigned)now;
				pc.rng = pc.rng ? pc.rng : 1;
			}
			Net_Forward( *n, seen, Pad_Style( pc.styleNet, pc.style, *n ), pc.hidden.data(), pc.logits );
			// its specialists remember every step; the one its goal is for chooses (without goals: the combat
			// specialist while the intent model says combat), the copy otherwise (trainer/network.py chooser)
			const qboolean fights = (qboolean)( n->combat && n->intent.loaded );
			const qboolean combatChooses = (qboolean)( fights && ( goal >= 0 ? goal == PG_COMBAT : pc.obs.combat == 1 ) );
			const qboolean navChooses = (qboolean)( n->navigation && goal >= 0 && goal <= PG_ROAM );
			if ( fights ) {
				float fought[PAD_LOGITS];

				if ( (int)pc.hiddenCombat.size() != n->G ) {
					pc.hiddenCombat.assign( n->G, 0.0f );
				}
				Net_Forward( *n->combat, seen, Pad_Style( pc.styleNetCombat, pc.styleCombat, *n->combat ),
					pc.hiddenCombat.data(), fought );
				if ( combatChooses ) {
					memcpy( pc.logits, fought, sizeof( fought ) );
				}
			}
			if ( n->navigation ) {
				float going[PAD_LOGITS];

				if ( (int)pc.hiddenNav.size() != n->G ) {
					pc.hiddenNav.assign( n->G, 0.0f );
				}
				Net_Forward( *n->navigation, seen, Pad_Style( pc.styleNetNav, pc.styleNav, *n->navigation ),
					pc.hiddenNav.data(), going, pc.obs.goalF );
				if ( navChooses ) {
					memcpy( pc.logits, going, sizeof( going ) );
				}
			}
			Pad_Choose( pc, pc.logits, pc.act );
			pc.haveLogits = qtrue;
			pc.haveAct = qtrue;
			pc.fresh = qtrue;
		}
	}
}

// before and after a call into the game code (sv_record.cpp: every one, recorded, replayed or neither)
void SV_AIPadawan_BeforeCall( int callnum, int time ) {
	if ( callnum == GAME_INIT ) {
		int i;

		Dump_Close();
		for ( i = 0; i < MAX_CLIENTS; i++ ) {
			padClient_t &pc = pad.clients[i];

			pc.stepOn = pc.input.haveLast = pc.haveAct = pc.haveLogits = qfalse;
			pc.hidden.clear();
			pc.lastCmdTime = 0;
			pc.haveAngles = qfalse;
			memset( &pc.memory, 0, sizeof( pc.memory ) );
			memset( &pc.memoryOld, 0, sizeof( pc.memoryOld ) );
			memset( &pc.intentMemory, 0, sizeof( pc.intentMemory ) );
			pc.percOf = NULL;				// (its memories of the others are of one game only)
			Nav_Clear( pc.nav, i );
			pad.replayHas[i] = qfalse;
			pad.dealt[i] = 0;
			pad.haveLife[i] = qfalse;
			memset( pad.dealtTo[i], 0, sizeof( pad.dealtTo[i] ) );
		}
		pad.frameTime = time;
		if ( !SV_Replay_Following() ) {
			Net_Load();
		}
		Intent_Load();
		if ( PadWalk_Load( walkMap, sv_mapname->string ) ) {
			Com_Printf( "AI Padawans: the walking map of %s (%i cells, %i moves)\n", walkMap.map.c_str(),
				(int)walkMap.steps.size(), (int)walkMap.outTo.size() );
		}
	}
}

void SV_AIPadawan_AfterCall( int callnum, int time ) {
	if ( callnum == GAME_RUN_FRAME ) {
		int i;

		pad.frameTime = time;
		for ( i = 0; i < MAX_CLIENTS; i++ ) {
			pad.clients[i].fresh = qfalse;				// the game has had the step's first input
		}
		// the state after a frame is what a client's snapshot holds: steps begin and end here
		Pad_Damage();
		Pad_Steps();
		Seen_Frame( time );
	} else if ( callnum == GAME_SHUTDOWN ) {
		Dump_Close();
	} else if ( callnum == GAME_INIT && !SV_Replay_Active() && sv_ai_padawanObs->integer && sv_ai_padawanObs->integer != 3 ) {
		// a level that is recorded: its observations beside the recording; or to the file named
		char name[MAX_OSPATH];

		Q_strncpyz( name, Cvar_VariableString( "sv_gameRecordFile" ), sizeof( name ) );
		if ( sv_ai_padawanObsFile->string[0] && !strstr( sv_ai_padawanObsFile->string, ".." ) ) {
			SV_AIPadawan_ObserveTo( sv_ai_padawanObsFile->string );
		} else if ( name[0] ) {
			COM_StripExtension( name, name, sizeof( name ) );
			SV_AIPadawan_ObserveTo( va( "%s.live.obs", name ) );
		}
	}
}

// every input a client's game is given (SV_ClientThink)
void SV_AIPadawan_Input( int num, const usercmd_t *cmd ) {
	padClient_t *pc;

	if ( num < 0 || num >= MAX_CLIENTS ) {
		return;
	}
	pc = &pad.clients[num];
	PadInput_Add( pc->input, cmd, pc->stepOn );
}

// a replay has this bot's input from the recording: it is what the bot code is answered with
void SV_AIPadawan_ReplayCommand( int num, const usercmd_t *cmd ) {
	if ( num >= 0 && num < MAX_CLIENTS ) {
		pad.replayCmd[num] = *cmd;
		pad.replayHas[num] = qtrue;
	}
}

/*
The bot code gives a bot's input (BOTLIB_USER_COMMAND). An AI Padawan's is the network's instead:
the bot code's own time, and for the rest what the network chose for this step.
*/
void SV_AIPadawan_BotCommand( int num, usercmd_t *cmd ) {
	padClient_t			*pc;
	int					msec, i;
	float				part;

	if ( num < 0 || num >= sv_maxclients->integer || num >= MAX_CLIENTS ) {
		return;
	}
	pc = &pad.clients[num];
	if ( SV_Replay_Following() ) {
		if ( pad.replayHas[num] ) {
			int time = cmd->serverTime;

			*cmd = pad.replayCmd[num];
			cmd->serverTime = time;
			pad.replayHas[num] = qfalse;				// this frame's: the next has its own, or the bot code's
		}
		return;
	}
	if ( !pc->haveAct || !pc->netNow || !Pad_IsPadawan( num ) ) {
		return;
	}
	msec = pc->lastCmdTime ? cmd->serverTime - pc->lastCmdTime : PAD_STEP_MSEC;
	msec = msec < 1 ? 1 : ( msec > 200 ? 200 : msec );
	pc->lastCmdTime = cmd->serverTime;
	part = (float)msec / PAD_STEP_MSEC;

	cmd->buttons = 0;
	for ( i = 0; i < PAD_BUTTONS; i++ ) {
		if ( pc->act.button[i] ) {
			cmd->buttons |= padButtons[i].bit;
		}
	}
	cmd->forwardmove = (signed char)( ( pc->act.choice[AH_FORWARD] - 1 ) * 127 );
	cmd->rightmove = (signed char)( ( pc->act.choice[AH_RIGHT] - 1 ) * 127 );
	cmd->upmove = (signed char)( ( pc->act.choice[AH_UP] - 1 ) * 127 );
	cmd->weapon = (byte)pc->act.choice[AH_WEAPON];
	cmd->forcesel = (byte)pc->act.choice[AH_FORCESEL];
	cmd->invensel = 0;
	// once a step, as a key is pressed: in the inputs up to the game's next frame (a bot's game runs then, on its last)
	cmd->generic_cmd = pc->fresh ? (byte)pc->act.choice[AH_GENCMD] : 0;
	// it turns as a player's mouse does: its input's angles go on from where they were, and the game adds its own
	// (delta_angles) where it sets the view itself (a new life, the limits of looking up and down)
	if ( !pc->haveAngles ) {
		pc->cmdAngles[0] = SHORT2ANGLE( cmd->angles[PITCH] );
		pc->cmdAngles[1] = SHORT2ANGLE( cmd->angles[YAW] );
		pc->haveAngles = qtrue;
	}
	pc->cmdAngles[0] = AngleNormalize360( pc->cmdAngles[0] + pc->act.pitch * part );
	pc->cmdAngles[1] = AngleNormalize360( pc->cmdAngles[1] + pc->act.yaw * part );
	cmd->angles[PITCH] = ANGLE2SHORT( pc->cmdAngles[0] );
	cmd->angles[YAW] = ANGLE2SHORT( pc->cmdAngles[1] );
	cmd->angles[ROLL] = 0;
	SV_Record_BotCommand( num, cmd );
}

// ---------------------------------------------------------------------------------------------
// commands

static void Net_PutTensor( fileHandle_t f, const char *name, int rows, int cols, float spread, unsigned &seed ) {
	unsigned			nameLen = (unsigned)strlen( name ), dims = cols ? 2 : 1, r = rows, c = cols;
	size_t				n = (size_t)rows * ( cols ? cols : 1 ), i;
	std::vector<float>	v( n );

	for ( i = 0; i < n; i++ ) {
		seed = seed * 1664525u + 1013904223u;
		v[i] = ( ( seed >> 8 ) * ( 1.0f / 8388608.0f ) - 1.0f ) * spread;
	}
	FS_Write( &nameLen, 4, f );
	FS_Write( name, (int)nameLen, f );
	FS_Write( &dims, 4, f );
	FS_Write( &r, 4, f );
	if ( cols ) {
		FS_Write( &c, 4, f );
	}
	FS_Write( v.data(), (int)( n * 4 ), f );
}

static void Net_PutLinear( fileHandle_t f, const char *name, int in, int out, unsigned &seed ) {
	float spread = 1.0f / sqrtf( (float)in );

	Net_PutTensor( f, va( "%s.w", name ), out, in, spread, seed );
	Net_PutTensor( f, va( "%s.b", name ), out, 0, spread, seed );
}

// a network of random weights, of the sizes given: the file a trained one is, for tests
static void Net_WriteRandom( const char *name, unsigned seed, int H, int E, int heads, int G ) {
	static const int	dims[T_COUNT] = { 8, 4, 16, 8, 16, 4, 8, 4, 4, 4, 2, 2, 4, 8, 8, 8 };
	fileHandle_t		f = FS_AIPadawanOpenWrite( va( NET_FOLDER "/%s" NET_EXT, name ) );
	std::string			header;
	unsigned			version = NET_VERSION, len, count = T_COUNT + 2 * 8 + 4;
	int					t, selfIn = SF_COUNT, entIn = EF_COUNT;

	if ( !f ) {
		Com_Printf( "ai_padawan_net: " NET_FOLDER "/%s" NET_EXT " cannot be written\n", name );
		return;
	}
	header = va( "arch A1\nspec %u\nH %i\nE %i\nheads %i\nG %i\n", PadSpec_Hash(), H, E, heads, G );
	len = (unsigned)header.size();
	FS_Write( NET_MAGIC, 4, f );
	FS_Write( &version, 4, f );
	FS_Write( &len, 4, f );
	FS_Write( header.data(), (int)len, f );
	FS_Write( &count, 4, f );
	for ( t = 0; t < T_COUNT; t++ ) {
		Net_PutTensor( f, va( "emb.%s", padTables[t].name ), padTables[t].size, dims[t], 1.0f, seed );
	}
	for ( t = 0; t < SC_COUNT; t++ ) {
		selfIn += dims[padSelfCats[t].table];
	}
	for ( t = 0; t < EC_COUNT; t++ ) {
		entIn += dims[padEntCats[t].table];
	}
	Net_PutLinear( f, "self.0", selfIn, H, seed );
	Net_PutLinear( f, "self.1", H, H, seed );
	Net_PutLinear( f, "ent.0", entIn, E, seed );
	Net_PutLinear( f, "ent.1", E, E, seed );
	Net_PutLinear( f, "query", H, heads * E, seed );
	Net_PutLinear( f, "trunk", H + heads * E + E, H, seed );
	Net_PutTensor( f, "gru.wih", 3 * G, H, 1.0f / sqrtf( (float)G ), seed );
	Net_PutTensor( f, "gru.whh", 3 * G, G, 1.0f / sqrtf( (float)G ), seed );
	Net_PutTensor( f, "gru.bih", 3 * G, 0, 1.0f / sqrtf( (float)G ), seed );
	Net_PutTensor( f, "gru.bhh", 3 * G, 0, 1.0f / sqrtf( (float)G ), seed );
	Net_PutLinear( f, "head.0", G + H, H, seed );
	Net_PutLinear( f, "head.1", H, PAD_LOGITS, seed );
	FS_FCloseFile( f );
	Com_Printf( "ai_padawan_net: wrote " NET_FOLDER "/%s" NET_EXT " (random weights, H %i E %i heads %i G %i)\n", name, H, E, heads, G );
}

// ai_padawan_walk [x y z x y z]: this level's walking map, or the way from one place to another on it
static void SV_AIPadawanWalk_f( void ) {
	PadWalk_Command( walkMap );
}

/*
ai_padawan_reobserve <file.obs | folder> [into]: observations of version 3 made version 4, the depth view traced again
for each step from the player's place, facing and pitch (PadFile_Reobserve) on the map loaded now; each file of this
map is written to <into>/<its name> in the ai_padawan folder ("reobserved" if not given), the others left
*/
static void SV_AIPadawanReobserve_f( void ) {
	std::vector<std::string>	files;
	std::string					arg = Cmd_Argv( 1 ), into = Cmd_Argc() >= 3 ? Cmd_Argv( 2 ) : "reobserved";
	char						why[512];
	int							done = 0, other = 0;

	if ( Cmd_Argc() < 2 ) {
		Com_Printf( "ai_padawan_reobserve <file.obs | folder> [into]: makes recordings of version 3 version 4 (the depth "
			"view traced again) on the map loaded now, into <into> of the ai_padawan folder (reobserved)\n" );
		return;
	}
	if ( !com_sv_running->integer || !sv_mapname->string[0] ) {
		Com_Printf( "ai_padawan_reobserve: load the recordings' map first (devmap <map>)\n" );
		return;
	}
	if ( arg.size() > 4 && !Q_stricmp( arg.c_str() + arg.size() - 4, ".obs" ) ) {
		files.push_back( arg );
	} else {
		int			n = 0;
		const char	**list = FS_AIPadawanList( arg.c_str(), ".obs", &n );

		for ( int i = 0; i < n; i++ ) {
			files.push_back( arg + "/" + list[i] );
		}
		Sys_FreeFileList( list );
	}
	for ( const std::string &in : files ) {
		size_t		slash = in.find_last_of( "/\\" );
		std::string	out = into + "/" + ( slash == std::string::npos ? in : in.substr( slash + 1 ) );
		int			steps = PadFile_Reobserve( in.c_str(), out.c_str(), sv_mapname->string, why, sizeof( why ) );

		if ( steps ) {
			Com_Printf( "ai_padawan_reobserve: %s: %i steps to %s\n", in.c_str(), steps, out.c_str() );
			done++;
		} else if ( strstr( why, "was recorded on" ) ) {
			other++;
		} else {
			Com_Printf( "ai_padawan_reobserve: %s\n", why );
		}
	}
	Com_Printf( "ai_padawan_reobserve: %i of %i files done%s\n", done, (int)files.size(),
		other ? va( " (%i of other maps)", other ) : "" );
}

static void SV_AIPadawanNet_f( void ) {
	if ( !Q_stricmp( Cmd_Argv( 1 ), "random" ) && Cmd_Argc() >= 3 ) {
		char name[MAX_QPATH];

		Q_strncpyz( name, Cmd_Argv( 2 ), sizeof( name ) );
		COM_StripExtension( name, name, sizeof( name ) );
		if ( !name[0] || strchr( name, '/' ) || strchr( name, '\\' ) || strstr( name, ".." ) ) {
			Com_Printf( "ai_padawan_net: a name, not a path\n" );
			return;
		}
		Net_WriteRandom( name, Cmd_Argc() > 3 ? (unsigned)atoi( Cmd_Argv( 3 ) ) : 1u,
			Cmd_Argc() > 4 ? Com_Clampi( 8, 2048, atoi( Cmd_Argv( 4 ) ) ) : 256,
			Cmd_Argc() > 5 ? Com_Clampi( 8, 2048, atoi( Cmd_Argv( 5 ) ) ) : 128,
			Cmd_Argc() > 6 ? Com_Clampi( 1, 16, atoi( Cmd_Argv( 6 ) ) ) : 4,
			Cmd_Argc() > 7 ? Com_Clampi( 8, 2048, atoi( Cmd_Argv( 7 ) ) ) : 256 );
		sv_ai_padawanNet->modified = qtrue;				// (if it is the one in use, it is read again)
		return;
	}
	if ( Cmd_Argc() > 1 ) {
		Com_Printf( "ai_padawan_net: what plays AI Padawans. ai_padawan_net random <name> [seed] [H E heads G] writes a\n"
			"network of random weights to " NET_FOLDER "/<name>" NET_EXT "; sv_ai_padawanNet <name> uses one.\n" );
		return;
	}
	if ( net.loaded ) {
		Com_Printf( "The network %s plays AI Padawans (H %i E %i heads %i G %i). ", net.name, net.H, net.E, net.heads, net.G );
	} else {
		Com_Printf( "The bot code plays AI Padawans (sv_ai_padawanNet is \"%s\"). ", sv_ai_padawanNet->string );
	}
	Com_Printf( "It sees %i numbers of itself and %i of each of %i things, and has %i choices (version %i, %u).\n",
		SF_COUNT + SC_COUNT, EF_COUNT + EC_COUNT, PAD_SLOTS, PAD_LOGITS, PAD_OBS_VERSION, PadSpec_Hash() );
	for ( const auto &n : nets ) {
		Com_Printf( "  %s: %s%s\n", n.first.c_str(), n.second.loaded ? "plays the AI Padawans that name it" : "not usable",
			n.second.loaded && n.second.combat && n.second.intent.loaded ? " (its combat specialist in combat)" : "" );
	}
}

void SV_AIPadawan_Init( void ) {
	PadSpec_Hash();						// (the spec, made once)
	sv_ai_padawanNet = Cvar_Get( "sv_ai_padawanNet", "", CVAR_ARCHIVE );
	sv_ai_padawanNetLoaded = Cvar_Get( "sv_ai_padawanNetLoaded", "0", CVAR_ROM );
	sv_ai_padawanTemp = Cvar_Get( "sv_ai_padawanTemp", "1", CVAR_ARCHIVE );
	sv_ai_padawanObs = Cvar_Get( "sv_ai_padawanObs", "0", CVAR_TEMP | CVAR_SERVERINFO );	// (3: games ask their player)
	sv_ai_padawanObsFile = Cvar_Get( "sv_ai_padawanObsFile", "", CVAR_TEMP );
	sv_ai_padawanIntent = Cvar_Get( "sv_ai_padawanIntent", "", CVAR_TEMP );
	sv_ai_padawanDrill = Cvar_Get( "sv_ai_padawanDrill", "0", CVAR_TEMP );
	Cmd_AddCommand( "ai_padawan_net", SV_AIPadawanNet_f );
	Cmd_AddCommand( "ai_padawan_walk", SV_AIPadawanWalk_f );
	Cmd_AddCommand( "ai_padawan_reobserve", SV_AIPadawanReobserve_f );
}
