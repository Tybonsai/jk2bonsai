// 
// string allocation/managment

#include "ui_shared.h"
#include "../game/bg_multiversion.h"
#include "../api/mvapi.h"

/*
===============
The token feed

The menu model (ui_model.c) gives menus and items their look and function with the same keyword
handlers a menu file goes through: it puts the tokens of a keyword's values in the feed
(UI_FeedTokens) and calls the handler with MODEL_FEED_HANDLE, which reads them as from a file.
Every read of a token in this file goes through UI_PC_ReadToken.
===============
*/
static const modelToken_t	*feedTokens;
static int					feedCount, feedAt;

void UI_FeedTokens( const modelToken_t *tokens, int count ) {
	feedTokens = tokens;
	feedCount = count;
	feedAt = 0;
}

// how many tokens of the feed have been read
int UI_FeedPosition( void ) {
	return feedAt;
}

int UI_PC_ReadToken( int handle, pc_token_t *pc_token ) {
	const modelToken_t *t;

	if ( handle != MODEL_FEED_HANDLE ) {
		return trap_PC_ReadToken( handle, pc_token );
	}
	if ( feedAt >= feedCount ) {
		pc_token->string[0] = 0;
		return 0;
	}
	t = &feedTokens[feedAt++];
	pc_token->type = t->type;
	pc_token->subtype = t->subtype;
	pc_token->intvalue = t->intvalue;
	pc_token->floatvalue = t->floatvalue;
	Q_strncpyz( pc_token->string, t->string, sizeof( pc_token->string ) );
	return 1;
}

static int UI_PC_SourceFileAndLine( int handle, char *filename, int *line ) {
	if ( handle == MODEL_FEED_HANDLE ) {
		Q_strncpyz( filename, "the menu model", 64 );
		*line = 0;
		return 1;
	}
	return trap_PC_SourceFileAndLine( handle, filename, line );
}

#define trap_PC_ReadToken			UI_PC_ReadToken
#define trap_PC_SourceFileAndLine	UI_PC_SourceFileAndLine

#define SCROLL_TIME_START					500
#define SCROLL_TIME_ADJUST				150
#define SCROLL_TIME_ADJUSTOFFSET	40
#define SCROLL_TIME_FLOOR					20

typedef struct scrollInfo_s {
	int nextScrollTime;
	int nextAdjustTime;
	int adjustValue;
	int scrollKey;
	float xStart;
	float yStart;
	itemDef_t *item;
	qboolean scrollDir;
} scrollInfo_t;

static scrollInfo_t scrollInfo;

static void (*captureFunc) (void *p) = 0;
static void *captureData = NULL;
static itemDef_t *itemCapture = NULL;   // item that has the mouse captured ( if any )

static displayContextDef_t *DC = NULL;

static qboolean g_waitingForKey = qfalse;
static qboolean g_editingField = qfalse;

static itemDef_t *g_bindItem = NULL;
static itemDef_t *g_editItem = NULL;

static menuDef_t Menus[MAX_MENUS];	  // defined menus
static int menuCount = 0;			   // how many

static menuDef_t *menuStack[MAX_OPEN_MENUS];
static int openMenuCount = 0;

static qboolean debugMode = qfalse;

#define DOUBLE_CLICK_DELAY 300
static int lastListBoxClickTime = 0;

void Item_RunScript(itemDef_t *item, const char *s);
void Item_SetupKeywordHash(void);
void Menu_SetupKeywordHash(void);
int BindingIDFromName(const char *name);
qboolean Item_Bind_HandleKey(itemDef_t *item, int key, qboolean down);
itemDef_t *Menu_SetPrevCursorItem(menuDef_t *menu);
itemDef_t *Menu_SetNextCursorItem(menuDef_t *menu);
static qboolean Menu_OverActiveItem(menuDef_t *menu, float x, float y);
static void Item_TextScroll_BuildLines ( itemDef_t* item );

#ifdef CGAME
#define MEM_POOL_SIZE  128 * 1024
#else
//#define MEM_POOL_SIZE  1024 * 1024
// (4 MB: the theme with the character creator's menus, the AI Padawans' pop-ups and Get add-ons filled 3. ui_report
// says how full it is; ui.qvm's data takes 16 MB in the engine from 8 up, and has about 11)
#define MEM_POOL_SIZE  4096 * 1024
#endif

static char		memoryPool[MEM_POOL_SIZE];
static size_t		allocPoint, outOfMemory;


typedef struct  itemFlagsDef_s {
	const char *string;
	int value;
}	itemFlagsDef_t;

static const itemFlagsDef_t itemFlags [] = {
	{ "WINDOW_INACTIVE",	WINDOW_INACTIVE },
	{ NULL,					0 },
};

static const char *styles [] = {
"WINDOW_STYLE_EMPTY",
"WINDOW_STYLE_FILLED",
"WINDOW_STYLE_GRADIENT",
"WINDOW_STYLE_SHADER",
"WINDOW_STYLE_TEAMCOLOR",
"WINDOW_STYLE_CINEMATIC",
NULL
};

/*
static const char *alignment [] = {
"ITEM_ALIGN_LEFT",
"ITEM_ALIGN_CENTER",
"ITEM_ALIGN_RIGHT",
NULL
};

static const char *types [] = {
"ITEM_TYPE_TEXT",
"ITEM_TYPE_BUTTON",
"ITEM_TYPE_RADIOBUTTON",
"ITEM_TYPE_CHECKBOX",
"ITEM_TYPE_EDITFIELD",
"ITEM_TYPE_COMBO",
"ITEM_TYPE_LISTBOX",
"ITEM_TYPE_MODEL",
"ITEM_TYPE_OWNERDRAW",
"ITEM_TYPE_NUMERICFIELD",
"ITEM_TYPE_SLIDER",
"ITEM_TYPE_YESNO",
"ITEM_TYPE_MULTI",
"ITEM_TYPE_BIND",
"ITEM_TYPE_TEXTSCROLL",
NULL
};
*/

extern int MenuFontToHandle(int iMenuFont);




/*
===============
UI_Alloc
===============
*/				  
void *UI_Alloc( int size ) {
	char	*p; 

	if ( allocPoint + size > MEM_POOL_SIZE ) {
		outOfMemory = qtrue;
		DC->Error( ERR_DROP, "UI_Alloc: Failure. Out of memory!");
	}

	p = &memoryPool[allocPoint];

	allocPoint += ( size + 15 ) & ~15;

	return p;
}

/*
===============
UI_InitMemory
===============
*/
void UI_InitMemory( void ) {
	allocPoint = 0;
	outOfMemory = qfalse;
}

qboolean UI_OutOfMemory() {
	return outOfMemory;
}





#define HASH_TABLE_SIZE 2048
/*
================
return a hash value for the string
================
*/
static unsigned hashForString(const char *str) {
	int		i;
	unsigned	hash;
	char	letter;

	hash = 0;
	i = 0;
	while (str[i] != '\0') {
		letter = tolower(str[i]);
		hash+=(unsigned)(letter)*(i+119);
		i++;
	}
	hash &= (HASH_TABLE_SIZE-1);
	return hash;
}

typedef struct stringDef_s {
	struct stringDef_s *next;
	const char *str;
} stringDef_t;

static size_t strPoolIndex = 0;
static char strPool[STRING_POOL_SIZE];

static int strHandleCount = 0;
static stringDef_t *strHandle[HASH_TABLE_SIZE];


const char *String_Alloc(const char *p) {
	size_t len;
	unsigned hash;
	stringDef_t *str, *last;
	static const char *staticNULL = "";

	if (p == NULL) {
		return NULL;
	}

	if (*p == 0) {
		return staticNULL;
	}

	hash = hashForString(p);

	str = strHandle[hash];
	while (str) {
		if (strcmp(p, str->str) == 0) {
			return str->str;
		}
		str = str->next;
	}

	len = strlen(p);
	if (len + strPoolIndex + 1 < STRING_POOL_SIZE) {
		size_t ph = strPoolIndex;
		strcpy(&strPool[strPoolIndex], p);
		strPoolIndex += len + 1;

		str = strHandle[hash];
		last = str;
		while (str && str->next) {
			last = str;
			str = str->next;
		}

		str  = UI_Alloc(sizeof(stringDef_t));
		str->next = NULL;
		str->str = &strPool[ph];
		if (last) {
			last->next = str;
		} else {
			strHandle[hash] = str;
		}
		return &strPool[ph];
	}
	return NULL;
}

void String_Report() {
	float f;
	Com_Printf("Memory/String Pool Info\n");
	Com_Printf("----------------\n");
	f = strPoolIndex;
	f /= STRING_POOL_SIZE;
	f *= 100;
#ifdef __LCC__
	Com_Printf("String Pool is %.1f%% full, %i bytes out of %i used.\n", f, strPoolIndex, STRING_POOL_SIZE);
#else
	Com_Printf("String Pool is %.1f%% full, %zu bytes out of %i used.\n", f, strPoolIndex, STRING_POOL_SIZE);
#endif
	f = allocPoint;
	f /= MEM_POOL_SIZE;
	f *= 100;
#ifdef __LCC__
	Com_Printf("Memory Pool is %.1f%% full, %i bytes out of %i used.\n", f, allocPoint, MEM_POOL_SIZE);
#else
	Com_Printf("Memory Pool is %.1f%% full, %zu bytes out of %i used.\n", f, allocPoint, MEM_POOL_SIZE);
#endif
}

/*
=================
String_Init
=================
*/
void String_Init() {
	int i;
	for (i = 0; i < HASH_TABLE_SIZE; i++) {
		strHandle[i] = 0;
	}
	strHandleCount = 0;
	strPoolIndex = 0;
	menuCount = 0;
	openMenuCount = 0;
	Menus_EngineRowsReset();		// its settings were in the memory
	UI_InitMemory();
	Item_SetupKeywordHash();
	Menu_SetupKeywordHash();
	if (DC && DC->getBindingBuf) {
		Controls_GetConfig();
	}
}

/*
=================
PC_SourceWarning
=================
*/
__attribute__ ((format (printf, 2, 3)))
void PC_SourceWarning(int handle, char *format, ...) {
	int line;
	char filename[128];
	va_list argptr;
	static char string[4096];

	va_start (argptr, format);
	Q_vsnprintf (string, sizeof(string), format, argptr);
	va_end (argptr);

	filename[0] = '\0';
	line = 0;
	trap_PC_SourceFileAndLine(handle, filename, &line);

	Com_Printf(S_COLOR_YELLOW "WARNING: %s, line %d: %s\n", filename, line, string);
}

/*
=================
PC_SourceError
=================
*/
 __attribute__ ((format (printf, 2, 3)))
void PC_SourceError(int handle, char *format, ...) {
	int line;
	char filename[128];
	va_list argptr;
	static char string[4096];

	va_start (argptr, format);
	Q_vsnprintf (string, sizeof(string), format, argptr);
	va_end (argptr);

	filename[0] = '\0';
	line = 0;
	trap_PC_SourceFileAndLine(handle, filename, &line);

	Com_Printf(S_COLOR_RED "ERROR: %s, line %d: %s\n", filename, line, string);
}

/*
=================
LerpColor
=================
*/
void LerpColor(vec4_t a, vec4_t b, vec4_t c, float t)
{
	int i;

	// lerp and clamp each component
	for (i=0; i<4; i++)
	{
		c[i] = a[i] + t*(b[i]-a[i]);
		if (c[i] < 0)
			c[i] = 0;
		else if (c[i] > 1)
			c[i] = 1;
	}
}

/*
=================
Float_Parse
=================
*/
qboolean Float_Parse(const char **p, float *f) {
	const char	*token;
	token = COM_ParseExt(p, qfalse);
	if (token && token[0] != 0) {
		*f = atof(token);
		return qtrue;
	} else {
		return qfalse;
	}
}

/*
=================
PC_Float_Parse
=================
*/
qboolean PC_Float_Parse(int handle, float *f) {
	pc_token_t token;
	int negative = qfalse;

	if (!trap_PC_ReadToken(handle, &token))
		return qfalse;
	if (token.string[0] == '-') {
		if (!trap_PC_ReadToken(handle, &token))
			return qfalse;
		negative = qtrue;
	}
	if (token.type != TT_NUMBER) {
		PC_SourceError(handle, "expected float but found %s\n", token.string);
		return qfalse;
	}
	if (negative)
		*f = -token.floatvalue;
	else
		*f = token.floatvalue;
	return qtrue;
}

/*
=================
Color_Parse
=================
*/
qboolean Color_Parse(const char **p, vec4_t *c) {
	int i;
	float f;

	for (i = 0; i < 4; i++) {
		if (!Float_Parse(p, &f)) {
			return qfalse;
		}
		(*c)[i] = f;
	}
	return qtrue;
}

/*
=================
PC_Color_Parse
=================
*/
qboolean PC_Color_Parse(int handle, vec4_t *c) {
	int i;
	float f;

	for (i = 0; i < 4; i++) {
		if (!PC_Float_Parse(handle, &f)) {
			return qfalse;
		}
		(*c)[i] = f;
	}
	return qtrue;
}

/*
=================
Int_Parse
=================
*/
qboolean Int_Parse(const char **p, int *i) {
	char	*token;
	token = COM_ParseExt(p, qfalse);

	if (token && token[0] != 0) {
		*i = atoi(token);
		return qtrue;
	} else {
		return qfalse;
	}
}

/*
=================
PC_Int_Parse
=================
*/
qboolean PC_Int_Parse(int handle, int *i) {
	pc_token_t token;
	int negative = qfalse;

	if (!trap_PC_ReadToken(handle, &token))
		return qfalse;
	if (token.string[0] == '-') {
		if (!trap_PC_ReadToken(handle, &token))
			return qfalse;
		negative = qtrue;
	}
	if (token.type != TT_NUMBER) {
		PC_SourceError(handle, "expected integer but found %s\n", token.string);
		return qfalse;
	}
	*i = token.intvalue;
	if (negative)
		*i = - *i;
	return qtrue;
}

/*
=================
Rect_Parse
=================
*/
qboolean Rect_Parse(const char **p, rectDef_t *r) {
	if (Float_Parse(p, &r->x)) {
		if (Float_Parse(p, &r->y)) {
			if (Float_Parse(p, &r->w)) {
				if (Float_Parse(p, &r->h)) {
					return qtrue;
				}
			}
		}
	}
	return qfalse;
}

/*
=================
PC_Rect_Parse
=================
*/
qboolean PC_Rect_Parse(int handle, rectDef_t *r) {
	if (PC_Float_Parse(handle, &r->x)) {
		if (PC_Float_Parse(handle, &r->y)) {
			if (PC_Float_Parse(handle, &r->w)) {
				if (PC_Float_Parse(handle, &r->h)) {
					return qtrue;
				}
			}
		}
	}
	return qfalse;
}

/*
=================
String_Parse
=================
*/
qboolean String_Parse(const char **p, const char **out) {
	char *token;

	token = COM_ParseExt(p, qfalse);
	if (token && token[0] != 0) {
		*(out) = String_Alloc(token);
		return qtrue;
	}
	return qfalse;
}

/*
=================
PC_String_Parse
=================
*/
qboolean PC_String_Parse(int handle, const char **out) 
{
	static char*	squiggy = "}";
	pc_token_t		token;

	if (!trap_PC_ReadToken(handle, &token))
	{
		return qfalse;
	}

	if (token.string[0] == '@')	// Is it a localized text?
	{
		char *temp;
		char	text[MAX_STRING_CHARS*4];
		temp = &token.string[0];
		
									// The +1 is to offset the @ at the beginning of the text
//		trap_SP_GetStringTextString(va("%s_%s",stripedFile,(temp+1)), text, sizeof(text));
		trap_SP_GetStringTextString(                        temp+1  , text, sizeof(text));	// findmeste

		if (text[0] == 0)		// Couldn't find it
		{
			Com_Printf(S_COLOR_YELLOW "Unable to locate StripEd text '%s'\n", token.string);
			*(out) = String_Alloc( token.string );
		} 
		else 
		{
			*(out) = String_Alloc(text);
		}
	}
	else
	{
		// Save some memory by not return the end squiggy as an allocated string
		if ( !Q_stricmp ( token.string, "}" ) )
		{
			*(out) = squiggy;
		}
		else
		{
			*(out) = String_Alloc(token.string);
		}
	}

	return qtrue;
}

/*
=================
PC_Script_Parse
=================
*/
qboolean PC_Script_Parse(int handle, const char **out) {
	char script[2048];
	pc_token_t token;

	script[0] = 0;
	// scripts start with { and have ; separated command lists.. commands are command, arg.. 
	// basically we want everything between the { } as it will be interpreted at run time
  
	if (!trap_PC_ReadToken(handle, &token))
		return qfalse;
	if (Q_stricmp(token.string, "{") != 0) {
	    return qfalse;
	}

	while ( 1 ) {
		if (!trap_PC_ReadToken(handle, &token))
			return qfalse;

		if (Q_stricmp(token.string, "}") == 0) {
			*out = String_Alloc(script);
			return qtrue;
		}

		if (token.string[1] != '\0') {
			Q_strcat(script, 2048, va("\"%s\"", token.string));
		} else {
			Q_strcat(script, 2048, token.string);
		}
		Q_strcat(script, 2048, " ");
	}
	return qfalse; 	// bk001105 - LCC   missing return value
}

// display, window, menu, item code
// 

/*
==================
Init_Display

Initializes the display with a structure to all the drawing routines
 ==================
*/
void Init_Display(displayContextDef_t *dc) {
	DC = dc;
}



// type and style painting 

void GradientBar_Paint(rectDef_t *rect, vec4_t color) {
	// gradient bar takes two paints
	DC->setColor( color );
	DC->drawHandlePic(rect->x, rect->y, rect->w, rect->h, DC->Assets.gradientBar);
	DC->setColor( NULL );
}


/*
==================
Window_Init

Initializes a window structure ( windowDef_t ) with defaults
 
==================
*/
void Window_Init(Window *w) {
	memset(w, 0, sizeof(windowDef_t));
	w->borderSize = 1;
	w->foreColor[0] = w->foreColor[1] = w->foreColor[2] = w->foreColor[3] = 1.0;
	w->cinematic = -1;
}

void Fade(int *flags, float *f, float clamp, int *nextTime, int offsetTime, qboolean bFlags, float fadeAmount) {
  if (*flags & (WINDOW_FADINGOUT | WINDOW_FADINGIN)) {
    if (DC->realTime > *nextTime) {
      *nextTime = DC->realTime + offsetTime;
      if (*flags & WINDOW_FADINGOUT) {
        *f -= fadeAmount;
        if (*f <= 0.0f) {
          // Clamp: the caller still draws this frame, and a negative alpha wraps to nearly
          // opaque when the renderer converts it to a byte (a one-frame flash on every
          // fadeout of an item that is already transparent, e.g. leaveFocus on all items).
          *f = 0.0f;
          if (bFlags) {
            *flags &= ~(WINDOW_FADINGOUT | WINDOW_VISIBLE);
          }
        }
      } else {
        *f += fadeAmount;
        if (*f >= clamp) {
          *f = clamp;
          if (bFlags) {
            *flags &= ~WINDOW_FADINGIN;
          }
        }
      }
    }
  }
}



void Window_Paint(Window *w, float fadeAmount, float fadeClamp, float fadeCycle) 
{
	//float bordersize = 0;
	vec4_t color;
	rectDef_t fillRect = w->rect;


	if (debugMode) 
	{
		color[0] = color[1] = color[2] = color[3] = 1;
		DC->drawRect(w->rect.x, w->rect.y, w->rect.w, w->rect.h, 1, color);
	}

	if (w == NULL || (w->style == 0 && w->border == 0)) 
	{
		return;
	}

	if (w->border != 0) 
	{
		fillRect.x += w->borderSize;
		fillRect.y += w->borderSize;
		fillRect.w -= w->borderSize + 1;
		fillRect.h -= w->borderSize + 1;
	}

	if (w->style == WINDOW_STYLE_FILLED) 
	{
		// box, but possible a shader that needs filled
		if (w->background) 
		{
			Fade(&w->flags, &w->backColor[3], fadeClamp, &w->nextTime, fadeCycle, qtrue, fadeAmount);
			DC->setColor(w->backColor);
			DC->drawHandlePic(fillRect.x, fillRect.y, fillRect.w, fillRect.h, w->background);
			DC->setColor(NULL);
		} 
		else 
		{
			DC->fillRect(fillRect.x, fillRect.y, fillRect.w, fillRect.h, w->backColor);
		}
	} 
	else if (w->style == WINDOW_STYLE_GRADIENT) 
	{
		GradientBar_Paint(&fillRect, w->backColor);
	// gradient bar
	} 
	else if (w->style == WINDOW_STYLE_SHADER) 
	{
		if (w->flags & WINDOW_FORECOLORSET) 
		{
			DC->setColor(w->foreColor);
		}
		DC->drawHandlePic(fillRect.x, fillRect.y, fillRect.w, fillRect.h, w->background);
		DC->setColor(NULL);
	} 
	else if (w->style == WINDOW_STYLE_TEAMCOLOR) 
	{
		if (DC->getTeamColor) 
		{
			DC->getTeamColor(&color);
			DC->fillRect(fillRect.x, fillRect.y, fillRect.w, fillRect.h, color);
		}
	} 
	else if (w->style == WINDOW_STYLE_CINEMATIC) 
	{
		if (w->cinematic == -1) 
		{
			w->cinematic = DC->playCinematic(w->cinematicName, fillRect.x, fillRect.y, fillRect.w, fillRect.h);
			if (w->cinematic == -1) 
			{
				w->cinematic = -2;
			}
		} 
		if (w->cinematic >= 0) 
		{
			DC->runCinematicFrame(w->cinematic);
			DC->drawCinematic(w->cinematic, fillRect.x, fillRect.y, fillRect.w, fillRect.h);
		}
	}

	if (w->border == WINDOW_BORDER_FULL) 
	{
		// full
		// HACK HACK HACK
		if (w->style == WINDOW_STYLE_TEAMCOLOR) 
		{
			if (color[0] > 0) 
			{				
				// red
				color[0] = 1;
				color[1] = color[2] = .5;
			} 
			else 
			{
				color[2] = 1;
				color[0] = color[1] = .5;
			}
			color[3] = 1;
			DC->drawRect(w->rect.x, w->rect.y, w->rect.w, w->rect.h, w->borderSize, color);
		} 
		else 
		{
			DC->drawRect(w->rect.x, w->rect.y, w->rect.w, w->rect.h, w->borderSize, w->borderColor);
		}
	} 
	else if (w->border == WINDOW_BORDER_HORZ) 
	{
		// top/bottom
		DC->setColor(w->borderColor);
		DC->drawTopBottom(w->rect.x, w->rect.y, w->rect.w, w->rect.h, w->borderSize);
		DC->setColor( NULL );
	} 
	else if (w->border == WINDOW_BORDER_VERT) 
	{
		// left right
		DC->setColor(w->borderColor);
		DC->drawSides(w->rect.x, w->rect.y, w->rect.w, w->rect.h, w->borderSize);
		DC->setColor( NULL );
	} 
	else if (w->border == WINDOW_BORDER_KCGRADIENT) 
	{
		// this is just two gradient bars along each horz edge
		rectDef_t r = w->rect;
		r.h = w->borderSize;
		GradientBar_Paint(&r, w->borderColor);
		r.y = w->rect.y + w->rect.h - 1;
		GradientBar_Paint(&r, w->borderColor);
	}
}


void Item_SetScreenCoords(itemDef_t *item, float x, float y) 
{ 
	if (item == NULL) 
	{
		return;
	}

	if (item->window.border != 0) 
	{
		x += item->window.borderSize;
		y += item->window.borderSize;
	}

	item->window.rect.x = x + item->window.rectClient.x;
	item->window.rect.y = y + item->window.rectClient.y;
	item->window.rect.w = item->window.rectClient.w;
	item->window.rect.h = item->window.rectClient.h;

	// force the text rects to recompute
	item->textRect.w = 0;
	item->textRect.h = 0;

	switch ( item->type)
	{
		case ITEM_TYPE_TEXTSCROLL:
		{
			textScrollDef_t *scrollPtr = (textScrollDef_t*)item->typeData;
			if ( scrollPtr )
			{
				scrollPtr->startPos = 0;
				scrollPtr->endPos = 0;
			}

			Item_TextScroll_BuildLines ( item );

			break;
		}
	}
}

// FIXME: consolidate this with nearby stuff
void Item_UpdatePosition(itemDef_t *item) {
  float x, y;
  menuDef_t *menu;
  
  if (item == NULL || item->parent == NULL) {
    return;
  }

  menu = item->parent;

  x = menu->window.rect.x;
  y = menu->window.rect.y;
  
  if (menu->window.border != 0) {
    x += menu->window.borderSize;
    y += menu->window.borderSize;
  }

  Item_SetScreenCoords(item, x, y);

}

// menus
void Menu_UpdatePosition(menuDef_t *menu) {
  int i;
  float x, y;

  if (menu == NULL) {
    return;
  }
  
  x = menu->window.rect.x;
  y = menu->window.rect.y;
  if (menu->window.border != 0) {
    x += menu->window.borderSize;
    y += menu->window.borderSize;
  }

  for (i = 0; i < menu->itemCount; i++) {
    Item_SetScreenCoords(menu->items[i], x, y);
  }
}

/*
===============
The engine's settings list

The engine's settings and buttons are defined once, in ENGINE_ROWS_FILE, which comes with the
engine (assetsmv.pk3) and so with every update: what each one is (name, type, label, help text,
cvar, choices or range, action, when it shows) and the page it belongs on. A menu does not define
them; it only says where they go and how they look, in two ways:

  itemDef { setting <name> ... }
      this item is that setting: it takes what the setting is from the list, and its own keywords
      give the look and the place. Keywords after "setting" override the list's (a label of the
      menu's own, for instance).

  itemDef { engineRows <pages> <rows> <step> ... }
      a template row: when the menus have loaded it becomes one row for every setting of that page
      (or of those pages, "game audio": one after the other) that no item of the menus took with
      "setting", each <step> below the one before, in the order of the list. <rows> of them show
      at once; with more they scroll (see "A template's rows scroll"). So a setting the engine
      adds appears on its page in every menu set, the stock menus and any theme, without a change
      to them. The menu's own items for a setting (an item of its name, or one that sets its
      cvar) decide: those of the template's group, on its page of a tabbed menu, give way to the
      list's row; if the menu has the setting elsewhere, the template leaves it out.

  itemDef { settingOverride <name> ... }
      not an item: where a template of this menu shows that setting, the keywords after this one
      replace the list's (a label or a help text of the menu's own).

In the list:

  row <page> { name <name> type ... text ... cvar ... }
                                          descText is the help on one line (Jedi Knight II's own pages
                                          shrink it to fit: under about 100 characters); descTextLong,
                                          if a row has it, the help in full, which a menu with a help
                                          panel (descWidth) shows instead. A menu's own descText for a
                                          setting (after setting or settingOverride) replaces both.
  list <name> { <label>, <value>, ... }   values for dropdown lists (dropList <name>), before the rows;
                                          commas between the strings, which the parser joins otherwise

A row's scripts (action, mouseEnter, mouseExit, onFocus, leaveFocus) run after the item's own
(the click sound, the highlight). In a template's scripts $row is the row's place as it shows now
(1 for the first), inside a quoted word: the stock rows show a highlight of their own, show
"highlight$row". A template leaves out a row whose cvarTest/showCvar (or hideCvar) test fails as
the menus load, so it leaves no gap: such a cvar must not change while the game runs. Alternatives
for one place that a cvar changing in the game decides between (the resolutions of each aspect
ratio) are rows of one group, one after the other in the list (group <name>): a template gives
them one place and keeps them all, and their tests decide as they are drawn. A row's group is
only that: an item that takes the setting keeps its own group.
===============
*/
#define ENGINE_ROWS_FILE	"ui/jk2mv/settings.txt"
#define MAX_ENGINE_ROWS		256

typedef struct {
	const char	*page;
	itemDef_t	*def;										// what the setting is, read over an empty item
} engineRow_t;

static engineRow_t	engineRows[MAX_ENGINE_ROWS];
static int			engineRowCount = -1;					// -1: not read since the menus were reset

// list <name> { <label> <value> ... }: values a dropdown list offers (dropList <name>)
#define MAX_ENGINE_LISTS	16
#define MAX_LIST_ENTRIES	256

typedef struct engineList_s {
	const char	*name;
	int			count;
	const char	**labels;
	const char	**values;
} engineList_t;

static engineList_t	engineLists[MAX_ENGINE_LISTS];
static int			engineListCount;

// a dropdown list's values after the item's own (cvarStrList): a list of the settings file, then the
// files of up to four folders and extensions, listed each time it opens
#define MAX_DROP_FOLDERS	4
#define MAX_DROP_FILES		256

typedef struct dropDef_s {
	const engineList_t	*list;
	const char			*folder[MAX_DROP_FOLDERS];
	const char			*extension[MAX_DROP_FOLDERS];
	int					numFolders;
	qboolean			names;								// dropNames: a file's value is its name, not its path
	qboolean			titles;								// dropTitles: a file that starts with title "<text>" shows the text
	qboolean			box;								// dropBox: its value in a frame with an arrow down, plainly a list
	qboolean			listed;								// its files were listed (before it first draws, and each time it opens)
	const char			*cvarPrefix;						// dropCvars: the settings <prefix>0, <prefix>1, ...
	const char			*cvarKey;							// the key of such a setting's value that is its label
	int					cvarCount;
	int					count;								// the files or settings found when it was last listed
	const char			*labels[MAX_DROP_FILES];
	const char			*values[MAX_DROP_FILES];
} dropDef_t;
static const char	*engineRowsPlaced[MAX_ENGINE_ROWS];		// taken by an item with "setting"
static int			engineRowsPlacedCount;
static int			engineScrollCount;						// the scrolling lists of the templates (further down)

void Item_Init( itemDef_t *item );
qboolean Item_Parse( int handle, itemDef_t *item );
void Item_ValidateTypeData( itemDef_t *item );
void Item_InitControls( itemDef_t *item );
qboolean Item_EnableShowViaCvar( itemDef_t *item, int flag );
itemDef_t *Menu_ClearFocus( menuDef_t *menu );
qboolean Rect_ContainsPoint( rectDef_t *rect, float x, float y );

// a new load of the menus reads the list again and places everything anew
void Menus_EngineRowsReset( void ) {
	engineRowCount = -1;
	engineListCount = 0;
	engineRowsPlacedCount = 0;
	engineScrollCount = 0;
}

static const engineList_t *EngineList_Find( const char *name ) {
	int i;

	for ( i = 0; i < engineListCount; i++ ) {
		if ( !Q_stricmp( engineLists[i].name, name ) ) {
			return &engineLists[i];
		}
	}
	return NULL;
}

static void EngineRows_Load( void );

// the entries of a list, for code that shows them its own way (the playlist): how many there are
int EngineList_Entries( const char *name, const char ***labels, const char ***values ) {
	const engineList_t *list;

	EngineRows_Load();
	list = EngineList_Find( name );
	if ( !list ) {
		return 0;
	}
	*labels = list->labels;
	*values = list->values;
	return list->count;
}

// list <name> { <label> <value> ... }, after the word list
static qboolean EngineList_Parse( int handle ) {
	static const char	*labels[MAX_LIST_ENTRIES], *values[MAX_LIST_ENTRIES];
	pc_token_t			token;
	engineList_t		*list;
	const char			*name, *label, *value;
	int					count = 0;

	if ( !PC_String_Parse( handle, &name ) || !trap_PC_ReadToken( handle, &token ) || token.string[0] != '{' ) {
		PC_SourceError( handle, "expected list <name> {" );
		return qfalse;
	}
	while ( 1 ) {
		if ( !PC_String_Parse( handle, &label ) ) {
			PC_SourceError( handle, "end of file inside list %s", name );
			return qfalse;
		}
		if ( label[0] == '}' && !label[1] ) {
			break;
		}
		if ( ( label[0] == ',' || label[0] == ';' ) && !label[1] ) {
			continue;			// between strings, which the parser would join (as cvarStrList)
		}
		do {
			if ( !PC_String_Parse( handle, &value ) ) {
				PC_SourceError( handle, "list %s: %s has no value", name, label );
				return qfalse;
			}
		} while ( ( value[0] == ',' || value[0] == ';' ) && !value[1] );
		if ( count == MAX_LIST_ENTRIES ) {
			PC_SourceError( handle, "list %s has more than %i values", name, MAX_LIST_ENTRIES );
			return qfalse;
		}
		labels[count] = label;
		values[count++] = value;
	}
	if ( engineListCount == MAX_ENGINE_LISTS ) {
		PC_SourceError( handle, "more than %i lists", MAX_ENGINE_LISTS );
		return qfalse;
	}
	list = &engineLists[engineListCount++];
	list->name = name;
	list->count = count;
	list->labels = UI_Alloc( count * sizeof( const char * ) + 1 );
	list->values = UI_Alloc( count * sizeof( const char * ) + 1 );
	memcpy( (void *)list->labels, labels, count * sizeof( const char * ) );
	memcpy( (void *)list->values, values, count * sizeof( const char * ) );
	return qtrue;
}

static void EngineRows_Load( void ) {
	pc_token_t	token;
	int			handle;

	if ( engineRowCount >= 0 ) {
		return;
	}
	engineRowCount = 0;
	engineListCount = 0;
	handle = trap_PC_LoadSource( ENGINE_ROWS_FILE );
	if ( !handle ) {
		Com_Printf( S_COLOR_YELLOW "%s not found: the menus have none of the engine's settings\n", ENGINE_ROWS_FILE );
		return;
	}
	while ( trap_PC_ReadToken( handle, &token ) ) {
		itemDef_t *def;

		if ( !Q_stricmp( token.string, "list" ) ) {
			if ( !EngineList_Parse( handle ) ) {
				break;
			}
			continue;
		}
		if ( Q_stricmp( token.string, "row" ) ) {
			PC_SourceError( handle, "expected row, found %s", token.string );
			break;
		}
		if ( !trap_PC_ReadToken( handle, &token ) ) {
			break;
		}
		if ( engineRowCount == MAX_ENGINE_ROWS ) {
			PC_SourceError( handle, "more than %i settings", MAX_ENGINE_ROWS );
			break;
		}
		engineRows[engineRowCount].page = String_Alloc( token.string );
		def = UI_Alloc( sizeof( itemDef_t ) );
		Item_Init( def );
		if ( !Item_Parse( handle, def ) ) {
			break;
		}
		if ( !def->window.name || !def->window.name[0] ) {
			PC_SourceError( handle, "a setting without a name" );
			continue;
		}
		engineRows[engineRowCount++].def = def;
	}
	trap_PC_FreeSource( handle );
}

static const engineRow_t *EngineRow_Find( const char *name ) {
	int i;

	EngineRows_Load();
	for ( i = 0; i < engineRowCount; i++ ) {
		if ( !Q_stricmp( engineRows[i].def->window.name, name ) ) {
			return &engineRows[i];
		}
	}
	return NULL;
}

static qboolean EngineRow_Placed( const char *name ) {
	int i;

	for ( i = 0; i < engineRowsPlacedCount; i++ ) {
		if ( !Q_stricmp( engineRowsPlaced[i], name ) ) {
			return qtrue;
		}
	}
	return qfalse;
}

// the item's script, then the setting's own
static const char *EngineRow_Join( const char *itemScript, const char *rowScript ) {
	if ( itemScript && rowScript ) {
		return String_Alloc( va( "%s ; %s", itemScript, rowScript ) );
	}
	return rowScript ? rowScript : itemScript;
}

static int EngineRow_TypeDataSize( int type ) {
	switch ( type ) {
	case ITEM_TYPE_LISTBOX:			return sizeof( listBoxDef_t );
	case ITEM_TYPE_EDITFIELD:
	case ITEM_TYPE_NUMERICFIELD:
	case ITEM_TYPE_YESNO:
	case ITEM_TYPE_BIND:
	case ITEM_TYPE_SLIDER:
	case ITEM_TYPE_TEXT:			return sizeof( editFieldDef_t );
	case ITEM_TYPE_MULTI:			return sizeof( multiDef_t );
	case ITEM_TYPE_MODEL:			return sizeof( modelDef_t );
	case ITEM_TYPE_TEXTSCROLL:		return sizeof( textScrollDef_t );
	default:						return 0;
	}
}

// what a setting is, onto an item that has the look and the place
static void EngineRow_Apply( itemDef_t *item, const itemDef_t *def ) {
	item->window.name = def->window.name;
	item->type = def->type;
	item->text = def->text;
	item->descText = def->descText;
	item->descTextLong = def->descTextLong;
	item->engineSetting = qtrue;
	item->cvar = def->cvar;
	item->cvarTest = def->cvarTest;
	item->enableCvar = def->enableCvar;
	item->cvarFlags = def->cvarFlags;
	item->hideWhenCvar = def->hideWhenCvar;
	item->hideWhenValues = def->hideWhenValues;
	item->special = def->special;
	if ( def->window.ownerDraw ) {
		item->window.ownerDraw = def->window.ownerDraw;
	}
	item->typeData = NULL;
	Item_ValidateTypeData( item );
	if ( item->typeData && def->typeData ) {			// its own copy: an edit field keeps its cursor in it
		memcpy( item->typeData, def->typeData, EngineRow_TypeDataSize( def->type ) );
	}
	item->action = EngineRow_Join( item->action, def->action );
	item->mouseEnter = EngineRow_Join( item->mouseEnter, def->mouseEnter );
	item->mouseExit = EngineRow_Join( item->mouseExit, def->mouseExit );
	item->onFocus = EngineRow_Join( item->onFocus, def->onFocus );
	item->leaveFocus = EngineRow_Join( item->leaveFocus, def->leaveFocus );
	item->rowButtons = def->rowButtons;
	item->rowButtonCount = def->rowButtonCount;
	Item_InitControls( item );
}

// setting <name>: this item is that setting of the list
qboolean ItemParse_setting( itemDef_t *item, int handle ) {
	const char			*name;
	const engineRow_t	*row;

	if ( !PC_String_Parse( handle, &name ) ) {
		return qfalse;
	}
	row = EngineRow_Find( name );
	if ( !row ) {
		Com_Printf( S_COLOR_YELLOW "%s has no setting %s\n", ENGINE_ROWS_FILE, name );
		item->window.name = name;
		return qtrue;
	}
	EngineRow_Apply( item, row->def );
	if ( !EngineRow_Placed( name ) && engineRowsPlacedCount < MAX_ENGINE_ROWS ) {
		engineRowsPlaced[engineRowsPlacedCount++] = row->def->window.name;
	}
	return qtrue;
}

// settingOverride <name>: not an item of the menu. Where a template of this menu shows that
// setting, the row is made from this item: the list's setting with the keywords after this one
// in place of the list's (a label or a help text of the menu's own).
qboolean ItemParse_settingOverride( itemDef_t *item, int handle ) {
	const char			*name;
	const engineRow_t	*row;

	if ( !PC_String_Parse( handle, &name ) ) {
		return qfalse;
	}
	item->engineOverride = qtrue;
	row = EngineRow_Find( name );
	if ( !row ) {
		Com_Printf( S_COLOR_YELLOW "%s has no setting %s\n", ENGINE_ROWS_FILE, name );
		item->window.name = name;
		return qtrue;
	}
	EngineRow_Apply( item, row->def );
	return qtrue;
}

// engineRows <pages> <rows> <step>: this item is the template row of a page of the list, or of
// several ("game audio": one after the other); <rows> of its rows show at once
qboolean ItemParse_engineRows( itemDef_t *item, int handle ) {
	const char *page;

	if ( !PC_String_Parse( handle, &page ) || !PC_Int_Parse( handle, &item->engineRowsMax )
		|| !PC_Float_Parse( handle, &item->engineRowStep ) ) {
		return qfalse;
	}
	item->engineRows = page;
	return qtrue;
}

// rowButton <name>, <label>, <script>, <descText>, in a setting of the list: a button at the right end of
// the setting's row where a template shows it, which runs the script (after the template's action,
// its click). The row makes room for it. Up to four, in order. A label "icon:<picture>|<name>" makes it
// an icon as high as the row, square, tinted as the row's text, its name in a box by the mouse.
#define MAX_ROW_BUTTONS		4
#define ROW_BUTTON_W		50
#define ROW_BUTTON_GAP		4

typedef struct rowButton_s {
	const char	*name;
	const char	*label;
	const char	*script;
	const char	*desc;
} rowButton_t;

// a string, after any commas (strings that follow each other are joined by the parser, as in C)
static qboolean PC_String_ParseList( int handle, const char **out ) {
	do {
		if ( !PC_String_Parse( handle, out ) ) {
			return qfalse;
		}
	} while ( ( (*out)[0] == ',' || (*out)[0] == ';' ) && !(*out)[1] );
	return qtrue;
}

qboolean ItemParse_rowButton( itemDef_t *item, int handle ) {
	rowButton_t *b;

	if ( !item->rowButtons ) {
		item->rowButtons = UI_Alloc( MAX_ROW_BUTTONS * sizeof( rowButton_t ) );
	}
	if ( item->rowButtonCount == MAX_ROW_BUTTONS ) {
		PC_SourceError( handle, "more than %i rowButtons", MAX_ROW_BUTTONS );
		return qfalse;
	}
	b = (rowButton_t *)&item->rowButtons[item->rowButtonCount];
	if ( !PC_String_ParseList( handle, &b->name ) || !PC_String_ParseList( handle, &b->label )
		|| !PC_String_ParseList( handle, &b->script ) || !PC_String_ParseList( handle, &b->desc ) ) {
		return qfalse;
	}
	item->rowButtonCount++;
	return qtrue;
}

static const itemDef_t *DialogStyle_Part( int part );
static void DialogStyle_Look( itemDef_t *item, const itemDef_t *part );
static itemDef_t *DialogStyle_Copy( const itemDef_t *part, menuDef_t *menu, const rectDef_t *r );

// a button sits in its place as a button of the theme's pop-ups does, centred
static void DialogStyle_Button( itemDef_t *item, const itemDef_t *button ) {
	DialogStyle_Look( item, button );
	item->textalignment = ITEM_ALIGN_CENTER;
	item->textalignx = item->window.rectClient.w / 2;
	item->textaligny = button->textaligny + ( item->window.rectClient.h - button->window.rectClient.h ) / 2;
}

// the row's buttons, after it in rows (at most room items); returns how many items that took. They
// look as the theme's pop-up buttons (dialogStyle) where it has them, else as the row
static int EngineRow_Buttons( menuDef_t *menu, const itemDef_t *tmpl, itemDef_t *row, itemDef_t **rows, int room ) {
	const itemDef_t	*button = DialogStyle_Part( DIALOG_BUTTON );
	const itemDef_t	*frame = DialogStyle_Part( DIALOG_BUTTONFRAME );
	int				i, made = 0;

	if ( !row->rowButtonCount ) {
		return 0;
	}
	if ( menu->modelDefaultLook ) {			// the default look's own: buttons as the row's text
		button = frame = NULL;
	}
	if ( row->rowButtonCount * ( frame ? 2 : 1 ) > room ) {
		Com_Printf( S_COLOR_YELLOW "%s: menu %s is full: no buttons for %s\n", ENGINE_ROWS_FILE, menu->window.name, row->window.name );
		return 0;
	}
	{
		float taken = 0;

		for ( i = 0; i < row->rowButtonCount; i++ ) {
			taken += ( !Q_stricmpn( row->rowButtons[i].label, "icon:", 5 ) ? row->window.rectClient.h : ROW_BUTTON_W ) + ROW_BUTTON_GAP;
		}
		row->window.rectClient.w -= taken;
	}
	for ( i = 0; i < row->rowButtonCount; i++ ) {
		const rowButton_t	*b = &row->rowButtons[i];
		itemDef_t			*it = UI_Alloc( sizeof( itemDef_t ) );
		rectDef_t			r;
		qboolean			icon = (qboolean)!Q_stricmpn( b->label, "icon:", 5 );
		float				x = row->window.rectClient.x + row->window.rectClient.w + ROW_BUTTON_GAP;
		int					k;

		for ( k = 0; k < i; k++ ) {
			x += ( !Q_stricmpn( row->rowButtons[k].label, "icon:", 5 ) ? row->window.rectClient.h : ROW_BUTTON_W ) + ROW_BUTTON_GAP;
		}
		r = row->window.rectClient;
		r.x = x;
		r.w = icon ? r.h : ROW_BUTTON_W;
		if ( frame && !icon ) {
			itemDef_t *f = DialogStyle_Copy( frame, menu, &r );

			f->window.group = row->window.group;
			f->engineScroll = row->engineScroll;
			f->engineRowPlace = row->engineRowPlace;
			f->engineRowSlot = row->engineRowSlot;
			rows[made++] = f;
		}
		Item_Init( it );
		it->parent = menu;
		it->type = ITEM_TYPE_BUTTON;
		it->window.name = b->name;
		it->window.group = row->window.group;
		it->window.flags = row->window.flags & WINDOW_VISIBLE;
		it->window.rectClient = r;
		it->text = b->label;
		it->descText = b->desc;
		it->action = EngineRow_Join( tmpl->action, b->script );
		it->iMenuFont = row->iMenuFont;
		it->textscale = row->textscale;
		it->textaligny = row->textaligny;
		Vector4Copy( row->window.foreColor, it->window.foreColor );
		it->textalignment = ITEM_ALIGN_CENTER;
		it->textalignx = r.w / 2;
		if ( button && !icon ) {
			DialogStyle_Button( it, button );
		}
		if ( icon ) {
			char		path[MAX_QPATH];
			const char	*bar = strchr( b->label + 5, '|' );

			Q_strncpyz( path, b->label + 5, bar && bar - ( b->label + 5 ) < (int)sizeof( path ) ? (int)( bar - ( b->label + 5 ) ) + 1 : (int)sizeof( path ) );
			it->text = NULL;
			it->rowIconTip = bar ? String_Alloc( bar + 1 ) : NULL;
			it->window.style = WINDOW_STYLE_SHADER;
			it->window.background = DC->registerShaderNoMip( path );
			Vector4Copy( row->window.foreColor, it->window.foreColor );
			it->window.flags |= WINDOW_FORECOLORSET;
		}
		it->engineScroll = row->engineScroll;
		it->engineRowPlace = row->engineRowPlace;
		it->engineRowSlot = row->engineRowSlot;
		Item_ValidateTypeData( it );
		rows[made++] = it;
	}
	return made;
}

/*
===============
A template's rows scroll

A template shows <rows> places at once. With more settings than that the rows scroll: the mouse
wheel over them moves them a place, a row that takes the focus (arrow keys, setfocus) is brought
into view, and a bar at their right edge shows where they are. A row out of view is not drawn and
is moved off the screen, so the mouse does not find it.
===============
*/
#define MAX_ENGINE_SCROLLS	64

typedef struct engineScroll_s {
	menuDef_t	*menu;
	float		x, y, w, h;				// the first place: the template's rectangle, in the menu
	float		step;
	int			visible;				// places that show at once
	int			count;					// places that show now (EngineScroll_Collapse)
	int			places;					// places in all, the hidden ones too
	int			offset;					// the first place that shows
	vec4_t		color;					// the template's foreColor, the bar's
	qboolean	painted;				// a row of it was drawn this frame
} engineScroll_t;

static engineScroll_t	engineScrolls[MAX_ENGINE_SCROLLS];

void Item_MouseLeave( itemDef_t *item );
void Item_SetMouseOver( itemDef_t *item, qboolean focus );
void Menu_HandleMouseMove( menuDef_t *menu, float x, float y );

static qboolean EngineScroll_Shows( const itemDef_t *item ) {
	const engineScroll_t *s = item->engineScroll;

	return item->engineRowPlace >= 0 && item->engineRowPlace >= s->offset && item->engineRowPlace < s->offset + s->visible;
}

static void EngineScroll_Layout( engineScroll_t *s ) {
	int i;

	for ( i = 0; i < s->menu->itemCount; i++ ) {
		itemDef_t *item = s->menu->items[i];

		if ( item->engineScroll != s ) {
			continue;
		}
		item->window.rectClient.y = EngineScroll_Shows( item ) ? s->y + ( item->engineRowPlace - s->offset ) * s->step : -10000;
		if ( item->dialogPart < 0 && item->window.border ) {		// a style's frame: its border on the row (DialogStyle_Copy)
			item->window.rectClient.y -= item->window.borderSize;
		}
		Item_UpdatePosition( item );
	}
}

static void EngineScroll_Set( engineScroll_t *s, int offset ) {
	int i;

	if ( offset > s->count - s->visible ) {
		offset = s->count - s->visible;
	}
	if ( offset < 0 ) {
		offset = 0;
	}
	if ( offset == s->offset ) {
		return;
	}
	// the rows under the mouse are left as they stand (their scripts name their place: $row)
	for ( i = 0; i < s->menu->itemCount; i++ ) {
		itemDef_t *item = s->menu->items[i];

		if ( item->engineScroll == s && ( item->window.flags & WINDOW_MOUSEOVER ) ) {
			Item_MouseLeave( item );
			Item_SetMouseOver( item, qfalse );
		}
	}
	s->offset = offset;
	EngineScroll_Layout( s );
}

// A place whose rows all fail their cvar test (a group's alternatives, a Custom value's number row while
// Custom is not chosen) takes no room: the rows below it move up. Worked out as the menu is drawn, so a
// change of the cvars shows in the same frame. A hidden place's rows are placed nowhere (-1).
static void EngineScroll_Collapse( engineScroll_t *s ) {
	static int	map[MAX_MENUITEMS];
	int			i, count = 0;
	qboolean	changed = qfalse;

	if ( s->places <= 0 || s->places > MAX_MENUITEMS ) {
		return;
	}
	memset( map, 0, s->places * sizeof( map[0] ) );
	for ( i = 0; i < s->menu->itemCount; i++ ) {
		itemDef_t *item = s->menu->items[i];

		if ( item->engineScroll == s && item->engineRowMain && item->engineRowSlot >= 0 && item->engineRowSlot < s->places
			&& ( !( item->cvarFlags & ( CVAR_SHOW | CVAR_HIDE ) ) || Item_EnableShowViaCvar( item, CVAR_SHOW ) ) ) {
			map[item->engineRowSlot] = 1;
		}
	}
	for ( i = 0; i < s->places; i++ ) {
		map[i] = map[i] ? count++ : -1;
	}
	for ( i = 0; i < s->menu->itemCount; i++ ) {
		itemDef_t *item = s->menu->items[i];

		if ( item->engineScroll == s && item->engineRowSlot >= 0 && item->engineRowSlot < s->places
			&& item->engineRowPlace != map[item->engineRowSlot] ) {
			item->engineRowPlace = map[item->engineRowSlot];
			changed = qtrue;
		}
	}
	if ( !changed && count == s->count ) {
		return;
	}
	s->count = count;
	if ( s->offset > s->count - s->visible ) {
		s->offset = s->count - s->visible;
	}
	if ( s->offset < 0 ) {
		s->offset = 0;
	}
	EngineScroll_Layout( s );
}

// a row that takes the focus comes into view (Item_SetFocus)
static void EngineScroll_Reveal( itemDef_t *item ) {
	engineScroll_t *s = item->engineScroll;

	if ( item->engineRowPlace < s->offset ) {
		EngineScroll_Set( s, item->engineRowPlace );
	} else if ( item->engineRowPlace >= s->offset + s->visible ) {
		EngineScroll_Set( s, item->engineRowPlace - s->visible + 1 );
	}
}

// its rows are on show (a page of a tabbed menu hides its group)
static qboolean EngineScroll_Visible( const engineScroll_t *s ) {
	int i;

	for ( i = 0; i < s->menu->itemCount; i++ ) {
		if ( s->menu->items[i]->engineScroll == s && ( s->menu->items[i]->window.flags & WINDOW_VISIBLE ) ) {
			return qtrue;
		}
	}
	return qfalse;
}

// where its rows show, on the screen
static void EngineScroll_Rect( const engineScroll_t *s, rectDef_t *r ) {
	r->x = s->menu->window.rect.x + s->x;
	r->y = s->menu->window.rect.y + s->y;
	if ( s->menu->window.border != 0 ) {
		r->x += s->menu->window.borderSize;
		r->y += s->menu->window.borderSize;
	}
	r->w = s->w;
	r->h = ( s->visible - 1 ) * s->step + s->h;
}

// the mouse wheel over a list that has more rows than show: returns whether it took the key (Menu_HandleKey)
static qboolean EngineScroll_Wheel( menuDef_t *menu, int key ) {
	int i;

	for ( i = 0; i < engineScrollCount; i++ ) {
		engineScroll_t	*s = &engineScrolls[i];
		rectDef_t		r;
		itemDef_t		*focus = NULL;
		int				j;

		if ( s->menu != menu || s->count <= s->visible || !EngineScroll_Visible( s ) ) {
			continue;
		}
		EngineScroll_Rect( s, &r );
		if ( !Rect_ContainsPoint( &r, DC->cursorx, DC->cursory ) ) {
			continue;
		}
		EngineScroll_Set( s, s->offset + ( key == A_MWHEELUP ? -1 : 1 ) );
		Menu_HandleMouseMove( menu, DC->cursorx, DC->cursory );		// the row now under the mouse
		for ( j = 0; j < menu->itemCount; j++ ) {
			if ( menu->items[j]->window.flags & WINDOW_HASFOCUS ) {
				focus = menu->items[j];
			}
		}
		if ( focus && focus->engineScroll == s && !EngineScroll_Shows( focus ) ) {
			Menu_ClearFocus( menu );								// no key goes to a row that is not seen
		}
		return qtrue;
	}
	return qfalse;
}

// the bars of the menu's lists that were drawn this frame and have more rows than show (Menu_Paint)
static void EngineScroll_Paint( menuDef_t *menu ) {
	int i;

	for ( i = 0; i < engineScrollCount; i++ ) {
		engineScroll_t	*s = &engineScrolls[i];
		rectDef_t		r;
		vec4_t			color;
		float			thumb;

		if ( s->menu != menu || !s->painted ) {
			continue;
		}
		s->painted = qfalse;
		if ( s->count <= s->visible ) {
			continue;
		}
		EngineScroll_Rect( s, &r );
		Vector4Copy( s->color, color );
		color[3] = s->color[3] * 0.2f;
		DC->fillRect( r.x + r.w - 3, r.y, 2, r.h, color );
		color[3] = s->color[3] * 0.8f;
		thumb = r.h * s->visible / s->count;
		DC->fillRect( r.x + r.w - 3, r.y + ( r.h - thumb ) * s->offset / ( s->count - s->visible ), 2, thumb, color );
	}
}

// $row in a script of a template's row is the row's place as it shows now, 1 the first (Item_RunScript)
static void EngineRow_ScriptRow( itemDef_t *item, char *script ) {
	menuDef_t	*menu = (menuDef_t *)item->parent;
	char		*p;
	int			i, row = 0;

	// a menu's own script runs with an item of the stack that has nothing but its parent: only an
	// item of the menu is read
	if ( menu ) {
		for ( i = 0; i < menu->itemCount && menu->items[i] != item; i++ ) {
		}
		if ( i < menu->itemCount && item->engineScroll ) {
			row = item->engineRowPlace - item->engineScroll->offset + 1;
		}
	}
	if ( row < 0 || row > 999 ) {
		row = 0;
	}
	while ( ( p = strstr( script, "$row" ) ) != NULL ) {
		char	num[8];
		int		len;

		Com_sprintf( num, sizeof( num ), "%i", row );
		len = strlen( num );										// at most as long as "$row"
		memcpy( p, num, len );
		memmove( p + len, p + 4, strlen( p + 4 ) + 1 );
	}
}

static qboolean EngineRow_SameGroup( const itemDef_t *a, const itemDef_t *b ) {
	return a->window.group && b->window.group && a->window.group[0] && !Q_stricmp( a->window.group, b->window.group );
}

// the item of the menu that changes this setting where a template shows it (settingOverride)
static const itemDef_t *EngineRow_Override( const menuDef_t *menu, const itemDef_t *def ) {
	int i;

	for ( i = 0; i < menu->itemCount; i++ ) {
		const itemDef_t *it = menu->items[i];

		if ( it->engineOverride && it->window.name && !Q_stricmp( it->window.name, def->window.name ) ) {
			return it;
		}
	}
	return NULL;
}

// The menu's own items for this setting (an item of its name, or one that sets its cvar). Those of
// the template's group, on its page of a tabbed menu, give way to the list's row and are marked to
// be taken out; returns whether the menu has the setting elsewhere, where it stays: then the
// template leaves it out. So JK2's own rows on a page become rows of the list, and a setting that
// another page of the menu has is not shown twice.
static qboolean EngineRow_Elsewhere( menuDef_t *menu, const itemDef_t *tmpl, const itemDef_t *def ) {
	qboolean	elsewhere = qfalse;
	int			i;

	for ( i = 0; i < menu->itemCount; i++ ) {
		itemDef_t *it = menu->items[i];

		if ( it->engineRows || it->engineOverride || it->engineScroll ) {
			continue;
		}
		if ( !( it->window.name && !Q_stricmp( it->window.name, def->window.name ) )
			&& !( it->cvar && def->cvar && it->type != ITEM_TYPE_BUTTON && !Q_stricmp( it->cvar, def->cvar ) ) ) {
			continue;
		}
		if ( EngineRow_SameGroup( it, tmpl ) ) {
			it->engineDrop = qtrue;
		} else if ( !it->engineDrop ) {
			elsewhere = qtrue;
		}
	}
	return elsewhere;
}

// the rows of a template, at most maxItems; returns how many
static int EngineRows_Make( menuDef_t *menu, itemDef_t *tmpl, engineScroll_t *scroll, itemDef_t **rows, int maxItems ) {
	const char	*lastGroup = NULL;
	char		pages[256];
	char		*page, *next;
	int			i, j, count = 0, made = 0;

	EngineRows_Load();
	Q_strncpyz( pages, tmpl->engineRows, sizeof( pages ) );
	for ( page = pages; page && *page; page = next ) {
		next = strchr( page, ' ' );
		if ( next ) {
			*next++ = 0;
		}
		for ( i = 0; i < engineRowCount; i++ ) {
			const itemDef_t	*def = engineRows[i].def;
			const itemDef_t	*src;
			const char		*group = def->window.group && def->window.group[0] ? def->window.group : NULL;
			qboolean		same = group && lastGroup && !Q_stricmp( group, lastGroup );
			itemDef_t		*row;

			if ( Q_stricmp( engineRows[i].page, page ) || EngineRow_Placed( def->window.name ) ) {
				continue;
			}
			for ( j = 0; j < made && Q_stricmp( rows[j]->window.name, def->window.name ); j++ ) {
			}
			if ( j < made || EngineRow_Elsewhere( menu, tmpl, def ) ) {
				continue;
			}
			// a row of a group is one of alternatives for one place, told apart by a cvar that may change
			// while the game runs: its test decides as it is drawn. Any other row is left out now if its test fails
			if ( !group && ( def->cvarFlags & ( CVAR_SHOW | CVAR_HIDE ) ) && !Item_EnableShowViaCvar( (itemDef_t *)def, CVAR_SHOW ) ) {
				continue;									// as Item_Paint tests it
			}
			if ( made == maxItems ) {
				Com_Printf( S_COLOR_YELLOW "%s: menu %s is full: no row for %s\n", ENGINE_ROWS_FILE, menu->window.name, def->window.name );
				continue;
			}
			src = EngineRow_Override( menu, def );
			row = UI_Alloc( sizeof( itemDef_t ) );
			*row = *tmpl;									// the template's look
			row->engineRows = NULL;
			EngineRow_Apply( row, src ? src : def );
			row->engineScroll = scroll;
			row->engineRowPlace = same ? count - 1 : count++;
			row->engineRowSlot = row->engineRowPlace;
			row->engineRowMain = qtrue;
			lastGroup = group;
			rows[made++] = row;
			made += EngineRow_Buttons( menu, tmpl, row, rows + made, maxItems - made );
		}
	}
	scroll->count = scroll->places = count;
	return made;
}

// how many places the rows of these pages ("game audio") take, the alternatives of a group one
// (for the menu model: a list no longer than it needs)
int EngineRows_Places( const char *pageList ) {
	char		pages[256];
	char		*page, *next;
	const char	*lastGroup = NULL;
	int			i, count = 0;

	EngineRows_Load();
	Q_strncpyz( pages, pageList, sizeof( pages ) );
	for ( page = pages; page && *page; page = next ) {
		next = strchr( page, ' ' );
		if ( next ) {
			*next++ = 0;
		}
		for ( i = 0; i < engineRowCount; i++ ) {
			const itemDef_t	*def = engineRows[i].def;
			const char		*group = def->window.group && def->window.group[0] ? def->window.group : NULL;

			if ( Q_stricmp( engineRows[i].page, page ) ) {
				continue;
			}
			if ( !( group && lastGroup && !Q_stricmp( group, lastGroup ) ) ) {
				count++;
			}
			lastGroup = group;
		}
	}
	return count;
}

// Every template row of the menu becomes its rows, and the items that gave way to them or only
// changed them are taken out.
static void Menu_ExpandEngineRows( menuDef_t *menu ) {
	itemDef_t	*rows[MAX_MENUITEMS];
	int			firstScroll = engineScrollCount;
	int			i, j, count;

	for ( i = 0; i < menu->itemCount; i++ ) {
		itemDef_t		*tmpl = menu->items[i];
		engineScroll_t	*scroll;

		if ( !tmpl->engineRows ) {
			continue;
		}
		count = 0;
		if ( engineScrollCount == MAX_ENGINE_SCROLLS ) {
			Com_Printf( S_COLOR_YELLOW "menu %s: more than %i lists of the engine's settings\n", menu->window.name, MAX_ENGINE_SCROLLS );
		} else {
			scroll = &engineScrolls[engineScrollCount++];
			memset( scroll, 0, sizeof( *scroll ) );
			scroll->menu = menu;
			scroll->x = tmpl->window.rectClient.x;
			scroll->y = tmpl->window.rectClient.y;
			scroll->w = tmpl->window.rectClient.w;
			scroll->h = tmpl->window.rectClient.h;
			scroll->step = tmpl->engineRowStep;
			scroll->visible = tmpl->engineRowsMax > 0 ? tmpl->engineRowsMax : 1;
			Vector4Copy( tmpl->window.foreColor, scroll->color );
			count = EngineRows_Make( menu, tmpl, scroll, rows, MAX_MENUITEMS - menu->itemCount + 1 );
		}
		// the rows take the template's place, in order, so the keyboard goes through them in turn
		memmove( &menu->items[i + count], &menu->items[i + 1], ( menu->itemCount - i - 1 ) * sizeof( menu->items[0] ) );
		for ( j = 0; j < count; j++ ) {
			rows[j]->parent = menu;
			menu->items[i + j] = rows[j];
		}
		menu->itemCount += count - 1;
		i += count - 1;
	}
	for ( i = j = 0; i < menu->itemCount; i++ ) {
		if ( !menu->items[i]->engineDrop && !menu->items[i]->engineOverride ) {
			menu->items[j++] = menu->items[i];
		}
	}
	if ( j != menu->itemCount ) {
		menu->itemCount = j;
		menu->cursorItem = -1;
	}
	for ( i = firstScroll; i < engineScrollCount; i++ ) {
		EngineScroll_Layout( &engineScrolls[i] );
	}
}

// after a set of menus has loaded: their templates become rows
void Menus_ExpandEngineRows( void ) {
	int i;

	for ( i = 0; i < menuCount; i++ ) {
		Menu_ExpandEngineRows( &Menus[i] );
		Menu_UpdatePosition( &Menus[i] );
	}
}

/*
===============
The engine's pop-ups in the theme's look

The engine's pop-ups (screens of the menu model of role panel, ui/jk2mv/model/*.txt) are always the
engine's: one an update changes or adds shows whatever menus are installed, and a menu of the same name
that a theme brings gives way to it (Menus_GiveWay). A theme only says how they look, in a menu named
dialogStyle (its stylesheet's dialogStyle rule, ui_model.c; an older theme's ui/mvtheme/dialog.menu),
whose items are parts (dialogPart <part>). Each pop-up's items are marked
with what they are, and take the look of the style's part:
  screen       drawn first, its rect the screen's (a backdrop that dims what is behind)
  frame        drawn next, in the pop-up: x and y from its left and top edge, or when negative its
               right and bottom edge that far from the pop-up's; w and h as given, or when 0 or less
               the pop-up's width and height plus them; dialogMaxH <h>: at most that high, centred
  title        the title takes its look and place (the same rules); the text stays the engine's
  button       every button takes its font, size, colours and style, centred in its own place
  buttonframe  drawn behind every button, in the button's rect
  well         the back of a list or a picture takes its style, colours and border
  text         text takes its font, and its colour where the engine's is white
A pop-up's own frame (frame) and the glow behind its buttons (buttonback) are taken out, and it takes
the style's focus, disabled and outline colours and focus plate; the style's onOpen runs before the
pop-up's own, the word thisMenu in it the pop-up's name. Where everything is, how big and what it does
stays the engine's. A setting's buttons in the settings list (rowButton) look as its buttons.
===============
*/
static const char *dialogPartNames[] = { "", "frame", "title", "buttonback", "button", "well", "text", "screen", "buttonframe", NULL };

qboolean ItemParse_dialogPart( itemDef_t *item, int handle ) {
	const char	*name;
	int			i;

	if ( !PC_String_Parse( handle, &name ) ) {
		return qfalse;
	}
	if ( !Q_stricmp( name, "none" ) ) {				// (a theme's: not a part, left as its rules make it)
		item->dialogPart = 0;
		return qtrue;
	}
	for ( i = 1; dialogPartNames[i]; i++ ) {
		if ( !Q_stricmp( name, dialogPartNames[i] ) ) {
			item->dialogPart = i;
			return qtrue;
		}
	}
	Com_Printf( S_COLOR_YELLOW "unknown dialogPart %s\n", name );
	return qtrue;
}

qboolean ItemParse_dialogMaxH( itemDef_t *item, int handle ) {
	return PC_Float_Parse( handle, &item->dialogMaxH );
}

static const menuDef_t *DialogStyle_Menu( void ) {
	return Menus_FindByName( "dialogStyle" );
}

// the style's first part of this kind
static const itemDef_t *DialogStyle_Part( int part ) {
	const menuDef_t	*style = DialogStyle_Menu();
	int				i;

	for ( i = 0; style && i < style->itemCount; i++ ) {
		if ( style->items[i]->dialogPart == part ) {
			return style->items[i];
		}
	}
	return NULL;
}

// where a part goes in a pop-up, in the pop-up
static void DialogStyle_Place( const itemDef_t *part, const menuDef_t *menu, rectDef_t *r ) {
	const rectDef_t	*p = &part->window.rectClient;
	float			w = menu->window.rect.w, h = menu->window.rect.h;

	if ( part->dialogPart == DIALOG_SCREEN ) {			// the screen's, from the pop-up's corner
		*r = *p;
		r->x -= menu->window.rect.x + ( menu->window.border ? menu->window.borderSize : 0 );
		r->y -= menu->window.rect.y + ( menu->window.border ? menu->window.borderSize : 0 );
		return;
	}
	r->w = p->w > 0 ? p->w : w + p->w;
	r->h = p->h > 0 ? p->h : h + p->h;
	r->x = p->x >= 0 ? p->x : w + p->x - r->w;
	r->y = p->y >= 0 ? p->y : h + p->y - r->h;
	if ( part->dialogMaxH > 0 && r->h > part->dialogMaxH ) {
		r->y += ( r->h - part->dialogMaxH ) / 2;
		r->h = part->dialogMaxH;
	}
}

// a part's look onto an item: style, picture, colours, border, font
static void DialogStyle_Look( itemDef_t *item, const itemDef_t *part ) {
	item->window.style = part->window.style;
	item->window.background = part->window.background;
	item->window.border = part->window.border;
	item->window.borderSize = part->window.borderSize;
	Vector4Copy( part->window.backColor, item->window.backColor );
	Vector4Copy( part->window.foreColor, item->window.foreColor );
	Vector4Copy( part->window.borderColor, item->window.borderColor );
	item->iMenuFont = part->iMenuFont;
	item->textscale = part->textscale;
	item->textStyle = part->textStyle;
}

// a part of the style as an item of the pop-up, its border on r (an item with a border is drawn that
// far right and down of its rect: Item_SetScreenCoords)
static itemDef_t *DialogStyle_Copy( const itemDef_t *part, menuDef_t *menu, const rectDef_t *r ) {
	itemDef_t *it = UI_Alloc( sizeof( itemDef_t ) );

	*it = *part;
	it->parent = menu;
	it->dialogPart = -part->dialogPart;					// made by the style: not a part of the menu's own
	it->window.rectClient = *r;
	if ( it->window.border ) {
		it->window.rectClient.x -= it->window.borderSize;
		it->window.rectClient.y -= it->window.borderSize;
	}
	it->window.flags |= WINDOW_DECORATION | WINDOW_VISIBLE;
	return it;
}

// the style onto one pop-up, if it has marked items
static void Menu_ApplyDialogStyle( menuDef_t *menu, const menuDef_t *style ) {
	itemDef_t		*items[MAX_MENUITEMS];
	const itemDef_t	*title = DialogStyle_Part( DIALOG_TITLE );
	const itemDef_t	*button = DialogStyle_Part( DIALOG_BUTTON );
	const itemDef_t	*buttonFrame = DialogStyle_Part( DIALOG_BUTTONFRAME );
	const itemDef_t	*well = DialogStyle_Part( DIALOG_WELL );
	const itemDef_t	*text = DialogStyle_Part( DIALOG_TEXT );
	int				i, n = 0;

	if ( menu->modelDefaultLook ) {
		return;				// a screen of the menu model in the default look: the engine's own, as the look made it
	}
	for ( i = 0; i < menu->itemCount && menu->items[i]->dialogPart <= 0; i++ ) {
	}
	if ( i == menu->itemCount ) {
		return;
	}
	// the backdrop and the frame, under everything
	for ( i = 0; i < style->itemCount && n < MAX_MENUITEMS; i++ ) {
		const itemDef_t	*part = style->items[i];
		rectDef_t		r;

		if ( ( part->dialogPart == DIALOG_SCREEN || part->dialogPart == DIALOG_FRAME ) && !menu->dialogPage ) {
			DialogStyle_Place( part, menu, &r );
			items[n++] = DialogStyle_Copy( part, menu, &r );
		}
	}
	for ( i = 0; i < menu->itemCount && n < MAX_MENUITEMS; i++ ) {
		itemDef_t *it = menu->items[i];

		if ( it->dialogPart < 0 ) {
			continue;										// the style's, of a load before
		}
		switch ( it->dialogPart ) {
		case DIALOG_FRAME:
		case DIALOG_BUTTONBACK:
			continue;
		case DIALOG_TITLE:
			if ( title && !menu->dialogPage ) {
				DialogStyle_Look( it, title );
				DialogStyle_Place( title, menu, &it->window.rectClient );
				it->textalignment = title->textalignment;
				it->textalignx = title->textalignx;
				it->textaligny = title->textaligny;
			}
			break;
		case DIALOG_BUTTON:
			if ( buttonFrame && n < MAX_MENUITEMS - 1 ) {
				itemDef_t *frame = DialogStyle_Copy( buttonFrame, menu, &it->window.rectClient );

				frame->cvarTest = it->cvarTest;					// shown when its button is (showCvar, hideCvar)
				frame->enableCvar = it->enableCvar;
				frame->hideWhenCvar = it->hideWhenCvar;
				frame->hideWhenValues = it->hideWhenValues;
				frame->cvarFlags = it->cvarFlags & ( CVAR_SHOW | CVAR_HIDE );
				items[n++] = frame;
			}
			if ( button ) {
				DialogStyle_Button( it, button );
			}
			break;
		case DIALOG_WELL:
			if ( well ) {
				int		font = it->iMenuFont;
				float	scale = it->textscale;
				vec4_t	fore;

				Vector4Copy( it->window.foreColor, fore );
				DialogStyle_Look( it, well );
				it->iMenuFont = font;
				it->textscale = scale;
				Vector4Copy( fore, it->window.foreColor );
			}
			break;
		case DIALOG_TEXT:
			if ( text ) {
				it->iMenuFont = text->iMenuFont;
				if ( it->window.foreColor[0] == 1 && it->window.foreColor[1] == 1 && it->window.foreColor[2] == 1 ) {
					VectorCopy( text->window.foreColor, it->window.foreColor );
					it->window.foreColor[3] *= text->window.foreColor[3];
				}
			}
			break;
		}
		items[n++] = it;
	}
	memcpy( menu->items, items, n * sizeof( items[0] ) );
	menu->itemCount = n;
	menu->cursorItem = -1;
	// the style's onOpen, before the pop-up's own, thisMenu in it the pop-up's name
	if ( style->onOpen && style->onOpen[0] && menu->window.name ) {
		char		script[2048];
		const char	*s = style->onOpen;
		int			len = 0;

		while ( *s && len < (int)sizeof( script ) - 1 ) {
			if ( !Q_strncmp( s, "thisMenu", 8 ) ) {
				Q_strncpyz( script + len, menu->window.name, sizeof( script ) - len );
				len += strlen( script + len );
				s += 8;
			} else {
				script[len++] = *s++;
			}
		}
		script[len] = 0;
		menu->onOpen = String_Alloc( va( "%s %s", script, menu->onOpen ? menu->onOpen : "" ) );
	}
	Vector4Copy( style->focusColor, menu->focusColor );
	Vector4Copy( style->disableColor, menu->disableColor );
	Vector4Copy( style->window.outlineColor, menu->window.outlineColor );
	menu->focusPlate = style->focusPlate;
	Menu_UpdatePosition( menu );
}

// after a set of menus has loaded, the engine's pop-ups among them included
void Menus_ApplyDialogStyle( void ) {
	const menuDef_t	*style = DialogStyle_Menu();
	int				i;

	if ( !style ) {
		return;
	}
	for ( i = 0; i < menuCount; i++ ) {
		if ( &Menus[i] != style ) {
			Menu_ApplyDialogStyle( &Menus[i], style );
		}
	}
}

// the menus from first on are the engine's: a menu loaded before them with one of their names gives way
void Menus_GiveWay( int first ) {
	int i, j;

	for ( i = first; i < menuCount; i++ ) {
		for ( j = 0; j < first; j++ ) {
			if ( Menus[i].window.name && Menus[j].window.name && Menus[j].window.name[0]
				&& !Q_stricmp( Menus[j].window.name, Menus[i].window.name ) ) {
				Com_Printf( "menu %s: the engine's own in place of the menus'\n", Menus[i].window.name );
				Menus[j].window.name = "";
				Menus[j].window.flags &= ~( WINDOW_VISIBLE | WINDOW_HASFOCUS );
			}
		}
	}
}

void Menu_PostParse(menuDef_t *menu) {
	if (menu == NULL) {
		return;
	}
	if (menu->fullScreen) {
		menu->window.rect.x = 0;
		menu->window.rect.y = 0;
		menu->window.rect.w = 640;
		menu->window.rect.h = 480;
	}
	Menu_UpdatePosition(menu);
}

itemDef_t *Menu_ClearFocus(menuDef_t *menu) {
  int i;
  itemDef_t *ret = NULL;

  if (menu == NULL) {
    return NULL;
  }

  for (i = 0; i < menu->itemCount; i++) {
    if (menu->items[i]->window.flags & WINDOW_HASFOCUS) {
      ret = menu->items[i];
    } 
    menu->items[i]->window.flags &= ~WINDOW_HASFOCUS;
    if (menu->items[i]->leaveFocus) {
      Item_RunScript(menu->items[i], menu->items[i]->leaveFocus);
    }
  }
 
  return ret;
}

qboolean IsVisible(int flags) {
  return (flags & WINDOW_VISIBLE && !(flags & WINDOW_FADINGOUT));
}

qboolean Rect_ContainsPoint(rectDef_t *rect, float x, float y) {
  if (rect) {
    if (x > rect->x && x < rect->x + rect->w && y > rect->y && y < rect->y + rect->h) {
      return qtrue;
    }
  }
  return qfalse;
}

int Menu_ItemsMatchingGroup(menuDef_t *menu, const char *name) {
  int i;
  int count = 0;
  for (i = 0; i < menu->itemCount; i++) {
    if (Q_stricmp(menu->items[i]->window.name, name) == 0 || (menu->items[i]->window.group && Q_stricmp(menu->items[i]->window.group, name) == 0)) {
      count++;
    } 
  }
  return count;
}

itemDef_t *Menu_GetMatchingItemByNumber(menuDef_t *menu, int index, const char *name) {
  int i;
  int count = 0;
  for (i = 0; i < menu->itemCount; i++) {
    if (Q_stricmp(menu->items[i]->window.name, name) == 0 || (menu->items[i]->window.group && Q_stricmp(menu->items[i]->window.group, name) == 0)) {
      if (count == index) {
        return menu->items[i];
      }
      count++;
    } 
  }
  return NULL;
}

qboolean Script_SetColor ( itemDef_t *item, const char **args )
{
	const char *name;
	int i;
	float f;
	vec4_t *out;
	
	// expecting type of color to set and 4 args for the color
	if (String_Parse(args, &name)) 
	{
		out = NULL;
		if (Q_stricmp(name, "backcolor") == 0) 
		{
			out = &item->window.backColor;
			item->window.flags |= WINDOW_BACKCOLORSET;
		} 
		else if (Q_stricmp(name, "forecolor") == 0) 
		{
			out = &item->window.foreColor;
			item->window.flags |= WINDOW_FORECOLORSET;
		} 
		else if (Q_stricmp(name, "bordercolor") == 0) 
		{
			out = &item->window.borderColor;
		}

		if (out) 
		{
			for (i = 0; i < 4; i++) 
			{
				if (!Float_Parse(args, &f)) 
				{
					return qtrue;
				}
			(*out)[i] = f;
			}
		}
	}

	return qtrue;
}

qboolean Script_SetAsset(itemDef_t *item, const char **args)
{
	const char *name;
	// expecting name to set asset to
	if (String_Parse(args, &name)) 
	{
		// check for a model 
		if (item->type == ITEM_TYPE_MODEL) 
		{
		}
	}
	return qtrue;
}

qboolean Script_SetBackground(itemDef_t *item, const char **args)
{
	const char *name;
	// expecting name to set asset to
	if (String_Parse(args, &name)) 
	{
		item->window.background = DC->registerShaderNoMip(name);
	}
	return qtrue;
}


itemDef_t *Menu_FindItemByName(menuDef_t *menu, const char *p) {
  int i;
  if (menu == NULL || p == NULL) {
    return NULL;
  }

  for (i = 0; i < menu->itemCount; i++) {
    if (Q_stricmp(p, menu->items[i]->window.name) == 0) {
      return menu->items[i];
    }
  }

  return NULL;
}

qboolean Script_SetTeamColor(itemDef_t *item, const char **args)
{
	if (DC->getTeamColor) 
	{
		int i;
		vec4_t color;
		DC->getTeamColor(&color);
		for (i = 0; i < 4; i++) 
		{
			item->window.backColor[i] = color[i];
		}
	}
	return qtrue;
}

qboolean Script_SetItemColor(itemDef_t *item, const char **args)
{
	const char *itemname;
	const char *name;
	vec4_t color;
	int i;
	vec4_t *out;

	// expecting type of color to set and 4 args for the color
	if (String_Parse(args, &itemname) && String_Parse(args, &name)) 
	{
		itemDef_t	*item2;
		int			j;
		int			count = Menu_ItemsMatchingGroup(item->parent, itemname);

		if (!Color_Parse(args, &color)) 
		{
			return qtrue;
		}

		for (j = 0; j < count; j++) 
		{
			item2 = Menu_GetMatchingItemByNumber(item->parent, j, itemname);
			if (item2 != NULL) 
			{
				out = NULL;
				if (Q_stricmp(name, "backcolor") == 0) 
				{
					out = &item2->window.backColor;
				} 
				else if (Q_stricmp(name, "forecolor") == 0) 
				{
					out = &item2->window.foreColor;
					item2->window.flags |= WINDOW_FORECOLORSET;
				} 
				else if (Q_stricmp(name, "bordercolor") == 0) 
				{
					out = &item2->window.borderColor;
				}

				if (out) 
				{
					for (i = 0; i < 4; i++) 
					{
						(*out)[i] = color[i];
					}
				}
			}
		}
	}

	return qtrue;
}

qboolean Script_SetItemRect(itemDef_t *item, const char **args)
{
	const char *itemname;
	rectDef_t *out;
	rectDef_t rect;

	// expecting type of color to set and 4 args for the color
	if (String_Parse(args, &itemname)) 
	{
		itemDef_t *item2;
		int j;
		int count = Menu_ItemsMatchingGroup(item->parent, itemname);

		if (!Rect_Parse(args, &rect)) 
		{
			return qtrue;
		}

		for (j = 0; j < count; j++) 
		{
			item2 = Menu_GetMatchingItemByNumber(item->parent, j, itemname);
			if (item2 != NULL) 
			{
				out = &item2->window.rect;

				if (out) 
				{
					item2->window.rect.x = rect.x;
					item2->window.rect.y = rect.y;
					item2->window.rect.w = rect.w;
					item2->window.rect.h = rect.h;					
				}
			}
		}
	}
	return qtrue;
}


void Menu_ShowItemByName(menuDef_t *menu, const char *p, qboolean bShow) {
	itemDef_t *item;
	int i;
	int count = Menu_ItemsMatchingGroup(menu, p);
	for (i = 0; i < count; i++) {
		item = Menu_GetMatchingItemByNumber(menu, i, p);
		if (item != NULL) {
			if (bShow) {
				item->window.flags |= WINDOW_VISIBLE;
			} else {
				item->window.flags &= ~WINDOW_VISIBLE;
				// stop cinematics playing in the window
				if (item->window.cinematic >= 0) {
					DC->stopCinematic(item->window.cinematic);
					item->window.cinematic = -1;
				}
			}
		}
	}
}

void Menu_FadeItemByName(menuDef_t *menu, const char *p, qboolean fadeOut) {
  itemDef_t *item;
  int i;
  int count = Menu_ItemsMatchingGroup(menu, p);
  for (i = 0; i < count; i++) {
    item = Menu_GetMatchingItemByNumber(menu, i, p);
    if (item != NULL) {
      if (fadeOut) {
        item->window.flags |= (WINDOW_FADINGOUT | WINDOW_VISIBLE);
        item->window.flags &= ~WINDOW_FADINGIN;
      } else {
        item->window.flags |= (WINDOW_VISIBLE | WINDOW_FADINGIN);
        item->window.flags &= ~WINDOW_FADINGOUT;
      }
    }
  }
}

menuDef_t *Menus_FindByName(const char *p) {
  int i;
  for (i = 0; i < menuCount; i++) {
    if (Q_stricmp(Menus[i].window.name, p) == 0) {
      return &Menus[i];
    } 
  }
  return NULL;
}

void Menus_ShowByName(const char *p) {
	menuDef_t *menu = Menus_FindByName(p);
	if (menu) {
		Menus_Activate(menu);
	}
}

void Menus_OpenByName(const char *p) {
  Menus_ActivateByName(p);
}

static void Menu_RunCloseScript(menuDef_t *menu) {
	if (menu && menu->window.flags & WINDOW_VISIBLE && menu->onClose) {
		itemDef_t item;
    item.parent = menu;
    Item_RunScript(&item, menu->onClose);
	}
}

void Menus_CloseByName ( const char *p )
{
	menuDef_t *menu = Menus_FindByName(p);
	
	// If the menu wasnt found just exit
	if (menu == NULL) 
	{
		return;
	}

	// Run the close script for the menu
	Menu_RunCloseScript(menu);

	// If this window had the focus then take it away
	if ( menu->window.flags & WINDOW_HASFOCUS )
	{	
		// If there is something still in the open menu list then
		// set it to have focus now
		if ( openMenuCount )
		{
			// Subtract one from the open menu count to prepare to
			// remove the top menu from the list
			openMenuCount -= 1;

			// Set the top menu to have focus now
			menuStack[openMenuCount]->window.flags |= WINDOW_HASFOCUS;

			// Remove the top menu from the list
			menuStack[openMenuCount] = NULL;
		}
	}

	// Window is now invisible and doenst have focus
	menu->window.flags &= ~(WINDOW_VISIBLE | WINDOW_HASFOCUS);
}

int FPMessageTime = 0;

void Menus_CloseAll() 
{
	int i;
	
	g_waitingForKey = qfalse;
	
	for (i = 0; i < menuCount; i++) 
	{
		Menu_RunCloseScript ( &Menus[i] );
		Menus[i].window.flags &= ~(WINDOW_HASFOCUS | WINDOW_VISIBLE);
	}

	// Clear the menu stack
	openMenuCount = 0;

	FPMessageTime = 0;
}

qboolean Script_Show(itemDef_t *item, const char **args)
{
	const char *name;
	if (String_Parse(args, &name)) 
	{
		Menu_ShowItemByName(item->parent, name, qtrue);
	}
	return qtrue;
}

qboolean Script_Hide(itemDef_t *item, const char **args)
{
	const char *name;
	if (String_Parse(args, &name)) 
	{
		Menu_ShowItemByName(item->parent, name, qfalse);
	}
	return qtrue;
}

qboolean Script_FadeIn(itemDef_t *item, const char **args)
{
	const char *name;
	if (String_Parse(args, &name)) 
	{
		Menu_FadeItemByName(item->parent, name, qfalse);
	}

	return qtrue;
}

qboolean Script_FadeOut(itemDef_t *item, const char **args)
{
	const char *name;
	if (String_Parse(args, &name)) 
	{
		Menu_FadeItemByName(item->parent, name, qtrue);
	}
	return qtrue;
}

qboolean Script_Open(itemDef_t *item, const char **args)
{
	const char *name;
	if (String_Parse(args, &name)) 
	{
		Menus_OpenByName(name);
	}
	return qtrue;
}

qboolean Script_Close(itemDef_t *item, const char **args)
{
	const char *name;
	if (String_Parse(args, &name)) 
	{
		if (Q_stricmp(name, "all") == 0)
		{
			Menus_CloseAll();
		}
		else
		{
			Menus_CloseByName(name);
		}
	}
	return qtrue;
}

void Menu_TransitionItemByName(menuDef_t *menu, const char *p, rectDef_t rectFrom, rectDef_t rectTo, int time, float amt) {
  itemDef_t *item;
  int i;
  int count = Menu_ItemsMatchingGroup(menu, p);
  for (i = 0; i < count; i++) {
    item = Menu_GetMatchingItemByNumber(menu, i, p);
    if (item != NULL) {
      item->window.flags |= (WINDOW_INTRANSITION | WINDOW_VISIBLE);
      item->window.offsetTime = time;
			memcpy(&item->window.rectClient, &rectFrom, sizeof(rectDef_t));
			memcpy(&item->window.rectEffects, &rectTo, sizeof(rectDef_t));
			item->window.rectEffects2.x = fabs(rectTo.x - rectFrom.x) / amt;
			item->window.rectEffects2.y = fabs(rectTo.y - rectFrom.y) / amt;
			item->window.rectEffects2.w = fabs(rectTo.w - rectFrom.w) / amt;
			item->window.rectEffects2.h = fabs(rectTo.h - rectFrom.h) / amt;
      Item_UpdatePosition(item);
    }
  }
}

#define MAX_DEFERRED_SCRIPT		2048

char		ui_deferredScript [ MAX_DEFERRED_SCRIPT ];
itemDef_t*	ui_deferredScriptItem = NULL;

/*
=================
Script_Defer

Defers the rest of the script based on the defer condition.  The deferred
portion of the script can later be run with the "rundeferred"
=================
*/
qboolean Script_Defer ( itemDef_t* item, const char **args )
{
	// Should the script be deferred?
	if ( DC->deferScript ( args ) )
	{
		// Need the item the script was being run on
		ui_deferredScriptItem = item;

		// Save the rest of the script
		Q_strncpyz ( ui_deferredScript, *args, MAX_DEFERRED_SCRIPT );

		// No more running
		return qfalse;
	}

	// Keep running the script, its ok
	return qtrue;
}

/*
=================
Script_RunDeferred

Runs the last deferred script, there can only be one script deferred at a 
time so be careful of recursion
=================
*/
qboolean Script_RunDeferred ( itemDef_t* item, const char **args )
{
	// Make sure there is something to run.
	if ( !ui_deferredScript[0] || !ui_deferredScriptItem )
	{
		return qtrue;
	}

	// Run the deferred script now
	Item_RunScript ( ui_deferredScriptItem, ui_deferredScript );

	return qtrue;
}

qboolean Script_Transition(itemDef_t *item, const char **args)
{
	const char *name;
	rectDef_t rectFrom, rectTo;
	int time;
	float amt;

	if (String_Parse(args, &name)) 
	{
	    if ( Rect_Parse(args, &rectFrom) && Rect_Parse(args, &rectTo) && Int_Parse(args, &time) && Float_Parse(args, &amt)) 
		{
			Menu_TransitionItemByName(item->parent, name, rectFrom, rectTo, time, amt);
		}
	}

	return qtrue;
}

void Menu_OrbitItemByName(menuDef_t *menu, const char *p, float x, float y, float cx, float cy, int time) 
{
  itemDef_t *item;
  int i;
  int count = Menu_ItemsMatchingGroup(menu, p);
  for (i = 0; i < count; i++) {
    item = Menu_GetMatchingItemByNumber(menu, i, p);
    if (item != NULL) {
      item->window.flags |= (WINDOW_ORBITING | WINDOW_VISIBLE);
      item->window.offsetTime = time;
      item->window.rectEffects.x = cx;
      item->window.rectEffects.y = cy;
      item->window.rectClient.x = x;
      item->window.rectClient.y = y;
      Item_UpdatePosition(item);
    }
  }
}

qboolean Script_Orbit(itemDef_t *item, const char **args)
{
	const char *name;
	float cx, cy, x, y;
	int time;

	if (String_Parse(args, &name)) 
	{
		if ( Float_Parse(args, &x) && Float_Parse(args, &y) && Float_Parse(args, &cx) && Float_Parse(args, &cy) && Int_Parse(args, &time) ) 
		{
			Menu_OrbitItemByName(item->parent, name, x, y, cx, cy, time);
		}
	}

	return qtrue;
}

qboolean Script_SetFocus(itemDef_t *item, const char **args)
{
  const char *name;
  itemDef_t *focusItem;

  if (String_Parse(args, &name)) {
    focusItem = Menu_FindItemByName(item->parent, name);
    if (focusItem && !(focusItem->window.flags & WINDOW_DECORATION) && !(focusItem->window.flags & WINDOW_HASFOCUS)) {
      Menu_ClearFocus(item->parent);
      focusItem->window.flags |= WINDOW_HASFOCUS;
      if (focusItem->onFocus) {
        Item_RunScript(focusItem, focusItem->onFocus);
      }
      if (DC->Assets.itemFocusSound) {
        DC->startLocalSound( DC->Assets.itemFocusSound, CHAN_LOCAL_SOUND );
      }
    }
  }

	return qtrue;
}

qboolean Script_SetPlayerModel(itemDef_t *item, const char **args)
{
	const char *name;
	if (String_Parse(args, &name)) 
	{
		DC->setCVar("team_model", name);
	}

	return qtrue;
}

qboolean Script_SetPlayerHead(itemDef_t *item, const char **args)
{
	const char *name;
	if (String_Parse(args, &name)) 
	{
		DC->setCVar("team_headmodel", name);
	}
	return qtrue;
}

qboolean Script_SetCvar(itemDef_t *item, const char **args)
{
	const char *cvar, *val;
	if (String_Parse(args, &cvar) && String_Parse(args, &val)) 
	{
		DC->setCVar(cvar, val);
	}
	return qtrue;
}

qboolean Script_SetCvarToCvar(itemDef_t *item, const char **args) {
	const char *cvar, *val;
	if (String_Parse(args, &cvar) && String_Parse(args, &val)) {
		char cvarBuf[1024];
		DC->getCVarString(val, cvarBuf, sizeof(cvarBuf));
		DC->setCVar(cvar, cvarBuf);
	}
	return qtrue;
}

qboolean Script_Exec(itemDef_t *item, const char **args) {
	const char *val;
	if (String_Parse(args, &val)) {
		DC->executeText(EXEC_APPEND, va("%s ; ", val));
	}
	return qtrue;
}

qboolean Script_Play(itemDef_t *item, const char **args) {
	const char *val;
	if (String_Parse(args, &val)) {
		DC->startLocalSound(DC->registerSound(val), CHAN_AUTO);
	}
	return qtrue;
}

qboolean Script_playLooped(itemDef_t *item, const char **args) {
	const char *val;
	if (String_Parse(args, &val)) {
		DC->stopBackgroundTrack();
		DC->startBackgroundTrack(val, val, qfalse);
	}
	return qtrue;
}


commandDef_t commandList[] =
{
  {"fadein", &Script_FadeIn},                   // group/name
  {"fadeout", &Script_FadeOut},                 // group/name
  {"show", &Script_Show},                       // group/name
  {"hide", &Script_Hide},                       // group/name
  {"setcolor", &Script_SetColor},               // works on this
  {"open", &Script_Open},                       // nenu
  {"close", &Script_Close},                     // menu
  {"setasset", &Script_SetAsset},               // works on this
  {"setbackground", &Script_SetBackground},     // works on this
  {"setitemcolor", &Script_SetItemColor},       // group/name
  {"setitemrect", &Script_SetItemRect},			// group/name
  {"setteamcolor", &Script_SetTeamColor},       // sets this background color to team color
  {"setfocus", &Script_SetFocus},               // sets focus
  {"setplayermodel", &Script_SetPlayerModel},   // sets model
  {"setplayerhead", &Script_SetPlayerHead},     // sets head
  {"transition", &Script_Transition},           // group/name
  {"setcvar", &Script_SetCvar},					// name
  {"setcvartocvar", &Script_SetCvarToCvar},     // name
  {"exec", &Script_Exec},						// group/name
  {"play", &Script_Play},						// group/name
  {"playlooped", &Script_playLooped},           // group/name
  {"orbit", &Script_Orbit},                     // group/name
  {"defer",			&Script_Defer},				// 
  {"rundeferred",	&Script_RunDeferred},		//
};

int scriptCommandCount = sizeof(commandList) / sizeof(commandDef_t);


void Item_RunScript(itemDef_t *item, const char *s) 
{
	char script[2048];
	const char *p;
	int i;
	qboolean bRan;
	
	script[0] = 0;
	
	if (item && s && s[0]) 
	{
		Q_strcat(script, 2048, s);
		if ( strstr( script, "$row" ) ) {
			EngineRow_ScriptRow( item, script );		// a template's row: its place
		}
		p = script;
		
		while (1) 
		{
			const char *command;

			// expect command then arguments, ; ends command, NULL ends script
			if (!String_Parse(&p, &command)) 
			{
				return;
			}

			if (command[0] == ';' && command[1] == '\0') 
			{
				continue;
			}

			bRan = qfalse;
			for (i = 0; i < scriptCommandCount; i++) 
			{
				if (Q_stricmp(command, commandList[i].name) == 0) 
				{
					// Allow a script command to stop processing the script
					if ( !commandList[i].handler(item, &p) )
					{
						return;
					}

					bRan = qtrue;
					break;
				}
			}

			// not in our auto list, pass to handler
			if (!bRan) 
			{
				DC->runScript(&p);
			}
		}
	}
}


qboolean Item_EnableShowViaCvar(itemDef_t *item, int flag) {
  char script[2048];
  const char *p;
	if ( item && flag == CVAR_SHOW && item->hideWhenCvar && item->hideWhenValues ) {
		// hideWhen: hidden while another cvar has one of these values, whatever its cvarTest says
		char		value[256];
		const char	*val;

		DC->getCVarString( item->hideWhenCvar, value, sizeof( value ) );
		Q_strncpyz( script, item->hideWhenValues, sizeof( script ) );
		p = script;
		while ( String_Parse( &p, &val ) ) {
			if ( !( val[0] == ';' && val[1] == '\0' ) && !Q_stricmp( value, val ) ) {
				return qfalse;
			}
		}
	}
  if (item && item->enableCvar && *item->enableCvar && item->cvarTest && *item->cvarTest) {
		char buff[2048];
	  DC->getCVarString(item->cvarTest, buff, sizeof(buff));

    Q_strncpyz(script, item->enableCvar, 2048);
    p = script;
    while (1) {
      const char *val;
      // expect value then ; or NULL, NULL ends list
      if (!String_Parse(&p, &val)) {
				return (item->cvarFlags & flag) ? qfalse : qtrue;
      }

      if (val[0] == ';' && val[1] == '\0') {
        continue;
      }

			// enable it if any of the values are true
			if (item->cvarFlags & flag) {
        if (Q_stricmp(buff, val) == 0) {
					return qtrue;
				}
			} else {
				// disable it if any of the values are true
        if (Q_stricmp(buff, val) == 0) {
					return qfalse;
				}
			}

    }
		return (item->cvarFlags & flag) ? qfalse : qtrue;
  }
	return qtrue;
}


static qboolean focusQuiet;		// Menu_FocusUnderMouse: the focus moves without the focus sound

// will optionaly set focus to this item 
qboolean Item_SetFocus(itemDef_t *item, float x, float y) {
	int i;
	itemDef_t *oldFocus;
	sfxHandle_t *sfx = &DC->Assets.itemFocusSound;
	qboolean playSound = qfalse;
	menuDef_t *parent; // bk001206: = (menuDef_t*)item->parent;
	// sanity check, non-null, not a decoration and does not already have the focus
	if (item == NULL || item->window.flags & WINDOW_DECORATION || item->window.flags & WINDOW_HASFOCUS || !(item->window.flags & WINDOW_VISIBLE)) {
		return qfalse;
	}

	// bk001206 - this can be NULL.
	parent = (menuDef_t*)item->parent; 
      
	// items can be enabled and disabled based on cvars
	if (item->cvarFlags & (CVAR_ENABLE | CVAR_DISABLE) && !Item_EnableShowViaCvar(item, CVAR_ENABLE)) {
		return qfalse;
	}

	if (item->cvarFlags & (CVAR_SHOW | CVAR_HIDE) && !Item_EnableShowViaCvar(item, CVAR_SHOW)) {
		return qfalse;
	}

	if ( item->engineScroll ) {
		EngineScroll_Reveal( item );					// a row of a scrolling list comes into view
	}

	oldFocus = Menu_ClearFocus(item->parent);

	if (item->type == ITEM_TYPE_TEXT) {
		rectDef_t r;
		r = item->textRect;
		r.y -= r.h;
		if (Rect_ContainsPoint(&r, x, y)) {
			item->window.flags |= WINDOW_HASFOCUS;
			if (item->focusSound) {
				sfx = &item->focusSound;
			}
			playSound = qtrue;
		} else {
			if (oldFocus) {
				oldFocus->window.flags |= WINDOW_HASFOCUS;
				if (oldFocus->onFocus) {
					Item_RunScript(oldFocus, oldFocus->onFocus);
				}
			}
		}
	} else {
	    item->window.flags |= WINDOW_HASFOCUS;
		if (item->onFocus) {
			Item_RunScript(item, item->onFocus);
		}
		if (item->focusSound) {
			sfx = &item->focusSound;
		}
		playSound = qtrue;
	}

	if (playSound && sfx && !focusQuiet) {
		DC->startLocalSound( *sfx, CHAN_LOCAL_SOUND );
	}

	for (i = 0; i < parent->itemCount; i++) {
		if (parent->items[i] == item) {
			parent->cursorItem = i;
			break;
		}
	}

	return qtrue;
}

int Item_TextScroll_MaxScroll ( itemDef_t *item ) 
{
	textScrollDef_t *scrollPtr = (textScrollDef_t*)item->typeData;
	
	int count = scrollPtr->iLineCount;
	int max   = count - (int)(item->window.rect.h / scrollPtr->lineHeight) + 1;

	if (max < 0) 
	{
		return 0;
	}

	return max;
}

int Item_TextScroll_ThumbPosition ( itemDef_t *item ) 
{
	float max, pos, size;
	textScrollDef_t *scrollPtr = (textScrollDef_t*)item->typeData;

	max  = Item_TextScroll_MaxScroll ( item );
	size = item->window.rect.h - (SCROLLBAR_SIZE * 2) - 2;

	if (max > 0) 
	{
		pos = (size-SCROLLBAR_SIZE) / (float) max;
	} 
	else 
	{
		pos = 0;
	}
	
	pos *= scrollPtr->startPos;
	
	return item->window.rect.y + 1 + SCROLLBAR_SIZE + pos;
}

int Item_TextScroll_ThumbDrawPosition ( itemDef_t *item ) 
{
	int min, max;

	if (itemCapture == item) 
	{
		min = item->window.rect.y + SCROLLBAR_SIZE + 1;
		max = item->window.rect.y + item->window.rect.h - 2*SCROLLBAR_SIZE - 1;

		if (DC->cursory >= min + SCROLLBAR_SIZE/2 && DC->cursory <= max + SCROLLBAR_SIZE/2) 
		{
			return DC->cursory - SCROLLBAR_SIZE/2;
		}

		return Item_TextScroll_ThumbPosition(item);
	}

	return Item_TextScroll_ThumbPosition(item);
}

int Item_TextScroll_OverLB ( itemDef_t *item, float x, float y ) 
{
	rectDef_t		r;
	// textScrollDef_t *scrollPtr;
	int				thumbstart;

	// scrollPtr = (textScrollDef_t*)item->typeData;

	r.x = item->window.rect.x + item->window.rect.w - SCROLLBAR_SIZE;
	r.y = item->window.rect.y;
	r.h = r.w = SCROLLBAR_SIZE;
	if (Rect_ContainsPoint(&r, x, y)) 
	{
		return WINDOW_LB_LEFTARROW;
	}

	r.y = item->window.rect.y + item->window.rect.h - SCROLLBAR_SIZE;
	if (Rect_ContainsPoint(&r, x, y)) 
	{
		return WINDOW_LB_RIGHTARROW;
	}

	thumbstart = Item_TextScroll_ThumbPosition(item);
	r.y = thumbstart;
	if (Rect_ContainsPoint(&r, x, y)) 
	{
		return WINDOW_LB_THUMB;
	}

	r.y = item->window.rect.y + SCROLLBAR_SIZE;
	r.h = thumbstart - r.y;
	if (Rect_ContainsPoint(&r, x, y)) 
	{
		return WINDOW_LB_PGUP;
	}

	r.y = thumbstart + SCROLLBAR_SIZE;
	r.h = item->window.rect.y + item->window.rect.h - SCROLLBAR_SIZE;
	if (Rect_ContainsPoint(&r, x, y)) 
	{
		return WINDOW_LB_PGDN;
	}

	return 0;
}

void Item_TextScroll_MouseEnter (itemDef_t *item, float x, float y) 
{
	item->window.flags &= ~(WINDOW_LB_LEFTARROW | WINDOW_LB_RIGHTARROW | WINDOW_LB_THUMB | WINDOW_LB_PGUP | WINDOW_LB_PGDN);
	item->window.flags |= Item_TextScroll_OverLB(item, x, y);
}

qboolean Item_TextScroll_HandleKey ( itemDef_t *item, int key, qboolean down, qboolean force) 
{
	textScrollDef_t *scrollPtr = (textScrollDef_t*)item->typeData;
	int				max;
	int				viewmax;

	if (force || (Rect_ContainsPoint(&item->window.rect, DC->cursorx, DC->cursory) && item->window.flags & WINDOW_HASFOCUS)) 
	{
		max = Item_TextScroll_MaxScroll(item);

		viewmax = (item->window.rect.h / scrollPtr->lineHeight);
		if ( key == A_CURSOR_UP || key == A_KP_8 || key == A_MWHEELUP ) // Enable scrolling with the mousewheel.
		{
			scrollPtr->startPos--;
			if (scrollPtr->startPos < 0)
			{
				scrollPtr->startPos = 0;
			}
			return qtrue;
		}

		if ( key == A_CURSOR_DOWN || key == A_KP_2 || key == A_MWHEELDOWN ) // Enable scrolling with the mousewheel.
		{
			scrollPtr->startPos++;
			if (scrollPtr->startPos > max)
			{
				scrollPtr->startPos = max;
			}

			return qtrue;
		}

		// mouse hit
		if (key == A_MOUSE1 || key == A_MOUSE2) 
		{
			if (item->window.flags & WINDOW_LB_LEFTARROW) 
			{
				scrollPtr->startPos--;
				if (scrollPtr->startPos < 0) 
				{
					scrollPtr->startPos = 0;
				}
			} 
			else if (item->window.flags & WINDOW_LB_RIGHTARROW) 
			{
				// one down
				scrollPtr->startPos++;
				if (scrollPtr->startPos > max) 
				{
					scrollPtr->startPos = max;
				}
			} 
			else if (item->window.flags & WINDOW_LB_PGUP) 
			{
				// page up
				scrollPtr->startPos -= viewmax;
				if (scrollPtr->startPos < 0) 
				{
					scrollPtr->startPos = 0;
				}
			} 
			else if (item->window.flags & WINDOW_LB_PGDN) 
			{
				// page down
				scrollPtr->startPos += viewmax;
				if (scrollPtr->startPos > max) 
				{
					scrollPtr->startPos = max;
				}
			} 
			else if (item->window.flags & WINDOW_LB_THUMB) 
			{
				// Display_SetCaptureItem(item);
			} 

			return qtrue;
		}

		if ( key == A_HOME || key == A_KP_7) 
		{
			// home
			scrollPtr->startPos = 0;
			return qtrue;
		}
		if ( key == A_END || key == A_KP_1) 
		{
			// end
			scrollPtr->startPos = max;
			return qtrue;
		}
		if (key == A_PAGE_UP || key == A_KP_9 ) 
		{
			scrollPtr->startPos -= viewmax;
			if (scrollPtr->startPos < 0) 
			{
					scrollPtr->startPos = 0;
			}

			return qtrue;
		}
		if ( key == A_PAGE_DOWN || key == A_KP_3 ) 
		{
			scrollPtr->startPos += viewmax;
			if (scrollPtr->startPos > max) 
			{
				scrollPtr->startPos = max;
			}
			return qtrue;
		}
	}

	return qfalse;
}

int Item_ListBox_MaxScroll(itemDef_t *item) {
	listBoxDef_t *listPtr = (listBoxDef_t*)item->typeData;
	int count = DC->feederCount(item->special);
	int max;

	if (item->window.flags & WINDOW_HORIZONTAL) {
		max = count - (item->window.rect.w / listPtr->elementWidth) + 1;
	}
	else {
		max = count - (item->window.rect.h / listPtr->elementHeight) + 1;
	}
	if (max < 0) {
		return 0;
	}
	return max;
}

int Item_ListBox_ThumbPosition(itemDef_t *item) {
	float max, pos, size;
	listBoxDef_t *listPtr = (listBoxDef_t*)item->typeData;

	max = Item_ListBox_MaxScroll(item);
	if (item->window.flags & WINDOW_HORIZONTAL) {
		size = item->window.rect.w - (SCROLLBAR_SIZE * 2) - 2;
		if (max > 0) {
			pos = (size-SCROLLBAR_SIZE) / (float) max;
		} else {
			pos = 0;
		}
		pos *= listPtr->startPos;
		return item->window.rect.x + 1 + SCROLLBAR_SIZE + pos;
	}
	else {
		size = item->window.rect.h - (SCROLLBAR_SIZE * 2) - 2;
		if (max > 0) {
			pos = (size-SCROLLBAR_SIZE) / (float) max;
		} else {
			pos = 0;
		}
		pos *= listPtr->startPos;
		return item->window.rect.y + 1 + SCROLLBAR_SIZE + pos;
	}
}

int Item_ListBox_ThumbDrawPosition(itemDef_t *item) {
	int min, max;

	if (itemCapture == item) {
		if (item->window.flags & WINDOW_HORIZONTAL) {
			min = item->window.rect.x + SCROLLBAR_SIZE + 1;
			max = item->window.rect.x + item->window.rect.w - 2*SCROLLBAR_SIZE - 1;
			if (DC->cursorx >= min + SCROLLBAR_SIZE/2 && DC->cursorx <= max + SCROLLBAR_SIZE/2) {
				return DC->cursorx - SCROLLBAR_SIZE/2;
			}
			else {
				return Item_ListBox_ThumbPosition(item);
			}
		}
		else {
			min = item->window.rect.y + SCROLLBAR_SIZE + 1;
			max = item->window.rect.y + item->window.rect.h - 2*SCROLLBAR_SIZE - 1;
			if (DC->cursory >= min + SCROLLBAR_SIZE/2 && DC->cursory <= max + SCROLLBAR_SIZE/2) {
				return DC->cursory - SCROLLBAR_SIZE/2;
			}
			else {
				return Item_ListBox_ThumbPosition(item);
			}
		}
	}
	else {
		return Item_ListBox_ThumbPosition(item);
	}
}

/*
===============
Row layout

Three menuDef keywords give a menu the look of a settings list: each item a row with its label at
the left, its value in one column, a plate behind the row that has focus, and the focused row's
label and help text in a panel beside the list.

  rowValueX <units>   values (multi, yes/no, slider, bind, edit field, owner draw) start this far
                      from the item's left edge instead of after its label; a label's trailing
                      colon is not drawn; an off/on choice shows a switch, any other choice is
                      bracketed by arrows while it has focus; a slider shows its value
  (an item's own valueX <units> places its value so, whatever the menu's rowValueX)
  focusPlate <shader> drawn over the rect of the item that has focus (items with a label only),
                      fading in; the focus colour is steady instead of pulsing
  descWidth <units>   the focused item's label and its descText, wrapped to this width, at
                      descX/descY (stock: one line, only under the mouse)

Left and right arrows change a focused choice, switch or slider from the keyboard wherever the
mouse is (stock needs the cursor over the item).
===============
*/
static float Item_ValueX( itemDef_t *item ) {
	menuDef_t *parent = (menuDef_t*)item->parent;

	if ( item->valueX > 0 ) {		// its own value column (valueX), over the menu's
		return item->window.rect.x + item->valueX;
	}
	if ( parent && parent->rowValueX ) {
		return item->window.rect.x + parent->rowValueX;
	}
	return item->textRect.x + item->textRect.w + 8;
}

// A player's name can be wider than the row that shows it (a font of its own, emoji): the scale at
// which it ends inside the item, and how far down that puts it to stay on the row's line.
static float Item_FitScale( itemDef_t *item, float x, const char *text, float *y ) {
	float	scale = item->textscale;
	float	room = item->window.rect.x + item->window.rect.w - 4 - x;
	float	width = DC->textWidth( text, scale, item->iMenuFont );

	*y = item->textRect.y;
	if ( room > 8 && width > room ) {
		float	fit = scale * room / width;

		if ( fit < scale * 0.5f ) {
			fit = scale * 0.5f;
		}
		*y += ( DC->textHeight( text, scale, item->iMenuFont ) - DC->textHeight( text, fit, item->iMenuFont ) ) * 0.5f;
		scale = fit;
	}
	return scale;
}

static float Item_FocusPulse( menuDef_t *parent ) {
	if ( parent && parent->focusPlate ) {
		return 0.0f;
	}
	return 0.5f + 0.5f * sin( DC->realTime / PULSE_DIVISOR );
}

// a key that changes a focused value from the keyboard: 1 forwards, -1 backwards, 0 not one
static int Item_ValueKey( itemDef_t *item, int key ) {
	if ( !( item->window.flags & WINDOW_HASFOCUS ) || !item->cvar ) {
		return 0;
	}
	if ( key == A_CURSOR_RIGHT || key == A_KP_6 ) {
		return 1;
	}
	if ( key == A_CURSOR_LEFT || key == A_KP_4 ) {
		return -1;
	}
	return 0;
}

// text wrapped to the width, a line every lineStep from y (drawn unless color is NULL); returns where the line after
// the last would be
static float Item_WrapText( const char *text, float x, float y, float width, float scale, vec4_t color, int font, float lineStep ) {
	char line[512];
	const char *p = text;
	const char *breakPtr = NULL;
	int len = 0, breakLen = 0;

	line[0] = '\0';
	while ( 1 ) {
		if ( *p == ' ' || *p == '\n' || *p == '\0' ) {
			// a word has ended: if the line no longer fits, it goes to the next one
			if ( breakLen && DC->textWidth( line, scale, font ) > width ) {
				line[breakLen] = '\0';
				if ( color ) {
					DC->drawText( x, y, scale, color, line, 0, 0, 0, font );
				}
				y += lineStep;
				p = breakPtr;
				len = breakLen = 0;
				line[0] = '\0';
				continue;
			}
			if ( *p == '\n' || *p == '\0' ) {
				if ( len && color ) {
					DC->drawText( x, y, scale, color, line, 0, 0, 0, font );
				}
				if ( *p == '\0' ) {
					if ( len ) {
						y += lineStep;
					}
					break;
				}
				y += lineStep;
				p++;
				len = breakLen = 0;
				line[0] = '\0';
				continue;
			}
			breakLen = len;
			breakPtr = p + 1;
		}
		if ( len < (int)sizeof( line ) - 1 ) {
			line[len++] = *p;
			line[len] = '\0';
		}
		p++;
	}
	return y;
}

static void Item_PaintWrapped( const char *text, float x, float y, float width, float scale, vec4_t color, int font, float lineStep ) {
	Item_WrapText( text, x, y, width, scale, color, font, lineStep );
}

// the focused item's label and help text, beside the list (draw qfalse: only measured); returns the bottom of it
static float Item_DescPanel( itemDef_t *item, menuDef_t *parent, qboolean draw ) {
	float scale = parent->descScale ? parent->descScale : 1;
	float y = parent->descY;

	if ( item->text && item->text[0] ) {
		char title[256];
		size_t n;

		Q_strncpyz( title, item->text, sizeof( title ) );
		n = strlen( title );
		if ( n && title[n - 1] == ':' ) {
			title[n - 1] = '\0';
		}
		if ( draw ) {
			DC->drawText( parent->descX, y, scale * 1.25f, parent->focusColor, title, 0, 0, 0, FONT_MEDIUM );
		}
		y += DC->textHeight( title, scale * 1.25f, FONT_MEDIUM ) + 10;
	}
	return Item_WrapText( item->descTextLong ? item->descTextLong : item->descText, parent->descX, y, parent->descWidth, scale,
		draw ? parent->descColor : NULL, FONT_SMALL, DC->textHeight( "A", scale, FONT_SMALL ) + 4 );
}

static void Item_PaintDescPanel( itemDef_t *item, menuDef_t *parent ) {
	Item_DescPanel( item, parent, qtrue );
}

/*
The lowest the help panel (descWidth) reaches on a menu: its longest help of the items that show now; 0 where
the menu has no such panel. (The player page's standing character starts under it: ui_charselect.c.) Measured
again at most twice a second.
*/
float Menu_DescBottom( menuDef_t *menu ) {
	static menuDef_t	*was;
	static int			when;
	static float		bottom;
	int					i;

	if ( !menu || menu->descWidth <= 0 ) {
		return 0;
	}
	if ( menu == was && DC->realTime - when < 500 && DC->realTime >= when ) {
		return bottom;
	}
	was = menu;
	when = DC->realTime;
	bottom = 0;
	for ( i = 0; i < menu->itemCount; i++ ) {
		itemDef_t	*it = menu->items[i];
		float		b;

		if ( !( it->window.flags & WINDOW_VISIBLE ) || !( ( it->descText && it->descText[0] ) || ( it->descTextLong && it->descTextLong[0] ) ) ) {
			continue;
		}
		b = Item_DescPanel( it, menu, qfalse );
		bottom = b > bottom ? b : bottom;
	}
	return bottom;
}

float Item_Slider_ThumbPosition(itemDef_t *item) {
	float value, range, x;
	editFieldDef_t *editDef = item->typeData;

	if (item->text) {
		x = Item_ValueX( item );
	} else {
		x = item->window.rect.x;
	}

	if (!editDef || !item->cvar) {
		return x;
	}

	value = DC->getCVarValue(item->cvar);

	if (value < editDef->minVal) {
		value = editDef->minVal;
	} else if (value > editDef->maxVal) {
		value = editDef->maxVal;
	}

	range = editDef->maxVal - editDef->minVal;
	value -= editDef->minVal;
	value /= range;
	//value /= (editDef->maxVal - editDef->minVal);
	value *= SLIDER_WIDTH;
	x += value;
	// vm fuckage
	//x = x + (((float)value / editDef->maxVal) * SLIDER_WIDTH);
	return x;
}

int Item_Slider_OverSlider(itemDef_t *item, float x, float y) {
	rectDef_t r;

	r.x = Item_Slider_ThumbPosition(item) - (SLIDER_THUMB_WIDTH / 2);
	r.y = item->window.rect.y - 2;
	r.w = SLIDER_THUMB_WIDTH;
	r.h = SLIDER_THUMB_HEIGHT;

	if (Rect_ContainsPoint(&r, x, y)) {
		return WINDOW_LB_THUMB;
	}
	return 0;
}

int Item_ListBox_OverLB(itemDef_t *item, float x, float y) {
	rectDef_t r;
	// listBoxDef_t *listPtr;
	int thumbstart;

	// listPtr = (listBoxDef_t*)item->typeData;
	if (item->window.flags & WINDOW_HORIZONTAL) {
		// check if on left arrow
		r.x = item->window.rect.x;
		r.y = item->window.rect.y + item->window.rect.h - SCROLLBAR_SIZE;
		r.h = r.w = SCROLLBAR_SIZE;
		if (Rect_ContainsPoint(&r, x, y)) {
			return WINDOW_LB_LEFTARROW;
		}
		// check if on right arrow
		r.x = item->window.rect.x + item->window.rect.w - SCROLLBAR_SIZE;
		if (Rect_ContainsPoint(&r, x, y)) {
			return WINDOW_LB_RIGHTARROW;
		}
		// check if on thumb
		thumbstart = Item_ListBox_ThumbPosition(item);
		r.x = thumbstart;
		if (Rect_ContainsPoint(&r, x, y)) {
			return WINDOW_LB_THUMB;
		}
		r.x = item->window.rect.x + SCROLLBAR_SIZE;
		r.w = thumbstart - r.x;
		if (Rect_ContainsPoint(&r, x, y)) {
			return WINDOW_LB_PGUP;
		}
		r.x = thumbstart + SCROLLBAR_SIZE;
		r.w = item->window.rect.x + item->window.rect.w - SCROLLBAR_SIZE;
		if (Rect_ContainsPoint(&r, x, y)) {
			return WINDOW_LB_PGDN;
		}
	} else {
		r.x = item->window.rect.x + item->window.rect.w - SCROLLBAR_SIZE;
		r.y = item->window.rect.y;
		r.h = r.w = SCROLLBAR_SIZE;
		if (Rect_ContainsPoint(&r, x, y)) {
			return WINDOW_LB_LEFTARROW;
		}
		r.y = item->window.rect.y + item->window.rect.h - SCROLLBAR_SIZE;
		if (Rect_ContainsPoint(&r, x, y)) {
			return WINDOW_LB_RIGHTARROW;
		}
		thumbstart = Item_ListBox_ThumbPosition(item);
		r.y = thumbstart;
		if (Rect_ContainsPoint(&r, x, y)) {
			return WINDOW_LB_THUMB;
		}
		r.y = item->window.rect.y + SCROLLBAR_SIZE;
		r.h = thumbstart - r.y;
		if (Rect_ContainsPoint(&r, x, y)) {
			return WINDOW_LB_PGUP;
		}
		r.y = thumbstart + SCROLLBAR_SIZE;
		r.h = item->window.rect.y + item->window.rect.h - SCROLLBAR_SIZE;
		if (Rect_ContainsPoint(&r, x, y)) {
			return WINDOW_LB_PGDN;
		}
	}
	return 0;
}


void Item_ListBox_MouseEnter(itemDef_t *item, float x, float y) 
{
	rectDef_t r;
	listBoxDef_t *listPtr = (listBoxDef_t*)item->typeData;
        
	item->window.flags &= ~(WINDOW_LB_LEFTARROW | WINDOW_LB_RIGHTARROW | WINDOW_LB_THUMB | WINDOW_LB_PGUP | WINDOW_LB_PGDN);
	item->window.flags |= Item_ListBox_OverLB(item, x, y);

	if (item->window.flags & WINDOW_HORIZONTAL) {
		if (!(item->window.flags & (WINDOW_LB_LEFTARROW | WINDOW_LB_RIGHTARROW | WINDOW_LB_THUMB | WINDOW_LB_PGUP | WINDOW_LB_PGDN))) {
			// check for selection hit as we have exausted buttons and thumb
			if (listPtr->elementStyle == LISTBOX_IMAGE) {
				r.x = item->window.rect.x;
				r.y = item->window.rect.y;
				r.h = item->window.rect.h - SCROLLBAR_SIZE;
				r.w = item->window.rect.w - listPtr->drawPadding;
				if (Rect_ContainsPoint(&r, x, y)) {
					listPtr->cursorPos =  (int)((x - r.x) / listPtr->elementWidth)  + listPtr->startPos;
					if (listPtr->cursorPos >= listPtr->endPos) {
						listPtr->cursorPos = listPtr->endPos;
					}
				}
			} else {
				// text hit.. 
			}
		}
	} else if (!(item->window.flags & (WINDOW_LB_LEFTARROW | WINDOW_LB_RIGHTARROW | WINDOW_LB_THUMB | WINDOW_LB_PGUP | WINDOW_LB_PGDN))) {
		r.x = item->window.rect.x;
		r.y = item->window.rect.y;
		r.w = item->window.rect.w - SCROLLBAR_SIZE;
		r.h = item->window.rect.h - listPtr->drawPadding;
		if (Rect_ContainsPoint(&r, x, y)) {
			listPtr->cursorPos =  (int)((y - 2 - r.y) / listPtr->elementHeight)  + listPtr->startPos;
			if (listPtr->cursorPos > listPtr->endPos) {
				listPtr->cursorPos = listPtr->endPos;
			}
		}
	}
}

void Item_MouseEnter(itemDef_t *item, float x, float y) {
	rectDef_t r;
	if (item) {
		r = item->textRect;
		r.y -= r.h;
		// in the text rect?

		// items can be enabled and disabled based on cvars
		if (item->cvarFlags & (CVAR_ENABLE | CVAR_DISABLE) && !Item_EnableShowViaCvar(item, CVAR_ENABLE)) {
			return;
		}

		if (item->cvarFlags & (CVAR_SHOW | CVAR_HIDE) && !Item_EnableShowViaCvar(item, CVAR_SHOW)) {
			return;
		}

		if (Rect_ContainsPoint(&r, x, y)) {
			if (!(item->window.flags & WINDOW_MOUSEOVERTEXT)) {
				Item_RunScript(item, item->mouseEnterText);
				item->window.flags |= WINDOW_MOUSEOVERTEXT;
			}
			if (!(item->window.flags & WINDOW_MOUSEOVER)) {
				Item_RunScript(item, item->mouseEnter);
				item->window.flags |= WINDOW_MOUSEOVER;
			}

		} else {
			// not in the text rect
			if (item->window.flags & WINDOW_MOUSEOVERTEXT) {
				// if we were
				Item_RunScript(item, item->mouseExitText);
				item->window.flags &= ~WINDOW_MOUSEOVERTEXT;
			}
			if (!(item->window.flags & WINDOW_MOUSEOVER)) {
				Item_RunScript(item, item->mouseEnter);
				item->window.flags |= WINDOW_MOUSEOVER;
			}

			if (item->type == ITEM_TYPE_LISTBOX) {
				Item_ListBox_MouseEnter(item, x, y);
			}
			else if ( item->type == ITEM_TYPE_TEXTSCROLL )
			{
				Item_TextScroll_MouseEnter ( item, x, y );
			}
		}
	}
}

void Item_MouseLeave(itemDef_t *item) {
  if (item) {
    if (item->window.flags & WINDOW_MOUSEOVERTEXT) {
      Item_RunScript(item, item->mouseExitText);
      item->window.flags &= ~WINDOW_MOUSEOVERTEXT;
    }
    Item_RunScript(item, item->mouseExit);
    item->window.flags &= ~(WINDOW_LB_RIGHTARROW | WINDOW_LB_LEFTARROW);
  }
}

itemDef_t *Menu_HitTest(menuDef_t *menu, float x, float y) {
  int i;
  for (i = 0; i < menu->itemCount; i++) {
    if (Rect_ContainsPoint(&menu->items[i]->window.rect, x, y)) {
      return menu->items[i];
    }
  }
  return NULL;
}

void Item_SetMouseOver(itemDef_t *item, qboolean focus) {
  if (item) {
    if (focus) {
      item->window.flags |= WINDOW_MOUSEOVER;
    } else {
      item->window.flags &= ~WINDOW_MOUSEOVER;
    }
  }
}


static void Dropdown_Open( itemDef_t *item );

qboolean Item_OwnerDraw_HandleKey(itemDef_t *item, int key) {
  // a mouse button only over the item. The item in focus gets every key, and focus stays where it
  // was while the cursor is over nothing that takes it: a click anywhere after one on the PLAYER page's
  // lightsaber opened its colour pop-up again.
  if ( item && ( key == A_MOUSE1 || key == A_MOUSE2 || key == A_MOUSE3 )
	&& !Rect_ContainsPoint( &item->window.rect, DC->cursorx, DC->cursory ) ) {
    return qfalse;
  }
  // an owner draw with a dropdown list (dropCvars and a cvar: Host Game's bot slots) opens it on a click or Enter
  if ( item && item->typeData && ((multiDef_t *)item->typeData)->drop && item->cvar
	&& ( key == A_MOUSE1 || key == A_ENTER || key == A_KP_ENTER ) ) {
    if ( DC->ownerDrawDisabled && DC->ownerDrawDisabled( item->window.ownerDraw ) ) {
      return qfalse;
    }
    Dropdown_Open( item );
    return qtrue;
  }
  if (item && DC->ownerDrawHandleKey) {
    return DC->ownerDrawHandleKey(item->window.ownerDraw, item->window.ownerDrawFlags, &item->special, key);
  }
  return qfalse;
}

qboolean Item_ListBox_HandleKey(itemDef_t *item, int key, qboolean down, qboolean force) {
	listBoxDef_t *listPtr = (listBoxDef_t*)item->typeData;
	int count = DC->feederCount(item->special);
	int max, viewmax;

	if (force || (Rect_ContainsPoint(&item->window.rect, DC->cursorx, DC->cursory) && item->window.flags & WINDOW_HASFOCUS)) {
		max = Item_ListBox_MaxScroll(item);
		viewmax = count - max;

		if (item->window.flags & WINDOW_HORIZONTAL) {
			if ( key == A_MWHEELUP || key == A_MWHEELDOWN )
			{ // Enable scrolling with the mousewheel.
				if ( key == A_MWHEELUP )	listPtr->startPos--;
				if ( key == A_MWHEELDOWN )	listPtr->startPos++;

				if ( listPtr->startPos > max ) listPtr->startPos = max;
				if ( listPtr->startPos < 0 ) listPtr->startPos = 0;

				return qtrue;
			}
			if ( key == A_CURSOR_LEFT || key == A_KP_4 ) 
			{
				if (!listPtr->notselectable) {
					listPtr->cursorPos--;
					if (listPtr->cursorPos < 0) {
						listPtr->cursorPos = 0;
					}
					if (listPtr->cursorPos < listPtr->startPos) {
						listPtr->startPos = listPtr->cursorPos;
					}
					if (listPtr->cursorPos >= listPtr->startPos + viewmax) {
						listPtr->startPos = listPtr->cursorPos - viewmax + 1;
					}
					item->cursorPos = listPtr->cursorPos;
					DC->feederSelection(item->special, item->cursorPos);
				}
				else {
					listPtr->startPos--;
					if (listPtr->startPos < 0)
						listPtr->startPos = 0;
				}
				return qtrue;
			}
			if ( key == A_CURSOR_RIGHT || key == A_KP_6 ) 
			{
				if (!listPtr->notselectable) {
					listPtr->cursorPos++;
					if (listPtr->cursorPos < listPtr->startPos) {
						listPtr->startPos = listPtr->cursorPos;
					}
					if (listPtr->cursorPos >= count) {
						listPtr->cursorPos = count-1;
					}
					if (listPtr->cursorPos >= listPtr->startPos + viewmax) {
						listPtr->startPos = listPtr->cursorPos - viewmax + 1;
					}
					item->cursorPos = listPtr->cursorPos;
					DC->feederSelection(item->special, item->cursorPos);
				}
				else {
					listPtr->startPos++;
					if (listPtr->startPos >= count)
						listPtr->startPos = count-1;
				}
				return qtrue;
			}
		}
		else {
			if ( key == A_MWHEELUP || key == A_MWHEELDOWN )
			{ // Enable scrolling with the mousewheel.
				if ( key == A_MWHEELUP )	listPtr->startPos--;
				if ( key == A_MWHEELDOWN )	listPtr->startPos++;

				if ( listPtr->startPos > max ) listPtr->startPos = max;
				if ( listPtr->startPos < 0 ) listPtr->startPos = 0;

				return qtrue;
			}
			if ( key == A_CURSOR_UP || key == A_KP_8 ) 
			{
				if (!listPtr->notselectable) {
					listPtr->cursorPos--;
					if (listPtr->cursorPos < 0) {
						listPtr->cursorPos = 0;
					}
					if (listPtr->cursorPos < listPtr->startPos) {
						listPtr->startPos = listPtr->cursorPos;
					}
					if (listPtr->cursorPos >= listPtr->startPos + viewmax) {
						listPtr->startPos = listPtr->cursorPos - viewmax + 1;
					}
					item->cursorPos = listPtr->cursorPos;
					DC->feederSelection(item->special, item->cursorPos);
				}
				else {
					listPtr->startPos--;
					if (listPtr->startPos < 0)
						listPtr->startPos = 0;
				}
				return qtrue;
			}
			if ( key == A_CURSOR_DOWN || key == A_KP_2 ) 
			{
				if (!listPtr->notselectable) {
					listPtr->cursorPos++;
					if (listPtr->cursorPos < listPtr->startPos) {
						listPtr->startPos = listPtr->cursorPos;
					}
					if (listPtr->cursorPos >= count) {
						listPtr->cursorPos = count-1;
					}
					if (listPtr->cursorPos >= listPtr->startPos + viewmax) {
						listPtr->startPos = listPtr->cursorPos - viewmax + 1;
					}
					item->cursorPos = listPtr->cursorPos;
					DC->feederSelection(item->special, item->cursorPos);
				}
				else {
					listPtr->startPos++;
					if (listPtr->startPos > max)
						listPtr->startPos = max;
				}
				return qtrue;
			}
		}
		// mouse hit
		if (key == A_MOUSE1 || key == A_MOUSE2) {
			if (item->window.flags & WINDOW_LB_LEFTARROW) {
				listPtr->startPos--;
				if (listPtr->startPos < 0) {
					listPtr->startPos = 0;
				}
			} else if (item->window.flags & WINDOW_LB_RIGHTARROW) {
				// one down
				listPtr->startPos++;
				if (listPtr->startPos > max) {
					listPtr->startPos = max;
				}
			} else if (item->window.flags & WINDOW_LB_PGUP) {
				// page up
				listPtr->startPos -= viewmax;
				if (listPtr->startPos < 0) {
					listPtr->startPos = 0;
				}
			} else if (item->window.flags & WINDOW_LB_PGDN) {
				// page down
				listPtr->startPos += viewmax;
				if (listPtr->startPos > max) {
					listPtr->startPos = max;
				}
			} else if (item->window.flags & WINDOW_LB_THUMB) {
				// Display_SetCaptureItem(item);
			} else {
				// select an item
				if (DC->realTime < lastListBoxClickTime && listPtr->doubleClick) {
					Item_RunScript(item, listPtr->doubleClick);
				}
				lastListBoxClickTime = DC->realTime + DOUBLE_CLICK_DELAY;
				if (item->cursorPos != listPtr->cursorPos) {
					int prePos = item->cursorPos;
					
					item->cursorPos = listPtr->cursorPos;

					if (!DC->feederSelection(item->special, item->cursorPos))
					{
						item->cursorPos = listPtr->cursorPos = prePos;
					}
				}
			}
			return qtrue;
		}
		if ( key == A_HOME || key == A_KP_7) {
			// home
			listPtr->startPos = 0;
			return qtrue;
		}
		if ( key == A_END || key == A_KP_1) {
			// end
			listPtr->startPos = max;
			return qtrue;
		}
		if (key == A_PAGE_UP || key == A_KP_9 ) {
			// page up
			if (!listPtr->notselectable) {
				listPtr->cursorPos -= viewmax;
				if (listPtr->cursorPos < 0) {
					listPtr->cursorPos = 0;
				}
				if (listPtr->cursorPos < listPtr->startPos) {
					listPtr->startPos = listPtr->cursorPos;
				}
				if (listPtr->cursorPos >= listPtr->startPos + viewmax) {
					listPtr->startPos = listPtr->cursorPos - viewmax + 1;
				}
				item->cursorPos = listPtr->cursorPos;
				DC->feederSelection(item->special, item->cursorPos);
			}
			else {
				listPtr->startPos -= viewmax;
				if (listPtr->startPos < 0) {
					listPtr->startPos = 0;
				}
			}
			return qtrue;
		}
		if ( key == A_PAGE_DOWN || key == A_KP_3 ) {
			// page down
			if (!listPtr->notselectable) {
				listPtr->cursorPos += viewmax;
				if (listPtr->cursorPos < listPtr->startPos) {
					listPtr->startPos = listPtr->cursorPos;
				}
				if (listPtr->cursorPos >= count) {
					listPtr->cursorPos = count-1;
				}
				if (listPtr->cursorPos >= listPtr->startPos + viewmax) {
					listPtr->startPos = listPtr->cursorPos - viewmax + 1;
				}
				item->cursorPos = listPtr->cursorPos;
				DC->feederSelection(item->special, item->cursorPos);
			}
			else {
				listPtr->startPos += viewmax;
				if (listPtr->startPos > max) {
					listPtr->startPos = max;
				}
			}
			return qtrue;
		}
	}
	return qfalse;
}

qboolean Item_YesNo_HandleKey(itemDef_t *item, int key) {

  if ( Item_ValueKey( item, key ) ) {	// from the keyboard, wherever the mouse is
		DC->setCVar(item->cvar, va("%i", !DC->getCVarValue(item->cvar)));
		return qtrue;
  }
  if (Rect_ContainsPoint(&item->window.rect, DC->cursorx, DC->cursory) && item->window.flags & WINDOW_HASFOCUS && item->cvar) {
		if (key == A_MOUSE1 || key == A_ENTER || key == A_MOUSE2 || key == A_MOUSE3) {
	    DC->setCVar(item->cvar, va("%i", !DC->getCVarValue(item->cvar)));
		  return qtrue;
		}
  }

  return qfalse;

}

// a multi's values: its own (cvarStrList), then a dropdown list's (dropList, dropFiles)
static int Multi_Count( const multiDef_t *multi ) {
	int count = multi->count;

	if ( multi->drop ) {
		count += ( multi->drop->list ? multi->drop->list->count : 0 ) + multi->drop->count;
	}
	return count;
}

static const char *Multi_Entry( const multiDef_t *multi, int i, qboolean label ) {
	const dropDef_t *drop = multi->drop;

	if ( i < multi->count ) {
		return label ? multi->cvarList[i] : multi->cvarStr[i];
	}
	i -= multi->count;
	if ( drop && drop->list ) {
		if ( i < drop->list->count ) {
			return label ? drop->list->labels[i] : drop->list->values[i];
		}
		i -= drop->list->count;
	}
	if ( drop && i < drop->count ) {
		return label ? drop->labels[i] : drop->values[i];
	}
	return "";
}

// dropTitles: the text of a file that starts with title "<text>" (a theme's stylesheet: its own name)
static void Drop_FileTitle( const char *path, char *label, int size ) {
	pc_token_t	tok;
	int			handle;

	handle = trap_PC_LoadSource( path );
	if ( !handle ) {
		return;
	}
	if ( trap_PC_ReadToken( handle, &tok ) && !Q_stricmp( tok.string, "title" )
		&& trap_PC_ReadToken( handle, &tok ) && tok.type == TT_STRING && tok.string[0] ) {
		Q_strncpyz( label, tok.string, size );
	}
	trap_PC_FreeSource( handle );
}

// the files of a dropdown list's folders, as they are now
static void Multi_ListFiles( multiDef_t *multi ) {
	static char	buf[16384];
	dropDef_t	*drop = multi->drop;
	int			f, n, count, own;
	const char	*name, *value;

	if ( !drop ) {
		return;
	}
	drop->count = 0;
	drop->listed = qtrue;
	// dropCvars: every one of the settings that has a value; the value chosen is its number
	for ( n = 0; drop->cvarPrefix && n < drop->cvarCount && drop->count < MAX_DROP_FILES; n++ ) {
		char line[1024];

		DC->getCVarString( va( "%s%i", drop->cvarPrefix, n ), line, sizeof( line ) );
		if ( !line[0] ) {
			continue;
		}
		drop->labels[drop->count] = String_Alloc( Info_ValueForKey( line, drop->cvarKey ) );
		drop->values[drop->count++] = String_Alloc( va( "%i", n ) );
	}
	if ( !DC->getFileList ) {
		return;
	}
	for ( f = 0; f < drop->numFolders; f++ ) {
		count = DC->getFileList( drop->folder[f], drop->extension[f], buf, sizeof( buf ) );
		for ( n = 0, name = buf; n < count && drop->count < MAX_DROP_FILES; n++, name += strlen( name ) + 1 ) {
			char	label[MAX_QPATH];

			if ( !name[0] || strchr( name, '/' ) || strchr( name, '\\' ) ) {
				continue;
			}
			Q_strncpyz( label, name, sizeof( label ) );
			COM_StripExtension( name, label, sizeof( label ) );
			value = drop->names ? label : va( "%s/%s", drop->folder[f], name );
			for ( own = 0; own < multi->count && Q_stricmp( multi->cvarStr[own], value ); own++ ) {
			}
			if ( own < multi->count ) {						// one of the item's own values already
				continue;
			}
			value = String_Alloc( value );					// (va's buffer: the title is read with it)
			if ( drop->titles ) {
				Drop_FileTitle( va( "%s/%s", drop->folder[f], name ), label, sizeof( label ) );
			}
			drop->labels[drop->count] = String_Alloc( label );
			drop->values[drop->count++] = String_Alloc( value );
		}
	}
}

// the value a string multi has now, of its values: -1 if none
static int Multi_Current( itemDef_t *item ) {
	char		buff[2048];
	multiDef_t	*multi = (multiDef_t *)item->typeData;
	int			i, count;

	if ( !multi || !multi->strDef || !item->cvar ) {
		return -1;
	}
	DC->getCVarString( item->cvar, buff, sizeof( buff ) );
	count = Multi_Count( multi );
	for ( i = 0; i < count; i++ ) {
		if ( !Q_stricmp( buff, Multi_Entry( multi, i, qfalse ) ) ) {
			return i;
		}
	}
	return -1;
}

int Item_Multi_CountSettings(itemDef_t *item) {
	multiDef_t *multiPtr = (multiDef_t*)item->typeData;
	if (multiPtr == NULL) {
		return 0;
	}
	return Multi_Count( multiPtr );
}

int Item_Multi_FindCvarByValue(itemDef_t *item) {
	float value = 0;
	int i;
	multiDef_t *multiPtr = (multiDef_t*)item->typeData;
	if (multiPtr) {
		if (multiPtr->strDef) {
			i = Multi_Current( item );
			return i < 0 ? 0 : i;
		} else {
			value = DC->getCVarValue(item->cvar);
		}
		for (i = 0; i < multiPtr->count; i++) {
			{
 				if (multiPtr->cvarValue[i] == value) {
 					return i;
 				}
 			}
 		}
	}
	return 0;
}

const char *Item_Multi_Setting(itemDef_t *item) {
	static char name[MAX_QPATH];
	char buff[2048];
	float value = 0;
	int i;
	multiDef_t *multiPtr = (multiDef_t*)item->typeData;
	if (multiPtr) {
		if (multiPtr->strDef) {
			if ( multiPtr->drop && ( multiPtr->drop->cvarPrefix || ( multiPtr->drop->titles && !multiPtr->drop->listed ) ) ) {
				Multi_ListFiles( multiPtr );		// settings change while the item shows; a file's title before the list first opens
			}
			i = Multi_Current( item );
			if ( i >= 0 ) {
				return Multi_Entry( multiPtr, i, qtrue );
			}
			// a dropdown list's value that is not among its values now (a file that was not listed
			// yet, or has gone): its name; nothing at all: its first value, the default
			DC->getCVarString( item->cvar, buff, sizeof( buff ) );
			if ( multiPtr->drop && multiPtr->drop->cvarPrefix && buff[0] && atoi( buff ) < 0 ) {
				return "None";					// (dropCvars: its value a number, -1 none of them chosen)
			}
			if ( multiPtr->drop && !buff[0] && Multi_Count( multiPtr ) > 0 ) {
				return Multi_Entry( multiPtr, 0, qtrue );
			}
			if ( multiPtr->drop && buff[0] ) {
				const char *slash = Q_strrchr( buff, '/' );

				COM_StripExtension( slash ? slash + 1 : buff, name, sizeof( name ) );
				return name;
			}
			return "";
		} else {
			value = DC->getCVarValue(item->cvar);
		}
		for (i = 0; i < multiPtr->count; i++) {
			{
 				if (multiPtr->cvarValue[i] == value) {
					return multiPtr->cvarList[i];
 				}
 			}
 		}
	}
	return "";
}

/*
===============
Segmented choices

A multi with the keyword segmented (after its type) shows every one of its values side by side in
its value column, the one it has lit; a click on one picks it, and the item's action runs. Left and
right arrows and Enter still step through them. A value the setting does not have lights none: a
"set all" row whose settings differ (Force Rules' sides, ui_main.c UI_ForceRulesScript).
===============
*/
void Item_Text_Paint( itemDef_t *item );

// which of its values a multi has now: -1 if none
static int Multi_ValueIndex( itemDef_t *item ) {
	multiDef_t	*multi = (multiDef_t *)item->typeData;
	float		value;
	int			i;

	if ( !multi || !item->cvar ) {
		return -1;
	}
	if ( multi->strDef ) {
		return Multi_Current( item );
	}
	value = DC->getCVarValue( item->cvar );
	for ( i = 0; i < multi->count; i++ ) {
		if ( multi->cvarValue[i] == value ) {
			return i;
		}
	}
	return -1;
}

static void Multi_SetIndex( itemDef_t *item, int i ) {
	multiDef_t	*multi = (multiDef_t *)item->typeData;
	float		value;

	if ( multi->strDef ) {
		DC->setCVar( item->cvar, Multi_Entry( multi, i, qfalse ) );
		return;
	}
	value = multi->cvarValue[i];
	DC->setCVar( item->cvar, ( (float)( (int)value ) == value ) ? va( "%i", (int)value ) : va( "%f", value ) );
}

// where each value's segment is: its left edge and width; returns how many there are
static int Segments_Layout( itemDef_t *item, float *x, float *w ) {
	multiDef_t	*multi = (multiDef_t *)item->typeData;
	float		left = Item_ValueX( item ), room = item->window.rect.x + item->window.rect.w - left;
	float		total = 0;
	int			i, n = multi->count;

	for ( i = 0; i < n; i++ ) {			// each as wide as its label, and what is left shared alike
		w[i] = DC->textWidth( multi->cvarList[i], item->textscale, item->iMenuFont ) + 8;
		total += w[i];
	}
	for ( i = 0; i < n; i++ ) {
		w[i] = ( total <= room ) ? w[i] + ( room - total ) / n : w[i] * room / total;
		x[i] = left;
		left += w[i];
	}
	return n;
}

// the segment under a point: -1 if none
static int Segments_At( itemDef_t *item, float px, float py ) {
	float	x[MAX_MULTI_CVARS], w[MAX_MULTI_CVARS];
	int		i, n;

	if ( !Rect_ContainsPoint( &item->window.rect, px, py ) ) {
		return -1;
	}
	n = Segments_Layout( item, x, w );
	for ( i = 0; i < n; i++ ) {
		if ( px >= x[i] && px < x[i] + w[i] ) {
			return i;
		}
	}
	return -1;
}

static void Item_Segments_Paint( itemDef_t *item ) {
	static const vec4_t	dark = { 0.02f, 0.03f, 0.10f, 1.0f };
	menuDef_t	*parent = (menuDef_t *)item->parent;
	multiDef_t	*multi = (multiDef_t *)item->typeData;
	float		x[MAX_MULTI_CVARS], w[MAX_MULTI_CVARS];
	float		y = item->window.rect.y + 1, h = item->window.rect.h - 2;
	vec4_t		fill, line, text;
	int			i, n, current = Multi_ValueIndex( item ), hover = -1;

	if ( item->text ) {
		Item_Text_Paint( item );
	}
	if ( item->window.flags & WINDOW_HASFOCUS ) {
		hover = Segments_At( item, DC->cursorx, DC->cursory );
	}
	n = Segments_Layout( item, x, w );
	for ( i = 0; i < n; i++ ) {
		const char	*label = multi->cvarList[i];
		float		tw = DC->textWidth( label, item->textscale, item->iMenuFont );

		Vector4Copy( item->window.foreColor, line );
		if ( i == current ) {
			Vector4Copy( parent->descColor, fill );
			fill[3] = ( i == hover ) ? 1.0f : 0.85f;
			Vector4Copy( dark, text );
		} else {
			Vector4Copy( item->window.foreColor, fill );
			fill[3] = ( i == hover ) ? 0.22f : 0.07f;
			Vector4Copy( item->window.foreColor, text );
			text[3] = ( i == hover ) ? 1.0f : 0.8f;
		}
		line[3] = 0.3f;
		DC->fillRect( x[i] + 1, y, w[i] - 2, h, fill );
		DC->drawRect( x[i] + 1, y, w[i] - 2, h, 0.5f, i == current ? fill : line );
		DC->drawText( x[i] + ( w[i] - tw ) / 2, item->textRect.y, item->textscale, text, label, 0, 0, item->textStyle,
			item->iMenuFont );
	}
}

static void Dropdown_Open( itemDef_t *item );

// the field a menu edits the player's name in (ui_Name), where the name editor's pop-up is there to open instead
static qboolean Item_IsNameField( itemDef_t *item ) {
	return (qboolean)( item && item->type == ITEM_TYPE_EDITFIELD && item->cvar && !Q_stricmp( item->cvar, "ui_Name" )
		&& Menus_FindByName( "edit_name" ) != NULL );
}

qboolean Item_Multi_HandleKey(itemDef_t *item, int key) {
	multiDef_t *multiPtr = (multiDef_t*)item->typeData;
	if (multiPtr) {
	  int step = Item_ValueKey( item, key );	// from the keyboard, wherever the mouse is

	  if ( step || ( Rect_ContainsPoint(&item->window.rect, DC->cursorx, DC->cursory) && item->window.flags & WINDOW_HASFOCUS && item->cvar ) ) {
			if ( multiPtr->segmented && !step && ( key == A_MOUSE1 || key == A_MOUSE2 || key == A_MOUSE3 ) ) {
				int at = Segments_At( item, DC->cursorx, DC->cursory );

				if ( at < 0 ) {
					return qfalse;		// the label: nothing changes
				}
				Multi_SetIndex( item, at );
				return qtrue;
			}
			if ( multiPtr->drop && !step && ( key == A_MOUSE1 || key == A_ENTER || key == A_KP_ENTER || key == A_MOUSE2 ) ) {
				Dropdown_Open( item );
				return qtrue;
			}
			if (step || key == A_MOUSE1 || key == A_ENTER || key == A_MOUSE2 || key == A_MOUSE3) {
				int current, max;

				if ( multiPtr->drop ) {
					Multi_ListFiles( multiPtr );
				}
				current = Item_Multi_FindCvarByValue(item);
				max = Item_Multi_CountSettings(item) - 1;

				if ( max < 0 ) {
					max = 0;
				}

				if (key == A_MOUSE2 || step < 0) {
					current--;
				} else {
					current++;
				}

				if ( current < 0 ) {
					current = max;
				} else if ( current > max ) {
					current = 0;
				}

				if (multiPtr->strDef) {
					DC->setCVar(item->cvar, Multi_Entry( multiPtr, current, qfalse ));
				} else {
					float value = multiPtr->cvarValue[current];
					if (((float)((int) value)) == value) {
						DC->setCVar(item->cvar, va("%i", (int) value ));
					}
					else {
						DC->setCVar(item->cvar, va("%f", value ));
					}
				}
				return qtrue;
			}
		}
	}
  return qfalse;
}

/*
===============
Dropdown lists

A choice of many values (a multi with cvarStrList and dropList <name> or dropFiles
"<folder>/*.<extension>", with dropNames a file's value its bare name, with dropTitles a file that
starts with title "<text>" shown by that text (Setup's Menu Theme: a theme's own name); or an owner draw with a cvar
and dropCvars, after its ownerdraw keyword: Host Game's bot slots) opens a list under its value
instead of stepping through them: a click or Enter on
it. The wheel, the arrow keys, Page Up/Down, Home and End move in the list; a click or Enter picks a
value (and runs the item's action), Escape or a click anywhere else closes it. The list draws over
every menu in the item's font, in the menu's colours (behind it the item's backcolor, where the item
draws no fill of its own and gives one, else a dark panel); it opens above the value where there is no
room below. Up to DROP_ROWS values show at once, with a scroll bar beside them when there are more.
===============
*/
#define DROP_ROWS	10

static struct {
	itemDef_t	*item;					// the list is open for this item, else NULL
	int			top;					// the first value shown
	int			hover;					// the value under the mouse or moved to with the keys
	float		width;					// of the widest value's text
	float		mouseX, mouseY;			// where the mouse was: the hover follows it when it moves
} dropOpen;

static qboolean Dropdown_IsOpen( void ) {
	return (qboolean)( dropOpen.item != NULL );
}

qboolean Dropdown_Showing( void ) {
	return Dropdown_IsOpen();
}

qboolean Menus_FullScreenOver( menuDef_t *menu ) {
	int i;

	for ( i = 0; i < menuCount; i++ ) {
		if ( &Menus[i] != menu && Menus[i].fullScreen && ( Menus[i].window.flags & WINDOW_VISIBLE ) ) {
			return qtrue;
		}
	}
	return qfalse;
}

// ui_dropHover: "<the list's cvar> <the value under the mouse>" while a list is open, else empty (the AI Padawan
// page's comparison of a network with the one in use: client/cl_ai_padawan_train.cpp, Pad_CmpTable)
static void Dropdown_SayHover( void ) {
	static char	said[256];
	char		now[256];

	now[0] = 0;
	if ( dropOpen.item && dropOpen.item->cvar ) {
		multiDef_t *multi = (multiDef_t *)dropOpen.item->typeData;

		if ( dropOpen.hover >= 0 && dropOpen.hover < Multi_Count( multi ) ) {
			Com_sprintf( now, sizeof( now ), "%s %s", dropOpen.item->cvar, Multi_Entry( multi, dropOpen.hover, qfalse ) );
		}
	}
	if ( strcmp( now, said ) ) {
		Q_strncpyz( said, now, sizeof( said ) );
		DC->setCVar( "ui_dropHover", now );
	}
}

static void Dropdown_Close( void ) {
	dropOpen.item = NULL;
	Dropdown_SayHover();
}

// where the list is: its rectangle, the height of a row and how many show
static void Dropdown_Layout( rectDef_t *r, float *rowH, int *rows ) {
	itemDef_t	*item = dropOpen.item;
	int			count = Multi_Count( (multiDef_t *)item->typeData );
	float		right = item->window.rect.x + item->window.rect.w;

	*rowH = DC->textHeight( "Ay", item->textscale, item->iMenuFont ) + 6;
	*rows = count < DROP_ROWS ? count : DROP_ROWS;
	r->x = ( item->type == ITEM_TYPE_OWNERDRAW ? item->window.rect.x + 6 : Item_ValueX( item ) ) - 6;
	r->w = dropOpen.width + 12 + ( count > *rows ? 8 : 0 );
	if ( r->x + r->w < right ) {
		r->w = right - r->x;
	}
	if ( r->x + r->w > 636 ) {
		r->x = 636 - r->w;
	}
	if ( r->x < 4 ) {
		r->x = 4;
	}
	r->h = *rows * *rowH + 4;
	r->y = item->window.rect.y + item->window.rect.h;
	if ( r->y + r->h > 476 ) {
		r->y = item->window.rect.y - r->h;
	}
	if ( r->y < 4 ) {
		r->y = 4;
	}
}

// the top value shown so that this one shows
static void Dropdown_Reveal( int i ) {
	rectDef_t	r;
	float		rowH;
	int			rows, count = Multi_Count( (multiDef_t *)dropOpen.item->typeData );

	Dropdown_Layout( &r, &rowH, &rows );
	if ( i < dropOpen.top ) {
		dropOpen.top = i;
	} else if ( i >= dropOpen.top + rows ) {
		dropOpen.top = i - rows + 1;
	}
	if ( dropOpen.top > count - rows ) {
		dropOpen.top = count - rows;
	}
	if ( dropOpen.top < 0 ) {
		dropOpen.top = 0;
	}
}

static void Dropdown_Open( itemDef_t *item ) {
	multiDef_t	*multi = (multiDef_t *)item->typeData;
	int			i, count, current;
	float		w;

	Multi_ListFiles( multi );
	count = Multi_Count( multi );
	if ( !count ) {
		return;
	}
	dropOpen.item = item;
	dropOpen.width = 0;
	for ( i = 0; i < count; i++ ) {
		w = DC->textWidth( Multi_Entry( multi, i, qtrue ), item->textscale, item->iMenuFont );
		if ( w > dropOpen.width ) {
			dropOpen.width = w;
		}
	}
	current = Multi_Current( item );
	dropOpen.hover = current < 0 ? 0 : current;
	dropOpen.top = dropOpen.hover - DROP_ROWS / 2;		// the value it has now in the middle
	Dropdown_Reveal( dropOpen.hover );
	dropOpen.mouseX = DC->cursorx;
	dropOpen.mouseY = DC->cursory;
}

static void Dropdown_Pick( int i ) {
	itemDef_t	*item = dropOpen.item;
	multiDef_t	*multi = (multiDef_t *)item->typeData;

	Dropdown_Close();
	if ( i >= 0 && i < Multi_Count( multi ) && item->cvar ) {
		DC->setCVar( item->cvar, Multi_Entry( multi, i, qfalse ) );
		Item_RunScript( item, item->action );
	}
}

static qboolean Dropdown_HandleKey( int key, qboolean down ) {
	rectDef_t	r;
	float		rowH;
	int			rows, count;

	if ( !dropOpen.item ) {
		return qfalse;
	}
	if ( !down ) {
		return qfalse;			// releases go on to the items (a press started a capture there)
	}
	Dropdown_Layout( &r, &rowH, &rows );
	count = Multi_Count( (multiDef_t *)dropOpen.item->typeData );
	switch ( key ) {
	case A_MOUSE1:
		if ( Rect_ContainsPoint( &r, DC->cursorx, DC->cursory ) ) {
			int i = dropOpen.top + (int)( ( DC->cursory - r.y - 2 ) / rowH );

			if ( DC->cursorx < r.x + r.w - ( count > rows ? 10 : 0 ) && i >= dropOpen.top && i < dropOpen.top + rows ) {
				Dropdown_Pick( i );
			} else if ( count > rows ) {	// on the scroll bar: that part of the list
				dropOpen.top = (int)( ( DC->cursory - r.y ) / r.h * count ) - rows / 2;
				Dropdown_Reveal( dropOpen.top < 0 ? 0 : dropOpen.top );
			}
		} else {
			Dropdown_Close();
		}
		return qtrue;
	case A_MOUSE2:
	case A_ESCAPE:
		Dropdown_Close();
		return qtrue;
	case A_MWHEELUP:
	case A_MWHEELDOWN:
		dropOpen.top += key == A_MWHEELUP ? -1 : 1;
		if ( dropOpen.top > count - rows ) {
			dropOpen.top = count - rows;
		}
		if ( dropOpen.top < 0 ) {
			dropOpen.top = 0;
		}
		return qtrue;
	case A_CURSOR_UP:
	case A_KP_8:
	case A_CURSOR_DOWN:
	case A_KP_2:
	case A_PAGE_UP:
	case A_KP_9:
	case A_PAGE_DOWN:
	case A_KP_3:
	case A_HOME:
	case A_KP_7:
	case A_END:
	case A_KP_1:
		if ( key == A_CURSOR_UP || key == A_KP_8 ) {
			dropOpen.hover--;
		} else if ( key == A_CURSOR_DOWN || key == A_KP_2 ) {
			dropOpen.hover++;
		} else if ( key == A_PAGE_UP || key == A_KP_9 ) {
			dropOpen.hover -= rows;
		} else if ( key == A_PAGE_DOWN || key == A_KP_3 ) {
			dropOpen.hover += rows;
		} else if ( key == A_HOME || key == A_KP_7 ) {
			dropOpen.hover = 0;
		} else {
			dropOpen.hover = count - 1;
		}
		if ( dropOpen.hover >= count ) {
			dropOpen.hover = count - 1;
		}
		if ( dropOpen.hover < 0 ) {
			dropOpen.hover = 0;
		}
		Dropdown_Reveal( dropOpen.hover );
		return qtrue;
	case A_ENTER:
	case A_KP_ENTER:
		Dropdown_Pick( dropOpen.hover );
		return qtrue;
	default:
		return qtrue;			// nothing else reaches the menu while the list is open
	}
}

static void Dropdown_Paint( void ) {
	static const vec4_t	dark = { 0.03f, 0.035f, 0.045f, 0.95f };
	itemDef_t			*item = dropOpen.item;
	const float			*panel = dark;
	menuDef_t			*parent;
	multiDef_t			*multi;
	rectDef_t			r;
	vec4_t				text, focus, fill;
	float				rowH;
	int					rows, count, current, i;

	if ( !item ) {
		return;
	}
	parent = (menuDef_t *)item->parent;
	if ( !parent || !( parent->window.flags & WINDOW_VISIBLE ) || !( item->window.flags & WINDOW_VISIBLE ) ) {
		Dropdown_Close();		// its menu closed
		return;
	}
	Dropdown_SayHover();
	multi = (multiDef_t *)item->typeData;
	count = Multi_Count( multi );
	if ( item->window.backColor[3] > 0 && item->window.style == WINDOW_STYLE_EMPTY ) {
		panel = item->window.backColor;		// the look's colour behind the list (an item that draws no fill of its own)
	}
	Dropdown_Layout( &r, &rowH, &rows );
	if ( ( DC->cursorx != dropOpen.mouseX || DC->cursory != dropOpen.mouseY )
		&& Rect_ContainsPoint( &r, DC->cursorx, DC->cursory ) && DC->cursorx < r.x + r.w - ( count > rows ? 10 : 0 ) ) {
		i = dropOpen.top + (int)( ( DC->cursory - r.y - 2 ) / rowH );
		if ( i >= dropOpen.top && i < dropOpen.top + rows && i < count ) {
			dropOpen.hover = i;
		}
	}
	dropOpen.mouseX = DC->cursorx;
	dropOpen.mouseY = DC->cursory;

	Vector4Copy( item->window.foreColor, text );
	text[3] = 1.0f;
	Vector4Copy( parent->focusColor, focus );
	focus[3] = 1.0f;
	DC->fillRect( r.x, r.y, r.w, r.h, panel );
	Vector4Copy( focus, fill );
	fill[3] = 0.7f;
	DC->drawRect( r.x, r.y, r.w, r.h, 1, fill );

	current = Multi_Current( item );
	for ( i = dropOpen.top; i < dropOpen.top + rows && i < count; i++ ) {
		float y = r.y + 2 + ( i - dropOpen.top ) * rowH;

		if ( i == dropOpen.hover ) {
			Vector4Copy( focus, fill );
			fill[3] = 0.25f;
			DC->fillRect( r.x + 2, y, r.w - 4 - ( count > rows ? 8 : 0 ), rowH, fill );
		}
		DC->drawText( r.x + 6, y + 3, item->textscale, i == current ? focus : text, Multi_Entry( multi, i, qtrue ), 0, 0,
			item->textStyle, item->iMenuFont );
	}
	if ( count > rows ) {		// the scroll bar: the part of the list that shows
		Vector4Copy( text, fill );
		fill[3] = 0.15f;
		DC->fillRect( r.x + r.w - 8, r.y + 2, 6, r.h - 4, fill );
		fill[3] = 0.6f;
		DC->fillRect( r.x + r.w - 8, r.y + 2 + ( r.h - 4 ) * dropOpen.top / count, 6, ( r.h - 4 ) * rows / count, fill );
	}
}

qboolean Item_TextField_HandleKey(itemDef_t *item, int key) {
	char buff[MAX_EDITFIELD];
	int len;
	itemDef_t *newItem = NULL;
	editFieldDef_t *editPtr = (editFieldDef_t*)item->typeData;

	if (item->cvar) {

		buff[0] = 0;
		DC->getCVarString(item->cvar, buff, sizeof(buff));
		len = (int)strlen(buff);

		if ( key & K_CHAR_FLAG ) {
			key &= ~K_CHAR_FLAG;

			if (key == CTRL('h') )	{	// ctrl-h is backspace
				if ( item->cursorPos > 0 ) {
					memmove( &buff[item->cursorPos - 1], &buff[item->cursorPos], len + 1 - item->cursorPos);
					item->cursorPos--;
				}
				DC->setCVar(item->cvar, buff);
	    		return qtrue;
			}

			if ( key == CTRL('a') )
			{
				item->cursorPos = 0;
				return qtrue;
			}

			if ( key == CTRL('e') )
			{
				item->cursorPos = (int)len;
				return qtrue;
			}

			//
			// ignore any non printable chars
			//
			if ( key < 32 || !item->cvar) {
			    return qtrue;
		    }

			if (item->type == ITEM_TYPE_NUMERICFIELD) {
				if (key < '0' || key > '9') {
					return qfalse;
				}
			}

			if (item->cursorPos >= editPtr->maxChars) {
				return qtrue;
			}

			if (!DC->getOverstrikeMode()) {
				if (len >= editPtr->maxChars) {
					return qtrue;
				}

				// fau - move at least one byte to keep '\0'
				memmove( &buff[item->cursorPos + 1], &buff[item->cursorPos], len + 1 - item->cursorPos );
			} else {
				// fau - nul-terminate!
				if (item->cursorPos >= len) {
					buff[len + 1] = '\0';
				}
			}

			buff[item->cursorPos] = key;

			DC->setCVar(item->cvar, buff);

			item->cursorPos++;

		} else {

			if ( key == A_DELETE || key == A_KP_PERIOD ) {
				if ( item->cursorPos < len ) {
					memmove( buff + item->cursorPos, buff + item->cursorPos + 1, len - item->cursorPos);
					DC->setCVar(item->cvar, buff);
				}
				return qtrue;
			}

			if ( key == A_CURSOR_RIGHT || key == A_KP_6 ) 
			{
				if (item->cursorPos < len) {
					item->cursorPos++;
				} 
				return qtrue;
			}

			if ( key == A_CURSOR_LEFT || key == A_KP_4 ) 
			{
				if ( item->cursorPos > 0 ) {
					item->cursorPos--;
				}
				return qtrue;
			}

			if ( key == A_HOME || key == A_KP_7 )
			{
				item->cursorPos = 0;
				return qtrue;
			}

			if ( key == A_END || key == A_KP_1 )
			{
				item->cursorPos = (int)len;
				return qtrue;
			}

			if ((key == A_INSERT && DC->isDown( A_SHIFT )) ||
				(tolower(key) == 'v' && DC->isDown( A_CTRL )))
			{
				char		clipboard[MAX_EDITFIELD];
				const char	*c = clipboard;

				DC->getClipboardData(clipboard, sizeof(clipboard));

				while(*c) {
					Item_TextField_HandleKey(item, (int)(*c) | K_CHAR_FLAG);
					c++;
				}
				return qtrue;
			}

			if ( key == A_INSERT || key == A_KP_0 ) {
				DC->setOverstrikeMode(!DC->getOverstrikeMode());
				return qtrue;
			}
		}

		if (key == A_TAB || key == A_CURSOR_DOWN || key == A_KP_2) {
			newItem = Menu_SetNextCursorItem(item->parent);
			if (newItem && (newItem->type == ITEM_TYPE_EDITFIELD || newItem->type == ITEM_TYPE_NUMERICFIELD)) {
				g_editItem = newItem;
			}
		}

		if (key == A_CURSOR_UP || key == A_KP_8) {
			newItem = Menu_SetPrevCursorItem(item->parent);
			if (newItem && (newItem->type == ITEM_TYPE_EDITFIELD || newItem->type == ITEM_TYPE_NUMERICFIELD)) {
				g_editItem = newItem;
			}
		}

		if ( key == A_ENTER || key == A_KP_ENTER || key == A_ESCAPE)  {
			return qfalse;
		}

		return qtrue;
	}
	return qfalse;

}

static void Scroll_TextScroll_AutoFunc (void *p) 
{
	scrollInfo_t *si = (scrollInfo_t*)p;

	if (DC->realTime > si->nextScrollTime) 
	{ 
		// need to scroll which is done by simulating a click to the item
		// this is done a bit sideways as the autoscroll "knows" that the item is a listbox
		// so it calls it directly
		Item_TextScroll_HandleKey(si->item, si->scrollKey, qtrue, qfalse);
		si->nextScrollTime = DC->realTime + si->adjustValue; 
	}

	if (DC->realTime > si->nextAdjustTime) 
	{
		si->nextAdjustTime = DC->realTime + SCROLL_TIME_ADJUST;
		if (si->adjustValue > SCROLL_TIME_FLOOR) 
		{
			si->adjustValue -= SCROLL_TIME_ADJUSTOFFSET;
		}
	}
}

static void Scroll_TextScroll_ThumbFunc(void *p) 
{
	scrollInfo_t *si = (scrollInfo_t*)p;
	rectDef_t	 r;
	int			 pos;
	int			 max;

	textScrollDef_t *scrollPtr = (textScrollDef_t*)si->item->typeData;

	if (DC->cursory != si->yStart) 
	{
		r.x = si->item->window.rect.x + si->item->window.rect.w - SCROLLBAR_SIZE - 1;
		r.y = si->item->window.rect.y + SCROLLBAR_SIZE + 1;
		r.h = si->item->window.rect.h - (SCROLLBAR_SIZE*2) - 2;
		r.w = SCROLLBAR_SIZE;
		max = Item_TextScroll_MaxScroll(si->item);
		//
		pos = (DC->cursory - r.y - SCROLLBAR_SIZE/2) * max / (r.h - SCROLLBAR_SIZE);
		if (pos < 0) 
		{
			pos = 0;
		}
		else if (pos > max) 
		{
			pos = max;
		}

		scrollPtr->startPos = pos;
		si->yStart = DC->cursory;
	}

	if (DC->realTime > si->nextScrollTime) 
	{ 
		// need to scroll which is done by simulating a click to the item
		// this is done a bit sideways as the autoscroll "knows" that the item is a listbox
		// so it calls it directly
		Item_TextScroll_HandleKey(si->item, si->scrollKey, qtrue, qfalse);
		si->nextScrollTime = DC->realTime + si->adjustValue; 
	}

	if (DC->realTime > si->nextAdjustTime) 
	{
		si->nextAdjustTime = DC->realTime + SCROLL_TIME_ADJUST;
		if (si->adjustValue > SCROLL_TIME_FLOOR) 
		{
			si->adjustValue -= SCROLL_TIME_ADJUSTOFFSET;
		}
	}
}

static void Scroll_ListBox_AutoFunc(void *p) {
	scrollInfo_t *si = (scrollInfo_t*)p;
	if (DC->realTime > si->nextScrollTime) { 
		// need to scroll which is done by simulating a click to the item
		// this is done a bit sideways as the autoscroll "knows" that the item is a listbox
		// so it calls it directly
		Item_ListBox_HandleKey(si->item, si->scrollKey, qtrue, qfalse);
		si->nextScrollTime = DC->realTime + si->adjustValue; 
	}

	if (DC->realTime > si->nextAdjustTime) {
		si->nextAdjustTime = DC->realTime + SCROLL_TIME_ADJUST;
		if (si->adjustValue > SCROLL_TIME_FLOOR) {
			si->adjustValue -= SCROLL_TIME_ADJUSTOFFSET;
		}
	}
}

static void Scroll_ListBox_ThumbFunc(void *p) {
	scrollInfo_t *si = (scrollInfo_t*)p;
	rectDef_t r;
	int pos, max;

	listBoxDef_t *listPtr = (listBoxDef_t*)si->item->typeData;
	if (si->item->window.flags & WINDOW_HORIZONTAL) {
		if (DC->cursorx == si->xStart) {
			return;
		}
		r.x = si->item->window.rect.x + SCROLLBAR_SIZE + 1;
		r.y = si->item->window.rect.y + si->item->window.rect.h - SCROLLBAR_SIZE - 1;
		r.h = SCROLLBAR_SIZE;
		r.w = si->item->window.rect.w - (SCROLLBAR_SIZE*2) - 2;
		max = Item_ListBox_MaxScroll(si->item);
		//
		pos = (DC->cursorx - r.x - SCROLLBAR_SIZE/2) * max / (r.w - SCROLLBAR_SIZE);
		if (pos < 0) {
			pos = 0;
		}
		else if (pos > max) {
			pos = max;
		}
		listPtr->startPos = pos;
		si->xStart = DC->cursorx;
	}
	else if (DC->cursory != si->yStart) {

		r.x = si->item->window.rect.x + si->item->window.rect.w - SCROLLBAR_SIZE - 1;
		r.y = si->item->window.rect.y + SCROLLBAR_SIZE + 1;
		r.h = si->item->window.rect.h - (SCROLLBAR_SIZE*2) - 2;
		r.w = SCROLLBAR_SIZE;
		max = Item_ListBox_MaxScroll(si->item);
		//
		pos = (DC->cursory - r.y - SCROLLBAR_SIZE/2) * max / (r.h - SCROLLBAR_SIZE);
		if (pos < 0) {
			pos = 0;
		}
		else if (pos > max) {
			pos = max;
		}
		listPtr->startPos = pos;
		si->yStart = DC->cursory;
	}

	if (DC->realTime > si->nextScrollTime) { 
		// need to scroll which is done by simulating a click to the item
		// this is done a bit sideways as the autoscroll "knows" that the item is a listbox
		// so it calls it directly
		Item_ListBox_HandleKey(si->item, si->scrollKey, qtrue, qfalse);
		si->nextScrollTime = DC->realTime + si->adjustValue; 
	}

	if (DC->realTime > si->nextAdjustTime) {
		si->nextAdjustTime = DC->realTime + SCROLL_TIME_ADJUST;
		if (si->adjustValue > SCROLL_TIME_FLOOR) {
			si->adjustValue -= SCROLL_TIME_ADJUSTOFFSET;
		}
	}
}

static void Scroll_Slider_ThumbFunc(void *p) {
	float x, value, cursorx;
	scrollInfo_t *si = (scrollInfo_t*)p;
	editFieldDef_t *editDef = si->item->typeData;

	if (si->item->text) {
		x = Item_ValueX( si->item );
	} else {
		x = si->item->window.rect.x;
	}

	cursorx = DC->cursorx;

	if (cursorx < x) {
		cursorx = x;
	} else if (cursorx > x + SLIDER_WIDTH) {
		cursorx = x + SLIDER_WIDTH;
	}
	value = cursorx - x;
	value /= SLIDER_WIDTH;
	value *= (editDef->maxVal - editDef->minVal);
	value += editDef->minVal;
	DC->setCVar(si->item->cvar, va("%f", value));
}

void Item_StartCapture(itemDef_t *item, int key) 
{
	int flags;
	switch (item->type) 
	{
	    case ITEM_TYPE_EDITFIELD:
		case ITEM_TYPE_NUMERICFIELD:
		case ITEM_TYPE_LISTBOX:
		{
			flags = Item_ListBox_OverLB(item, DC->cursorx, DC->cursory);
			if (flags & (WINDOW_LB_LEFTARROW | WINDOW_LB_RIGHTARROW)) {
				scrollInfo.nextScrollTime = DC->realTime + SCROLL_TIME_START;
				scrollInfo.nextAdjustTime = DC->realTime + SCROLL_TIME_ADJUST;
				scrollInfo.adjustValue = SCROLL_TIME_START;
				scrollInfo.scrollKey = key;
				scrollInfo.scrollDir = (flags & WINDOW_LB_LEFTARROW) ? qtrue : qfalse;
				scrollInfo.item = item;
				captureData = &scrollInfo;
				captureFunc = &Scroll_ListBox_AutoFunc;
				itemCapture = item;
			} else if (flags & WINDOW_LB_THUMB) {
				scrollInfo.scrollKey = key;
				scrollInfo.item = item;
				scrollInfo.xStart = DC->cursorx;
				scrollInfo.yStart = DC->cursory;
				captureData = &scrollInfo;
				captureFunc = &Scroll_ListBox_ThumbFunc;
				itemCapture = item;
			}
			break;
		}

		case ITEM_TYPE_TEXTSCROLL:
			flags = Item_TextScroll_OverLB (item, DC->cursorx, DC->cursory);
			if (flags & (WINDOW_LB_LEFTARROW | WINDOW_LB_RIGHTARROW)) 
			{
				scrollInfo.nextScrollTime = DC->realTime + SCROLL_TIME_START;
				scrollInfo.nextAdjustTime = DC->realTime + SCROLL_TIME_ADJUST;
				scrollInfo.adjustValue = SCROLL_TIME_START;
				scrollInfo.scrollKey = key;
				scrollInfo.scrollDir = (flags & WINDOW_LB_LEFTARROW) ? qtrue : qfalse;
				scrollInfo.item = item;
				captureData = &scrollInfo;
				captureFunc = &Scroll_TextScroll_AutoFunc;
				itemCapture = item;
			} 
			else if (flags & WINDOW_LB_THUMB) 
			{
				scrollInfo.scrollKey = key;
				scrollInfo.item = item;
				scrollInfo.xStart = DC->cursorx;
				scrollInfo.yStart = DC->cursory;
				captureData = &scrollInfo;
				captureFunc = &Scroll_TextScroll_ThumbFunc;
				itemCapture = item;
			}
			break;

		case ITEM_TYPE_SLIDER:
		{
			flags = Item_Slider_OverSlider(item, DC->cursorx, DC->cursory);
			if (flags & WINDOW_LB_THUMB) {
				scrollInfo.scrollKey = key;
				scrollInfo.item = item;
				scrollInfo.xStart = DC->cursorx;
				scrollInfo.yStart = DC->cursory;
				captureData = &scrollInfo;
				captureFunc = &Scroll_Slider_ThumbFunc;
				itemCapture = item;
			}
			break;
		}
	}
}

void Item_StopCapture(itemDef_t *item) {

}

qboolean Item_Slider_HandleKey(itemDef_t *item, int key, qboolean down) {
	float x, value, width, work;

	{	// left and right move a focused slider a twentieth of its range
		int step = Item_ValueKey( item, key );
		editFieldDef_t *stepDef = item->typeData;

		if ( step && stepDef && stepDef->maxVal > stepDef->minVal ) {
			value = DC->getCVarValue( item->cvar ) + step * ( stepDef->maxVal - stepDef->minVal ) / 20.0f;
			if ( value < stepDef->minVal ) {
				value = stepDef->minVal;
			} else if ( value > stepDef->maxVal ) {
				value = stepDef->maxVal;
			}
			DC->setCVar( item->cvar, va( "%f", value ) );
			return qtrue;
		}
	}

	//DC->Print("slider handle key\n");
	if (item->window.flags & WINDOW_HASFOCUS && item->cvar && Rect_ContainsPoint(&item->window.rect, DC->cursorx, DC->cursory)) {
		if (key == A_MOUSE1 || key == A_ENTER || key == A_MOUSE2 || key == A_MOUSE3) {
			editFieldDef_t *editDef = item->typeData;
			if (editDef) {
				rectDef_t testRect;
				width = SLIDER_WIDTH;
				if (item->text) {
					x = Item_ValueX( item );
				} else {
					x = item->window.rect.x;
				}

				testRect = item->window.rect;
				testRect.x = x;
				value = (float)SLIDER_THUMB_WIDTH / 2;
				testRect.x -= value;
				//DC->Print("slider x: %f\n", testRect.x);
				testRect.w = (SLIDER_WIDTH + (float)SLIDER_THUMB_WIDTH / 2);
				//DC->Print("slider w: %f\n", testRect.w);
				if (Rect_ContainsPoint(&testRect, DC->cursorx, DC->cursory)) {
					work = DC->cursorx - x;
					value = work / width;
					value *= (editDef->maxVal - editDef->minVal);
					// vm fuckage
					// value = (((float)(DC->cursorx - x)/ SLIDER_WIDTH) * (editDef->maxVal - editDef->minVal));
					value += editDef->minVal;
					DC->setCVar(item->cvar, va("%f", value));
					return qtrue;
				}
			}
		} else if (key == A_MWHEELUP || key == A_MWHEELDOWN) {
			editFieldDef_t *editDef = item->typeData;
			if (editDef) {
				float stepSize = (editDef->maxVal - editDef->minVal) / 50;
				value = DC->getCVarValue(item->cvar);

				if (key == A_MWHEELUP) {
					value += stepSize;
				} else {
					value -= stepSize;
				}

				if (value > editDef->maxVal) value = editDef->maxVal;
				if (value < editDef->minVal) value = editDef->minVal;

				DC->setCVar(item->cvar, va("%f", value));
				return qtrue;
			}
		}
	}
	DC->Print("slider handle key exit\n");
	return qfalse;
}


qboolean Item_HandleKey(itemDef_t *item, int key, qboolean down) {

	if (itemCapture) {
		Item_StopCapture(itemCapture);
		itemCapture = NULL;
		captureFunc = 0;
		captureData = NULL;
	} else {
	  // bk001206 - parentheses
		if ( down && ( key == A_MOUSE1 || key == A_MOUSE2 || key == A_MOUSE3 ) ) {
			Item_StartCapture(item, key);
		}
	}

	if (!down) {
		return qfalse;
	}

  switch (item->type) {
    case ITEM_TYPE_BUTTON:
      return qfalse;
      break;
    case ITEM_TYPE_RADIOBUTTON:
      return qfalse;
      break;
    case ITEM_TYPE_CHECKBOX:
      return qfalse;
      break;
    case ITEM_TYPE_EDITFIELD:
    case ITEM_TYPE_NUMERICFIELD:
		if (key == A_MOUSE1 || key == A_MOUSE2 || key == A_ENTER)
		{
			item->cursorPos = 0;
      //return Item_TextField_HandleKey(item, key);
		}
      return qfalse;
      break;
    case ITEM_TYPE_COMBO:
      return qfalse;
      break;
    case ITEM_TYPE_LISTBOX:
      return Item_ListBox_HandleKey(item, key, down, qfalse);
      break;
	case ITEM_TYPE_TEXTSCROLL:
      return Item_TextScroll_HandleKey(item, key, down, qfalse);
      break;
    case ITEM_TYPE_YESNO:
      return Item_YesNo_HandleKey(item, key);
      break;
    case ITEM_TYPE_MULTI:
      return Item_Multi_HandleKey(item, key);
      break;
    case ITEM_TYPE_OWNERDRAW:
      return Item_OwnerDraw_HandleKey(item, key);
      break;
    case ITEM_TYPE_BIND:
			return Item_Bind_HandleKey(item, key, down);
      break;
    case ITEM_TYPE_SLIDER:
      return Item_Slider_HandleKey(item, key, down);
      break;
    //case ITEM_TYPE_IMAGE:
    //  Item_Image_Paint(item);
    //  break;
    default:
      return qfalse;
      break;
  }

  //return qfalse;
}

void Item_Action(itemDef_t *item) {
  if (item) {
    Item_RunScript(item, item->action);
  }
}

itemDef_t *Menu_SetPrevCursorItem(menuDef_t *menu) {
  qboolean wrapped = qfalse;
	int oldCursor = menu->cursorItem;
  
  if (menu->cursorItem < 0) {
    menu->cursorItem = menu->itemCount-1;
    wrapped = qtrue;
  } 

  while (menu->cursorItem > -1) {
    
    menu->cursorItem--;
    if (menu->cursorItem < 0 && !wrapped) {
      wrapped = qtrue;
      menu->cursorItem = menu->itemCount -1;
    }

		if (Item_SetFocus(menu->items[menu->cursorItem], DC->cursorx, DC->cursory)) {
			Menu_HandleMouseMove(menu, menu->items[menu->cursorItem]->window.rect.x + 1, menu->items[menu->cursorItem]->window.rect.y + 1);
			if ( oldCursor > 0 && menu->items[oldCursor] ) Item_MouseLeave(menu->items[oldCursor]); // Stop highlighting the last element.
      return menu->items[menu->cursorItem];
    }
  }
	menu->cursorItem = oldCursor;
	return NULL;

}

itemDef_t *Menu_SetNextCursorItem(menuDef_t *menu) {

  qboolean wrapped = qfalse;
	int oldCursor = menu->cursorItem;


  if (menu->cursorItem == -1) {
    menu->cursorItem = 0;
    wrapped = qtrue;
  }

  while (menu->cursorItem < menu->itemCount) {

    menu->cursorItem++;
    if (menu->cursorItem >= menu->itemCount && !wrapped) {
      wrapped = qtrue;
      menu->cursorItem = 0;
    }
		if (Item_SetFocus(menu->items[menu->cursorItem], DC->cursorx, DC->cursory)) {
			Menu_HandleMouseMove(menu, menu->items[menu->cursorItem]->window.rect.x + 1, menu->items[menu->cursorItem]->window.rect.y + 1);
			if ( oldCursor > 0 && menu->items[oldCursor] ) Item_MouseLeave(menu->items[oldCursor]); // Stop highlighting the last element.
      return menu->items[menu->cursorItem];
    }
    
  }

	menu->cursorItem = oldCursor;
	return NULL;
}

static void Window_CloseCinematic(windowDef_t *window) {
	if (window->style == WINDOW_STYLE_CINEMATIC && window->cinematic >= 0) {
		DC->stopCinematic(window->cinematic);
		window->cinematic = -1;
	}
}

static void Menu_CloseCinematics(menuDef_t *menu) {
	if (menu) {
		int i;
		Window_CloseCinematic(&menu->window);
	  for (i = 0; i < menu->itemCount; i++) {
		  Window_CloseCinematic(&menu->items[i]->window);
			if (menu->items[i]->type == ITEM_TYPE_OWNERDRAW) {
				DC->stopCinematic(0-menu->items[i]->window.ownerDraw);
			}
	  }
	}
}

static void Display_CloseCinematics() {
	int i;
	for (i = 0; i < menuCount; i++) {
		Menu_CloseCinematics(&Menus[i]);
	}
}

void  Menus_Activate(menuDef_t *menu) {
	menu->window.flags |= (WINDOW_HASFOCUS | WINDOW_VISIBLE);
	if (menu->onOpen) {
		itemDef_t item;
		item.parent = menu;
		Item_RunScript(&item, menu->onOpen);
	}

	if (menu->soundName && *menu->soundName) {
//		DC->stopBackgroundTrack();					// you don't want to do this since it will reset s_rawend
		DC->startBackgroundTrack(menu->soundName, menu->soundName, qfalse);
	}

	menu->appearanceTime = 0;
	Display_CloseCinematics();

}

int Display_VisibleMenuCount() {
	int i, count;
	count = 0;
	for (i = 0; i < menuCount; i++) {
		if (Menus[i].window.flags & (WINDOW_FORCED | WINDOW_VISIBLE)) {
			count++;
		}
	}
	return count;
}

void Menus_HandleOOBClick(menuDef_t *menu, int key, qboolean down) {
	if (menu) {
		int i;
		// basically the behaviour we are looking for is if there are windows in the stack.. see if 
		// the cursor is within any of them.. if not close them otherwise activate them and pass the 
		// key on.. force a mouse move to activate focus and script stuff 
		if (down && menu->window.flags & WINDOW_OOB_CLICK) {
			Menu_RunCloseScript(menu);
			menu->window.flags &= ~(WINDOW_HASFOCUS | WINDOW_VISIBLE);
		}

		for (i = 0; i < menuCount; i++) {
			if (Menu_OverActiveItem(&Menus[i], DC->cursorx, DC->cursory)) {
				Menu_RunCloseScript(menu);
				menu->window.flags &= ~(WINDOW_HASFOCUS | WINDOW_VISIBLE);
				Menus_Activate(&Menus[i]);
				Menu_HandleMouseMove(&Menus[i], DC->cursorx, DC->cursory);
				Menu_HandleKey(&Menus[i], key, down);
			}
		}

		if (Display_VisibleMenuCount() == 0) {
			if (DC->Pause) {
				DC->Pause(qfalse);
			}
		}
		Display_CloseCinematics();
	}
}

static rectDef_t *Item_CorrectedTextRect(itemDef_t *item) {
	static rectDef_t rect;
	memset(&rect, 0, sizeof(rectDef_t));
	if (item) {
		rect = item->textRect;
		if (rect.w) {
			rect.y -= rect.h;
		}
	}
	return &rect;
}

// after a click: what is under the mouse now takes the focus, as a move of the mouse would give it, but
// quietly (the click made its own sound). A click can change what is there under a still mouse (a tab's
// selected look shows in the clicked tab's place), and its help line stays. Not when the click opened
// another menu over this one, which has the focus then
static void Menu_FocusUnderMouse( menuDef_t *menu ) {
	if ( !menu || !( menu->window.flags & WINDOW_HASFOCUS ) ) {
		return;
	}
	focusQuiet = qtrue;
	Menu_HandleMouseMove( menu, DC->cursorx, DC->cursory );
	focusQuiet = qfalse;
}

void Menu_HandleKey(menuDef_t *menu, int key, qboolean down) {
	int i;
	itemDef_t *item = NULL;
	qboolean inHandler = qfalse;

	if (inHandler) {
		return;
	}

	inHandler = qtrue;
	if (g_waitingForKey && down) {
		Item_Bind_HandleKey(g_bindItem, key, down);
		inHandler = qfalse;
		return;
	}

	// an open dropdown list takes the keys
	if ( Dropdown_HandleKey( key, down ) ) {
		inHandler = qfalse;
		return;
	}

	if (g_editingField && down) {
		if (!Item_TextField_HandleKey(g_editItem, key)) {
			g_editingField = qfalse;
			g_editItem = NULL;
			inHandler = qfalse;
			return;
		} else if (key == A_MOUSE1 || key == A_MOUSE2 || key == A_MOUSE3) {
			g_editingField = qfalse;
			g_editItem = NULL;
			Display_MouseMove(NULL, DC->cursorx, DC->cursory);
		} else if (key == A_TAB || key == A_CURSOR_UP || key == A_CURSOR_DOWN) {
			return;
		}
	}

	if (menu == NULL) {
		inHandler = qfalse;
		return;
	}

		// see if the mouse is within the window bounds and if so is this a mouse click
	if (down && !(menu->window.flags & WINDOW_POPUP) && !Rect_ContainsPoint(&menu->window.rect, DC->cursorx, DC->cursory)) {
		static qboolean inHandleKey = qfalse;
		// bk001206 - parentheses
		if (!inHandleKey && ( key == A_MOUSE1 || key == A_MOUSE2 || key == A_MOUSE3 ) ) {
			inHandleKey = qtrue;
			Menus_HandleOOBClick(menu, key, down);
			inHandleKey = qfalse;
			inHandler = qfalse;
			return;
		}
	}

	// the wheel over a list of the engine's settings that has more rows than show moves the list
	if ( down && ( key == A_MWHEELUP || key == A_MWHEELDOWN ) && EngineScroll_Wheel( menu, key ) ) {
		inHandler = qfalse;
		return;
	}

	// get the item with focus
	for (i = 0; i < menu->itemCount; i++) {
		if (menu->items[i]->window.flags & WINDOW_HASFOCUS) {
			item = menu->items[i];
		}
	}

	if (item != NULL) {
		if (Item_HandleKey(item, key, down)) {
			Item_Action(item);
			inHandler = qfalse;
			return;
		}
	}

	if (!down) {
		inHandler = qfalse;
		return;
	}

	// default handling
	switch ( key ) {

		case A_F11:
			if (DC->getCVarValue("developer")) {
				debugMode ^= 1;
			}
			break;

		case A_F12:
			if (DC->getCVarValue("developer")) {
				DC->executeText(EXEC_APPEND, "screenshot\n");
			}
			break;
		case A_KP_8:
		case A_CURSOR_UP:
			Menu_SetPrevCursorItem(menu);
			break;

		case A_ESCAPE:
			if (!g_waitingForKey && menu->onESC) {
				itemDef_t it;
		    it.parent = menu;
		    Item_RunScript(&it, menu->onESC);
			}
		    g_waitingForKey = qfalse;
			break;
		case A_TAB:
		case A_KP_2:
		case A_CURSOR_DOWN:
			Menu_SetNextCursorItem(menu);
			break;

		case A_MOUSE1:
		case A_MOUSE2:
			if (item) {
				if (item->type == ITEM_TYPE_TEXT) {
					if (Rect_ContainsPoint(Item_CorrectedTextRect(item), DC->cursorx, DC->cursory)) {
						Item_Action(item);
					}
				} else if (item->type == ITEM_TYPE_EDITFIELD || item->type == ITEM_TYPE_NUMERICFIELD) {
					if (Rect_ContainsPoint(&item->window.rect, DC->cursorx, DC->cursory)) {
						if ( Item_IsNameField( item ) ) {
							Menus_OpenByName( "edit_name" );		// the name has an editor of its own
							break;
						}
						item->cursorPos = 0;
						g_editingField = qtrue;
						g_editItem = item;
						DC->setOverstrikeMode(qtrue);
					}
				} else {
					if (Rect_ContainsPoint(&item->window.rect, DC->cursorx, DC->cursory)) {
						Item_Action(item);
					}
				}
				Menu_FocusUnderMouse( menu );
			}
			break;

		case A_JOY0:
		case A_JOY1:
		case A_JOY2:
		case A_JOY3:
		case A_JOY4:
		case A_AUX0:
		case A_AUX1:
		case A_AUX2:
		case A_AUX3:
		case A_AUX4:
		case A_AUX5:
		case A_AUX6:
		case A_AUX7:
		case A_AUX8:
		case A_AUX9:
		case A_AUX10:
		case A_AUX11:
		case A_AUX12:
		case A_AUX13:
		case A_AUX14:
		case A_AUX15:
		case A_AUX16:
			break;
		case A_KP_ENTER:
		case A_ENTER:
			if (item) {
				if ( Item_IsNameField( item ) ) {
					Menus_OpenByName( "edit_name" );
				} else if (item->type == ITEM_TYPE_EDITFIELD || item->type == ITEM_TYPE_NUMERICFIELD) {
					item->cursorPos = 0;
					g_editingField = qtrue;
					g_editItem = item;
					DC->setOverstrikeMode(qtrue);
				} else {
						Item_Action(item);
				}
			}
			break;
	}
	inHandler = qfalse;
}

void ToWindowCoords(float *x, float *y, windowDef_t *window) {
	if (window->border != 0) {
		*x += window->borderSize;
		*y += window->borderSize;
	} 
	*x += window->rect.x;
	*y += window->rect.y;
}

void Rect_ToWindowCoords(rectDef_t *rect, windowDef_t *window) {
	ToWindowCoords(&rect->x, &rect->y, window);
}

void Item_SetTextExtents(itemDef_t *item, int *width, int *height, const char *text) {
	const char *textPtr = (text) ? text : item->text;

	if (textPtr == NULL ) {
		return;
	}

	*width = item->textRect.w;
	*height = item->textRect.h;

	// keeps us from computing the widths and heights more than once
	if (*width == 0 || (item->type == ITEM_TYPE_OWNERDRAW && item->textalignment == ITEM_ALIGN_CENTER)) {
		int originalWidth = DC->textWidth(/*item->text*/textPtr, item->textscale, item->iMenuFont);

		if (item->type == ITEM_TYPE_OWNERDRAW && (item->textalignment == ITEM_ALIGN_CENTER || item->textalignment == ITEM_ALIGN_RIGHT)) 
		{
			originalWidth += DC->ownerDrawWidth(item->window.ownerDraw, item->textscale);
		} 
		else if (item->type == ITEM_TYPE_EDITFIELD && item->textalignment == ITEM_ALIGN_CENTER && item->cvar) 
		{
			char buff[256];
			DC->getCVarString(item->cvar, buff, 256);
			originalWidth += DC->textWidth(buff, item->textscale, item->iMenuFont);
		}

		*width = DC->textWidth(textPtr, item->textscale, item->iMenuFont);
		*height = DC->textHeight(textPtr, item->textscale, item->iMenuFont);
		item->textRect.w = *width;
		item->textRect.h = *height;
		item->textRect.x = item->textalignx;
		item->textRect.y = item->textaligny;
		if (item->textalignment == ITEM_ALIGN_RIGHT) {
			item->textRect.x = item->textalignx - originalWidth;
		} else if (item->textalignment == ITEM_ALIGN_CENTER) {
			item->textRect.x = item->textalignx - originalWidth / 2;
		}

		ToWindowCoords(&item->textRect.x, &item->textRect.y, &item->window);
	}
}

void Item_TextColor(itemDef_t *item, vec4_t *newColor) {
	vec4_t lowLight;
	menuDef_t *parent = (menuDef_t*)item->parent;

	Fade(&item->window.flags, &item->window.foreColor[3], parent->fadeClamp, &item->window.nextTime, parent->fadeCycle, qtrue, parent->fadeAmount);

	if (item->window.flags & WINDOW_HASFOCUS) {
		lowLight[0] = 0.8f * parent->focusColor[0];
		lowLight[1] = 0.8f * parent->focusColor[1];
		lowLight[2] = 0.8f * parent->focusColor[2];
		lowLight[3] = 0.8f * parent->focusColor[3];
		LerpColor(parent->focusColor,lowLight,*newColor,Item_FocusPulse(parent));
	} else if (item->textStyle == ITEM_TEXTSTYLE_BLINK && !((DC->realTime/BLINK_DIVISOR) & 1)) {
		lowLight[0] = 0.8f * item->window.foreColor[0];
		lowLight[1] = 0.8f * item->window.foreColor[1];
		lowLight[2] = 0.8f * item->window.foreColor[2];
		lowLight[3] = 0.8f * item->window.foreColor[3];
		LerpColor(item->window.foreColor,lowLight,*newColor,0.5f+0.5f*sin(DC->realTime / PULSE_DIVISOR));
	} else {
		memcpy(newColor, &item->window.foreColor, sizeof(vec4_t));
		// items can be enabled and disabled based on cvars
	}

	if (item->enableCvar && *item->enableCvar && item->cvarTest && *item->cvarTest) {
		if (item->cvarFlags & (CVAR_ENABLE | CVAR_DISABLE) && !Item_EnableShowViaCvar(item, CVAR_ENABLE)) {
			memcpy(newColor, &parent->disableColor, sizeof(vec4_t));
		}
	}
}

void Item_Text_AutoWrapped_Paint(itemDef_t *item) {
	char text[2048];
	const char *p, *textPtr, *newLinePtr;
	char buff[2048];
	int width, height, len, textWidth, newLine, newLineWidth;
	float y;
	vec4_t color;

	textWidth = 0;
	newLinePtr = NULL;

	if (item->text == NULL) {
		if (item->cvar == NULL) {
			return;
		}
		else {
			DC->getCVarString(item->cvar, text, sizeof(text));
			textPtr = text;
		}
	}
	else {
		textPtr = item->text;
	}
	if (*textPtr == '\0') {
		return;
	}
	Item_TextColor(item, &color);
	Item_SetTextExtents(item, &width, &height, textPtr);

	y = item->textaligny;
	len = 0;
	buff[0] = '\0';
	newLine = 0;
	newLineWidth = 0;
	p = textPtr;
	while (p) {
		if (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\0') {
			newLine = len;
			newLinePtr = p+1;
			newLineWidth = textWidth;
		}
		textWidth = DC->textWidth(buff, item->textscale, item->iMenuFont);
		if ( (newLine && textWidth > item->window.rect.w) || *p == '\n' || *p == '\0') {
			if (len) {
				if (item->textalignment == ITEM_ALIGN_LEFT) {
					item->textRect.x = item->textalignx;
				} else if (item->textalignment == ITEM_ALIGN_RIGHT) {
					item->textRect.x = item->textalignx - newLineWidth;
				} else if (item->textalignment == ITEM_ALIGN_CENTER) {
					item->textRect.x = item->textalignx - newLineWidth / 2;
				}
				item->textRect.y = y;
				ToWindowCoords(&item->textRect.x, &item->textRect.y, &item->window);
				//
				buff[newLine] = '\0';
				DC->drawText(item->textRect.x, item->textRect.y, item->textscale, color, buff, 0, 0, item->textStyle, item->iMenuFont);
			}
			if (*p == '\0') {
				break;
			}
			//
			y += height + 5;
			p = newLinePtr;
			len = 0;
			newLine = 0;
			newLineWidth = 0;
			continue;
		}
		buff[len++] = *p++;
		buff[len] = '\0';
	}
}

void Item_Text_Wrapped_Paint(itemDef_t *item) {
	char text[1024];
	const char *p, *start, *textPtr;
	char buff[1024];
	int width, height;
	float x, y;
	vec4_t color;

	// now paint the text and/or any optional images
	// default to left

	if (item->text == NULL) {
		if (item->cvar == NULL) {
			return;
		}
		else {
			DC->getCVarString(item->cvar, text, sizeof(text));
			textPtr = text;
		}
	}
	else {
		textPtr = item->text;
	}
	if (*textPtr == '\0') {
		return;
	}

	Item_TextColor(item, &color);
	Item_SetTextExtents(item, &width, &height, textPtr);

	x = item->textRect.x;
	y = item->textRect.y;
	start = textPtr;
	p = strchr(textPtr, '\r');
	while (p && *p) {
		strncpy(buff, start, p-start+1);
		buff[p-start] = '\0';
		DC->drawText(x, y, item->textscale, color, buff, 0, 0, item->textStyle, item->iMenuFont);
		y += height + 2;
		start += p - start + 1;
		p = strchr(p+1, '\r');
	}
	DC->drawText(x, y, item->textscale, color, start, 0, 0, item->textStyle, item->iMenuFont);
}

void Item_Text_Paint(itemDef_t *item) {
	char text[1024];
	const char *textPtr;
	int height, width;
	vec4_t color;

	if (item->window.flags & WINDOW_WRAPPED) {
		Item_Text_Wrapped_Paint(item);
		return;
	}
	if (item->window.flags & WINDOW_AUTOWRAPPED) {
		Item_Text_AutoWrapped_Paint(item);
		return;
	}

	if (item->text == NULL) {
		if (item->cvar == NULL) {
			return;
		}
		else {
			DC->getCVarString(item->cvar, text, sizeof(text));
			textPtr = text;
		}
	}
	else {
		textPtr = item->text;
	}

	{	// a row's label is not followed by its value, so its colon goes
		menuDef_t *rowParent = (menuDef_t*)item->parent;

		if ( rowParent && rowParent->rowValueX && item->text && item->type != ITEM_TYPE_TEXT ) {
			size_t n = strlen( textPtr );

			if ( n && n < sizeof( text ) && textPtr[n - 1] == ':' ) {
				Q_strncpyz( text, textPtr, sizeof( text ) );
				text[n - 1] = '\0';
				textPtr = text;
			}
		}
	}

	// this needs to go here as it sets extents for cvar types as well
	Item_SetTextExtents(item, &width, &height, textPtr);

	if (*textPtr == '\0') {
		return;
	}


	Item_TextColor(item, &color);

	//FIXME: this is a fucking mess
/*
	adjust = 0;
	if (item->textStyle == ITEM_TEXTSTYLE_OUTLINED || item->textStyle == ITEM_TEXTSTYLE_OUTLINESHADOWED) {
		adjust = 0.5;
	}

	if (item->textStyle == ITEM_TEXTSTYLE_SHADOWED || item->textStyle == ITEM_TEXTSTYLE_OUTLINESHADOWED) {
		Fade(&item->window.flags, &DC->Assets.shadowColor[3], DC->Assets.fadeClamp, &item->window.nextTime, DC->Assets.fadeCycle, qfalse);
		DC->drawText(item->textRect.x + DC->Assets.shadowX, item->textRect.y + DC->Assets.shadowY, item->textscale, DC->Assets.shadowColor, textPtr, adjust);
	}
*/


//	if (item->textStyle == ITEM_TEXTSTYLE_OUTLINED || item->textStyle == ITEM_TEXTSTYLE_OUTLINESHADOWED) {
//		Fade(&item->window.flags, &item->window.outlineColor[3], DC->Assets.fadeClamp, &item->window.nextTime, DC->Assets.fadeCycle, qfalse);
//		/*
//		Text_Paint(item->textRect.x-1, item->textRect.y-1, item->textscale, item->window.foreColor, textPtr, adjust);
//		Text_Paint(item->textRect.x, item->textRect.y-1, item->textscale, item->window.foreColor, textPtr, adjust);
//		Text_Paint(item->textRect.x+1, item->textRect.y-1, item->textscale, item->window.foreColor, textPtr, adjust);
//		Text_Paint(item->textRect.x-1, item->textRect.y, item->textscale, item->window.foreColor, textPtr, adjust);
//		Text_Paint(item->textRect.x+1, item->textRect.y, item->textscale, item->window.foreColor, textPtr, adjust);
//		Text_Paint(item->textRect.x-1, item->textRect.y+1, item->textscale, item->window.foreColor, textPtr, adjust);
//		Text_Paint(item->textRect.x, item->textRect.y+1, item->textscale, item->window.foreColor, textPtr, adjust);
//		Text_Paint(item->textRect.x+1, item->textRect.y+1, item->textscale, item->window.foreColor, textPtr, adjust);
//		*/
//		DC->drawText(item->textRect.x - 1, item->textRect.y + 1, item->textscale * 1.02, item->window.outlineColor, textPtr, adjust);
//	}

//DC->drawText(item->textRect.x, item->textRect.y, item->textscale, color, textPtr, 0, 0, item->textStyle);
	DC->drawText(item->textRect.x, item->textRect.y, item->textscale, color, textPtr, 0, 0, item->textStyle, item->iMenuFont);

	if (item->text2)	// Is there a second line of text?
	{
		Item_TextColor(item, &color);
//		DC->drawText(item->textRect.x + item->text2alignx, item->textRect.y + item->text2aligny, item->textscale, color, item->text2, 0, 0, item->textStyle);
		DC->drawText(item->textRect.x + item->text2alignx, item->textRect.y + item->text2aligny, item->textscale, color, item->text2, 0, 0, item->textStyle,item->iMenuFont);
	}

}



//float			trap_Cvar_VariableValue( const char *var_name );
//void			trap_Cvar_VariableStringBuffer( const char *var_name, char *buffer, int bufsize );

void Item_TextField_Paint(itemDef_t *item) {
	char buff[MAX_EDITFIELD];
	vec4_t newColor, lowLight;
	int offset;
	size_t len;
	menuDef_t *parent;
	editFieldDef_t *editPtr = (editFieldDef_t*)item->typeData;

	Item_Text_Paint(item);

	buff[0] = '\0';

	if (item->cvar) {
		DC->getCVarString(item->cvar, buff, sizeof(buff));
	} 

	// fau - what if the cvar has been changed in console? sanitize here.
	len = strlen(buff);
	item->cursorPos = Com_Clampi(0, len, item->cursorPos);
	editPtr->paintOffset = Com_Clampi(item->cursorPos - editPtr->maxPaintChars, item->cursorPos, editPtr->paintOffset);
	editPtr->paintOffset = Com_Clampi(0, len, editPtr->paintOffset);

	parent = (menuDef_t*)item->parent;

	if (item->window.flags & WINDOW_HASFOCUS) {
		lowLight[0] = 0.8 * parent->focusColor[0]; 
		lowLight[1] = 0.8 * parent->focusColor[1]; 
		lowLight[2] = 0.8 * parent->focusColor[2]; 
		lowLight[3] = 0.8 * parent->focusColor[3]; 
		LerpColor(parent->focusColor,lowLight,newColor,Item_FocusPulse(parent));
	} else {
		memcpy(&newColor, &item->window.foreColor, sizeof(vec4_t));
	}

	offset = (item->text && *item->text) ? 8 : 0;
	if ( offset && ( parent->rowValueX || item->valueX > 0 ) ) {	// the value column
		offset = Item_ValueX( item ) - ( item->textRect.x + item->textRect.w );
	}
	if (item->window.flags & WINDOW_HASFOCUS && g_editingField) {
		char cursor = DC->getOverstrikeMode() ? '_' : '|';
		DC->drawTextWithCursor(item->textRect.x + item->textRect.w + offset, item->textRect.y, item->textscale, newColor, buff + editPtr->paintOffset, item->cursorPos - editPtr->paintOffset , cursor, editPtr->maxPaintChars, item->textStyle, item->iMenuFont);
	} else if ( Item_IsNameField( item ) ) {
		// the player's name, edited in the name editor: all of it, smaller where the row is too narrow
		float	x = item->textRect.x + item->textRect.w + offset;
		float	y, scale = Item_FitScale( item, x, buff, &y );

		DC->drawText( x, y, scale, newColor, buff, 0, 0, item->textStyle, item->iMenuFont );
	} else {
//		DC->drawText(item->textRect.x + item->textRect.w + offset, item->textRect.y, item->textscale, newColor, buff + editPtr->paintOffset, 0, editPtr->maxPaintChars, item->textStyle);
		DC->drawText(item->textRect.x + item->textRect.w + offset, item->textRect.y, item->textscale, newColor, buff + editPtr->paintOffset, 0, editPtr->maxPaintChars, item->textStyle,item->iMenuFont);
	}
}

qboolean ItemParse_focusPlate( itemDef_t *item, int handle );
qboolean ItemParse_engineRows( itemDef_t *item, int handle );
qboolean ItemParse_setting( itemDef_t *item, int handle );
qboolean ItemParse_settingOverride( itemDef_t *item, int handle );
qboolean ItemParse_rowButton( itemDef_t *item, int handle );
qboolean ItemParse_dialogPart( itemDef_t *item, int handle );
qboolean ItemParse_dialogMaxH( itemDef_t *item, int handle );

// where a list row's text starts. The row's highlight is drawn from y + 2, elementHeight high, and
// stock draws the text at y: with the tall rows and small type of the row menus the text then sits
// in the upper half of its own highlight. In those menus (focusPlate) it is centred on it.
static float Item_ListTextY( itemDef_t *item, float y, float elementHeight ) {
	menuDef_t *parent = (menuDef_t*)item->parent;

	if ( parent && parent->focusPlate ) {
		return y + 2 + ( elementHeight - DC->textHeight( "A", item->textscale, item->iMenuFont ) ) / 2 - 1;
	}
	return y;
}

// what a slider's value reads as beside it: a share of 100 for a 0 to 1 setting (volume), the
// value itself for one with a meaning of its own (field of view in degrees, sensitivity, gamma).
// Digits are put together by hand: the QVM's printf has no precision.
static const char *Item_SliderValueText( editFieldDef_t *editDef, float value, float part ) {
	float range = editDef->maxVal - editDef->minVal;
	int n;

	if ( editDef->minVal == 0 && editDef->maxVal == 1 ) {
		return va( "%i", (int)( part * 100 + 0.5f ) );
	}
	if ( value < editDef->minVal ) {
		value = editDef->minVal;
	} else if ( value > editDef->maxVal ) {
		value = editDef->maxVal;
	}
	if ( range >= 20 ) {
		return va( "%i", (int)( value + 0.5f ) );
	}
	if ( range >= 2 ) {
		n = (int)( value * 10 + 0.5f );
		return va( "%i.%i", n / 10, n % 10 );
	}
	n = (int)( value * 100 + 0.5f );
	return va( "%i.%i%i", n / 100, ( n / 10 ) % 10, n % 10 );
}

// whether a choice's label is this stock string. Labels are translated when the menu is parsed,
// so the comparison is with the translation.
static qboolean Item_SwitchLabelIs( const char *label, const char *reference ) {
	char text[64];

	text[0] = 0;
	trap_SP_GetStringTextString( reference, text, sizeof( text ) );
	return (qboolean)( text[0] && !Q_stricmp( label, text ) );
}

// whether a two-way choice lists its "on" first ({ On 0  Off 1 }: stock's View Swaying)
static qboolean Item_SwitchInverted( multiDef_t *multiPtr ) {
	return (qboolean)( Item_SwitchLabelIs( multiPtr->cvarList[0], "MENUS0_ON" ) || Item_SwitchLabelIs( multiPtr->cvarList[0], "MENUS0_YES" ) );
}

// beside a switch Yes and No read On and Off, like every other switch
static const char *Item_SwitchLabel( const char *label ) {
	static char text[64];

	if ( Item_SwitchLabelIs( label, "MENUS0_YES" ) ) {
		trap_SP_GetStringTextString( "MENUS0_ON", text, sizeof( text ) );
		return text;
	}
	if ( Item_SwitchLabelIs( label, "MENUS0_NO" ) ) {
		trap_SP_GetStringTextString( "MENUS0_OFF", text, sizeof( text ) );
		return text;
	}
	return label;
}

// the switch of an off/on row; returns where the value's text starts
static float Item_PaintSwitch( itemDef_t *item, qboolean on ) {
	menuDef_t *parent = (menuDef_t*)item->parent;
	float x = Item_ValueX( item );
	qhandle_t shader = on ? DC->Assets.themeToggleOn : DC->Assets.themeToggleOff;

	if ( parent->rowValueX && shader ) {
		float h = 9;

		DC->setColor( NULL );
		DC->drawHandlePic( x, item->window.rect.y + ( item->window.rect.h - h ) / 2, 20, h, shader );
		x += 26;
	}
	return x;
}

void Item_YesNo_Paint(itemDef_t *item) {
	char	sYES[20];
	char	sNO[20];
	vec4_t newColor, lowLight;
	float value;
	menuDef_t *parent = (menuDef_t*)item->parent;

	value = (item->cvar) ? DC->getCVarValue(item->cvar) : 0;

	if (item->window.flags & WINDOW_HASFOCUS) {
		lowLight[0] = 0.8 * parent->focusColor[0]; 
		lowLight[1] = 0.8 * parent->focusColor[1]; 
		lowLight[2] = 0.8 * parent->focusColor[2]; 
		lowLight[3] = 0.8 * parent->focusColor[3]; 
		LerpColor(parent->focusColor,lowLight,newColor,Item_FocusPulse(parent));
	} else {
		memcpy(&newColor, &item->window.foreColor, sizeof(vec4_t));
	}


	// beside a switch every two-way setting reads On or Off, as the off/on choices do
	trap_SP_GetStringTextString((parent->rowValueX && DC->Assets.themeToggleOn) ? "MENUS0_ON" : "MENUS0_YES",sYES, sizeof(sYES));
	trap_SP_GetStringTextString((parent->rowValueX && DC->Assets.themeToggleOn) ? "MENUS0_OFF" : "MENUS0_NO", sNO,  sizeof(sNO));

	if (item->text) {
		Item_Text_Paint(item);
		DC->drawText(Item_PaintSwitch( item, value != 0 ), item->textRect.y, item->textscale, newColor, (value != 0) ? sYES : sNO, 0, 0, item->textStyle,item->iMenuFont);
	} else {
//		DC->drawText(item->textRect.x, item->textRect.y, item->textscale, newColor, (value != 0) ? sYES : sNO, 0, 0, item->textStyle);
		DC->drawText(item->textRect.x, item->textRect.y, item->textscale, newColor, (value != 0) ? sYES : sNO, 0, 0, item->textStyle,item->iMenuFont);
	}
}

void Item_Multi_Paint(itemDef_t *item) {
	vec4_t newColor, lowLight;
	const char *text = "";
	menuDef_t *parent = (menuDef_t*)item->parent;

	if (item->window.flags & WINDOW_HASFOCUS) {
		lowLight[0] = 0.8 * parent->focusColor[0]; 
		lowLight[1] = 0.8 * parent->focusColor[1]; 
		lowLight[2] = 0.8 * parent->focusColor[2]; 
		lowLight[3] = 0.8 * parent->focusColor[3]; 
		LerpColor(parent->focusColor,lowLight,newColor,Item_FocusPulse(parent));
	} else {
		memcpy(&newColor, &item->window.foreColor, sizeof(vec4_t));
	}

	if ( item->typeData && ((multiDef_t *)item->typeData)->segmented ) {
		Item_Segments_Paint( item );
		return;
	}

	text = Item_Multi_Setting(item);

	if (item->text) {
		multiDef_t *multiPtr = (multiDef_t*)item->typeData;
		float x = Item_ValueX( item );

		Item_Text_Paint(item);
		if ( parent->rowValueX && multiPtr ) {
			if ( multiPtr->count == 2 && !multiPtr->strDef && multiPtr->cvarValue[0] == 0 && multiPtr->cvarValue[1] == 1 ) {
				// off and on: a switch
				x = Item_PaintSwitch( item, ( DC->getCVarValue( item->cvar ) != 0 ) != Item_SwitchInverted( multiPtr ) );
				if ( DC->Assets.themeToggleOn ) {
					text = Item_SwitchLabel( text );
				}
			} else if ( item->window.flags & WINDOW_HASFOCUS ) {
				// a choice: arrows either side while it has focus
				DC->drawText( x - 9, item->textRect.y, item->textscale, parent->descColor, "<", 0, 0, item->textStyle, item->iMenuFont );
				DC->drawText( x + DC->textWidth( text, item->textscale, item->iMenuFont ) + 5, item->textRect.y, item->textscale,
					parent->descColor, ">", 0, 0, item->textStyle, item->iMenuFont );
			}
		}
		if ( multiPtr && multiPtr->drop && multiPtr->drop->box ) {
			// a frame from the value to the item's right edge, an arrow down at its right
			rectDef_t	*r = &item->window.rect;
			float		bx = x - 5, bw = r->x + r->w - bx, arrow = r->h * 0.5f, ax = r->x + r->w - arrow - 5;
			float		ay = r->y + ( r->h - arrow * 0.5f ) * 0.5f, scale = item->textscale, room = ax - 6 - x;
			float		width = DC->textWidth( text, scale, item->iMenuFont ), y = item->textRect.y;
			qboolean	over = (qboolean)( ( item->window.flags & WINDOW_HASFOCUS ) || Rect_ContainsPoint( r, DC->cursorx, DC->cursory ) );
			vec4_t		back = { 0, 0, 0, 0.45f }, line;
			int			i;

			memcpy( line, parent->descColor, sizeof( line ) );
			line[3] = over ? 1.0f : 0.6f;
			DC->fillRect( bx, r->y, bw, r->h, back );
			DC->drawRect( bx, r->y, bw, r->h, 1, line );
			for ( i = 0; i < (int)( arrow * 0.5f + 0.5f ); i++ ) {		// a triangle, a row a pixel
				DC->fillRect( ax + i, ay + i, arrow - 2 * i, 1, line );
			}
			if ( width > room && room > 8 ) {
				float	fit = scale * room / width;

				if ( fit < scale * 0.5f ) {
					fit = scale * 0.5f;
				}
				y += ( DC->textHeight( text, scale, item->iMenuFont ) - DC->textHeight( text, fit, item->iMenuFont ) ) * 0.5f;
				scale = fit;
			}
			DC->drawText( x, y, scale, newColor, text, 0, 0, item->textStyle, item->iMenuFont );
		} else if ( multiPtr && multiPtr->drop && multiPtr->drop->cvarPrefix ) {	// (the profiles: players' names)
			float	y, scale = Item_FitScale( item, x, text, &y );

			DC->drawText( x, y, scale, newColor, text, 0, 0, item->textStyle, item->iMenuFont );
		} else {
			DC->drawText(x, item->textRect.y, item->textscale, newColor, text, 0, 0, item->textStyle,item->iMenuFont);
		}
	} else {
//		DC->drawText(item->textRect.x, item->textRect.y, item->textscale, newColor, text, 0, 0, item->textStyle);
		DC->drawText(item->textRect.x, item->textRect.y, item->textscale, newColor, text, 0, 0, item->textStyle,item->iMenuFont);
	}
}


typedef struct {
	char	*command;
	int		id;
	int		defaultbind1;
	int		defaultbind2;
	int		bind1;
	int		bind2;
} bind_t;

typedef struct
{
	char*	name;
	float	defaultvalue;
	float	value;	
} configcvar_t;


static bind_t g_bindings[] = 
{
	{"+scores",			 A_TAB,				-1,		-1, -1},
	{"+button2",		 A_ENTER,			-1,		-1, -1},
	{"+speed", 			 A_SHIFT,			-1,		-1,	-1},
	{"+forward", 		 A_CURSOR_UP,		-1,		-1, -1},
	{"+back", 			 A_CURSOR_DOWN,		-1,		-1, -1},
	{"+moveleft",		 ',',				-1,		-1, -1},
	{"+moveright", 		 '.',				-1,		-1, -1},
	{"+moveup",			 A_SPACE,			-1,		-1, -1},
	{"+movedown",		 'c',				-1,		-1, -1},
	{"+left", 			 A_CURSOR_LEFT,		-1,		-1, -1},
	{"+right", 			 A_CURSOR_RIGHT,	-1,		-1, -1},
	{"+strafe", 		 A_ALT,				-1,		-1, -1},
	{"+lookup", 		 A_PAGE_DOWN,		-1,		-1, -1},
	{"+lookdown",	 	 A_DELETE,			-1,		-1, -1},
	{"+mlook", 			 '/',				-1,		-1, -1},
	{"centerview",		 A_END,				-1,		-1, -1},
//	{"+zoom", 			 -1,				-1,		-1, -1},
	{"weapon 1",		 '1',				-1,		-1, -1},
	{"weapon 2",		 '2',				-1,		-1, -1},
	{"weapon 3",		 '3',				-1,		-1, -1},
	{"weapon 4",		 '4',				-1,		-1, -1},
	{"weapon 5",		 '5',				-1,		-1, -1},
	{"weapon 6",		 '6',				-1,		-1, -1},
	{"weapon 7",		 '7',				-1,		-1, -1},
	{"weapon 8",		 '8',				-1,		-1, -1},
	{"weapon 9",		 '9',				-1,		-1, -1},
	{"weapon 10",		 '0',				-1,		-1, -1},
	{"saberAttackCycle", 'l',				-1,		-1, -1},
	{"weapon 11",		 -1,				-1,		-1, -1},
	{"weapon 12",		 -1,				-1,		-1, -1},
	{"weapon 13",		 -1,				-1,		-1, -1},
	{"+attack", 		 A_CTRL,			-1,		-1, -1},
	{"+altattack", 		-1,					-1,		-1,	-1},
	{"+use",			-1,					-1,		-1, -1},
	{"engage_duel",		'h',				-1,		-1, -1},
	{"+taunt",			'u',				-1,		-1, -1},
	{"weapprev",		 '[',				-1,		-1, -1},
	{"weapnext", 		 ']',				-1,		-1, -1},
	{"prevTeamMember",	'w',				-1,		-1, -1},
	{"nextTeamMember",	'r',				-1,		-1, -1},
	{"nextOrder",		't',				-1,		-1, -1},
	{"confirmOrder",	'y',				-1,		-1, -1},
	{"denyOrder",		'n',				-1,		-1, -1},
	{"taskOffense",		'o',				-1,		-1, -1},
	{"taskDefense",		'd',				-1,		-1, -1},
	{"taskPatrol",		'p',				-1,		-1, -1},
	{"taskCamp",		'c',				-1,		-1, -1},
	{"taskFollow",		'f',				-1,		-1, -1},
	{"taskRetrieve",	'v',				-1,		-1, -1},
	{"taskEscort",		'e',				-1,		-1, -1},
	{"taskOwnFlag",		'i',				-1,		-1, -1},
	{"taskSuicide",		'k',				-1,		-1, -1},
	{"tauntKillInsult", -1,					-1,		-1, -1},
	{"tauntPraise",		-1,					-1,		-1, -1},
	{"tauntTaunt",		-1,					-1,		-1, -1},
	{"tauntDeathInsult",-1,					-1,		-1, -1},
	{"tauntGauntlet",	-1,					-1,		-1, -1},
	{"scoresUp",		A_INSERT,			-1,		-1, -1},
	{"scoresDown",		A_DELETE,			-1,		-1, -1},
	{"messagemode",		-1,					-1,		-1, -1},
	{"messagemode2",	-1,					-1,		-1, -1},
	{"messagemode3",	-1,					-1,		-1, -1},
	{"messagemode4",	-1,					-1,		-1, -1},
	{"+use",			-1,					-1,		-1,	-1},
	{"+force_jump",		-1,					-1,		-1,	-1},
	{"force_throw",		A_F1,				-1,		-1,	-1},
	{"force_pull",		A_F2,				-1,		-1,	-1},
	{"force_speed",		A_F3,				-1,		-1,	-1},
	{"force_distract",	A_F4,				-1,		-1,	-1},
	{"force_heal",		A_F5,				-1,		-1,	-1},
	{"+force_grip",		A_F6,				-1,		-1,	-1},
	{"+force_lightning",A_F7,				-1,		-1,	-1},
//mp only
	{"+force_drain",	-1,					-1,		-1,	-1},
	{"force_rage",		-1,					-1,		-1,	-1},
	{"force_protect",	-1,					-1,		-1,	-1},
	{"force_absorb",	-1,					-1,		-1,	-1},
	{"force_healother",	-1,					-1,		-1,	-1},
	{"force_forcepowerother",	-1,			-1,		-1,	-1},
	{"force_seeing",	-1,					-1,		-1,	-1},

	{"+useforce",		-1,					-1,		-1,	-1},
	{"forcenext",		-1,					-1,		-1,	-1},
	{"forceprev",		-1,					-1,		-1,	-1},
	{"invnext",			-1,					-1,		-1,	-1},
	{"invprev",			-1,					-1,		-1,	-1},
	{"use_seeker",		-1,					-1,		-1,	-1},
	{"use_field",		-1,					-1,		-1,	-1},
	{"use_bacta",		-1,					-1,		-1,	-1},
	{"use_electrobinoculars",	-1,			-1,		-1,	-1},
	{"use_sentry",		-1,					-1,		-1,	-1},
	{"cg_thirdperson !",-1,					-1,		-1,	-1},
	{"saveDemo",		-1,					-1,		-1,	-1},
	{"saveDemoLast",	-1,					-1,		-1,	-1},
	{"musicnext",		-1,					-1,		-1,	-1},	// the music player (snd_dma.cpp)
	{"musicprev",		-1,					-1,		-1,	-1},
	{"musicpause",		-1,					-1,		-1,	-1},
};


static const int g_bindCount = sizeof(g_bindings) / sizeof(bind_t);

/*
=================
Controls_GetKeyAssignment
=================
*/
static void Controls_GetKeyAssignment (char *command, int *twokeys)
{
	int		count;
	int		j;
	char	b[256];

	twokeys[0] = twokeys[1] = -1;
	count = 0;

	for ( j = 0; j < MAX_KEYS; j++ )
	{
		DC->getBindingBuf( j, b, 256 );
		if ( *b == 0 ) {
			continue;
		}
		if ( !Q_stricmp( b, command ) ) {
			twokeys[count] = j;
			count++;
			if (count == 2) {
				break;
			}
		}
	}
}

/*
=================
Controls_GetConfig
=================
*/
void Controls_GetConfig( void )
{
	int		i;
	int		twokeys[2];

	// iterate each command, get its numeric binding
	for (i=0; i < g_bindCount; i++)
	{

		Controls_GetKeyAssignment(g_bindings[i].command, twokeys);

		g_bindings[i].bind1 = twokeys[0];
		g_bindings[i].bind2 = twokeys[1];
	}

	//s_controls.invertmouse.curvalue  = DC->getCVarValue( "m_pitch" ) < 0;
	//s_controls.smoothmouse.curvalue  = UI_ClampCvar( 0, 1, Controls_GetCvarValue( "m_filter" ) );
	//s_controls.alwaysrun.curvalue    = UI_ClampCvar( 0, 1, Controls_GetCvarValue( "cl_run" ) );
	//s_controls.autoswitch.curvalue   = UI_ClampCvar( 0, 1, Controls_GetCvarValue( "cg_autoswitch" ) );
	//s_controls.sensitivity.curvalue  = UI_ClampCvar( 2, 30, Controls_GetCvarValue( "sensitivity" ) );
	//s_controls.joyenable.curvalue    = UI_ClampCvar( 0, 1, Controls_GetCvarValue( "in_joystick" ) );
	//s_controls.joythreshold.curvalue = UI_ClampCvar( 0.05, 0.75, Controls_GetCvarValue( "joy_threshold" ) );
	//s_controls.freelook.curvalue     = UI_ClampCvar( 0, 1, Controls_GetCvarValue( "cl_freelook" ) );
}

/*
=================
Controls_SetConfig
=================
*/
void Controls_SetConfig(qboolean restart)
{
	int		i;

	// iterate each command, get its numeric binding
	for (i=0; i < g_bindCount; i++)
	{
		if (g_bindings[i].bind1 != -1)
		{	
			DC->setBinding( g_bindings[i].bind1, g_bindings[i].command );

			if (g_bindings[i].bind2 != -1)
				DC->setBinding( g_bindings[i].bind2, g_bindings[i].command );
		}
	}

	//if ( s_controls.invertmouse.curvalue )
	//	DC->setCVar("m_pitch", va("%f),-fabs( DC->getCVarValue( "m_pitch" ) ) );
	//else
	//	trap_Cvar_SetValue( "m_pitch", fabs( trap_Cvar_VariableValue( "m_pitch" ) ) );

	//trap_Cvar_SetValue( "m_filter", s_controls.smoothmouse.curvalue );
	//trap_Cvar_SetValue( "cl_run", s_controls.alwaysrun.curvalue );
	//trap_Cvar_SetValue( "cg_autoswitch", s_controls.autoswitch.curvalue );
	//trap_Cvar_SetValue( "sensitivity", s_controls.sensitivity.curvalue );
	//trap_Cvar_SetValue( "in_joystick", s_controls.joyenable.curvalue );
	//trap_Cvar_SetValue( "joy_threshold", s_controls.joythreshold.curvalue );
	//trap_Cvar_SetValue( "cl_freelook", s_controls.freelook.curvalue );
//
//	DC->executeText(EXEC_APPEND, "in_restart\n");
// ^--this is bad, it shows the cursor during map load, if you need to, add it as an exec cmd to use_joy or something.
}


int BindingIDFromName(const char *name) {
	int i;
  for (i=0; i < g_bindCount; i++)
	{
		if (Q_stricmp(name, g_bindings[i].command) == 0) {
			return i;
		}
	}
	return -1;
}

char g_nameBind1[32];
char g_nameBind2[32];

void BindingFromName(const char *cvar) {
	int		i, b1, b2;
	char	sOR[32];


	// iterate each command, set its default binding
	for (i=0; i < g_bindCount; i++)
	{
		if (Q_stricmp(cvar, g_bindings[i].command) == 0) {
			b1 = g_bindings[i].bind1;
			if (b1 == -1) {
				break;
			}
				DC->keynumToStringBuf( b1, g_nameBind1, 32 );
// do NOT do this or it corrupts asian text!!!					Q_strupr(g_nameBind1);

				b2 = g_bindings[i].bind2;
				if (b2 != -1)
				{
					DC->keynumToStringBuf( b2, g_nameBind2, 32 );
// do NOT do this or it corrupts asian text!!!					Q_strupr(g_nameBind2);

					trap_SP_GetStringTextString("MENUS3_KEYBIND_OR",sOR, sizeof(sOR));

					strcat( g_nameBind1, va(" %s ",sOR));
					strcat( g_nameBind1, g_nameBind2 );
				}
			return;
		}
	}
	strcpy(g_nameBind1, "???");
}

void Item_Slider_Paint(itemDef_t *item) {
	vec4_t newColor, lowLight;
	float x, y;
	// float value;
	menuDef_t *parent = (menuDef_t*)item->parent;

	// value = (item->cvar) ? DC->getCVarValue(item->cvar) : 0;

	if (item->window.flags & WINDOW_HASFOCUS) {
		lowLight[0] = 0.8 * parent->focusColor[0]; 
		lowLight[1] = 0.8 * parent->focusColor[1]; 
		lowLight[2] = 0.8 * parent->focusColor[2]; 
		lowLight[3] = 0.8 * parent->focusColor[3]; 
		LerpColor(parent->focusColor,lowLight,newColor,Item_FocusPulse(parent));
	} else {
		memcpy(&newColor, &item->window.foreColor, sizeof(vec4_t));
	}

	y = item->window.rect.y;
	if (item->text) {
		Item_Text_Paint(item);
		x = Item_ValueX( item );
	} else {
		x = item->window.rect.x;
	}
	if ( parent->rowValueX ) {
		// centred on the row, with its value beside it
		editFieldDef_t *editDef = item->typeData;

		y += ( item->window.rect.h - SLIDER_HEIGHT ) / 2;
		if ( editDef && item->cvar && editDef->maxVal > editDef->minVal ) {
			float part = ( DC->getCVarValue( item->cvar ) - editDef->minVal ) / ( editDef->maxVal - editDef->minVal );

			if ( part < 0 ) {
				part = 0;
			} else if ( part > 1 ) {
				part = 1;
			}
			DC->drawText( x + SLIDER_WIDTH + 10, item->textRect.y, item->textscale, newColor,
				Item_SliderValueText( editDef, DC->getCVarValue( item->cvar ), part ), 0, 0, item->textStyle, item->iMenuFont );
		}
		DC->setColor( NULL );
		DC->drawHandlePic( x, y, SLIDER_WIDTH, SLIDER_HEIGHT, DC->Assets.sliderBar );
		x = Item_Slider_ThumbPosition(item);
		DC->drawHandlePic( x - (SLIDER_THUMB_WIDTH / 2), y - 2, SLIDER_THUMB_WIDTH, SLIDER_THUMB_HEIGHT, DC->Assets.sliderThumb );
		return;
	}
	DC->setColor(newColor);
	DC->drawHandlePic( x, y, SLIDER_WIDTH, SLIDER_HEIGHT, DC->Assets.sliderBar );

	x = Item_Slider_ThumbPosition(item);
	DC->drawHandlePic( x - (SLIDER_THUMB_WIDTH / 2), y - 2, SLIDER_THUMB_WIDTH, SLIDER_THUMB_HEIGHT, DC->Assets.sliderThumb );

}

void Item_Bind_Paint(itemDef_t *item) 
{
	vec4_t newColor, lowLight;
	float value;
	int maxChars = 0;
	float	textScale,textWidth;
	int		textHeight,yAdj,startingXPos;


	menuDef_t *parent = (menuDef_t*)item->parent;
	editFieldDef_t *editPtr = (editFieldDef_t*)item->typeData;
	if (editPtr) 
	{
		maxChars = editPtr->maxPaintChars;
	}

	value = (item->cvar) ? DC->getCVarValue(item->cvar) : 0;

	if (item->window.flags & WINDOW_HASFOCUS) 
	{
		if (g_bindItem == item) 
		{
			lowLight[0] = 0.8f * 1.0f;
			lowLight[1] = 0.8f * 0.0f;
			lowLight[2] = 0.8f * 0.0f;
			lowLight[3] = 0.8f * 1.0f;
		} 
		else 
		{
			lowLight[0] = 0.8f * parent->focusColor[0]; 
			lowLight[1] = 0.8f * parent->focusColor[1]; 
			lowLight[2] = 0.8f * parent->focusColor[2]; 
			lowLight[3] = 0.8f * parent->focusColor[3]; 
		}
		LerpColor(parent->focusColor,lowLight,newColor,g_bindItem == item ? 0.5f + 0.5f * sin( DC->realTime / PULSE_DIVISOR ) : Item_FocusPulse(parent));
	} 
	else 
	{
		memcpy(&newColor, &item->window.foreColor, sizeof(vec4_t));
	}

	if (item->text) 
	{
		Item_Text_Paint(item);
		BindingFromName(item->cvar);

		// If the text runs past the limit bring the scale down until it fits.
		textScale = item->textscale;
		textWidth = DC->textWidth(g_nameBind1,(float) textScale, item->iMenuFont);
		startingXPos = Item_ValueX( item );

		while ((startingXPos + textWidth) >= SCREEN_WIDTH)
		{
			textScale -= .05f;
			textWidth = DC->textWidth(g_nameBind1,(float) textScale, item->iMenuFont);
		}

		// Try to adjust it's y placement if the scale has changed.
		yAdj = 0;
		if (textScale != item->textscale)
		{
			textHeight = DC->textHeight(g_nameBind1, item->textscale, item->iMenuFont);
			yAdj = textHeight - DC->textHeight(g_nameBind1, textScale, item->iMenuFont);
		}

		DC->drawText(startingXPos, item->textRect.y + yAdj, textScale, newColor, g_nameBind1, 0, maxChars, item->textStyle,item->iMenuFont);
	} 
	else 
	{
		DC->drawText(item->textRect.x, item->textRect.y, item->textscale, newColor, (value != 0) ? "FIXME" : "FIXME", 0, maxChars, item->textStyle,item->iMenuFont);
	}
}

qboolean Display_KeyBindPending() {
	return g_waitingForKey;
}

qboolean Item_Bind_HandleKey(itemDef_t *item, int key, qboolean down) {
	int			id;
	int			i;

	if (key == A_MOUSE1 && Rect_ContainsPoint(&item->window.rect, DC->cursorx, DC->cursory) && !g_waitingForKey)
	{
		if (down) {
			g_waitingForKey = qtrue;
			g_bindItem = item;
		}
		return qtrue;
	}
	else if (key == A_ENTER && !g_waitingForKey)
	{
		if (down) 
		{
			g_waitingForKey = qtrue;
			g_bindItem = item;
		}
		return qtrue;
	}
	else
	{
		if (!g_waitingForKey || g_bindItem == NULL) {
			return qfalse;
		}

		if (key & K_CHAR_FLAG) {
			return qtrue;
		}

		switch (key)
		{
			case A_ESCAPE:
				g_waitingForKey = qfalse;
				return qtrue;
	
			case A_BACKSPACE:
				id = BindingIDFromName(item->cvar);
				if (id != -1) 
				{
					if ( g_bindings[id].bind1 != -1 )
					{
						DC->setBinding ( g_bindings[id].bind1, "" );
					}
					
					if ( g_bindings[id].bind2 != -1 )
					{
						DC->setBinding ( g_bindings[id].bind2, "" );
					}
								
					g_bindings[id].bind1 = -1;
					g_bindings[id].bind2 = -1;
				}
				Controls_SetConfig(qtrue);
				g_waitingForKey = qfalse;
				g_bindItem = NULL;
				return qtrue;

			case '`':
				return qtrue;
		}
	}

	if (key != -1)
	{

		for (i=0; i < g_bindCount; i++)
		{

			if (g_bindings[i].bind2 == key) {
				g_bindings[i].bind2 = -1;
			}

			if (g_bindings[i].bind1 == key)
			{
				g_bindings[i].bind1 = g_bindings[i].bind2;
				g_bindings[i].bind2 = -1;
			}
		}
	}


	id = BindingIDFromName(item->cvar);

	if (id != -1) {
		if (key == -1) {
			if( g_bindings[id].bind1 != -1 ) {
				DC->setBinding( g_bindings[id].bind1, "" );
				g_bindings[id].bind1 = -1;
			}
			if( g_bindings[id].bind2 != -1 ) {
				DC->setBinding( g_bindings[id].bind2, "" );
				g_bindings[id].bind2 = -1;
			}
		}
		else if (g_bindings[id].bind1 == -1) {
			g_bindings[id].bind1 = key;
		}
		else if (g_bindings[id].bind1 != key && g_bindings[id].bind2 == -1) {
			g_bindings[id].bind2 = key;
		}
		else {
			DC->setBinding( g_bindings[id].bind1, "" );
			DC->setBinding( g_bindings[id].bind2, "" );
			g_bindings[id].bind1 = key;
			g_bindings[id].bind2 = -1;
		}						
	}

	Controls_SetConfig(qtrue);	
	g_waitingForKey = qfalse;

	return qtrue;
}

void Item_Model_Paint(itemDef_t *item) 
{
	float x, y, w, h;
	refdef_t refdef;
	refEntity_t		ent;
	vec3_t			mins, maxs, origin;
	vec3_t			angles;
	modelDef_t *modelPtr = (modelDef_t*)item->typeData;

	if (modelPtr == NULL) 
	{
		return;
	}

	// setup the refdef
	memset( &refdef, 0, sizeof( refdef ) );
	refdef.rdflags = RDF_NOWORLDMODEL;
	AxisClear( refdef.viewaxis );
	x = item->window.rect.x+1;
	y = item->window.rect.y+1;
	w = item->window.rect.w-2;
	h = item->window.rect.h-2;

	refdef.x = x * DC->xscale;
	refdef.y = y * DC->yscale;
	refdef.width = w * DC->xscale;
	refdef.height = h * DC->yscale;

	DC->modelBounds( item->asset, mins, maxs );

	origin[2] = -0.5f * ( mins[2] + maxs[2] );
	origin[1] = 0.5f * ( mins[1] + maxs[1] );

	// calculate distance so the model nearly fills the box
	if (qtrue) 
	{
		float len = 0.5f * ( maxs[2] - mins[2] );
		origin[0] = len / 0.268f;	// len / tan( fov/2 )
		//origin[0] = len / tan(w/2);
	} 
	else 
	{
		origin[0] = item->textscale;
	}
	refdef.fov_x = (modelPtr->fov_x) ? modelPtr->fov_x : w;
	refdef.fov_y = (modelPtr->fov_y) ? modelPtr->fov_y : h;

	refdef.fov_x = 45;
	refdef.fov_y = 45;

	//refdef.fov_x = (int)((float)refdef.width / 640.0f * 90.0f);
	//xx = refdef.width / tan( refdef.fov_x / 360 * M_PI );
	//refdef.fov_y = atan2( refdef.height, xx );
	//refdef.fov_y *= ( 360 / M_PI );

	DC->clearScene();

	refdef.time = DC->realTime;

	// add the model

	memset( &ent, 0, sizeof(ent) );

	//adjust = 5.0 * sin( (float)uis.realtime / 500 );
	//adjust = 360 % (int)((float)uis.realtime / 1000);
	//VectorSet( angles, 0, 0, 1 );

	// use item storage to track
/*	if (modelPtr->rotationSpeed) 
	{
		if (DC->realTime > item->window.nextTime) 
		{
			item->window.nextTime = DC->realTime + modelPtr->rotationSpeed;
			modelPtr->angle = (int)(modelPtr->angle + 1) % 360;
		}
	}
	VectorSet( angles, 0, modelPtr->angle, 0 );
*/
	VectorSet( angles, 0, (float)(refdef.time/20.0f), 0);

	AnglesToAxis( angles, ent.axis );

	ent.hModel = item->asset;
	VectorCopy( origin, ent.origin );
	VectorCopy( origin, ent.lightingOrigin );
	ent.renderfx = RF_LIGHTING_ORIGIN | RF_NOSHADOW;
	VectorCopy( ent.origin, ent.oldorigin );

	DC->addRefEntityToScene( &ent );
	DC->renderScene( &refdef );

}


void Item_Image_Paint(itemDef_t *item) {
	if (item == NULL) {
		return;
	}
	DC->drawHandlePic(item->window.rect.x+1, item->window.rect.y+1, item->window.rect.w-2, item->window.rect.h-2, item->asset);
}

void Item_TextScroll_Paint(itemDef_t *item) 
{
	float x, y, size, count, thumb;
	int	  i;
	textScrollDef_t *scrollPtr = (textScrollDef_t*)item->typeData;

	count = scrollPtr->iLineCount;

	// draw scrollbar to right side of the window
	x = item->window.rect.x + item->window.rect.w - SCROLLBAR_SIZE - 1;
	y = item->window.rect.y + 1;
	DC->drawHandlePic(x, y, SCROLLBAR_SIZE, SCROLLBAR_SIZE, DC->Assets.scrollBarArrowUp);
	y += SCROLLBAR_SIZE - 1;

	scrollPtr->endPos = scrollPtr->startPos;
	size = item->window.rect.h - (SCROLLBAR_SIZE * 2);
	DC->drawHandlePic(x, y, SCROLLBAR_SIZE, size+1, DC->Assets.scrollBar);
	y += size - 1;
	DC->drawHandlePic(x, y, SCROLLBAR_SIZE, SCROLLBAR_SIZE, DC->Assets.scrollBarArrowDown);
	
	// thumb
	thumb = Item_TextScroll_ThumbDrawPosition(item);
	if (thumb > y - SCROLLBAR_SIZE - 1) 
	{
		thumb = y - SCROLLBAR_SIZE - 1;
	}
	DC->drawHandlePic(x, thumb, SCROLLBAR_SIZE, SCROLLBAR_SIZE, DC->Assets.scrollBarThumb);

	// adjust size for item painting
	size = item->window.rect.h - 2;
	x	 = item->window.rect.x + 1;
	y	 = item->window.rect.y + 1;

	for (i = scrollPtr->startPos; i < count; i++) 
	{
		const char *text;

		text = scrollPtr->pLines[i];
		if (!text) 
		{
			continue;
		}

		DC->drawText(x + 4, y, item->textscale, item->window.foreColor, text, 0, 0, item->textStyle, item->iMenuFont);

		size -= scrollPtr->lineHeight;
		if (size < scrollPtr->lineHeight) 
		{
			scrollPtr->drawPadding = scrollPtr->lineHeight - size;
			break;
		}

		scrollPtr->endPos++;
		y += scrollPtr->lineHeight;
	}
}

void Item_ListBox_Paint(itemDef_t *item) {
	float x, y, size, count, i, thumb;
	qhandle_t image;
	qhandle_t optionalImage1, optionalImage2, optionalImage3, optionalImage4;
	listBoxDef_t *listPtr = (listBoxDef_t*)item->typeData;
	vec4_t hoverColor;

	if ( listPtr->elementStyle == LISTBOX_IMAGE ) { // The listbox type for images uses borderColor to outline elements
		Vector4Copy( item->window.borderColor, hoverColor );
		hoverColor[3] *= 0.3f;
	} else { // Other types of listbox have a specific outline color
		Vector4Copy( item->window.outlineColor, hoverColor );
		hoverColor[3] *= 0.5f;
	}

	// the listbox is horizontal or vertical and has a fixed size scroll bar going either direction
	// elements are enumerated from the DC and either text or image handles are acquired from the DC as well
	// textscale is used to size the text, textalignx and textaligny are used to size image elements
	// there is no clipping available so only the last completely visible item is painted
	count = DC->feederCount(item->special);
	// default is vertical if horizontal flag is not here
	if (item->window.flags & WINDOW_HORIZONTAL) {
		const char *text;

		// draw scrollbar in bottom of the window
		// bar
		x = item->window.rect.x + 1;
		y = item->window.rect.y + item->window.rect.h - SCROLLBAR_SIZE - 1;
		DC->drawHandlePic(x, y, SCROLLBAR_SIZE, SCROLLBAR_SIZE, DC->Assets.scrollBarArrowLeft);
		x += SCROLLBAR_SIZE - 1;
		size = item->window.rect.w - (SCROLLBAR_SIZE * 2);
		DC->drawHandlePic(x, y, size+1, SCROLLBAR_SIZE, DC->Assets.scrollBar);
		x += size - 1;
		DC->drawHandlePic(x, y, SCROLLBAR_SIZE, SCROLLBAR_SIZE, DC->Assets.scrollBarArrowRight);
		// thumb
		thumb = Item_ListBox_ThumbDrawPosition(item);//Item_ListBox_ThumbPosition(item);
		if (thumb > x - SCROLLBAR_SIZE - 1) {
			thumb = x - SCROLLBAR_SIZE - 1;
		}
		DC->drawHandlePic(thumb, y, SCROLLBAR_SIZE, SCROLLBAR_SIZE, DC->Assets.scrollBarThumb);
		//
		listPtr->endPos = listPtr->startPos;
		size = item->window.rect.w - 2;
		// items
		// size contains max available space
		if (listPtr->elementStyle == LISTBOX_IMAGE) {
			// fit = 0;
			x = item->window.rect.x + 1;
			y = item->window.rect.y + 1;
			for (i = listPtr->startPos; i < count; i++) {
				// always draw at least one
				// which may overdraw the box if it is too small for the element
				image = DC->feederItemImage(item->special, i);
				if (image) {
					DC->drawHandlePic(x+1, y+1, listPtr->elementWidth - 2, listPtr->elementHeight - 2, image);
				}

				if (i == item->cursorPos) {
					DC->drawRect(x, y, listPtr->elementWidth-1, listPtr->elementHeight-1, item->window.borderSize, item->window.borderColor);
				} else if ( i == listPtr->cursorPos && (item->window.flags & WINDOW_HASFOCUS) && (item->window.flags & WINDOW_MOUSEOVER) ) {
					DC->drawRect(x, y, listPtr->elementWidth-1, listPtr->elementHeight-1, item->window.borderSize, hoverColor);
				}

				size -= listPtr->elementWidth;
				if (size < listPtr->elementWidth) {
					listPtr->drawPadding = size; //listPtr->elementWidth - size;
					break;
				}
				x += listPtr->elementWidth;
				listPtr->endPos++;
				// fit++;
			}
		} else {
			//
		}

		text = DC->feederItemText(item->special, item->cursorPos, 0, &optionalImage1, &optionalImage2, &optionalImage3, &optionalImage4, NULL, NULL);
		if (text) 
		{
			DC->drawText(item->window.rect.x, item->window.rect.y+item->window.rect.h, item->textscale, item->window.foreColor, text, 0, 0, item->textStyle, item->iMenuFont);
		}
	} else {
		// draw scrollbar to right side of the window
		x = item->window.rect.x + item->window.rect.w - SCROLLBAR_SIZE - 1;
		y = item->window.rect.y + 1;
		DC->drawHandlePic(x, y, SCROLLBAR_SIZE, SCROLLBAR_SIZE, DC->Assets.scrollBarArrowUp);
		y += SCROLLBAR_SIZE - 1;

		listPtr->endPos = listPtr->startPos;
		size = item->window.rect.h - (SCROLLBAR_SIZE * 2);
		DC->drawHandlePic(x, y, SCROLLBAR_SIZE, size+1, DC->Assets.scrollBar);
		y += size - 1;
		DC->drawHandlePic(x, y, SCROLLBAR_SIZE, SCROLLBAR_SIZE, DC->Assets.scrollBarArrowDown);
		// thumb
		thumb = Item_ListBox_ThumbDrawPosition(item);//Item_ListBox_ThumbPosition(item);
		if (thumb > y - SCROLLBAR_SIZE - 1) {
			thumb = y - SCROLLBAR_SIZE - 1;
		}
		DC->drawHandlePic(x, thumb, SCROLLBAR_SIZE, SCROLLBAR_SIZE, DC->Assets.scrollBarThumb);

		// adjust size for item painting
		size = item->window.rect.h - 2;
		if (listPtr->elementStyle == LISTBOX_IMAGE) {
			// fit = 0;
			x = item->window.rect.x + 1;
			y = item->window.rect.y + 1;
			for (i = listPtr->startPos; i < count; i++) {
				// always draw at least one
				// which may overdraw the box if it is too small for the element
				image = DC->feederItemImage(item->special, i);
				if (image) {
					DC->drawHandlePic(x+1, y+1, listPtr->elementWidth - 2, listPtr->elementHeight - 2, image);
				}

				if (i == item->cursorPos) {
					DC->drawRect(x, y, listPtr->elementWidth - 1, listPtr->elementHeight - 1, item->window.borderSize, item->window.borderColor);
				} else if ( i == listPtr->cursorPos && (item->window.flags & WINDOW_HASFOCUS) && (item->window.flags & WINDOW_MOUSEOVER) ) {
					DC->drawRect(x, y, listPtr->elementWidth - 1, listPtr->elementHeight - 1, item->window.borderSize, hoverColor);
				}

				listPtr->endPos++;
				size -= listPtr->elementWidth;
				if (size < listPtr->elementHeight) {
					listPtr->drawPadding = listPtr->elementHeight - size;
					break;
				}
				y += listPtr->elementHeight;
				// fit++;
			}
		} else {
			x = item->window.rect.x + 1;
			y = item->window.rect.y + 1;
			for (i = listPtr->startPos; i < count; i++) {
				const char *text;
				// always draw at least one
				// which may overdraw the box if it is too small for the element

				if (listPtr->numColumns > 0) {
					int j;//, subX = listPtr->elementHeight;

					for (j = 0; j < listPtr->numColumns; j++) 
					{
						mvprotocol_t protocol;
						mvversion_t gameVersion;

						int imageStartX = listPtr->columnInfo[j].pos;
						text = DC->feederItemText(item->special, i, j, &optionalImage1, &optionalImage2, &optionalImage3, &optionalImage4, (qhandle_t*)&protocol, (qhandle_t*)&gameVersion);
						/*
						if (optionalImage >= 0) {
							DC->drawHandlePic(x + 4 + listPtr->columnInfo[j].pos, y - 1 + listPtr->elementHeight / 2, listPtr->columnInfo[j].width, listPtr->columnInfo[j].width, optionalImage);
						} 
						else 
						*/

						// Mark 1.03 and 1.04 servers BEFORE writing text (so the "box" is under the text, not over it)
						if (optionalImage4 >= 0 && menuInJK2MV)
						{
							if (gameVersion == VERSION_1_04 || protocol == PROTOCOL16)
							{
								vec4_t color = { 0.00f, 0.00f, 0.00f, 0.30f };
								DC->fillRect(x + 2, y + 2, item->window.rect.w - SCROLLBAR_SIZE - 4, listPtr->elementHeight, color);
							}
							else if (gameVersion == VERSION_1_03)
							{
								vec4_t color = { 1.00f, 1.00f, 1.00f, 0.10f };
								DC->fillRect(x + 2, y + 2, item->window.rect.w - SCROLLBAR_SIZE - 4, listPtr->elementHeight, color);
							}

						}

						if ( text )
						{
//							DC->drawText(x + 4 + listPtr->columnInfo[j].pos, y + listPtr->elementHeight, item->textscale, item->window.foreColor, text, 0, listPtr->columnInfo[j].maxChars, item->textStyle);
							DC->drawText(x + 4 + listPtr->columnInfo[j].pos, Item_ListTextY( item, y, listPtr->elementHeight ), item->textscale, item->window.foreColor, text, 0, listPtr->columnInfo[j].maxChars, item->textStyle, item->iMenuFont);
						}
						if ( j < listPtr->numColumns - 1 )
						{
							imageStartX = listPtr->columnInfo[j+1].pos;
						}
						DC->setColor( NULL );

						// serverversion icon
						if (optionalImage4 >= 0 && menuInJK2MV) {
							DC->drawHandlePic(540, y + 2, listPtr->elementHeight, listPtr->elementHeight, optionalImage4);
						}
						if (optionalImage3 >= 0) {
							DC->drawHandlePic(imageStartX - listPtr->elementHeight*3, y+2, listPtr->elementHeight, listPtr->elementHeight, optionalImage3);
						} 
						if (optionalImage2 >= 0) {
							DC->drawHandlePic(imageStartX - listPtr->elementHeight*2, y+2, listPtr->elementHeight, listPtr->elementHeight, optionalImage2);
						} 
						if (optionalImage1 >= 0) {
							DC->drawHandlePic(imageStartX - listPtr->elementHeight, y+2, listPtr->elementHeight, listPtr->elementHeight, optionalImage1);
						} 
					}
				} 
				else 
				{
					text = DC->feederItemText(item->special, i, 0, &optionalImage1, &optionalImage2, &optionalImage3, &optionalImage4, NULL, NULL);
					if (optionalImage1 >= 0 || optionalImage2 >= 0 || optionalImage3 >= 0 || optionalImage4 >= 0)
					{
						//DC->drawHandlePic(x + 4 + listPtr->elementHeight, y, listPtr->columnInfo[j].width, listPtr->columnInfo[j].width, optionalImage);
					} 
					else if (text) 
					{
//						DC->drawText(x + 4, y + listPtr->elementHeight, item->textscale, item->window.foreColor, text, 0, 0, item->textStyle);
						DC->drawText(x + 4, Item_ListTextY( item, y, listPtr->elementHeight ), item->textscale, item->window.foreColor, text, 0, 0, item->textStyle, item->iMenuFont);
					}
				}

				if (i == item->cursorPos) {
					DC->fillRect(x + 2, y + 2, item->window.rect.w - SCROLLBAR_SIZE - 4, listPtr->elementHeight, item->window.outlineColor);
				} else if ( i == listPtr->cursorPos && (item->window.flags & WINDOW_HASFOCUS) && (item->window.flags & WINDOW_MOUSEOVER) ) {
					DC->fillRect(x + 2, y + 2, item->window.rect.w - SCROLLBAR_SIZE - 4, listPtr->elementHeight, hoverColor);
				}

				size -= listPtr->elementHeight;
				if (size < listPtr->elementHeight) {
					listPtr->drawPadding = listPtr->elementHeight - size;
					break;
				}
				listPtr->endPos++;
				y += listPtr->elementHeight;
				// fit++;
			}
		}
	}
}


itemDef_t *uiPaintingItem;	// the owner draw being drawn: its item's look (colours, picture) is the draw's own

void Item_OwnerDraw_Paint(itemDef_t *item) {
	if (item == NULL) {
		return;
	}

	uiPaintingItem = item;
	if (DC->ownerDrawItem) {
		vec4_t color, lowLight;
		menuDef_t *parent = (menuDef_t*)item->parent;
		Fade(&item->window.flags, &item->window.foreColor[3], parent->fadeClamp, &item->window.nextTime, parent->fadeCycle, qtrue, parent->fadeAmount);
		memcpy(&color, &item->window.foreColor, sizeof(color));
		if (item->numColors > 0 && DC->getValue) {
			// if the value is within one of the ranges then set color to that, otherwise leave at default
			int i;
			float f = DC->getValue(item->window.ownerDraw);
			for (i = 0; i < item->numColors; i++) {
				if (f >= item->colorRanges[i].low && f <= item->colorRanges[i].high) {
					memcpy(&color, &item->colorRanges[i].color, sizeof(color));
					break;
				}
			}
		}

		if (item->window.flags & WINDOW_HASFOCUS) {
			lowLight[0] = 0.8f * parent->focusColor[0];
			lowLight[1] = 0.8f * parent->focusColor[1];
			lowLight[2] = 0.8f * parent->focusColor[2];
			lowLight[3] = 0.8f * parent->focusColor[3];
			LerpColor(parent->focusColor,lowLight,color,Item_FocusPulse(parent));
		} else if (item->textStyle == ITEM_TEXTSTYLE_BLINK && !((DC->realTime/BLINK_DIVISOR) & 1)) {
			lowLight[0] = 0.8 * item->window.foreColor[0]; 
			lowLight[1] = 0.8 * item->window.foreColor[1]; 
			lowLight[2] = 0.8 * item->window.foreColor[2]; 
			lowLight[3] = 0.8 * item->window.foreColor[3]; 
			LerpColor(item->window.foreColor,lowLight,color,0.5+0.5*sin(DC->realTime / PULSE_DIVISOR));
		}

		if (item->cvarFlags & (CVAR_ENABLE | CVAR_DISABLE) && !Item_EnableShowViaCvar(item, CVAR_ENABLE)) {
		  memcpy(color, parent->disableColor, sizeof(vec4_t)); // bk001207 - FIXME: Com_Memcpy
		}
	
		if (item->text) {
			Item_Text_Paint(item);
				if (item->text[0]) {
					// +8 is an offset kludge to properly align owner draw items that have text combined with them
					DC->ownerDrawItem(Item_ValueX( item ), item->window.rect.y, item->window.rect.w, item->window.rect.h, 0, item->textaligny, item->window.ownerDraw, item->window.ownerDrawFlags, item->alignment, item->special, item->textscale, color, item->window.background, item->textStyle,item->iMenuFont);
				} else {
					DC->ownerDrawItem(item->textRect.x + item->textRect.w, item->window.rect.y, item->window.rect.w, item->window.rect.h, 0, item->textaligny, item->window.ownerDraw, item->window.ownerDrawFlags, item->alignment, item->special, item->textscale, color, item->window.background, item->textStyle,item->iMenuFont);
				}
			} else {
			DC->ownerDrawItem(item->window.rect.x, item->window.rect.y, item->window.rect.w, item->window.rect.h, item->textalignx, item->textaligny, item->window.ownerDraw, item->window.ownerDrawFlags, item->alignment, item->special, item->textscale, color, item->window.background, item->textStyle,item->iMenuFont);
		}
	}
	uiPaintingItem = NULL;
}


void Item_Paint(itemDef_t *item) 
{
	vec4_t		red;
	menuDef_t *parent = (menuDef_t*)item->parent;
	int			xPos,textWidth;
	vec4_t		color = {1, 1, 1, 1};

	red[0] = red[3] = 1;
	red[1] = red[2] = 0;

	if (item == NULL) 
	{
		return;
	}

	if (item->window.flags & WINDOW_ORBITING) 
	{
		if (DC->realTime > item->window.nextTime) 
		{
			float rx, ry, a, c, s, w, h;
      
			item->window.nextTime = DC->realTime + item->window.offsetTime;
			// translate
			w = item->window.rectClient.w / 2;
			h = item->window.rectClient.h / 2;
			rx = item->window.rectClient.x + w - item->window.rectEffects.x;
			ry = item->window.rectClient.y + h - item->window.rectEffects.y;
			a = 3 * M_PI / 180;
			c = cos(a);
			s = sin(a);
			item->window.rectClient.x = (rx * c - ry * s) + item->window.rectEffects.x - w;
			item->window.rectClient.y = (rx * s + ry * c) + item->window.rectEffects.y - h;
			Item_UpdatePosition(item);
		}
	}


  if (item->window.flags & WINDOW_INTRANSITION) {
    if (DC->realTime > item->window.nextTime) {
      int done = 0;
      item->window.nextTime = DC->realTime + item->window.offsetTime;
			// transition the x,y
			if (item->window.rectClient.x == item->window.rectEffects.x) {
				done++;
			} else {
				if (item->window.rectClient.x < item->window.rectEffects.x) {
					item->window.rectClient.x += item->window.rectEffects2.x;
					if (item->window.rectClient.x > item->window.rectEffects.x) {
						item->window.rectClient.x = item->window.rectEffects.x;
						done++;
					}
				} else {
					item->window.rectClient.x -= item->window.rectEffects2.x;
					if (item->window.rectClient.x < item->window.rectEffects.x) {
						item->window.rectClient.x = item->window.rectEffects.x;
						done++;
					}
				}
			}
			if (item->window.rectClient.y == item->window.rectEffects.y) {
				done++;
			} else {
				if (item->window.rectClient.y < item->window.rectEffects.y) {
					item->window.rectClient.y += item->window.rectEffects2.y;
					if (item->window.rectClient.y > item->window.rectEffects.y) {
						item->window.rectClient.y = item->window.rectEffects.y;
						done++;
					}
				} else {
					item->window.rectClient.y -= item->window.rectEffects2.y;
					if (item->window.rectClient.y < item->window.rectEffects.y) {
						item->window.rectClient.y = item->window.rectEffects.y;
						done++;
					}
				}
			}
			if (item->window.rectClient.w == item->window.rectEffects.w) {
				done++;
			} else {
				if (item->window.rectClient.w < item->window.rectEffects.w) {
					item->window.rectClient.w += item->window.rectEffects2.w;
					if (item->window.rectClient.w > item->window.rectEffects.w) {
						item->window.rectClient.w = item->window.rectEffects.w;
						done++;
					}
				} else {
					item->window.rectClient.w -= item->window.rectEffects2.w;
					if (item->window.rectClient.w < item->window.rectEffects.w) {
						item->window.rectClient.w = item->window.rectEffects.w;
						done++;
					}
				}
			}
			if (item->window.rectClient.h == item->window.rectEffects.h) {
				done++;
			} else {
				if (item->window.rectClient.h < item->window.rectEffects.h) {
					item->window.rectClient.h += item->window.rectEffects2.h;
					if (item->window.rectClient.h > item->window.rectEffects.h) {
						item->window.rectClient.h = item->window.rectEffects.h;
						done++;
					}
				} else {
					item->window.rectClient.h -= item->window.rectEffects2.h;
					if (item->window.rectClient.h < item->window.rectEffects.h) {
						item->window.rectClient.h = item->window.rectEffects.h;
						done++;
					}
				}
			}

      Item_UpdatePosition(item);

      if (done == 4) {
        item->window.flags &= ~WINDOW_INTRANSITION;
      }

    }
  }

	if (item->window.ownerDrawFlags && DC->ownerDrawVisible) {
		if (!DC->ownerDrawVisible(item->window.ownerDrawFlags)) {
			item->window.flags &= ~WINDOW_VISIBLE;
		} else {
			item->window.flags |= WINDOW_VISIBLE;
		}
	}

	if (item->cvarFlags & (CVAR_SHOW | CVAR_HIDE)) {
		if (!Item_EnableShowViaCvar(item, CVAR_SHOW)) {
			return;
		}
	}

  if (item->window.flags & WINDOW_TIMEDVISIBLE) {

	}

	if (!(item->window.flags & WINDOW_VISIBLE)) 
	{
		return;
	}

	if ( item->engineScroll )
	{	// a row of a scrolling list: not drawn out of view; its list draws its bar (Menu_Paint)
		if ( !EngineScroll_Shows( item ) )
		{
			return;
		}
		item->engineScroll->painted = qtrue;
	}

	if ( parent->descWidth > 0 )
	{	// the focused item's label and help text in a panel
		if ( ( item->window.flags & WINDOW_HASFOCUS ) && ( item->descText || item->descTextLong ) && !Display_KeyBindPending() )
		{
			Item_PaintDescPanel( item, parent );
		}
	}
	else if ((item->window.flags & WINDOW_MOUSEOVER))
	{
		if (item->descText && !Display_KeyBindPending())
		{
			// Make DOUBLY sure that this item should have desctext.
		    if (!Rect_ContainsPoint(&item->window.rect, DC->cursorx, DC->cursory)) 
			{	// It isn't something that should, because it isn't live anymore.
				item->window.flags &= ~WINDOW_MOUSEOVER;
			}
			else
			{	// Draw the desctext
				const char *textPtr = item->descText;

				Item_TextColor(item, &color);

				{// stupid C language
					float fDescScale = parent->descScale ? parent->descScale : 1;
					float fDescScaleCopy = fDescScale;
					int iYadj = 0;
					while (1)
					{
						textWidth = DC->textWidth(textPtr,fDescScale, FONT_MEDIUM);

						if (parent->descAlignment == ITEM_ALIGN_RIGHT)
						{
							xPos = parent->descX - textWidth;	// Right justify
						}
						else if (parent->descAlignment == ITEM_ALIGN_CENTER)
						{
							xPos = parent->descX - (textWidth/2);	// Center justify
						}
						else										// Left justify	
						{
							xPos = parent->descX;
						}

						if (parent->descAlignment == ITEM_ALIGN_CENTER)
						{
							// only this one will auto-shrink the scale until we eventually fit...
							//
							if (xPos + textWidth > (SCREEN_WIDTH-4)) {
								fDescScale -= 0.001f;
								continue;
							}
						}

						// Try to adjust it's y placement if the scale has changed...
						//
						if (fDescScale != fDescScaleCopy)
						{
							int iOriginalTextHeight = DC->textHeight(textPtr, fDescScaleCopy, FONT_MEDIUM);
							iYadj = iOriginalTextHeight - DC->textHeight(textPtr, fDescScale, FONT_MEDIUM);
						}

						DC->drawText(xPos, parent->descY + iYadj, fDescScale, parent->descColor, textPtr, 0, 0, item->textStyle, FONT_MEDIUM);
						break;
					}
				}
			}
		}
	}

  // paint the rect first.. 
	if ( ( parent->focusPlate || item->focusPlate ) && ( item->window.flags & WINDOW_HASFOCUS ) && !( item->window.flags & WINDOW_DECORATION )
		&& item->type != ITEM_TYPE_LISTBOX && item->type != ITEM_TYPE_MODEL && item->type != ITEM_TYPE_TEXTSCROLL
		&& ( ( item->text && item->text[0] ) || item->type == ITEM_TYPE_OWNERDRAW ) )
	{	// the plate behind the row that has focus, fading in. Which item and since when is kept
		// per menu: with a pop-up over a page two menus each paint a focused item every frame, and
		// one shared timer was restarted by each in turn, so neither plate ever showed.
		vec4_t plateColor;

		if ( parent->plateItem != item ) {
			parent->plateItem = item;
			parent->plateTime = DC->realTime;
		}
		plateColor[0] = plateColor[1] = plateColor[2] = 1;
		plateColor[3] = ( DC->realTime - parent->plateTime ) / 120.0f;
		if ( plateColor[3] > 1 ) {
			plateColor[3] = 1;
		}
		DC->setColor( plateColor );
		// an item of another shape than its rectangle (a slanted tab) brings a plate of that shape
		DC->drawHandlePic( item->window.rect.x, item->window.rect.y, item->window.rect.w, item->window.rect.h,
			item->focusPlate ? item->focusPlate : parent->focusPlate );
		DC->setColor( NULL );
	}

  Window_Paint(&item->window, parent->fadeAmount , parent->fadeClamp, parent->fadeCycle);

  if (debugMode) {
		vec4_t color;
		rectDef_t *r = Item_CorrectedTextRect(item);
    color[1] = color[3] = 1;
    color[0] = color[2] = 0;
    DC->drawRect(r->x, r->y, r->w, r->h, 1, color);
  }

  //DC->drawRect(item->window.rect.x, item->window.rect.y, item->window.rect.w, item->window.rect.h, 1, red);

  switch (item->type) {
    case ITEM_TYPE_OWNERDRAW:
      Item_OwnerDraw_Paint(item);
      break;
    case ITEM_TYPE_TEXT:
    case ITEM_TYPE_BUTTON:
      Item_Text_Paint(item);
      break;
    case ITEM_TYPE_RADIOBUTTON:
      break;
    case ITEM_TYPE_CHECKBOX:
      break;
    case ITEM_TYPE_EDITFIELD:
    case ITEM_TYPE_NUMERICFIELD:
      Item_TextField_Paint(item);
      break;
    case ITEM_TYPE_COMBO:
      break;
    case ITEM_TYPE_LISTBOX:
      Item_ListBox_Paint(item);
      break;
	case ITEM_TYPE_TEXTSCROLL:
	  Item_TextScroll_Paint ( item );
	  break;
    //case ITEM_TYPE_IMAGE:
    //  Item_Image_Paint(item);
    //  break;
    case ITEM_TYPE_MODEL:
      Item_Model_Paint(item);
      break;
    case ITEM_TYPE_YESNO:
      Item_YesNo_Paint(item);
      break;
    case ITEM_TYPE_MULTI:
      Item_Multi_Paint(item);
      break;
    case ITEM_TYPE_BIND:
      Item_Bind_Paint(item);
      break;
    case ITEM_TYPE_SLIDER:
      Item_Slider_Paint(item);
      break;
    default:
      break;
  }

}

void Menu_Init(menuDef_t *menu) {
	memset(menu, 0, sizeof(menuDef_t));
	menu->cursorItem = -1;
	menu->fadeAmount = DC->Assets.fadeAmount;
	menu->fadeClamp = DC->Assets.fadeClamp;
	menu->fadeCycle = DC->Assets.fadeCycle;
	Window_Init(&menu->window);
}

itemDef_t *Menu_GetFocusedItem(menuDef_t *menu) {
  int i;
  if (menu) {
    for (i = 0; i < menu->itemCount; i++) {
      if (menu->items[i]->window.flags & WINDOW_HASFOCUS) {
        return menu->items[i];
      }
    }
  }
  return NULL;
}

menuDef_t *Menu_GetFocused() {
  int i;
  for (i = 0; i < menuCount; i++) {
    if (Menus[i].window.flags & WINDOW_HASFOCUS && Menus[i].window.flags & WINDOW_VISIBLE) {
      return &Menus[i];
    }
  }
  return NULL;
}

// a list of that feeder: other items use special too (an owner draw's number, e.g. which row's picture)
static qboolean Item_IsFeederList(itemDef_t *item, int feeder) {
	return item->special == feeder && item->type == ITEM_TYPE_LISTBOX && item->typeData;
}

void Menu_ScrollFeeder(menuDef_t *menu, int feeder, qboolean down) {
	if (menu) {
		int i;
    for (i = 0; i < menu->itemCount; i++) {
			if (Item_IsFeederList(menu->items[i], feeder)) {
				Item_ListBox_HandleKey(menu->items[i], (down) ? A_CURSOR_DOWN : A_CURSOR_UP, qtrue, qtrue);
				return;
			}
		}
	}
}



void Menu_SetFeederSelection(menuDef_t *menu, int feeder, int index, const char *name) {
	if (menu == NULL) {
		if (name == NULL) {
			menu = Menu_GetFocused();
		} else {
			menu = Menus_FindByName(name);
		}
	}

	if (menu) {
		int i;
    for (i = 0; i < menu->itemCount; i++) {
			if (Item_IsFeederList(menu->items[i], feeder)) {
				if (index == 0) {
					listBoxDef_t *listPtr = (listBoxDef_t*)menu->items[i]->typeData;
					listPtr->cursorPos = 0;
					listPtr->startPos = 0;
				}
				menu->items[i]->cursorPos = index;
				DC->feederSelection(menu->items[i]->special, menu->items[i]->cursorPos);
				return;
			}
		}
	}
}

qboolean Menus_AnyFullScreenVisible() {
  int i;
  for (i = 0; i < menuCount; i++) {
    if (Menus[i].window.flags & WINDOW_VISIBLE && Menus[i].fullScreen) {
			return qtrue;
    }
  }
  return qfalse;
}

menuDef_t *Menus_ActivateByName(const char *p) {
  int i;
  menuDef_t *m = NULL;
	menuDef_t *focus = Menu_GetFocused();
	// the others lose the focus first: a menu its onOpen opens (a relay's, a pop-up's) keeps it, wherever
	// it is in the list (one after it lost it again when this was done in the same pass)
  for (i = 0; i < menuCount; i++) {
    if (Q_stricmp(Menus[i].window.name, p) != 0) {
      Menus[i].window.flags &= ~WINDOW_HASFOCUS;
    }
  }
  for (i = 0; i < menuCount; i++) {
    if (Q_stricmp(Menus[i].window.name, p) == 0) {
	    m = &Menus[i];
			Menus_Activate(m);
			if (openMenuCount < MAX_OPEN_MENUS && focus != NULL) {
				menuStack[openMenuCount++] = focus;
			}
    }
  }
	Display_CloseCinematics();

	// Want to handle a mouse move on the new menu in case your already over an item
	Menu_HandleMouseMove ( m, DC->cursorx, DC->cursory );

	return m;
}


void Item_Init(itemDef_t *item) {
	memset(item, 0, sizeof(itemDef_t));
	item->textscale = 0.55f;
	Window_Init(&item->window);
}

void Menu_HandleMouseMove(menuDef_t *menu, float x, float y) {
  int i, pass;
  qboolean focusSet = qfalse;

  itemDef_t *overItem;
  if (menu == NULL) {
    return;
  }

  if (!(menu->window.flags & (WINDOW_VISIBLE | WINDOW_FORCED))) {
    return;
  }

	if (itemCapture) {
		//Item_MouseMove(itemCapture, x, y);
		return;
	}

	if (g_waitingForKey || g_editingField) {
		return;
	}

  // FIXME: this is the whole issue of focus vs. mouse over.. 
  // need a better overall solution as i don't like going through everything twice
  for (pass = 0; pass < 2; pass++) {
    for (i = 0; i < menu->itemCount; i++) {
      // turn off focus each item
      // menu->items[i].window.flags &= ~WINDOW_HASFOCUS;

      if (!(menu->items[i]->window.flags & (WINDOW_VISIBLE | WINDOW_FORCED))) {
        continue;
      }

			// items can be enabled and disabled based on cvars
			if (menu->items[i]->cvarFlags & (CVAR_ENABLE | CVAR_DISABLE) && !Item_EnableShowViaCvar(menu->items[i], CVAR_ENABLE)) {
				continue;
			}

			if (menu->items[i]->cvarFlags & (CVAR_SHOW | CVAR_HIDE) && !Item_EnableShowViaCvar(menu->items[i], CVAR_SHOW)) {
				continue;
			}



      if (Rect_ContainsPoint(&menu->items[i]->window.rect, x, y)) {
				if (pass == 1) {
					overItem = menu->items[i];
					if (overItem->type == ITEM_TYPE_TEXT && overItem->text) {
						if (!Rect_ContainsPoint(Item_CorrectedTextRect(overItem), x, y)) {
							continue;
						}
					}
					// if we are over an item
					if (IsVisible(overItem->window.flags)) {
						// different one
						Item_MouseEnter(overItem, x, y);
						// Item_SetMouseOver(overItem, qtrue);

						// if item is not a decoration see if it can take focus
						if (!focusSet) {
							focusSet = Item_SetFocus(overItem, x, y);
						}
					}
				}
      } else if (menu->items[i]->window.flags & WINDOW_MOUSEOVER) {
          Item_MouseLeave(menu->items[i]);
          Item_SetMouseOver(menu->items[i], qfalse);
      }
    }
  }

}

menuDef_t *uiPaintingMenu;	// the menu Menu_Paint is drawing, for owner draws that read the mouse

void Menu_Paint(menuDef_t *menu, qboolean forcePaint) {
	int i;

	if (menu == NULL) {
		return;
	}
	uiPaintingMenu = menu;

	if (!(menu->window.flags & WINDOW_VISIBLE) &&  !forcePaint) {
		return;
	}

	if (menu->window.ownerDrawFlags && DC->ownerDrawVisible && !DC->ownerDrawVisible(menu->window.ownerDrawFlags)) {
		return;
	}
	
	if (forcePaint) {
		menu->window.flags |= WINDOW_FORCED;
	}

	// draw the background if necessary
	if (menu->fullScreen) {
		// implies a background shader
		// FIXME: make sure we have a default shader if fullscreen is set with no background
		DC->drawHandlePic( 0, 0, DC->screenWidth, DC->screenHeight, menu->window.background );
	} else if (menu->window.background) {
		// this allows a background shader without being full screen
		//UI_DrawHandlePic(menu->window.rect.x, menu->window.rect.y, menu->window.rect.w, menu->window.rect.h, menu->backgroundShader);
	}

	// paint the background and or border
	Window_Paint(&menu->window, menu->fadeAmount, menu->fadeClamp, menu->fadeCycle );

	// the engine's settings lists: places whose rows are hidden now take no room
	for ( i = 0; i < engineScrollCount; i++ ) {
		if ( engineScrolls[i].menu == menu ) {
			EngineScroll_Collapse( &engineScrolls[i] );
		}
	}

	// Loop through all items for the menu and paint them
	for (i = 0; i < menu->itemCount; i++) 
	{
		if (!menu->items[i]->appearanceSlot)
		{
			Item_Paint(menu->items[i]);
		}
		else // Timed order of appearance
		{
			if (menu->appearanceTime < DC->realTime)	// Time to show another item
			{
				menu->appearanceTime = DC->realTime + menu->appearanceIncrement;
				menu->appearanceCnt++;
			}

			if (menu->items[i]->appearanceSlot<=menu->appearanceCnt)
			{
				Item_Paint(menu->items[i]);
			}
		}
	}

	EngineScroll_Paint( menu );

	if (debugMode) {
		vec4_t color;
		color[0] = color[2] = color[3] = 1;
		color[1] = 0;
		DC->drawRect(menu->window.rect.x, menu->window.rect.y, menu->window.rect.w, menu->window.rect.h, 1, color);
	}
}

/*
===============
Item_ValidateTypeData
===============
*/
void Item_ValidateTypeData(itemDef_t *item) 
{
	if (item->typeData) 
	{
		return;
	}

	if (item->type == ITEM_TYPE_LISTBOX) 
	{
		item->typeData = UI_Alloc(sizeof(listBoxDef_t));
		memset(item->typeData, 0, sizeof(listBoxDef_t));
	}
	else if (item->type == ITEM_TYPE_EDITFIELD || item->type == ITEM_TYPE_NUMERICFIELD || item->type == ITEM_TYPE_YESNO || item->type == ITEM_TYPE_BIND || item->type == ITEM_TYPE_SLIDER || item->type == ITEM_TYPE_TEXT) 
	{
		editFieldDef_t *editPtr;

		item->typeData = UI_Alloc(sizeof(editFieldDef_t));
		memset(item->typeData, 0, sizeof(editFieldDef_t));

		editPtr = (editFieldDef_t*)item->typeData;
		editPtr->maxChars = MAX_EDITFIELD - 1;
		editPtr->maxPaintChars = MAX_EDITFIELD - 1;
	} 
	else if (item->type == ITEM_TYPE_MULTI) 
	{
		item->typeData = UI_Alloc(sizeof(multiDef_t));
		memset(item->typeData, 0, sizeof(multiDef_t));
	} 
	else if (item->type == ITEM_TYPE_MODEL) 
	{
		item->typeData = UI_Alloc(sizeof(modelDef_t));
	}
	else if (item->type == ITEM_TYPE_TEXTSCROLL )
	{
		item->typeData = UI_Alloc(sizeof(textScrollDef_t));
	}
}

/*
===============
Keyword Hash
===============
*/

#define KEYWORDHASH_SIZE	512

typedef struct keywordHash_s
{
	char *keyword;
	qboolean (*func)(itemDef_t *item, int handle);
	struct keywordHash_s *next;
} keywordHash_t;

int KeywordHash_Key(char *keyword) {
	int register hash, i;

	hash = 0;
	for (i = 0; keyword[i] != '\0'; i++) {
		if (keyword[i] >= 'A' && keyword[i] <= 'Z')
			hash += (keyword[i] + ('a' - 'A')) * (119 + i);
		else
			hash += keyword[i] * (119 + i);
	}
	hash = (hash ^ (hash >> 10) ^ (hash >> 20)) & (KEYWORDHASH_SIZE-1);
	return hash;
}

void KeywordHash_Add(keywordHash_t *table[], keywordHash_t *key) {
	int hash;

	hash = KeywordHash_Key(key->keyword);
/*
	if (table[hash]) {
		int collision = qtrue;
	}
*/
	key->next = table[hash];
	table[hash] = key;
}

keywordHash_t *KeywordHash_Find(keywordHash_t *table[], char *keyword)
{
	keywordHash_t *key;
	int hash;

	hash = KeywordHash_Key(keyword);
	for (key = table[hash]; key; key = key->next) {
		if (!Q_stricmp(key->keyword, keyword))
			return key;
	}
	return NULL;
}

/*
===============
Item Keyword Parse functions
===============
*/

// name <string>
qboolean ItemParse_name( itemDef_t *item, int handle ) {
	if (!PC_String_Parse(handle, &item->window.name)) {
		return qfalse;
	}
	return qtrue;
}

// name <string>
qboolean ItemParse_focusSound( itemDef_t *item, int handle ) {
	const char *temp;
	if (!PC_String_Parse(handle, &temp)) {
		return qfalse;
	}
	item->focusSound = DC->registerSound(temp);
	return qtrue;
}


// text <string>
qboolean ItemParse_text( itemDef_t *item, int handle ) {
	if (!PC_String_Parse(handle, &item->text)) {
		return qfalse;
	}
	return qtrue;
}

/*
===============
ItemParse_descText 
	text <string>
===============
*/
qboolean ItemParse_descText( itemDef_t *item, int handle) 
{

	if (!PC_String_Parse(handle, &item->descText))
	{
		return qfalse;
	}
	if ( item->engineSetting ) {	// a menu's own help for a setting of the list: its long one too
		item->descTextLong = NULL;
	}

	return qtrue;
}

/*
===============
ItemParse_descTextLong
	descTextLong <string>: a longer help text. A menu with a help panel (descWidth) shows it in
	place of descText; menus that show the help on one line (Jedi Knight II's own) keep descText.
	The engine's settings list gives it where descText is too short to say what a setting does.
===============
*/
qboolean ItemParse_descTextLong( itemDef_t *item, int handle )
{
	return PC_String_Parse( handle, &item->descTextLong );

}


/*
===============
ItemParse_text 
	text <string>
===============
*/
qboolean ItemParse_text2( itemDef_t *item, int handle) 
{

	if (!PC_String_Parse(handle, &item->text2))
	{
		return qfalse;
	}

	return qtrue;

}

/*
===============
ItemParse_text2alignx 
===============
*/
qboolean ItemParse_text2alignx( itemDef_t *item, int handle) 
{
	if (!PC_Float_Parse(handle, &item->text2alignx)) 
	{
		return qfalse;
	}
	return qtrue;
}

/*
===============
ItemParse_text2aligny 
===============
*/
qboolean ItemParse_text2aligny( itemDef_t *item, int handle) 
{
	if (!PC_Float_Parse(handle, &item->text2aligny)) 
	{
		return qfalse;
	}
	return qtrue;
}

// group <string>
qboolean ItemParse_group( itemDef_t *item, int handle ) {
	if (!PC_String_Parse(handle, &item->window.group)) {
		return qfalse;
	}
	return qtrue;
}

// asset_model <string>
qboolean ItemParse_asset_model( itemDef_t *item, int handle ) {
	const char *temp;
	modelDef_t *modelPtr;
	Item_ValidateTypeData(item);
	modelPtr = (modelDef_t*)item->typeData;

	if (!PC_String_Parse(handle, &temp)) {
		return qfalse;
	}
	item->asset = DC->registerModel(temp);
	modelPtr->angle = rand() % 360;
	return qtrue;
}

// asset_shader <string>
qboolean ItemParse_asset_shader( itemDef_t *item, int handle ) {
	const char *temp;

	if (!PC_String_Parse(handle, &temp)) {
		return qfalse;
	}
	item->asset = DC->registerShaderNoMip(temp);
	return qtrue;
}

// model_origin <number> <number> <number>
qboolean ItemParse_model_origin( itemDef_t *item, int handle ) {
	modelDef_t *modelPtr;
	Item_ValidateTypeData(item);
	modelPtr = (modelDef_t*)item->typeData;

	if (PC_Float_Parse(handle, &modelPtr->origin[0])) {
		if (PC_Float_Parse(handle, &modelPtr->origin[1])) {
			if (PC_Float_Parse(handle, &modelPtr->origin[2])) {
				return qtrue;
			}
		}
	}
	return qfalse;
}

// model_fovx <number>
qboolean ItemParse_model_fovx( itemDef_t *item, int handle ) {
	modelDef_t *modelPtr;
	Item_ValidateTypeData(item);
	modelPtr = (modelDef_t*)item->typeData;

	if (!PC_Float_Parse(handle, &modelPtr->fov_x)) {
		return qfalse;
	}
	return qtrue;
}

// model_fovy <number>
qboolean ItemParse_model_fovy( itemDef_t *item, int handle ) {
	modelDef_t *modelPtr;
	Item_ValidateTypeData(item);
	modelPtr = (modelDef_t*)item->typeData;

	if (!PC_Float_Parse(handle, &modelPtr->fov_y)) {
		return qfalse;
	}
	return qtrue;
}

// model_rotation <integer>
qboolean ItemParse_model_rotation( itemDef_t *item, int handle ) {
	modelDef_t *modelPtr;
	Item_ValidateTypeData(item);
	modelPtr = (modelDef_t*)item->typeData;

	if (!PC_Int_Parse(handle, &modelPtr->rotationSpeed)) {
		return qfalse;
	}
	return qtrue;
}

// model_angle <integer>
qboolean ItemParse_model_angle( itemDef_t *item, int handle ) {
	modelDef_t *modelPtr;
	Item_ValidateTypeData(item);
	modelPtr = (modelDef_t*)item->typeData;

	if (!PC_Int_Parse(handle, &modelPtr->angle)) {
		return qfalse;
	}
	return qtrue;
}

// rect <rectangle>
qboolean ItemParse_rect( itemDef_t *item, int handle ) {
	if (!PC_Rect_Parse(handle, &item->window.rectClient)) {
		return qfalse;
	}
	return qtrue;
}

/*
===============
ItemParse_flag
	style <integer>
===============
*/
qboolean ItemParse_flag( itemDef_t *item, int handle) 
{
	int		i;
	const char	*tempStr;

	if (!PC_String_Parse(handle, &tempStr))
	{
		return qfalse;
	}

	i=0;
	while (styles[i])
	{
		if (Q_stricmp(tempStr,itemFlags[i].string)==0)
		{
			item->window.flags |= itemFlags[i].value;
			break;
		}
		i++;
	}

	if (itemFlags[i].string == NULL)
	{
		Com_Printf(S_COLOR_YELLOW "Unknown item style value '%s'\n", tempStr);
	}

	return qtrue;
}

/*
===============
ItemParse_style 
	style <integer>
===============
*/
qboolean ItemParse_style( itemDef_t *item, int handle) 
{
	if (!PC_Int_Parse(handle, &item->window.style))
	{
		Com_Printf(S_COLOR_YELLOW "Unknown item style value\n");
		return qfalse;
	}

	return qtrue;
}


// decoration
qboolean ItemParse_decoration( itemDef_t *item, int handle ) {
	item->window.flags |= WINDOW_DECORATION;
	return qtrue;
}

// notselectable
qboolean ItemParse_notselectable( itemDef_t *item, int handle ) {
	listBoxDef_t *listPtr;
	Item_ValidateTypeData(item);
	listPtr = (listBoxDef_t*)item->typeData;
	if (item->type == ITEM_TYPE_LISTBOX && listPtr) {
		listPtr->notselectable = qtrue;
	}
	return qtrue;
}

// manually wrapped
qboolean ItemParse_wrapped( itemDef_t *item, int handle ) {
	item->window.flags |= WINDOW_WRAPPED;
	return qtrue;
}

// auto wrapped
qboolean ItemParse_autowrapped( itemDef_t *item, int handle ) {
	item->window.flags |= WINDOW_AUTOWRAPPED;
	return qtrue;
}


// horizontalscroll
qboolean ItemParse_horizontalscroll( itemDef_t *item, int handle ) {
	item->window.flags |= WINDOW_HORIZONTAL;
	return qtrue;
}

/*
===============
ItemParse_type 
	type <integer>
===============
*/
qboolean ItemParse_type( itemDef_t *item, int handle  ) 
{
//	int		i,holdInt;

	if (!PC_Int_Parse(handle, &item->type)) 
	{
		return qfalse;
	}
	Item_ValidateTypeData(item);
	return qtrue;
}

// elementwidth, used for listbox image elements
// uses textalignx for storage
qboolean ItemParse_elementwidth( itemDef_t *item, int handle ) {
	listBoxDef_t *listPtr;

	Item_ValidateTypeData(item);
	listPtr = (listBoxDef_t*)item->typeData;
	if (!PC_Float_Parse(handle, &listPtr->elementWidth)) {
		return qfalse;
	}
	return qtrue;
}

// elementheight, used for listbox image elements
// uses textaligny for storage
qboolean ItemParse_elementheight( itemDef_t *item, int handle ) {
	listBoxDef_t *listPtr;

	Item_ValidateTypeData(item);
	listPtr = (listBoxDef_t*)item->typeData;
	if (!PC_Float_Parse(handle, &listPtr->elementHeight)) {
		return qfalse;
	}
	return qtrue;
}

// feeder <float>
qboolean ItemParse_feeder( itemDef_t *item, int handle ) {
	if (!PC_Float_Parse(handle, &item->special)) {
		return qfalse;
	}
	return qtrue;
}

// elementtype, used to specify what type of elements a listbox contains
// uses textstyle for storage
qboolean ItemParse_elementtype( itemDef_t *item, int handle ) {
	listBoxDef_t *listPtr;

	Item_ValidateTypeData(item);
	if (!item->typeData)
		return qfalse;
	listPtr = (listBoxDef_t*)item->typeData;
	if (!PC_Int_Parse(handle, &listPtr->elementStyle)) {
		return qfalse;
	}
	return qtrue;
}

// columns sets a number of columns and an x pos and width per.. 
qboolean ItemParse_columns( itemDef_t *item, int handle ) {
	int num, i;
	listBoxDef_t *listPtr;

	Item_ValidateTypeData(item);
	if (!item->typeData)
		return qfalse;
	listPtr = (listBoxDef_t*)item->typeData;
	if (PC_Int_Parse(handle, &num)) {
		if (num > MAX_LB_COLUMNS) {
			num = MAX_LB_COLUMNS;
		}
		listPtr->numColumns = num;
		for (i = 0; i < num; i++) {
			int pos, width, maxChars;

			if (PC_Int_Parse(handle, &pos) && PC_Int_Parse(handle, &width) && PC_Int_Parse(handle, &maxChars)) {
				listPtr->columnInfo[i].pos = pos;
				listPtr->columnInfo[i].width = width;
				listPtr->columnInfo[i].maxChars = maxChars;
			} else {
				return qfalse;
			}
		}
	} else {
		return qfalse;
	}
	return qtrue;
}

qboolean ItemParse_border( itemDef_t *item, int handle ) {
	if (!PC_Int_Parse(handle, &item->window.border)) {
		return qfalse;
	}
	return qtrue;
}

qboolean ItemParse_bordersize( itemDef_t *item, int handle ) {
	if (!PC_Float_Parse(handle, &item->window.borderSize)) {
		return qfalse;
	}
	return qtrue;
}

qboolean ItemParse_visible( itemDef_t *item, int handle ) {
	int i;

	if (!PC_Int_Parse(handle, &i)) {
		return qfalse;
	}
	if (i) {
		item->window.flags |= WINDOW_VISIBLE;
	}
	return qtrue;
}

qboolean ItemParse_ownerdraw( itemDef_t *item, int handle ) {
	if (!PC_Int_Parse(handle, &item->window.ownerDraw)) {
		return qfalse;
	}
	item->type = ITEM_TYPE_OWNERDRAW;
	return qtrue;
}

qboolean ItemParse_align( itemDef_t *item, int handle ) {
	if (!PC_Int_Parse(handle, &item->alignment)) {
		return qfalse;
	}
	return qtrue;
}

/*
===============
ItemParse_textalign 
===============
*/
qboolean ItemParse_textalign( itemDef_t *item, int handle ) 
{
	if (!PC_Int_Parse(handle, &item->textalignment)) 
	{
		Com_Printf(S_COLOR_YELLOW "Unknown text alignment value\n");
	
		return qfalse;
	}

	return qtrue;
}

qboolean ItemParse_textalignx( itemDef_t *item, int handle ) {
	if (!PC_Float_Parse(handle, &item->textalignx)) {
		return qfalse;
	}
	return qtrue;
}

// valueX <units>: this item's value starts this far from its left edge, as a menu's rowValueX does for all
qboolean ItemParse_valueX( itemDef_t *item, int handle ) {
	return PC_Float_Parse( handle, &item->valueX );
}

qboolean ItemParse_textaligny( itemDef_t *item, int handle ) {
	if (!PC_Float_Parse(handle, &item->textaligny)) {
		return qfalse;
	}
	return qtrue;
}

qboolean ItemParse_textscale( itemDef_t *item, int handle ) {
	if (!PC_Float_Parse(handle, &item->textscale)) {
		return qfalse;
	}
	return qtrue;
}

qboolean ItemParse_textstyle( itemDef_t *item, int handle ) {
	if (!PC_Int_Parse(handle, &item->textStyle)) {
		return qfalse;
	}
	return qtrue;
}

qboolean ItemParse_backcolor( itemDef_t *item, int handle ) {
	int i;
	float f;

	for (i = 0; i < 4; i++) {
		if (!PC_Float_Parse(handle, &f)) {
			return qfalse;
		}
		item->window.backColor[i]  = f;
	}
	return qtrue;
}

qboolean ItemParse_forecolor( itemDef_t *item, int handle ) {
	int i;
	float f;

	for (i = 0; i < 4; i++) {
		if (!PC_Float_Parse(handle, &f)) {
			return qfalse;
		}
		item->window.foreColor[i]  = f;
		item->window.flags |= WINDOW_FORECOLORSET;
	}
	return qtrue;
}

qboolean ItemParse_bordercolor( itemDef_t *item, int handle ) {
	int i;
	float f;

	for (i = 0; i < 4; i++) {
		if (!PC_Float_Parse(handle, &f)) {
			return qfalse;
		}
		item->window.borderColor[i]  = f;
	}
	return qtrue;
}

qboolean ItemParse_outlinecolor( itemDef_t *item, int handle ) {
	if (!PC_Color_Parse(handle, &item->window.outlineColor)){
		return qfalse;
	}
	return qtrue;
}

qboolean ItemParse_background( itemDef_t *item, int handle ) {
	const char *temp;

	if (!PC_String_Parse(handle, &temp)) {
		return qfalse;
	}
	item->window.background = DC->registerShaderNoMip(temp);
	return qtrue;
}

qboolean ItemParse_cinematic( itemDef_t *item, int handle ) {
	if (!PC_String_Parse(handle, &item->window.cinematicName)) {
		return qfalse;
	}
	return qtrue;
}

qboolean ItemParse_doubleClick( itemDef_t *item, int handle ) {
	listBoxDef_t *listPtr;

	Item_ValidateTypeData(item);
	if (!item->typeData) {
		return qfalse;
	}

	listPtr = (listBoxDef_t*)item->typeData;

	if (!PC_Script_Parse(handle, &listPtr->doubleClick)) {
		return qfalse;
	}
	return qtrue;
}

qboolean ItemParse_onFocus( itemDef_t *item, int handle ) {
	if (!PC_Script_Parse(handle, &item->onFocus)) {
		return qfalse;
	}
	return qtrue;
}

qboolean ItemParse_leaveFocus( itemDef_t *item, int handle ) {
	if (!PC_Script_Parse(handle, &item->leaveFocus)) {
		return qfalse;
	}
	return qtrue;
}

qboolean ItemParse_mouseEnter( itemDef_t *item, int handle ) {
	if (!PC_Script_Parse(handle, &item->mouseEnter)) {
		return qfalse;
	}
	return qtrue;
}

qboolean ItemParse_mouseExit( itemDef_t *item, int handle ) {
	if (!PC_Script_Parse(handle, &item->mouseExit)) {
		return qfalse;
	}
	return qtrue;
}

qboolean ItemParse_mouseEnterText( itemDef_t *item, int handle ) {
	if (!PC_Script_Parse(handle, &item->mouseEnterText)) {
		return qfalse;
	}
	return qtrue;
}

qboolean ItemParse_mouseExitText( itemDef_t *item, int handle ) {
	if (!PC_Script_Parse(handle, &item->mouseExitText)) {
		return qfalse;
	}
	return qtrue;
}

qboolean ItemParse_action( itemDef_t *item, int handle ) {
	if (!PC_Script_Parse(handle, &item->action)) {
		return qfalse;
	}
	return qtrue;
}

qboolean ItemParse_special( itemDef_t *item, int handle ) {
	if (!PC_Float_Parse(handle, &item->special)) {
		return qfalse;
	}
	return qtrue;
}

qboolean ItemParse_cvarTest( itemDef_t *item, int handle ) {
	if (!PC_String_Parse(handle, &item->cvarTest)) {
		return qfalse;
	}
	return qtrue;
}

qboolean ItemParse_cvar( itemDef_t *item, int handle ) 
{
	Item_ValidateTypeData(item);
	if (!PC_String_Parse(handle, &item->cvar)) 
	{
		return qfalse;
	}

	if ( item->typeData)
	{
		editFieldDef_t *editPtr;

		switch ( item->type )
		{
			case ITEM_TYPE_EDITFIELD:
			case ITEM_TYPE_NUMERICFIELD:
			case ITEM_TYPE_YESNO:
			case ITEM_TYPE_BIND:
			case ITEM_TYPE_SLIDER:
			case ITEM_TYPE_TEXT:
				editPtr = (editFieldDef_t*)item->typeData;
				editPtr->minVal = -1;
				editPtr->maxVal = -1;
				editPtr->defVal = -1;
				break;
		}
	}
	return qtrue;
}

qboolean ItemParse_font( itemDef_t *item, int handle ) 
{
	Item_ValidateTypeData(item);
	if (!PC_Int_Parse(handle, &item->iMenuFont)) 
	{
		return qfalse;
	}
	return qtrue;
}


qboolean ItemParse_maxChars( itemDef_t *item, int handle ) {
	editFieldDef_t *editPtr;
	int maxChars;

	Item_ValidateTypeData(item);
	if (!item->typeData)
		return qfalse;

	if (!PC_Int_Parse(handle, &maxChars)) {
		return qfalse;
	}
	if (item->type == ITEM_TYPE_EDITFIELD || item->type == ITEM_TYPE_NUMERICFIELD) {
		if (maxChars <= 0 || MAX_EDITFIELD - 1 < maxChars) {
			maxChars = MAX_EDITFIELD - 1;
		}
	}
	editPtr = (editFieldDef_t*)item->typeData;
	editPtr->maxChars = maxChars;
	return qtrue;
}

qboolean ItemParse_maxPaintChars( itemDef_t *item, int handle ) {
	editFieldDef_t *editPtr;
	int maxChars;

	Item_ValidateTypeData(item);
	if (!item->typeData)
		return qfalse;

	if (!PC_Int_Parse(handle, &maxChars)) {
		return qfalse;
	}
	if (item->type == ITEM_TYPE_EDITFIELD || item->type == ITEM_TYPE_NUMERICFIELD) {
		if (maxChars <= 0 || MAX_EDITFIELD - 1 < maxChars) {
			maxChars = MAX_EDITFIELD - 1;
		}
	}
	editPtr = (editFieldDef_t*)item->typeData;
	editPtr->maxPaintChars = maxChars;
	return qtrue;
}

qboolean ItemParse_maxLineChars( itemDef_t *item, int handle ) 
{
	textScrollDef_t *scrollPtr;
	int				maxChars;

	Item_ValidateTypeData(item);
	if (!item->typeData)
		return qfalse;

	if (!PC_Int_Parse(handle, &maxChars)) 
	{
		return qfalse;
	}

	scrollPtr = (textScrollDef_t*)item->typeData;
	scrollPtr->maxLineChars = maxChars;

	return qtrue;
}

qboolean ItemParse_lineHeight( itemDef_t *item, int handle ) 
{
	textScrollDef_t *scrollPtr;
	int				height;

	Item_ValidateTypeData(item);
	if (!item->typeData)
		return qfalse;

	if (!PC_Int_Parse(handle, &height)) 
	{
		return qfalse;
	}

	scrollPtr = (textScrollDef_t*)item->typeData;
	scrollPtr->lineHeight = height;

	return qtrue;
}

qboolean ItemParse_cvarFloat( itemDef_t *item, int handle ) {
	editFieldDef_t *editPtr;

	Item_ValidateTypeData(item);
	if (!item->typeData)
		return qfalse;
	editPtr = (editFieldDef_t*)item->typeData;
	if (PC_String_Parse(handle, &item->cvar) &&
		PC_Float_Parse(handle, &editPtr->defVal) &&
		PC_Float_Parse(handle, &editPtr->minVal) &&
		PC_Float_Parse(handle, &editPtr->maxVal)) {
		return qtrue;
	}
	return qfalse;
}

qboolean ItemParse_cvarStrList( itemDef_t *item, int handle ) {
	pc_token_t token;
	multiDef_t *multiPtr;
	int pass;
	
	Item_ValidateTypeData(item);
	if (!item->typeData)
		return qfalse;
	multiPtr = (multiDef_t*)item->typeData;
	multiPtr->count = 0;
	multiPtr->strDef = qtrue;

	if (!trap_PC_ReadToken(handle, &token))
		return qfalse;
	if (*token.string != '{') {
		return qfalse;
	}

	pass = 0;
	while ( 1 ) {
		const char* psString;

//		if (!trap_PC_ReadToken(handle, &token)) {
//			PC_SourceError(handle, "end of file inside menu item\n");
//			return qfalse;
//		}		   
		if (!PC_String_Parse(handle, &psString)) {
			PC_SourceError(handle, "end of file inside menu item\n");
			return qfalse;
		}

		//a normal StringAlloc ptr
		if (psString)
		{
			if (*psString == '}') {
				return qtrue;
			}

			if (*psString == ',' || *psString == ';') {
				continue;
			}
		}

		if (pass == 0) {
			multiPtr->cvarList[multiPtr->count] = psString;
			pass = 1;
		} else {
			multiPtr->cvarStr[multiPtr->count] = psString;
			pass = 0;
			multiPtr->count++;
			if (multiPtr->count >= MAX_MULTI_CVARS) {
				return qfalse;
			}
		}

	}
	return qfalse; 	// bk001205 - LCC missing return value
}

// dropList <name>: the item's values go on with a list of the settings file and open as a dropdown list
static dropDef_t *Item_DropDef( itemDef_t *item ) {
	multiDef_t *multi;

	if ( item->type == ITEM_TYPE_OWNERDRAW ) {
		// an owner draw that shows its value its own way and picks it from a list (after ownerdraw: one dropCvars). A
		// cvar keyword before ownerdraw gave it a text item's data, which an owner draw does not use: a list's instead
		item->typeData = UI_Alloc( sizeof( multiDef_t ) );
		memset( item->typeData, 0, sizeof( multiDef_t ) );
	}
	Item_ValidateTypeData( item );
	multi = (multiDef_t *)item->typeData;
	if ( !multi || ( item->type != ITEM_TYPE_MULTI && item->type != ITEM_TYPE_OWNERDRAW ) ) {
		return NULL;
	}
	if ( !multi->drop ) {
		multi->drop = UI_Alloc( sizeof( dropDef_t ) );
		memset( multi->drop, 0, sizeof( dropDef_t ) );
	}
	multi->strDef = qtrue;
	return multi->drop;
}

// segmented: every value shows, side by side, and a click picks one ("Segmented choices")
qboolean ItemParse_segmented( itemDef_t *item, int handle ) {
	multiDef_t *multi;

	Item_ValidateTypeData( item );
	multi = (multiDef_t *)item->typeData;
	if ( !multi || item->type != ITEM_TYPE_MULTI ) {
		PC_SourceError( handle, "segmented: only a multi (after its type)" );
		return qfalse;
	}
	multi->segmented = qtrue;
	return qtrue;
}

qboolean ItemParse_dropList( itemDef_t *item, int handle ) {
	const char	*name;
	dropDef_t	*drop = Item_DropDef( item );

	if ( !drop || !PC_String_Parse( handle, &name ) ) {
		return qfalse;
	}
	EngineRows_Load();
	drop->list = EngineList_Find( name );
	if ( !drop->list ) {
		PC_SourceWarning( handle, "%s has no list %s", ENGINE_ROWS_FILE, name );
	}
	return qtrue;
}

// dropCvars "<prefix>" <count> "<key>": and the settings <prefix>0 to <prefix><count - 1> that have a value, each a
// line of keys and values; its label is the value of <key>, and choosing it sets the item's setting to its number
qboolean ItemParse_dropCvars( itemDef_t *item, int handle ) {
	const char	*prefix, *key;
	dropDef_t	*drop = Item_DropDef( item );
	int			count;

	if ( !drop || !PC_String_Parse( handle, &prefix ) || !PC_Int_Parse( handle, &count ) || !PC_String_Parse( handle, &key ) ) {
		return qfalse;
	}
	drop->cvarPrefix = prefix;
	drop->cvarCount = count;
	drop->cvarKey = key;
	return qtrue;
}

// dropFiles "<folder>/*.<extension>": and the files there, listed each time the list opens (one
// string: the parser joins two that follow each other)
qboolean ItemParse_dropFiles( itemDef_t *item, int handle ) {
	char		folder[MAX_QPATH];
	const char	*pattern, *star;
	dropDef_t	*drop = Item_DropDef( item );

	if ( !drop || !PC_String_Parse( handle, &pattern ) ) {
		return qfalse;
	}
	star = strstr( pattern, "/*." );
	if ( !star || !star[3] || star - pattern >= (int)sizeof( folder ) ) {
		PC_SourceError( handle, "dropFiles %s: expected \"<folder>/*.<extension>\"", pattern );
		return qfalse;
	}
	if ( drop->numFolders == MAX_DROP_FOLDERS ) {
		PC_SourceError( handle, "more than %i dropFiles", MAX_DROP_FOLDERS );
		return qfalse;
	}
	Q_strncpyz( folder, pattern, star - pattern + 1 );
	drop->folder[drop->numFolders] = String_Alloc( folder );
	drop->extension[drop->numFolders++] = String_Alloc( star + 3 );
	return qtrue;
}

// dropNames: a file of dropFiles is chosen by its name alone (no folder, no extension), and one that
// is a value of the item's own already is not listed again
qboolean ItemParse_dropNames( itemDef_t *item, int handle ) {
	dropDef_t *drop = Item_DropDef( item );

	if ( !drop ) {
		return qfalse;
	}
	drop->names = qtrue;
	return qtrue;
}

// dropTitles: a file of dropFiles that starts with title "<text>" is shown by that text (its value is
// still its name or path)
qboolean ItemParse_dropTitles( itemDef_t *item, int handle ) {
	dropDef_t *drop = Item_DropDef( item );

	if ( !drop ) {
		return qfalse;
	}
	drop->titles = qtrue;
	return qtrue;
}

// dropBox: the value shows in a frame, an arrow down at its right, so it plainly opens a list
qboolean ItemParse_dropBox( itemDef_t *item, int handle ) {
	dropDef_t *drop = Item_DropDef( item );

	if ( !drop ) {
		return qfalse;
	}
	drop->box = qtrue;
	return qtrue;
}

qboolean ItemParse_cvarFloatList( itemDef_t *item, int handle ) 
{
	pc_token_t token;
	multiDef_t *multiPtr;
	
	Item_ValidateTypeData(item);
	if (!item->typeData)
	{
		return qfalse;
	}
	
	multiPtr = (multiDef_t*)item->typeData;
	multiPtr->count = 0;
	multiPtr->strDef = qfalse;

	if (!trap_PC_ReadToken(handle, &token))
	{
		return qfalse;
	}
	
	if (*token.string != '{') 
	{
		return qfalse;
	}

	while ( 1 ) 
	{
		const char* string;

		if ( !PC_String_Parse ( handle, &string ) )
		{
			PC_SourceError(handle, "end of file inside menu item\n");
			return qfalse;
		}
			
		//a normal StringAlloc ptr
		if (string)
		{
			if (*string == '}') 
			{
				return qtrue;
			}

			if (*string == ',' || *string == ';') 
			{
				continue;
			}
		}

		multiPtr->cvarList[multiPtr->count] = string;
		if (!PC_Float_Parse(handle, &multiPtr->cvarValue[multiPtr->count])) 
		{
			return qfalse;
		}

		multiPtr->count++;
		if (multiPtr->count >= MAX_MULTI_CVARS) 
		{
			return qfalse;
		}

	}
	return qfalse; 	// bk001205 - LCC missing return value
}



qboolean ItemParse_addColorRange( itemDef_t *item, int handle ) {
	colorRangeDef_t color;

	if (PC_Float_Parse(handle, &color.low) &&
		PC_Float_Parse(handle, &color.high) &&
		PC_Color_Parse(handle, &color.color) ) {
		if (item->numColors < MAX_COLOR_RANGES) {
			memcpy(&item->colorRanges[item->numColors], &color, sizeof(color));
			item->numColors++;
		}
		return qtrue;
	}
	return qfalse;
}

qboolean ItemParse_ownerdrawFlag( itemDef_t *item, int handle ) {
	int i;
	if (!PC_Int_Parse(handle, &i)) {
		return qfalse;
	}
	item->window.ownerDrawFlags |= i;
	return qtrue;
}

qboolean ItemParse_enableCvar( itemDef_t *item, int handle ) {
	if (PC_Script_Parse(handle, &item->enableCvar)) {
		item->cvarFlags = CVAR_ENABLE;
		return qtrue;
	}
	return qfalse;
}

qboolean ItemParse_disableCvar( itemDef_t *item, int handle ) {
	if (PC_Script_Parse(handle, &item->enableCvar)) {
		item->cvarFlags = CVAR_DISABLE;
		return qtrue;
	}
	return qfalse;
}

qboolean ItemParse_showCvar( itemDef_t *item, int handle ) {
	if (PC_Script_Parse(handle, &item->enableCvar)) {
		item->cvarFlags = CVAR_SHOW;
		return qtrue;
	}
	return qfalse;
}

qboolean ItemParse_hideCvar( itemDef_t *item, int handle ) {
	if (PC_Script_Parse(handle, &item->enableCvar)) {
		item->cvarFlags = CVAR_HIDE;
		return qtrue;
	}
	return qfalse;
}

// hideWhen <cvar> { <value> ; ... }: the item is hidden while that cvar is one of the values, besides its own cvarTest
// (Item_EnableShowViaCvar); an item with no cvarTest is tested for it alone
qboolean ItemParse_hideWhen( itemDef_t *item, int handle ) {
	if ( !PC_String_Parse( handle, &item->hideWhenCvar ) || !PC_Script_Parse( handle, &item->hideWhenValues ) ) {
		return qfalse;
	}
	if ( !( item->cvarFlags & ( CVAR_SHOW | CVAR_HIDE ) ) ) {
		item->cvarFlags |= CVAR_HIDE;			// (tested; with no cvarTest of its own only hideWhen decides)
	}
	return qtrue;
}

/*
===============
ItemParse_align 
===============
*/
qboolean ItemParse_Appearance_slot( itemDef_t *item, int handle ) 
{
	if (!PC_Int_Parse(handle, &item->appearanceSlot))
	{
		return qfalse;
	}
	return qtrue;
}

// the menu model's words for a control (ui_model.c): role <word>; label, help, helpLong and do are
// text, descText, descTextLong and action; when <cvar> { values } shows it only for those values
qboolean ItemParse_role( itemDef_t *item, int handle ) {
	return PC_String_Parse( handle, &item->modelRole );
}

// context main | game | both: where the model builds it (read by the model; nothing for the item)
qboolean ItemParse_context( itemDef_t *item, int handle ) {
	const char *where;
	return PC_String_Parse( handle, &where );
}

qboolean ItemParse_when( itemDef_t *item, int handle ) {
	if ( !PC_String_Parse( handle, &item->cvarTest ) ) {
		return qfalse;
	}
	return ItemParse_showCvar( item, handle );
}


static keywordHash_t itemParseKeywords[] = {
	{"action",			ItemParse_action,			NULL	},
	{"addColorRange",	ItemParse_addColorRange,	NULL	},
	{"align",			ItemParse_align,			NULL	},
	{"autowrapped",		ItemParse_autowrapped,		NULL	},
	{"appearance_slot",	ItemParse_Appearance_slot,	NULL	},
	{"asset_model",		ItemParse_asset_model,		NULL	},
	{"asset_shader",	ItemParse_asset_shader,		NULL	},
	{"backcolor",		ItemParse_backcolor,		NULL	},
	{"background",		ItemParse_background,		NULL	},
	{"border",			ItemParse_border,			NULL	},
	{"bordercolor",		ItemParse_bordercolor,		NULL	},
	{"bordersize",		ItemParse_bordersize,		NULL	},
	{"cinematic",		ItemParse_cinematic,		NULL	},
	{"columns",			ItemParse_columns,			NULL	},
	{"cvar",			ItemParse_cvar,				NULL	},
	{"cvarFloat",		ItemParse_cvarFloat,		NULL	},
	{"cvarFloatList",	ItemParse_cvarFloatList,	NULL	},
	{"cvarStrList",		ItemParse_cvarStrList,		NULL	},
	{"dropCvars",		ItemParse_dropCvars,		NULL	},
	{"dropFiles",		ItemParse_dropFiles,		NULL	},
	{"dropList",		ItemParse_dropList,			NULL	},
	{"dropNames",		ItemParse_dropNames,		NULL	},
	{"dropTitles",		ItemParse_dropTitles,		NULL	},
	{"dropBox",			ItemParse_dropBox,			NULL	},
	{"segmented",		ItemParse_segmented,		NULL	},
	{"cvarTest",		ItemParse_cvarTest,			NULL	},
	{"desctext",		ItemParse_descText,			NULL	},
	{"descTextLong",	ItemParse_descTextLong,		NULL	},
	{"decoration",		ItemParse_decoration,		NULL	},
	{"disableCvar",		ItemParse_disableCvar,		NULL	},
	{"doubleclick",		ItemParse_doubleClick,		NULL	},
	{"elementheight",	ItemParse_elementheight,	NULL	},
	{"elementtype",		ItemParse_elementtype,		NULL	},
	{"elementwidth",	ItemParse_elementwidth,		NULL	},
	{"enableCvar",		ItemParse_enableCvar,		NULL	},
	{"feeder",			ItemParse_feeder,			NULL	},
	{"flag",			ItemParse_flag,				NULL	},
	{"focusSound",		ItemParse_focusSound,		NULL	},
	{"font",			ItemParse_font,				NULL	},
	{"forecolor",		ItemParse_forecolor,		NULL	},
	{"group",			ItemParse_group,			NULL	},
	{"hideCvar",		ItemParse_hideCvar,			NULL	},
	{"hideWhen",		ItemParse_hideWhen,			NULL	},
	{"horizontalscroll", ItemParse_horizontalscroll, NULL	},
	{"leaveFocus",		ItemParse_leaveFocus,		NULL	},
	{"maxChars",		ItemParse_maxChars,			NULL	},
	{"maxPaintChars",	ItemParse_maxPaintChars,	NULL	},
	{"model_angle",		ItemParse_model_angle,		NULL	},
	{"model_fovx",		ItemParse_model_fovx,		NULL	},
	{"model_fovy",		ItemParse_model_fovy,		NULL	},
	{"model_origin",	ItemParse_model_origin,		NULL	},
	{"model_rotation",	ItemParse_model_rotation,	NULL	},
	{"mouseEnter",		ItemParse_mouseEnter,		NULL	},
	{"mouseEnterText",	ItemParse_mouseEnterText,	NULL	},
	{"mouseExit",		ItemParse_mouseExit,		NULL	},
	{"mouseExitText",	ItemParse_mouseExitText,	NULL	},
	{"name",			ItemParse_name,				NULL	},
	{"notselectable",	ItemParse_notselectable,	NULL	},
	{"onFocus",			ItemParse_onFocus,			NULL	},
	{"outlinecolor",	ItemParse_outlinecolor,		NULL	},
	{"ownerdraw",		ItemParse_ownerdraw,		NULL	},
	{"ownerdrawFlag",	ItemParse_ownerdrawFlag,	NULL	},
	{"rect",			ItemParse_rect,				NULL	},
	{"showCvar",		ItemParse_showCvar,			NULL	},
	{"special",			ItemParse_special,			NULL	},
	{"style",			ItemParse_style,			NULL	},
	{"text",			ItemParse_text,				NULL	},
	{"textalign",		ItemParse_textalign,		NULL	},
	{"textalignx",		ItemParse_textalignx,		NULL	},
	{"valueX",			ItemParse_valueX,			NULL	},
	{"textaligny",		ItemParse_textaligny,		NULL	},
	{"textscale",		ItemParse_textscale,		NULL	},
	{"textstyle",		ItemParse_textstyle,		NULL	},
	{"text2",			ItemParse_text2,			NULL	},
	{"text2alignx",		ItemParse_text2alignx,		NULL	},
	{"text2aligny",		ItemParse_text2aligny,		NULL	},
	{"type",			ItemParse_type,				NULL	},
	{"visible",			ItemParse_visible,			NULL	},
	{"wrapped",			ItemParse_wrapped,			NULL	},

	// Text scroll specific
	{"maxLineChars",	ItemParse_maxLineChars,		NULL	},
	{"lineHeight",		ItemParse_lineHeight,		NULL	},
	{"focusPlate",		ItemParse_focusPlate,		NULL	},
	{"engineRows",		ItemParse_engineRows,		NULL	},
	{"setting",			ItemParse_setting,			NULL	},
	{"settingOverride",	ItemParse_settingOverride,	NULL	},
	{"rowButton",		ItemParse_rowButton,		NULL	},
	{"dialogPart",		ItemParse_dialogPart,		NULL	},
	{"dialogMaxH",		ItemParse_dialogMaxH,		NULL	},

	// the menu model's words (ui_model.c)
	{"role",			ItemParse_role,				NULL	},
	{"context",			ItemParse_context,			NULL	},
	{"label",			ItemParse_text,				NULL	},
	{"help",			ItemParse_descText,			NULL	},
	{"helpLong",		ItemParse_descTextLong,		NULL	},
	{"do",				ItemParse_action,			NULL	},
	{"when",			ItemParse_when,				NULL	},

	{0,					0,							0		}
};

static keywordHash_t *itemParseKeywordHash[KEYWORDHASH_SIZE];

// one keyword of an item, its values read from handle (the token feed: UI_FeedTokens)
qboolean Item_ApplyKeyword( itemDef_t *item, const char *keyword, int handle ) {
	keywordHash_t *key = KeywordHash_Find( itemParseKeywordHash, (char *)keyword );

	if ( !key ) {
		return qfalse;
	}
	if ( !key->func( item, handle ) ) {
		Com_Printf( S_COLOR_YELLOW "the menu model: couldn't read %s\n", keyword );
		return qfalse;
	}
	return qtrue;
}

/*
===============
Item_SetupKeywordHash
===============
*/
void Item_SetupKeywordHash(void) {
	int i;

	memset(itemParseKeywordHash, 0, sizeof(itemParseKeywordHash));
	for (i = 0; itemParseKeywords[i].keyword; i++) {
		KeywordHash_Add(itemParseKeywordHash, &itemParseKeywords[i]);
	}
}

/*
===============
Item_Parse
===============
*/
qboolean Item_Parse(int handle, itemDef_t *item) {
	pc_token_t token;
	keywordHash_t *key;


	if (!trap_PC_ReadToken(handle, &token))
		return qfalse;
	if (*token.string != '{') {
		return qfalse;
	}
	while ( 1 ) {
		if (!trap_PC_ReadToken(handle, &token)) {
			PC_SourceError(handle, "end of file inside menu item\n");
			return qfalse;
		}

		if (*token.string == '}') {
			return qtrue;
		}

		key = KeywordHash_Find(itemParseKeywordHash, token.string);
		if (!key) {
			PC_SourceError(handle, "unknown menu item keyword %s", token.string);
			continue;
		}
		if ( !key->func(item, handle) ) {
			PC_SourceError(handle, "couldn't parse menu item keyword %s", token.string);
			return qfalse;
		}
	}
	return qfalse; 	// bk001205 - LCC missing return value
}

static void Item_TextScroll_BuildLines ( itemDef_t* item )
{
#if !defined(_MSC_VER) || (defined(_MSC_VER) && _MSC_VER >= 1800)
	assert(item->typeData);
#endif
	if ( jk2version != VERSION_1_02 )
	{
		// new asian-aware line breaker...  (pasted from elsewhere late @ night, hence aliasing-vars ;-)
		//
		textScrollDef_t* scrollPtr = (textScrollDef_t*) item->typeData;
		const char *psText = item->text;	// for copy/paste ease
		int iBoxWidth = item->window.rect.w - SCROLLBAR_SIZE - 10;

		// this could probably be simplified now, but it was converted from something else I didn't originally write, 
		//	and it works anyway so wtf...
		//
		const char *psCurrentTextReadPos = psText;
		const char *psReadPosAtLineStart = psCurrentTextReadPos;	
		const char *psBestLineBreakSrcPos = psCurrentTextReadPos;
		const char *psLastGood_s;	// needed if we get a full screen of chars with no punctuation or space (see usage notes)
		qboolean bIsTrailingPunctuation;
		unsigned int uiLetter;

		scrollPtr->iLineCount = 0;
		memset((char*)scrollPtr->pLines,0,sizeof(scrollPtr->pLines));

		while (*psCurrentTextReadPos && (scrollPtr->iLineCount < MAX_TEXTSCROLL_LINES) )
		{
			char sLineForDisplay[2048];	// ott

			// construct a line...
			//
			psCurrentTextReadPos = psReadPosAtLineStart;
			sLineForDisplay[0] = '\0';
			while ( *psCurrentTextReadPos )
			{
				int iAdvanceCount;
				psLastGood_s = psCurrentTextReadPos;

				// read letter...
				//
				uiLetter = trap_AnyLanguage_ReadCharFromString_1_04(psCurrentTextReadPos, &iAdvanceCount, &bIsTrailingPunctuation);
				psCurrentTextReadPos += iAdvanceCount;

				// concat onto string so far...
				//
				if (uiLetter == 32 && sLineForDisplay[0] == '\0')
				{
					psReadPosAtLineStart++;
					continue;	// unless it's a space at the start of a line, in which case ignore it.
				}

				if (uiLetter > 255)
				{
					Q_strcat(sLineForDisplay, sizeof(sLineForDisplay),va("%c%c",uiLetter >> 8, uiLetter & 0xFF));
				}
				else
				{
					Q_strcat(sLineForDisplay, sizeof(sLineForDisplay),va("%c",uiLetter & 0xFF));
				}

				if (uiLetter == '\n')
				{
					// explicit new line...
					//
					sLineForDisplay[ strlen(sLineForDisplay)-1 ] = '\0';	// kill the CR
					psReadPosAtLineStart = psCurrentTextReadPos;
					psBestLineBreakSrcPos = psCurrentTextReadPos;

					// hack it to fit in with this code...
					//
					scrollPtr->pLines[ scrollPtr->iLineCount ] = String_Alloc ( sLineForDisplay );
					break;	// print this line
				}
				else 
				if ( DC->textWidth( sLineForDisplay, item->textscale, item->iMenuFont ) >= iBoxWidth )
				{					
					// reached screen edge, so cap off string at bytepos after last good position...
					//
					if (uiLetter > 255 && bIsTrailingPunctuation && !trap_Language_UsesSpaces())
					{
						// Special case, don't consider line breaking if you're on an asian punctuation char of
						//	a language that doesn't use spaces...
						//
						// uiLetter = uiLetter;	// breakpoint line only
					}
					else
					{
						if (psBestLineBreakSrcPos == psReadPosAtLineStart)
						{
							//  aarrrggh!!!!!   we'll only get here is someone has fed in a (probably) garbage string,
							//		since it doesn't have a single space or punctuation mark right the way across one line
							//		of the screen.  So far, this has only happened in testing when I hardwired a taiwanese 
							//		string into this function while the game was running in english (which should NEVER happen 
							//		normally).  On the other hand I suppose it's entirely possible that some taiwanese string 
							//		might have no punctuation at all, so...
							//
							psBestLineBreakSrcPos = psLastGood_s;	// force a break after last good letter
						}

						sLineForDisplay[ psBestLineBreakSrcPos - psReadPosAtLineStart ] = '\0';
						psReadPosAtLineStart = psCurrentTextReadPos = psBestLineBreakSrcPos;

						// hack it to fit in with this code...
						//
						scrollPtr->pLines[ scrollPtr->iLineCount ] = String_Alloc( sLineForDisplay );
						break;	// print this line
					}
				}

				// record last-good linebreak pos...  (ie if we've just concat'd a punctuation point (western or asian) or space)
				//
				if (bIsTrailingPunctuation || uiLetter == ' ' || (uiLetter > 255 && !trap_Language_UsesSpaces()))
				{
					psBestLineBreakSrcPos = psCurrentTextReadPos;
				}
			}

			/// arrgghh, this is gettng horrible now...
			//
			if (scrollPtr->pLines[ scrollPtr->iLineCount ] == NULL && strlen(sLineForDisplay))
			{
				// then this is the last line and we've just run out of text, no CR, no overflow etc...
				//
				scrollPtr->pLines[ scrollPtr->iLineCount ] = String_Alloc( sLineForDisplay );
			}
			
			scrollPtr->iLineCount++;
		}
	}
	else
	{
		// old version...
		//
		char*			 lineStart;
		char*			 lineEnd;
		float			 w;
		float			 cw;

		textScrollDef_t* scrollPtr = (textScrollDef_t*) item->typeData;

		scrollPtr->iLineCount = 0;
		lineStart = (char*)item->text;
		lineEnd   = lineStart;
		w		  = 0;

		// Keep going as long as there are more lines
		while ( scrollPtr->iLineCount < MAX_TEXTSCROLL_LINES )
		{
			// End of the road
			if ( *lineEnd == '\0')
			{
				if ( lineStart < lineEnd )
				{
					scrollPtr->pLines[ scrollPtr->iLineCount++ ] = lineStart;
				}

				break;
			}

			// Force a line end if its a '\n'
			else if ( *lineEnd == '\n' )
			{
				*lineEnd = '\0';
				scrollPtr->pLines[ scrollPtr->iLineCount++ ] = lineStart;
				lineStart = lineEnd + 1;
				lineEnd   = lineStart;
				w = 0;
				continue;
			}

			// Get the current character width 
			cw = DC->textWidth ( va("%c", *lineEnd), item->textscale, item->iMenuFont );

			// Past the end of the boundary?
			if ( w + cw > (item->window.rect.w - SCROLLBAR_SIZE - 10) )
			{
				// Past the end so backtrack to the word boundary
				while ( *lineEnd != ' ' && *lineEnd != '\t' && lineEnd > lineStart )
				{
					lineEnd--;
				}					

				*lineEnd = '\0';
				scrollPtr->pLines[ scrollPtr->iLineCount++ ] = lineStart;

				// Skip any whitespaces
				lineEnd++;
				while ( (*lineEnd == ' ' || *lineEnd == '\t') && *lineEnd )
				{
					lineEnd++;
				}

				lineStart = lineEnd;
				w = 0;
			}
			else
			{
				w += cw;
				lineEnd++;
			}
		}
	}
}

// Item_InitControls
// init's special control types
void Item_InitControls(itemDef_t *item) 
{
	if (item == NULL) 
	{
		return;
	}

	switch ( item->type )
	{
		case ITEM_TYPE_LISTBOX:
		{
			listBoxDef_t *listPtr = (listBoxDef_t*)item->typeData;
			item->cursorPos = 0;
			if (listPtr) 
			{
				listPtr->cursorPos = 0;
				listPtr->startPos = 0;
				listPtr->endPos = 0;
				listPtr->cursorPos = 0;
			}

			break;
		}
	}
}

/*
===============
Menu Keyword Parse functions
===============
*/

qboolean MenuParse_font( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;
	if (!PC_String_Parse(handle, &menu->font)) {
		return qfalse;
	}
	if (!DC->Assets.fontRegistered) {
		//DC->registerFont(menu->font, 48, &DC->Assets.textFont);
		DC->Assets.qhMediumFont = DC->RegisterFont(menu->font);
		DC->Assets.fontRegistered = qtrue;
	}
	return qtrue;
}

qboolean MenuParse_name( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;
	if (!PC_String_Parse(handle, &menu->window.name)) {
		return qfalse;
	}
	if (Q_stricmp(menu->window.name, "main") == 0) {
		// default main as having focus
		//menu->window.flags |= WINDOW_HASFOCUS;
	}
	return qtrue;
}

qboolean MenuParse_fullscreen( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;
	if (!PC_Int_Parse(handle, (int*) &menu->fullScreen)) { // bk001206 - cast qboolean
		return qfalse;
	}
	return qtrue;
}

qboolean MenuParse_rect( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;
	if (!PC_Rect_Parse(handle, &menu->window.rect)) {
		return qfalse;
	}
	return qtrue;
}

/*
=================
MenuParse_style
=================
*/
qboolean MenuParse_style( itemDef_t *item, int handle) 
{
	menuDef_t *menu = (menuDef_t*)item;

	if (!PC_Int_Parse(handle, &menu->window.style))
	{
		Com_Printf(S_COLOR_YELLOW "Unknown menu style value\n");
		return qfalse;
	}

	return qtrue;
}

qboolean MenuParse_visible( itemDef_t *item, int handle ) {
	int i;
	menuDef_t *menu = (menuDef_t*)item;

	if (!PC_Int_Parse(handle, &i)) {
		return qfalse;
	}
	if (i) {
		menu->window.flags |= WINDOW_VISIBLE;
	}
	return qtrue;
}

qboolean MenuParse_onOpen( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;
	if (!PC_Script_Parse(handle, &menu->onOpen)) {
		return qfalse;
	}
	return qtrue;
}

qboolean MenuParse_onClose( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;
	if (!PC_Script_Parse(handle, &menu->onClose)) {
		return qfalse;
	}
	return qtrue;
}

qboolean MenuParse_onESC( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;
	if (!PC_Script_Parse(handle, &menu->onESC)) {
		return qfalse;
	}
	return qtrue;
}



qboolean MenuParse_border( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;
	if (!PC_Int_Parse(handle, &menu->window.border)) {
		return qfalse;
	}
	return qtrue;
}

qboolean MenuParse_borderSize( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;
	if (!PC_Float_Parse(handle, &menu->window.borderSize)) {
		return qfalse;
	}
	return qtrue;
}

qboolean MenuParse_backcolor( itemDef_t *item, int handle ) {
	int i;
	float f;
	menuDef_t *menu = (menuDef_t*)item;

	for (i = 0; i < 4; i++) {
		if (!PC_Float_Parse(handle, &f)) {
			return qfalse;
		}
		menu->window.backColor[i]  = f;
	}
	return qtrue;
}

/*
=================
MenuParse_descAlignment
=================
*/
qboolean MenuParse_descAlignment( itemDef_t *item, int handle ) 
{
	menuDef_t *menu = (menuDef_t*)item;

	if (!PC_Int_Parse(handle, &menu->descAlignment)) 
	{
		Com_Printf(S_COLOR_YELLOW "Unknown desc alignment value\n");
		return qfalse;
	}

	return qtrue;
}

/*
=================
MenuParse_descX
=================
*/
qboolean MenuParse_descX( itemDef_t *item, int handle ) 
{
	menuDef_t *menu = (menuDef_t*)item;

	if (!PC_Int_Parse(handle, &menu->descX))
	{
		return qfalse;
	}
	return qtrue;
}

/*
=================
MenuParse_descY
=================
*/
qboolean MenuParse_descY( itemDef_t *item, int handle ) 
{
	menuDef_t *menu = (menuDef_t*)item;

	if (!PC_Int_Parse(handle, &menu->descY))
	{
		return qfalse;
	}
	return qtrue;
}

/*
=================
MenuParse_descScale
=================
*/
qboolean MenuParse_descScale( itemDef_t *item, int handle) 
{
	menuDef_t *menu = (menuDef_t*)item;

	if (!PC_Float_Parse(handle, &menu->descScale)) 
	{
		return qfalse;
	}
	return qtrue;
}

/*
=================
MenuParse_descColor
=================
*/
qboolean MenuParse_descColor( itemDef_t *item, int handle) 
{
	int i;
	float f;
	menuDef_t *menu = (menuDef_t*)item;

	for (i = 0; i < 4; i++) 
	{
		if (!PC_Float_Parse(handle, &f)) 
		{
			return qfalse;
		}
		menu->descColor[i]  = f;
	}
	return qtrue;
}

qboolean MenuParse_forecolor( itemDef_t *item, int handle ) {
	int i;
	float f;
	menuDef_t *menu = (menuDef_t*)item;

	for (i = 0; i < 4; i++) {
		if (!PC_Float_Parse(handle, &f)) {
			return qfalse;
		}
		menu->window.foreColor[i]  = f;
		menu->window.flags |= WINDOW_FORECOLORSET;
	}
	return qtrue;
}

qboolean MenuParse_bordercolor( itemDef_t *item, int handle ) {
	int i;
	float f;
	menuDef_t *menu = (menuDef_t*)item;

	for (i = 0; i < 4; i++) {
		if (!PC_Float_Parse(handle, &f)) {
			return qfalse;
		}
		menu->window.borderColor[i]  = f;
	}
	return qtrue;
}

qboolean MenuParse_focuscolor( itemDef_t *item, int handle ) {
	int i;
	float f;
	menuDef_t *menu = (menuDef_t*)item;

	for (i = 0; i < 4; i++) {
		if (!PC_Float_Parse(handle, &f)) {
			return qfalse;
		}
		menu->focusColor[i]  = f;
	}
	return qtrue;
}

qboolean MenuParse_disablecolor( itemDef_t *item, int handle ) {
	int i;
	float f;
	menuDef_t *menu = (menuDef_t*)item;
	for (i = 0; i < 4; i++) {
		if (!PC_Float_Parse(handle, &f)) {
			return qfalse;
		}
		menu->disableColor[i]  = f;
	}
	return qtrue;
}


qboolean MenuParse_outlinecolor( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;
	if (!PC_Color_Parse(handle, &menu->window.outlineColor)){
		return qfalse;
	}
	return qtrue;
}

qboolean MenuParse_background( itemDef_t *item, int handle ) {
	const char *buff;
	menuDef_t *menu = (menuDef_t*)item;

	if (!PC_String_Parse(handle, &buff)) {
		return qfalse;
	}
	menu->window.background = DC->registerShaderNoMip(buff);
	return qtrue;
}

// row layout
qboolean MenuParse_rowValueX( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;

	return PC_Int_Parse( handle, &menu->rowValueX );
}

qboolean MenuParse_descWidth( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;

	return PC_Int_Parse( handle, &menu->descWidth );
}

// focusPlate <shader> on an item: its own plate while it has focus
qboolean ItemParse_focusPlate( itemDef_t *item, int handle ) {
	const char *buff;

	if ( !PC_String_Parse( handle, &buff ) ) {
		return qfalse;
	}
	item->focusPlate = DC->registerShaderNoMip( buff );
	return qtrue;
}

// dialogPage 1: an engine pop-up (role panel) that the theme shows as one of its pages: its dialogStyle
// restyles the buttons, wells and text, but draws no backdrop or frame and leaves the title as the menu has it
qboolean MenuParse_dialogPage( itemDef_t *item, int handle ) {
	menuDef_t	*menu = (menuDef_t*)item;
	int			on;

	if ( !PC_Int_Parse( handle, &on ) ) {
		return qfalse;
	}
	menu->dialogPage = (qboolean)( on != 0 );
	return qtrue;
}

qboolean MenuParse_focusPlate( itemDef_t *item, int handle ) {
	const char *buff;
	menuDef_t *menu = (menuDef_t*)item;

	if (!PC_String_Parse(handle, &buff)) {
		return qfalse;
	}
	menu->focusPlate = DC->registerShaderNoMip(buff);
	return qtrue;
}

qboolean MenuParse_cinematic( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;

	if (!PC_String_Parse(handle, &menu->window.cinematicName)) {
		return qfalse;
	}
	return qtrue;
}

qboolean MenuParse_ownerdrawFlag( itemDef_t *item, int handle ) {
	int i;
	menuDef_t *menu = (menuDef_t*)item;

	if (!PC_Int_Parse(handle, &i)) {
		return qfalse;
	}
	menu->window.ownerDrawFlags |= i;
	return qtrue;
}

qboolean MenuParse_ownerdraw( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;

	if (!PC_Int_Parse(handle, &menu->window.ownerDraw)) {
		return qfalse;
	}
	return qtrue;
}


// decoration
qboolean MenuParse_popup( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;
	menu->window.flags |= WINDOW_POPUP;
	return qtrue;
}

// covers: a page over the whole screen, drawn over a menu that stays open beneath it (an in-game page over
// the in-game menu) but should not show through it: what is drawn before it is not drawn
qboolean MenuParse_covers( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;
	menu->covers = qtrue;
	return qtrue;
}


qboolean MenuParse_outOfBounds( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;

	menu->window.flags |= WINDOW_OOB_CLICK;
	return qtrue;
}

qboolean MenuParse_soundLoop( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;

	if (!PC_String_Parse(handle, &menu->soundName)) {
		return qfalse;
	}
	return qtrue;
}

qboolean MenuParse_fadeClamp( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;

	if (!PC_Float_Parse(handle, &menu->fadeClamp)) {
		return qfalse;
	}
	return qtrue;
}

qboolean MenuParse_fadeAmount( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;

	if (!PC_Float_Parse(handle, &menu->fadeAmount)) {
		return qfalse;
	}
	return qtrue;
}


qboolean MenuParse_fadeCycle( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;

	if (!PC_Int_Parse(handle, &menu->fadeCycle)) {
		return qfalse;
	}
	return qtrue;
}


qboolean MenuParse_itemDef( itemDef_t *item, int handle ) {
	menuDef_t *menu = (menuDef_t*)item;
	if (menu->itemCount < MAX_MENUITEMS) {
		menu->items[menu->itemCount] = UI_Alloc(sizeof(itemDef_t));
		Item_Init(menu->items[menu->itemCount]);
		if (!Item_Parse(handle, menu->items[menu->itemCount])) {
			return qfalse;
		}
		Item_InitControls(menu->items[menu->itemCount]);
		menu->items[menu->itemCount++]->parent = menu;
	}
	return qtrue;
}
/*
=================
MenuParse_focuscolor
=================
*/
qboolean MenuParse_appearanceIncrement( itemDef_t *item, int handle ) 
{
	menuDef_t *menu = (menuDef_t*)item;

	if (!PC_Float_Parse(handle, &menu->appearanceIncrement))
	{
		return qfalse;
	}
	return qtrue;
}

static keywordHash_t menuParseKeywords[] = {
	{"appearanceIncrement",	MenuParse_appearanceIncrement,	NULL	},
	{"backcolor",			MenuParse_backcolor,	NULL	},
	{"background",			MenuParse_background,	NULL	},
	{"border",				MenuParse_border,		NULL	},
	{"bordercolor",			MenuParse_bordercolor,	NULL	},
	{"borderSize",			MenuParse_borderSize,	NULL	},
	{"cinematic",			MenuParse_cinematic,	NULL	},
	{"descAlignment",		MenuParse_descAlignment,NULL	},
	{"desccolor",			MenuParse_descColor,	NULL	},
	{"descX",				MenuParse_descX,		NULL	},
	{"descY",				MenuParse_descY,		NULL	},
	{"descScale",			MenuParse_descScale,	NULL	},
	{"descWidth",			MenuParse_descWidth,	NULL	},
	{"disablecolor",		MenuParse_disablecolor, NULL	},
	{"fadeAmount",			MenuParse_fadeAmount,	NULL	},
	{"fadeClamp",			MenuParse_fadeClamp,	NULL	},
	{"fadeCycle",			MenuParse_fadeCycle,	NULL	},
	{"focuscolor",			MenuParse_focuscolor,	NULL	},
	{"focusPlate",			MenuParse_focusPlate,	NULL	},
	{"dialogPage",			MenuParse_dialogPage,	NULL	},
	{"font",				MenuParse_font,			NULL	},
	{"forecolor",			MenuParse_forecolor,	NULL	},
	{"fullscreen",			MenuParse_fullscreen,	NULL	},
	{"itemDef",				MenuParse_itemDef,		NULL	},
	{"name",				MenuParse_name,			NULL	},
	{"onClose",				MenuParse_onClose,		NULL	},
	{"onESC",				MenuParse_onESC,		NULL	},
	{"outOfBoundsClick",	MenuParse_outOfBounds,	NULL	},
	{"onOpen",				MenuParse_onOpen,		NULL	},
	{"outlinecolor",		MenuParse_outlinecolor, NULL	},
	{"ownerdraw",			MenuParse_ownerdraw,	NULL	},
	{"ownerdrawFlag",		MenuParse_ownerdrawFlag,NULL	},
	{"popup",				MenuParse_popup,		NULL	},
	{"covers",				MenuParse_covers,		NULL	},
	{"rect",				MenuParse_rect,			NULL	},
	{"rowValueX",			MenuParse_rowValueX,	NULL	},
	{"soundLoop",			MenuParse_soundLoop,	NULL	},
	{"style",				MenuParse_style,		NULL	},
	{"visible",				MenuParse_visible,		NULL	},
	{0,						0,						0		}
};

static keywordHash_t *menuParseKeywordHash[KEYWORDHASH_SIZE];

// one keyword of a menu, its values read from handle (the token feed: UI_FeedTokens)
qboolean Menu_ApplyKeyword( menuDef_t *menu, const char *keyword, int handle ) {
	keywordHash_t *key = KeywordHash_Find( menuParseKeywordHash, (char *)keyword );

	if ( !key || !Q_stricmp( keyword, "itemDef" ) ) {
		return qfalse;
	}
	if ( !key->func( (itemDef_t *)menu, handle ) ) {
		Com_Printf( S_COLOR_YELLOW "the menu model: couldn't read menu %s\n", keyword );
		return qfalse;
	}
	return qtrue;
}

/*
===============
Menu_SetupKeywordHash
===============
*/
void Menu_SetupKeywordHash(void) {
	int i;

	memset(menuParseKeywordHash, 0, sizeof(menuParseKeywordHash));
	for (i = 0; menuParseKeywords[i].keyword; i++) {
		KeywordHash_Add(menuParseKeywordHash, &menuParseKeywords[i]);
	}
}

/*
===============
Menu_Parse
===============
*/
qboolean Menu_Parse(int handle, menuDef_t *menu) {
	pc_token_t token;
	keywordHash_t *key;

	if (!trap_PC_ReadToken(handle, &token))
		return qfalse;
	if (*token.string != '{') {
		return qfalse;
	}
    
	while ( 1 ) {
		if (!trap_PC_ReadToken(handle, &token)) {
			PC_SourceError(handle, "end of file inside menu\n");
			return qfalse;
		}

		if (*token.string == '}') {
			return qtrue;
		}

		key = KeywordHash_Find(menuParseKeywordHash, token.string);
		if (!key) {
			PC_SourceError(handle, "unknown menu keyword %s", token.string);
			continue;
		}
		if ( !key->func((itemDef_t*)menu, handle) ) {
			PC_SourceError(handle, "couldn't parse menu keyword %s", token.string);
			return qfalse;
		}
	}
	return qfalse; 	// bk001205 - LCC missing return value
}

/*
===============
Menu_New
===============
*/
void Menu_New(int handle) {
	menuDef_t *menu = &Menus[menuCount];

	if (menuCount >= MAX_MENUS) {
		Com_Printf( S_COLOR_YELLOW "more than %i menus: one of a menu file left out\n", MAX_MENUS );
	}
	if (menuCount < MAX_MENUS) {
		Menu_Init(menu);
		if (Menu_Parse(handle, menu)) {
			Menu_PostParse(menu);
			menuCount++;
		}
	}
}

int Menu_Count() {
	return menuCount;
}

// a new, empty menu (the menu model: ui_model.c); Menu_PostParse when it is done. NULL when full
menuDef_t *Menu_Create( void ) {
	if ( menuCount >= MAX_MENUS ) {
		Com_Printf( S_COLOR_YELLOW "the menu model: more than %i menus\n", MAX_MENUS );
		return NULL;
	}
	Menu_Init( &Menus[menuCount] );
	return &Menus[menuCount++];
}

// a new item at the end of a menu; NULL when the menu is full
itemDef_t *Menu_CreateItem( menuDef_t *menu ) {
	itemDef_t *item;

	if ( menu->itemCount >= MAX_MENUITEMS ) {
		Com_Printf( S_COLOR_YELLOW "the menu model: menu %s has more than %i items\n", menu->window.name, MAX_MENUITEMS );
		return NULL;
	}
	item = UI_Alloc( sizeof( itemDef_t ) );
	Item_Init( item );
	item->parent = menu;
	menu->items[menu->itemCount++] = item;
	return item;
}

/*
=================
Menus_Raised

Menus paint in the order they were defined, so a menu opened from a pop-up whose file is read later
was drawn behind that pop-up while it had the mouse and the keys. A menu opened from a pop-up, and
a pop-up opened from any menu, belongs over what it was opened from: from the first such menu on,
the open menus (those that wait for the one above them to close, then the one in focus) are
painted after all the others, in the order they were opened. Returns how many.
=================
*/
static int Menus_Raised( menuDef_t **raised ) {
	menuDef_t	*chain[MAX_OPEN_MENUS + 1];
	menuDef_t	*focus = Menu_GetFocused();
	int			i, j, n = 0, count = 0;

	for ( i = 0; i < openMenuCount; i++ ) {
		if ( menuStack[i] && menuStack[i] != focus && ( menuStack[i]->window.flags & WINDOW_VISIBLE ) ) {
			for ( j = 0; j < n && chain[j] != menuStack[i]; j++ ) {
			}
			if ( j == n ) {
				chain[n++] = menuStack[i];
			}
		}
	}
	if ( focus ) {
		chain[n++] = focus;
	}
	for ( i = 1; i < n; i++ ) {
		if ( ( chain[i]->window.flags | chain[i - 1]->window.flags ) & WINDOW_POPUP ) {
			break;
		}
	}
	for ( ; i < n; i++ ) {
		raised[count++] = chain[i];
	}
	return count;
}

// the name of the row icon the mouse is over (rowButton "icon:"), in a box by the mouse, over everything
static void RowIcon_PaintTip( void ) {
	menuDef_t	*menu = Menu_GetFocused();
	itemDef_t	*over = NULL;
	vec4_t		back = { 0.02f, 0.03f, 0.10f, 0.95f }, edge = { 0.55f, 0.85f, 1, 0.8f }, white = { 1, 1, 1, 1 };
	float		tw, bx, by;
	int			i;

	for ( i = 0; menu && i < menu->itemCount; i++ ) {
		itemDef_t *it = menu->items[i];

		if ( it->rowIconTip && ( it->window.flags & WINDOW_VISIBLE ) && Rect_ContainsPoint( &it->window.rect, DC->cursorx, DC->cursory ) ) {
			over = it;
			break;
		}
	}
	if ( !over || Dropdown_IsOpen() ) {
		return;
	}
	tw = DC->textWidth( over->rowIconTip, 0.5f, FONT_SMALL );
	bx = DC->cursorx + 12;
	by = DC->cursory + 16;
	if ( bx + tw + 10 > SCREEN_WIDTH - 4 ) {
		bx = SCREEN_WIDTH - 4 - tw - 10;
	}
	DC->fillRect( bx, by, tw + 10, 20, back );
	DC->drawRect( bx, by, tw + 10, 20, 1, edge );
	DC->drawText( bx + 5, by + 3, 0.5f, white, over->rowIconTip, 0, 0, ITEM_TEXTSTYLE_NORMAL, FONT_SMALL );
}

void Menu_PaintAll() {
	int i, j, raisedCount, count, first = 0;
	menuDef_t *raised[MAX_OPEN_MENUS + 1];
	menuDef_t *order[MAX_MENUS + MAX_OPEN_MENUS + 1];
	char motd[MAX_STRING_CHARS];
	vec4_t v = { 1, 1, 1, 1 };

	if (captureFunc) {
		captureFunc(captureData);
	}

	// in definition order, then the menu in focus and the pop-ups it is over (raised); from the last one shown
	// that covers the screen (covers) on
	raisedCount = Menus_Raised( raised );
	count = 0;
	for (i = 0; i < Menu_Count(); i++) {
		for ( j = 0; j < raisedCount && raised[j] != &Menus[i]; j++ ) {
		}
		if ( j == raisedCount ) {
			order[count++] = &Menus[i];
		}
	}
	for ( j = 0; j < raisedCount; j++ ) {
		order[count++] = raised[j];
	}
	for ( i = 0; i < count; i++ ) {
		if ( order[i]->covers && ( order[i]->window.flags & WINDOW_VISIBLE ) ) {
			first = i;
		}
	}
	for ( i = first; i < count; i++ ) {
		Menu_Paint( order[i], qfalse );
	}
	if ( DC->paintOverlay ) {
		DC->paintOverlay();		// the music player's bar
	}
	Dropdown_Paint();		// over every menu
	RowIcon_PaintTip();		// a row icon's name, by the mouse

	if (debugMode) {
		vec4_t v = {1, 1, 1, 1};
		DC->drawText(5, 25, .5, v, va("fps: %f", DC->FPS), 0, 0, 0, 0);
		DC->drawText(5, 45, .5, v, va("x: %d  y:%d", (int)DC->cursorx, (int)DC->cursory), 0, 0, 0, 0);
	}

	// motd
	DC->getCVarString("cl_motdString", motd, sizeof(motd));
	if (strlen(motd)) {
		DC->drawText(10, DC->screenHeight - 15, 0.6f, v, motd, 0, 0, 0, 0);
	}
}

void Menu_Reset() {
	menuCount = 0;
	Menus_EngineRowsReset();
}

displayContextDef_t *Display_GetContext() {
	return DC;
}
 
void *Display_CaptureItem(int x, int y) {
	int i;

	for (i = 0; i < menuCount; i++) {
		// turn off focus each item
		// menu->items[i].window.flags &= ~WINDOW_HASFOCUS;
		if (Rect_ContainsPoint(&Menus[i].window.rect, x, y)) {
			return &Menus[i];
		}
	}
	return NULL;
}


// FIXME: 
qboolean Display_MouseMove(void *p, int x, int y) {
	int i;
	menuDef_t *menu = p;

	if ( menu == NULL && Dropdown_IsOpen() ) {		// the items under an open dropdown list keep their focus
		return qtrue;
	}
	if (menu == NULL) {
    menu = Menu_GetFocused();
		if (menu) {
			if (menu->window.flags & WINDOW_POPUP) {
				Menu_HandleMouseMove(menu, x, y);
				return qtrue;
			}
		}
		for (i = 0; i < menuCount; i++) {
			Menu_HandleMouseMove(&Menus[i], x, y);
		}
	} else {
		menu->window.rect.x += x;
		menu->window.rect.y += y;
		Menu_UpdatePosition(menu);
	}
 	return qtrue;

}

int Display_CursorType(int x, int y) {
	int i;
	for (i = 0; i < menuCount; i++) {
		rectDef_t r2;
		r2.x = Menus[i].window.rect.x - 3;
		r2.y = Menus[i].window.rect.y - 3;
		r2.w = r2.h = 7;
		if (Rect_ContainsPoint(&r2, x, y)) {
			return CURSOR_SIZER;
		}
	}
	return CURSOR_ARROW;
}


void Display_HandleKey(int key, qboolean down, int x, int y) {
	menuDef_t *menu = Display_CaptureItem(x, y);
	if (menu == NULL) {  
		menu = Menu_GetFocused();
	}
	if (menu) {
		Menu_HandleKey(menu, key, down );
	}
}

static void Window_CacheContents(windowDef_t *window) {
	if (window) {
		if (window->cinematicName) {
			int cin = DC->playCinematic(window->cinematicName, 0, 0, 0, 0);
			DC->stopCinematic(cin);
		}
	}
}


static void Item_CacheContents(itemDef_t *item) {
	if (item) {
		Window_CacheContents(&item->window);
	}

}

static void Menu_CacheContents(menuDef_t *menu) {
	if (menu) {
		int i;
		Window_CacheContents(&menu->window);
		for (i = 0; i < menu->itemCount; i++) {
			Item_CacheContents(menu->items[i]);
		}

		if (menu->soundName && *menu->soundName) {
			DC->registerSound(menu->soundName);
		}
	}

}

void Display_CacheAll() {
	int i;
	for (i = 0; i < menuCount; i++) {
		Menu_CacheContents(&Menus[i]);
	}
}


static qboolean Menu_OverActiveItem(menuDef_t *menu, float x, float y) {
 	if (menu && menu->window.flags & (WINDOW_VISIBLE | WINDOW_FORCED)) {
		if (Rect_ContainsPoint(&menu->window.rect, x, y)) {
			int i;
			for (i = 0; i < menu->itemCount; i++) {
				// turn off focus each item
				// menu->items[i].window.flags &= ~WINDOW_HASFOCUS;

				if (!(menu->items[i]->window.flags & (WINDOW_VISIBLE | WINDOW_FORCED))) {
					continue;
				}

				if (menu->items[i]->window.flags & WINDOW_DECORATION) {
					continue;
				}

				if (Rect_ContainsPoint(&menu->items[i]->window.rect, x, y)) {
					itemDef_t *overItem = menu->items[i];
					if (overItem->type == ITEM_TYPE_TEXT && overItem->text) {
						if (Rect_ContainsPoint(Item_CorrectedTextRect(overItem), x, y)) {
							return qtrue;
						} else {
							continue;
						}
					} else {
						return qtrue;
					}
				}
			}

		}
	}
	return qfalse;
}
