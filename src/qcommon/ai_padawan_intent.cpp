/*
A master's intent model (ai_padawan_intent.h): the inputs, the score and the working setting, as
trainer/intent.py works them out. Every number is made the way the trainer makes it from a player's
records, so an engine's scores can be checked against the trainer's on the same play
(python trainer/intent.py --check <observations file>).
*/

#include "qcommon.h"
#include "ai_padawan_intent.h"
#include "ai_padawan_perception.h"

#include <cmath>
#include <cstring>

#define INTENT_MAGIC	"JKPN"
#define INTENT_VERSION	1
#define INTENT_NEVER	( 1 << 20 )		// steps since something that has not happened in this stretch

// in order: the names the file's header must list ("near" is the nearest enemy it knows of: seen or heard, a
// living player not of its team)
const char *const padIntentInputs[PAD_INTENT_INPUTS] = {
	"near.distance", "near.there", "enemies.512",
	"near.seen", "near.heard", "near.holstered", "near.facingcos", "near.facingsin", "near.bearingcos",
	"near.velforward", "near.velright", "near.saberinflight",
	"near.closing", "own.toward",
	"own.health", "own.armor", "own.holstered", "own.speed", "own.velforward", "own.velright", "own.onground",
	"own.weapontime", "own.chain",
	"dealt.1s", "dealt.3s", "taken.1s", "taken.3s",
	"since.dealt", "since.taken",
};

qboolean PadIntent_Parse( padIntent_t &m, const byte *data, int len, std::string &why ) {
	const byte		*p = data, *end = data + len;
	unsigned		version, headerLen, count, i;
	std::string		header;
	padTensors_t	all;

	auto get32 = [&]( unsigned &v ) {
		if ( end - p < 4 ) {
			return false;
		}
		memcpy( &v, p, 4 );
		p += 4;
		return true;
	};

	m.loaded = qfalse;
	if ( len < 12 || memcmp( p, INTENT_MAGIC, 4 ) ) {
		why = "it is not a network file";
		return qfalse;
	}
	p += 4;
	if ( !get32( version ) || version != INTENT_VERSION || !get32( headerLen ) || headerLen > (unsigned)( end - p ) ) {
		why = "it is of another version";
		return qfalse;
	}
	header.assign( (const char *)p, headerLen );
	p += headerLen;
	if ( !get32( count ) || count > 16 ) {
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

			if ( !get32( n ) || n < 1 || n > 4096 ) {
				why = "it is cut off";
				return qfalse;
			}
			shape.push_back( (int)n );
			total *= n;
		}
		if ( (size_t)( end - p ) < (size_t)total * 4 ) {
			why = "it is cut off";
			return qfalse;
		}
		auto &tensor = all[name];
		tensor.first = shape;
		tensor.second.resize( total );
		memcpy( tensor.second.data(), p, (size_t)total * 4 );
		p += (size_t)total * 4;
	}
	return PadIntent_Take( m, header, "", all, why );
}

qboolean PadIntent_Take( padIntent_t &m, const std::string &header, const char *prefix, padTensors_t &all, std::string &why ) {
	const size_t	pre = strlen( prefix );
	std::string		inputs, want, plus;
	char			arch[32] = "", kind[32] = "", perception[32] = "";
	float			on = -1, off = -1, hold = -1, release = -1;
	int				i, n;

	m.loaded = qfalse;
	for ( size_t at = 0; at < header.size(); ) {
		size_t		nl = header.find( '\n', at );
		std::string	line = header.substr( at, nl == std::string::npos ? std::string::npos : nl - at );

		if ( !line.compare( 0, pre, prefix ) ) {
			const char *rest = line.c_str() + pre;

			sscanf( rest, "arch %31s", arch );
			sscanf( rest, "kind %31s", kind );		// (in a padawan's file: "intent.kind I2")
			sscanf( rest, "perception %31s", perception );
			sscanf( rest, "on %f", &on );
			sscanf( rest, "off %f", &off );
			sscanf( rest, "hold %f", &hold );
			sscanf( rest, "release %f", &release );
			if ( !strncmp( rest, "inputs ", 7 ) ) {
				inputs = rest + 7;
			}
		}
		if ( nl == std::string::npos ) {
			break;
		}
		at = nl + 1;
	}
	if ( pre ) {
		Q_strncpyz( arch, kind[0] ? kind : "I1", sizeof( arch ) );
	}
	if ( strcmp( arch, "I1" ) && strcmp( arch, "I2" ) ) {
		why = "it is not an intent model";
		return qfalse;
	}
	for ( i = 0; i < PAD_INTENT_INPUTS; i++ ) {
		want += ( i ? " " : "" );
		want += padIntentInputs[i];
	}
	n = PAD_INTENT_INPUTS;
	if ( !strcmp( arch, "I2" ) ) {
		// kind I2: perception's numbers after them, from the perception it names
		if ( !perception[0] ) {
			why = "it names no perception";
			return qfalse;
		}
		for ( i = 0; i < PAD_PERC_INPUTS; i++ ) {
			want += " ";
			want += padPerceptionInputs[i];
		}
		n = PAD_INTENT_MOST;
	}
	if ( inputs != want ) {
		why = "its inputs are not the ones this engine works out";
		return qfalse;
	}
	if ( !( on > 0 && on <= 1 && off >= 0 && off <= on && hold >= 0 && hold < 60 && release >= 0 && release < 60 ) ) {
		why = "its working setting is not one";
		return qfalse;
	}

	auto take = [&]( const char *name, int rows, int cols, std::vector<float> &v ) {
		auto t = all.find( std::string( prefix ) + name );

		if ( t == all.end() || (int)t->second.first.size() != ( cols ? 2 : 1 ) || ( rows && t->second.first[0] != rows )
			|| ( cols && t->second.first[1] != cols ) ) {
			return false;
		}
		v.swap( t->second.second );
		return true;
	};
	std::vector<float>	b1;

	m.mean.clear();
	m.sd.clear();
	m.w0.clear();
	m.b0.clear();
	m.w1.clear();
	if ( !take( "mean", n, 0, m.mean ) || !take( "sd", n, 0, m.sd ) || !take( "l0.w", 0, n, m.w0 ) ) {
		why = "its tensors are not those of an intent model";
		return qfalse;
	}
	m.inputs = n;
	Q_strncpyz( m.perception, perception, sizeof( m.perception ) );
	m.width = (int)( m.w0.size() / n );
	if ( m.width < 1 || m.width > 4096 || !take( "l0.b", m.width, 0, m.b0 ) || !take( "l1.w", 1, m.width, m.w1 )
		|| !take( "l1.b", 1, 0, b1 ) ) {
		why = "its tensors are not those of an intent model";
		return qfalse;
	}
	for ( i = 0; i < n; i++ ) {
		if ( !( m.sd[i] > 0 ) ) {
			why = "its scaling is not one";
			return qfalse;
		}
	}
	m.on = on;
	m.off = off;
	m.hold = (int)( hold * 1000 / PAD_STEP_MSEC + 0.5f );
	m.release = (int)( release * 1000 / PAD_STEP_MSEC + 0.5f );
	m.b1 = b1[0];
	m.loaded = qtrue;
	return qtrue;
}

static void Intent_Begin( padIntentMemory_t &m, const padObs_t &o, float life ) {
	memset( &m, 0, sizeof( m ) );
	m.have = qtrue;
	m.prevDealt = o.tally[PT_DEALT];
	m.prevLife = life;
	m.sinceDealt = INTENT_NEVER;
	m.sinceTaken = INTENT_NEVER;
	m.sinceKnown = INTENT_NEVER;
	m.goal = -1;
}

qboolean PadIntent_Inputs( padIntentMemory_t &m, const padObs_t &o, int time, float *x ) {
	const float		*s = o.selfF;
	const float		life = ( s[SF_HEALTH] + s[SF_ARMOR] ) * 100.0f;
	const qboolean	dead = (qboolean)( s[SF_DEAD] > 0 );
	float			nearest = INFINITY, before, closing = 0, toward = 0, taken;
	int				k = -1, enemies = 0, i, ring;
	qboolean		dealt, had;
	double			dealt1 = 0, dealt3 = 0, taken1 = 0, taken3 = 0;
	float			near[EF_COUNT];

	if ( !m.have || time - m.lastTime > 2 * PAD_STEP_MSEC ) {
		Intent_Begin( m, o, life );			// (as the trainer splits a player's play into unbroken stretches)
	}
	// what happened since the step before
	dealt = (qboolean)( m.steps > 0 && o.tally[PT_DEALT] - m.prevDealt > 0 );
	taken = m.steps > 0 ? m.prevLife - life : 0.0f;
	if ( !( taken > 0 ) || dead ) {
		taken = 0;
	}
	m.prevDealt = o.tally[PT_DEALT];
	m.prevLife = life;
	m.lastTime = time;

	// the nearest enemy it knows of
	for ( i = 0; i < PAD_SLOTS; i++ ) {
		const float *e = o.entF[i];

		if ( !o.there[i] || !( e[EF_PLAYER] > 0 ) || e[EF_ISDEAD] != 0 || e[EF_SAMETEAM] != 0
			|| !( e[EF_SEEN] > 0 || e[EF_HEARD] > 0 ) ) {
			continue;
		}
		if ( e[EF_DISTANCE] < 0.5f ) {
			enemies++;
		}
		if ( e[EF_DISTANCE] < nearest ) {
			nearest = e[EF_DISTANCE];
			k = i;
		}
	}
	if ( k >= 0 ) {
		memcpy( near, o.entF[k], sizeof( near ) );
	} else {
		memset( near, 0, sizeof( near ) );
		nearest = 4.0f;
	}
	ring = m.steps % PAD_INTENT_HALF;
	had = (qboolean)( m.steps >= PAD_INTENT_HALF && m.hadNear[ring] );
	before = m.steps >= PAD_INTENT_HALF ? m.near[ring] : 4.0f;
	m.near[ring] = nearest;
	m.hadNear[ring] = (qboolean)( k >= 0 );
	if ( k >= 0 && had ) {
		closing = ( before - nearest ) * 2;
	}
	if ( k >= 0 ) {
		const float fx = near[EF_FORWARD], fy = near[EF_RIGHT];
		const float norm = sqrtf( fx * fx + fy * fy ) + 1e-6f;

		toward = ( s[SF_VEL_FORWARD] * fx + s[SF_VEL_RIGHT] * fy ) / norm;
	}

	// damage dealt and taken in the last 1 and 3 seconds, and how long ago
	ring = m.steps % PAD_INTENT_THREE;
	m.dealt[ring] = dealt;
	m.taken[ring] = taken;
	for ( i = 0; i < PAD_INTENT_THREE && i <= m.steps; i++ ) {
		const int at = ( m.steps - i ) % PAD_INTENT_THREE;

		dealt3 += m.dealt[at] ? 1 : 0;
		taken3 += m.taken[at];
		if ( i < PAD_INTENT_ONE ) {
			dealt1 += m.dealt[at] ? 1 : 0;
			taken1 += m.taken[at];
		}
	}
	m.sinceDealt = dealt ? 0 : MIN( m.sinceDealt + 1, INTENT_NEVER );
	m.sinceTaken = taken > 0 ? 0 : MIN( m.sinceTaken + 1, INTENT_NEVER );
	m.steps++;

	x[0] = nearest;
	x[1] = k >= 0 ? 1.0f : 0.0f;
	x[2] = (float)enemies;
	x[3] = near[EF_SEEN];
	x[4] = near[EF_HEARD];
	x[5] = near[EF_HOLSTERED];
	x[6] = near[EF_FACING_COS];
	x[7] = near[EF_FACING_SIN];
	x[8] = near[EF_BEARING_COS];
	x[9] = near[EF_VEL_FORWARD];
	x[10] = near[EF_VEL_RIGHT];
	x[11] = near[EF_SABERINFLIGHT];
	x[12] = closing;
	x[13] = toward;
	x[14] = s[SF_HEALTH];
	x[15] = s[SF_ARMOR];
	x[16] = s[SF_HOLSTERED];
	x[17] = s[SF_SPEED];
	x[18] = s[SF_VEL_FORWARD];
	x[19] = s[SF_VEL_RIGHT];
	x[20] = s[SF_ONGROUND];
	x[21] = s[SF_WEAPONTIME];
	x[22] = s[SF_CHAIN];
	x[23] = dealt1 > 0 ? 1.0f : 0.0f;
	x[24] = dealt3 > 0 ? 1.0f : 0.0f;
	x[25] = taken1 > 0 ? 1.0f : 0.0f;
	x[26] = (float)MIN( taken3 / 100.0, 3.0 );
	x[27] = (float)MIN( m.sinceDealt / (double)PAD_INTENT_ONE, 10.0 ) / 10.0f;
	x[28] = (float)MIN( m.sinceTaken / (double)PAD_INTENT_ONE, 10.0 ) / 10.0f;
	return (qboolean)( taken1 > 0 );
}

float PadIntent_Score( const padIntent_t &m, const float *x ) {
	float	in[PAD_INTENT_MOST], out = m.b1;
	int		i, j;

	for ( i = 0; i < m.inputs; i++ ) {
		in[i] = ( x[i] - m.mean[i] ) / m.sd[i];
	}
	for ( j = 0; j < m.width; j++ ) {
		const float	*w = &m.w0[(size_t)j * m.inputs];
		float		h = m.b0[j];

		for ( i = 0; i < m.inputs; i++ ) {
			h += w[i] * in[i];
		}
		if ( h > 0 ) {
			out += m.w1[j] * h;
		}
	}
	return 1.0f / ( 1.0f + expf( -out ) );
}

qboolean PadIntent_Tune( const char *iv, padIntentTune_t &tune ) {
	char	part[4][8];
	int		n = 0, len = 0, i;

	memset( part, 0, sizeof( part ) );
	for ( const char *s = iv; *s && n < 4; s++ ) {
		if ( *s == ',' ) {
			n++;
			len = 0;
		} else if ( len < 7 && ( ( *s >= '0' && *s <= '9' ) || *s == '-' ) ) {
			part[n][len++] = *s;
		} else {
			return qfalse;
		}
	}
	if ( n != 3 ) {
		return qfalse;
	}
	for ( i = 0; i < 4; i++ ) {
		if ( !part[i][0] || ( i < 2 && part[i][0] == '-' ) ) {
			return qfalse;
		}
	}
	tune.threat = Com_Clamp( 0, 101, atoi( part[0] ) ) / 100.0f;
	tune.habits = Com_Clamp( 0, 100, atoi( part[1] ) ) / 100.0f;
	tune.hold = part[2][0] == '-' ? -1 : (int)( Com_Clamp( 0, 100, atoi( part[2] ) ) * 100 / PAD_STEP_MSEC );
	tune.release = part[3][0] == '-' ? -1 : (int)( Com_Clamp( 0, 100, atoi( part[3] ) ) * 100 / PAD_STEP_MSEC );
	return qtrue;
}

qboolean PadIntent_Combat( const padIntent_t &m, padIntentMemory_t &memory, float score, qboolean hit,
	const padIntentTune_t *tune, const float *x ) {
	int hold = m.hold, release = m.release;

	if ( tune && x && m.inputs > PAD_INTENT_INPUTS ) {
		// its own tuning: the threat (perception's, "threat1.max") against its master's habits, and at a threat this
		// high it fights whatever its master would do
		const float threat = x[PAD_INTENT_INPUTS];

		score = tune->habits * score + ( 1.0f - tune->habits ) * threat;
		hit = (qboolean)( hit || threat >= tune->threat );
		hold = tune->hold >= 0 ? tune->hold : hold;
		release = tune->release >= 0 ? tune->release : release;
	}
	if ( score >= m.on || hit ) {
		if ( !memory.combat ) {
			memory.combat = qtrue;
			memory.held = 0;
		}
		memory.low = 0;
	} else if ( memory.combat ) {
		memory.low = score < m.off ? memory.low + 1 : 0;
		if ( memory.held >= hold && memory.low >= release ) {
			memory.combat = qfalse;
		}
	}
	memory.held++;
	return memory.combat;
}
