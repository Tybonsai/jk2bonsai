/*
A master's goals (ai_padawan_goals.h): the inputs, the numbers and the working setting, as trainer/goals.py
works them out, so the engine's goals can be checked against the trainer's on the same play
(python trainer/goals.py --check <observations file> <padawan file>).
*/

#include "qcommon.h"
#include "ai_padawan_goals.h"

#include <cmath>
#include <cstring>

#define GOALS_NEVER		( 1 << 20 )		// (as ai_padawan_intent.cpp's INTENT_NEVER)
#define GOALS_ET_ITEM	2				// an entity's type: something to pick up (bg_public.h ET_ITEM)

static const char *const padGoalsNames = "hunt escape item roam idle";
const char *const padGoalsExtra[PAD_GOALS_EXTRA] = {
	"item.distance", "item.there", "item.bearingcos", "item.bearingsin", "items", "since.known",
};

qboolean PadGoals_Take( padGoals_t &m, const std::string &header, const char *prefix, padTensors_t &all, std::string &why ) {
	const size_t	pre = strlen( prefix );
	std::string		inputs, want, names, bias;
	float			escapeOn = -1, hold = -1;
	int				i;

	m.loaded = qfalse;
	for ( size_t at = 0; at < header.size(); ) {
		size_t		nl = header.find( '\n', at );
		std::string	line = header.substr( at, nl == std::string::npos ? std::string::npos : nl - at );

		if ( !line.compare( 0, pre, prefix ) ) {
			const char *rest = line.c_str() + pre;

			sscanf( rest, "escape_on %f", &escapeOn );
			sscanf( rest, "hold %f", &hold );
			if ( !strncmp( rest, "inputs ", 7 ) ) {
				inputs = rest + 7;
			} else if ( !strncmp( rest, "goals ", 6 ) ) {
				names = rest + 6;
			} else if ( !strncmp( rest, "bias ", 5 ) ) {
				bias = rest + 5;
			}
		}
		if ( nl == std::string::npos ) {
			break;
		}
		at = nl + 1;
	}
	for ( i = 0; i < PAD_INTENT_INPUTS; i++ ) {
		want += ( i ? " " : "" );
		want += padIntentInputs[i];
	}
	for ( i = 0; i < PAD_GOALS_EXTRA; i++ ) {
		want += " ";
		want += padGoalsExtra[i];
	}
	if ( inputs != want || names != padGoalsNames ) {
		why = "its goals model's inputs or goals are not the ones this engine works out";
		return qfalse;
	}
	if ( sscanf( bias.c_str(), "%f %f %f %f %f", &m.bias[0], &m.bias[1], &m.bias[2], &m.bias[3], &m.bias[4] ) != PAD_GOALS
		|| !( escapeOn > 0 && escapeOn <= 1 && hold >= 0 && hold < 60 ) ) {
		why = "its goals model's working setting is not one";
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
	if ( !take( "mean", PAD_GOALS_INPUTS, 0, m.mean ) || !take( "sd", PAD_GOALS_INPUTS, 0, m.sd )
		|| !take( "l0.w", 0, PAD_GOALS_INPUTS, m.w0 ) ) {
		why = "its tensors are not those of a goals model";
		return qfalse;
	}
	m.width = (int)( m.w0.size() / PAD_GOALS_INPUTS );
	if ( m.width < 1 || m.width > 4096 || !take( "l0.b", m.width, 0, m.b0 ) || !take( "l1.w", PAD_GOALS + 1, m.width, m.w1 )
		|| !take( "l1.b", PAD_GOALS + 1, 0, m.b1 ) ) {
		why = "its tensors are not those of a goals model";
		return qfalse;
	}
	for ( i = 0; i < PAD_GOALS_INPUTS; i++ ) {
		if ( !( m.sd[i] > 0 ) ) {
			why = "its goals model's scaling is not one";
			return qfalse;
		}
	}
	m.escapeOn = escapeOn;
	m.hold = (int)( hold * 1000 / PAD_STEP_MSEC + 0.5f );
	m.loaded = qtrue;
	return qtrue;
}

void PadGoals_Inputs( padIntentMemory_t &m, const padObs_t &o, const float *x, float *in ) {
	float	nearest = INFINITY;
	int		k = -1, items = 0, i;

	memcpy( in, x, sizeof( float ) * PAD_INTENT_INPUTS );
	for ( i = 0; i < PAD_SLOTS; i++ ) {
		if ( !o.there[i] || o.entC[i][EC_ETYPE] != GOALS_ET_ITEM ) {
			continue;
		}
		items++;
		if ( o.entF[i][EF_DISTANCE] < nearest ) {
			nearest = o.entF[i][EF_DISTANCE];
			k = i;
		}
	}
	m.sinceKnown = x[1] > 0 ? 0 : MIN( m.sinceKnown + 1, GOALS_NEVER );
	in[PAD_INTENT_INPUTS + 0] = k >= 0 ? nearest : 4.0f;
	in[PAD_INTENT_INPUTS + 1] = k >= 0 ? 1.0f : 0.0f;
	in[PAD_INTENT_INPUTS + 2] = k >= 0 ? o.entF[k][EF_BEARING_COS] : 0.0f;
	in[PAD_INTENT_INPUTS + 3] = k >= 0 ? o.entF[k][EF_BEARING_SIN] : 0.0f;
	in[PAD_INTENT_INPUTS + 4] = (float)items;
	in[PAD_INTENT_INPUTS + 5] = (float)MIN( m.sinceKnown / (double)PAD_INTENT_ONE, 10.0 ) / 10.0f;
}

int PadGoals_Choose( const padGoals_t &m, padIntentMemory_t &memory, const float *x, qboolean combat ) {
	float	in[PAD_GOALS_INPUTS], out[PAD_GOALS + 1];
	int		i, j, next;

	for ( i = 0; i < PAD_GOALS_INPUTS; i++ ) {
		in[i] = ( x[i] - m.mean[i] ) / m.sd[i];
	}
	for ( j = 0; j <= PAD_GOALS; j++ ) {
		out[j] = m.b1[j];
	}
	for ( j = 0; j < m.width; j++ ) {
		const float	*w = &m.w0[(size_t)j * PAD_GOALS_INPUTS];
		float		h = m.b0[j];

		for ( i = 0; i < PAD_GOALS_INPUTS; i++ ) {
			h += w[i] * in[i];
		}
		if ( h > 0 ) {
			for ( i = 0; i <= PAD_GOALS; i++ ) {
				out[i] += m.w1[(size_t)i * m.width + j] * h;
			}
		}
	}
	if ( combat ) {
		const float escape = 1.0f / ( 1.0f + expf( -out[PAD_GOALS] ) );

		next = ( memory.goal == PG_ESCAPE && memory.goalHeld < m.hold ) || escape >= m.escapeOn ? PG_ESCAPE : PG_COMBAT;
	} else {
		int best = 0;

		for ( i = 1; i < PAD_GOALS; i++ ) {
			if ( out[i] + m.bias[i] > out[best] + m.bias[best] ) {
				best = i;
			}
		}
		next = memory.goal >= 0 && memory.goal < PAD_GOALS && memory.goal != best && memory.goalHeld < m.hold
			? memory.goal : best;
	}
	if ( next != memory.goal ) {
		memory.goal = next;
		memory.goalHeld = 0;
	}
	memory.goalHeld++;
	return memory.goal;
}
