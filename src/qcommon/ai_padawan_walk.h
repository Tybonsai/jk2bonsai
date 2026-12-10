/*
AI Padawans: walking maps, where players went on a map, for finding the way to a place out of sight
(ai_padawan_walk.cpp; trainer/walking.py makes them and finds a route the same way).
*/
#ifndef AI_PADAWAN_WALK_H
#define AI_PADAWAN_WALK_H

#include <string>
#include <unordered_map>
#include <vector>

#include "ai_padawan_obs.h"			// (PAD_GOAL_INPUTS: the navigation specialist's goal inputs, walking.py GOAL_INPUTS)

typedef struct {
	std::string								map;
	qboolean								loaded;
	std::vector<int>						cell;			// cx cy cz of each row
	std::vector<double>						mean;			// x y z of each row
	std::vector<double>						steps, people, seen;
	std::unordered_map<long long, int>		row;
	std::vector<int>						outStart;		// each row's moves: outTo/outCost[outStart[i] .. outStart[i+1])
	std::vector<int>						outTo;
	std::vector<double>						outCost;		// seconds
	std::vector<char>						outAir;			// the move is through the air (a jump or a drop)
	std::vector<char>						high;			// a row reached by a jump up (48 units or more)
	std::vector<char>						forceHigh;		// ... one only a Force jump reaches (WALK_FORCE_RISE or more)
	std::vector<int>						vantage;		// the rows stood in 1 s or more, most enemies in sight first
} padWalk_t;

typedef struct {
	double		carrot1[3], carrot3[3];	// the points about 1 and 3 seconds along the route
	double		seconds;				// left along it
	qboolean	found;					// qfalse: no route, the carrots on the straight line
} padWay_t;

qboolean	PadWalk_Load( padWalk_t &w, const char *map );			// walking/<map>.jkpw of the AI Padawans' folder
double		PadWalk_Sight( const padWalk_t &w, int row );			// enemies in sight there, on average
int			PadWalk_Nearest( const padWalk_t &w, const double p[3] );
qboolean	PadWalk_Route( const padWalk_t &w, int a, int b, std::vector<int> &path, double &seconds );
// (path: the route found, empty if none)
void		PadWalk_Way( const padWalk_t &w, const double start[3], const double target[3], padWay_t &way,
				std::vector<int> *path = NULL );
// along a route already found (from its first row): the way from where it is now, without searching again
void		PadWalk_Along( const padWalk_t &w, const std::vector<int> &path, const double start[3], const double target[3],
				padWay_t &way );
void		PadWalk_GoalInputs( int kind, const double origin[3], float yawSin, float yawCos, const padWay_t &way,
				float out[PAD_GOAL_INPUTS] );
void		PadWalk_Command( const padWalk_t &w );				// ai_padawan_walk [x y z x y z]

#endif
