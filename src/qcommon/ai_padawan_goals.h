/*
A master's goals (kind G1, written by trainer/goals.py; in a padawan's file as its "goals." part): what it is
doing when it is not fighting, and whether it breaks off a fight. ai_padawan_goals.cpp has the arithmetic, the
trainer's step for step (goals.py extra_inputs(), choose()).
*/
#ifndef AI_PADAWAN_GOALS_H
#define AI_PADAWAN_GOALS_H

#include "ai_padawan_intent.h"

// a goal (goals.py GOALS): the first four are the navigation specialist's, idle its copy's, combat its combat
// specialist's
enum { PG_HUNT, PG_ESCAPE, PG_ITEM, PG_ROAM, PG_IDLE, PG_COMBAT, PG_COUNT };
#define PAD_GOALS			5				// the goals a goals model chooses among (not combat)
#define PAD_GOALS_EXTRA		6				// its inputs besides the intent model's
#define PAD_GOALS_INPUTS	( PAD_INTENT_INPUTS + PAD_GOALS_EXTRA )

typedef struct {
	qboolean			loaded;
	int					width;
	std::vector<float>	mean, sd;			// PAD_GOALS_INPUTS each
	std::vector<float>	w0, b0, w1, b1;		// w0: width rows of PAD_GOALS_INPUTS; w1: PAD_GOALS + 1 rows of width
	float				bias[PAD_GOALS];
	float				escapeOn;
	int					hold;				// steps
} padGoals_t;

extern const char *const	padGoalsExtra[PAD_GOALS_EXTRA];

// the goals model in a network file's header and tensors, named with prefix ("goals.")
qboolean	PadGoals_Take( padGoals_t &m, const std::string &header, const char *prefix, padTensors_t &all, std::string &why );
// a step's inputs (after PadIntent_Inputs made the intent model's, x): the intent model's and its own
void		PadGoals_Inputs( padIntentMemory_t &memory, const padObs_t &o, const float *x, float *in );
// the working setting, moved on a step: the goal now (PG_*), from the inputs and whether it is in combat
int			PadGoals_Choose( const padGoals_t &m, padIntentMemory_t &memory, const float *in, qboolean combat );

#endif
