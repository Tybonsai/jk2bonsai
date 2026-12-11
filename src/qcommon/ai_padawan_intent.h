/*
A master's intent model (kind I1, written by trainer/intent.py): from what a player sees now and did
in the last seconds, a score for "deals damage within 3 seconds", and a working setting that turns
that score into whether the player is in combat. ai_padawan_intent.cpp has the arithmetic; it is the
trainer's, step for step (intent.py inputs(), combat()).
*/
#ifndef AI_PADAWAN_INTENT_H
#define AI_PADAWAN_INTENT_H

#include <string>
#include <unordered_map>
#include <vector>

#include "ai_padawan_obs.h"

#define PAD_INTENT_INPUTS	29
#define PAD_INTENT_MOST		( PAD_INTENT_INPUTS + 20 )	// kind I2: and what perception tells it (ai_padawan_perception.h)
#define PAD_INTENT_HALF		10			// steps in half a second
#define PAD_INTENT_ONE		20			// in a second
#define PAD_INTENT_THREE	60			// in three

typedef struct {
	qboolean			loaded;
	char				name[MAX_QPATH];
	int					width;
	int					inputs;				// PAD_INTENT_INPUTS (kind I1), or PAD_INTENT_MOST (I2: perception's after them)
	char				perception[32];		// kind I2: the id of the perception it was made with
	float				on, off;			// the working setting: combat on at a score of on (or a hit), off under off
	int					hold, release;		// steps: combat stays on at least hold, and goes off after release under off
	std::vector<float>	mean, sd;			// inputs each
	std::vector<float>	w0, b0, w1;			// w0: width rows of inputs; w1: width
	float				b1;
} padIntent_t;

// what a player did in the steps before, for its inputs and its working setting
typedef struct {
	qboolean	have;
	int			lastTime;					// the game's time of its last step
	int			steps;						// steps since its stretch of play began (a gap of more than two steps begins one)
	float		near[PAD_INTENT_HALF];		// the nearest enemy's distance in its last steps (a ring)
	qboolean	hadNear[PAD_INTENT_HALF];
	qboolean	dealt[PAD_INTENT_THREE];	// whether it dealt damage, in its last steps (a ring)
	float		taken[PAD_INTENT_THREE];	// the health and shields it lost
	int			prevDealt;
	float		prevLife;
	int			sinceDealt, sinceTaken;		// steps
	qboolean	combat;
	int			held, low;
	// its goals model's (ai_padawan_goals.h): steps since it knew of an enemy, the goal and the steps it has had it
	int			sinceKnown;
	int			goal, goalHeld;
} padIntentMemory_t;

/*
A padawan's own tuning of its intent model of kind I2 (its line's "iv", the Customize screen's sliders; they tune the
intent, never the senses): how high a threat (perception's chance that a player damages it within a second) makes it
fight whatever its master would do (above 1: never), how much its master's habits count against the threat (1: all,
as learnt; 0: the threat alone), and how long combat holds and how long it takes to end (steps; -1: the model's own).
Its line holds "<threat>,<habits>,<hold>,<release>": percents, then tenths of a second or "-".
*/
typedef struct {
	float	threat, habits;
	int		hold, release;
} padIntentTune_t;

extern const char *const	padIntentInputs[PAD_INTENT_INPUTS];

// a network file's tensors by name: shape, numbers
typedef std::unordered_map<std::string, std::pair<std::vector<int>, std::vector<float>>> padTensors_t;

// a kind I1 file: whether it is one this engine can use (why not, if not)
qboolean	PadIntent_Parse( padIntent_t &m, const byte *data, int len, std::string &why );
// an intent model from a network file's header and tensors: those named with prefix (a padawan's file holds
// its intent model as "intent.": header lines intent.on ..., tensors intent.mean ...); "" for a kind I1 file
qboolean	PadIntent_Take( padIntent_t &m, const std::string &header, const char *prefix, padTensors_t &all, std::string &why );
// one step of a player's play: its inputs (x, PAD_INTENT_INPUTS numbers) and whether it was hit in the
// last second; time is the game's time of the step (memory is moved on)
qboolean	PadIntent_Inputs( padIntentMemory_t &memory, const padObs_t &o, int time, float *x );
// x: its inputs (m.inputs of them: kind I2's perception's after I1's)
float		PadIntent_Score( const padIntent_t &m, const float *x );
// the working setting, moved on a step: whether it is in combat now (tune: a padawan's own, for kind I2; x its inputs)
qboolean	PadIntent_Combat( const padIntent_t &m, padIntentMemory_t &memory, float score, qboolean hit,
	const padIntentTune_t *tune = NULL, const float *x = NULL );
// a line's "iv" as a tuning (qfalse: it has none, or none that is one: the model as learnt)
qboolean	PadIntent_Tune( const char *iv, padIntentTune_t &tune );

#endif
