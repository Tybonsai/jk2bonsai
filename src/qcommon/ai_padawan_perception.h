/*
Perception (kind P1, written by trainer/perception_model.py; docs/ai-padawan.md "Version 4"): what every AI Padawan of
version 4 understands of a step, the same network for all of them. From the step's observation (version 4: its own
numbers, the depth view and the ground probe, the things round it) and a memory of each player in the game (kept by
client number, emptied when the game starts, never written anywhere), it gives an encoding of its own state, of the
depth view and of each thing, the memory of each player there, what each player will do in the next half second and
whether it will damage this one, and what the world holds (a fall, room to run, a floor only a Force jump reaches).
ai_padawan_perception.cpp has the arithmetic; it is the trainer's, step for step.
*/
#ifndef AI_PADAWAN_PERCEPTION_H
#define AI_PADAWAN_PERCEPTION_H

#include <string>
#include <vector>

#include "ai_padawan_obs.h"
#include "ai_padawan_intent.h"		// (padTensors_t)

#define PAD_PERC_S			128			// its own state's encoding
#define PAD_PERC_V			64			// the depth view's
#define PAD_PERC_E			64			// a thing's
#define PAD_PERC_M			64			// a player's memory
#define PAD_PERC_CLIENTS	32
#define PAD_PERC_MOVES		9			// where a player moves: 8 ways round (against the observer's facing) or stays
#define PAD_PERC_PRED		( PAD_PERC_MOVES + 6 )	// then: attack, block, jump, force, threat 1 s, threat 3 s
#define PAD_PERC_WORLD		11			// falls to death in 1 s, height change in 1 s, room 8 ways, a Force-only floor
#define PAD_PERC_REL		2			// (kind P2) what a player's memory also hears: it hurt this one, this one hit it
#define PAD_PERC_ATT		64			// (kind P2) what a player's slot makes of the others there (attention)
#define PAD_PERC_INPUTS		20			// what it tells an intent model of kind I2 (trainer: PERCEPTION_INPUTS)
// what a mode of a padawan of kind A4 reads in place of what a bot sees (trainer: perceived_spec): its own numbers
// (s, v, the world's chances and height change) and each thing's (e, m, what that player does next as chances)
#define PAD_PERC_SELF		( PAD_PERC_S + PAD_PERC_V + PAD_PERC_WORLD )
#define PAD_PERC_ENT		( PAD_PERC_E + PAD_PERC_M + PAD_PERC_PRED )

typedef struct {
	int					in, out;
	std::vector<float>	w, b;
} padPercLinear_t;

typedef struct {
	qboolean			loaded;
	char				name[MAX_QPATH];
	char				id[32];				// its header's id: which perception a padawan's file was made with
	unsigned			spec;				// the version of what a bot sees it reads (its hash)
	int					embDim[T_COUNT];
	std::vector<float>	emb[T_COUNT];
	int					ownIn, entIn;
	padPercLinear_t		self0, self1, view0, view1, ent0, ent1, pred0, pred1, world0, world1;
	std::vector<float>	wih, whh, bih, bhh;	// the players' memory, a GRU of PAD_PERC_M from PAD_PERC_E + rel + 1
	// kind P2 (perception goal, docs/ai-padawan.md section 14): the memory hears what passed between a player and this
	// one (rel numbers), and each slot's predictions read attention over the other slots there and the depth view
	int					rel;				// 0 (P1) or PAD_PERC_REL
	qboolean			attend;
	qboolean			fight;				// (P3) it reads version 5's fight
	padPercLinear_t		attQ, attK, attV;
	qboolean			dzSplit;			// (P2) world1 has a 12th answer: whether the height changes; the 2nd is how much
} padPerception_t;

// what one player's perception remembers between steps: a memory of each client, and whether that client has been
// seen in this game
typedef struct {
	float		mem[PAD_PERC_CLIENTS][PAD_PERC_M];
	qboolean	known[PAD_PERC_CLIENTS];
} padPercState_t;

// what it understood of a step
typedef struct {
	float		s[PAD_PERC_S], v[PAD_PERC_V];
	float		e[PAD_SLOTS][PAD_PERC_E], m[PAD_SLOTS][PAD_PERC_M];
	float		pred[PAD_SLOTS][PAD_PERC_PRED];		// logits
	float		world[PAD_PERC_WORLD];				// logits (height change: in 128 units)
	int			who[PAD_SLOTS];						// the client of each slot that is a player, -1 otherwise
} padSeen_t;

extern const char *const	padPerceptionInputs[PAD_PERC_INPUTS];

qboolean	PadPerception_Parse( padPerception_t &p, const byte *data, int len, std::string &why );
void		PadPerception_Clear( padPercState_t &st );
// one step of a player: o of version 4; st is moved on
void		PadPerception_Step( const padPerception_t &p, const padObs_t &o, padPercState_t &st, padSeen_t &out );
// what a mode of kind A4 reads of the step (as the trainer's perceive_parts)
void		PadPerception_Perceived( const padSeen_t &seen, float *self, float ( *ent )[PAD_PERC_ENT] );
// its numbers for an intent model of kind I2 (after I1's), as the trainer's features()
void		PadPerception_Inputs( const padSeen_t &seen, const padObs_t &o, float *x );

// a network file's header and tensors (a JKPN file); qfalse and why if it is not one
qboolean	PadNetFile_Read( const byte *data, int len, std::string &header, padTensors_t &all, std::string &why );

#endif
