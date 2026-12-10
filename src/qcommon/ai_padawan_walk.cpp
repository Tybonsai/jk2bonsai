/*
AI Padawans: walking maps.

A map's walking map (walking/<map>.jkpw of the AI Padawans' folder; trainer/walking.py, which says what
the file holds and makes it) is made only of play: cells of the map that players stood in, and the moves
they made from one to another, walking, jumping or dropping, with the seconds each took. An AI Padawan
that has a goal (ai_padawan_goals.cpp) is told the way to it from here: the cells nearest it and its
target, then A* on seconds, and the points about 1 and 3 seconds along the route (its carrots). With no
walking map, or no route, the carrots are on the straight line and it is told it has no route.

The arithmetic is trainer/walking.py's, in the same order and in doubles, so both give the same answer
(game_test.py walking holds them to it).
*/

#include "q_shared.h"
#include "qcommon.h"
#include "ai_padawan_walk.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <queue>
#include <utility>

#define WALK_MAGIC		"JKPW"
#define WALK_VERSION	1
#define WALK_CELL		64.0
#define WALK_LAYER		48.0
#define WALK_RUN		250.0
#define WALK_HEUR		1000.0
#define WALK_EXPAND		50000
#define WALK_UNIT		512.0
#define WALK_SECONDS	10.0
#define WALK_NEAR		8				// PadWalk_Along looks this many rows ahead for where it is
#define WALK_FORCE_RISE	100.0			// a jump up this high is a Force jump's (a jump without the Force reaches a ledge about
										// 66 units up, crouched and stepping; Jump 1 130, 2 226, 3 418: bg_pmove.c forceJumpHeight)

static const double	walkCarrots[2] = { 1.0, 3.0 };

static long long Walk_Key( int cx, int cy, int cz ) {
	return ( ( (long long)( cx + 1048576 ) * 2097152 ) + ( cy + 1048576 ) ) * 2097152 + ( cz + 1048576 );
}

static void Walk_Cell( const double p[3], int c[3] ) {
	c[0] = (int)floor( p[0] / WALK_CELL );
	c[1] = (int)floor( p[1] / WALK_CELL );
	c[2] = (int)floor( p[2] / WALK_LAYER );
}

static double Walk_Dist( const double *p, const double *q ) {
	double dx = p[0] - q[0], dy = p[1] - q[1], dz = p[2] - q[2];

	return sqrt( dx * dx + dy * dy + dz * dz );
}

template<typename T> static bool Walk_Get( const byte *&at, const byte *end, T &v ) {
	if ( end - at < (ptrdiff_t)sizeof( T ) ) {
		return false;
	}
	memcpy( &v, at, sizeof( T ) );
	at += sizeof( T );
	return true;
}

qboolean PadWalk_Load( padWalk_t &w, const char *map ) {
	void			*data;
	int				len, i;
	unsigned		version, nameLen, nodes, edges;
	char			name[MAX_QPATH];
	std::vector<int>	from;

	w = padWalk_t();
	w.loaded = qfalse;
	if ( !map || !map[0] || strchr( map, '/' ) || strchr( map, '\\' ) || strstr( map, ".." ) ) {
		return qfalse;
	}
	Q_strncpyz( name, map, sizeof( name ) );
	Q_strlwr( name );
	w.map = name;
	len = FS_AIPadawanReadFile( va( "walking/%s.jkpw", name ), &data );
	if ( len <= 0 || !data ) {
		return qfalse;
	}
	const byte *at = (const byte *)data, *end = at + len;
	bool ok = len >= 12 && !memcmp( at, WALK_MAGIC, 4 );
	at += 4;
	ok = ok && Walk_Get( at, end, version ) && version == WALK_VERSION && Walk_Get( at, end, nameLen )
		&& (unsigned)( end - at ) >= nameLen;
	if ( ok ) {
		at += nameLen;
		ok = Walk_Get( at, end, nodes ) && Walk_Get( at, end, edges ) && nodes < 2000000 && edges < 20000000;
	}
	for ( i = 0; ok && i < (int)nodes; i++ ) {
		int		c[3];
		double	v[6];

		ok = Walk_Get( at, end, c[0] ) && Walk_Get( at, end, c[1] ) && Walk_Get( at, end, c[2] );
		for ( int k = 0; ok && k < 6; k++ ) {
			ok = Walk_Get( at, end, v[k] );
		}
		if ( !ok ) {
			break;
		}
		double n = v[3] > 0 ? v[3] : 1.0;
		w.cell.insert( w.cell.end(), c, c + 3 );
		w.mean.push_back( v[0] / n );
		w.mean.push_back( v[1] / n );
		w.mean.push_back( v[2] / n );
		w.steps.push_back( v[3] );
		w.people.push_back( v[4] );
		w.seen.push_back( v[5] );
		w.row[Walk_Key( c[0], c[1], c[2] )] = i;
	}
	w.outStart.assign( nodes + 1, 0 );
	for ( i = 0; ok && i < (int)edges; i++ ) {
		int		a, b;
		double	count, secs, air;

		ok = Walk_Get( at, end, a ) && Walk_Get( at, end, b ) && Walk_Get( at, end, count ) && Walk_Get( at, end, secs )
			&& Walk_Get( at, end, air ) && a >= 0 && b >= 0 && a < (int)nodes && b < (int)nodes
			&& ( from.empty() || a >= from.back() );
		if ( !ok ) {
			break;
		}
		double gap = count > 0 ? secs / count : 0.0;
		double run = Walk_Dist( &w.mean[3 * a], &w.mean[3 * b] ) / WALK_RUN;
		from.push_back( a );
		w.outTo.push_back( b );
		w.outCost.push_back( gap > run ? gap : run );
		w.outAir.push_back( count > 0 && air / count >= 0.5 ? 1 : 0 );
		w.outStart[a + 1]++;
	}
	FS_FreeFile( data );
	if ( !ok ) {
		Com_Printf( S_COLOR_YELLOW "AI Padawans: walking/%s.jkpw is not a walking map this reads\n", name );
		w = padWalk_t();
		w.loaded = qfalse;
		return qfalse;
	}
	for ( i = 0; i < (int)nodes; i++ ) {
		w.outStart[i + 1] += w.outStart[i];
	}
	// the high places (reached by a jump up) and those that show most of the map
	w.high.assign( nodes, 0 );
	w.forceHigh.assign( nodes, 0 );
	for ( i = 0; i < (int)nodes; i++ ) {
		for ( int e = w.outStart[i]; e < w.outStart[i + 1]; e++ ) {
			int b = w.outTo[e];

			if ( w.outAir[e] && w.mean[3 * b + 2] - w.mean[3 * i + 2] >= 48.0 ) {
				w.high[b] = 1;
			}
			if ( w.outAir[e] && w.mean[3 * b + 2] - w.mean[3 * i + 2] >= WALK_FORCE_RISE ) {
				w.forceHigh[b] = 1;
			}
		}
		if ( w.steps[i] >= 20 ) {
			w.vantage.push_back( i );
		}
	}
	std::sort( w.vantage.begin(), w.vantage.end(), [&w]( int a, int b ) {
		double sa = PadWalk_Sight( w, a ), sb = PadWalk_Sight( w, b );
		return sa != sb ? sa > sb : a < b;
	} );
	w.loaded = qtrue;
	return qtrue;
}

double PadWalk_Sight( const padWalk_t &w, int row ) {
	return row >= 0 && row < (int)w.steps.size() && w.steps[row] > 0 ? w.seen[row] / w.steps[row] : 0.0;
}

int PadWalk_Nearest( const padWalk_t &w, const double p[3] ) {
	int		c[3], best = -1;
	double	bestD = 0;

	if ( !w.loaded || w.mean.empty() ) {
		return -1;
	}
	Walk_Cell( p, c );
	for ( int r = 1; r <= 2; r++ ) {
		for ( int dx = -r; dx <= r; dx++ ) {
			for ( int dy = -r; dy <= r; dy++ ) {
				for ( int dz = -1; dz <= 1; dz++ ) {
					auto it = w.row.find( Walk_Key( c[0] + dx, c[1] + dy, c[2] + dz ) );
					if ( it == w.row.end() ) {
						continue;
					}
					int i = it->second;
					const double *m = &w.mean[3 * i];
					double ex = m[0] - p[0], ey = m[1] - p[1], ez = 2.0 * ( m[2] - p[2] );
					double d = ex * ex + ey * ey + ez * ez;
					if ( best < 0 || d < bestD || ( d == bestD && i < best ) ) {
						best = i;
						bestD = d;
					}
				}
			}
		}
		if ( best >= 0 ) {
			return best;
		}
	}
	return -1;
}

static double Walk_Cost( const padWalk_t &w, int i, int j ) {
	for ( int e = w.outStart[i]; e < w.outStart[i + 1]; e++ ) {
		if ( w.outTo[e] == j ) {
			return w.outCost[e];
		}
	}
	return 0.0;
}

qboolean PadWalk_Route( const padWalk_t &w, int a, int b, std::vector<int> &path, double &seconds ) {
	typedef std::pair<double, int> entry_t;

	path.clear();
	seconds = 0.0;
	if ( !w.loaded || a < 0 || b < 0 ) {
		return qfalse;
	}
	if ( a == b ) {
		path.push_back( a );
		return qtrue;
	}
	const int		n = (int)w.steps.size();
	const double	*goal = &w.mean[3 * b];
	std::vector<double>	g( n, HUGE_VAL );
	std::vector<int>	came( n, -1 );
	std::priority_queue<entry_t, std::vector<entry_t>, std::greater<entry_t>> heap;
	int expanded = 0;

	g[a] = 0.0;
	heap.push( entry_t( Walk_Dist( &w.mean[3 * a], goal ) / WALK_HEUR, a ) );
	while ( !heap.empty() ) {
		entry_t top = heap.top();
		heap.pop();
		int i = top.second;
		if ( top.first != g[i] + Walk_Dist( &w.mean[3 * i], goal ) / WALK_HEUR ) {
			continue;
		}
		if ( i == b ) {
			for ( int k = b; ; k = came[k] ) {
				path.push_back( k );
				if ( k == a ) {
					break;
				}
			}
			std::reverse( path.begin(), path.end() );
			seconds = g[b];
			return qtrue;
		}
		if ( ++expanded > WALK_EXPAND ) {
			break;
		}
		for ( int e = w.outStart[i]; e < w.outStart[i + 1]; e++ ) {
			int		j = w.outTo[e];
			double	ng = g[i] + w.outCost[e];

			if ( ng < g[j] ) {
				g[j] = ng;
				came[j] = i;
				heap.push( entry_t( ng + Walk_Dist( &w.mean[3 * j], goal ) / WALK_HEUR, j ) );
			}
		}
	}
	return qfalse;
}

static void Walk_Straight( const double start[3], const double target[3], padWay_t &way ) {
	double d = Walk_Dist( start, target );

	for ( int c = 0; c < 2; c++ ) {
		double	f = d > 0 ? ( walkCarrots[c] * WALK_RUN < d ? walkCarrots[c] * WALK_RUN : d ) / d : 0.0;
		double	*out = c ? way.carrot3 : way.carrot1;

		for ( int k = 0; k < 3; k++ ) {
			out[k] = start[k] + ( target[k] - start[k] ) * f;
		}
	}
	way.seconds = d / WALK_RUN;
	way.found = qfalse;
}

// the points and the seconds of each piece between them, then the carrots (walking.py way())
static void Walk_Carrots( const padWalk_t &w, const std::vector<int> &path, size_t from, const double start[3],
	const double target[3], padWay_t &way ) {
	std::vector<const double *>	points;
	std::vector<double>			times;
	size_t						count = path.size() - from;

	points.push_back( start );
	for ( size_t k = from + 1; k < path.size(); k++ ) {
		points.push_back( &w.mean[3 * path[k]] );
	}
	points.push_back( target );
	times.push_back( Walk_Dist( points[0], points[1] ) / WALK_RUN );
	for ( size_t n = 1; n + 1 < count; n++ ) {
		times.push_back( Walk_Cost( w, path[from + n], path[from + n + 1] ) );
	}
	if ( count > 1 ) {
		times.push_back( Walk_Dist( points[points.size() - 2], points[points.size() - 1] ) / WALK_RUN );
	}
	double total = 0.0;
	for ( double t : times ) {
		total += t;
	}
	for ( int c = 0; c < 2; c++ ) {
		double	*out = c ? way.carrot3 : way.carrot1;
		double	acc = 0.0, t = walkCarrots[c];
		size_t	n;

		for ( n = 0; n < times.size(); n++ ) {
			if ( acc + times[n] >= t && times[n] > 0 ) {
				double f = ( t - acc ) / times[n];
				for ( int k = 0; k < 3; k++ ) {
					out[k] = points[n][k] + ( points[n + 1][k] - points[n][k] ) * f;
				}
				break;
			}
			acc += times[n];
		}
		if ( n == times.size() ) {
			for ( int k = 0; k < 3; k++ ) {
				out[k] = points.back()[k];
			}
		}
	}
	way.seconds = total;
	way.found = qtrue;
}

void PadWalk_Way( const padWalk_t &w, const double start[3], const double target[3], padWay_t &way, std::vector<int> *out ) {
	std::vector<int>	own, &path = out ? *out : own;
	double				seconds;

	if ( !PadWalk_Route( w, PadWalk_Nearest( w, start ), PadWalk_Nearest( w, target ), path, seconds ) ) {
		path.clear();
		Walk_Straight( start, target, way );
		return;
	}
	Walk_Carrots( w, path, 0, start, target, way );
}

void PadWalk_Along( const padWalk_t &w, const std::vector<int> &path, const double start[3], const double target[3],
	padWay_t &way ) {
	size_t	best = 0, k;
	double	bestD = 0;

	if ( path.empty() ) {
		Walk_Straight( start, target, way );
		return;
	}
	for ( k = 0; k < path.size() && k < WALK_NEAR; k++ ) {
		double d = Walk_Dist( &w.mean[3 * path[k]], start );
		if ( !k || d < bestD ) {
			best = k;
			bestD = d;
		}
	}
	Walk_Carrots( w, path, best, start, target, way );
}

static float Walk_Clamp( double v ) {
	return (float)( v < -4 ? -4 : v > 4 ? 4 : v );
}

void PadWalk_GoalInputs( int kind, const double origin[3], float yawSin, float yawCos, const padWay_t &way,
	float out[PAD_GOAL_INPUTS] ) {
	int n = 0;

	for ( int k = 0; k < 4; k++ ) {
		out[n++] = kind == k ? 1.0f : 0.0f;
	}
	for ( int c = 0; c < 2; c++ ) {
		const double *p = c ? way.carrot3 : way.carrot1;
		double dx = p[0] - origin[0], dy = p[1] - origin[1], dz = p[2] - origin[2];

		out[n++] = Walk_Clamp( ( dx * yawCos + dy * yawSin ) / WALK_UNIT );
		out[n++] = Walk_Clamp( ( dx * yawSin - dy * yawCos ) / WALK_UNIT );
		out[n++] = Walk_Clamp( dz / WALK_UNIT );
	}
	out[n++] = (float)( way.seconds / WALK_SECONDS < 1.0 ? way.seconds / WALK_SECONDS : 1.0 );
	out[n++] = way.found ? 1.0f : 0.0f;
}

void PadWalk_Command( const padWalk_t &w ) {
	if ( Cmd_Argc() < 7 ) {
		if ( w.loaded ) {
			Com_Printf( "walking map of %s: %i cells, %i moves\n", w.map.c_str(), (int)w.steps.size(), (int)w.outTo.size() );
		} else {
			Com_Printf( "no walking map for %s (walking/<map>.jkpw)\n", w.map.empty() ? "this level" : w.map.c_str() );
		}
		Com_Printf( "ai_padawan_walk x y z x y z: the way from one place to the other, as an AI Padawan is told it\n" );
		return;
	}
	double				a[3], b[3];
	std::vector<int>	path;
	double				seconds;
	padWay_t			way;

	for ( int k = 0; k < 3; k++ ) {
		a[k] = atof( Cmd_Argv( 1 + k ) );
		b[k] = atof( Cmd_Argv( 4 + k ) );
	}
	int na = PadWalk_Nearest( w, a ), nb = PadWalk_Nearest( w, b );
	qboolean found = PadWalk_Route( w, na, nb, path, seconds );
	PadWalk_Way( w, a, b, way );
	Com_Printf( "walk: cells %i %i route %i %i seconds %.9g carrot1 %.9g %.9g %.9g carrot3 %.9g %.9g %.9g left %.9g found %i\n",
		na, nb, found ? 1 : 0, (int)path.size(), seconds, way.carrot1[0], way.carrot1[1], way.carrot1[2],
		way.carrot3[0], way.carrot3[1], way.carrot3[2], way.seconds, way.found ? 1 : 0 );
}
