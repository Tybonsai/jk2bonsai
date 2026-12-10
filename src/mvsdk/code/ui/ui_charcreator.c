// ui_charcreator.c
//
// The character creator.
//
// A created character is the player model cc_<parts> with the skin <colours>:
//	<parts>		two-character part ids, one per slot in the order of ccSlotNames ("00": nothing). The
//				engine joins the parts into one model when it is loaded (src/qcommon/char_composite.cpp).
//	<colours>	"default", or the colour code: three characters per chosen colour, the channel (0-j:
//				helmet, torso, arms, legs, boots times Primary, Secondary, Tertiary, Visor; k: hair)
//				and the palette index in base 36; l: skin tone, m: eye colour. The renderer colours the parts with it
//				(src/renderer/tr_charcolors.cpp). Channels not named keep the part's own colour.
//
// How it works:
//	- eyebrows and facial hair are styles; each head has its own mesh of a style, so the part worn is
//	  the style's mesh for the chosen head;
//	- an outfit piece can take over other slots (a torso that brings its own arms, legs with their
//	  boots, a helmet that hides the hair): ui/ccrules.txt lists them, and such a slot shows what it
//	  wears and cannot be changed while the piece is worn;
//	- a piece is worn as another mesh when the character has what the piece's rule asks for
//	  (trousers cut for a long torso under one, armour without its neck seal on some species,
//	  goggles lower down under hair that leaves the forehead no room): ccrules.txt "if" lines;
//	- pieces worn only with the piece that brings them are not listed on their own, and
//	  gloves and boots are listed only where they reach the sleeve or the trouser leg (CC_Fits);
//	- the helmet slot is two rows: helmets, which cover the hair, and headwear worn with it;
//	- every outfit slot has four colour channels, each the piece's own colour or one from the
//	  palette; a piece offers the channels it has (ui/ccparts.txt); hair has one colour;
//	- a species (ui/ccspecies.txt) has its heads, or wears the human ones; per head
//	  the hairstyles it may wear (human hairstyles only on the human player heads,
//	  a named character's head only its own hair) and its own part (slot feat: horns, antennae,
//	  head tails); its skin tones and eye colours; eyebrows and facial hair only if it has them.
//
// Files (a parts package brings them): ui/ccparts.txt, ui/ccrules.txt, ui/ccpalette.txt,
// ui/ccspecies.txt, models/players/_ccparts/defaults.cfg.
// The menu (the menu model's screen cc_creator, ui/jk2mv/model/creator.txt) drives this file with "uiScript charCreator <command>", shows
// the cvars ui_cc_* and the ownerdraws: 290 the preview (drag it to turn the character), 291 the
// palette, 292-295 the swatches of the four channels, 296 the hair colour's swatch.

#include "ui_local.h"
#include "../ghoul2/g2.h"

#define CC_MAX_PARTS		2048		// (1,125 since the feminine heads' eyebrows: at 1,100 the last were lost)
#define CC_MAX_STYLES		64
#define CC_MAX_RULES		512
#define CC_MAX_VARIANTS		128
#define CC_MAX_CONDITIONS	4
#define CC_NO_FIT			10000		// a part without a measured fit
#define CC_FIT_SLACK		2			// hundredths a glove's top edge may lie past a sleeve's end and still meet it
#define CC_MAX_COLOURS		512
#define CC_MAX_FAMILIES		32
#define CC_NUM_SLOTS		11
#define CC_MAX_SPECIES		16
#define CC_MAX_SPECIES_HEADS 64
#define CC_MAX_GROUPS		64
#define CC_SPECIES_FILE		"ui/ccspecies.txt"
#define CC_DETAILS			4			// the detail palette: horn, marking and tattoo colours
#define CC_MAKEUP			5			// the makeup colours
#define CC_COSMETICS		6			// eyeliner, eyeshadow, lipstick, freckles, scar, vitiligo (human heads)
#define CC_NUM_TARGETS		6			// colour targets: helmet, torso, arms, legs, boots, hair
#define CC_CHANNELS			4
#define CC_MAX_ENTRIES		12			// colours a skin name can carry: models/players/_cc/<code>.skin < 64
#define CC_LIST_FILE		"ui/ccparts.txt"
#define CC_DEFAULTS_FILE	"models/players/_ccparts/defaults.cfg"
#define CC_RULES_FILE		"ui/ccrules.txt"
#define CC_PALETTE_FILE		"ui/ccpalette.txt"
#define CC_ANIM_FILE		"models/players/_humanoid/animation.cfg"
#define CC_SKELETON_FILE	"models/players/_humanoid/skeleton.cfg"	// a mod's second skeleton: its name, its standing idle
#define CC_PORTRAIT_BACK	"models/players/_ccparts/portrait_bg"	// the wall behind JK2's own portraits
#define CC_PREVIEW_SKIN		"models/players/_cc/preview.skin"

enum { S_HEAD, S_HAIR, S_HELM, S_TORS, S_ARMS, S_LEGS, S_BOOT, S_PACK, S_BROW, S_BEARD, S_FEAT };

// a species as the parts package offers it (ui/ccspecies.txt): its heads, per head the hairstyles
// and the species' own part (horns, antennae, head tails) it may wear, its skin tones and eye colours
typedef struct {
	char	key[16];
	char	label[24];
	char	feature[16];				// title of its own part, "-" for none
	char	flags[8];					// b eyebrows, f facial hair, n own part can be none, t needs a tone
	int		numHeads;
	char	heads[CC_MAX_SPECIES_HEADS][3];
	int		hairGroup[CC_MAX_SPECIES_HEADS];	// index into ccGroups, -1 none
	int		featGroup[CC_MAX_SPECIES_HEADS];
	char	headFlags[CC_MAX_SPECIES_HEADS][6];	// what the head takes: b eyebrows, f facial hair, t a skin
												// tone and makeup, e an eye colour ("" everything)
	int		defaultTone;				// the tone a new character starts with, -1 the first
	int		numTones, numEyes;
	short	tones[160];
	short	eyes[64];
	int		numHorns;
	short	horns[16];					// horn colours (detail palette)
	int		helmGroup;					// its own helmets, the only ones it wears; -1 the general ones
	char	patternTitle[2][20];		// 0 the head's patterns (markings, tattoos), 1 its own part's (head tails)
	int		numPatterns[2], numPatternColours[2];
	short	patterns[2][80];			// mark_<n>
	char	patternFor[2][80][3];		// the own part a pattern is drawn for ("" any)
	short	patternColours[2][48];
} ccSpecies_t;

typedef struct {
	char	id[3];
	int		slot;
	char	label[32];
	int		channels;					// colour channels it offers, a bit each
	char	head[3];					// eyebrows and facial hair: the head it fits
	qboolean female;					// has a female-body version (<id>_f.glm): outfits, heads
	qboolean open;						// a torso that leaves the neck's base open (the bare one, round and V
										// necks): the head's skirt (<head>_k.glm) is worn under it
	qboolean cloth;						// ... and has no skin of its own: the skirt set in up to its rim (<head>_c.glm)
	qboolean bare;						// ... and is skin alone (the bare torso): the skirt fitted to its edge (<head>_b.glm)
	qboolean longTorso;					// a long torso: trousers are worn in their cut for one (variants)
	qboolean noGoggles;					// a hairstyle that leaves the forehead no room for goggles
	qboolean keepsHair;					// headwear the hair is worn with: a mask, goggles, a headband
	qboolean unlisted;					// not offered on its own: worn with the piece that brings it, or as
										// another piece's variant
	qboolean thumb;						// a picture of it is in the package (thumb_<id>.jpg)
	int		fit;						// hundredths along the forearm or the calf (0 elbow or knee, 100 wrist or
										// ankle): where a torso's sleeve or a trouser leg ends, where a glove or a
										// boot begins; CC_NO_FIT without
} ccPart_t;

typedef struct {
	char	id[3];
	int		slot;
	char	other[3];					// "00": the slot wears nothing
} ccRule_t;

// a part worn as another mesh while every condition holds (ccrules.txt "<id> if <other> <conditions>"):
// long (a long torso is worn), nogoggles (the hairstyle leaves the forehead no room), sp=<species>|...
typedef struct {
	char	id[3];
	char	other[3];
	char	cond[CC_MAX_CONDITIONS][64];
	int		numCond;
} ccVariant_t;

typedef struct {
	vec3_t	rgb;						// linear
	int		family;
	char	label[24];
} ccColour_t;

typedef struct {
	char	label[24];
	int		first, count;
} ccFamily_t;

static const char *ccSlotNames[CC_NUM_SLOTS] = { "head", "hair", "helm", "tors", "arms", "legs", "boot", "pack", "brow", "beard", "feat" };
static const char *ccSlotTitles[CC_NUM_SLOTS] = { "HEAD", "HAIR", "HELMET", "TORSO", "ARMS", "LEGS", "BOOTS", "PACK", "EYEBROWS", "FACIAL HAIR", "FEATURE" };
// slots a character cannot be without: there is no body under the outfit
static const qboolean ccSlotRequired[CC_NUM_SLOTS] = { qtrue, qfalse, qfalse, qtrue, qtrue, qtrue, qtrue, qfalse, qfalse, qfalse, qfalse };
// what a new character wears, per slot: a part's id, or a style's name (eyebrows, facial hair); and the
// head whose skirt of chest skin a head without one of its own wears. Both from CC_DEFAULTS_FILE.
static char			ccSlotDefault[CC_NUM_SLOTS][32];
static char			ccSkirtHead[3];
// the order in which worn pieces take over other slots
static const int ccRuleOrder[] = { S_HELM, S_TORS, S_LEGS, S_ARMS, S_BOOT, S_PACK };
static const int ccTargetSlot[CC_NUM_TARGETS] = { S_HELM, S_TORS, S_ARMS, S_LEGS, S_BOOT, S_HAIR };
static const char *ccChannelNames[CC_CHANNELS] = { "PRIMARY", "SECONDARY", "TERTIARY", "VISOR" };

static ccPart_t		ccParts[CC_MAX_PARTS];
static int			ccNumParts;
static int			ccSlotParts[CC_NUM_SLOTS][CC_MAX_PARTS];	// indices into ccParts
static int			ccSlotCount[CC_NUM_SLOTS];
static char			ccStyles[CC_NUM_SLOTS][CC_MAX_STYLES][32];	// eyebrows and facial hair
static int			ccStyleCount[CC_NUM_SLOTS];
static ccRule_t		ccRules[CC_MAX_RULES];
static int			ccNumRules;
static ccVariant_t	ccVariants[CC_MAX_VARIANTS];
static int			ccNumVariants;
static ccColour_t	ccPalette[6][CC_MAX_COLOURS];				// 0 outfit, 1 hair, 2 skin tones, 3 eye colours,
static int			ccPaletteCount[6];							// 4 details: horn, marking and tattoo colours, 5 makeup
static ccFamily_t	ccFamilies[6][CC_MAX_FAMILIES];
static int			ccFamilyCount[6];
static ccSpecies_t	ccSpeciesList[CC_MAX_SPECIES];
static int			ccNumSpecies;
static char			ccGroupNames[CC_MAX_GROUPS][8];
static char			ccGroups[CC_MAX_GROUPS][256];				// part ids, two characters each
static int			ccNumGroups;
static qboolean		ccLoaded;

// the choice
static int			ccChoice[CC_NUM_SLOTS];		// index into ccSlotParts[slot] (styles for brow, beard); -1 none
static int			ccColour[CC_NUM_TARGETS][CC_CHANNELS];	// palette index, -1 the part's own
static int			ccTarget = 1, ccChannel;	// what the palette colours
static int			ccFamily[6];				// the palette's page
static int			ccHornColour = -1;			// detail palette, -1 the horns' own
static int			ccPattern[2] = { -1, -1 };	// 0 the head's pattern (mark_<n>), 1 the own part's; -1 none
static int			ccPatternColour[2] = { -1, -1 };	// their colours (detail palette)
static int			ccCosmetic[CC_COSMETICS] = { -1, -1, -1, -1, -1, -1 };	// eyeliner, eyeshadow, lipstick, freckles,
static int			ccCosmeticColour[3] = { 0, 0, 0 };	// scar, vitiligo: an option, -1 none; makeup colours of the first three
static int			ccCosmeticCount[CC_COSMETICS];		// options per layer (ui/ccspecies.txt x lines)
static int			ccSkinTone = -1;			// index into the skin tones, -1 the head's own skin
static int			ccEyeColour = -1;			// index into the eye colours, -1 the head's own eyes
static int			ccGender;					// 0 masculine, 1 feminine: the female body's outfits and heads, the
												// feminine faces, a female voice ("f" after the parts in the model name)
static int			ccSpecies;					// index into ccSpeciesList (not in the model name: worked out
												// from the species' own part, the tone or the head)

// what is worn, worked out from the choice
static char			ccWorn[CC_NUM_SLOTS][3];
static int			ccLockedBy[CC_NUM_SLOTS];	// slot that took this one over, -1

static void			*ccGhoul2;
static qhandle_t	ccPreviewSkin;
static char			ccShownCode[2 * CC_NUM_SLOTS + 2];
static int			ccIdleFirst, ccIdleCount;
static float		ccIdleFps;
static char			ccSkeletonName[MAX_QPATH];	// as a model's file names the second skeleton, lower case
static int			ccCapture;					// portrait draws left until it is captured (apply), 0: none wanted
static int			ccCaptureTime;				// when it was asked for: an old wish is dropped
static qboolean		ccCloseAfter;				// the menu closes once the portrait is taken (the APPLY button)
static qboolean		ccClosePending;				// ... which is now: at the start of the next frame's preview
static qboolean		ccShut;						// closed: nothing more is drawn until it opens again
static char			ccCaptureModel[MAX_QPATH];	// "cc_<code>/<skin>": whose portrait it is
static float		ccYaw = 160.0f;
#define CC_PORTRAIT_YAW		158.0f		// turned a little, as JK2's portraits are
#define CC_PORTRAIT_RANGE	44.0f		// with the 20 degree view: about 15.5 units from top to bottom
#define CC_PORTRAIT_HEIGHT	31.6f
static qboolean		ccDragging;
static float		ccDragX;
static float		ccZoom, ccZoomTarget;		// 0 the whole character .. 1 the face (mouse wheel)
static int			ccZoomTime;
static rectDef_t	ccPreviewRect;				// where the preview was last drawn, and when
static int			ccPreviewDrawn;
static qboolean		ccMouseWasDown[8];
static qboolean		ccSimMouse;					// "charCreator mouse x y down": the tests' mouse
static float		ccSimX, ccSimY;
static qboolean		ccSimDown;

// The PHYSICS tab: the preview plays a chosen animation, the renderer simulates the worn pieces' cloth
// and hair on it (tr_clothphys.cpp) with the settings on the tab's sliders (the r_cloth_* cvars of the
// piece being edited), a click on the preview picks the piece under it, and that piece is outlined.
#define CC_ANIMS_FILE	"ui/ccanims.txt"		// "<label>" <kind> <speed> <clip>[/<clip without the new animations>] ... per line
#define CC_MAX_ANIMS	16
#define CC_ANIM_CLIPS	3
#define CC_ANIM_PLACE	0		// in place
#define CC_ANIM_TRAVEL	1		// travelling forwards at `speed` units a second (the cloth feels its start and stop)
#define CC_ANIM_JUMP	2		// a jump: its clip, the air, the landing, rising and falling as in the game
#define CC_ANIM_FORCE	3		// ... held, with Force jump 3: 384 units up
typedef struct {
	char	label[24];
	int		kind;
	float	speed;
	int		numClips;
	char	clip[CC_ANIM_CLIPS][40];
	int		first[CC_ANIM_CLIPS], count[CC_ANIM_CLIPS];
	float	fps[CC_ANIM_CLIPS];
} ccAnim_t;
static ccAnim_t		ccAnims[CC_MAX_ANIMS];
static int			ccNumAnims;
static qboolean		ccPhysTab;					// the tab is open
static int			ccAnim;						// the animation chosen
static int			ccAnimSeg;					// its clip playing, or -1: back in the idle (played once, not looping)
static int			ccAnimSegStart;				// when that clip began
static int			ccAnimLast;					// the last frame's time
static int			ccAnimGen = -1;				// the preview (ccPreviewGen) the clip was started on
static int			ccPreviewGen;				// counts the preview's rebuilds
static int			ccModelCount;				// models in the preview's Ghoul2 instance
static vec3_t		ccTravel;					// where the character would be by now (r_clothTravel)
static float		ccJumpUp;					// a jump: its speed upwards
static qboolean		ccJumpHeld, ccJumpAir;
static int			ccSelSlot = -1;				// the slot of the piece selected (outlined), -1: none
static char			ccPhysKey[16];				// r_clothItem as last seen
static char			ccOutlineSet[48];			// r_partOutline as last set
static float		ccPressX, ccPressY;			// where the mouse went down on the preview
static qboolean		ccPressMoved;				// ... and whether it has moved since: a drag, not a click
static int			ccPickWait;					// frames an asked pick (r_partPick) is still waited for
static void			CC_LoadAnims( void );

static char			ccFileBuffer[196608];		// animation.cfg is over 50 KB

static const char	*ccDigits = "0123456789abcdefghijklmnopqrstuvwxyz";

static int CC_SlotByName( const char *name ) {
	int i;

	for ( i = 0; i < CC_NUM_SLOTS; i++ ) {
		if ( !Q_stricmp( name, ccSlotNames[i] ) ) {
			return i;
		}
	}
	return -1;
}

static qboolean CC_IsStyleSlot( int slot ) {
	return (qboolean)( slot == S_BROW || slot == S_BEARD );
}

static int CC_ReadWholeFile( const char *path ) {
	fileHandle_t	f;
	int				len;

	len = trap_FS_FOpenFile( path, &f, FS_READ );
	if ( !f ) {
		return 0;
	}
	if ( len <= 0 || len >= (int)sizeof( ccFileBuffer ) ) {
		trap_FS_FCloseFile( f );
		return 0;
	}
	trap_FS_Read( ccFileBuffer, len, f );
	ccFileBuffer[len] = 0;
	trap_FS_FCloseFile( f );
	return len;
}

static void CC_SkipLine( const char **p ) {
	while ( **p && **p != '\n' ) {
		( *p )++;
	}
}

static const char *CC_LineToken( const char **text );

/*
models/players/_ccparts/defaults.cfg, which a parts package brings:
	wear <slot> <part id, or "style name" for eyebrows and facial hair>		what a new character wears
	skirt <head id>		the head whose skirt of chest skin a head without one of its own wears
Without it a new character wears the first piece of every slot it cannot be without.
*/
static void CC_LoadDefaults( void ) {
	const char	*text;
	char		*token;
	int			i;

	memset( ccSlotDefault, 0, sizeof( ccSlotDefault ) );
	ccSkirtHead[0] = 0;
	if ( !CC_ReadWholeFile( CC_DEFAULTS_FILE ) ) {
		return;
	}
	text = ccFileBuffer;
	while ( ( token = COM_ParseExt( &text, qtrue ) )[0] ) {
		if ( !Q_stricmp( token, "wear" ) ) {
			token = COM_ParseExt( &text, qfalse );
			for ( i = 0; i < CC_NUM_SLOTS && Q_stricmp( token, ccSlotNames[i] ); i++ ) {
			}
			token = COM_ParseExt( &text, qfalse );
			if ( i < CC_NUM_SLOTS ) {
				Q_strncpyz( ccSlotDefault[i], token, sizeof( ccSlotDefault[i] ) );
			}
		} else if ( !Q_stricmp( token, "skirt" ) ) {
			Q_strncpyz( ccSkirtHead, COM_ParseExt( &text, qfalse ), sizeof( ccSkirtHead ) );
		}
	}
}

/*
ui/ccparts.txt, one part per line:  <id> <slot> <covers> <has thumbnail> "<label>" <channels> <head>
<marks> <fit>
marks: f a female version, o an open torso (c: without skin of its own), l a long torso, g a hairstyle without
room for goggles, k headwear that keeps the hair, x not listed on its own; "-" none. fit: see ccPart_t, "-" none.
*/
static void CC_LoadParts( void ) {
	const char	*text;
	char		*token;
	int			i;

	ccNumParts = 0;
	memset( ccSlotCount, 0, sizeof( ccSlotCount ) );
	memset( ccStyleCount, 0, sizeof( ccStyleCount ) );
	if ( !CC_ReadWholeFile( CC_LIST_FILE ) ) {
		Com_Printf( S_COLOR_YELLOW "Custom Character: %s not found\n", CC_LIST_FILE );
		return;
	}
	text = ccFileBuffer;
	while ( ccNumParts < CC_MAX_PARTS ) {
		ccPart_t	*part = &ccParts[ccNumParts];

		token = COM_ParseExt( &text, qtrue );
		if ( !token[0] ) {
			break;
		}
		Q_strncpyz( part->id, token, sizeof( part->id ) );
		part->slot = CC_SlotByName( COM_ParseExt( &text, qfalse ) );
		COM_ParseExt( &text, qfalse );		// covers
		part->thumb = (qboolean)( atoi( COM_ParseExt( &text, qfalse ) ) != 0 );
		Q_strncpyz( part->label, COM_ParseExt( &text, qfalse ), sizeof( part->label ) );
		part->channels = atoi( COM_ParseExt( &text, qfalse ) );
		Q_strncpyz( part->head, COM_ParseExt( &text, qfalse ), sizeof( part->head ) );
		token = (char *)CC_LineToken( &text );		// f: a female version, o: an open torso
		part->female = (qboolean)( strchr( token, 'f' ) != NULL );
		part->open = (qboolean)( strchr( token, 'o' ) != NULL );
		part->cloth = (qboolean)( strchr( token, 'c' ) != NULL );
		part->bare = (qboolean)( strchr( token, 'b' ) != NULL );
		part->longTorso = (qboolean)( strchr( token, 'l' ) != NULL );
		part->noGoggles = (qboolean)( strchr( token, 'g' ) != NULL );
		part->keepsHair = (qboolean)( strchr( token, 'k' ) != NULL );
		part->unlisted = (qboolean)( strchr( token, 'x' ) != NULL );
		token = (char *)CC_LineToken( &text );
		part->fit = token[0] && ( token[0] != '-' || token[1] ) ? atoi( token ) : CC_NO_FIT;
		CC_SkipLine( &text );
		if ( part->slot < 0 || strlen( part->id ) != 2 ) {
			continue;
		}
		if ( ccNumParts == CC_MAX_PARTS - 1 ) {
			Com_Printf( S_COLOR_YELLOW "Character creator: %s fills the %i parts the list holds: any more are left out\n",
				CC_LIST_FILE, CC_MAX_PARTS );
		}
		ccSlotParts[part->slot][ccSlotCount[part->slot]++] = ccNumParts;
		if ( CC_IsStyleSlot( part->slot ) ) {
			for ( i = 0; i < ccStyleCount[part->slot] && Q_stricmp( ccStyles[part->slot][i], part->label ); i++ ) {
			}
			if ( i == ccStyleCount[part->slot] && i < CC_MAX_STYLES ) {
				Q_strncpyz( ccStyles[part->slot][ccStyleCount[part->slot]++], part->label, 32 );
			}
		}
		ccNumParts++;
	}
}

/*
ui/ccrules.txt, the outfit rules:
	<id> <slot> <id worn there, or 00>		a slot the part takes over
	<id> if <id worn instead> <conditions>	the part's other mesh while every condition holds
*/
static void CC_LoadRules( void ) {
	const char *text;

	ccNumRules = ccNumVariants = 0;
	if ( !CC_ReadWholeFile( CC_RULES_FILE ) ) {
		return;
	}
	text = ccFileBuffer;
	while ( ccNumRules < CC_MAX_RULES ) {
		ccRule_t	*rule = &ccRules[ccNumRules];
		char		*token = COM_ParseExt( &text, qtrue );

		if ( !token[0] ) {
			break;
		}
		Q_strncpyz( rule->id, token, sizeof( rule->id ) );
		token = (char *)CC_LineToken( &text );
		if ( !Q_stricmp( token, "if" ) ) {
			ccVariant_t	entry;

			memset( &entry, 0, sizeof( entry ) );
			Q_strncpyz( entry.id, rule->id, sizeof( entry.id ) );
			Q_strncpyz( entry.other, CC_LineToken( &text ), sizeof( entry.other ) );
			while ( ( token = (char *)CC_LineToken( &text ) )[0] ) {
				if ( entry.numCond < CC_MAX_CONDITIONS ) {
					Q_strncpyz( entry.cond[entry.numCond], token, sizeof( entry.cond[0] ) );
				}
				entry.numCond++;				// one too many to hold: never met (CC_VariantHolds)
			}
			CC_SkipLine( &text );
			if ( ccNumVariants < CC_MAX_VARIANTS && strlen( entry.id ) == 2 && strlen( entry.other ) == 2 ) {
				ccVariants[ccNumVariants++] = entry;
			}
			continue;
		}
		rule->slot = CC_SlotByName( token );
		Q_strncpyz( rule->other, CC_LineToken( &text ), sizeof( rule->other ) );
		CC_SkipLine( &text );
		if ( rule->slot >= 0 && strlen( rule->id ) == 2 && strlen( rule->other ) == 2 ) {
			ccNumRules++;
		}
	}
}

/*
ui/ccpalette.txt:  <o|h> <index> <r> <g> <b> "<family>" "<name>", in palette order
*/
static void CC_LoadPalette( void ) {
	const char	*text;
	int			p, i;

	memset( ccPaletteCount, 0, sizeof( ccPaletteCount ) );
	memset( ccFamilyCount, 0, sizeof( ccFamilyCount ) );
	if ( !CC_ReadWholeFile( CC_PALETTE_FILE ) ) {
		return;
	}
	text = ccFileBuffer;
	while ( 1 ) {
		char		*token = COM_ParseExt( &text, qtrue );
		ccColour_t	*c;
		char		family[24];

		if ( !token[0] ) {
			break;
		}
		p = token[0] == 'h' ? 1 : token[0] == 's' ? 2 : token[0] == 'e' ? 3 : token[0] == 'k' ? CC_DETAILS : token[0] == 'u' ? CC_MAKEUP : 0;
		i = atoi( COM_ParseExt( &text, qfalse ) );
		if ( i != ccPaletteCount[p] || i >= CC_MAX_COLOURS ) {	// indices are in order, without gaps
			CC_SkipLine( &text );
			continue;
		}
		c = &ccPalette[p][ccPaletteCount[p]++];
		c->rgb[0] = atof( COM_ParseExt( &text, qfalse ) );
		c->rgb[1] = atof( COM_ParseExt( &text, qfalse ) );
		c->rgb[2] = atof( COM_ParseExt( &text, qfalse ) );
		Q_strncpyz( family, COM_ParseExt( &text, qfalse ), sizeof( family ) );
		Q_strncpyz( c->label, COM_ParseExt( &text, qfalse ), sizeof( c->label ) );
		CC_SkipLine( &text );
		if ( !ccFamilyCount[p] || Q_stricmp( ccFamilies[p][ccFamilyCount[p] - 1].label, family ) ) {
			if ( ccFamilyCount[p] < CC_MAX_FAMILIES ) {
				ccFamily_t *f = &ccFamilies[p][ccFamilyCount[p]++];

				Q_strncpyz( f->label, family, sizeof( f->label ) );
				f->first = i;
				f->count = 0;
			}
		}
		ccFamilies[p][ccFamilyCount[p] - 1].count++;
		c->family = ccFamilyCount[p] - 1;
	}
}

static ccSpecies_t *CC_SpeciesByKey( const char *key ) {
	int i;

	for ( i = 0; i < ccNumSpecies; i++ ) {
		if ( !Q_stricmp( ccSpeciesList[i].key, key ) ) {
			return &ccSpeciesList[i];
		}
	}
	return NULL;
}

static int CC_GroupByName( const char *name ) {
	int i;

	for ( i = 0; i < ccNumGroups; i++ ) {
		if ( !Q_stricmp( ccGroupNames[i], name ) ) {
			return i;
		}
	}
	return -1;
}

/*
The next token on this line, or "" at its end, leaving the end of line in place: COM_ParseExt steps
over the line break when it finds none, and a CC_SkipLine after it lost every other line.
*/
static const char *CC_LineToken( const char **text ) {
	while ( **text == ' ' || **text == '\t' ) {
		( *text )++;
	}
	if ( !**text || **text == '\n' || **text == '\r' ) {
		return "";
	}
	return COM_ParseExt( text, qfalse );
}

/*
ui/ccspecies.txt:
	g <group> <part ids>
	s <species> "<name>" "<title of its own part>" <flags>
	d <species> <the skin tone a new character starts with>
	h <species> <head id> <hair group> <own part group> <head flags>		("-": none)
	t <species> <skin tone indices>
	e <species> <eye colour indices>
*/
static void CC_LoadSpecies( void ) {
	const char *text;

	ccNumSpecies = ccNumGroups = 0;
	if ( !CC_ReadWholeFile( CC_SPECIES_FILE ) ) {
		return;
	}
	text = ccFileBuffer;
	while ( 1 ) {
		char		kind[4], key[16];
		const char	*token = COM_ParseExt( &text, qtrue );
		ccSpecies_t	*sp;

		if ( !token[0] ) {
			break;
		}
		Q_strncpyz( kind, token, sizeof( kind ) );
		Q_strncpyz( key, CC_LineToken( &text ), sizeof( key ) );
		if ( kind[0] == 'x' ) {						// x <cosmetic layer> <options>
			static const char *names[CC_COSMETICS] = { "eyeliner", "eyeshadow", "lipstick", "freckles", "scar", "vitiligo" };
			int l;

			for ( l = 0; l < CC_COSMETICS; l++ ) {
				if ( !Q_stricmp( key, names[l] ) ) {
					ccCosmeticCount[l] = atoi( CC_LineToken( &text ) );
				}
			}
		} else if ( kind[0] == 'g' && ccNumGroups < CC_MAX_GROUPS ) {
			Q_strncpyz( ccGroupNames[ccNumGroups], key, sizeof( ccGroupNames[0] ) );
			ccGroups[ccNumGroups][0] = 0;
			while ( ( token = CC_LineToken( &text ) )[0] ) {
				Q_strcat( ccGroups[ccNumGroups], sizeof( ccGroups[0] ), token );
			}
			ccNumGroups++;
		} else if ( kind[0] == 's' && ccNumSpecies < CC_MAX_SPECIES ) {
			sp = &ccSpeciesList[ccNumSpecies++];
			memset( sp, 0, sizeof( *sp ) );
			Q_strncpyz( sp->key, key, sizeof( sp->key ) );
			Q_strncpyz( sp->label, CC_LineToken( &text ), sizeof( sp->label ) );
			Q_strncpyz( sp->feature, CC_LineToken( &text ), sizeof( sp->feature ) );
			Q_strncpyz( sp->flags, CC_LineToken( &text ), sizeof( sp->flags ) );
			sp->helmGroup = -1;
			sp->defaultTone = -1;
		} else if ( ( sp = CC_SpeciesByKey( key ) ) != NULL ) {
			if ( kind[0] == 'd' ) {
				sp->defaultTone = atoi( CC_LineToken( &text ) );
			} else if ( kind[0] == 'n' ) {
				while ( ( token = CC_LineToken( &text ) )[0] && sp->numHorns < (int)ARRAY_LEN( sp->horns ) ) {
					sp->horns[sp->numHorns++] = (short)atoi( token );
				}
			} else if ( kind[0] == 'm' ) {
				sp->helmGroup = CC_GroupByName( CC_LineToken( &text ) );
			} else if ( kind[0] == 'p' || kind[0] == 'q' ) {		// p <layer> "<title>" <patterns>, q <layer> <colours>
				int layer = CC_LineToken( &text )[0] == 'f' ? 1 : 0;

				if ( kind[0] == 'p' ) {
					Q_strncpyz( sp->patternTitle[layer], CC_LineToken( &text ), sizeof( sp->patternTitle[0] ) );
				}
				while ( ( token = CC_LineToken( &text ) )[0] ) {
					if ( kind[0] == 'q' && sp->numPatternColours[layer] < (int)ARRAY_LEN( sp->patternColours[0] ) ) {
						sp->patternColours[layer][sp->numPatternColours[layer]++] = (short)atoi( token );
					} else if ( kind[0] == 'p' && sp->numPatterns[layer] < (int)ARRAY_LEN( sp->patterns[0] ) ) {
						const char *at = strchr( token, '@' );		// <pattern>@<own part>

						sp->patterns[layer][sp->numPatterns[layer]] = (short)atoi( token );
						Q_strncpyz( sp->patternFor[layer][sp->numPatterns[layer]], at ? at + 1 : "", 3 );
						sp->numPatterns[layer]++;
					}
				}
			}
			if ( kind[0] == 'h' && sp->numHeads < CC_MAX_SPECIES_HEADS ) {
				Q_strncpyz( sp->heads[sp->numHeads], CC_LineToken( &text ), 3 );
				sp->hairGroup[sp->numHeads] = CC_GroupByName( CC_LineToken( &text ) );
				sp->featGroup[sp->numHeads] = CC_GroupByName( CC_LineToken( &text ) );
				Q_strncpyz( sp->headFlags[sp->numHeads], CC_LineToken( &text ), sizeof( sp->headFlags[0] ) );
				sp->numHeads++;
			} else if ( kind[0] == 't' || kind[0] == 'e' ) {
				short	*list = kind[0] == 't' ? sp->tones : sp->eyes;
				int		*count = kind[0] == 't' ? &sp->numTones : &sp->numEyes;
				int		size = kind[0] == 't' ? (int)ARRAY_LEN( sp->tones ) : (int)ARRAY_LEN( sp->eyes );

				while ( ( token = CC_LineToken( &text ) )[0] && *count < size ) {
					list[( *count )++] = (short)atoi( token );
				}
			}
		}
		CC_SkipLine( &text );
	}
}

/*
The species being made: NULL when the species file is missing (everything is offered, as before).
*/
static ccSpecies_t *CC_CurrentSpecies( void ) {
	return ccNumSpecies ? &ccSpeciesList[ccSpecies < ccNumSpecies ? ccSpecies : 0] : NULL;
}

static qboolean CC_HasFlag( char flag ) {
	ccSpecies_t *sp = CC_CurrentSpecies();

	return (qboolean)( !sp || strchr( sp->flags, flag ) != NULL );
}

static int CC_SpeciesHead( const ccSpecies_t *sp, const char *id ) {
	int i;

	for ( i = 0; sp && i < sp->numHeads; i++ ) {
		if ( !Q_stricmp( sp->heads[i], id ) ) {
			return i;
		}
	}
	return -1;
}

/*
Whether the chosen head takes something (its flags in ui/ccspecies.txt): b eyebrows, f facial hair, t a
skin tone and makeup, e an eye colour. A named character's head may take none of the
first three, the feminine heads no facial hair. A head without flags takes everything.
*/
static qboolean CC_HeadHas( char flag ) {
	ccSpecies_t	*sp = CC_CurrentSpecies();
	int			head;

	if ( !sp || ccChoice[S_HEAD] < 0 || ccChoice[S_HEAD] >= ccSlotCount[S_HEAD] ) {
		return qtrue;
	}
	head = CC_SpeciesHead( sp, ccParts[ccSlotParts[S_HEAD][ccChoice[S_HEAD]]].id );
	if ( head < 0 || !sp->headFlags[head][0] ) {
		return qtrue;
	}
	return (qboolean)( strchr( sp->headFlags[head], flag ) != NULL );
}

static int			CC_FindInSlot( int slot, const char *id );
static ccPart_t		*CC_PartById( const char *id );

/*
A species head's face for the gender: 1 feminine (flag w), 0 masculine (m), -1 either.
*/
static int CC_HeadFace( const ccSpecies_t *sp, int head ) {
	if ( !sp || head < 0 || head >= sp->numHeads ) {
		return -1;
	}
	return strchr( sp->headFlags[head], 'w' ) ? 1 : strchr( sp->headFlags[head], 'm' ) ? 0 : -1;
}

// whether the species has a head for a gender
static qboolean CC_GenderOffered( int gender ) {
	ccSpecies_t	*sp = CC_CurrentSpecies();
	int			h;

	for ( h = 0; sp && h < sp->numHeads; h++ ) {
		int face = CC_HeadFace( sp, h );

		if ( ( face < 0 || face == gender ) && CC_FindInSlot( S_HEAD, sp->heads[h] ) >= 0 ) {
			return qtrue;
		}
	}
	return (qboolean)!sp;
}

// eyebrows or facial hair: the species has them and the head has meshes of them
static qboolean CC_StyleOffered( int slot ) {
	char flag = slot == S_BROW ? 'b' : 'f';

	return (qboolean)( ccStyleCount[slot] && CC_HasFlag( flag ) && CC_HeadHas( flag ) );
}

// a skin tone: the head's skin takes one, or the species needs one for the body
static qboolean CC_ToneOffered( void ) {
	ccSpecies_t *sp = CC_CurrentSpecies();

	return sp ? (qboolean)( sp->numTones && ( CC_HeadHas( 't' ) || strchr( sp->flags, 't' ) ) ) : (qboolean)( ccPaletteCount[2] > 0 );
}

static qboolean CC_EyesOffered( void ) {
	ccSpecies_t *sp = CC_CurrentSpecies();

	return sp ? (qboolean)( sp->numEyes && CC_HeadHas( 'e' ) ) : (qboolean)( ccPaletteCount[3] > 0 );
}

// makeup, freckles, scars: masks in the human head's UV, on a head whose skin takes a tone
static qboolean CC_MakeupOffered( void ) {
	ccSpecies_t *sp = CC_CurrentSpecies();

	return (qboolean)( sp && strchr( sp->flags, 'c' ) && CC_HeadHas( 't' ) );
}

static qboolean CC_InGroup( int group, const char *id ) {
	const char *ids;

	if ( group < 0 || group >= ccNumGroups ) {
		return qfalse;
	}
	for ( ids = ccGroups[group]; ids[0] && ids[1]; ids += 2 ) {
		if ( ids[0] == id[0] && ids[1] == id[1] ) {
			return qtrue;
		}
	}
	return qfalse;
}

static qboolean CC_ListHas( const short *list, int count, int value ) {
	int i;

	for ( i = 0; i < count; i++ ) {
		if ( list[i] == value ) {
			return qtrue;
		}
	}
	return qfalse;
}

/*
A row of the animation table in ccFileBuffer: its first frame, frame count and speed.
*/
static qboolean CC_AnimRow( const char *name, int *outFirst, int *outCount, float *outFps ) {
	char	*line;
	int		skip = (int)strlen( name ) + 1;

	line = strstr( ccFileBuffer, va( "\n%s", name ) );
	while ( line ) {
		char	*at = line + skip;

		if ( *at == ' ' || *at == '\t' ) {
			const char	*p = at;		// first frame, frame count, loop, fps (the QVM's sscanf is not up to this)
			int			first = atoi( COM_ParseExt( &p, qfalse ) );
			int			count = atoi( COM_ParseExt( &p, qfalse ) );
			float		fps;

			COM_ParseExt( &p, qfalse );
			fps = atof( COM_ParseExt( &p, qfalse ) );
			if ( count > 0 ) {
				*outFirst = first;
				*outCount = count;
				*outFps = fps > 0 ? fps : 20;
				return qtrue;
			}
			return qfalse;
		}
		line = strstr( at, va( "\n%s", name ) );
	}
	return qfalse;
}

/*
The frames the preview stands in: the second skeleton's own standing idle, whatever animations the game
plays. A package that ships a second skeleton beside JK2's own describes it in skeleton.cfg:
"name <as a model's file names it>", "idle <first frame> <frame count> <frames a second>" (and
"legs", which cgame reads). Without that file, the row of the new animation system, then the
game's own standing idle.
*/
static void CC_LoadIdle( void ) {
	ccIdleFirst = 0;
	ccIdleCount = 1;
	ccIdleFps = 20;
	ccSkeletonName[0] = 0;
	if ( CC_ReadWholeFile( CC_SKELETON_FILE ) ) {
		const char	*p = ccFileBuffer;
		char		*token;
		qboolean	idle = qfalse;

		while ( ( token = COM_ParseExt( &p, qtrue ) )[0] ) {
			if ( !Q_stricmp( token, "name" ) ) {
				Q_strncpyz( ccSkeletonName, COM_ParseExt( &p, qtrue ), sizeof( ccSkeletonName ) );
				Q_strlwr( ccSkeletonName );
			} else if ( !Q_stricmp( token, "idle" ) ) {
				int		first = atoi( COM_ParseExt( &p, qtrue ) );
				int		count = atoi( COM_ParseExt( &p, qtrue ) );
				float	fps = atof( COM_ParseExt( &p, qtrue ) );

				if ( count > 0 ) {
					ccIdleFirst = first;
					ccIdleCount = count;
					ccIdleFps = fps > 0 ? fps : 30;
					idle = qtrue;
				}
			}
		}
		if ( idle ) {
			return;
		}
	}
	if ( !CC_ReadWholeFile( CC_ANIM_FILE ) ) {
		return;
	}
	if ( !CC_AnimRow( "NEW_BOTH_STAND1", &ccIdleFirst, &ccIdleCount, &ccIdleFps ) ) {
		CC_AnimRow( "BOTH_STAND1", &ccIdleFirst, &ccIdleCount, &ccIdleFps );
	}
}

/*
What a model's file calls the second skeleton, in lower case (skeleton.cfg); "" where no package
brings one.
*/
const char *UI_CC_SkeletonName( void ) {
	static qboolean read;

	if ( !read ) {
		CC_LoadIdle();
		read = qtrue;
	}
	return ccSkeletonName;
}

/*
The idle a player model stands in on the PLAYER page (ui_charselect.c). A model on the second
skeleton: the creator's (above). One on JK2's own: the animation table's, the new system's row
where the table has it (that skeleton's file then has the clip too), else JK2's stance.
*/
void UI_CC_Idle( qboolean secondSkeleton, int *first, int *count, float *fps ) {
	*first = 0;
	*count = 1;
	*fps = 20;
	if ( secondSkeleton ) {
		CC_LoadIdle();
		*first = ccIdleFirst;
		*count = ccIdleCount;
		*fps = ccIdleFps;
		return;
	}
	if ( !CC_ReadWholeFile( CC_ANIM_FILE ) ) {
		return;
	}
	if ( !CC_AnimRow( "NEW_BOTH_STAND1", first, count, fps ) ) {
		CC_AnimRow( "BOTH_STAND1", first, count, fps );
	}
}

// the stance with a lightsaber lit in the medium style (BOTH_STAND2, as bg_movesets.c stands a player with the
// medium style): its first frame, frames and speed; qfalse where the animation file has none. Both skeletons
// play JK2's frames at JK2's numbers.
qboolean UI_CC_SaberStance( int *first, int *count, float *fps ) {
	if ( !CC_ReadWholeFile( CC_ANIM_FILE ) ) {
		return qfalse;
	}
	return CC_AnimRow( "BOTH_STAND2", first, count, fps );
}

static int CC_FindInSlot( int slot, const char *id ) {
	int i;

	for ( i = 0; i < ccSlotCount[slot]; i++ ) {
		if ( !Q_stricmp( ccParts[ccSlotParts[slot][i]].id, id ) ) {
			return i;
		}
	}
	return -1;
}

static ccPart_t *CC_PartById( const char *id ) {
	int i;

	for ( i = 0; i < ccNumParts; i++ ) {
		if ( !Q_stricmp( ccParts[i].id, id ) ) {
			return &ccParts[i];
		}
	}
	return NULL;
}

static int CC_FindStyle( int slot, const char *label ) {
	int i;

	for ( i = 0; i < ccStyleCount[slot]; i++ ) {
		if ( !Q_stricmp( ccStyles[slot][i], label ) ) {
			return i;
		}
	}
	return -1;
}

/*
The mesh of a style for a head: the part with the style's name that fits it.
*/
static ccPart_t *CC_StylePart( int slot, int style, const char *head ) {
	int i;

	if ( style < 0 || style >= ccStyleCount[slot] ) {
		return NULL;
	}
	for ( i = 0; i < ccSlotCount[slot]; i++ ) {
		ccPart_t *part = &ccParts[ccSlotParts[slot][i]];

		if ( !Q_stricmp( part->label, ccStyles[slot][style] ) && !Q_stricmp( part->head, head ) ) {
			return part;
		}
	}
	return NULL;
}

// the outfit slots, which a feminine character wears in the female body's versions
static qboolean CC_BodySlot( int slot ) {
	return (qboolean)( slot == S_TORS || slot == S_ARMS || slot == S_LEGS || slot == S_BOOT || slot == S_PACK );
}

/*
Whether a feminine character can wear a part: it has a female version, and so do the outfit pieces
it brings into other slots (ccrules.txt).
*/
static qboolean CC_FemaleOk( const char *id ) {
	ccPart_t	*part = CC_PartById( id );
	int			r;

	if ( !part || !part->female ) {
		return qfalse;
	}
	for ( r = 0; r < ccNumRules; r++ ) {
		if ( !Q_stricmp( ccRules[r].id, id ) && CC_BodySlot( ccRules[r].slot ) && Q_stricmp( ccRules[r].other, "00" ) ) {
			ccPart_t *other = CC_PartById( ccRules[r].other );

			if ( !other || !other->female ) {
				return qfalse;
			}
		}
	}
	return qtrue;
}

static ccPart_t *CC_ChosenPart( int slot ) {
	return ccChoice[slot] >= 0 && ccChoice[slot] < ccSlotCount[slot] ? &ccParts[ccSlotParts[slot][ccChoice[slot]]] : NULL;
}

/*
What a part's rule puts into a slot it takes over: a part's id, "00" for nothing, NULL when it leaves
the slot alone.
*/
static const char *CC_LockOf( const char *id, int slot ) {
	int r;

	for ( r = 0; r < ccNumRules; r++ ) {
		if ( ccRules[r].slot == slot && !Q_stricmp( ccRules[r].id, id ) ) {
			return ccRules[r].other;
		}
	}
	return NULL;
}

/*
Whether gloves meet the chosen torso's sleeves, boots the trouser legs: the glove's top edge must lie
no further down the forearm than the sleeve ends, or the forearm between them is bare of any mesh.
A package's rules pair most such pieces (a torso with sleeves to the wrist brings its own short
gloves, legs that end high bring their boots). Pieces without a rule are offered too, so the meshes
are measured when the parts are built.
*/
static qboolean CC_Fits( int slot, const ccPart_t *part ) {
	ccPart_t	*tors = CC_ChosenPart( S_TORS ), *over = tors;

	if ( tors && CC_LockOf( tors->id, slot ) ) {
		return qtrue;							// the torso brings what this slot wears
	}
	if ( slot == S_BOOT ) {
		const char *legs = tors ? CC_LockOf( tors->id, S_LEGS ) : NULL;

		if ( legs ) {
			over = CC_PartById( legs );			// the legs the torso brings (their own rules are not applied)
		} else {
			over = CC_ChosenPart( S_LEGS );
			if ( over && CC_LockOf( over->id, S_BOOT ) ) {
				return qtrue;					// the legs bring what the boots row wears
			}
		}
	}
	if ( !over || over->fit == CC_NO_FIT || part->fit == CC_NO_FIT ) {
		return qtrue;
	}
	return (qboolean)( part->fit <= over->fit + CC_FIT_SLACK );
}

/*
Whether a slot's part may be picked: a listed one; gloves and boots that meet the sleeves and the
trouser legs; and for the species being made: its heads; for the chosen head, the hairstyles and the
species' own part (horns, antennae, head tails) the package offers with it.
*/
static qboolean CC_Allowed( int slot, int index ) {
	ccSpecies_t	*sp = CC_CurrentSpecies();
	const char	*id;
	int			head;

	if ( index < 0 || index >= ccSlotCount[slot] ) {
		return qtrue;
	}
	id = ccParts[ccSlotParts[slot][index]].id;
	if ( ccParts[ccSlotParts[slot][index]].unlisted ) {
		return qfalse;							// worn only with the piece that brings it, or as a variant
	}
	if ( ( slot == S_ARMS || slot == S_BOOT ) && !CC_Fits( slot, &ccParts[ccSlotParts[slot][index]] ) ) {
		return qfalse;
	}
	if ( ccGender && CC_BodySlot( slot ) && !CC_FemaleOk( id ) ) {
		return qfalse;							// no female version (some armour, the bare torso and legs)
	}
	if ( !sp ) {
		return qtrue;
	}
	if ( slot == S_HEAD ) {						// a head of the species, with a face of the gender (or either)
		head = CC_SpeciesHead( sp, id );
		return (qboolean)( head >= 0 && CC_HeadFace( sp, head ) != !ccGender );
	}
	if ( slot == S_HELM ) {		// a species with helmets of its own (made for its head) wears those, and
		int i;					// no one else does

		if ( sp->helmGroup >= 0 ) {
			return CC_InGroup( sp->helmGroup, id );
		}
		for ( i = 0; i < ccNumSpecies; i++ ) {
			if ( ccSpeciesList[i].helmGroup >= 0 && CC_InGroup( ccSpeciesList[i].helmGroup, id ) ) {
				return qfalse;
			}
		}
		return qtrue;
	}
	if ( slot != S_HAIR && slot != S_FEAT ) {
		return qtrue;
	}
	head = ccChoice[S_HEAD] >= 0 ? CC_SpeciesHead( sp, ccParts[ccSlotParts[S_HEAD][ccChoice[S_HEAD]]].id ) : -1;
	return (qboolean)( head >= 0 && CC_InGroup( slot == S_HAIR ? sp->hairGroup[head] : sp->featGroup[head], id ) );
}

/*
A slot that cannot be empty: the body's, and a species' own part unless the species may go
without it (its flag n).
*/
static qboolean CC_Needed( int slot ) {
	ccSpecies_t *sp = CC_CurrentSpecies();

	if ( slot == S_FEAT ) {
		return (qboolean)( sp && Q_stricmp( sp->feature, "-" ) && !strchr( sp->flags, 'n' ) );
	}
	if ( slot == S_HAIR && sp && strchr( sp->flags, 'r' ) ) {
		return qtrue;							// the head base that head tails hang from
	}
	return ccSlotRequired[slot];
}

/*
The allowed parts of a slot: how many, which is the k-th (k >= 0), and the rank of one (rank >= 0).
*/
static int CC_AllowedCount( int slot, int k, int *nth, int rankOf, int *rank ) {
	int i, n = 0;

	if ( nth ) {
		*nth = -1;
	}
	if ( rank ) {
		*rank = -1;
	}
	for ( i = 0; i < ccSlotCount[slot]; i++ ) {
		if ( !CC_Allowed( slot, i ) ) {
			continue;
		}
		if ( nth && n == k ) {
			*nth = i;
		}
		if ( rank && i == rankOf ) {
			*rank = n;
		}
		n++;
	}
	return n;
}

static int CC_FirstAllowed( int slot ) {
	int first;

	CC_AllowedCount( slot, 0, &first, -1, NULL );
	return first;
}

/*
Keeps the choice to what the species may wear: a head of its own, the hair and own part of that
head (the first where it must have one), its eyebrows and facial hair only if it has them, one of
its skin tones (a species flagged t always has one) and its eye colours.
*/
/*
Whether a pattern is one of the species' for a layer (0 the head, 1 its own part), and drawn for the
own part worn: such markings are each made for one part.
*/
static qboolean CC_PatternOk( const ccSpecies_t *sp, int layer, int pattern ) {
	const char	*feat = ccChoice[S_FEAT] >= 0 ? ccParts[ccSlotParts[S_FEAT][ccChoice[S_FEAT]]].id : "";
	int			i;

	for ( i = 0; sp && i < sp->numPatterns[layer]; i++ ) {
		if ( sp->patterns[layer][i] == pattern && ( !sp->patternFor[layer][i][0] || !Q_stricmp( sp->patternFor[layer][i], feat ) ) ) {
			return qtrue;
		}
	}
	return qfalse;
}

/*
The patterns of a layer the character can have now, as a list for CC_StepList.
*/
static int CC_PatternList( const ccSpecies_t *sp, int layer, short *list ) {
	int i, n = 0;

	for ( i = 0; sp && i < sp->numPatterns[layer]; i++ ) {
		if ( CC_PatternOk( sp, layer, sp->patterns[layer][i] ) ) {
			list[n++] = sp->patterns[layer][i];
		}
	}
	return n;
}

static void CC_Validate( void ) {
	// (the outfit slots too: a feminine character wears only outfits with a female version)
	static const int	slots[] = { S_HEAD, S_HAIR, S_FEAT, S_HELM, S_TORS, S_ARMS, S_LEGS, S_BOOT, S_PACK };
	ccSpecies_t			*sp = CC_CurrentSpecies();
	int					i;

	if ( !sp ) {
		return;
	}
	if ( !CC_GenderOffered( ccGender ) ) {		// a species with heads of one gender only
		ccGender = !ccGender;
	}
	for ( i = 0; i < (int)ARRAY_LEN( slots ); i++ ) {
		int s = slots[i];

		if ( ccChoice[s] >= 0 && !CC_Allowed( s, ccChoice[s] ) ) {
			ccChoice[s] = -1;
		}
		if ( ccChoice[s] < 0 && CC_Needed( s ) ) {
			// gloves or boots that no longer meet the sleeve or the trouser leg: the kit's own if they do
			ccPart_t	*kit = s == S_ARMS ? CC_ChosenPart( S_TORS ) : s == S_BOOT ? CC_ChosenPart( S_LEGS ) : NULL;
			int			k;

			for ( k = 0; kit && k < ccSlotCount[s]; k++ ) {
				if ( !Q_stricmp( ccParts[ccSlotParts[s][k]].label, kit->label ) && CC_Allowed( s, k ) ) {
					ccChoice[s] = k;
					break;
				}
			}
			if ( ccChoice[s] < 0 ) {
				ccChoice[s] = CC_FirstAllowed( s );
			}
		}
	}
	if ( !strchr( sp->flags, 'b' ) ) {
		ccChoice[S_BROW] = -1;
	}
	if ( !strchr( sp->flags, 'f' ) ) {
		ccChoice[S_BEARD] = -1;
	}
	// (eyebrows and facial hair the head has no meshes of stay chosen, unworn: back with the next head)
	if ( ccSkinTone >= 0 && ( !CC_ToneOffered() || !CC_ListHas( sp->tones, sp->numTones, ccSkinTone ) ) ) {
		ccSkinTone = -1;
	}
	if ( ccSkinTone < 0 && strchr( sp->flags, 't' ) && CC_ToneOffered() ) {	// the species' own tone, so its body is
		ccSkinTone = CC_ListHas( sp->tones, sp->numTones, sp->defaultTone ) ? sp->defaultTone : sp->tones[0];	// not human
	}
	if ( ccEyeColour >= 0 && ( !CC_EyesOffered() || !CC_ListHas( sp->eyes, sp->numEyes, ccEyeColour ) ) ) {
		ccEyeColour = -1;
	}
	if ( ccHornColour >= 0 && !CC_ListHas( sp->horns, sp->numHorns, ccHornColour ) ) {
		ccHornColour = -1;
	}
	for ( i = 0; i < CC_COSMETICS; i++ ) {	// makeup and facial details: only on the human heads
		if ( !CC_MakeupOffered() || ccCosmetic[i] >= ccCosmeticCount[i] ) {
			ccCosmetic[i] = -1;
		}
		if ( i < 3 && ( ccCosmeticColour[i] < 0 || ccCosmeticColour[i] >= ccPaletteCount[CC_MAKEUP] ) ) {
			ccCosmeticColour[i] = 0;
		}
	}
	for ( i = 0; i < 2; i++ ) {				// a pattern of the species, in one of its colours
		if ( ccPattern[i] >= 0 && !CC_PatternOk( sp, i, ccPattern[i] ) ) {
			ccPattern[i] = -1;
		}
		if ( ccPattern[i] < 0 ) {
			ccPatternColour[i] = -1;
		} else if ( !CC_ListHas( sp->patternColours[i], sp->numPatternColours[i], ccPatternColour[i] ) ) {
			ccPatternColour[i] = sp->numPatternColours[i] ? sp->patternColours[i][0] : -1;
		}
	}
}

/*
The species of a character read back from its model name, which does not name it: the one whose own
part it wears, else one whose tone it has (and that needs no own part), else the first with its head.
*/
static void CC_GuessSpecies( void ) {
	const char	*head = ccChoice[S_HEAD] >= 0 ? ccParts[ccSlotParts[S_HEAD][ccChoice[S_HEAD]]].id : "";
	const char	*feat = ccChoice[S_FEAT] >= 0 ? ccParts[ccSlotParts[S_FEAT][ccChoice[S_FEAT]]].id : "";
	int			i, h, pass;

	ccSpecies = 0;
	for ( pass = 0; pass < 3; pass++ ) {
		for ( i = 0; i < ccNumSpecies; i++ ) {
			ccSpecies_t *sp = &ccSpeciesList[i];

			if ( ( h = CC_SpeciesHead( sp, head ) ) < 0 ) {
				continue;
			}
			if ( ( pass == 0 && feat[0] && CC_InGroup( sp->featGroup[h], feat ) )
				|| ( pass == 1 && ccSkinTone >= 0 && CC_ListHas( sp->tones, sp->numTones, ccSkinTone )
					&& ( !Q_stricmp( sp->feature, "-" ) || strchr( sp->flags, 'n' ) ) )
				|| pass == 2 ) {
				ccSpecies = i;
				return;
			}
		}
	}
}

static const int ccVariantOrder[] = { S_TORS, S_LEGS, S_ARMS, S_BOOT, S_HELM, S_PACK };

/*
Whether the character meets every condition of a variant: "long" a long torso is worn, "nogoggles"
the hairstyle worn leaves the forehead no room, "sp=<key>|<key>" its species is one of these.
*/
static qboolean CC_VariantHolds( const ccVariant_t *variant ) {
	int c;

	if ( variant->numCond > CC_MAX_CONDITIONS ) {
		return qfalse;
	}
	for ( c = 0; c < variant->numCond; c++ ) {
		const char *cond = variant->cond[c];

		if ( !Q_stricmp( cond, "long" ) ) {
			ccPart_t *tors = CC_PartById( ccWorn[S_TORS] );

			if ( !tors || !tors->longTorso ) {
				return qfalse;
			}
		} else if ( !Q_stricmp( cond, "nogoggles" ) ) {
			ccPart_t *hair = CC_PartById( ccWorn[S_HAIR] );

			if ( !hair || !hair->noGoggles ) {
				return qfalse;
			}
		} else if ( !Q_stricmpn( cond, "sp=", 3 ) ) {
			ccSpecies_t	*sp = CC_CurrentSpecies();
			const char	*p = cond + 3;
			qboolean	found = qfalse;

			while ( sp && *p && !found ) {
				const char	*end = strchr( p, '|' );
				size_t		len = end ? (size_t)( end - p ) : strlen( p );

				found = (qboolean)( len == strlen( sp->key ) && !Q_stricmpn( p, sp->key, (int)len ) );
				p += len + ( end ? 1 : 0 );
			}
			if ( !found ) {
				return qfalse;
			}
		} else {
			return qfalse;						// a condition this build does not know
		}
	}
	return qtrue;
}

/*
What is worn: the choice, the head's meshes of the chosen styles, what worn pieces take over, then
the pieces' variants for this character.
*/
static void CC_Resolve( void ) {
	int			i, r, s;
	qboolean	helmRuled = qfalse;

	for ( s = 0; s < CC_NUM_SLOTS; s++ ) {
		ccLockedBy[s] = -1;
		Q_strncpyz( ccWorn[s], "00", 3 );
		if ( ccChoice[s] < 0 || !ccSlotCount[s] ) {
			continue;
		}
		if ( CC_IsStyleSlot( s ) ) {
			ccPart_t *part = CC_StylePart( s, ccChoice[s], ccWorn[S_HEAD] );

			if ( part ) {
				Q_strncpyz( ccWorn[s], part->id, 3 );
			}
		} else {
			Q_strncpyz( ccWorn[s], ccParts[ccSlotParts[s][ccChoice[s]]].id, 3 );
		}
	}
	for ( i = 0; i < (int)ARRAY_LEN( ccRuleOrder ); i++ ) {
		s = ccRuleOrder[i];
		if ( ccLockedBy[s] >= 0 || !Q_stricmp( ccWorn[s], "00" ) ) {
			continue;
		}
		for ( r = 0; r < ccNumRules; r++ ) {
			ccRule_t *rule = &ccRules[r];

			if ( Q_stricmp( rule->id, ccWorn[s] ) || rule->slot == s ) {
				continue;
			}
			if ( s == S_HELM ) {
				helmRuled = qtrue;
			}
			if ( ccLockedBy[rule->slot] < 0 ) {
				ccLockedBy[rule->slot] = s;
				Q_strncpyz( ccWorn[rule->slot], rule->other, 3 );
			}
		}
	}
	// a head a helmet hides takes its eyebrows, facial hair and horns or head tails with it
	if ( ccLockedBy[S_HEAD] >= 0 && !Q_stricmp( ccWorn[S_HEAD], "00" ) ) {
		for ( s = S_BROW; s <= S_FEAT; s++ ) {
			if ( ccLockedBy[s] < 0 ) {
				ccLockedBy[s] = ccLockedBy[S_HEAD];
				Q_strncpyz( ccWorn[s], "00", 3 );
			}
		}
	}
	// a helmet hides the hair, unless it is headwear the hair is worn with (ccparts.txt "k": Zero
	// Company's option leaves the hair in place and the mesh leaves the back of the head bare: face
	// masks, goggles, headbands)
	if ( Q_stricmp( ccWorn[S_HELM], "00" ) && ccLockedBy[S_HAIR] < 0 ) {
		ccPart_t *helm = CC_PartById( ccWorn[S_HELM] );

		if ( !helm || !helm->keepsHair ) {
			ccLockedBy[S_HAIR] = S_HELM;
			Q_strncpyz( ccWorn[S_HAIR], "00", 3 );
		}
	}
	(void)helmRuled;
	// the other mesh the rules give a piece on this character: the torso first (trousers follow
	// a long one), then the rest
	for ( i = 0; i < (int)ARRAY_LEN( ccVariantOrder ); i++ ) {
		s = ccVariantOrder[i];
		for ( r = 0; r < ccNumVariants; r++ ) {
			ccPart_t *other;

			if ( Q_stricmp( ccVariants[r].id, ccWorn[s] ) || !CC_VariantHolds( &ccVariants[r] ) ) {
				continue;
			}
			other = CC_PartById( ccVariants[r].other );
			if ( other && other->slot == s && ( !ccGender || !CC_BodySlot( s ) || other->female ) ) {
				Q_strncpyz( ccWorn[s], other->id, 3 );
				break;
			}
		}
	}
}

static void CC_Code( char *code, int size ) {
	int i;

	code[0] = 0;
	for ( i = 0; i < CC_NUM_SLOTS; i++ ) {
		Q_strcat( code, size, ccWorn[i] );
	}
}

// the model name's code: the parts, then "f" for a feminine character (char_composite.cpp)
static void CC_ModelCode( char *code, int size ) {
	CC_Code( code, size );
	if ( ccGender ) {
		Q_strcat( code, size, "f" );
	}
}

/*
The colour channels the piece in a colour target offers.
*/
static int CC_TargetChannels( int target ) {
	int			slot = ccTargetSlot[target];
	ccPart_t	*part;

	if ( target == CC_NUM_TARGETS - 1 ) {	// hair: one colour, for hair, eyebrows and facial hair
		return ( Q_stricmp( ccWorn[S_HAIR], "00" ) || Q_stricmp( ccWorn[S_BROW], "00" ) || Q_stricmp( ccWorn[S_BEARD], "00" ) ) ? 1 : 0;
	}
	part = CC_PartById( ccWorn[slot] );
	return part ? part->channels : 0;
}

/*
The colour code: the chosen colours of channels the worn pieces have, at most CC_MAX_ENTRIES.
*/
static int CC_ColourCode( char *code, int size ) {
	int t, k, n = 0;

	code[0] = 0;
	if ( ccSkinTone >= 0 ) {			// skin and eyes first: they are never left out
		Q_strcat( code, size, va( "l%c%c", ccDigits[ccSkinTone / 36], ccDigits[ccSkinTone % 36] ) );
		n++;
	}
	if ( ccEyeColour >= 0 ) {
		Q_strcat( code, size, va( "m%c%c", ccDigits[ccEyeColour / 36], ccDigits[ccEyeColour % 36] ) );
		n++;
	}
	if ( ccHornColour >= 0 ) {			// n: horn colour; o, p: the head's pattern and its colour; q, r: the own part's
		Q_strcat( code, size, va( "n%c%c", ccDigits[ccHornColour / 36], ccDigits[ccHornColour % 36] ) );
		n++;
	}
	for ( t = 0; t < CC_COSMETICS; t++ ) {	// s-x: eyeliner, eyeshadow, lipstick (option and makeup colour, a digit
		if ( ccCosmetic[t] >= 0 ) {			// each), freckles, scar, vitiligo
			int v = t < 3 ? ccCosmetic[t] * 36 + ccCosmeticColour[t] : ccCosmetic[t];

			Q_strcat( code, size, va( "%c%c%c", ccDigits[28 + t], ccDigits[v / 36 % 36], ccDigits[v % 36] ) );
			n++;
		}
	}
	for ( t = 0; t < 2; t++ ) {
		if ( ccPattern[t] >= 0 ) {
			Q_strcat( code, size, va( "%c%c%c", ccDigits[24 + 2 * t], ccDigits[ccPattern[t] / 36], ccDigits[ccPattern[t] % 36] ) );
			n++;
			if ( ccPatternColour[t] >= 0 ) {
				Q_strcat( code, size, va( "%c%c%c", ccDigits[25 + 2 * t], ccDigits[ccPatternColour[t] / 36],
					ccDigits[ccPatternColour[t] % 36] ) );
				n++;
			}
		}
	}
	for ( t = 0; t < CC_NUM_TARGETS; t++ ) {
		int channels = CC_TargetChannels( t );

		for ( k = 0; k < CC_CHANNELS; k++ ) {
			int c = ccColour[t][k];

			if ( c < 0 || !( channels & ( 1 << k ) ) || n == CC_MAX_ENTRIES ) {
				continue;
			}
			Q_strcat( code, size, va( "%c%c%c", ccDigits[t == CC_NUM_TARGETS - 1 ? 20 : t * CC_CHANNELS + k],
				ccDigits[c / 36], ccDigits[c % 36] ) );
			n++;
		}
	}
	return n;
}

static void CC_ParseColourCode( const char *code ) {
	int t, k;

	for ( t = 0; t < CC_NUM_TARGETS; t++ ) {
		for ( k = 0; k < CC_CHANNELS; k++ ) {
			ccColour[t][k] = -1;
		}
	}
	ccSkinTone = ccEyeColour = ccHornColour = -1;
	ccPattern[0] = ccPattern[1] = ccPatternColour[0] = ccPatternColour[1] = -1;
	for ( t = 0; t < CC_COSMETICS; t++ ) {
		ccCosmetic[t] = -1;
	}
	for ( ; code[0] && code[1] && code[2]; code += 3 ) {
		const char	*a = strchr( ccDigits, tolower( code[0] ) );
		const char	*b = strchr( ccDigits, tolower( code[1] ) );
		const char	*c = strchr( ccDigits, tolower( code[2] ) );
		int			channel, index;

		if ( !a || !b || !c ) {
			return;
		}
		channel = a - ccDigits;
		index = ( b - ccDigits ) * 36 + ( c - ccDigits );
		if ( channel == 21 ) {
			ccSkinTone = index < ccPaletteCount[2] ? index : -1;
		} else if ( channel == 22 ) {
			ccEyeColour = index < ccPaletteCount[3] ? index : -1;
		} else if ( channel == 23 ) {
			ccHornColour = index < ccPaletteCount[CC_DETAILS] ? index : -1;
		} else if ( channel >= 28 && channel < 28 + CC_COSMETICS ) {
			t = channel - 28;
			ccCosmetic[t] = t < 3 ? index / 36 : index;
			if ( t < 3 ) {
				ccCosmeticColour[t] = index % 36;
			}
		} else if ( channel >= 24 && channel <= 27 ) {
			if ( channel & 1 ) {
				ccPatternColour[( channel - 24 ) / 2] = index < ccPaletteCount[CC_DETAILS] ? index : -1;
			} else {
				ccPattern[( channel - 24 ) / 2] = index;
			}
		} else if ( channel == 20 ) {
			ccColour[CC_NUM_TARGETS - 1][0] = index < ccPaletteCount[1] ? index : -1;
		} else if ( channel < 20 ) {
			ccColour[channel / CC_CHANNELS][channel % CC_CHANNELS] = index < ccPaletteCount[0] ? index : -1;
		}
	}
}

static const char *CC_ColourLabel( int target, int channel ) {
	int c = ccColour[target][channel];

	if ( !( CC_TargetChannels( target ) & ( 1 << channel ) ) ) {
		return "-";
	}
	if ( c < 0 ) {
		return "DEFAULT";
	}
	return ccPalette[target == CC_NUM_TARGETS - 1][c].label;
}

itemDef_t	*Menu_FindItemByName( menuDef_t *menu, const char *p );
void		Menu_UpdatePosition( menuDef_t *menu );

/*
A tab's rows that apply to this character, one under another from top; the rest hidden: a row's items
(cc_label_<row>, cc_prev_, cc_value_, cc_next_, cc_<row>_swatch) are drawn only while ui_cc_show_<row>
is 1 (their cvarTest in the menu). Returns how many are shown.
*/
static int CC_LayoutRows( menuDef_t *menu, const char **rows, const qboolean *shown, int count, float top, float step ) {
	static const char	*items[] = { "cc_label_%s", "cc_prev_%s", "cc_value_%s", "cc_next_%s", "cc_%s_swatch" };
	float				y = top;
	int					i, k, n = 0;

	for ( i = 0; i < count; i++ ) {
		itemDef_t	*label;
		float		shift;

		trap_Cvar_Set( va( "ui_cc_show_%s", rows[i] ), shown[i] ? "1" : "0" );
		if ( !shown[i] ) {
			continue;
		}
		n++;
		if ( menu && ( label = Menu_FindItemByName( menu, va( "cc_label_%s", rows[i] ) ) ) != NULL ) {
			shift = y - label->window.rectClient.y;
			for ( k = 0; k < (int)ARRAY_LEN( items ); k++ ) {
				itemDef_t *item = Menu_FindItemByName( menu, va( items[k], rows[i] ) );

				if ( item ) {
					item->window.rectClient.y += shift;
				}
			}
		}
		y += step;
	}
	return n;
}

/*
Only what applies to the character being made: eyebrows and facial hair where its head has them, a
skin tone and eye colour where they take, the details of its species (horn colour; tattoos,
markings, head tail markings), makeup on the human heads.
*/
static void CC_Layout( void ) {
	// APPEARANCE: the body, then the species' details (horn colour, markings, tattoos) where it has them
	static const char	*appearance[] = { "species", "gender", "head", "hair", "brow", "beard", "feat", "hcolour", "skintone",
		"eyes", "horncolour", "mark0", "markcolour0", "mark1", "markcolour1" };
	static const char	*makeup[] = { "cos0", "coscolour0", "cos1", "coscolour1", "cos2", "coscolour2", "cos3", "cos4", "cos5" };
	ccSpecies_t			*sp = CC_CurrentSpecies();
	menuDef_t			*menu = Menus_FindByName( "cc_creator" );
	qboolean			shown[15];
	short				list[80];
	int					i, n;

	shown[0] = (qboolean)( ccNumSpecies > 0 );
	shown[1] = (qboolean)( ccNumSpecies > 0 );
	shown[2] = qtrue;
	shown[3] = (qboolean)( CC_AllowedCount( S_HAIR, 0, NULL, -1, NULL ) > 0 );
	shown[4] = CC_StyleOffered( S_BROW );
	shown[5] = CC_StyleOffered( S_BEARD );
	shown[6] = (qboolean)( ( !sp || Q_stricmp( sp->feature, "-" ) ) && CC_AllowedCount( S_FEAT, 0, NULL, -1, NULL ) > 0 );
	shown[7] = (qboolean)( shown[3] || shown[4] || shown[5] );
	shown[8] = CC_ToneOffered();
	shown[9] = CC_EyesOffered();
	shown[10] = (qboolean)( sp && sp->numHorns );
	shown[11] = shown[12] = (qboolean)( CC_PatternList( sp, 0, list ) > 0 );
	shown[13] = shown[14] = (qboolean)( CC_PatternList( sp, 1, list ) > 0 );
	for ( i = n = 0; i < (int)ARRAY_LEN( appearance ); i++ ) {
		n += shown[i];
	}
	// as far apart as they fit above the note (a row is 27 high; at most 12 apply)
	CC_LayoutRows( menu, appearance, shown, (int)ARRAY_LEN( appearance ), 74, n > 1 ? MIN( 33.0f, 284.0f / ( n - 1 ) ) : 33 );

	for ( i = 0; i < (int)ARRAY_LEN( makeup ); i++ ) {	// cos0 coscolour0 cos1 coscolour1 cos2 coscolour2 cos3 cos4 cos5
		int layer = i < 6 ? i / 2 : i - 3;

		shown[i] = (qboolean)( CC_MakeupOffered() && ccCosmeticCount[layer] );
	}
	n = CC_LayoutRows( menu, makeup, shown, (int)ARRAY_LEN( makeup ), 76, 33 );
	trap_Cvar_Set( "ui_cc_show_nomakeup", n ? "0" : "1" );
	if ( menu ) {
		Menu_UpdatePosition( menu );
	}
}

/*
The helmet slot's two lists: helmets, which cover the hair (open qfalse), and headwear the hair is
worn with (open qtrue: masks, goggles, headbands). How many of a kind may be worn, and one's rank.
*/
static int CC_HelmCount( qboolean open, int rankOf, int *rank ) {
	int i, n = 0;

	if ( rank ) {
		*rank = -1;
	}
	for ( i = 0; i < ccSlotCount[S_HELM]; i++ ) {
		if ( ccParts[ccSlotParts[S_HELM][i]].keepsHair != open || !CC_Allowed( S_HELM, i ) ) {
			continue;
		}
		if ( rank && i == rankOf ) {
			*rank = n;
		}
		n++;
	}
	return n;
}

/*
Puts the current choice on screen: the names in the menu, the preview's colours.
*/
static void CC_Publish( void ) {
	char		code[2 * CC_NUM_SLOTS + 2];
	char		colours[MAX_QPATH];
	int			i, k, palette, rank, total;
	ccSpecies_t	*sp;

	CC_Validate();
	CC_Resolve();
	sp = CC_CurrentSpecies();
	for ( i = 0; i < CC_NUM_SLOTS; i++ ) {
		ccPart_t	*worn = CC_PartById( ccWorn[i] );
		const char	*name;

		total = CC_AllowedCount( i, 0, NULL, ccChoice[i], &rank );
		if ( ( CC_IsStyleSlot( i ) && !CC_StyleOffered( i ) )
			|| ( ( i == S_HAIR || i == S_FEAT ) && !total && ccLockedBy[i] < 0 ) ) {
			name = "-";							// the species has none of these (with this head)
		} else if ( CC_IsStyleSlot( i ) && ccChoice[i] >= 0 ) {
			name = worn ? va( "%s  (%i/%i)", ccStyles[i][ccChoice[i]], ccChoice[i] + 1, ccStyleCount[i] )
				: va( "%s  [n/a for head]", ccStyles[i][ccChoice[i]] );
		} else if ( worn && ccLockedBy[i] < 0 ) {
			name = va( "%s  (%i/%i)", worn->label, rank + 1, total );
		} else if ( worn ) {
			name = va( "%s  [with %s]", worn->label, ccSlotTitles[ccLockedBy[i]] );
		} else if ( ccLockedBy[i] >= 0 ) {
			name = va( "NONE  [hidden by %s]", ccSlotTitles[ccLockedBy[i]] );
		} else {
			name = ccSlotCount[i] ? "NONE" : "-";
		}
		trap_Cvar_Set( va( "ui_cc_%s", ccSlotNames[i] ), name );
		if ( i == S_HELM ) {	// two rows, one slot: helmets, which cover the hair, and headwear worn with it
			qboolean	open = (qboolean)( worn && worn->keepsHair );
			int			k2;

			if ( ccLockedBy[i] >= 0 ) {
				trap_Cvar_Set( "ui_cc_wear", name );
			} else {
				for ( k2 = 0; k2 < 2; k2++ ) {
					total = CC_HelmCount( (qboolean)k2, ccChoice[i], &rank );
					trap_Cvar_Set( k2 ? "ui_cc_wear" : "ui_cc_helm", worn && open == (qboolean)k2
						? va( "%s  (%i/%i)", worn->label, rank + 1, total ) : total ? "NONE" : "-" );
				}
			}
		}
	}
	palette = ccTarget == CC_NUM_TARGETS - 1;
	trap_Cvar_Set( "ui_cc_ctarget", va( "%s COLOURS", ccTarget == CC_NUM_TARGETS - 1 ? "HAIR" : ccSlotTitles[ccTargetSlot[ccTarget]] ) );
	for ( k = 0; k < CC_CHANNELS; k++ ) {
		trap_Cvar_Set( va( "ui_cc_ch%i", k ), va( "%s%s: %s", k == ccChannel ? "> " : "",
			palette && k ? "-" : ccChannelNames[k], palette && k ? "-" : CC_ColourLabel( ccTarget, k ) ) );
	}
	trap_Cvar_Set( "ui_cc_family", ccFamilyCount[palette] ? ccFamilies[palette][ccFamily[palette]].label : "" );
	trap_Cvar_Set( "ui_cc_hcolour", CC_ColourLabel( CC_NUM_TARGETS - 1, 0 ) );
	for ( k = 0, rank = ccSkinTone; sp && k < sp->numTones; k++ ) {		// tones and eyes: of the species
		if ( sp->tones[k] == ccSkinTone ) {
			rank = k;
		}
	}
	trap_Cvar_Set( "ui_cc_skintone", !CC_ToneOffered() ? "-" : ccSkinTone >= 0 ? va( "%s  (%i/%i)", ccPalette[2][ccSkinTone].label, rank + 1,
		sp ? sp->numTones : ccPaletteCount[2] ) : "DEFAULT" );
	for ( k = 0, rank = ccEyeColour; sp && k < sp->numEyes; k++ ) {
		if ( sp->eyes[k] == ccEyeColour ) {
			rank = k;
		}
	}
	trap_Cvar_Set( "ui_cc_eyes", !CC_EyesOffered() ? "-" : ccEyeColour >= 0 ? va( "%s  (%i/%i)", ccPalette[3][ccEyeColour].label, rank + 1,
		sp ? sp->numEyes : ccPaletteCount[3] ) : "DEFAULT" );
	trap_Cvar_Set( "ui_cc_species", sp ? va( "%s  (%i/%i)", sp->label, (int)( sp - ccSpeciesList ) + 1, ccNumSpecies ) : "-" );
	trap_Cvar_Set( "ui_cc_gender", va( "%s%s", ccGender ? "FEMININE" : "MASCULINE",
		CC_GenderOffered( !ccGender ) ? "" : "  (only)" ) );
	trap_Cvar_Set( "ui_cc_feattitle", sp && Q_stricmp( sp->feature, "-" ) ? sp->feature : "SPECIES FEATURE" );
	// MAKEUP: eyeliner, eyeshadow, lipstick and their makeup colours, freckles, scar, vitiligo
	for ( i = 0; i < CC_COSMETICS; i++ ) {
		static const char *names[CC_COSMETICS] = { "Eyeliner", "Eyeshadow", "Lipstick", "Freckles", "Scar", "Vitiligo" };
		qboolean on = (qboolean)( CC_MakeupOffered() && ccCosmeticCount[i] );

		trap_Cvar_Set( va( "ui_cc_cos%i", i ), !on ? "-" : ccCosmetic[i] < 0 ? "NONE"
			: va( "%s %i  (%i/%i)", names[i], ccCosmetic[i] + 1, ccCosmetic[i] + 1, ccCosmeticCount[i] ) );
		if ( i < 3 ) {
			trap_Cvar_Set( va( "ui_cc_coscolour%i", i ), !on || ccCosmetic[i] < 0 || ccCosmeticColour[i] >= ccPaletteCount[CC_MAKEUP] ? "-"
				: va( "%s  (%i/%i)", ccPalette[CC_MAKEUP][ccCosmeticColour[i]].label, ccCosmeticColour[i] + 1, ccPaletteCount[CC_MAKEUP] ) );
		}
	}
	// DETAILS: horn colour, the head's pattern (markings, tattoo) and the own part's (head tail markings)
	for ( k = 0, rank = -1; sp && k < sp->numHorns; k++ ) {
		if ( sp->horns[k] == ccHornColour ) {
			rank = k;
		}
	}
	trap_Cvar_Set( "ui_cc_horncolour", !sp || !sp->numHorns ? "-" : ccHornColour < 0 ? "DEFAULT"
		: va( "%s  (%i/%i)", ccPalette[CC_DETAILS][ccHornColour].label, rank + 1, sp->numHorns ) );
	for ( i = 0; i < 2; i++ ) {
		short	list[80];
		int		n = CC_PatternList( sp, i, list ), c;

		for ( k = 0, rank = -1; k < n; k++ ) {
			if ( list[k] == ccPattern[i] ) {
				rank = k;
			}
		}
		trap_Cvar_Set( va( "ui_cc_mark%ititle", i ), sp && sp->patternTitle[i][0] ? sp->patternTitle[i]
			: i ? "OWN PART MARKINGS" : "MARKINGS" );
		trap_Cvar_Set( va( "ui_cc_mark%i", i ), !n ? "-" : ccPattern[i] < 0 ? "NONE" : va( "Pattern %i  (%i/%i)", rank + 1, rank + 1, n ) );
		for ( k = 0, rank = -1; sp && k < sp->numPatternColours[i]; k++ ) {
			if ( sp->patternColours[i][k] == ccPatternColour[i] ) {
				rank = k;
			}
		}
		c = ccPatternColour[i];
		trap_Cvar_Set( va( "ui_cc_markcolour%i", i ), ccPattern[i] < 0 || c < 0 ? "-"
			: va( "%s  (%i/%i)", ccPalette[CC_DETAILS][c].label, rank + 1, sp ? sp->numPatternColours[i] : 0 ) );
	}
	CC_ModelCode( code, sizeof( code ) );
	trap_Cvar_Set( "ui_cc_code", code );
	CC_Code( code, sizeof( code ) );
	k = CC_ColourCode( colours, sizeof( colours ) );
	trap_Cvar_Set( "ui_cc_skin", colours[0] ? colours : "default" );
	trap_Cvar_Set( "ui_cc_colors", va( "%s/%s", colours, code ) );	// the preview's colours (tr_charcolors.cpp)
	trap_Cvar_Set( "ui_cc_note", k == CC_MAX_ENTRIES ? va( "At most %i colours can be chosen", CC_MAX_ENTRIES ) : "" );
	CC_Layout();
}

/*
The choice from a model's parts code (and from older, eight-slot codes with an outfit colour digit).
*/
static void CC_SetFromCode( const char *code ) {
	int			i;
	char		id[3];
	size_t		len = strlen( code );

	ccGender = 0;
	if ( len == 2 * 8 + 1 ) {	// eight slots and the old single outfit colour: drop the colour
		len--;
	} else if ( len > 2 * 8 + 1 && ( len & 1 ) ) {	// "f" after the parts: feminine
		ccGender = code[len - 1] == 'f' || code[len - 1] == 'F';
		len--;
	}
	for ( i = 0; i < CC_NUM_SLOTS; i++ ) {
		ccChoice[i] = -1;
		if ( (int)len >= 2 * i + 2 ) {
			id[0] = code[2 * i];
			id[1] = code[2 * i + 1];
			id[2] = 0;
			if ( CC_IsStyleSlot( i ) ) {
				ccPart_t *part = CC_PartById( id );
				ccChoice[i] = part ? CC_FindStyle( i, part->label ) : -1;
			} else {
				ccChoice[i] = CC_FindInSlot( i, id );
				if ( ccChoice[i] >= 0 && ccParts[ccSlotParts[i][ccChoice[i]]].unlisted ) {
					int v, base;		// a variant: the piece it is a variant of is the choice

					for ( v = 0; v < ccNumVariants; v++ ) {
						if ( !Q_stricmp( ccVariants[v].other, id ) && ( base = CC_FindInSlot( i, ccVariants[v].id ) ) >= 0 ) {
							ccChoice[i] = base;
							break;
						}
					}
				}
			}
		}
		if ( ccChoice[i] < 0 && ( ccSlotRequired[i] || ( !len && ccSlotDefault[i][0] ) ) ) {
			ccChoice[i] = CC_IsStyleSlot( i ) ? CC_FindStyle( i, ccSlotDefault[i] ) : CC_FindInSlot( i, ccSlotDefault[i] );
			if ( ccChoice[i] < 0 && ccSlotRequired[i] && ccSlotCount[i] ) {
				ccChoice[i] = 0;
			}
		}
	}
}

static void CC_FreePreview( void ) {
	if ( ccGhoul2 ) {
		trap_CC_G2_CleanModels( &ccGhoul2 );
		ccGhoul2 = NULL;
	}
	ccShownCode[0] = 0;
}

/*
Opening the menu: start from the player's current character if it is a created one, else from the
last one made here, else from the default.
*/
static void CC_Open( void ) {
	char	model[MAX_QPATH];
	char	*slash;

	if ( !ccLoaded ) {
		ccLoaded = qtrue;
		CC_LoadParts();
		CC_LoadRules();
		CC_LoadPalette();
		CC_LoadSpecies();
		CC_LoadDefaults();
	}
	CC_LoadIdle();
	CC_LoadAnims();
	ccPhysTab = qfalse;
	ccSelSlot = -1;
	trap_Cvar_Set( "ui_cc_anim", ccAnims[ccAnim].label );
	trap_Cvar_Set( "ui_cc_physpiece", "" );
	ccShut = ccClosePending = ccCloseAfter = qfalse;
	ccCapture = 0;
	CC_FreePreview();		// models are thrown away between maps: never keep an old instance
	ccPreviewSkin = trap_R_RegisterSkin( CC_PREVIEW_SKIN );
	trap_Cvar_VariableStringBuffer( "model", model, sizeof( model ) );
	if ( !Q_stricmpn( model, "cc_", 3 ) ) {
		slash = strchr( model, '/' );
		CC_ParseColourCode( slash && Q_stricmp( slash + 1, "default" ) ? slash + 1 : "" );
		if ( slash ) {
			*slash = 0;
		}
		CC_SetFromCode( model + 3 );
	} else {
		trap_Cvar_VariableStringBuffer( "ui_cc_code", model, sizeof( model ) );
		CC_SetFromCode( model );
		trap_Cvar_VariableStringBuffer( "ui_cc_skin", model, sizeof( model ) );
		CC_ParseColourCode( Q_stricmp( model, "default" ) ? model : "" );
	}
	CC_GuessSpecies();
	CC_Publish();
}

static void CC_Step( int slot, int dir ) {
	int count = CC_IsStyleSlot( slot ) ? ccStyleCount[slot] : ccSlotCount[slot];
	int lowest = CC_Needed( slot ) ? 0 : -1;
	int tries;

	if ( !count || ccLockedBy[slot] >= 0 ) {	// a slot another piece took over cannot be changed
		return;
	}
	if ( CC_IsStyleSlot( slot ) && !CC_StyleOffered( slot ) ) {
		return;									// the species or the head has no eyebrows, no facial hair
	}
	for ( tries = 0; tries <= count + 1; tries++ ) {	// on to the next the species may wear
		ccChoice[slot] += dir;
		if ( ccChoice[slot] >= count ) {
			ccChoice[slot] = lowest;
		} else if ( ccChoice[slot] < lowest ) {
			ccChoice[slot] = count - 1;
		}
		if ( ccChoice[slot] < 0 || CC_IsStyleSlot( slot ) || CC_Allowed( slot, ccChoice[slot] ) ) {
			break;
		}
	}
	CC_Publish();
}

/*
Steps the helmet slot through one of its two lists (CC_HelmCount); none comes after the last. From a
piece of the other list it starts at none: the slot wears one piece.
*/
static void CC_StepHelm( qboolean open, int dir ) {
	int count = ccSlotCount[S_HELM], at = ccChoice[S_HELM], tries;

	if ( !count || ccLockedBy[S_HELM] >= 0 ) {
		return;
	}
	if ( at >= 0 && ccParts[ccSlotParts[S_HELM][at]].keepsHair != open ) {
		at = -1;
	}
	for ( tries = 0; tries <= count + 1; tries++ ) {
		at += dir;
		if ( at >= count ) {
			at = -1;
		} else if ( at < -1 ) {
			at = count - 1;
		}
		if ( at < 0 || ( ccParts[ccSlotParts[S_HELM][at]].keepsHair == open && CC_Allowed( S_HELM, at ) ) ) {
			break;
		}
	}
	ccChoice[S_HELM] = at;
	CC_Publish();
}

/*
Steps a choice through a species' list of palette indices (skin tones, eye colours); -1, the head's
own, comes before the first where it is allowed.
*/
static void CC_StepList( int *value, const short *list, int count, qboolean allowDefault, int dir ) {
	int at = -1, i;

	for ( i = 0; i < count; i++ ) {
		if ( list[i] == *value ) {
			at = i;
		}
	}
	at += dir;
	if ( at >= count ) {
		at = allowDefault ? -1 : 0;
	} else if ( at < ( allowDefault ? -1 : 0 ) ) {
		at = count - 1;
	}
	*value = at >= 0 && at < count ? list[at] : -1;
	CC_Publish();
}

/*
Another species: what the character wears that the species may not is put right by CC_Validate (its
first head, its own part, one of its tones).
*/
static void CC_StepSpecies( int dir ) {
	if ( !ccNumSpecies ) {
		return;
	}
	ccSpecies = ( ( ccSpecies + dir ) % ccNumSpecies + ccNumSpecies ) % ccNumSpecies;
	if ( ccChoice[S_BROW] < 0 && strchr( ccSpeciesList[ccSpecies].flags, 'b' ) ) {
		ccChoice[S_BROW] = CC_FindStyle( S_BROW, ccSlotDefault[S_BROW] );	// eyebrows back with a species that has them
	}
	CC_Publish();
}

/*
Steps a palette choice: -1 (the part's own) and then each entry.
*/
static void CC_StepIndex( int *value, int count, int dir ) {
	*value += dir;
	if ( *value >= count ) {
		*value = -1;
	} else if ( *value < -1 ) {
		*value = count - 1;
	}
	CC_Publish();
}

static void CC_StepHairColour( int dir ) {
	int *c = &ccColour[CC_NUM_TARGETS - 1][0];

	*c += dir;
	if ( *c >= ccPaletteCount[1] ) {
		*c = -1;
	} else if ( *c < -1 ) {
		*c = ccPaletteCount[1] - 1;
	}
	CC_Publish();
}

static void CC_SetColour( int index ) {
	int palette = ccTarget == CC_NUM_TARGETS - 1;
	int channel = palette ? 0 : ccChannel;
	char code[MAX_QPATH];

	if ( index >= ccPaletteCount[palette] ) {
		return;
	}
	if ( index >= 0 && ccColour[ccTarget][channel] < 0 && CC_ColourCode( code, sizeof( code ) ) >= CC_MAX_ENTRIES ) {
		trap_Cvar_Set( "ui_cc_note", va( "At most %i colours can be chosen", CC_MAX_ENTRIES ) );
		return;
	}
	ccColour[ccTarget][channel] = index;
	if ( index >= 0 ) {
		ccFamily[palette] = ccPalette[palette][index].family;
	}
	CC_Publish();
}

static void CC_Random( void ) {
	ccSpecies_t	*sp;
	int			i, t, k;

	if ( ccNumSpecies ) {
		ccSpecies = rand() % ccNumSpecies;
	}
	sp = CC_CurrentSpecies();
	ccGender = rand() & 1;
	if ( !CC_GenderOffered( ccGender ) ) {
		ccGender = !ccGender;
	}
	for ( i = 0; i < CC_NUM_SLOTS; i++ ) {			// in slot order: the head before its hair and own part
		int count = CC_IsStyleSlot( i ) ? ccStyleCount[i] : CC_AllowedCount( i, 0, NULL, -1, NULL );

		if ( !count || ( CC_IsStyleSlot( i ) && !CC_StyleOffered( i ) ) ) {
			ccChoice[i] = -1;
			continue;
		}
		if ( !CC_Needed( i ) && ( rand() & 3 ) == 0 ) {
			ccChoice[i] = -1;
		} else if ( CC_IsStyleSlot( i ) ) {
			ccChoice[i] = rand() % count;
		} else {
			CC_AllowedCount( i, rand() % count, &ccChoice[i], -1, NULL );
		}
	}
	if ( sp ) {									// the species' tones, eye colours, horn colours and patterns
		ccSkinTone = CC_ToneOffered() && ( strchr( sp->flags, 't' ) || rand() % 3 ) ? sp->tones[rand() % sp->numTones] : -1;
		ccEyeColour = CC_EyesOffered() && ( rand() & 1 ) ? sp->eyes[rand() % sp->numEyes] : -1;
		ccHornColour = sp->numHorns && ( rand() & 1 ) ? sp->horns[rand() % sp->numHorns] : -1;
		for ( k = 0; k < 2; k++ ) {
			short	list[80];
			int		n = CC_PatternList( sp, k, list );

			ccPattern[k] = n && ( rand() % 3 ) == 0 ? list[rand() % n] : -1;
			ccPatternColour[k] = ccPattern[k] >= 0 && sp->numPatternColours[k]
				? sp->patternColours[k][rand() % sp->numPatternColours[k]] : -1;
		}
		for ( k = 0; k < CC_COSMETICS; k++ ) {		// now and then some makeup, freckles, a scar
			ccCosmetic[k] = CC_MakeupOffered() && ccCosmeticCount[k] && ( rand() % 5 ) == 0 ? rand() % ccCosmeticCount[k] : -1;
			if ( k < 3 && ccPaletteCount[CC_MAKEUP] ) {
				ccCosmeticColour[k] = rand() % ccPaletteCount[CC_MAKEUP];
			}
		}
	} else {
		ccSkinTone = ccPaletteCount[2] && ( rand() % 3 ) ? rand() % ccPaletteCount[2] : -1;
		ccEyeColour = ccPaletteCount[3] && ( rand() & 1 ) ? rand() % ccPaletteCount[3] : -1;
	}
	for ( t = 0; t < CC_NUM_TARGETS; t++ ) {		// now and then a colour, mostly the pieces' own
		for ( k = 0; k < CC_CHANNELS; k++ ) {
			int palette = t == CC_NUM_TARGETS - 1;

			ccColour[t][k] = ( !palette || !k ) && ccPaletteCount[palette] && ( rand() % 3 ) == 0
				? rand() % ccPaletteCount[palette] : -1;
		}
	}
	CC_Publish();
}

static void CC_Apply( void ) {
	char	code[2 * CC_NUM_SLOTS + 2];
	char	colours[MAX_QPATH];

	CC_Resolve();
	CC_ModelCode( code, sizeof( code ) );
	CC_ColourCode( colours, sizeof( colours ) );
	trap_Cvar_Set( "model", va( "cc_%s/%s", code, colours[0] ? colours : "default" ) );
	trap_Cvar_Set( "team_model", va( "cc_%s/%s", code, colours[0] ? colours : "default" ) );
	trap_Cvar_Set( "ui_cc_active", "1" );
	// its portrait: the portrait box as drawn two frames from now (so that it shows this character
	// in these colours) becomes the character's picture. Only while the menu is drawing it.
	Com_sprintf( ccCaptureModel, sizeof( ccCaptureModel ), "cc_%s/%s", code, colours[0] ? colours : "default" );
	trap_Cvar_Set( "ui_cc_applied", ccCaptureModel );		// the PLAYER page's custom character tile (ui_charselect.c)
	ccCapture = 2;
	ccCaptureTime = uiInfo.uiDC.realTime;
}

/*
uiScript charCreator <command> [argument]

	open | close					the menu opens or closes (onOpen, onClose)
	next | prev <slot>				step a slot (head hair helm tors arms legs boot pack brow beard feat)
	next | prev wear				step the helmet slot's headwear (worn with the hair); helm steps its helmets
	next | prev species				step the species
	next | prev gender				masculine or feminine: faces, the female body's outfits and heads, voice
	next | prev horncolour			step the horn colour
	next | prev mark0 | mark1		step the head's pattern (markings, tattoo), the own part's (head tails)
	next | prev markcolour0 | 1		step a pattern's colour
	next | prev cos0-5				step eyeliner, eyeshadow, lipstick, freckles, scar, vitiligo (human heads)
	next | prev coscolour0-2		step the makeup colour of eyeliner, eyeshadow, lipstick
	next | prev hcolour				step the hair colour
	next | prev skintone | eyes		step the skin tone, the eye colour (the species')
	target <next | prev | n>		which piece the palette colours (0-4 helmet to boots, 5 hair)
	channel <0-3>					which of its channels
	family <next | prev | n>		the palette's page
	colour <index | default>		colour the channel with a palette colour, or its own again
	random, turn <degrees>
	apply							the player's character becomes this one, and the portrait box its picture
	done							apply, and close the menu once the picture is taken (the APPLY button)
	pick <n>						the PLAYER page's character grid: tile n as a click on it (0 the custom one)
	page							a page showing the chosen character opened: its model is made afresh
	list <slot>						print what the species and head may wear in a slot (tests)
	wear <slot> <id | none>			wear a given part, as picked in its row; wear species <key>, wear gender <m|f>;
									prints the character's code as worn (tests)

Also a console command (ui_atoms.c), so the creator can be bound to a key and driven by scripts:
	charCreator menu [name]	bring up the creator (or another menu) from anywhere, closing the others
	charCreator popup [name]	open it on top of the menus that are open
	charCreator hide			leave the menus
	charCreator show <group>	show an item group of the focused menu
	charCreator tab <a|o|c>	show the creator's appearance, outfit or colours tab
	charCreator mouse <x> <y> <0|1> | off
							a mouse for scripts (640x480 screen, button up or down) instead of the
							real one: tests drag the preview and click the palette with it
*/
/*
The animations the PHYSICS tab offers (CC_ANIMS_FILE, which the menu's package brings): the first is the idle the preview stands in. A clip named "A/B" is A where
the new animations are installed (the animation table has their rows) and B where not.
*/
static void CC_LoadAnims( void ) {
	const char	*p;
	qboolean	newSystem;
	int			i, k, n = 0, first;
	float		fps;

	memset( ccAnims, 0, sizeof( ccAnims ) );
	Q_strncpyz( ccAnims[0].label, "IDLE", sizeof( ccAnims[0].label ) );
	ccNumAnims = 1;
	if ( CC_ReadWholeFile( CC_ANIMS_FILE ) ) {
		p = ccFileBuffer;
		while ( ccNumAnims < CC_MAX_ANIMS ) {
			ccAnim_t	*a = &ccAnims[ccNumAnims];
			const char	*token = COM_ParseExt( &p, qtrue );

			if ( !token[0] ) {
				break;
			}
			Q_strncpyz( a->label, token, sizeof( a->label ) );
			a->kind = atoi( COM_ParseExt( &p, qfalse ) );
			a->speed = atof( COM_ParseExt( &p, qfalse ) );
			for ( k = 0; k < CC_ANIM_CLIPS; k++ ) {
				token = COM_ParseExt( &p, qfalse );
				if ( !token[0] ) {
					break;
				}
				Q_strncpyz( a->clip[k], token, sizeof( a->clip[k] ) );
				a->numClips = k + 1;
			}
			if ( a->numClips ) {
				ccNumAnims++;
			}
		}
	}
	if ( !CC_ReadWholeFile( CC_ANIM_FILE ) ) {
		ccNumAnims = 1;
		return;
	}
	newSystem = CC_AnimRow( "NEW_BOTH_STAND1", &first, &k, &fps );
	for ( i = 1; i < ccNumAnims; i++ ) {			// their rows; one without them is not offered
		ccAnim_t	*a = &ccAnims[i];
		qboolean	found = qtrue;

		for ( k = 0; k < a->numClips; k++ ) {
			char *slash = strchr( a->clip[k], '/' );

			if ( slash ) {
				if ( newSystem ) {
					*slash = 0;
				} else {
					memmove( a->clip[k], slash + 1, strlen( slash + 1 ) + 1 );
				}
			}
			if ( !CC_AnimRow( a->clip[k], &a->first[k], &a->count[k], &a->fps[k] ) ) {
				found = qfalse;
			}
		}
		if ( found ) {
			ccAnims[++n] = *a;
		}
	}
	ccNumAnims = n + 1;
	if ( ccAnim >= ccNumAnims ) {
		ccAnim = 0;
	}
}

// a console command of the renderer's, before whatever else waits in the command buffer
static void CC_Console( const char *text ) {
	trap_Cmd_ExecuteText( EXEC_INSERT, va( "%s\n", text ) );
}

// every model of the preview plays these frames (blended in over a tenth of a second)
static int ccPlayBlend = 100;

static void CC_PlayFrames( int first, int count, float fps, qboolean loop ) {
	int i;

	if ( !ccGhoul2 ) {
		return;
	}
	for ( i = 0; i < ccModelCount; i++ ) {
		trap_CC_G2_SetBoneAnim( ccGhoul2, i, "model_root", first, first + count,
			( loop ? BONE_ANIM_OVERRIDE_LOOP : BONE_ANIM_OVERRIDE_FREEZE ) | ( ccPlayBlend ? BONE_ANIM_BLEND : 0 ), fps / 20.0f,
			uiInfo.uiDC.realTime, -1, ccPlayBlend );
	}
	ccAnimGen = ccPreviewGen;
}

static void CC_PlaySegment( void ) {
	const ccAnim_t *a = &ccAnims[ccAnim];

	if ( ccAnimSeg < 0 || !a->numClips ) {
		CC_PlayFrames( ccIdleFirst, ccIdleCount, ccIdleFps, qtrue );
	} else {
		// one clip that travels or stands loops by itself; a sequence's clips are held at their ends
		CC_PlayFrames( a->first[ccAnimSeg], a->count[ccAnimSeg], a->fps[ccAnimSeg],
			(qboolean)( a->numClips == 1 && a->kind <= CC_ANIM_TRAVEL && trap_Cvar_VariableValue( "ui_cc_animloop" ) != 0 ) );
	}
}

// the chosen animation from its start
static void CC_AnimBegin( void ) {
	const ccAnim_t *a = &ccAnims[ccAnim];

	ccAnimSeg = a->numClips ? 0 : -1;
	ccAnimSegStart = ccAnimLast = uiInfo.uiDC.realTime;
	ccJumpAir = (qboolean)( a->kind >= CC_ANIM_JUMP );
	ccJumpHeld = (qboolean)( a->kind == CC_ANIM_FORCE );
	ccJumpUp = ccJumpAir ? 225 : 0;
	ccTravel[2] = 0;
	CC_PlaySegment();
	trap_Cvar_Set( "ui_cc_anim", a->label );
}

/*
A frame of the PHYSICS tab's animation: the next clip of a sequence when this one is through (a
jump's air lasts until it lands), the start again or the idle at its end, and where the character
would be by now in a game: the renderer adds that to the preview's place for the physics
(r_clothTravel), so the cloth feels a run begin and end and a jump rise, fall and land.
*/
static void CC_AnimFrame( void ) {
	const ccAnim_t	*a = &ccAnims[ccAnim];
	int				now = uiInfo.uiDC.realTime;
	float			dt = ( now - ccAnimLast ) * 0.001f;
	qboolean		loop = (qboolean)( trap_Cvar_VariableValue( "ui_cc_animloop" ) != 0 );

	ccAnimLast = now;
	if ( dt < 0 || dt > 0.25f ) {
		dt = 0;
	}
	if ( ccAnimSeg >= 0 ) {
		int			length = (int)( a->count[ccAnimSeg] * 1000 / ( a->fps[ccAnimSeg] > 0 ? a->fps[ccAnimSeg] : 20 ) );
		qboolean	through = (qboolean)( now - ccAnimSegStart >= length );
		qboolean	jump = (qboolean)( a->kind >= CC_ANIM_JUMP && a->numClips == 3 );

		if ( jump && ccAnimSeg == 1 ) {
			through = (qboolean)!ccJumpAir;					// the air: until the landing
		} else if ( jump && ccAnimSeg == 0 && !ccJumpAir ) {
			through = qtrue;								// landed during the jump's own clip
			ccAnimSeg = 1;
		}
		if ( a->numClips == 1 && a->kind <= CC_ANIM_TRAVEL && loop ) {
			through = qfalse;								// loops by itself
		}
		if ( through ) {
			if ( ccAnimSeg + 1 < a->numClips ) {
				ccAnimSeg++;
				ccAnimSegStart = now;
				CC_PlaySegment();
			} else if ( loop ) {
				CC_AnimBegin();
			} else {
				ccAnimSeg = -1;
				CC_PlaySegment();
			}
		}
	}
	if ( ccAnimGen != ccPreviewGen ) {
		CC_PlaySegment();									// the preview was rebuilt: its models stand in the idle
	}
	if ( ccJumpAir ) {
		if ( ccJumpHeld ) {									// bg_pmove.c: jump held with Force jump 3
			if ( ccTravel[2] < 384 ) {
				ccJumpUp = ( 384 - ccTravel[2] ) / 384 * 84 + 225;
			} else {
				ccJumpHeld = qfalse;
				ccJumpUp = ccJumpUp > 225 ? 225 : ccJumpUp;
			}
		}
		ccTravel[2] += dt * ccJumpUp;
		if ( !ccJumpHeld ) {
			ccJumpUp -= 800 * dt;
		}
		if ( ccTravel[2] <= 0 && ccJumpUp < 0 ) {
			ccTravel[2] = 0;
			ccJumpUp = 0;
			ccJumpAir = qfalse;
		}
	}
	if ( a->kind == CC_ANIM_TRAVEL && ccAnimSeg >= 0 ) {
		vec3_t angles, forward;

		VectorSet( angles, 0, ccYaw, 0 );
		AngleVectors( angles, forward, NULL, NULL );
		ccTravel[0] += dt * a->speed * forward[0];
		ccTravel[1] += dt * a->speed * forward[1];
	}
	trap_Cvar_Set( "r_clothTravel", va( "%.2f %.2f %.2f", ccTravel[0], ccTravel[1], ccTravel[2] ) );
}

// the piece in a slot becomes the one selected: outlined, and its cloth or hair the one the sliders tune
static void CC_SelectSlot( int slot ) {
	if ( slot < 0 || slot >= CC_NUM_SLOTS || !Q_stricmp( ccWorn[slot], "00" ) ) {
		return;
	}
	ccSelSlot = slot;
	CC_Console( va( "clothphys_edit part %s", ccWorn[slot] ) );
}

static int CC_SlotWearing( const char *id ) {
	int i;

	for ( i = 0; i < CC_NUM_SLOTS; i++ ) {
		if ( !Q_stricmp( ccWorn[i], id ) ) {
			return i;
		}
	}
	return -1;
}

// the PHYSICS tab opens or closes
static void CC_PhysTab( qboolean on ) {
	if ( on == ccPhysTab ) {
		return;
	}
	ccPhysTab = on;
	ccPhysKey[0] = 0;
	ccPickWait = 0;
	if ( on ) {
		if ( !trap_Cvar_VariableValue( "ui_cc_animset" ) ) {		// (once: the animations loop until it is switched off)
			trap_Cvar_Set( "ui_cc_animset", "1" );
			trap_Cvar_Set( "ui_cc_animloop", "1" );
		}
		VectorClear( ccTravel );
		CC_AnimBegin();
		if ( ccSelSlot >= 0 && Q_stricmp( ccWorn[ccSelSlot], "00" ) ) {
			CC_SelectSlot( ccSelSlot );
		} else {
			ccSelSlot = -1;
			CC_Console( "clothphys_edit" );						// the first piece with physics on the preview
		}
	} else {
		ccAnimSeg = -1;
		ccPlayBlend = 0;				// at once: the portrait may be taken in the next frames (APPLY)
		CC_PlaySegment();
		ccPlayBlend = 100;
		ccOutlineSet[0] = 0;
		trap_Cvar_Set( "r_partOutline", "" );
		trap_Cvar_Set( "r_clothTravel", "" );
		trap_Cvar_Set( "r_partPick", "" );
		CC_Console( "clothphys_edit none" );
	}
}

/*
A frame of the PHYSICS tab, with the preview's rectangle: the answer to a click on the preview, the
piece the renderer is editing (the tab's own buttons step through the pieces with physics there:
clothphys_edit next), the outline round the selected piece and the row that names it.
*/
static void CC_PhysFrame( rectDef_t *rect ) {
	char		text[64], key[16];
	ccPart_t	*part;

	if ( ccPickWait > 0 ) {
		trap_Cvar_VariableStringBuffer( "r_partPicked", text, sizeof( text ) );
		if ( text[0] ) {
			ccPickWait = 0;
			trap_Cvar_Set( "r_partPicked", "" );
			if ( Q_stricmp( text, "none" ) ) {
				CC_SelectSlot( CC_SlotWearing( text ) );
			}
		} else if ( !--ccPickWait ) {
			trap_Cvar_Set( "r_partPick", "" );
		}
	}
	trap_Cvar_VariableStringBuffer( "r_clothItem", key, sizeof( key ) );
	if ( strcmp( key, ccPhysKey ) ) {
		Q_strncpyz( ccPhysKey, key, sizeof( ccPhysKey ) );
		if ( key[0] ) {									// its part: the key without its last character
			int slot;

			key[strlen( key ) - 1] = 0;
			slot = CC_SlotWearing( key );
			if ( slot >= 0 ) {
				ccSelSlot = slot;
			}
		}
	}
	if ( ccSelSlot >= 0 && !Q_stricmp( ccWorn[ccSelSlot], "00" ) ) {
		ccSelSlot = -1;
	}
	part = ccSelSlot >= 0 ? CC_PartById( ccWorn[ccSelSlot] ) : NULL;
	if ( ccSelSlot >= 0 ) {
		Com_sprintf( text, sizeof( text ), "%s %i %i", ccWorn[ccSelSlot], (int)( rect->x * uiInfo.uiDC.xscale ),
			(int)( rect->y * uiInfo.uiDC.yscale ) );
	} else {
		text[0] = 0;
	}
	if ( strcmp( text, ccOutlineSet ) ) {
		Q_strncpyz( ccOutlineSet, text, sizeof( ccOutlineSet ) );
		trap_Cvar_Set( "r_partOutline", text );
	}
	if ( ccSelSlot < 0 ) {
		Q_strncpyz( text, "CLICK A PIECE", sizeof( text ) );
	} else {
		char label[64];

		trap_Cvar_VariableStringBuffer( "r_clothLabel", label, sizeof( label ) );
		Com_sprintf( text, sizeof( text ), "%s  (%s)", part ? part->label : ccWorn[ccSelSlot],
			!ccPhysKey[0] ? "no physics" : strstr( label, "cloth" ) ? "cloth" : "hair" );
	}
	trap_Cvar_Set( "ui_cc_physpiece", text );
	// the sliders only while there is something of the piece to tune
	trap_Cvar_Set( "ui_cc_show_phys", ccPhysKey[0] ? "1" : "0" );
	trap_Cvar_Set( "ui_cc_show_nophys", ccPhysKey[0] ? "0" : "1" );
	// ... and those of hair alone (a chain's key ends in c, a cloth's in its number)
	trap_Cvar_Set( "ui_cc_show_physchain", ccPhysKey[0] && ccPhysKey[strlen( ccPhysKey ) - 1] == 'c' ? "1" : "0" );
}

/*
Whether a parts catalogue is installed (CC_LIST_FILE): without one the creator has nothing to offer, and
nothing opens it (the character grid has no custom tile, CUSTOMIZE and MAKE ONE do not show). Asked once
for the UI module's life (a package change restarts it); the cvar ui_cc_available says it to the menus.
*/
qboolean UI_CC_Available( void ) {
	static int	known = -1;

	if ( known < 0 ) {
		fileHandle_t	f = 0;
		int				len = trap_FS_FOpenFile( CC_LIST_FILE, &f, FS_READ );

		if ( f ) {
			trap_FS_FCloseFile( f );
		}
		known = len > 0;
		trap_Cvar_Set( "ui_cc_available", known ? "1" : "0" );
	}
	return (qboolean)known;
}

void UI_CC_Script( const char **args ) {
	const char	*command, *arg;
	char		name[64];
	int			slot, palette;

	if ( !String_Parse( args, &command ) ) {
		return;
	}
	Q_strncpyz( name, command, sizeof( name ) );	// UI_Argv has one buffer: copy before reading on
	command = name;
	if ( !Q_stricmp( command, "menu" ) ) {
		trap_Key_SetCatcher( KEYCATCH_UI );
		Menus_CloseAll();
		if ( !String_Parse( args, &arg ) || !arg[0] ) {
			arg = "cc_creator";
		}
		if ( Q_stricmp( arg, "cc_creator" ) || UI_CC_Available() ) {		// (the creator: only with parts)
			Menus_ActivateByName( arg );
		}
	} else if ( !Q_stricmp( command, "popup" ) ) {
		// on top of what is open: on the main menu a pop-up alone gets replaced by the main menu
		trap_Key_SetCatcher( KEYCATCH_UI );
		if ( !String_Parse( args, &arg ) || !arg[0] ) {
			arg = "cc_creator";
		}
		if ( Q_stricmp( arg, "cc_creator" ) || UI_CC_Available() ) {		// (the creator: only with parts)
			Menus_OpenByName( arg );
		}
	} else if ( !Q_stricmp( command, "hide" ) ) {
		trap_Key_SetCatcher( trap_Key_GetCatcher() & ~KEYCATCH_UI );
		trap_Key_ClearStates();
		trap_Cvar_Set( "cl_paused", "0" );
		Menus_CloseAll();
	} else if ( !Q_stricmp( command, "show" ) ) {
		if ( String_Parse( args, &arg ) && Menu_GetFocused() ) {
			Menu_ShowItemByName( Menu_GetFocused(), arg, qtrue );
		}
	} else if ( !Q_stricmp( command, "mouse" ) ) {		// mouse <x> <y> <0|1> in 640x480, or mouse off
		if ( String_Parse( args, &arg ) ) {
			ccSimMouse = (qboolean)Q_stricmp( arg, "off" );
			ccSimX = atof( arg );
			if ( String_Parse( args, &arg ) ) {
				ccSimY = atof( arg );
			}
			if ( String_Parse( args, &arg ) ) {
				ccSimDown = (qboolean)( atoi( arg ) != 0 );
			}
		}
	} else if ( !Q_stricmp( command, "tab" ) ) {			// a, o, c or m: what the menu's tab buttons do
		menuDef_t *menu = Menus_FindByName( "cc_creator" );

		if ( menu && String_Parse( args, &arg ) ) {		// (d, the details once a tab of their own: on APPEARANCE)
			Menu_ShowItemByName( menu, "cc_tab_a", (qboolean)( arg[0] == 'a' || arg[0] == 'd' ) );
			Menu_ShowItemByName( menu, "cc_tab_o", (qboolean)( arg[0] == 'o' ) );
			Menu_ShowItemByName( menu, "cc_tab_c", (qboolean)( arg[0] == 'c' ) );
			Menu_ShowItemByName( menu, "cc_tab_m", (qboolean)( arg[0] == 'm' ) );
			// the open tab's lit plate over its button
			Menu_ShowItemByName( menu, "cc_tabon_a", (qboolean)( arg[0] == 'a' || arg[0] == 'd' ) );
			Menu_ShowItemByName( menu, "cc_tabon_o", (qboolean)( arg[0] == 'o' ) );
			Menu_ShowItemByName( menu, "cc_tabon_c", (qboolean)( arg[0] == 'c' ) );
			Menu_ShowItemByName( menu, "cc_tabon_m", (qboolean)( arg[0] == 'm' ) );
			Menu_ShowItemByName( menu, "cc_tab_p", (qboolean)( arg[0] == 'p' ) );
			Menu_ShowItemByName( menu, "cc_tabon_p", (qboolean)( arg[0] == 'p' ) );
			Menu_ShowItemByName( menu, "cc_random", (qboolean)( arg[0] != 'p' ) );
			CC_PhysTab( (qboolean)( arg[0] == 'p' ) );
		}
	} else if ( !Q_stricmp( command, "phys" ) ) {		// phys <0|1>: the PHYSICS tab closed or opened (the tab buttons)
		if ( String_Parse( args, &arg ) ) {
			CC_PhysTab( (qboolean)( atoi( arg ) != 0 ) );
		}
	} else if ( !Q_stricmp( command, "anim" ) ) {		// anim next | prev | <n> | play: the animation the preview plays
		if ( String_Parse( args, &arg ) && ccNumAnims ) {
			if ( Q_stricmp( arg, "play" ) ) {
				ccAnim = !Q_stricmp( arg, "next" ) ? ccAnim + 1 : !Q_stricmp( arg, "prev" ) ? ccAnim - 1 : atoi( arg );
				ccAnim = ( ccAnim % ccNumAnims + ccNumAnims ) % ccNumAnims;
			}
			if ( ccPhysTab ) {
				CC_AnimBegin();
			} else {
				trap_Cvar_Set( "ui_cc_anim", ccAnims[ccAnim].label );
			}
		}
	} else if ( !Q_stricmp( command, "physpiece" ) ) {	// physpiece next | prev | <slot>: the piece being tuned
		if ( String_Parse( args, &arg ) ) {
			if ( !Q_stricmp( arg, "next" ) || !Q_stricmp( arg, "prev" ) ) {
				CC_Console( va( "clothphys_edit %s", arg ) );
			} else {
				CC_SelectSlot( CC_SlotByName( arg ) );
			}
		}
	} else if ( !Q_stricmp( command, "physsave" ) ) {	// the sliders' settings saved as the piece's own
		CC_Console( "clothphys_save" );
	} else if ( !Q_stricmp( command, "physown" ) ) {	// ... or put back to what its data says
		CC_Console( "clothphys_defaults" );
	} else if ( !Q_stricmp( command, "list" ) ) {		// list <slot>: what the species and head may wear there
		if ( String_Parse( args, &arg ) && ( slot = CC_SlotByName( arg ) ) >= 0 ) {
			ccSpecies_t	*sp = CC_CurrentSpecies();
			int			i, n = 0;

			Com_Printf( "charCreator list %s: species %s, head %s\n", ccSlotNames[slot], sp ? sp->key : "-",
				ccChoice[S_HEAD] >= 0 ? ccParts[ccSlotParts[S_HEAD][ccChoice[S_HEAD]]].label : "-" );
			for ( i = 0; i < ccSlotCount[slot]; i++ ) {
				if ( CC_Allowed( slot, i ) ) {
					ccPart_t *part = &ccParts[ccSlotParts[slot][i]];

					Com_Printf( "  %s %s\n", part->id, part->label );
					n++;
				}
			}
			Com_Printf( "charCreator list %s: %i\n", ccSlotNames[slot], n );
		}
	} else if ( !Q_stricmp( command, "wear" ) ) {		// wear <slot> <part id | none>, wear species <key>, wear gender <m|f>
		char what[16];

		if ( String_Parse( args, &arg ) ) {				// (tests: a given piece, then "list" and the cvars tell what came of it)
			Q_strncpyz( what, arg, sizeof( what ) );
			if ( String_Parse( args, &arg ) ) {
				if ( !Q_stricmp( what, "species" ) ) {
					int i;

					for ( i = 0; i < ccNumSpecies; i++ ) {
						if ( !Q_stricmp( ccSpeciesList[i].key, arg ) ) {
							ccSpecies = i;
						}
					}
				} else if ( !Q_stricmp( what, "gender" ) ) {
					ccGender = arg[0] == 'f' || arg[0] == 'F';
				} else if ( ( slot = CC_SlotByName( what ) ) >= 0 && !CC_IsStyleSlot( slot ) ) {
					ccChoice[slot] = CC_FindInSlot( slot, arg );
				}
				{
					char worn[2 * CC_NUM_SLOTS + 2], id[16];

					Q_strncpyz( id, arg, sizeof( id ) );
					CC_Publish();
					trap_Cvar_VariableStringBuffer( "ui_cc_code", worn, sizeof( worn ) );
					Com_Printf( "charCreator wear %s %s: %s\n", what, id, worn );
				}
			}
		}
	} else if ( !Q_stricmp( command, "open" ) ) {
		CC_Open();
	} else if ( !Q_stricmp( command, "close" ) ) {
		CC_PhysTab( qfalse );
		CC_FreePreview();
	} else if ( !Q_stricmp( command, "random" ) ) {
		CC_Random();
	} else if ( !Q_stricmp( command, "apply" ) ) {
		CC_Apply();
	} else if ( !Q_stricmp( command, "done" ) ) {
		CC_PhysTab( qfalse );			// (the portrait is of the character standing, without an outline)
		CC_Apply();
		ccCloseAfter = qtrue;
	} else if ( !Q_stricmp( command, "pick" ) ) {		// pick <n>: the PLAYER page's grid tile n, as a click on it
		if ( String_Parse( args, &arg ) ) {
			UI_CC_PickTile( atoi( arg ) );
		}
	} else if ( !Q_stricmp( command, "page" ) ) {		// a page with the chosen character's model opened
		UI_CC_FreeSelected();
	} else if ( !Q_stricmp( command, "zoom" ) ) {		// zoom <0..1>: 0 the whole character, 1 the face
		if ( String_Parse( args, &arg ) ) {
			ccZoomTarget = atof( arg ) < 0 ? 0 : atof( arg ) > 1 ? 1 : atof( arg );
		}
	} else if ( !Q_stricmp( command, "turn" ) ) {
		if ( String_Parse( args, &arg ) ) {
			ccYaw = AngleNormalize360( ccYaw + atof( arg ) );
		}
	} else if ( !Q_stricmp( command, "target" ) || !Q_stricmp( command, "family" ) ) {
		qboolean	target = (qboolean)( command[0] == 't' || command[0] == 'T' );
		int			count, *value;

		palette = ccTarget == CC_NUM_TARGETS - 1;
		count = target ? CC_NUM_TARGETS : ccFamilyCount[palette];
		value = target ? &ccTarget : &ccFamily[palette];
		if ( !count || !String_Parse( args, &arg ) ) {
			return;
		}
		*value = !Q_stricmp( arg, "next" ) ? *value + 1 : !Q_stricmp( arg, "prev" ) ? *value - 1 : atoi( arg );
		*value = ( *value % count + count ) % count;
		if ( target && ccTarget == CC_NUM_TARGETS - 1 ) {
			ccChannel = 0;
		}
		CC_Publish();
	} else if ( !Q_stricmp( command, "channel" ) ) {
		if ( String_Parse( args, &arg ) ) {
			ccChannel = ccTarget == CC_NUM_TARGETS - 1 ? 0 : atoi( arg ) & 3;
			CC_Publish();
		}
	} else if ( !Q_stricmp( command, "colour" ) || !Q_stricmp( command, "color" ) ) {
		if ( String_Parse( args, &arg ) ) {
			CC_SetColour( !Q_stricmp( arg, "default" ) ? -1 : atoi( arg ) );
		}
	} else if ( !Q_stricmp( command, "next" ) || !Q_stricmp( command, "prev" ) ) {
		int dir = command[0] == 'n' || command[0] == 'N' ? 1 : -1;

		if ( !String_Parse( args, &arg ) ) {
			return;
		}
		if ( !Q_stricmp( arg, "hcolour" ) || !Q_stricmp( arg, "hcolor" ) ) {
			CC_StepHairColour( dir );
		} else if ( !Q_stricmp( arg, "skintone" ) ) {
			ccSpecies_t *sp = CC_CurrentSpecies();

			if ( sp ) {
				if ( CC_ToneOffered() ) {
					CC_StepList( &ccSkinTone, sp->tones, sp->numTones, (qboolean)!strchr( sp->flags, 't' ), dir );
				}
			} else {
				CC_StepIndex( &ccSkinTone, ccPaletteCount[2], dir );
			}
		} else if ( !Q_stricmp( arg, "eyes" ) ) {
			ccSpecies_t *sp = CC_CurrentSpecies();

			if ( sp ) {
				if ( CC_EyesOffered() ) {
					CC_StepList( &ccEyeColour, sp->eyes, sp->numEyes, qtrue, dir );
				}
			} else {
				CC_StepIndex( &ccEyeColour, ccPaletteCount[3], dir );
			}
		} else if ( !Q_stricmp( arg, "species" ) ) {
			CC_StepSpecies( dir );
		} else if ( !Q_stricmp( arg, "gender" ) ) {			// the other gender, if the species has a head for it
			if ( CC_GenderOffered( !ccGender ) ) {
				ccGender = !ccGender;
			}
			CC_Publish();
		} else if ( !Q_stricmpn( arg, "coscolour", 9 ) || !Q_stricmpn( arg, "coscolor", 8 ) ) {	// coscolour0-2
			int l = arg[strlen( arg ) - 1] - '0';

			if ( l >= 0 && l < 3 && ccCosmetic[l] >= 0 && ccPaletteCount[CC_MAKEUP] ) {
				ccCosmeticColour[l] = ( ccCosmeticColour[l] + dir + ccPaletteCount[CC_MAKEUP] ) % ccPaletteCount[CC_MAKEUP];
				CC_Publish();
			}
		} else if ( !Q_stricmpn( arg, "cos", 3 ) ) {						// cos0-5: eyeliner .. vitiligo
			ccSpecies_t	*sp = CC_CurrentSpecies();
			int			l = arg[3] - '0';

			if ( l >= 0 && l < CC_COSMETICS && ccCosmeticCount[l] && ( !sp || CC_MakeupOffered() ) ) {
				CC_StepIndex( &ccCosmetic[l], ccCosmeticCount[l], dir );
			}
		} else if ( !Q_stricmp( arg, "horncolour" ) || !Q_stricmp( arg, "horncolor" ) ) {
			ccSpecies_t *sp = CC_CurrentSpecies();

			if ( sp && sp->numHorns ) {
				CC_StepList( &ccHornColour, sp->horns, sp->numHorns, qtrue, dir );
			}
		} else if ( !Q_stricmpn( arg, "markcolour", 10 ) || !Q_stricmpn( arg, "markcolor", 9 ) ) {	// markcolour0 | 1
			ccSpecies_t	*sp = CC_CurrentSpecies();
			int			layer = arg[strlen( arg ) - 1] == '1';

			if ( sp && ccPattern[layer] >= 0 && sp->numPatternColours[layer] ) {
				CC_StepList( &ccPatternColour[layer], sp->patternColours[layer], sp->numPatternColours[layer], qfalse, dir );
			}
		} else if ( !Q_stricmpn( arg, "mark", 4 ) ) {					// mark0: the head's pattern, mark1: the own part's
			ccSpecies_t	*sp = CC_CurrentSpecies();
			int			layer = arg[4] == '1';
			short		list[80];
			int			n = CC_PatternList( sp, layer, list );

			if ( n ) {
				CC_StepList( &ccPattern[layer], list, n, qtrue, dir );
			}
		} else if ( !Q_stricmp( arg, "wear" ) ) {				// headwear worn with the hair
			CC_StepHelm( qtrue, dir );
		} else if ( ( slot = CC_SlotByName( arg ) ) == S_HELM ) {	// helmets, which cover it
			CC_StepHelm( qfalse, dir );
		} else if ( slot >= 0 ) {
			CC_Step( slot, dir );
		}
	}
}

/*
Makes the preview match what is worn.

The preview is not the joined model: every combination tried in the menu would then be loaded as a
model of its own and stay in memory until the next map. It is one Ghoul2 instance holding each worn
part as a separate model, all playing the same animation, so only the parts are ever loaded. They
are drawn with the preview's colour skin, whose colours follow ui_cc_colors (tr_charcolors.cpp). The joined
model is first built when the character is applied.
*/
static void CC_UpdatePreview( void ) {
	char		code[2 * CC_NUM_SLOTS + 2];
	int			now = uiInfo.uiDC.realTime;
	int			i, index;

	CC_ModelCode( code, sizeof( code ) );
	if ( ccGhoul2 && !strcmp( code, ccShownCode ) ) {
		return;
	}
	CC_FreePreview();
	ccModelCount = 0;
	ccPreviewGen++;
	Q_strncpyz( ccShownCode, code, sizeof( ccShownCode ) );
	for ( i = 0; i < CC_NUM_SLOTS; i++ ) {
		ccPart_t *part = CC_PartById( ccWorn[i] );

		if ( !Q_stricmp( ccWorn[i], "00" ) ) {
			continue;
		}
		// a feminine character: the female body's version where there is one (as char_composite.cpp joins it)
		index = trap_CC_G2_InitModel( &ccGhoul2, va( "models/players/_ccparts/%s%s.glm", ccWorn[i],
			ccGender && part && part->female ? "_f" : "" ), 0, ccPreviewSkin, 0, 0, 0 );
		if ( index < 0 || !ccGhoul2 ) {
			continue;
		}
		if ( index >= ccModelCount ) {
			ccModelCount = index + 1;
		}
		trap_CC_G2_SetBoneAnim( ccGhoul2, index, "model_root", ccIdleFirst, ccIdleFirst + ccIdleCount,
			BONE_ANIM_OVERRIDE_LOOP, ccIdleFps / 20.0f, now, -1, 0 );
	}
	// a torso that leaves the neck's base open (the bare one, round and V necks): the head's skirt of
	// chest skin under it, as char_composite.cpp joins it (heads stop at the neck's base: the skirt showed
	// through torsos that sit close on it); the female body's head's for a feminine character
	{
		ccPart_t *tors = CC_PartById( ccWorn[S_TORS] );

		if ( tors && tors->open && Q_stricmp( ccWorn[S_HEAD], "00" ) ) {
			fileHandle_t	file = 0;
			const char		*head = ccWorn[S_HEAD];
			// (the bare torso's own skirt, the male body's: char_composite.cpp CC_SkirtHead)
			char			kind = tors->cloth ? 'c' : ( tors->bare && !ccGender ) ? 'b' : 'k';

			if ( kind == 'b' ) {
				if ( trap_FS_FOpenFile( va( "models/players/_ccparts/%s_b.glm", head ), &file, FS_READ ) <= 0 ) {
					if ( file ) {
						trap_FS_FCloseFile( file );
					}
					file = 0;
					if ( trap_FS_FOpenFile( va( "models/players/_ccparts/%s_k.glm", head ), &file, FS_READ ) > 0 ) {
						kind = 'k';							// (a parts package from before "_b")
					}
				}
				if ( file ) {
					trap_FS_FCloseFile( file );
				}
				file = 0;
			}
			// (a head without a skirt of its own wears the one the package names: char_composite.cpp CC_SkirtHead)
			if ( trap_FS_FOpenFile( va( "models/players/_ccparts/%s_%c.glm", head, kind ), &file, FS_READ ) <= 0 ) {
				head = ccSkirtHead;
			}
			if ( file ) {
				trap_FS_FCloseFile( file );
			}
			index = !head[0] ? -1 : trap_CC_G2_InitModel( &ccGhoul2, va( "models/players/_ccparts/%s_%c%s.glm", head,
				kind, ccGender ? "f" : "" ), 0,
				ccPreviewSkin, 0, 0, 0 );
			if ( index >= 0 && ccGhoul2 ) {
				if ( index >= ccModelCount ) {
					ccModelCount = index + 1;
				}
				trap_CC_G2_SetBoneAnim( ccGhoul2, index, "model_root", ccIdleFirst, ccIdleFirst + ccIdleCount,
					BONE_ANIM_OVERRIDE_LOOP, ccIdleFps / 20.0f, now, -1, 0 );
			}
		}
	}
}

/*
The mouse: the real one, or the one the test scripts set with "charCreator mouse".
*/
static qboolean CC_MouseDown( void ) {
	return ccSimMouse ? ccSimDown : trap_Key_IsDown( A_MOUSE1 );
}

static float CC_CursorX( void ) {
	return ccSimMouse ? ccSimX : uiInfo.uiDC.cursorx;
}

static float CC_CursorY( void ) {
	return ccSimMouse ? ccSimY : uiInfo.uiDC.cursory;
}

/*
The same for the PLAYER page's owner draws (ui_charselect.c). A page stays drawn under a menu
opened on top of it (this creator, a dialog): its owner draws then see no mouse, or a click in
the menu on top would also pick whatever of the page lies under the cursor.
*/
extern menuDef_t *uiPaintingMenu;

static qboolean CC_PaintingOnTop( void ) {
	return (qboolean)( uiPaintingMenu && uiPaintingMenu == Menu_GetFocused() );
}

qboolean UI_CC_OnTop( void ) {		// while drawing: is the menu being drawn the one in front
	return CC_PaintingOnTop();
}

float UI_CC_RawCursorX( void ) {	// the cursor whatever is being drawn: for key events
	return CC_CursorX();
}

float UI_CC_RawCursorY( void ) {
	return CC_CursorY();
}

qboolean UI_CC_RawMouseDown( void ) {
	return CC_MouseDown();
}

qboolean UI_CC_MouseDown( void ) {
	return (qboolean)( CC_PaintingOnTop() && CC_MouseDown() );
}

float UI_CC_CursorX( void ) {
	return CC_PaintingOnTop() ? CC_CursorX() : -1000;
}

float UI_CC_CursorY( void ) {
	return CC_PaintingOnTop() ? CC_CursorY() : -1000;
}

/*
A click on the ownerdraw: the mouse button went down while the cursor was in the rectangle.
*/
static qboolean CC_Clicked( int which, rectDef_t *rect, float *x, float *y ) {
	qboolean	down = CC_MouseDown();
	qboolean	was = ccMouseWasDown[which];

	ccMouseWasDown[which] = down;
	*x = CC_CursorX() - rect->x;
	*y = CC_CursorY() - rect->y;
	return (qboolean)( down && !was && *x >= 0 && *y >= 0 && *x < rect->w && *y < rect->h );
}

/*
The preview: the created character, standing in its idle, in the item's rectangle. Drag it with the
mouse to turn it.
*/
void UI_CC_DrawPreview( rectDef_t *rect ) {
	refdef_t	refdef;
	refEntity_t	ent;
	vec3_t		angles;
	float		x, y, w, h, mx, my;

	if ( !ccLoaded ) {
		CC_Open();
	}
	if ( ccClosePending ) {
		// the portrait was captured last frame. Closing frees the preview's model, which must not
		// happen in a frame that has drawn it: here nothing of this frame has.
		ccClosePending = qfalse;
		Menus_CloseByName( "cc_creator" );
		ccShut = qtrue;
		return;
	}
	if ( ccShut ) {
		return;
	}
	if ( CC_Clicked( 0, rect, &mx, &my ) ) {
		ccDragging = qtrue;
		ccDragX = CC_CursorX();
		ccPressX = CC_CursorX();
		ccPressY = CC_CursorY();
		ccPressMoved = qfalse;
	}
	if ( ccDragging ) {
		float dx = CC_CursorX() - ccPressX, dy = CC_CursorY() - ccPressY;

		if ( dx > 2 || dx < -2 || dy > 2 || dy < -2 ) {
			ccPressMoved = qtrue;
		}
		if ( !CC_MouseDown() ) {
			ccDragging = qfalse;
			if ( !ccPressMoved && ccPhysTab ) {
				// a click, not a drag: which piece is under it (the renderer answers in r_partPicked once it
				// has drawn this scene, told by its corner)
				trap_Cvar_Set( "r_partPicked", "" );
				trap_Cvar_Set( "r_partPick", va( "%i %i %i %i", (int)( ccPressX * uiInfo.uiDC.xscale ),
					(int)( ccPressY * uiInfo.uiDC.yscale ), (int)( rect->x * uiInfo.uiDC.xscale ),
					(int)( rect->y * uiInfo.uiDC.yscale ) ) );
				ccPickWait = 30;
			}
		} else {
			ccYaw = AngleNormalize360( ccYaw + ( CC_CursorX() - ccDragX ) * 1.5f );
			ccDragX = CC_CursorX();
		}
	}
	ccPreviewRect = *rect;
	ccPreviewDrawn = uiInfo.uiDC.realTime;
	if ( ccZoomTime && ccZoom != ccZoomTarget ) {	// ease towards the wheel's zoom, about a fifth of a second
		float step = ( uiInfo.uiDC.realTime - ccZoomTime ) * 0.006f;

		if ( ccZoom < ccZoomTarget ) {
			ccZoom = ccZoom + step > ccZoomTarget ? ccZoomTarget : ccZoom + step;
		} else {
			ccZoom = ccZoom - step < ccZoomTarget ? ccZoomTarget : ccZoom - step;
		}
	}
	ccZoomTime = uiInfo.uiDC.realTime;
	UI_CC_DrawRing( rect );		// the ring behind the character, not a box around it
	CC_UpdatePreview();
	if ( !ccGhoul2 ) {
		return;
	}
	if ( ccPhysTab ) {
		CC_AnimFrame();
		CC_PhysFrame( rect );
	}
	x = rect->x * uiInfo.uiDC.xscale;
	y = rect->y * uiInfo.uiDC.yscale;
	w = rect->w * uiInfo.uiDC.xscale;
	h = rect->h * uiInfo.uiDC.yscale;

	memset( &refdef, 0, sizeof( refdef ) );
	refdef.rdflags = RDF_NOWORLDMODEL;
	AxisClear( refdef.viewaxis );
	refdef.x = x;
	refdef.y = y;
	refdef.width = w;
	refdef.height = h;
	refdef.fov_y = 30;
	refdef.fov_x = RAD2DEG( 2 * atan2( tan( DEG2RAD( refdef.fov_y ) * 0.5 ) * w / h, 1 ) );	// the QVM has no atan
	refdef.time = uiInfo.uiDC.realTime;

	trap_R_ClearScene();

	memset( &ent, 0, sizeof( ent ) );
	VectorSet( angles, 0, ccYaw, 0 );
	AnglesToAxis( angles, ent.axis );
	VectorCopy( angles, ent.angles );
	// the model stands on z = -24 and is about 64 high: centre it, far enough to fit the 30 degree view;
	// zoomed in, closer and lower, so the face (about 33 above the origin) comes to the middle
	VectorSet( ent.origin, 138 - 104 * ccZoom, 0, -8 - 25 * ccZoom );
	VectorCopy( ent.origin, ent.lightingOrigin );
	VectorCopy( ent.origin, ent.oldorigin );
	ent.ghoul2 = ccGhoul2;
	ent.radius = 64;
	ent.renderfx = RF_LIGHTING_ORIGIN | RF_NOSHADOW;
	ent.shaderRGBA[0] = ent.shaderRGBA[1] = ent.shaderRGBA[2] = ent.shaderRGBA[3] = 255;
	trap_R_AddRefEntityToScene( &ent );
	trap_R_RenderScene( &refdef );
}

/*
The portrait box: the character's head and shoulders in front of the wall JK2's own portraits were
taken against, as a square on screen (the menu's 640x480 is stretched on a wide screen). When the
character is applied, what this box shows is captured by the engine and becomes the character's
picture: the player's portrait in game and in the character list (char_composite.cpp).
*/
// a colour of an owner draw's look: its item's (the menu theme's rules for it), where the item gives one
static const float *CC_ItemColour( const float *own, const float *fallback ) {
	return uiPaintingItem && own[3] > 0 ? own : fallback;
}

static void CC_DrawPortrait( rectDef_t *rect ) {
	static const vec4_t	grey = { 0.624f, 0.655f, 0.667f, 0.6f };
	const float	*frame = uiPaintingItem ? CC_ItemColour( uiPaintingItem->window.borderColor, grey ) : grey;
	refdef_t	refdef;
	refEntity_t	ent;
	vec3_t		angles;
	float		side, wide, left;

	if ( ccShut ) {
		return;
	}
	side = rect->h;
	wide = side * uiInfo.uiDC.yscale / uiInfo.uiDC.xscale;
	if ( wide > rect->w ) {
		wide = rect->w;
		side = wide * uiInfo.uiDC.xscale / uiInfo.uiDC.yscale;
	}
	left = rect->x + rect->w - wide;		// against the rectangle's right edge

	trap_R_SetColor( NULL );
	trap_R_DrawStretchPic( left, rect->y, wide, side, 0, 0, 1, 1, trap_R_RegisterShaderNoMip( CC_PORTRAIT_BACK ) );
	CC_UpdatePreview();
	if ( ccGhoul2 ) {
		memset( &refdef, 0, sizeof( refdef ) );
		refdef.rdflags = RDF_NOWORLDMODEL;
		AxisClear( refdef.viewaxis );
		refdef.x = left * uiInfo.uiDC.xscale;
		refdef.y = rect->y * uiInfo.uiDC.yscale;
		refdef.width = wide * uiInfo.uiDC.xscale;
		refdef.height = side * uiInfo.uiDC.yscale;
		refdef.fov_y = 20;
		refdef.fov_x = RAD2DEG( 2 * atan2( tan( DEG2RAD( refdef.fov_y ) * 0.5 ) * refdef.width / refdef.height, 1 ) );
		refdef.time = uiInfo.uiDC.realTime;

		trap_R_ClearScene();
		memset( &ent, 0, sizeof( ent ) );
		VectorSet( angles, 0, CC_PORTRAIT_YAW, 0 );
		AnglesToAxis( angles, ent.axis );
		VectorCopy( angles, ent.angles );
		// the face is about 33 above the model's origin: the view's middle a little under it, so the
		// shoulders are in the picture as in JK2's portraits
		VectorSet( ent.origin, CC_PORTRAIT_RANGE, 0, -CC_PORTRAIT_HEIGHT );
		VectorCopy( ent.origin, ent.lightingOrigin );
		VectorCopy( ent.origin, ent.oldorigin );
		ent.ghoul2 = ccGhoul2;
		ent.radius = 64;
		ent.renderfx = RF_LIGHTING_ORIGIN | RF_NOSHADOW;
		ent.shaderRGBA[0] = ent.shaderRGBA[1] = ent.shaderRGBA[2] = ent.shaderRGBA[3] = 255;
		trap_R_AddRefEntityToScene( &ent );
		trap_R_RenderScene( &refdef );
	}
	if ( ccCapture && uiInfo.uiDC.realTime - ccCaptureTime > 1000 ) {
		ccCapture = 0;			// asked for while the menu was not drawing
		ccCloseAfter = qfalse;
	}
	if ( ccCapture && --ccCapture == 0 ) {
		if ( ccGhoul2 ) {
			trap_CC_R_CapturePortrait( (int)( left * uiInfo.uiDC.xscale ), (int)( rect->y * uiInfo.uiDC.yscale ),
				(int)( wide * uiInfo.uiDC.xscale ), (int)( side * uiInfo.uiDC.yscale ), ccCaptureModel );
		}
		if ( ccCloseAfter ) {
			ccCloseAfter = qfalse;
			ccClosePending = qtrue;		// next frame, before anything of the preview is drawn (UI_CC_DrawPreview)
		}
	}
	UI_DrawRect( left - 1, rect->y - 1, wide + 2, side + 2, frame );
}

/*
A palette colour on screen: the palette holds linear colours, the screen shows gamma-encoded ones.
*/
static void CC_Swatch( float x, float y, float w, float h, const ccColour_t *c ) {
	vec4_t	rgba;
	int		i;

	for ( i = 0; i < 3; i++ ) {
		float v = c->rgb[i] < 0 ? 0 : c->rgb[i] > 1 ? 1 : c->rgb[i];
		rgba[i] = sqrt( v );		// near enough to the sRGB curve for a swatch (the QVM has no pow)
	}
	rgba[3] = 1;
	UI_FillRect( x, y, w, h, rgba );
}

static void CC_DrawPalette( rectDef_t *rect ) {
	static const vec4_t	blue = { 0.3f, 0.4f, 0.5f, 0.8f };
	static const vec4_t	white = { 1, 1, 1, 1 };
	const float			*frame = uiPaintingItem ? CC_ItemColour( uiPaintingItem->window.borderColor, blue ) : blue;
	const float			*mark = uiPaintingItem ? CC_ItemColour( uiPaintingItem->window.outlineColor, white ) : white;
	int					palette = ccTarget == CC_NUM_TARGETS - 1;
	int					channel = palette ? 0 : ccChannel;
	int					current = ccColour[ccTarget][channel];
	int					families = ccFamilyCount[palette];
	int					i, rows, cols, shown;
	float				mx, my, fw, stripH, cw, ch;
	ccFamily_t			*family;
	qboolean			clicked = CC_Clicked( 1, rect, &mx, &my );

	if ( !families ) {
		return;
	}
	if ( ccFamily[palette] >= families ) {
		ccFamily[palette] = 0;
	}
	// the families as a strip on top, each in its middle shade; the chosen family's shades below
	stripH = rect->h * 0.22f;
	fw = rect->w / families;
	for ( i = 0; i < families; i++ ) {
		ccFamily_t *f = &ccFamilies[palette][i];

		CC_Swatch( rect->x + i * fw + 1, rect->y, fw - 2, stripH, &ccPalette[palette][f->first + f->count / 2] );
		if ( i == ccFamily[palette] ) {
			UI_DrawRect( rect->x + i * fw, rect->y - 1, fw, stripH + 2, mark );
		}
	}
	if ( clicked && my < stripH ) {
		ccFamily[palette] = (int)( mx / fw );
		CC_Publish();
	}
	family = &ccFamilies[palette][ccFamily[palette]];
	shown = family->count;
	rows = shown > 16 ? 2 : 1;
	cols = ( shown + rows - 1 ) / rows;
	cw = rect->w / cols;
	ch = ( rect->h - stripH - 6 ) / rows;
	for ( i = 0; i < shown; i++ ) {
		float x = rect->x + ( i % cols ) * cw, y = rect->y + stripH + 6 + ( i / cols ) * ch;

		CC_Swatch( x + 1, y + 1, cw - 2, ch - 2, &ccPalette[palette][family->first + i] );
		if ( family->first + i == current ) {
			UI_DrawRect( x, y, cw, ch, mark );
		}
		if ( clicked && mx >= x - rect->x && mx < x - rect->x + cw && my >= y - rect->y && my < y - rect->y + ch ) {
			CC_SetColour( family->first + i );
		}
	}
	UI_DrawRect( rect->x - 2, rect->y - 2, rect->w + 4, rect->h + 4, frame );
}

/*
The colour of one channel of the piece being coloured (292-295), or of the hair (296).
*/
static void CC_DrawChannel( rectDef_t *rect, int target, int channel ) {
	static const vec4_t	pale = { 0.6f, 0.75f, 0.9f, 0.8f };
	const float			*own = uiPaintingItem ? CC_ItemColour( uiPaintingItem->window.borderColor, pale ) : pale;
	int					palette = target == CC_NUM_TARGETS - 1;
	int					c = ccColour[target][channel];

	if ( !( CC_TargetChannels( target ) & ( 1 << channel ) ) ) {
		return;
	}
	if ( c >= 0 ) {
		CC_Swatch( rect->x, rect->y, rect->w, rect->h, &ccPalette[palette][c] );
	} else {			// the piece's own colour: an empty box
		UI_DrawRect( rect->x, rect->y, rect->w, rect->h, own );
	}
}

/*
The mouse wheel over the preview zooms: up towards the face, down back to the whole character.
Returns qtrue when the creator took the key.
*/
qboolean UI_CC_KeyEvent( int key, qboolean down ) {
	float x = CC_CursorX() - ccPreviewRect.x, y = CC_CursorY() - ccPreviewRect.y;

	if ( ( key != A_MWHEELUP && key != A_MWHEELDOWN ) || uiInfo.uiDC.realTime - ccPreviewDrawn > 200
		|| x < 0 || y < 0 || x >= ccPreviewRect.w || y >= ccPreviewRect.h ) {
		return qfalse;
	}
	if ( down ) {
		ccZoomTarget += key == A_MWHEELUP ? 0.2f : -0.2f;
		ccZoomTarget = ccZoomTarget < 0 ? 0 : ccZoomTarget > 1 ? 1 : ccZoomTarget;
	}
	return qtrue;
}

void UI_CC_DrawOwner( int ownerDraw, rectDef_t *rect ) {
	float mx, my;

	if ( !ccLoaded ) {
		CC_Open();
	}
	if ( ownerDraw == UI_CC_PORTRAIT ) {
		CC_DrawPortrait( rect );
	} else if ( ownerDraw >= UI_CC_THUMB && ownerDraw < UI_CC_THUMB + UI_CC_THUMBS ) {
		// The package's picture of the piece chosen in an OUTFIT row. The helmet slot has two rows:
		// helmets, and headwear the hair is worn with; the chosen piece is in one of them.
		static const int	rows[UI_CC_THUMBS] = { S_HELM, S_HELM, S_TORS, S_ARMS, S_LEGS, S_BOOT, S_PACK };
		int					row = ownerDraw - UI_CC_THUMB;
		ccPart_t			*part = CC_ChosenPart( rows[row] );

		if ( part && part->thumb && ( row > 1 || (qboolean)( row == 1 ) == part->keepsHair ) ) {
			trap_R_SetColor( NULL );
			trap_R_DrawStretchPic( rect->x, rect->y, rect->w, rect->h, 0, 0, 1, 1,
				trap_R_RegisterShaderNoMip( va( "models/players/_ccparts/thumb_%s", part->id ) ) );
		}
	} else if ( ownerDraw == UI_CC_PALETTE ) {
		CC_DrawPalette( rect );
	} else if ( ownerDraw >= UI_CC_CHANNEL && ownerDraw < UI_CC_CHANNEL + CC_CHANNELS ) {
		int k = ownerDraw - UI_CC_CHANNEL;

		if ( ccTarget != CC_NUM_TARGETS - 1 || !k ) {
			CC_DrawChannel( rect, ccTarget, k );
		}
		if ( CC_Clicked( 2 + k, rect, &mx, &my ) ) {
			ccChannel = ccTarget == CC_NUM_TARGETS - 1 ? 0 : k;
			CC_Publish();
		}
	} else if ( ownerDraw == UI_CC_HAIRCOLOUR ) {
		CC_DrawChannel( rect, CC_NUM_TARGETS - 1, 0 );
	} else if ( ownerDraw == UI_CC_SKINTONE && ccSkinTone >= 0 ) {
		CC_Swatch( rect->x, rect->y, rect->w, rect->h, &ccPalette[2][ccSkinTone] );
	} else if ( ownerDraw == UI_CC_HORNCOLOUR && ccHornColour >= 0 ) {
		CC_Swatch( rect->x, rect->y, rect->w, rect->h, &ccPalette[CC_DETAILS][ccHornColour] );
	} else if ( ( ownerDraw == UI_CC_MARKCOLOUR || ownerDraw == UI_CC_MARKCOLOUR + 1 )
		&& ccPattern[ownerDraw - UI_CC_MARKCOLOUR] >= 0 && ccPatternColour[ownerDraw - UI_CC_MARKCOLOUR] >= 0 ) {
		CC_Swatch( rect->x, rect->y, rect->w, rect->h, &ccPalette[CC_DETAILS][ccPatternColour[ownerDraw - UI_CC_MARKCOLOUR]] );
	} else if ( ownerDraw == UI_CC_EYECOLOUR && ccEyeColour >= 0 ) {	// the iris itself
		trap_R_DrawStretchPic( rect->x, rect->y, rect->w, rect->h, 0, 0, 1, 1,
			trap_R_RegisterShaderNoMip( va( "models/players/_ccparts/iris_%i", ccEyeColour ) ) );
	}
}
