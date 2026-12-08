// ui_model.c -- the menu model and the menu themes (docs/menu-model-spec.md)

#include "ui_local.h"

/*
===============
The menu model and the menu themes

The model is what a player can reach in the menus: screens, tabs, pages, sections, settings rows,
buttons and pop-ups, with what each one does and when it shows. It comes with the engine, in
ui/jk2mv/model/*.txt, read in name order (a mod adds a file of its own):

	screen <id> {
		role page                         home, page, popup, dialog or panel (the engine's own pop-ups: their
		                                  places in the look's per-id rules, a theme's dialogStyle over them)
		context both                      main (the main menu), game (in game) or both
		title <label>
		onOpen { <script> }  onClose { <script> }  onEsc { <script> }
		tabs {
			tab <id> { label <label> shows <page> }     one page of the screen shows at a time
			tab <id> { label <label> opens <screen> }   a screen of its own
		}
		page <id> {
			title <label>                 its own, where a theme shows it in the screen's place
			tabs { tab ... }              its own row of tabs, over pages of the page
			section <id> { label <label> <children> }
			columns { <sections> }        side by side (or one after the other, or one at a time)
			rows <pages>                  the settings list's rows of those pages, scrolling
			setting <name>                one setting of the list
			about <id>                    the theme's own lines: its stylesheet's about { heading <label> ;
			                              line <label> ; ... } (a theme's credits), nothing in one without
			<control> <id> { <item keywords> }
		}
		actions { button <id> { role back label <label> do { <script> } } }
		nav { <buttons> }
		uses <nav id>                     a nav of the top level, shared by screens: nav <id> { <buttons> }
	                                  (a control of the body that opens what one of its entries opens is
	                                  its twin: state twin; a theme may leave twins out with omit 1)
		alone 1                           a dialog that is a screen of its own, not over another (state alone)
	}

	adds <screen id> { <tabs, pages, sections, controls, actions> }
	                                  a mod's file adds to a screen of the model: a container goes into
	                                  its namesake there (tabs, actions and nav into the screen's one),
	                                  anything else after what is there (a tab after the screen's tabs, a
	                                  row at the end of its page); ids stay unique

A control is button, toggle, choice, segmented, dropdown, slider, edit, number, bind, list, text,
image, row (an engineRows template) or custom (an owner draw); its body holds what it does in the menus' own item keywords
(cvar, cvarFloatList, cvarStrList, ownerdraw, feeder, do, when, help ...), never how it looks.
A control with visible 0 starts hidden: the game's code shows it (Menu_ShowItemByName, by its id or group).
Every node may have when <cvar> { <values> }: it shows only while the cvar has one of them. A control
with shares <id> is an alternative to control <id>, laid out before it: it takes that one's place (one
of them shows at a time, by their when or cvarTest), not a place of its own; in a strip of buttons, the
place of one in the same strip, wherever the look orders it.

A theme is how it all looks: a stylesheet, ui/themes/<ui_theme>.style (its art where it likes), over
the default one, ui/themes/default.style, which is always read first; ui_theme empty is the first
installed theme other than default. Rules name kinds of things, never pages:

	#define ACCENT 1 0.8 0.3 1
	screen.page body   { rect 40 80 560 330 ; rowHeight 20 ; gap 2 }
	tab:selected       { forecolor ACCENT }
	button.back        { width 100 }
	screen.home        { decor { image "gfx/menus/title" rect 100 40 440 80 } }

A selector is compounds one inside another: a type (screen, a region, page, section, row, a control
kind, or *), .role, :state and [id] (for fine-tuning only). A descendant compound starts with a type
or *. The regions of a screen are header, tabs, nav, body, help, actions and footer. The theme's
rules win over default's; among one file's, the more specific (an id 100, a role or a state 10, a
type 1), then the later. A property ends with ; or the rule's } (not with the line). Properties
are the menus' own look keywords, for the item or menu they reach, and
the layout's: rect (of a screen or a region, the region's inside its screen), direction (down,
across), gap, padding, rowHeight, step (a scrolling row's), tabSize (a number, or share), width,
height, align (left, right, center: across), pin (start or end of a row of buttons), indent (a page's
controls in from the body's edge), join tabs (a button of actions or nav as one more of the screen's
tabs, in the next place of their row; join none: not), replace tabs (subtabs: a page's own tabs in
the screen's tabs' place, styled subtabs:replace, with the page's title <label> in the header; the
screen's title, tabs and what joins them hide while it shows; replace none: not), direction tabs (a
columns block: its sections one at a time behind a row of tabs of role sections, each a page of the
page), and decor { <item keywords> } (art: one
decoration item each; image <shader> is style shader and background; the strongest rule with decor
gives all of it, and decor { } none; fit in a decor places it as rect fit does, in its screen or its
control; maxH <h> caps its height, centred; under paints a control's art beneath the control). background none takes away a picture default gave; rect none a
place default gave. label <text>: the look's own words for a control or tab (its id and what it does
stay the model's); order <n>: a button's place in its strip (0 unless it says; equal ones keep the
model's order). A theme's rect for a control wins over the model's shares. A section may have a rect (in its region, or region <name>'s) and decor too. A
control's decor is its own art, placed from its top-left and shown with it; in a rule for its :focus,
art shown only while it has the focus; $n in the art's words is its place among its own, two digits (a
theme's numbering of a list). music <track> on a screen: the theme's music while it is open.
fit 1: the rule's rect is placed in its screen's box as a pop-up's parts are: a w or h of 0 or less is
the box's size plus it, a negative x or y is measured from the far edge. reset 1: for what the rule
matches, the rules of both stylesheets less specific than it give way (a look that is all its own).
States: selected (a tab of the page shown, a nav's entry for the screen it is on: one whose do opens
that screen, and its click does nothing); twin (a control of the body that does what an entry of the
screen's nav does: omit 1 leaves it out, as the nav has it); focus (a control's art while it has the
focus); a screen's: ingame (in game), tabbed (it has tabs), alone (a dialog that is a screen of its own),
listed (a list straight in it), default (built in the default look: JK2's own layouts that no theme
should inherit). omit 1 on a section's text.heading or a screen's text.title: no such
text there in this look; on a twin: this look leaves it out (it has it elsewhere). hints 0 on a screen:
no help texts and no help lines (text of role help).
A node can be in several states; :state asks for one of them.

A theme must work without its [id] rules: with ui_themeNoIds 1 they are not read (default's are), so
a check can show every screen in the theme's look from its rules for kinds of things alone.

assets { <assetGlobalDef keywords> } (font, smallFont, bigFont, cursor, shadowColor ...) are the
theme's fonts and cursor, over every menu file's assetGlobalDef. dialogStyle { <menu look keywords>
decor { <item keywords, dialogPart <part>> } ... } is a theme's look for the engine's own pop-ups (role
panel): the menu dialogStyle (ui_shared.c, Menus_ApplyDialogStyle), one decor a part.

Model_Build lays every screen of the place out and builds it as an ordinary menu of its id, before
the menus of the same name give way to the later ones (Menus_GiveWay): a screen of the model takes
the place of a menu file's menu. The look's keywords go through the parser's own handlers
(UI_FeedTokens), so a model screen is drawn, focused, clicked and scripted like any menu.
===============
*/

#define MODEL_MAX_TOKENS	98304
#define MODEL_MAX_FIELDS	36864
#define MODEL_MAX_NODES		3072
#define STYLE_MAX_RULES		3072
#define STYLE_MAX_COMPOUNDS	4
#define STYLE_MAX_MATCHES	64
#define MODEL_MAX_DEPTH		8
#define MODEL_MAX_FILES		64

typedef struct {
	const char	*key;
	int			first, count;			// its values: tokens of modelTokens
	int			node;					// the model's node it belongs to, -1 a stylesheet's
} modelField_t;

typedef struct {
	const char	*type, *role, *state, *id;	// NULL: any
} styleCompound_t;

typedef struct {
	styleCompound_t	sel[STYLE_MAX_COMPOUNDS];
	int				selCount;
	int				weight;				// the theme over default, then specificity, then order
	int				firstProp, propCount;	// fields of modelFields
} styleRule_t;

typedef struct {
	const char	*type, *id;
	int			parent, child, next;	// nodes, -1 none
	int			firstField;				// its fields are this one and later ones of its node
	int			body, bodyCount;		// a control's item keywords: tokens from its {, or -1
} modelNode_t;

typedef struct {
	const char	*type, *role, *state, *id;
} styleNode_t;

static modelToken_t	modelTokens[MODEL_MAX_TOKENS];
static int			modelTokenCount;
static modelField_t	modelFields[MODEL_MAX_FIELDS];
static int			modelFieldCount;
static modelNode_t	modelNodes[MODEL_MAX_NODES];
static int			modelNodeCount;
static styleRule_t	styleRules[STYLE_MAX_RULES];
static int			styleRuleCount;
static qboolean		modelFull;
static qboolean		modelThemed;			// a theme's stylesheet over default's
static char			modelTheme[64];			// the theme the menus were built in (default: none)

static void Model_Full( const char *what ) {
	if ( !modelFull ) {
		Com_Printf( S_COLOR_YELLOW "the menu model: too many %s\n", what );
		modelFull = qtrue;
	}
}

static int Model_Store( const pc_token_t *t ) {
	modelToken_t *m;

	if ( modelTokenCount >= MODEL_MAX_TOKENS ) {
		Model_Full( "tokens" );
		return -1;
	}
	m = &modelTokens[modelTokenCount];
	m->type = t->type;
	m->subtype = t->subtype;
	m->intvalue = t->intvalue;
	m->floatvalue = t->floatvalue;
	m->string = String_Alloc( t->string );
	return modelTokenCount++;
}

// a brace block, its first { already read and stored: the tokens up to its matching }, stored
static qboolean Model_StoreBlock( int handle ) {
	pc_token_t	tok;
	int			depth = 1;

	while ( depth > 0 ) {
		if ( !trap_PC_ReadToken( handle, &tok ) ) {
			return qfalse;
		}
		if ( tok.string[0] == '{' && !tok.string[1] ) {
			depth++;
		} else if ( tok.string[0] == '}' && !tok.string[1] ) {
			depth--;
		}
		if ( Model_Store( &tok ) < 0 ) {
			return qfalse;
		}
	}
	return qtrue;
}

static qboolean Tok_Is( int i, const char *s ) {
	return (qboolean)( i >= 0 && i < modelTokenCount && !Q_stricmp( modelTokens[i].string, s ) );
}

// numbers of a field's values (a - before a number makes it negative); how many
static int Field_Floats( const modelField_t *f, float *out, int max ) {
	int		i, n = 0;
	float	sign = 1;

	for ( i = 0; i < f->count && n < max; i++ ) {
		const modelToken_t *t = &modelTokens[f->first + i];
		if ( t->string[0] == '-' && !t->string[1] ) {
			sign = -1;
			continue;
		}
		if ( t->type != TT_NUMBER ) {
			break;
		}
		out[n++] = sign * t->floatvalue;
		sign = 1;
	}
	return n;
}

static const char *Field_String( const modelField_t *f ) {
	return ( f && f->count > 0 ) ? modelTokens[f->first].string : NULL;
}

/*
===============
The stylesheet
===============
*/

static const char *styleLayoutKeys[] = {
	"rect", "direction", "gap", "padding", "rowHeight", "step", "tabSize", "width", "height", "align",
	"decor", "layout", "container", "region", "sound", "pin", "plate", "after", "indent", "join", "replace",
	"omit", "music", "pass", "hints", "label", "order", "fit", "reset", NULL
};

static qboolean Style_IsLayout( const char *key ) {
	int i;

	for ( i = 0; styleLayoutKeys[i]; i++ ) {
		if ( !Q_stricmp( key, styleLayoutKeys[i] ) ) {
			return qtrue;
		}
	}
	return qfalse;
}

// a rule's properties, its { read: key values ; ... }, decor { ... } as one field of the block's tokens
static qboolean Style_ParseProps( int handle, int *first, int *count ) {
	pc_token_t		tok;
	modelField_t	*f;

	*first = modelFieldCount;
	*count = 0;
	while ( 1 ) {
		if ( !trap_PC_ReadToken( handle, &tok ) ) {
			return qfalse;
		}
		if ( tok.string[0] == '}' && !tok.string[1] ) {
			return qtrue;
		}
		if ( tok.string[0] == ';' && !tok.string[1] ) {
			continue;
		}
		if ( modelFieldCount >= MODEL_MAX_FIELDS ) {
			Model_Full( "properties" );
			return qfalse;
		}
		f = &modelFields[modelFieldCount++];
		(*count)++;
		f->node = -1;
		f->key = String_Alloc( tok.string );
		f->first = modelTokenCount;
		f->count = 0;
		if ( !Q_stricmp( f->key, "decor" ) ) {
			if ( !trap_PC_ReadToken( handle, &tok ) || tok.string[0] != '{' ) {
				return qfalse;
			}
			f->first = modelTokenCount;
			while ( 1 ) {
				if ( !trap_PC_ReadToken( handle, &tok ) ) {
					return qfalse;
				}
				if ( tok.string[0] == '}' && !tok.string[1] ) {
					break;
				}
				if ( Model_Store( &tok ) < 0 ) {
					return qfalse;
				}
				if ( tok.string[0] == '{' && !tok.string[1] && !Model_StoreBlock( handle ) ) {
					return qfalse;
				}
			}
			f->count = modelTokenCount - f->first;
			continue;
		}
		// values up to ; or the rule's }, a { } block (a script) whole
		while ( 1 ) {
			if ( !trap_PC_ReadToken( handle, &tok ) ) {
				return qfalse;
			}
			if ( tok.string[0] == ';' && !tok.string[1] ) {
				break;
			}
			if ( tok.string[0] == '}' && !tok.string[1] ) {
				f->count = modelTokenCount - f->first;
				return qtrue;
			}
			if ( Model_Store( &tok ) < 0 ) {
				return qfalse;
			}
			if ( tok.string[0] == '{' && !tok.string[1] && !Model_StoreBlock( handle ) ) {
				return qfalse;
			}
		}
		f->count = modelTokenCount - f->first;
	}
	return qfalse;
}

static int Style_Weight( const styleRule_t *r ) {
	int i, w = 0;

	for ( i = 0; i < r->selCount; i++ ) {
		const styleCompound_t *c = &r->sel[i];
		w += ( c->id ? 100 : 0 ) + ( c->role ? 10 : 0 ) + ( c->state ? 10 : 0 ) + ( c->type ? 1 : 0 );
	}
	return w;
}

// the next compound of a selector; past the deepest, one that is thrown away
static styleCompound_t *Style_NewCompound( const char *path, styleRule_t *s ) {
	static styleCompound_t spare;

	if ( s->selCount >= STYLE_MAX_COMPOUNDS ) {
		Com_Printf( S_COLOR_YELLOW "%s: a selector deeper than %i\n", path, STYLE_MAX_COMPOUNDS );
		memset( &spare, 0, sizeof( spare ) );
		return &spare;
	}
	return &s->sel[s->selCount++];
}

// whether a rule names a screen or control ([id])
static qboolean Style_NamesId( const styleRule_t *r ) {
	int i;

	for ( i = 0; i < r->selCount; i++ ) {
		if ( r->sel[i].id ) {
			return qtrue;
		}
	}
	return qfalse;
}

// a stylesheet: origin 0 default, 1 the theme (ui_themeNoIds 1: without its rules that name an id)
static qboolean Style_Load( const char *path, int origin ) {
	pc_token_t		tok;
	qboolean		noIds = origin && trap_Cvar_VariableValue( "ui_themeNoIds" ) != 0;
	int				handle;
	styleRule_t		sels[16];
	int				nsel, expect, i, first, count;
	styleCompound_t	*c;

	handle = trap_PC_LoadSource( path );
	if ( !handle ) {
		return qfalse;
	}
	while ( trap_PC_ReadToken( handle, &tok ) ) {
		if ( !Q_stricmp( tok.string, "base" ) ) {		// base default: default is always read first
			trap_PC_ReadToken( handle, &tok );
			continue;
		}
		if ( !Q_stricmp( tok.string, "title" ) ) {		// title "<name>": the theme's own name (Setup's Menu Theme shows it)
			if ( !trap_PC_ReadToken( handle, &tok ) || tok.type != TT_STRING ) {
				Com_Printf( S_COLOR_YELLOW "%s: title: expected the theme's name in quotes\n", path );
			}
			continue;
		}
		// the selectors, up to {
		memset( sels, 0, sizeof( sels ) );
		nsel = 0;
		expect = 0;
		c = NULL;
		while ( 1 ) {
			styleRule_t *s = &sels[nsel];
			if ( tok.string[0] == '{' && !tok.string[1] ) {
				break;
			}
			if ( tok.string[0] == ',' && !tok.string[1] ) {
				if ( nsel < 15 ) {
					nsel++;
				}
				c = NULL;
			} else if ( ( tok.string[0] == '.' || tok.string[0] == ':' || tok.string[0] == '[' ) && !tok.string[1] ) {
				if ( !c || ( tok.string[0] == '[' && c->id ) ) {
					c = Style_NewCompound( path, s );
				}
				expect = tok.string[0];
			} else if ( tok.string[0] == ']' && !tok.string[1] ) {
				expect = 0;
			} else if ( expect && c ) {
				const char *v = String_Alloc( tok.string );
				if ( expect == '.' ) {
					c->role = v;
				} else if ( expect == ':' ) {
					c->state = v;
				} else {
					c->id = v;
				}
				expect = 0;
			} else {
				c = Style_NewCompound( path, s );
				c->type = ( tok.string[0] == '*' ) ? NULL : String_Alloc( tok.string );
			}
			if ( !trap_PC_ReadToken( handle, &tok ) ) {
				trap_PC_FreeSource( handle );
				return qtrue;
			}
		}
		if ( !Style_ParseProps( handle, &first, &count ) ) {
			Com_Printf( S_COLOR_YELLOW "%s: a rule that does not end\n", path );
			break;
		}
		for ( i = 0; i <= nsel; i++ ) {
			styleRule_t *r;
			if ( !sels[i].selCount ) {
				continue;
			}
			if ( noIds && Style_NamesId( &sels[i] ) ) {	// a check: the theme without its rules for named things
				continue;
			}
			if ( styleRuleCount >= STYLE_MAX_RULES ) {
				Model_Full( "rules" );
				break;
			}
			r = &styleRules[styleRuleCount];
			*r = sels[i];
			r->firstProp = first;
			r->propCount = count;
			r->weight = ( origin << 24 ) + ( Style_Weight( r ) << 12 ) + styleRuleCount;
			styleRuleCount++;
		}
	}
	trap_PC_FreeSource( handle );
	return qtrue;
}

static qboolean Style_Eq( const char *a, const char *b ) {
	return (qboolean)( a && b && !Q_stricmp( a, b ) );
}

// whether a word is one of a list's (words between spaces): a node's states
static qboolean Style_HasWord( const char *list, const char *word ) {
	int len = strlen( word );

	while ( list && *list ) {
		while ( *list == ' ' ) {
			list++;
		}
		if ( !Q_stricmpn( list, word, len ) && ( !list[len] || list[len] == ' ' ) ) {
			return qtrue;
		}
		while ( *list && *list != ' ' ) {
			list++;
		}
	}
	return qfalse;
}

static qboolean Style_CompoundMatches( const styleCompound_t *c, const styleNode_t *n ) {
	if ( c->type && !Style_Eq( c->type, n->type ) ) {
		return qfalse;
	}
	if ( c->role && !Style_Eq( c->role, n->role ) ) {
		return qfalse;
	}
	if ( c->state && !Style_HasWord( n->state, c->state ) ) {
		return qfalse;
	}
	if ( c->id && !Style_Eq( c->id, n->id ) ) {
		return qfalse;
	}
	return qtrue;
}

static qboolean Style_RuleMatches( const styleRule_t *r, const styleNode_t *path, int depth ) {
	int i, j;

	if ( !Style_CompoundMatches( &r->sel[r->selCount - 1], &path[depth - 1] ) ) {
		return qfalse;
	}
	i = depth - 2;
	for ( j = r->selCount - 2; j >= 0; j-- ) {
		while ( i >= 0 && !Style_CompoundMatches( &r->sel[j], &path[i] ) ) {
			i--;
		}
		if ( i < 0 ) {
			return qfalse;
		}
		i--;
	}
	return qtrue;
}

#define STYLE_SPECIFIC( r )		( ( ( r )->weight >> 12 ) & 0xfff )

static qboolean Style_RuleHas( const styleRule_t *r, const char *key ) {
	int j;

	for ( j = 0; j < r->propCount; j++ ) {
		if ( !Q_stricmp( modelFields[r->firstProp + j].key, key ) ) {
			return qtrue;
		}
	}
	return qfalse;
}

// the rules for the last node of a path, the weakest first; how many. A rule with reset 1: what it
// matches starts afresh from it, the less specific rules of both stylesheets giving way (the engine's
// panels: their own places and look, which no theme's rules for controls in general reach)
static int Style_Match( const styleNode_t *path, int depth, int *out ) {
	int i, j, k, n = 0, reset = -1;

	for ( i = 0; i < styleRuleCount; i++ ) {
		if ( !Style_RuleMatches( &styleRules[i], path, depth ) ) {
			continue;
		}
		if ( n >= STYLE_MAX_MATCHES ) {
			break;
		}
		if ( STYLE_SPECIFIC( &styleRules[i] ) > reset && Style_RuleHas( &styleRules[i], "reset" ) ) {
			reset = STYLE_SPECIFIC( &styleRules[i] );
		}
		for ( j = n; j > 0 && styleRules[out[j - 1]].weight > styleRules[i].weight; j-- ) {
			out[j] = out[j - 1];
		}
		out[j] = i;
		n++;
	}
	if ( reset >= 0 ) {
		for ( i = k = 0; i < n; i++ ) {
			const styleRule_t *r = &styleRules[out[i]];
			if ( STYLE_SPECIFIC( r ) >= reset ) {
				out[k++] = out[i];
			}
		}
		n = k;
	}
	return n;
}

// fit: a rect in a box of w by h, as a pop-up's parts are: x and y from its left and top edge, or when
// negative its right and bottom edge that far from the box's; w and h as given, or when 0 or less the
// box's width and height plus them; maxH (above 0): at most that high, centred where it would have been
static void Style_FitRect( rectDef_t *r, float w, float h, float maxH ) {
	if ( r->w <= 0 ) {
		r->w += w;
	}
	if ( r->h <= 0 ) {
		r->h += h;
	}
	if ( r->x < 0 ) {
		r->x = w + r->x - r->w;
	}
	if ( r->y < 0 ) {
		r->y = h + r->y - r->h;
	}
	if ( maxH > 0 && r->h > maxH ) {
		r->y += ( r->h - maxH ) / 2;
		r->h = maxH;
	}
}

// the strongest value of a property, or NULL
static const modelField_t *Style_Value( const int *matches, int n, const char *key ) {
	int i, j;

	for ( i = n - 1; i >= 0; i-- ) {
		const styleRule_t *r = &styleRules[matches[i]];
		for ( j = r->propCount - 1; j >= 0; j-- ) {
			if ( !Q_stricmp( modelFields[r->firstProp + j].key, key ) ) {
				return &modelFields[r->firstProp + j];
			}
		}
	}
	return NULL;
}

static float Style_Float( const int *matches, int n, const char *key, float def ) {
	const modelField_t	*f = Style_Value( matches, n, key );
	float				v;

	return ( f && Field_Floats( f, &v, 1 ) == 1 ) ? v : def;
}

static qboolean Style_Rect( const int *matches, int n, rectDef_t *r ) {
	const modelField_t	*f = Style_Value( matches, n, "rect" );
	float				v[4];

	if ( !f || Field_Floats( f, v, 4 ) != 4 ) {
		return qfalse;
	}
	r->x = v[0];
	r->y = v[1];
	r->w = v[2];
	r->h = v[3];
	return qtrue;
}

static const char *Style_Word( const int *matches, int n, const char *key, const char *def ) {
	const char *s = Field_String( Style_Value( matches, n, key ) );

	return s ? s : def;
}

// the look's own words for a control or tab (label <text>): after the model's, which they replace; the
// control's id and what it does stay the model's
static void Style_Label( const int *matches, int n, itemDef_t *item ) {
	const modelField_t *f = Style_Value( matches, n, "label" );

	if ( f && f->count > 0 ) {
		UI_FeedTokens( &modelTokens[f->first], f->count );
		Item_ApplyKeyword( item, "text", MODEL_FEED_HANDLE );
	}
}

// the look: every property the layout does not take, through the item's (or the menu's) keywords
static qboolean Style_Look( const int *matches, int n, itemDef_t *item, menuDef_t *menu ) {
	int			i, j;
	qboolean	any = qfalse;

	for ( i = 0; i < n; i++ ) {
		const styleRule_t *r = &styleRules[matches[i]];
		for ( j = 0; j < r->propCount; j++ ) {
			const modelField_t *f = &modelFields[r->firstProp + j];
			if ( Style_IsLayout( f->key ) ) {
				continue;
			}
			any = qtrue;
			if ( !item && !menu ) {
				continue;
			}
			// background none: no picture (a filled style with one draws the picture tinted, not a fill)
			if ( !Q_stricmp( f->key, "background" ) && f->count == 1 && !Q_stricmp( modelTokens[f->first].string, "none" ) ) {
				if ( item ) {
					item->window.background = 0;
				} else {
					menu->window.background = 0;
				}
				continue;
			}
			UI_FeedTokens( &modelTokens[f->first], f->count );
			if ( item ) {
				Item_ApplyKeyword( item, f->key, MODEL_FEED_HANDLE );
			} else {
				Menu_ApplyKeyword( menu, f->key, MODEL_FEED_HANDLE );
			}
		}
	}
	return any;
}

// art's own placing words (decor { fit ; maxH <h> ; under ... }): the last decor's, for its builder
// (Style_FitRect; under: a control's art painted beneath it, as JK2's menus put a button's glow)
static qboolean	keywordsFit;
static float	keywordsMaxH;
static qboolean	keywordsUnder;

// item keywords from tokens, one after the other; image <shader> is style shader and background
static void Model_KeywordsFrom( itemDef_t *item, const modelToken_t *tokens, int count ) {
	int pos = 0;

	keywordsFit = qfalse;
	keywordsMaxH = 0;
	keywordsUnder = qfalse;
	while ( pos < count ) {
		const char *key = tokens[pos].string;
		if ( !Q_stricmp( key, "fit" ) ) {				// placed in its owner as a pop-up's parts are
			keywordsFit = qtrue;
			pos++;
			continue;
		}
		if ( !Q_stricmp( key, "under" ) ) {				// beneath its control
			keywordsUnder = qtrue;
			pos++;
			continue;
		}
		if ( !Q_stricmp( key, "maxH" ) && pos + 1 < count ) {
			keywordsMaxH = (float)atof( tokens[pos + 1].string );
			pos += 2;
			continue;
		}
		UI_FeedTokens( &tokens[pos + 1], count - pos - 1 );
		if ( !Q_stricmp( key, "image" ) ) {
			item->window.style = WINDOW_STYLE_SHADER;
			key = "background";
			if ( !( item->window.flags & WINDOW_FORECOLORSET ) ) {	// untinted unless it says (Build_Plate)
				item->window.foreColor[0] = item->window.foreColor[1] = item->window.foreColor[2] = item->window.foreColor[3] = 1;
				item->window.flags |= WINDOW_FORECOLORSET;
			}
		}
		if ( !Item_ApplyKeyword( item, key, MODEL_FEED_HANDLE ) && UI_FeedPosition() == 0 ) {
			Com_Printf( S_COLOR_YELLOW "the menu theme: %s is not an item keyword\n", key );
		}
		pos += 1 + UI_FeedPosition();
	}
}

static void Model_Keywords( itemDef_t *item, int first, int count ) {
	Model_KeywordsFrom( item, &modelTokens[first], count );
}

// the same, $n in a word being place (two digits): a control's art numbered by its place among its own
static void Model_KeywordsPlace( itemDef_t *item, int first, int count, int place ) {
	static modelToken_t	copy[64];
	char				word[MAX_STRING_CHARS];
	const char			*at;
	int					i;

	if ( place <= 0 || count > (int)ARRAY_LEN( copy ) ) {
		Model_Keywords( item, first, count );
		return;
	}
	for ( i = 0; i < count; i++ ) {
		copy[i] = modelTokens[first + i];
		at = copy[i].string ? strstr( copy[i].string, "$n" ) : NULL;
		if ( at ) {
			Q_strncpyz( word, copy[i].string, (int)( at - copy[i].string ) + 1 );
			Q_strcat( word, sizeof( word ), va( "%02i%s", place, at + 2 ) );
			copy[i].string = String_Alloc( word );
		}
	}
	Model_KeywordsFrom( item, copy, count );
}

/*
===============
The model
===============
*/

static const char *modelContainers[] = { "screen", "tabs", "tab", "page", "section", "columns", "buttons", "actions", "nav", NULL };

typedef struct {
	const char	*kind;
	int			type;
} modelKind_t;

static const modelKind_t modelKinds[] = {
	{ "button",		ITEM_TYPE_BUTTON },
	{ "toggle",		ITEM_TYPE_YESNO },
	{ "choice",		ITEM_TYPE_MULTI },
	{ "segmented",	ITEM_TYPE_MULTI },
	{ "dropdown",	ITEM_TYPE_MULTI },
	{ "slider",		ITEM_TYPE_SLIDER },
	{ "edit",		ITEM_TYPE_EDITFIELD },
	{ "number",		ITEM_TYPE_NUMERICFIELD },
	{ "bind",		ITEM_TYPE_BIND },
	{ "list",		ITEM_TYPE_LISTBOX },
	{ "text",		ITEM_TYPE_TEXT },
	{ "article",	ITEM_TYPE_TEXTSCROLL },
	{ "image",		ITEM_TYPE_TEXT },
	{ "custom",		ITEM_TYPE_OWNERDRAW },
	{ "row",		ITEM_TYPE_TEXT },		// a template of the settings list's rows (engineRows): one row each
	{ NULL,			0 }
};

static qboolean Model_IsContainer( const char *type ) {
	int i;

	for ( i = 0; modelContainers[i]; i++ ) {
		if ( !Q_stricmp( type, modelContainers[i] ) ) {
			return qtrue;
		}
	}
	return qfalse;
}

static const modelKind_t *Model_Kind( const char *type ) {
	int i;

	for ( i = 0; modelKinds[i].kind; i++ ) {
		if ( !Q_stricmp( type, modelKinds[i].kind ) ) {
			return &modelKinds[i];
		}
	}
	return NULL;
}

static const modelField_t *Node_Field( int node, const char *key ) {
	int i;

	for ( i = modelFieldCount - 1; i >= modelNodes[node].firstField; i-- ) {
		if ( modelFields[i].node == node && !Q_stricmp( modelFields[i].key, key ) ) {
			return &modelFields[i];
		}
	}
	return NULL;
}

static const char *Node_String( int node, const char *key ) {
	return Field_String( Node_Field( node, key ) );
}

static int Node_Add( const char *type, const char *id, int parent ) {
	modelNode_t *n;

	if ( modelNodeCount >= MODEL_MAX_NODES ) {
		Model_Full( "nodes" );
		return -1;
	}
	n = &modelNodes[modelNodeCount];
	memset( n, 0, sizeof( *n ) );
	n->type = String_Alloc( type );
	n->id = id;
	n->parent = parent;
	n->child = n->next = -1;
	n->body = -1;
	n->firstField = modelFieldCount;
	if ( parent >= 0 ) {
		int *link = &modelNodes[parent].child;
		while ( *link >= 0 ) {
			link = &modelNodes[*link].next;
		}
		*link = modelNodeCount;
	}
	return modelNodeCount++;
}

// a field's values: one token or a { } block; when takes a cvar and a block
static qboolean Model_ParseField( int handle, int node, const char *key ) {
	pc_token_t		tok;
	modelField_t	*f;
	int				values = Q_stricmp( key, "when" ) ? 1 : 2;

	if ( modelFieldCount >= MODEL_MAX_FIELDS ) {
		Model_Full( "fields" );
		return qfalse;
	}
	f = &modelFields[modelFieldCount++];
	f->key = String_Alloc( key );
	f->node = node;
	f->first = modelTokenCount;
	while ( values-- > 0 ) {
		if ( !trap_PC_ReadToken( handle, &tok ) || Model_Store( &tok ) < 0 ) {
			return qfalse;
		}
		if ( tok.string[0] == '{' && !tok.string[1] && !Model_StoreBlock( handle ) ) {
			return qfalse;
		}
	}
	f->count = modelTokenCount - f->first;
	return qtrue;
}

// a container's body, its { read: fields and children up to }
static qboolean Model_ParseBody( int handle, int node ) {
	pc_token_t	tok;
	static int	unnamed;

	modelNodes[node].firstField = modelFieldCount;
	while ( 1 ) {
		const char *type;
		const char *id;
		int			child;

		if ( !trap_PC_ReadToken( handle, &tok ) ) {
			return qfalse;
		}
		if ( tok.string[0] == '}' && !tok.string[1] ) {
			return qtrue;
		}
		type = String_Alloc( tok.string );
		// rows <pages>, setting <name> and about <id>: a leaf, no braces
		if ( !Q_stricmp( type, "rows" ) || !Q_stricmp( type, "setting" ) || !Q_stricmp( type, "about" ) ) {
			if ( !trap_PC_ReadToken( handle, &tok ) ) {
				return qfalse;
			}
			child = Node_Add( type, String_Alloc( tok.string ), node );
			if ( child < 0 ) {
				return qfalse;
			}
			continue;
		}
		if ( !Model_IsContainer( type ) && !Model_Kind( type ) ) {
			// a field: its values
			if ( !Model_ParseField( handle, node, type ) ) {
				return qfalse;
			}
			continue;
		}
		// a child: <type> [<id>] {
		if ( !trap_PC_ReadToken( handle, &tok ) ) {
			return qfalse;
		}
		if ( tok.string[0] == '{' && !tok.string[1] ) {
			id = String_Alloc( va( "%s%i", type, ++unnamed ) );
		} else {
			id = String_Alloc( tok.string );
			if ( !trap_PC_ReadToken( handle, &tok ) || tok.string[0] != '{' ) {
				Com_Printf( S_COLOR_YELLOW "the menu model: %s %s needs a {\n", type, id );
				return qfalse;
			}
		}
		child = Node_Add( type, id, node );
		if ( child < 0 ) {
			return qfalse;
		}
		if ( Model_IsContainer( type ) ) {
			if ( !Model_ParseBody( handle, child ) ) {
				return qfalse;
			}
		} else {
			// a control: its item keywords, braces and all, for Item_Parse
			modelNodes[child].body = Model_Store( &tok );
			if ( modelNodes[child].body < 0 || !Model_StoreBlock( handle ) ) {
				return qfalse;
			}
			modelNodes[child].bodyCount = modelTokenCount - modelNodes[child].body;
		}
	}
	return qfalse;
}

static void Model_LoadFile( const char *path ) {
	pc_token_t	tok;
	int			handle, node;

	handle = trap_PC_LoadSource( path );
	if ( !handle ) {
		return;
	}
	while ( trap_PC_ReadToken( handle, &tok ) ) {
		const char *type;

		// a screen, a nav that screens share (uses <id>), or what a mod adds to a screen (adds <id>)
		if ( Q_stricmp( tok.string, "screen" ) && Q_stricmp( tok.string, "nav" ) && Q_stricmp( tok.string, "adds" ) ) {
			Com_Printf( S_COLOR_YELLOW "%s: %s where a screen should be\n", path, tok.string );
			break;
		}
		type = String_Alloc( tok.string );
		if ( !trap_PC_ReadToken( handle, &tok ) ) {
			break;
		}
		node = Node_Add( type, String_Alloc( tok.string ), -1 );
		if ( node < 0 || !trap_PC_ReadToken( handle, &tok ) || tok.string[0] != '{' || !Model_ParseBody( handle, node ) ) {
			Com_Printf( S_COLOR_YELLOW "%s: %s %s could not be read\n", path, type, node >= 0 ? modelNodes[node].id : "" );
			break;
		}
	}
	trap_PC_FreeSource( handle );
}

// whether a container is one of a kind in what holds it: an added one goes into it, whatever its id
static qboolean Model_OnlyOne( const char *type ) {
	return (qboolean)( !Q_stricmp( type, "tabs" ) || !Q_stricmp( type, "actions" ) || !Q_stricmp( type, "nav" ) );
}

// what from holds goes into into: a container into its namesake (or the one tabs, actions or nav),
// anything else after what into has
static void Model_Merge( int from, int into ) {
	int c = modelNodes[from].child;

	modelNodes[from].child = -1;
	while ( c >= 0 ) {
		int next = modelNodes[c].next, same, *link;

		for ( same = modelNodes[into].child; same >= 0; same = modelNodes[same].next ) {
			if ( !Q_stricmp( modelNodes[same].type, modelNodes[c].type )
				&& ( Model_OnlyOne( modelNodes[c].type ) || !Q_stricmp( modelNodes[same].id, modelNodes[c].id ) ) ) {
				break;
			}
		}
		if ( same >= 0 && Model_IsContainer( modelNodes[c].type ) ) {
			Model_Merge( c, same );
		} else if ( same >= 0 ) {
			Com_Printf( S_COLOR_YELLOW "the menu model: %s %s is in %s already\n", modelNodes[c].type, modelNodes[c].id,
				modelNodes[into].id );
		} else {
			modelNodes[c].parent = into;
			modelNodes[c].next = -1;
			link = &modelNodes[into].child;
			while ( *link >= 0 ) {
				link = &modelNodes[*link].next;
			}
			*link = c;
		}
		c = next;
	}
}

// adds <screen> { ... } (a mod's file): its tabs, pages, sections, rows and buttons go into that screen
static void Model_Adds( void ) {
	int a, s;

	for ( a = 0; a < modelNodeCount; a++ ) {
		if ( modelNodes[a].parent >= 0 || Q_stricmp( modelNodes[a].type, "adds" ) ) {
			continue;
		}
		for ( s = 0; s < modelNodeCount; s++ ) {
			if ( modelNodes[s].parent < 0 && !Q_stricmp( modelNodes[s].type, "screen" ) && !Q_stricmp( modelNodes[s].id, modelNodes[a].id ) ) {
				break;
			}
		}
		if ( s >= modelNodeCount ) {
			Com_Printf( S_COLOR_YELLOW "the menu model: adds %s: no such screen\n", modelNodes[a].id );
			continue;
		}
		Model_Merge( a, s );
	}
}

/*
===============
Laying out and building
===============
*/

#define MODEL_MAX_LAID	256

typedef struct {
	menuDef_t		*menu;
	int				screen;
	const char		*group;				// the page's group, or NULL
	const char		*whenCvar;			// a container's when, for what is in it
	const char		*whenValues;
	styleNode_t		path[MODEL_MAX_DEPTH];
	int				depth;
	// the region being laid out
	rectDef_t		area;
	float			gap, rowHeight, step, padding;
	// the place after the screen's tabs, for buttons that join them (join tabs), and the step to the next
	rectDef_t		joinAt;
	float			joinStepX, joinStepY;
	qboolean		joinSet;
	// the state of the region being laid out (replace: a page's own tabs in the screen's place), or NULL
	const char		*regionState;
	// the group of what a page's own tabs replace (the screen's title, tabs and what joins them), or NULL;
	// and its opposite, what shows only with such a page (the top row's entries in their other look)
	const char		*chrome;
	const char		*chromeOff;
	// the nav the screen uses (its twins: controls that do what an entry of it does), or -1
	int				nav;
	// the place of the control being built among its own (1 the first: $n in its art), and whether the
	// node just laid out took a place
	int				place;
	qboolean		placed;
	// the controls of the screen laid out so far and their places (shares <id>: in the place of one of them)
	const char		*laidIds[MODEL_MAX_LAID];
	rectDef_t		laidRects[MODEL_MAX_LAID];
	int				laidCount;
	// whether the look shows help on this screen (hints 0: no help texts, no help lines)
	qboolean		hints;
} modelBuild_t;

static qboolean	modelReplaces[MODEL_MAX_NODES];	// a page whose own tabs replace the screen's (this screen)

#define MODEL_MAX_BODY	1024		// a control's body, its words for the item

static const char *Model_BackScript( int screen );
static const char *Screen_EscScript( int screen );
static int Model_FindScreen( const char *id );

#define MODEL_MAX_STRIP	24

static const char *Node_BodyWord( int node, const char *key );

// whether a node is for this place: context main (the main menu), game (in game) or both (a
// control's is in its body)
static qboolean Node_InContext( int node ) {
	const char *context = modelNodes[node].body >= 0 ? Node_BodyWord( node, "context" ) : Node_String( node, "context" );

	if ( !context || !Q_stricmp( context, "both" ) ) {
		return qtrue;
	}
	return (qboolean)( !Q_stricmp( context, uiInfo.inGameLoad ? "game" : "main" ) );
}

// the first child of a type that is for this place, or -1
static int Node_Child( int node, const char *type ) {
	int c;

	for ( c = modelNodes[node].child; c >= 0; c = modelNodes[c].next ) {
		if ( !Q_stricmp( modelNodes[c].type, type ) && Node_InContext( c ) ) {
			return c;
		}
	}
	return -1;
}

// a script field of a node, as the menus keep scripts, or NULL
static const char *Node_Script( int node, const char *key ) {
	const modelField_t	*f = Node_Field( node, key );
	const char			*out = NULL;

	if ( !f ) {
		return NULL;
	}
	UI_FeedTokens( &modelTokens[f->first], f->count );
	if ( !PC_Script_Parse( MODEL_FEED_HANDLE, &out ) ) {
		return NULL;
	}
	return out;
}

// what a control's do does, as a script, or NULL
static const char *Node_Script_Do( int node ) {
	const modelNode_t	*nd = &modelNodes[node];
	const char			*out = NULL;
	int					i, depth = 0;

	for ( i = 0; i + 1 < nd->bodyCount; i++ ) {
		const char *t = modelTokens[nd->body + i].string;
		if ( t[0] == '{' && !t[1] ) {
			depth++;
		} else if ( t[0] == '}' && !t[1] ) {
			depth--;
		} else if ( depth == 1 && !Q_stricmp( t, "do" ) ) {
			int start = i + 1, end = start, d = 0;
			for ( ; end < nd->bodyCount; end++ ) {
				const char *e = modelTokens[nd->body + end].string;
				if ( e[0] == '{' && !e[1] ) {
					d++;
				} else if ( e[0] == '}' && !e[1] && --d == 0 ) {
					break;
				}
			}
			UI_FeedTokens( &modelTokens[nd->body + start], end - start + 1 );
			return PC_Script_Parse( MODEL_FEED_HANDLE, &out ) ? out : NULL;
		}
	}
	return NULL;
}

// a script of a node for this place: <key>Main or <key>Game if it has one, else <key>
static const char *Node_PlaceScript( int node, const char *key ) {
	const char *s = Node_Script( node, va( "%s%s", key, uiInfo.inGameLoad ? "Game" : "Main" ) );

	return s ? s : Node_Script( node, key );
}

// a script onto one being put together, ended with ;
static void Script_Add( char *out, int size, const char *s ) {
	if ( s && s[0] ) {
		Q_strcat( out, size, s );
		Q_strcat( out, size, " ; " );
	}
}

static void Build_Push( modelBuild_t *b, const char *type, const char *role, const char *state, const char *id ) {
	styleNode_t *n;

	if ( b->depth >= MODEL_MAX_DEPTH ) {
		b->depth++;
		return;
	}
	n = &b->path[b->depth++];
	n->type = type;
	n->role = role;
	n->state = state;
	n->id = id;
}

static int Build_Match( modelBuild_t *b, int *matches ) {
	return Style_Match( b->path, b->depth < MODEL_MAX_DEPTH ? b->depth : MODEL_MAX_DEPTH, matches );
}

// what every built item has: shown, its rectangle, its page's group, its container's when
static void Build_Place( modelBuild_t *b, itemDef_t *item, const rectDef_t *r ) {
	item->window.flags |= WINDOW_VISIBLE;
	item->window.rectClient = *r;
	// centred or right-aligned text with no place of its own: the middle or the end of its rectangle
	if ( !item->textalignx && item->textalignment == ITEM_ALIGN_CENTER ) {
		item->textalignx = r->w / 2;
	} else if ( !item->textalignx && item->textalignment == ITEM_ALIGN_RIGHT ) {
		item->textalignx = r->w;
	}
	if ( !item->window.group && b->group ) {
		item->window.group = b->group;
	}
	if ( !item->cvarTest && b->whenCvar ) {
		item->cvarTest = b->whenCvar;
		item->enableCvar = b->whenValues;
		item->cvarFlags = CVAR_SHOW;
	}
}

// the theme's click sound for a control (sound <path>; none: no sound), before what it does
static const char *Build_Sound( const int *matches, int n, const char *script ) {
	const char *sound = Style_Word( matches, n, "sound", NULL );

	if ( !sound || !Q_stricmp( sound, "none" ) ) {
		return script;
	}
	return String_Alloc( va( "play \"%s\" ; %s", sound, script ? script : "" ) );
}

// the theme's plate behind a control (plate <shader>; none: no plate): a decoration item made before
// it (so drawn under it), placed with it by Build_PlateOn
static itemDef_t *Build_Plate( modelBuild_t *b, const int *matches, int n ) {
	const modelField_t	*f = Style_Value( matches, n, "plate" );
	itemDef_t			*item;

	if ( !f || !f->count || !Q_stricmp( Field_String( f ), "none" ) ) {
		return NULL;
	}
	item = Menu_CreateItem( b->menu );
	if ( !item ) {
		return NULL;
	}
	item->window.style = WINDOW_STYLE_SHADER;
	UI_FeedTokens( &modelTokens[f->first], f->count );
	Item_ApplyKeyword( item, "background", MODEL_FEED_HANDLE );
	// untinted: a shader item without a colour of its own is drawn in whatever colour the item
	// before it left set (Window_Paint)
	item->window.foreColor[0] = item->window.foreColor[1] = item->window.foreColor[2] = item->window.foreColor[3] = 1;
	item->window.flags |= WINDOW_DECORATION | WINDOW_FORECOLORSET;
	return item;
}

// a plate where its control is, shown when it is
static void Build_PlateOn( modelBuild_t *b, itemDef_t *plate, const itemDef_t *item ) {
	if ( !plate || !item ) {
		return;
	}
	Build_Place( b, plate, &item->window.rectClient );
	plate->cvarTest = item->cvarTest;
	plate->enableCvar = item->enableCvar;
	plate->cvarFlags = item->cvarFlags;
}

// decor { ... } of the strongest rule that has any: one decoration item each
static void Build_Decor( modelBuild_t *b, const int *matches, int n ) {
	int i, j;

	for ( i = n - 1; i >= 0; i-- ) {
		const styleRule_t	*r = &styleRules[matches[i]];
		qboolean			any = qfalse;

		for ( j = 0; j < r->propCount; j++ ) {
			const modelField_t	*f = &modelFields[r->firstProp + j];
			itemDef_t			*item;
			rectDef_t			zero;

			if ( Q_stricmp( f->key, "decor" ) ) {
				continue;
			}
			any = qtrue;
			if ( !f->count ) {				// decor { }: none
				continue;
			}
			item = Menu_CreateItem( b->menu );
			if ( !item ) {
				return;
			}
			memset( &zero, 0, sizeof( zero ) );
			Build_Place( b, item, &zero );
			item->window.flags |= WINDOW_DECORATION;
			Model_Keywords( item, f->first, f->count );
			if ( keywordsFit ) {						// fitted to the screen, as a pop-up's frame
				Style_FitRect( &item->window.rectClient, b->menu->window.rect.w, b->menu->window.rect.h, keywordsMaxH );
			}
		}
		if ( any ) {
			return;
		}
	}
}

// a node's when, onto an item that has none
static void Build_When( int node, itemDef_t *item ) {
	const modelField_t *f = Node_Field( node, "when" );

	if ( !f || f->count < 2 ) {
		return;
	}
	UI_FeedTokens( &modelTokens[f->first], f->count );
	Item_ApplyKeyword( item, "when", MODEL_FEED_HANDLE );
}

// a text of the model (a title, a heading), from a label
static itemDef_t *Build_Text( modelBuild_t *b, const char *role, const modelField_t *label, const rectDef_t *r ) {
	itemDef_t	*item;
	int			matches[STYLE_MAX_MATCHES], n;

	if ( !label || label->count < 1 ) {
		return NULL;
	}
	Build_Push( b, "text", role, NULL, NULL );
	n = Build_Match( b, matches );
	b->depth--;
	if ( Style_Float( matches, n, "omit", 0 ) > 0 ) {
		return NULL;								// omit 1: this look has no such text there (a box's title)
	}
	item = Menu_CreateItem( b->menu );
	if ( !item ) {
		return NULL;
	}
	item->type = ITEM_TYPE_TEXT;
	Style_Look( matches, n, item, NULL );
	UI_FeedTokens( &modelTokens[label->first], label->count );
	Item_ApplyKeyword( item, "text", MODEL_FEED_HANDLE );
	Style_Label( matches, n, item );				// the look's own words for it (label), as for a control
	Build_Place( b, item, r );
	item->window.flags |= WINDOW_DECORATION;
	return item;
}

// a region's plate, when the theme gives the region a look
static void Build_Region( modelBuild_t *b, const char *region, const rectDef_t *r ) {
	int			matches[STYLE_MAX_MATCHES], n;
	itemDef_t	*item;

	Build_Push( b, region, NULL, b->regionState, NULL );
	n = Build_Match( b, matches );
	if ( Style_Look( matches, n, NULL, NULL ) ) {
		item = Menu_CreateItem( b->menu );
		if ( item ) {
			Style_Look( matches, n, item, NULL );
			Build_Place( b, item, r );
			item->window.flags |= WINDOW_DECORATION;
		}
	}
	Build_Decor( b, matches, n );
	b->depth--;
}

// a word of a control's body (role <word>, context <word>), for the layout before it is built
static const char *Node_BodyWord( int node, const char *key ) {
	const modelNode_t	*nd = &modelNodes[node];
	int					i, depth = 0;

	for ( i = 0; i + 1 < nd->bodyCount; i++ ) {
		const char *s = modelTokens[nd->body + i].string;
		if ( s[0] == '{' && !s[1] ) {
			depth++;
		} else if ( s[0] == '}' && !s[1] ) {
			depth--;
		} else if ( depth == 1 && Tok_Is( nd->body + i, key ) ) {
			return modelTokens[nd->body + i + 1].string;
		}
	}
	return NULL;
}

static const char *Node_BodyRole( int node ) {
	return Node_BodyWord( node, "role" );
}

// a control: its kind's item, what it does from the model, how it looks from the theme
// a control's own art: decor in a rule for it, decoration items placed from the control's top-left and
// shown with it (its when too); decor in a rule for its :focus, art shown only while it has the focus (its
// onFocus shows it, its leaveFocus hides it). The strongest rule with decor gives all of it, of each kind.
// $n in the art's words is the control's place among its own (a theme's numbering of a list)
static void Build_ControlDecor( modelBuild_t *b, itemDef_t *item, int node, const char *kind, const char *state ) {
	int			pass, i, j, n, matches[STYLE_MAX_MATCHES];
	const char	*group = NULL;

	for ( pass = 0; pass < 2; pass++ ) {
		Build_Push( b, kind, Node_BodyRole( node ), !pass ? state
			: String_Alloc( va( "%s%sfocus", state ? state : "", state ? " " : "" ) ), modelNodes[node].id );
		n = Build_Match( b, matches );
		b->depth--;
		for ( i = n - 1; i >= 0; i-- ) {
			const styleRule_t		*r = &styleRules[matches[i]];
			const styleCompound_t	*last = &r->sel[r->selCount - 1];
			qboolean				any = qfalse;

			if ( ( last->state && Style_HasWord( last->state, "focus" ) ) != ( pass == 1 ) ) {
				continue;
			}
			for ( j = 0; j < r->propCount; j++ ) {
				const modelField_t	*f = &modelFields[r->firstProp + j];
				itemDef_t			*d;
				rectDef_t			zero;

				if ( Q_stricmp( f->key, "decor" ) ) {
					continue;
				}
				any = qtrue;
				if ( !f->count ) {				// decor { }: none
					continue;
				}
				d = Menu_CreateItem( b->menu );
				if ( !d ) {
					return;
				}
				memset( &zero, 0, sizeof( zero ) );
				Build_Place( b, d, &zero );
				d->window.flags |= WINDOW_DECORATION;
				Model_KeywordsPlace( d, f->first, f->count, b->place );
				if ( keywordsFit ) {					// fitted to the control (a glow as big as its button)
					Style_FitRect( &d->window.rectClient, item->window.rectClient.w, item->window.rectClient.h, keywordsMaxH );
				}
				d->window.rectClient.x += item->window.rectClient.x;
				d->window.rectClient.y += item->window.rectClient.y;
				if ( keywordsUnder ) {					// painted before the control: moved just before it
					menuDef_t	*m = b->menu;
					int			at = m->itemCount - 1;

					while ( at > 0 && m->items[at - 1] != item ) {
						at--;
					}
					if ( at > 0 ) {
						memmove( &m->items[at], &m->items[at - 1], ( m->itemCount - at ) * sizeof( m->items[0] ) );
						m->items[at - 1] = d;
					}
				}
				d->cvarTest = item->cvarTest;
				d->enableCvar = item->enableCvar;
				d->cvarFlags = item->cvarFlags;
				if ( pass ) {
					if ( !group ) {
						group = String_Alloc( va( "%s_focus", item->window.name ) );
					}
					d->window.group = group;
					d->window.flags &= ~WINDOW_VISIBLE;
				}
			}
			if ( any ) {
				break;
			}
		}
	}
	if ( group ) {
		item->onFocus = String_Alloc( va( "%s show %s ; ", item->onFocus ? item->onFocus : "", group ) );
		item->leaveFocus = String_Alloc( va( "%s hide %s ; ", item->leaveFocus ? item->leaveFocus : "", group ) );
	}
}

// a control laid out, and the place it took
static void Build_Laid( modelBuild_t *b, const char *id, const rectDef_t *r ) {
	if ( id && b->laidCount < MODEL_MAX_LAID ) {
		b->laidIds[b->laidCount] = id;
		b->laidRects[b->laidCount++] = *r;
	}
}

// a control that is an alternative to another (shares <id>: one of them shows at a time, by their when): the
// place of that one, laid out before it on the screen
static qboolean Build_Shared( modelBuild_t *b, int node, rectDef_t *r ) {
	const char	*other = Node_BodyWord( node, "shares" );
	int			i;

	if ( !other ) {
		return qfalse;
	}
	for ( i = b->laidCount - 1; i >= 0; i-- ) {
		if ( !Q_stricmp( b->laidIds[i], other ) ) {
			*r = b->laidRects[i];
			return qtrue;
		}
	}
	Com_Printf( S_COLOR_YELLOW "the menu model: %s shares the place of %s, which is not laid out before it\n", modelNodes[node].id, other );
	return qfalse;
}

static itemDef_t *Build_Control( modelBuild_t *b, int node, const char *kind, const char *state, const rectDef_t *where ) {
	static modelToken_t	body[MODEL_MAX_BODY];
	const modelNode_t	*nd = &modelNodes[node];
	const modelKind_t	*k = Model_Kind( kind );
	itemDef_t			*item, *plate;
	int					matches[STYLE_MAX_MATCHES], n, i, count = 0, depth = 0;
	qboolean			shows = (qboolean)( !Q_stricmp( kind, "text" ) || !Q_stricmp( kind, "image" ) );
	float				aspect = 0;
	rectDef_t			own = *where, *r = &own;

	// its body for the item: the model's own words (aspect <w/h>) taken out
	for ( i = 0; nd->body >= 0 && i < nd->bodyCount && count < MODEL_MAX_BODY; i++ ) {
		const modelToken_t *t = &modelTokens[nd->body + i];
		if ( t->string[0] == '{' && !t->string[1] ) {
			depth++;
		} else if ( t->string[0] == '}' && !t->string[1] ) {
			depth--;
		} else if ( depth == 1 && !Q_stricmp( t->string, "aspect" ) && i + 1 < nd->bodyCount ) {
			aspect = (float)atof( modelTokens[nd->body + ++i].string );
			continue;
		} else if ( depth == 1 && !Q_stricmp( t->string, "shares" ) && i + 1 < nd->bodyCount ) {
			i++;									// the layout's (Build_Shared)
			continue;
		}
		body[count++] = *t;
	}

	Build_Push( b, kind, Node_BodyRole( node ), state, nd->id );
	n = Build_Match( b, matches );
	b->depth--;
	plate = Build_Plate( b, matches, n );
	item = Menu_CreateItem( b->menu );
	if ( !item ) {
		return NULL;
	}
	item->type = k ? k->type : ITEM_TYPE_BUTTON;
	Item_ValidateTypeData( item );
	if ( !Q_stricmp( kind, "segmented" ) ) {
		UI_FeedTokens( NULL, 0 );
		Item_ApplyKeyword( item, "segmented", MODEL_FEED_HANDLE );
	}
	// the theme's look, then what the model says (what it does; rarely a look, which then wins)
	Style_Look( matches, n, item, NULL );
	if ( count ) {
		UI_FeedTokens( body, count );
		Item_Parse( MODEL_FEED_HANDLE, item );
	}
	Style_Label( matches, n, item );
	if ( !item->window.name ) {
		item->window.name = nd->id;
	}
	if ( shows ) {
		item->window.flags |= WINDOW_DECORATION;
	} else {
		// a back button with nothing of its own to do: what Escape does (the screen's back, else its onEsc or closing it)
		if ( !item->action && Node_BodyRole( node ) && !Q_stricmp( Node_BodyRole( node ), "back" ) ) {
			item->action = Node_String( b->screen, "back" ) ? Model_BackScript( b->screen ) : Screen_EscScript( b->screen );
		}
		item->action = Build_Sound( matches, n, item->action );
	}
	if ( aspect > 0 ) {
		float w = r->h * aspect;
		if ( Q_stricmp( Style_Word( matches, n, "align", "center" ), "left" ) ) {
			own.x += ( own.w - w ) / 2;
		}
		own.w = w;
	}
	Build_When( node, item );
	Build_Place( b, item, r );
	if ( Node_BodyWord( node, "visible" ) && !atoi( Node_BodyWord( node, "visible" ) ) ) {
		item->window.flags &= ~WINDOW_VISIBLE;		// hidden until the game's code shows it, as in JK2's own menus
	}
	Build_Laid( b, nd->id, r );
	Build_PlateOn( b, plate, item );
	Build_ControlDecor( b, item, node, kind, state );
	Item_InitControls( item );
	return item;
}

// the rectangle of a region of the screen (a theme's region <name>)
static qboolean Build_RegionRect( modelBuild_t *b, const char *region, rectDef_t *r ) {
	int			matches[STYLE_MAX_MATCHES], n, depth = b->depth;
	styleNode_t	save = b->path[1];

	b->depth = 1;
	Build_Push( b, region, NULL, NULL, NULL );
	n = Build_Match( b, matches );
	b->depth = depth;
	b->path[1] = save;
	return Style_Rect( matches, n, r );
}

// a control the theme places itself: its rect, inside its region or the one region <name> names
static qboolean Build_Placed( modelBuild_t *b, const int *matches, int n, rectDef_t *r ) {
	rectDef_t	own, base = b->area;
	const char	*region = Style_Word( matches, n, "region", NULL );

	if ( !Style_Rect( matches, n, &own ) ) {
		return qfalse;
	}
	if ( Style_Float( matches, n, "fit", 0 ) > 0 ) {		// fitted to the screen, as a pop-up's parts
		Style_FitRect( &own, b->menu->window.rect.w, b->menu->window.rect.h, 0 );
		*r = own;
		return qtrue;
	}
	if ( region && !Build_RegionRect( b, region, &base ) ) {
		Com_Printf( S_COLOR_YELLOW "the menu theme: no region %s\n", region );
		base = b->area;
	}
	r->x = base.x + own.x;
	r->y = base.y + own.y;
	r->w = own.w;
	r->h = own.h;
	return qtrue;
}

#define PIN_NONE	0
#define PIN_START	1
#define PIN_END		2

static void Build_StripRect( const rectDef_t *area, qboolean across, float padding, float pos, float size, rectDef_t *out ) {
	if ( across ) {
		out->x = area->x + pos;
		out->y = area->y + padding;
		out->w = size;
		out->h = area->h - 2 * padding;
	} else {
		out->x = area->x + padding;
		out->y = area->y + pos;
		out->w = area->w - 2 * padding;
		out->h = size;
	}
}

// rectangles one after the other across or down an area: a size of 0 shares the room left; pinned
// ones come first from the start (pin start) or last at the end (pin end), the others go by align
// (left, right or center) in what they leave
static void Build_StripIn( const rectDef_t *area, qboolean across, const char *align, float gap, float padding,
	int count, const float *sizes, const int *pinned, rectDef_t *out ) {
	int		i, shared = 0, others = 0;
	float	full = ( across ? area->w : area->h ) - 2 * padding;
	float	used = 0, share, pos, end, total = 0;

	for ( i = 0; i < count; i++ ) {
		if ( sizes[i] > 0 ) {
			used += sizes[i];
		} else {
			shared++;
		}
	}
	share = shared ? ( full - gap * ( count - 1 ) - used ) / shared : 0;
	pos = padding;
	for ( i = 0; i < count; i++ ) {
		float size = sizes[i] > 0 ? sizes[i] : share;
		if ( pinned[i] == PIN_START ) {
			Build_StripRect( area, across, padding, pos, size, &out[i] );
			pos += size + gap;
		}
	}
	end = padding + full;
	for ( i = count - 1; i >= 0; i-- ) {
		float size = sizes[i] > 0 ? sizes[i] : share;
		if ( pinned[i] == PIN_END ) {
			end -= size;
			Build_StripRect( area, across, padding, end, size, &out[i] );
			end -= gap;
		}
	}
	// the others, by align, in what the pinned ones leave
	for ( i = 0; i < count; i++ ) {
		if ( pinned[i] == PIN_NONE ) {
			total += ( sizes[i] > 0 ? sizes[i] : share ) + ( others++ ? gap : 0 );
		}
	}
	if ( !shared && !Q_stricmp( align, "right" ) ) {
		pos = end - total;
	} else if ( !shared && !Q_stricmp( align, "center" ) ) {
		pos = pos + ( end - pos - total ) / 2;
	}
	for ( i = 0; i < count; i++ ) {
		float size = sizes[i] > 0 ? sizes[i] : share;
		if ( pinned[i] == PIN_NONE ) {
			Build_StripRect( area, across, padding, pos, size, &out[i] );
			pos += size + gap;
		}
	}
}

// a region's room and spacing, from the theme
static qboolean Build_Area( modelBuild_t *b, const char *region, const rectDef_t *fallback ) {
	int			matches[STYLE_MAX_MATCHES], n;
	qboolean	found;

	Build_Push( b, region, NULL, b->regionState, NULL );
	n = Build_Match( b, matches );
	b->depth--;
	found = Style_Rect( matches, n, &b->area );
	if ( found && Style_Float( matches, n, "fit", 0 ) > 0 ) {	// fitted to the screen, as a pop-up's parts
		Style_FitRect( &b->area, b->menu->window.rect.w, b->menu->window.rect.h, 0 );
	}
	if ( !found ) {
		if ( !fallback ) {
			return qfalse;
		}
		b->area = *fallback;
	}
	b->gap = Style_Float( matches, n, "gap", 2 );
	b->rowHeight = Style_Float( matches, n, "rowHeight", 20 );
	b->step = Style_Float( matches, n, "step", 0 );
	b->padding = Style_Float( matches, n, "padding", 0 );
	return qtrue;
}

// buttons (or tabs) one after the other across or down the region being laid out
static void Build_Strip( modelBuild_t *b, const char *region, int count, const float *sizes, const int *pinned,
	rectDef_t *out ) {
	int			matches[STYLE_MAX_MATCHES], n;
	qboolean	across;

	Build_Push( b, region, NULL, b->regionState, NULL );
	n = Build_Match( b, matches );
	b->depth--;
	across = (qboolean)Q_stricmp( Style_Word( matches, n, "direction", !Q_stricmp( region, "nav" ) ? "down" : "across" ), "down" );
	Build_StripIn( &b->area, across, Style_Word( matches, n, "align", "left" ), b->gap, b->padding, count, sizes, pinned, out );
}

// whether a control is pinned to the start (pin start) or the end (pin end) of its row
static int Style_Pinned( const int *matches, int n ) {
	const char *pin = Style_Word( matches, n, "pin", NULL );

	if ( pin && ( !Q_stricmp( pin, "start" ) || !Q_stricmp( pin, "left" ) ) ) {
		return PIN_START;
	}
	if ( pin && ( !Q_stricmp( pin, "end" ) || !Q_stricmp( pin, "right" ) ) ) {
		return PIN_END;
	}
	return PIN_NONE;
}

// the page a tab shows, under a node (a screen's pages, and pages of pages), or -1
static int Model_FindPage( int parent, const char *id ) {
	int c, p;

	if ( !id ) {
		return -1;
	}
	for ( c = modelNodes[parent].child; c >= 0; c = modelNodes[c].next ) {
		if ( Q_stricmp( modelNodes[c].type, "page" ) ) {
			continue;
		}
		if ( !Q_stricmp( modelNodes[c].id, id ) ) {
			return c;
		}
		p = Model_FindPage( c, id );
		if ( p >= 0 ) {
			return p;
		}
	}
	return -1;
}

// the first tab of a row that shows a page here, or -1
static int Tabs_First( int tabs ) {
	int c;

	for ( c = modelNodes[tabs].child; c >= 0; c = modelNodes[c].next ) {
		if ( !Q_stricmp( modelNodes[c].type, "tab" ) && Node_InContext( c ) && Node_String( c, "shows" ) ) {
			return c;
		}
	}
	return -1;
}

// the cvar a row of tabs keeps its chosen tab in: the screen's, or a page's (its own row)
static const char *Tabs_Cvar( modelBuild_t *b, int tabs ) {
	int owner = modelNodes[tabs].parent;

	if ( owner == b->screen ) {
		return String_Alloc( va( "ui_model_tab_%s", modelNodes[b->screen].id ) );
	}
	return String_Alloc( va( "ui_model_tab_%s_%s", modelNodes[b->screen].id, modelNodes[owner].id ) );
}

// hide every page under a node, any depth: the script
static void Pages_Hide( int node, const char *screenId, char *out, int size ) {
	int c;

	for ( c = modelNodes[node].child; c >= 0; c = modelNodes[c].next ) {
		if ( !Q_stricmp( modelNodes[c].type, "page" ) ) {
			Q_strcat( out, size, va( "hide mp_%s_%s ; ", screenId, modelNodes[c].id ) );
			Pages_Hide( c, screenId, out, size );
		}
	}
}

// what choosing a tab does: its own script (do), opening a screen (opens), or showing its page (shows):
// every page of its row hidden, its page shown (and that page's first page of its own), onShow run
static const char *Tab_Script( modelBuild_t *b, int tab, const char *hide ) {
	static char	s[4096];
	const char	*own = Node_PlaceScript( tab, "do" );
	const char	*opens = Node_String( tab, "opens" );
	const char	*shows = Node_String( tab, "shows" );
	const char	*screenId = modelNodes[b->screen].id;
	int			page, subTabs, first;

	if ( own ) {
		return own;
	}
	if ( opens ) {
		return String_Alloc( va( "open %s ; ", opens ) );
	}
	if ( !shows ) {
		return "";
	}
	s[0] = 0;
	Q_strcat( s, sizeof( s ), hide );
	// (ui_model_page: the screen last opened or used, again its own after a dialog over it closed)
	Q_strcat( s, sizeof( s ), va( "show mp_%s_%s ; setcvar %s %s ; setcvar ui_model_page %s ; ", screenId, shows,
		Tabs_Cvar( b, modelNodes[tab].parent ), modelNodes[tab].id, screenId ) );
	page = Model_FindPage( b->screen, shows );
	// a screen's tab: what a page's own tabs replace back, or away for that page
	if ( b->chrome && modelNodes[tab].parent >= 0 && modelNodes[modelNodes[tab].parent].parent == b->screen ) {
		qboolean replaces = (qboolean)( page >= 0 && modelReplaces[page] );

		Q_strcat( s, sizeof( s ), va( "%s %s ; %s %s ; ", replaces ? "hide" : "show", b->chrome,
			replaces ? "show" : "hide", b->chromeOff ) );
	}
	if ( page >= 0 ) {
		Script_Add( s, sizeof( s ), Node_PlaceScript( page, "onShow" ) );
		subTabs = Node_Child( page, "tabs" );
		first = subTabs >= 0 ? Tabs_First( subTabs ) : -1;
		if ( first >= 0 ) {
			const char	*sub = Node_String( first, "shows" );
			int			subPage = Model_FindPage( page, sub );

			Q_strcat( s, sizeof( s ), va( "show mp_%s_%s ; setcvar %s %s ; ", screenId, sub, Tabs_Cvar( b, subTabs ),
				modelNodes[first].id ) );
			if ( subPage >= 0 ) {
				Script_Add( s, sizeof( s ), Node_PlaceScript( subPage, "onShow" ) );
			}
		}
	}
	return String_Alloc( s );
}

// a row of tabs in its region: a tab is two items, its look and its look selected (when the row's cvar
// names it); its size the region's tabSize (a number, share, or fit [<least> [<more>]]: its text's
// width). The first tab's script (what shows the row's first page), or NULL
static const char *Build_Tabs( modelBuild_t *b, int tabs, const char *region, const char *hide ) {
	int			c, count = 0, i, state, matches[STYLE_MAX_MATCHES], n;
	int			nodes[MODEL_MAX_STRIP];
	float		sizes[MODEL_MAX_STRIP], fit[2] = { 0, 0 }, upto = 0;
	int			pinned[MODEL_MAX_STRIP];
	qboolean	isFit, isUpto, across;
	rectDef_t	rects[MODEL_MAX_STRIP];
	itemDef_t	*items[MODEL_MAX_STRIP][2], *plates[MODEL_MAX_STRIP][2];
	const char	*tabCvar = Tabs_Cvar( b, tabs ), *tabSize, *firstScript = NULL;
	const modelField_t *f;

	Build_Push( b, region, NULL, b->regionState, NULL );
	n = Build_Match( b, matches );
	b->depth--;
	tabSize = Style_Word( matches, n, "tabSize", "share" );
	isFit = (qboolean)!Q_stricmp( tabSize, "fit" );
	isUpto = (qboolean)!Q_stricmp( tabSize, "upto" );
	across = (qboolean)Q_stricmp( Style_Word( matches, n, "direction", !Q_stricmp( region, "nav" ) ? "down" : "across" ), "down" );
	f = Style_Value( matches, n, "tabSize" );
	if ( ( isFit || isUpto ) && f && f->count > 1 ) {
		modelField_t rest = *f;
		rest.first++;
		rest.count--;
		Field_Floats( &rest, fit, 2 );
	}
	for ( c = modelNodes[tabs].child; c >= 0 && count < MODEL_MAX_STRIP; c = modelNodes[c].next ) {
		const char	*id = modelNodes[c].id;
		const char	*shows = Node_String( c, "shows" );
		const char	*role = Node_String( c, "role" );
		const char	*script;

		if ( Q_stricmp( modelNodes[c].type, "tab" ) || !Node_InContext( c ) ) {
			continue;
		}
		script = Tab_Script( b, c, hide );
		if ( shows && !firstScript ) {
			firstScript = script;
		}
		nodes[count] = c;
		pinned[count] = PIN_NONE;
		sizes[count] = ( isFit || !Q_stricmp( tabSize, "share" ) ) ? 0 : atof( tabSize );
		items[count][0] = items[count][1] = plates[count][0] = plates[count][1] = NULL;
		for ( state = 0; state < ( shows ? 2 : 1 ); state++ ) {
			itemDef_t *item;

			Build_Push( b, region, NULL, b->regionState, NULL );
			Build_Push( b, "tab", role, state ? "selected" : NULL, id );
			n = Build_Match( b, matches );
			b->depth -= 2;
			plates[count][state] = Build_Plate( b, matches, n );
			item = Menu_CreateItem( b->menu );
			if ( !item ) {
				return firstScript;
			}
			items[count][state] = item;
			item->type = ITEM_TYPE_BUTTON;
			Item_ValidateTypeData( item );
			Style_Look( matches, n, item, NULL );
			item->window.name = String_Alloc( state ? va( "%s_selected", id ) : id );
			item->modelRole = role;
			if ( Node_Field( c, "label" ) ) {
				const modelField_t *label = Node_Field( c, "label" );
				UI_FeedTokens( &modelTokens[label->first], label->count );
				Item_ApplyKeyword( item, "text", MODEL_FEED_HANDLE );
			}
			Style_Label( matches, n, item );
			if ( Node_Field( c, "help" ) ) {
				const modelField_t *help = Node_Field( c, "help" );
				UI_FeedTokens( &modelTokens[help->first], help->count );
				Item_ApplyKeyword( item, "descText", MODEL_FEED_HANDLE );
			}
			item->action = Build_Sound( matches, n, script );
			if ( shows ) {
				item->cvarTest = tabCvar;
				item->enableCvar = String_Alloc( va( "\"%s\" ", id ) );
				item->cvarFlags = state ? CVAR_SHOW : CVAR_HIDE;
			}
			if ( isFit && !state && item->text ) {
				sizes[count] = uiInfo.uiDC.textWidth( item->text, item->textscale, item->iMenuFont ) + fit[1];
				if ( sizes[count] < fit[0] ) {
					sizes[count] = fit[0];
				}
			}
		}
		count++;
	}
	if ( isUpto && count > 0 && fit[0] > 0 ) {
		float room = ( across ? b->area.w : b->area.h ) - 2 * b->padding - b->gap * ( count - 1 );
		upto = room / count;
		if ( upto > fit[0] ) {
			upto = fit[0];
		}
		if ( fit[1] > 0 && upto > fit[1] ) {
			upto = fit[1] * (int)( upto / fit[1] );
		}
		for ( i = 0; i < count; i++ ) {
			sizes[i] = upto;
			for ( state = 0; state < 2 && !across; state++ ) {
				if ( items[i][state] ) {
					items[i][state]->textaligny += ( upto - fit[0] ) / 2;
				}
			}
		}
	}
	Build_Strip( b, region, count, sizes, pinned, rects );
	if ( !Q_stricmp( region, "tabs" ) && count > 0 ) {
		b->joinStepX = count > 1 ? rects[count - 1].x - rects[count - 2].x : 0;
		b->joinStepY = count > 1 ? rects[count - 1].y - rects[count - 2].y : rects[0].h + b->gap;
		b->joinAt = rects[count - 1];
		b->joinAt.x += b->joinStepX;
		b->joinAt.y += b->joinStepY;
		b->joinSet = qtrue;
	}
	for ( i = 0; i < count; i++ ) {
		for ( state = 0; state < 2; state++ ) {
			if ( items[i][state] ) {
				Build_Place( b, items[i][state], &rects[i] );
				Build_When( nodes[i], items[i][state] );
				Build_PlateOn( b, plates[i][state], items[i][state] );
				Item_InitControls( items[i][state] );
			}
		}
	}
	return firstScript;
}

// whether a button opens this screen (a nav's entry for the screen it is on: open <screen> in its do)
static qboolean Node_OpensScreen( int node, const char *screenId ) {
	const modelNode_t	*nd = &modelNodes[node];
	int					i;

	for ( i = 0; i + 1 < nd->bodyCount; i++ ) {
		if ( Tok_Is( nd->body + i, "open" ) && Tok_Is( nd->body + i + 1, screenId ) ) {
			return qtrue;
		}
	}
	return qfalse;
}

// the screen a node's do opens (its first open), or NULL
static const char *Node_Opens( int node ) {
	const modelNode_t	*nd = &modelNodes[node];
	int					i;

	for ( i = 0; i + 1 < nd->bodyCount; i++ ) {
		if ( Tok_Is( nd->body + i, "open" ) ) {
			return modelTokens[nd->body + i + 1].string;
		}
	}
	return NULL;
}

// whether a control does what an entry of the screen's nav does (opens the same screen): a twin, which a
// theme may leave out where the nav shows (omit 1)
static qboolean Node_IsTwin( modelBuild_t *b, int node ) {
	const char	*opens = Node_Opens( node );
	int			c;

	if ( b->nav < 0 || !opens ) {
		return qfalse;
	}
	for ( c = modelNodes[b->nav].child; c >= 0; c = modelNodes[c].next ) {
		if ( Model_Kind( modelNodes[c].type ) && Node_InContext( c ) && Node_OpensScreen( c, opens ) ) {
			return qtrue;
		}
	}
	return qfalse;
}

// whether a button shows a page of this screen that takes the place of its tabs (modelPage <screen> <page>
// in its do: JK2's top row's CONTROLS)
static qboolean Node_ShowsReplacing( modelBuild_t *b, int node ) {
	const modelNode_t	*nd = &modelNodes[node];
	int					i, page;

	for ( i = 0; i + 2 < nd->bodyCount; i++ ) {
		if ( Tok_Is( nd->body + i, "modelPage" ) && Tok_Is( nd->body + i + 1, modelNodes[b->screen].id ) ) {
			page = Model_FindPage( b->screen, modelTokens[nd->body + i + 2].string );
			return (qboolean)( page >= 0 && modelReplaces[page] );
		}
	}
	return qfalse;
}

// whether a control is a BACK with nothing of its own to do in a screen that goes back: Escape's twin
static qboolean Node_IsBackTwin( modelBuild_t *b, int node ) {
	const char *role = Node_BodyRole( node );

	return (qboolean)( role && !Q_stricmp( role, "back" ) && !Node_BodyWord( node, "do" ) );
}

// the buttons of actions or nav, across or down their region; a button the theme has join the screen's
// tabs (join tabs) is one more of them, in the next place of their row, and one with a rect of its own
// is there (in its region, or region <name>'s). A nav's entry for the screen it is on is selected:
// styled button:selected, and a click does nothing. Where a page's own tabs take the place of the
// screen's, the row follows that page as JK2's top row over its Controls screen: while it shows, the
// entry that shows it is the selected one and the screen's entry a plain one, the way back to its tabs
// (each is two items, named <id> and <id>_selected, one shown with the screen's tabs, one with the page).
// The look may reorder them: order <n> (0 unless it says; the same order keeps the model's)
static void Build_Buttons( modelBuild_t *b, int node, const char *region ) {
	int			c, count = 0, strip = 0, i, j, matches[STYLE_MAX_MATCHES], n;
	int			nodes[MODEL_MAX_STRIP], at[MODEL_MAX_STRIP];
	float		sizes[MODEL_MAX_STRIP], wants[MODEL_MAX_STRIP], order[MODEL_MAX_STRIP];
	int			pinned[MODEL_MAX_STRIP], pins[MODEL_MAX_STRIP];
	qboolean	selected[MODEL_MAX_STRIP], above[MODEL_MAX_STRIP], joined[MODEL_MAX_STRIP], across, twin;
	qboolean	isNav = (qboolean)!Q_stricmp( modelNodes[node].type, "nav" );
	rectDef_t	rects[MODEL_MAX_STRIP], own[MODEL_MAX_STRIP];
	const char	*screenId = modelNodes[b->screen].id;

	Build_Push( b, region, NULL, NULL, NULL );
	n = Build_Match( b, matches );
	across = (qboolean)Q_stricmp( Style_Word( matches, n, "direction", !Q_stricmp( region, "nav" ) ? "down" : "across" ), "down" );
	for ( c = modelNodes[node].child; c >= 0 && count < MODEL_MAX_STRIP; c = modelNodes[c].next ) {
		if ( !Model_Kind( modelNodes[c].type ) || !Node_InContext( c ) ) {
			continue;
		}
		selected[count] = (qboolean)( isNav && Node_OpensScreen( c, screenId ) );
		above[count] = qfalse;
		if ( isNav && !selected[count] ) {
			int s = b->screen, hops;
			for ( hops = 0; hops < 8 && Node_String( s, "back" ); hops++ ) {
				const char *up = Node_String( s, "back" );
				if ( Node_OpensScreen( c, up ) ) {
					selected[count] = above[count] = qtrue;
					break;
				}
				if ( ( s = Model_FindScreen( up ) ) < 0 ) {
					break;
				}
			}
		}
		if ( Node_IsBackTwin( b, c ) ) {
			Build_Push( b, modelNodes[c].type, Node_BodyRole( c ), "twin", modelNodes[c].id );
			n = Build_Match( b, matches );
			b->depth--;
			if ( Style_Float( matches, n, "omit", 0 ) > 0 ) {
				continue;							// Escape does it
			}
		}
		Build_Push( b, modelNodes[c].type, Node_BodyRole( c ), selected[count] ? "selected" : NULL, modelNodes[c].id );
		n = Build_Match( b, matches );
		b->depth--;
		nodes[count] = c;
		joined[count] = qfalse;
		order[count] = Style_Float( matches, n, "order", 0 );
		if ( b->joinSet && !Q_stricmp( Style_Word( matches, n, "join", "none" ), "tabs" ) ) {
			joined[count] = qtrue;
			own[count] = b->joinAt;
			b->joinAt.x += b->joinStepX;
			b->joinAt.y += b->joinStepY;
			at[count++] = -1;
			continue;
		}
		if ( Build_Placed( b, matches, n, &own[count] ) ) {
			at[count++] = -1;
			continue;
		}
		if ( Node_BodyWord( c, "shares" ) ) {
			at[count++] = -2;					// another's place in this strip (below), or after it
			continue;
		}
		wants[count] = Style_Float( matches, n, across ? "width" : "height", 0 );
		pins[count] = Style_Pinned( matches, n );
		at[count++] = 0;
	}
	b->depth--;
	// in the look's order (stable), then their places in the strip
	for ( i = 1; i < count; i++ ) {
		for ( j = i; j > 0 && order[j - 1] > order[j]; j-- ) {
			int			ti;
			float		tf;
			qboolean	tb;
			rectDef_t	tr;
#define BUTTONS_SWAP( arr, tmp ) tmp = arr[j]; arr[j] = arr[j - 1]; arr[j - 1] = tmp
			BUTTONS_SWAP( nodes, ti );
			BUTTONS_SWAP( at, ti );
			BUTTONS_SWAP( pins, ti );
			BUTTONS_SWAP( order, tf );
			BUTTONS_SWAP( wants, tf );
			BUTTONS_SWAP( selected, tb );
			BUTTONS_SWAP( above, tb );
			BUTTONS_SWAP( joined, tb );
			BUTTONS_SWAP( own, tr );
#undef BUTTONS_SWAP
		}
	}
	for ( i = 0; i < count; i++ ) {
		if ( at[i] >= 0 ) {
			sizes[strip] = wants[i];
			pinned[strip] = pins[i];
			at[i] = strip++;
		}
	}
	Build_Strip( b, region, strip, sizes, pinned, rects );
	// a button that shares another's place (one of them shows at a time) takes no room of its own
	for ( i = 0; i < count; i++ ) {
		const char *other = at[i] == -2 ? Node_BodyWord( nodes[i], "shares" ) : NULL;

		for ( j = 0; other && j < count; j++ ) {
			if ( at[j] != -2 && !Q_stricmp( modelNodes[nodes[j]].id, other ) ) {
				own[i] = at[j] >= 0 ? rects[at[j]] : own[j];
				break;
			}
		}
		if ( at[i] == -2 ) {
			if ( !other || j >= count ) {
				Com_Printf( S_COLOR_YELLOW "the menu model: %s shares the place of %s, which is not in its strip\n",
					modelNodes[nodes[i]].id, Node_BodyWord( nodes[i], "shares" ) );
				own[i] = b->area;
			}
			at[i] = -1;
		}
	}
	Build_Push( b, region, NULL, NULL, NULL );
	for ( i = 0; i < count; i++ ) {
		const char	*group = b->group;
		itemDef_t	*item;

		if ( joined[i] ) {
			b->group = b->chrome;					// one more of the tabs: away with them
		}
		twin = (qboolean)( b->chrome && !Q_stricmp( region, "nav" ) && ( selected[i] || Node_ShowsReplacing( b, nodes[i] ) ) );
		b->place = i + 1;
		if ( twin ) {
			b->group = b->chrome;					// this look with the screen's tabs
		}
		item = Build_Control( b, nodes[i], modelNodes[nodes[i]].type, selected[i] ? "selected" : NULL,
			at[i] >= 0 ? &rects[at[i]] : &own[i] );
		b->group = group;
		if ( item && selected[i] && !above[i] ) {
			item->action = NULL;
			if ( twin ) {
				item->window.name = String_Alloc( va( "%s_selected", modelNodes[nodes[i]].id ) );
			}
		}
		if ( twin ) {								// the other look, with the page in the tabs' place
			b->group = b->chromeOff;
			item = Build_Control( b, nodes[i], modelNodes[nodes[i]].type, selected[i] ? NULL : "selected",
				at[i] >= 0 ? &rects[at[i]] : &own[i] );
			b->group = group;
			if ( item && !selected[i] ) {
				item->action = NULL;
				item->window.name = String_Alloc( va( "%s_selected", modelNodes[nodes[i]].id ) );
			}
		}
	}
	b->depth--;
}

static float Build_Node( modelBuild_t *b, int c, float y );

// the children of a node, down the region from y; the y after them
static float Build_Flow( modelBuild_t *b, int parent, float y ) {
	int c, place = 0;

	for ( c = modelNodes[parent].child; c >= 0; c = modelNodes[c].next ) {
		b->place = place + 1;
		b->placed = qfalse;
		y = Build_Node( b, c, y );
		if ( b->placed && Model_Kind( modelNodes[c].type ) ) {
			place++;
		}
	}
	return y;
}

// one node of a page at y, down the region; the y after it
static float Build_Node( modelBuild_t *b, int c, float y ) {
	const modelNode_t	*nd = &modelNodes[c];
	const modelField_t	*when = Node_Field( c, "when" );
	int					matches[STYLE_MAX_MATCHES], n;
	rectDef_t			r;

	if ( !Node_InContext( c ) || !Q_stricmp( nd->type, "tabs" ) || !Q_stricmp( nd->type, "page" )
		|| !Q_stricmp( nd->type, "actions" ) || !Q_stricmp( nd->type, "nav" ) ) {
		return y;								// elsewhere, or laid out in its own region
	}
	r.x = b->area.x + b->padding;
	r.w = b->area.w - 2 * b->padding;
	r.y = y;

	if ( !Q_stricmp( nd->type, "section" ) ) {
		const char	*saveCvar = b->whenCvar, *saveValues = b->whenValues;
		rectDef_t	placed, saveArea = b->area;
		float		savePadding = b->padding, start = y;
		qboolean	own;

		if ( when && when->count >= 2 ) {
			UI_FeedTokens( &modelTokens[when->first + 1], when->count - 1 );
			b->whenCvar = modelTokens[when->first].string;
			PC_Script_Parse( MODEL_FEED_HANDLE, &b->whenValues );
		}
		Build_Push( b, "section", Node_String( c, "role" ), NULL, nd->id );
		n = Build_Match( b, matches );
		Build_Decor( b, matches, n );
		// where the theme puts it (a rect, in its region or region <name>'s): laid out there, the flow goes on
		own = Build_Placed( b, matches, n, &placed );
		if ( own ) {
			b->area = placed;
			b->padding = 0;
			r.x = placed.x;
			r.w = placed.w;
			r.y = y = placed.y;
		}
		if ( Node_Field( c, "label" ) ) {
			Build_Push( b, "text", "heading", NULL, NULL );
			n = Build_Match( b, matches );
			b->depth--;
			if ( Style_Float( matches, n, "omit", 0 ) <= 0 ) {		// omit 1: this look has no heading there
				r.h = Style_Float( matches, n, "height", b->rowHeight );
				Build_Text( b, "heading", Node_Field( c, "label" ), &r );
				y += r.h + b->gap;
			}
		}
		y = Build_Flow( b, c, y );
		b->depth--;
		b->whenCvar = saveCvar;
		b->whenValues = saveValues;
		if ( own ) {
			b->area = saveArea;
			b->padding = savePadding;
			y = start;
		}
		return y;
	}
	if ( !Q_stricmp( nd->type, "about" ) ) {
		// the theme's own lines, from the strongest of its stylesheet's about rules: a heading, lines
		int i, j, m, km[STYLE_MAX_MATCHES];

		Build_Push( b, "about", NULL, NULL, nd->id );
		n = Build_Match( b, matches );
		for ( i = n - 1; i >= 0; i-- ) {
			const styleRule_t	*rule = &styleRules[matches[i]];
			qboolean			any = qfalse;

			for ( j = 0; j < rule->propCount; j++ ) {
				const modelField_t	*f = &modelFields[rule->firstProp + j];
				const char			*textRole;

				if ( !Q_stricmp( f->key, "heading" ) ) {
					textRole = "heading";
				} else if ( !Q_stricmp( f->key, "line" ) ) {
					textRole = NULL;
				} else {
					continue;
				}
				any = qtrue;
				Build_Push( b, "text", textRole, NULL, NULL );
				m = Build_Match( b, km );
				b->depth--;
				r.y = y;
				r.h = Style_Float( km, m, "height", b->rowHeight );
				Build_Text( b, textRole, f, &r );
				y += r.h + b->gap;
			}
			if ( any ) {
				break;
			}
		}
		b->depth--;
		return y;
	}
	if ( !Q_stricmp( nd->type, "columns" ) ) {
		// its children side by side (direction across: equal columns), or one after the other
		rectDef_t	save = b->area;
		float		savePadding = b->padding, bottom = y, w, gap;
		int			k, count = 0, i = 0;

		Build_Push( b, "columns", Node_String( c, "role" ), NULL, nd->id );
		n = Build_Match( b, matches );
		if ( Q_stricmp( Style_Word( matches, n, "direction", "down" ), "across" ) ) {
			y = Build_Flow( b, c, y );
			b->depth--;
			return y;
		}
		gap = Style_Float( matches, n, "gap", b->gap );
		for ( k = nd->child; k >= 0; k = modelNodes[k].next ) {
			count += Node_InContext( k ) ? 1 : 0;
		}
		if ( count ) {
			w = ( r.w - gap * ( count - 1 ) ) / count;
			b->padding = 0;
			for ( k = nd->child; k >= 0; k = modelNodes[k].next ) {
				float end;
				if ( !Node_InContext( k ) ) {
					continue;
				}
				b->area.x = r.x + i++ * ( w + gap );
				b->area.w = w;
				end = Build_Node( b, k, y );
				if ( end > bottom ) {
					bottom = end;
				}
			}
			b->area = save;
			b->padding = savePadding;
		}
		b->depth--;
		return bottom;
	}
	if ( !Q_stricmp( nd->type, "buttons" ) ) {
		// buttons side by side, by the row's align
		int			k, count = 0, strip = 0, i, m, km[STYLE_MAX_MATCHES];
		int			nodes[MODEL_MAX_STRIP], at[MODEL_MAX_STRIP];
		float		sizes[MODEL_MAX_STRIP], h = 0;
		int			pinned[MODEL_MAX_STRIP];
		rectDef_t	rects[MODEL_MAX_STRIP], shared;

		Build_Push( b, "buttons", Node_String( c, "role" ), NULL, nd->id );
		n = Build_Match( b, matches );
		for ( k = nd->child; k >= 0 && count < MODEL_MAX_STRIP; k = modelNodes[k].next ) {
			float kh;
			if ( !Model_Kind( modelNodes[k].type ) || !Node_InContext( k ) ) {
				continue;
			}
			if ( Node_BodyWord( k, "shares" ) ) {			// in another's place (Build_Shared)
				at[count] = -1;
				nodes[count++] = k;
				continue;
			}
			Build_Push( b, modelNodes[k].type, Node_BodyRole( k ), NULL, modelNodes[k].id );
			m = Build_Match( b, km );
			b->depth--;
			sizes[strip] = Style_Float( km, m, "width", 0 );
			pinned[strip] = Style_Pinned( km, m );
			kh = Style_Float( km, m, "height", 0 );
			if ( kh > h ) {
				h = kh;
			}
			at[count] = strip++;
			nodes[count++] = k;
		}
		if ( h <= 0 ) {
			h = b->rowHeight;
		}
		r.h = h;
		if ( Build_Placed( b, matches, n, &r ) ) {
			h = -b->gap;									// where the theme puts it: the flow goes on
		}
		Build_StripIn( &r, qtrue, Style_Word( matches, n, "align", "left" ), Style_Float( matches, n, "gap", b->gap ), 0,
			strip, sizes, pinned, rects );
		for ( i = 0; i < count; i++ ) {
			b->place = i + 1;
			if ( at[i] < 0 && !Build_Shared( b, nodes[i], &shared ) ) {
				continue;
			}
			Build_Control( b, nodes[i], modelNodes[nodes[i]].type, NULL, at[i] >= 0 ? &rects[at[i]] : &shared );
		}
		b->depth--;
		return y + h + b->gap;
	}
	if ( !Q_stricmp( nd->type, "rows" ) ) {
		// the settings list's rows of these pages: as many as fit show at once, the rest scroll
		itemDef_t		*item = Menu_CreateItem( b->menu );
		modelToken_t	feed[3];
		float			step = b->step > 0 ? b->step : b->rowHeight + b->gap;
		int				rows = (int)( ( b->area.y + b->area.h - b->padding - y + b->gap ) / step );
		int				places = EngineRows_Places( nd->id );

		if ( !item ) {
			return y;
		}
		if ( places > 0 && rows > places ) {
			rows = places;
		}
		if ( rows < 1 ) {
			rows = 1;
		}
		memset( feed, 0, sizeof( feed ) );
		feed[0].type = TT_STRING;
		feed[0].string = nd->id;
		feed[1].type = TT_NUMBER;
		feed[1].intvalue = rows;
		feed[1].floatvalue = (float)rows;
		feed[1].string = String_Alloc( va( "%i", rows ) );
		feed[2].type = TT_NUMBER;
		feed[2].intvalue = (int)step;
		feed[2].floatvalue = step;
		feed[2].string = String_Alloc( va( "%i", (int)step ) );
		Build_Push( b, "row", NULL, NULL, nd->id );
		n = Build_Match( b, matches );
		b->depth--;
		Style_Look( matches, n, item, NULL );
		item->action = Build_Sound( matches, n, item->action );
		UI_FeedTokens( feed, 3 );
		Item_ApplyKeyword( item, "engineRows", MODEL_FEED_HANDLE );
		r.h = b->rowHeight;
		Build_Place( b, item, &r );
		return y + rows * step;
	}
	if ( !Q_stricmp( nd->type, "setting" ) ) {
		itemDef_t		*item = Menu_CreateItem( b->menu );
		modelToken_t	feed;

		if ( !item ) {
			return y;
		}
		Build_Push( b, "row", NULL, NULL, nd->id );
		n = Build_Match( b, matches );
		b->depth--;
		memset( &feed, 0, sizeof( feed ) );
		feed.type = TT_STRING;
		feed.string = nd->id;
		UI_FeedTokens( &feed, 1 );
		Item_ApplyKeyword( item, "setting", MODEL_FEED_HANDLE );
		Style_Look( matches, n, item, NULL );
		item->action = Build_Sound( matches, n, item->action );
		r.h = Style_Float( matches, n, "height", b->rowHeight );
		Build_Place( b, item, &r );
		Item_InitControls( item );
		return y + r.h + b->gap;
	}
	if ( Model_Kind( nd->type ) ) {
		const char *state = Node_IsTwin( b, c ) ? "twin" : NULL;

		if ( !b->hints && !Q_stricmp( nd->type, "text" ) && Node_BodyRole( c ) && !Q_stricmp( Node_BodyRole( c ), "help" ) ) {
			return y;								// a help line, in a look that shows no help here
		}

		Build_Push( b, nd->type, Node_BodyRole( c ), state, nd->id );
		n = Build_Match( b, matches );
		b->depth--;
		if ( Style_Float( matches, n, "omit", 0 ) > 0 ) {
			return y;								// the screen's nav has it, or this look leaves it out
		}
		b->placed = qtrue;
		if ( Build_Placed( b, matches, n, &r ) || Build_Shared( b, c, &r ) ) {
			Build_Control( b, c, nd->type, state, &r );		// the theme's place, or another's: the flow goes on
			return y;
		}
		r.h = Style_Float( matches, n, "height", b->rowHeight );
		if ( r.h <= 0 ) {
			r.h = b->rowHeight;
		}
		if ( Style_Float( matches, n, "width", 0 ) > 0 ) {
			r.w = Style_Float( matches, n, "width", 0 );
			if ( Style_Pinned( matches, n ) == PIN_END ) {	// against the region's far edge
				r.x = b->area.x + b->area.w - b->padding - r.w;
			}
		}
		Build_Control( b, c, nd->type, state, &r );
		return y + r.h + b->gap;
	}
	Com_Printf( S_COLOR_YELLOW "the menu model: %s %s is not laid out here\n", nd->type, nd->id );
	return y;
}

// a field of the model's own making (a tab made for a section): its values, tokens already stored
static void Node_AddField( int node, const char *key, int first, int count ) {
	modelField_t *f;

	if ( modelFieldCount >= MODEL_MAX_FIELDS ) {
		Model_Full( "fields" );
		return;
	}
	f = &modelFields[modelFieldCount++];
	f->key = String_Alloc( key );
	f->node = node;
	f->first = first;
	f->count = count;
}

// a word as a stored token: its index, or -1
static int Model_StoreWord( const char *word ) {
	pc_token_t t;

	memset( &t, 0, sizeof( t ) );
	t.type = TT_NAME;
	Q_strncpyz( t.string, word, sizeof( t.string ) );
	return Model_Store( &t );
}

// columns shown one section at a time: the block becomes the page's own row of tabs (role sections),
// a tab for each section, labelled as it is, and each section a page of the page (its label the tab's,
// not a heading). A block with anything but sections stays as it is.
static void Columns_ToTabs( int page, int columns ) {
	int sections[MODEL_MAX_STRIP], count = 0, c, i, *link, role;

	for ( c = modelNodes[columns].child; c >= 0; c = modelNodes[c].next ) {
		if ( Q_stricmp( modelNodes[c].type, "section" ) || count >= MODEL_MAX_STRIP ) {
			return;
		}
		sections[count++] = c;
	}
	if ( !count || ( role = Model_StoreWord( "sections" ) ) < 0 ) {
		return;
	}
	modelNodes[columns].type = String_Alloc( "tabs" );
	modelNodes[columns].child = -1;
	Node_AddField( columns, "role", role, 1 );
	for ( i = 0; i < count; i++ ) {
		const modelField_t	*label;
		int					tab, shows;

		c = sections[i];
		modelNodes[c].type = String_Alloc( "page" );
		modelNodes[c].parent = page;
		modelNodes[c].next = -1;
		for ( link = &modelNodes[page].child; *link >= 0; link = &modelNodes[*link].next ) {
		}
		*link = c;
		tab = Node_Add( "tab", String_Alloc( va( "%s_tab", modelNodes[c].id ) ), columns );
		shows = Model_StoreWord( modelNodes[c].id );
		if ( tab < 0 || shows < 0 ) {
			return;
		}
		label = Node_Field( c, "label" );
		if ( label ) {
			Node_AddField( tab, "label", label->first, label->count );
		}
		Node_AddField( tab, "shows", shows, 1 );
	}
}

// before a screen is laid out, for each of its pages any depth (path: the screen, its body): a columns
// block the theme shows one section at a time (columns { direction tabs }) made its tabs, and whether
// the page's own tabs replace the screen's (subtabs { replace tabs }; a section's row of tabs never)
static void Model_PageTabs( modelBuild_t *b, int page ) {
	int c, next, tabs, matches[STYLE_MAX_MATCHES], n;

	Build_Push( b, "page", Node_String( page, "role" ), NULL, modelNodes[page].id );
	for ( c = modelNodes[page].child; c >= 0; c = next ) {
		next = modelNodes[c].next;
		if ( !Node_InContext( c ) ) {
			continue;
		}
		if ( !Q_stricmp( modelNodes[c].type, "page" ) ) {
			Model_PageTabs( b, c );
		} else if ( !Q_stricmp( modelNodes[c].type, "columns" ) && Node_Child( page, "tabs" ) < 0 ) {
			Build_Push( b, "columns", Node_String( c, "role" ), NULL, modelNodes[c].id );
			n = Build_Match( b, matches );
			b->depth--;
			if ( !Q_stricmp( Style_Word( matches, n, "direction", "down" ), "tabs" ) ) {
				Columns_ToTabs( page, c );
				next = modelNodes[c].next;		// the sections, now pages of the page, after it
			}
		}
	}
	tabs = Node_Child( page, "tabs" );
	modelReplaces[page] = qfalse;
	if ( tabs >= 0 && Q_stricmp( Node_String( tabs, "role" ) ? Node_String( tabs, "role" ) : "", "sections" ) ) {
		Build_Push( b, "subtabs", NULL, NULL, NULL );
		n = Build_Match( b, matches );
		b->depth--;
		modelReplaces[page] = (qboolean)!Q_stricmp( Style_Word( matches, n, "replace", "none" ), "tabs" );
		if ( modelReplaces[page] ) {
			b->chrome = String_Alloc( va( "mt_%s", modelNodes[b->screen].id ) );
			b->chromeOff = String_Alloc( va( "mx_%s", modelNodes[b->screen].id ) );
		}
	}
	b->depth--;
}

// a page from y down the body: its group, its own row of tabs (subtabs, over its own pages; replace
// tabs: in the screen's tabs' place, with the page's own title, the screen's and what joins its tabs
// hidden while it shows), its controls, then its pages
static void Build_Page( modelBuild_t *b, int page, float y ) {
	const char	*screenId = modelNodes[b->screen].id;
	const char	*saveGroup = b->group;
	int			tabs = Node_Child( page, "tabs" ), c;
	rectDef_t	body = b->area;
	float		gap = b->gap, rowHeight = b->rowHeight, step = b->step, padding = b->padding;

	Build_Push( b, "page", Node_String( page, "role" ), Node_Child( page, "image" ) >= 0 ? "pictured" : NULL, modelNodes[page].id );
	b->group = String_Alloc( va( "mp_%s_%s", screenId, modelNodes[page].id ) );
	if ( tabs >= 0 ) {
		char		hide[1024];
		rectDef_t	fallback;

		hide[0] = 0;
		Pages_Hide( page, screenId, hide, sizeof( hide ) );
		fallback.x = body.x + padding;
		fallback.y = y;
		fallback.w = body.w - 2 * padding;
		fallback.h = rowHeight;
		b->regionState = modelReplaces[page] ? "replace" : NULL;
		Build_Area( b, "subtabs", &fallback );
		Build_Region( b, "subtabs", &b->area );
		Build_Tabs( b, tabs, "subtabs", String_Alloc( hide ) );
		if ( !modelReplaces[page] ) {
			int		m, sm[STYLE_MAX_MATCHES];
			float	after;
			Build_Push( b, "subtabs", NULL, NULL, NULL );
			m = Build_Match( b, sm );
			b->depth--;
			after = Style_Float( sm, m, "after", gap );
			if ( b->area.y + b->area.h + after > y ) {
				y = b->area.y + b->area.h + after;
			}
		} else if ( Node_Field( page, "title" ) ) {
			itemDef_t *title;

			// in the screen's place: the page's own title in the header, shown with the page
			fallback = body;
			fallback.h = 40;
			Build_Area( b, "header", &fallback );
			Build_Push( b, "header", NULL, NULL, NULL );
			title = Build_Text( b, "title", Node_Field( page, "title" ), &b->area );
			if ( title ) {
				title->window.name = String_Alloc( va( "%s_title", modelNodes[page].id ) );
			}
			b->depth--;
		}
		b->regionState = NULL;
		b->area = body;
		b->gap = gap;
		b->rowHeight = rowHeight;
		b->step = step;
		b->padding = padding;
	}
	// its own controls, in from the body's edge by the theme's indent
	{
		int		m, pm[STYLE_MAX_MATCHES];
		float	indent;
		m = Build_Match( b, pm );
		indent = Style_Float( pm, m, "indent", 0 );
		b->area.x += indent;
		b->area.w -= indent;
		Build_Flow( b, page, y );
		b->area = body;
	}
	for ( c = modelNodes[page].child; c >= 0; c = modelNodes[c].next ) {
		if ( !Q_stricmp( modelNodes[c].type, "page" ) && Node_InContext( c ) ) {
			Build_Page( b, c, y );
		}
	}
	b->group = saveGroup;
	b->depth--;
}

// a screen's states: ingame, tabbed (it has tabs), alone (a dialog that is a screen of its own)
static const char *Screen_States( int screen ) {
	char states[64];

	states[0] = 0;
	if ( uiInfo.inGameLoad ) {
		Q_strcat( states, sizeof( states ), " ingame" );
	}
	if ( Node_Child( screen, "tabs" ) >= 0 ) {
		Q_strcat( states, sizeof( states ), " tabbed" );
	}
	if ( Node_Field( screen, "alone" ) ) {
		Q_strcat( states, sizeof( states ), " alone" );
	}
	if ( Node_Child( screen, "list" ) >= 0 ) {
		Q_strcat( states, sizeof( states ), " listed" );
	}
	if ( !modelThemed ) {
		Q_strcat( states, sizeof( states ), " default" );	// built in the default look: its own layouts reach no theme
	}
	return states[0] ? String_Alloc( states + 1 ) : NULL;
}

// the screen of the model with this id (for this place), or -1
static int Model_FindScreen( const char *id ) {
	int c;

	for ( c = 0; id && c < modelNodeCount; c++ ) {
		if ( modelNodes[c].parent < 0 && !Q_stricmp( modelNodes[c].type, "screen" ) && !Q_stricmp( modelNodes[c].id, id )
			&& Node_InContext( c ) ) {
			return c;
		}
	}
	return -1;
}

// a nav of the model's top level with this id, or -1
static int Model_FindNav( const char *id ) {
	int c;

	for ( c = 0; id && c < modelNodeCount; c++ ) {
		if ( modelNodes[c].parent < 0 && !Q_stricmp( modelNodes[c].type, "nav" ) && !Q_stricmp( modelNodes[c].id, id ) ) {
			return c;
		}
	}
	return -1;
}

// whether this theme passes a screen by (pass 1: opening it opens its first destination)
static qboolean Screen_Passes( int screen ) {
	static modelBuild_t	t;
	int					matches[STYLE_MAX_MATCHES], n;
	const char			*role = Node_String( screen, "role" );

	memset( &t, 0, sizeof( t ) );
	Build_Push( &t, "screen", role ? role : "page", Screen_States( screen ), modelNodes[screen].id );
	n = Build_Match( &t, matches );
	return (qboolean)( Style_Float( matches, n, "pass", 0 ) > 0 );
}

// a screen's first destination: the first control of its own that does something, else the first entry of a
// nav it uses in a region of that nav's own (not the shared top row); what that does, or NULL
static const char *Screen_FirstDestination( int screen ) {
	int c, i, nav;

	for ( c = modelNodes[screen].child; c >= 0; c = modelNodes[c].next ) {
		if ( Model_Kind( modelNodes[c].type ) && Node_InContext( c ) && Node_BodyWord( c, "do" ) ) {
			return Node_Script_Do( c );
		}
	}
	for ( i = modelNodes[screen].firstField; i < modelFieldCount; i++ ) {
		if ( modelFields[i].node != screen || Q_stricmp( modelFields[i].key, "uses" ) ) {
			continue;
		}
		nav = Model_FindNav( Field_String( &modelFields[i] ) );
		if ( nav < 0 || !Node_String( nav, "region" ) || !Q_stricmp( Node_String( nav, "region" ), "nav" ) ) {
			continue;
		}
		for ( c = modelNodes[nav].child; c >= 0; c = modelNodes[c].next ) {
			if ( Model_Kind( modelNodes[c].type ) && Node_InContext( c ) && Node_BodyWord( c, "do" ) ) {
				return Node_Script_Do( c );
			}
		}
	}
	return NULL;
}

// what Escape does on a screen: its onEsc, else going back (back <screen>), else closing it
static const char *Screen_EscScript( int screen ) {
	const char *esc = Node_PlaceScript( screen, "onEsc" );

	if ( esc ) {
		return esc;
	}
	if ( Node_String( screen, "back" ) ) {
		return Model_BackScript( screen );
	}
	return String_Alloc( va( "close %s ; ", modelNodes[screen].id ) );
}

// going back from a screen (back <screen>): to that screen, or where it goes back to when this theme passes it
static const char *Model_BackScript( int screen ) {
	const char	*up = Node_String( screen, "back" );
	int			target = Model_FindScreen( up ), hops;

	for ( hops = 0; target >= 0 && hops < 8 && Screen_Passes( target ); hops++ ) {
		if ( !Node_String( target, "back" ) ) {
			return Screen_EscScript( target );
		}
		up = Node_String( target, "back" );
		target = Model_FindScreen( up );
	}
	return up ? String_Alloc( va( "close all ; open %s ; ", up ) ) : NULL;
}

static void Model_BuildScreen( int screen ) {
	static modelBuild_t	b;
	static char			hideAll[1024], script[4096];
	int					matches[STYLE_MAX_MATCHES], n, c, i;
	qboolean			passes, hints;
	const char			*role = Node_String( screen, "role" );
	const char			*id = modelNodes[screen].id;
	const char			*firstScript = NULL, *music;
	rectDef_t			full, fallback;
	menuDef_t			*menu;
	itemDef_t			*title;

	menu = Menu_Create();
	if ( !menu ) {
		return;
	}
	memset( &b, 0, sizeof( b ) );
	b.menu = menu;
	b.screen = screen;
	b.nav = -1;
	menu->window.name = id;
	menu->modelDefaultLook = (qboolean)!modelThemed;
	Build_Push( &b, "screen", role ? role : "page", Screen_States( screen ), id );
	n = Build_Match( &b, matches );
	passes = (qboolean)( Style_Float( matches, n, "pass", 0 ) > 0 );
	hints = (qboolean)( Style_Float( matches, n, "hints", 1 ) > 0 );
	b.hints = hints;
	if ( !Style_Rect( matches, n, &menu->window.rect ) ) {
		menu->window.rect.x = menu->window.rect.y = 0;
		menu->window.rect.w = 640;
		menu->window.rect.h = 480;
	}
	Style_Look( matches, n, NULL, menu );
	music = Style_Word( matches, n, "music", NULL );
	full.x = full.y = 0;
	full.w = menu->window.rect.w;
	full.h = menu->window.rect.h;
	Build_Decor( &b, matches, n );

	// the pages' own tabs: sections shown one at a time, tabs in the screen's place
	Build_Push( &b, "body", NULL, NULL, NULL );
	for ( c = modelNodes[screen].child; c >= 0; c = modelNodes[c].next ) {
		if ( !Q_stricmp( modelNodes[c].type, "page" ) && Node_InContext( c ) ) {
			Model_PageTabs( &b, c );
		}
	}
	b.depth--;

	// every page's group, any depth, for the tabs' scripts
	hideAll[0] = 0;
	Pages_Hide( screen, id, hideAll, sizeof( hideAll ) );

	// header: the title
	fallback = full;
	fallback.h = 40;
	if ( Build_Area( &b, "header", &fallback ) ) {
		Build_Region( &b, "header", &b.area );
		Build_Push( &b, "header", NULL, NULL, NULL );
		b.group = b.chrome;
		title = Build_Text( &b, "title", Node_Field( screen, "title" ), &b.area );
		if ( title ) {
			title->window.name = "title";
		}
		b.group = NULL;
		b.depth--;
	}
	// help: the menu's help panel
	if ( Build_Area( &b, "help", NULL ) ) {
		Build_Region( &b, "help", &b.area );
		menu->descX = (int)( menu->window.rect.x + b.area.x + b.padding );
		menu->descY = (int)( menu->window.rect.y + b.area.y + b.padding );
		menu->descWidth = (int)( b.area.w - 2 * b.padding );
	}
	// body: its plate, once for all the pages
	fallback = full;
	fallback.y = 64;
	fallback.h = full.h - 104;
	Build_Area( &b, "body", &fallback );
	Build_Region( &b, "body", &b.area );
	for ( c = modelNodes[screen].child; c >= 0; c = modelNodes[c].next ) {
		const char *type = modelNodes[c].type;

		if ( !Node_InContext( c ) ) {
			continue;
		}
		if ( !Q_stricmp( type, "tabs" ) ) {
			fallback = full;
			fallback.y = 40;
			fallback.h = 20;
			Build_Area( &b, "tabs", &fallback );
			b.group = b.chrome;
			Build_Region( &b, "tabs", &b.area );
			firstScript = Build_Tabs( &b, c, "tabs", String_Alloc( hideAll ) );
			b.group = NULL;
		} else if ( !Q_stricmp( type, "actions" ) || !Q_stricmp( type, "nav" ) ) {
			fallback = full;
			fallback.y = full.h - 36;
			fallback.h = 30;
			Build_Area( &b, type, &fallback );
			Build_Region( &b, type, &b.area );
			Build_Buttons( &b, c, type );
		} else if ( !Q_stricmp( type, "page" ) ) {
			fallback = full;
			fallback.y = 64;
			fallback.h = full.h - 104;
			Build_Area( &b, "body", &fallback );
			Build_Push( &b, "body", NULL, NULL, NULL );
			Build_Page( &b, c, b.area.y + b.padding );
			b.depth--;
		}
	}
	// the navs it shares with other screens (uses <id>, one each: a nav of the model's top level); the top row in
	// region nav (whose twins a theme may leave out), another in the region it names, where the theme has one
	for ( i = modelNodes[screen].firstField; i < modelFieldCount; i++ ) {
		const char	*uses, *region;

		if ( modelFields[i].node != screen || Q_stricmp( modelFields[i].key, "uses" ) ) {
			continue;
		}
		uses = Field_String( &modelFields[i] );
		c = Model_FindNav( uses );
		if ( c < 0 ) {
			Com_Printf( S_COLOR_YELLOW "the menu model: screen %s uses %s, which is no nav\n", id, uses );
			continue;
		}
		if ( !Node_InContext( c ) ) {
			continue;
		}
		region = Node_String( c, "region" ) ? Node_String( c, "region" ) : "nav";
		if ( !Q_stricmp( region, "nav" ) ) {
			fallback = full;
			fallback.y = full.h - 36;
			fallback.h = 30;
			Build_Area( &b, "nav", &fallback );
			Build_Region( &b, "nav", &b.area );
			Build_Buttons( &b, c, "nav" );
			b.nav = c;
		} else if ( Build_Area( &b, region, NULL ) ) {
			Build_Region( &b, region, &b.area );
			Build_Buttons( &b, c, region );
		}
	}
	// controls and sections straight in the screen: its body
	fallback = full;
	fallback.y = 64;
	fallback.h = full.h - 104;
	Build_Area( &b, "body", &fallback );
	Build_Push( &b, "body", NULL, NULL, NULL );
	Build_Flow( &b, screen, b.area.y + b.padding );
	b.depth--;

	// opening: the first tab's page, then the screen's own script
	script[0] = 0;
	Script_Add( script, sizeof( script ), va( "setcvar ui_model_page %s", id ) );
	if ( music && Q_stricmp( music, "none" ) ) {				// the theme's music for it
		Script_Add( script, sizeof( script ), va( "exec \"music %s\"", music ) );
	}
	Script_Add( script, sizeof( script ), firstScript );
	Script_Add( script, sizeof( script ), Node_PlaceScript( screen, "onOpen" ) );
	menu->onOpen = String_Alloc( script );
	if ( passes && Screen_FirstDestination( screen ) ) {
		menu->onOpen = Screen_FirstDestination( screen );	// the theme shows its destinations elsewhere
	}
	menu->onClose = Node_PlaceScript( screen, "onClose" );
	menu->onESC = Screen_EscScript( screen );
	if ( !hints ) {											// the theme has no place for help here
		for ( c = 0; c < menu->itemCount; c++ ) {
			menu->items[c]->descText = NULL;
			menu->items[c]->descTextLong = NULL;
		}
	}
	if ( role && ( !Q_stricmp( role, "popup" ) || !Q_stricmp( role, "dialog" ) || !Q_stricmp( role, "prompt" )
		|| !Q_stricmp( role, "panel" ) ) && !Node_Field( screen, "alone" ) ) {
		menu->window.flags |= WINDOW_POPUP;
	}
	Menu_PostParse( menu );
}

/*
===============
Model_ShowPage

uiScript modelPage <screen> <page>: shows that page of an open screen as its tab would (a page of a
page: its page first). A screen that is not open opens first, in place of the menus that are.
===============
*/
static void Model_RunTabOf( menuDef_t *menu, int page ) {
	int tabs = Node_Child( modelNodes[page].parent, "tabs" ), c;

	if ( tabs < 0 ) {
		return;
	}
	for ( c = modelNodes[tabs].child; c >= 0; c = modelNodes[c].next ) {
		const char *shows = Node_String( c, "shows" );
		if ( !Q_stricmp( modelNodes[c].type, "tab" ) && Node_InContext( c ) && shows && !Q_stricmp( shows, modelNodes[page].id ) ) {
			itemDef_t *item = Menu_FindItemByName( menu, modelNodes[c].id );
			if ( item && item->action ) {
				Item_RunScript( item, item->action );
			}
			return;
		}
	}
}

// a screen's tab chosen again (UI_Load: the menus were read again, the screen opened on its first tab):
// as a click on it would, if it shows a page of the screen
void Model_RestoreTab( const char *screenId, const char *tabId ) {
	menuDef_t	*menu = Menus_FindByName( screenId );
	itemDef_t	*item;
	int			screen, tabs, c;

	if ( !menu || !tabId[0] ) {
		return;
	}
	for ( screen = 0; screen < modelNodeCount; screen++ ) {
		if ( modelNodes[screen].parent < 0 && !Q_stricmp( modelNodes[screen].id, screenId ) && Node_InContext( screen ) ) {
			break;
		}
	}
	if ( screen >= modelNodeCount || ( tabs = Node_Child( screen, "tabs" ) ) < 0 ) {
		return;
	}
	for ( c = modelNodes[tabs].child; c >= 0; c = modelNodes[c].next ) {
		if ( !Q_stricmp( modelNodes[c].type, "tab" ) && Node_InContext( c ) && Node_String( c, "shows" )
			&& !Q_stricmp( modelNodes[c].id, tabId ) ) {
			item = Menu_FindItemByName( menu, modelNodes[c].id );
			if ( item && item->action ) {
				Item_RunScript( item, item->action );
			}
			return;
		}
	}
}

void Model_ShowPage( const char *screenId, const char *pageId ) {
	menuDef_t	*menu = Menus_FindByName( screenId );
	int			screen, page;

	if ( !menu ) {
		return;
	}
	for ( screen = 0; screen < modelNodeCount; screen++ ) {
		if ( modelNodes[screen].parent < 0 && !Q_stricmp( modelNodes[screen].id, screenId ) && Node_InContext( screen ) ) {
			break;
		}
	}
	if ( screen >= modelNodeCount ) {
		return;
	}
	page = Model_FindPage( screen, pageId );
	if ( page < 0 ) {
		Com_Printf( S_COLOR_YELLOW "modelPage: %s has no page %s\n", screenId, pageId );
		return;
	}
	// a screen that is not open opens, in place of the others (the top row's CONTROLS on another screen)
	if ( !( menu->window.flags & WINDOW_VISIBLE ) ) {
		Menus_CloseAll();
		Menus_OpenByName( screenId );
	}
	if ( modelNodes[page].parent != screen ) {
		Model_RunTabOf( menu, modelNodes[page].parent );
	}
	Model_RunTabOf( menu, page );
}

// the theme's fonts and cursor (assets { font "ergoec" 18 ; cursor "cursor" ; ... }, the keywords of a
// menu file's assetGlobalDef): over every menu file's, as the theme is the look of every menu
static void Model_Assets( void ) {
	static modelToken_t	feed[32];
	styleNode_t			path;
	int					matches[STYLE_MAX_MATCHES], n, i, j, k, count;

	memset( &path, 0, sizeof( path ) );
	path.type = "assets";
	n = Style_Match( &path, 1, matches );
	for ( i = 0; i < n; i++ ) {								// the weakest first: the strongest has the last word
		const styleRule_t *r = &styleRules[matches[i]];
		for ( j = 0; j < r->propCount; j++ ) {
			const modelField_t *f = &modelFields[r->firstProp + j];
			if ( f->count + 3 > (int)ARRAY_LEN( feed ) ) {
				continue;
			}
			memset( feed, 0, sizeof( feed ) );
			count = 0;
			feed[count].type = TT_PUNCTUATION;
			feed[count++].string = "{";
			feed[count].type = TT_NAME;
			feed[count++].string = f->key;
			for ( k = 0; k < f->count; k++ ) {
				feed[count++] = modelTokens[f->first + k];
			}
			feed[count].type = TT_PUNCTUATION;
			feed[count++].string = "}";
			UI_FeedTokens( feed, count );
			if ( !Asset_Parse( MODEL_FEED_HANDLE ) ) {
				Com_Printf( S_COLOR_YELLOW "the menu theme: assets %s is not understood\n", f->key );
			}
		}
	}
}

// a theme's dialogStyle { <menu look keywords> decor { <a part: item keywords with dialogPart> } ... }: the
// menu dialogStyle, how the engine's own pop-ups (role panel) look in the theme (ui_shared.c,
// Menus_ApplyDialogStyle). The strongest rule with decor gives the parts.
static void Model_DialogStyle( void ) {
	styleNode_t		path;
	int				matches[STYLE_MAX_MATCHES], n, i, j, parts = -1;
	menuDef_t		*menu;

	if ( !modelThemed ) {
		return;
	}
	memset( &path, 0, sizeof( path ) );
	path.type = "dialogStyle";
	n = Style_Match( &path, 1, matches );
	for ( i = n - 1; i >= 0 && parts < 0; i-- ) {
		if ( Style_RuleHas( &styleRules[matches[i]], "decor" ) ) {
			parts = matches[i];
		}
	}
	if ( parts < 0 || !( menu = Menu_Create() ) ) {
		return;
	}
	menu->window.name = "dialogStyle";
	menu->window.rect.w = 640;
	menu->window.rect.h = 480;
	menu->fullScreen = qfalse;
	Style_Look( matches, n, NULL, menu );
	for ( j = 0; j < styleRules[parts].propCount; j++ ) {
		const modelField_t	*f = &modelFields[styleRules[parts].firstProp + j];
		itemDef_t			*item;

		if ( Q_stricmp( f->key, "decor" ) || !( item = Menu_CreateItem( menu ) ) ) {
			continue;
		}
		Model_Keywords( item, f->first, f->count );
	}
	Menu_PostParse( menu );
}

static int Model_CompareNames( const void *a, const void *b ) {
	return Q_stricmp( *(const char **)a, *(const char **)b );
}

// whether a name is a theme's: ui/themes/<name>.style itself, not a part a stylesheet includes from a
// folder of its own (ui/themes/default/creator.style), which the file list names too
static qboolean Model_IsThemeName( const char *name ) {
	return (qboolean)( name[0] && !strchr( name, '/' ) && !strchr( name, '\\' ) );
}

// with ui_theme empty: the first installed theme other than default (by name), or none
static void Model_InstalledTheme( char *out, int size ) {
	static char	list[2048];
	char		*p = list;
	int			count = trap_FS_GetFileList( "ui/themes", ".style", list, sizeof( list ) ), i;

	out[0] = 0;
	for ( i = 0; i < count; i++, p += strlen( p ) + 1 ) {
		char name[64];
		COM_StripExtension( p, name, sizeof( name ) );
		if ( Model_IsThemeName( name ) && Q_stricmp( name, "default" ) && ( !out[0] || Q_stricmp( name, out ) < 0 ) ) {
			Q_strncpyz( out, name, size );
		}
	}
}

/*
===============
Model_Build

Reads the stylesheets and the model and builds the screens of this place (the main menu or in game).
Called by UI_LoadMenus before the menus give way to the later ones of the same name.
===============
*/
// whether ui_theme names another theme than the menus were built in (Setup's Menu Theme: read them again)
qboolean Model_ThemeChanged( void ) {
	char theme[64];

	trap_Cvar_VariableStringBuffer( "ui_theme", theme, sizeof( theme ) );
	return (qboolean)( Q_stricmp( theme[0] ? theme : "default", modelTheme ) != 0 );
}

void Model_Build( void ) {
	static char	list[4096];
	const char	*names[MODEL_MAX_FILES];
	char		theme[64];
	int			count, i, len, built = 0;
	char		*p;

	modelTokenCount = modelFieldCount = modelNodeCount = styleRuleCount = 0;
	modelFull = qfalse;

	count = trap_FS_GetFileList( "ui/jk2mv/model", ".txt", list, sizeof( list ) );
	if ( count <= 0 ) {
		return;
	}
	Style_Load( "ui/themes/default.style", 0 );
	modelThemed = qfalse;
	trap_Cvar_VariableStringBuffer( "ui_theme", theme, sizeof( theme ) );
	if ( theme[0] && !Model_IsThemeName( theme ) ) {
		theme[0] = 0;							// a part, not a theme (0.7.0 could save one): as if none was chosen
		trap_Cvar_Set( "ui_theme", "" );
	}
	if ( !theme[0] ) {
		// none chosen: an installed theme, which becomes the choice (Setup's Menu Theme shows it); with
		// none installed the setting stays empty, so a theme installed later is taken
		Model_InstalledTheme( theme, sizeof( theme ) );
		if ( theme[0] ) {
			trap_Cvar_Set( "ui_theme", theme );
		}
	}
	Q_strncpyz( modelTheme, theme[0] ? theme : "default", sizeof( modelTheme ) );
	if ( theme[0] && Q_stricmp( theme, "default" ) ) {
		if ( !Style_Load( va( "ui/themes/%s.style", theme ), 1 ) ) {
			Com_Printf( S_COLOR_YELLOW "menu theme %s not found: the default look\n", theme );
		} else {
			modelThemed = qtrue;
		}
	}
	UI_ControlArt( modelThemed );					// the scroll bars, sliders and switches of this look

	p = list;
	if ( count > MODEL_MAX_FILES ) {
		count = MODEL_MAX_FILES;
	}
	for ( i = 0; i < count; i++ ) {
		names[i] = p;
		len = strlen( p );
		p += len + 1;
	}
	qsort( (void *)names, count, sizeof( names[0] ), Model_CompareNames );
	for ( i = 0; i < count; i++ ) {
		Model_LoadFile( va( "ui/jk2mv/model/%s", names[i] ) );
	}
	Model_Adds();
	Model_Assets();											// before the screens: a fitted tab's width is its font's

	for ( i = 0; i < modelNodeCount; i++ ) {
		if ( modelNodes[i].parent < 0 && !Q_stricmp( modelNodes[i].type, "screen" ) && Node_InContext( i ) ) {
			Model_BuildScreen( i );
			built++;
		}
	}
	Model_DialogStyle();								// a theme's look for the engine's pop-ups
	Com_Printf( "the menu model: %i screens, %i rules (%i tokens, %i fields, %i nodes)\n", built, styleRuleCount, modelTokenCount,
		modelFieldCount, modelNodeCount );
}

/*
===============
Model_PrintRects

ui_menuRects <menu>: every item of an open menu (or any loaded menu), where it is and whether it
shows, for tests that click by name:
	menuRect <menu> <item> <x> <y> <w> <h> <shown> <type> <group> "<text>"
	and the menu's value column (rowValueX): menuInfo <menu> rowValueX <x>
	and the item that has the focus: menuInfo <menu> focus <item> (- for none)
	and each filled item's fill: menuFill <menu> <item> <r> <g> <b> <a> <picture or ->
===============
*/
void Model_PrintRects( const char *name ) {
	menuDef_t	*menu = Menus_FindByName( name );
	const char	*focus = "-";
	int			i;

	if ( !menu ) {
		Com_Printf( "menuRect %s: no such menu\n", name );
		return;
	}
	for ( i = 0; i < menu->itemCount; i++ ) {
		itemDef_t	*item = menu->items[i];
		qboolean	shown = IsVisible( item->window.flags );

		if ( shown && ( item->cvarFlags & ( CVAR_SHOW | CVAR_HIDE ) ) ) {
			shown = Item_EnableShowViaCvar( item, CVAR_SHOW );
		}
		Com_Printf( "menuRect %s %s %i %i %i %i %i %i %s \"%s\"\n", name,
			item->window.name ? item->window.name : "-",
			(int)item->window.rect.x, (int)item->window.rect.y, (int)item->window.rect.w, (int)item->window.rect.h,
			shown ? 1 : 0, item->type, item->window.group ? item->window.group : "-", item->text ? item->text : "" );
		if ( ( item->window.flags & WINDOW_HASFOCUS ) && item->window.name ) {
			focus = item->window.name;
		}
		if ( item->window.style == WINDOW_STYLE_FILLED ) {
			Com_Printf( "menuFill %s %s %.2f %.2f %.2f %.2f %s\n", name, item->window.name ? item->window.name : "-",
				item->window.backColor[0], item->window.backColor[1], item->window.backColor[2], item->window.backColor[3],
				item->window.background ? "picture" : "-" );
		}
	}
	Com_Printf( "menuInfo %s rowValueX %i\n", name, menu->rowValueX );
	Com_Printf( "menuInfo %s focus %s\n", name, focus );
	Com_Printf( "menuRect %s end\n", name );
}
