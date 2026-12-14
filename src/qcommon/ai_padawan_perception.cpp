/*
Perception (kind P1): ai_padawan_perception.h says what it is. The arithmetic is trainer/perception_model.py's
(Perception: encode, remember, heads; features), step for step; network.py --check compares the two.
*/

#include "qcommon.h"
#include "ai_padawan_perception.h"

#include <cmath>
#include <cstring>

#define PERC_MAGIC		"JKPN"
#define PERC_VERSION	1

const char *const padPerceptionInputs[PAD_PERC_INPUTS] = {
	"threat1.max", "threat3.max", "threat3.count", "top.attack", "top.block", "top.jump", "top.force", "top.toward",
	"top.stays", "top.distance", "falldeath", "room0", "room1", "room2", "room3", "room4", "room5", "room6", "room7",
	"forceonly"
};

qboolean PadNetFile_Read( const byte *data, int len, std::string &header, padTensors_t &all, std::string &why ) {
	const byte	*p = data, *end = data + len;
	unsigned	version, headerLen, count, i;

	auto get32 = [&]( unsigned &v ) {
		if ( end - p < 4 ) {
			return false;
		}
		memcpy( &v, p, 4 );
		p += 4;
		return true;
	};

	if ( len < 12 || memcmp( p, PERC_MAGIC, 4 ) ) {
		why = "it is not a network file";
		return qfalse;
	}
	p += 4;
	if ( !get32( version ) || version != PERC_VERSION || !get32( headerLen ) || headerLen > (unsigned)( end - p ) ) {
		why = "it is of another version";
		return qfalse;
	}
	header.assign( (const char *)p, headerLen );
	p += headerLen;
	if ( !get32( count ) || count > 4096 ) {
		why = "it is cut off";
		return qfalse;
	}
	for ( i = 0; i < count; i++ ) {
		unsigned			nameLen, dims, d, total = 1;
		std::string			name;
		std::vector<int>	shape;

		if ( !get32( nameLen ) || nameLen > 128 || nameLen > (unsigned)( end - p ) ) {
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
	return qtrue;
}

static std::string Header_Get( const std::string &header, const char *key ) {
	size_t at = 0, n = strlen( key );

	while ( at < header.size() ) {
		size_t nl = header.find( '\n', at );
		std::string line = header.substr( at, nl == std::string::npos ? std::string::npos : nl - at );

		if ( line.size() > n && !line.compare( 0, n, key ) && line[n] == ' ' ) {
			return line.substr( n + 1 );
		}
		if ( nl == std::string::npos ) {
			break;
		}
		at = nl + 1;
	}
	return "";
}

static qboolean Perc_Linear( padTensors_t &all, const char *name, int in, int out, padPercLinear_t &l, std::string &why ) {
	auto w = all.find( va( "%s.weight", name ) );
	auto b = all.find( va( "%s.bias", name ) );

	if ( w == all.end() || b == all.end() || w->second.first.size() != 2 || w->second.first[0] != out
		|| ( in >= 0 && w->second.first[1] != in ) || b->second.first.size() != 1 || b->second.first[0] != out ) {
		why = va( "%s is not %i by %i", name, out, in );
		return qfalse;
	}
	l.in = w->second.first[1];
	l.out = out;
	l.w.swap( w->second.second );
	l.b.swap( b->second.second );
	return qtrue;
}

static qboolean Perc_Vector( padTensors_t &all, const char *name, int rows, int cols, std::vector<float> &v, std::string &why ) {
	auto t = all.find( name );

	if ( t == all.end() || (int)t->second.first.size() != ( cols ? 2 : 1 ) || t->second.first[0] != rows
		|| ( cols && t->second.first[1] != cols ) ) {
		why = va( "%s is not %i%s", name, rows, cols ? va( " by %i", cols ) : "" );
		return qfalse;
	}
	v.swap( t->second.second );
	return qtrue;
}

qboolean PadPerception_Parse( padPerception_t &p, const byte *data, int len, std::string &why ) {
	std::string		header;
	padTensors_t	all;
	int				i, t;
	bool			used[T_COUNT] = {};

	p.loaded = qfalse;
	if ( !PadNetFile_Read( data, len, header, all, why ) ) {
		return qfalse;
	}
	const std::string arch = Header_Get( header, "arch" );
	if ( arch != "P1" && arch != "P2" && arch != "P3" ) {
		why = "it is not a perception network (kind P1, P2 or P3)";
		return qfalse;
	}
	p.attend = (qboolean)( arch != "P1" );
	p.fight = (qboolean)( arch == "P3" );				// (P3: it reads version 5's fight; docs/ai-padawan.md section 15)
	p.rel = p.attend ? PAD_PERC_REL : 0;
	{
		auto w1 = all.find( "world1.weight" );

		p.dzSplit = (qboolean)( p.attend && w1 != all.end() && w1->second.first.size() == 2 && w1->second.first[0] == PAD_PERC_WORLD + 1 );
	}
	p.spec = (unsigned)strtoul( Header_Get( header, "spec" ).c_str(), NULL, 10 );
	if ( p.spec != PadSpec_Hash( p.fight ? 5 : 4 ) ) {
		why = "it was made for another version of what a bot sees";
		return qfalse;
	}
	Q_strncpyz( p.id, Header_Get( header, "id" ).c_str(), sizeof( p.id ) );
	// the tables of named numbers, its own and a thing's
	for ( i = 0; i < SC_COUNT; i++ ) {
		used[padSelfCats[i].table] = true;
	}
	for ( i = 0; i < EC_COUNT; i++ ) {
		used[padEntCats[i].table] = true;
	}
	p.ownIn = SF_COUNT_V3 + ( p.fight ? SF_COUNT - SF_FIGHT : 0 );
	p.entIn = EF_COUNT_V4 + ( p.fight ? EF_COUNT - EF_COUNT_V4 : 0 );	// (P1 and P2 read version 4's numbers)
	for ( t = 0; t < T_COUNT; t++ ) {
		auto e = all.find( va( "emb.%s.weight", padTables[t].name ) );

		p.embDim[t] = 0;
		if ( !used[t] ) {
			continue;
		}
		if ( e == all.end() || e->second.first.size() != 2 || e->second.first[0] != padTables[t].size ) {
			why = va( "its table %s is not of %i rows", padTables[t].name, padTables[t].size );
			return qfalse;
		}
		p.embDim[t] = e->second.first[1];
		p.emb[t].swap( e->second.second );
	}
	for ( i = 0; i < SC_COUNT; i++ ) {
		p.ownIn += p.embDim[padSelfCats[i].table];
	}
	for ( i = 0; i < EC_COUNT; i++ ) {
		p.entIn += p.embDim[padEntCats[i].table];
	}
	if ( !Perc_Linear( all, "self0", p.ownIn, PAD_PERC_S, p.self0, why ) || !Perc_Linear( all, "self1", PAD_PERC_S, PAD_PERC_S, p.self1, why )
		|| !Perc_Linear( all, "view0", SF_COUNT_V4 - SF_VIEW, 128, p.view0, why ) || !Perc_Linear( all, "view1", 128, PAD_PERC_V, p.view1, why )
		|| !Perc_Linear( all, "ent0", p.entIn, 128, p.ent0, why ) || !Perc_Linear( all, "ent1", 128, PAD_PERC_E, p.ent1, why )
		|| !Perc_Linear( all, "pred0", PAD_PERC_E + PAD_PERC_M + PAD_PERC_S + ( p.attend ? PAD_PERC_ATT + PAD_PERC_V : 0 ), 64,
			p.pred0, why )
		|| !Perc_Linear( all, "pred1", 64, PAD_PERC_PRED, p.pred1, why )
		|| !Perc_Linear( all, "world0", PAD_PERC_S + PAD_PERC_V, 64, p.world0, why )
		|| !Perc_Linear( all, "world1", 64, PAD_PERC_WORLD + ( p.dzSplit ? 1 : 0 ), p.world1, why )
		|| !Perc_Vector( all, "mem.weight_ih", 3 * PAD_PERC_M, PAD_PERC_E + p.rel + 1, p.wih, why )
		|| !Perc_Vector( all, "mem.weight_hh", 3 * PAD_PERC_M, PAD_PERC_M, p.whh, why )
		|| !Perc_Vector( all, "mem.bias_ih", 3 * PAD_PERC_M, 0, p.bih, why )
		|| !Perc_Vector( all, "mem.bias_hh", 3 * PAD_PERC_M, 0, p.bhh, why ) ) {
		return qfalse;
	}
	if ( p.attend && ( !Perc_Linear( all, "att_q", PAD_PERC_E + PAD_PERC_M, PAD_PERC_ATT, p.attQ, why )
		|| !Perc_Linear( all, "att_k", PAD_PERC_E + PAD_PERC_M, PAD_PERC_ATT, p.attK, why )
		|| !Perc_Linear( all, "att_v", PAD_PERC_E + PAD_PERC_M, PAD_PERC_ATT, p.attV, why ) ) ) {
		return qfalse;
	}
	p.loaded = qtrue;
	return qtrue;
}

void PadPerception_Clear( padPercState_t &st ) {
	memset( &st, 0, sizeof( st ) );
}

static void Perc_Run( const padPercLinear_t &l, const float *x, float *y, bool relu ) {
	const float *w = l.w.data();

	for ( int i = 0; i < l.out; i++, w += l.in ) {
		float sum = l.b[i];

		for ( int j = 0; j < l.in; j++ ) {
			sum += w[j] * x[j];
		}
		y[i] = relu && sum < 0 ? 0 : sum;
	}
}

static float Perc_Sigmoid( float x ) {
	return 1.0f / ( 1.0f + expf( -x ) );
}

void PadPerception_Step( const padPerception_t &p, const padObs_t &o, padPercState_t &st, padSeen_t &out ) {
	std::vector<float>	in;
	float				tmp[128], x[PAD_PERC_E + PAD_PERC_REL + 1], gi[3 * PAD_PERC_M], gh[3 * PAD_PERC_M];
	float				cat[PAD_PERC_E + PAD_PERC_M + PAD_PERC_S + PAD_PERC_ATT + PAD_PERC_V];
	const int			xn = PAD_PERC_E + p.rel + 1;
	float				h[64];
	int					i, j, k, c;
	qboolean			inSlot[PAD_PERC_CLIENTS] = { qfalse };
	int					slotOf[PAD_PERC_CLIENTS];

	// its own state, the depth view, each thing
	in.assign( o.selfF, o.selfF + SF_COUNT_V3 );
	if ( p.fight ) {
		in.insert( in.end(), o.selfF + SF_FIGHT, o.selfF + SF_COUNT );
	}
	for ( i = 0; i < SC_COUNT; i++ ) {
		int t = padSelfCats[i].table, d = p.embDim[t];
		const float *row = &p.emb[t][(size_t)o.selfC[i] * d];

		in.insert( in.end(), row, row + d );
	}
	Perc_Run( p.self0, in.data(), tmp, true );
	Perc_Run( p.self1, tmp, out.s, true );
	Perc_Run( p.view0, o.selfF + SF_VIEW, tmp, true );
	Perc_Run( p.view1, tmp, out.v, true );
	for ( k = 0; k < PAD_SLOTS; k++ ) {
		const float *f = o.entF[k];
		int w = o.who[k];

		in.assign( f, f + EF_COUNT_V4 );
		if ( p.fight ) {
			in.insert( in.end(), f + EF_COUNT_V4, f + EF_COUNT );
		}
		for ( i = 0; i < EC_COUNT; i++ ) {
			int t = padEntCats[i].table, d = p.embDim[t];
			const float *row = &p.emb[t][(size_t)o.entC[k][i] * d];

			in.insert( in.end(), row, row + d );
		}
		Perc_Run( p.ent0, in.data(), tmp, true );
		Perc_Run( p.ent1, tmp, out.e[k], true );
		out.who[k] = o.there[k] && f[EF_PLAYER] > 0.5f && w >= 0 && w < PAD_PERC_CLIENTS ? w : -1;
	}

	// each player's memory, by client: fed what perception made of it (or nothing, with "not there")
	for ( k = 0; k < PAD_SLOTS; k++ ) {
		if ( out.who[k] >= 0 ) {
			inSlot[out.who[k]] = qtrue;
			slotOf[out.who[k]] = k;
			st.known[out.who[k]] = qtrue;
		}
	}
	for ( c = 0; c < PAD_PERC_CLIENTS; c++ ) {
		if ( !st.known[c] ) {
			continue;
		}
		if ( inSlot[c] ) {
			const int s = slotOf[c];

			memcpy( x, out.e[s], sizeof( float ) * PAD_PERC_E );
			if ( p.rel ) {
				x[PAD_PERC_E] = o.hitBy[s] > 0 ? 1.0f : 0.0f;		// it hurt this one since the last step
				x[PAD_PERC_E + 1] = o.hitsTo[s] > 0 ? 1.0f : 0.0f;	// this one hit it
			}
			x[PAD_PERC_E + p.rel] = 1;
		} else {
			memset( x, 0, sizeof( x ) );
		}
		for ( i = 0; i < 3 * PAD_PERC_M; i++ ) {
			float a = p.bih[i], b = p.bhh[i];
			const float *wi = &p.wih[(size_t)i * xn], *wh = &p.whh[(size_t)i * PAD_PERC_M];

			for ( j = 0; j < xn; j++ ) {
				a += wi[j] * x[j];
			}
			for ( j = 0; j < PAD_PERC_M; j++ ) {
				b += wh[j] * st.mem[c][j];
			}
			gi[i] = a;
			gh[i] = b;
		}
		for ( i = 0; i < PAD_PERC_M; i++ ) {
			float r = Perc_Sigmoid( gi[i] + gh[i] );
			float z = Perc_Sigmoid( gi[PAD_PERC_M + i] + gh[PAD_PERC_M + i] );
			float n = tanhf( gi[2 * PAD_PERC_M + i] + r * gh[2 * PAD_PERC_M + i] );

			h[i] = ( 1.0f - z ) * n + z * st.mem[c][i];
		}
		memcpy( st.mem[c], h, sizeof( h ) );
	}

	// each slot: its encoding, its player's memory, and what that player does next
	for ( k = 0; k < PAD_SLOTS; k++ ) {
		if ( out.who[k] >= 0 ) {
			memcpy( out.m[k], st.mem[out.who[k]], sizeof( out.m[k] ) );
		} else {
			memset( out.m[k], 0, sizeof( out.m[k] ) );
		}
	}
	// (kind P2) each slot's query, key and value from its encoding and memory
	float			q[PAD_SLOTS][PAD_PERC_ATT], key[PAD_SLOTS][PAD_PERC_ATT], val[PAD_SLOTS][PAD_PERC_ATT];
	if ( p.attend ) {
		for ( k = 0; k < PAD_SLOTS; k++ ) {
			float em[PAD_PERC_E + PAD_PERC_M];

			memcpy( em, out.e[k], sizeof( float ) * PAD_PERC_E );
			memcpy( em + PAD_PERC_E, out.m[k], sizeof( float ) * PAD_PERC_M );
			Perc_Run( p.attQ, em, q[k], false );
			Perc_Run( p.attK, em, key[k], false );
			Perc_Run( p.attV, em, val[k], false );
		}
	}
	for ( k = 0; k < PAD_SLOTS; k++ ) {
		memcpy( cat, out.e[k], sizeof( float ) * PAD_PERC_E );
		memcpy( cat + PAD_PERC_E, out.m[k], sizeof( float ) * PAD_PERC_M );
		memcpy( cat + PAD_PERC_E + PAD_PERC_M, out.s, sizeof( float ) * PAD_PERC_S );
		if ( p.attend ) {
			// what it makes of the other slots there (none: nothing), then the depth view
			float	sc[PAD_SLOTS], top = -1e30f, sum = 0, *ctx = cat + PAD_PERC_E + PAD_PERC_M + PAD_PERC_S;
			bool	any = false;

			for ( j = 0; j < PAD_SLOTS; j++ ) {
				if ( j == k || !o.there[j] ) {
					continue;
				}
				sc[j] = 0;
				for ( i = 0; i < PAD_PERC_ATT; i++ ) {
					sc[j] += q[k][i] * key[j][i];
				}
				sc[j] /= 8.0f;
				top = sc[j] > top ? sc[j] : top;
				any = true;
			}
			memset( ctx, 0, sizeof( float ) * PAD_PERC_ATT );
			if ( any ) {
				for ( j = 0; j < PAD_SLOTS; j++ ) {
					if ( j != k && o.there[j] ) {
						sc[j] = expf( sc[j] - top );
						sum += sc[j];
					}
				}
				for ( j = 0; j < PAD_SLOTS; j++ ) {
					if ( j != k && o.there[j] ) {
						for ( i = 0; i < PAD_PERC_ATT; i++ ) {
							ctx[i] += sc[j] / sum * val[j][i];
						}
					}
				}
			}
			memcpy( ctx + PAD_PERC_ATT, out.v, sizeof( float ) * PAD_PERC_V );
		}
		Perc_Run( p.pred0, cat, tmp, true );
		Perc_Run( p.pred1, tmp, out.pred[k], false );
	}
	// the world
	memcpy( cat, out.s, sizeof( float ) * PAD_PERC_S );
	memcpy( cat + PAD_PERC_S, out.v, sizeof( float ) * PAD_PERC_V );
	Perc_Run( p.world0, cat, tmp, true );
	if ( p.dzSplit ) {
		float	world[PAD_PERC_WORLD + 1];

		// the height change in two: whether it changes (the 12th), how much if it does (the 2nd)
		Perc_Run( p.world1, tmp, world, false );
		memcpy( out.world, world, sizeof( out.world ) );
		if ( world[PAD_PERC_WORLD] <= 0 ) {
			out.world[1] = 0;
		}
	} else {
		Perc_Run( p.world1, tmp, out.world, false );
	}
}

void PadPerception_Perceived( const padSeen_t &seen, float *self, float ( *ent )[PAD_PERC_ENT] ) {
	int i, k;

	memcpy( self, seen.s, sizeof( seen.s ) );
	memcpy( self + PAD_PERC_S, seen.v, sizeof( seen.v ) );
	for ( i = 0; i < PAD_PERC_WORLD; i++ ) {
		self[PAD_PERC_S + PAD_PERC_V + i] = i == 1 ? seen.world[i] : Perc_Sigmoid( seen.world[i] );	// (1: the height change)
	}
	for ( k = 0; k < PAD_SLOTS; k++ ) {
		float *f = ent[k], *pr = f + PAD_PERC_E + PAD_PERC_M, hi, sum = 0;

		memcpy( f, seen.e[k], sizeof( seen.e[k] ) );
		memcpy( f + PAD_PERC_E, seen.m[k], sizeof( seen.m[k] ) );
		if ( seen.who[k] < 0 ) {
			memset( pr, 0, sizeof( float ) * PAD_PERC_PRED );
			continue;
		}
		hi = seen.pred[k][0];
		for ( i = 1; i < PAD_PERC_MOVES; i++ ) {
			hi = seen.pred[k][i] > hi ? seen.pred[k][i] : hi;
		}
		for ( i = 0; i < PAD_PERC_MOVES; i++ ) {
			pr[i] = expf( seen.pred[k][i] - hi );
			sum += pr[i];
		}
		for ( i = 0; i < PAD_PERC_MOVES; i++ ) {
			pr[i] /= sum;
		}
		for ( i = PAD_PERC_MOVES; i < PAD_PERC_PRED; i++ ) {
			pr[i] = Perc_Sigmoid( seen.pred[k][i] );
		}
	}
}

void PadPerception_Inputs( const padSeen_t &seen, const padObs_t &o, float *x ) {
	float	t1max = 0, t3max = 0, best = -1, count = 0;
	int		k, top = -1, i;

	for ( k = 0; k < PAD_SLOTS; k++ ) {
		const float *f = o.entF[k];
		float t1, t3;

		if ( seen.who[k] < 0 || f[EF_ISDEAD] >= 0.5f || f[EF_SAMETEAM] >= 0.5f ) {
			continue;
		}
		t1 = Perc_Sigmoid( seen.pred[k][PAD_PERC_MOVES + 4] );
		t3 = Perc_Sigmoid( seen.pred[k][PAD_PERC_MOVES + 5] );
		t1max = t1 > t1max ? t1 : t1max;
		t3max = t3 > t3max ? t3 : t3max;
		count += t3 > 0.5f;
		if ( t3 > best ) {
			best = t3;
			top = k;
		}
	}
	memset( x, 0, sizeof( float ) * PAD_PERC_INPUTS );
	x[0] = t1max;
	x[1] = t3max;
	x[2] = count;
	x[9] = 4.0f;
	if ( top >= 0 ) {
		const float *pr = seen.pred[top], *f = o.entF[top];
		float mv[PAD_PERC_MOVES], hi = pr[0], sum = 0, toward = 0, me;

		for ( i = 0; i < 4; i++ ) {
			x[3 + i] = Perc_Sigmoid( pr[PAD_PERC_MOVES + i] );
		}
		for ( i = 0; i < PAD_PERC_MOVES; i++ ) {
			hi = pr[i] > hi ? pr[i] : hi;
		}
		for ( i = 0; i < PAD_PERC_MOVES; i++ ) {
			mv[i] = expf( pr[i] - hi );
			sum += mv[i];
		}
		me = atan2f( f[EF_RIGHT], -f[EF_FORWARD] );		// the way from it to the observer, as a move's way is measured
		for ( i = 0; i < 8; i++ ) {
			float c = cosf( DEG2RAD( i * 45.0f ) - me );

			toward += mv[i] / sum * ( c > 0 ? c : 0 );
		}
		x[7] = toward;
		x[8] = mv[8] / sum;
		x[9] = f[EF_DISTANCE];
	}
	x[10] = Perc_Sigmoid( seen.world[0] );
	for ( i = 0; i < 8; i++ ) {
		x[11 + i] = Perc_Sigmoid( seen.world[2 + i] );
	}
	x[19] = Perc_Sigmoid( seen.world[10] );
}
