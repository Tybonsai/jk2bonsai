// ui_charselect.c
//
// The PLAYER page's character selection: a grid of portraits and the chosen character standing
// beside it.
//
// The stock menu lists the player models in a list box, one row that scrolls sideways. This draws
// the same heads (ui_main.c keeps the list and what choosing one does) as a grid of square tiles,
// four rows of them (five smaller ones where that shows every head) filled from the left, scrolled
// sideways by columns only where they still do not fit. The
// first tile is not a head from the list: it is the player's custom character (ui_charcreator.c),
// showing its captured portrait. Choosing it wears that character; where none has been made yet it
// opens the Custom Character screen. Without a parts catalogue (UI_CC_Available) there is no such tile.
//
// Owner draws: 303 the grid (special 1-5: its rows, a theme's; with its slider, the settings pages' own, while there is something
// to scroll; the cvar ui_cc_gridRows fixes the number of rows, 0 for as many as show every head),
// 304 the chosen character's model, standing on the page with nothing behind or around it.
// UI_CC_DrawRing is the ring the Custom Character screen draws behind its own preview: its item's
// picture (background, with style empty), none where the look gives none.
// The cvar ui_cc_custom is 1 while the chosen character is the custom one: the page shows its
// CUSTOMIZE button by it.
//
// Mouse: clicks and the slider's drag are read while drawing (the menu system gives an owner draw
// no mouse events of its own), the wheel through UI_CC_SelectKeyEvent. "charCreator pick <n>" picks
// the grid's n-th tile as a click does, for scripts.
//
// The grid's look is its item's (a menu theme's rules for it): backcolor behind each tile, bordercolor
// round it, the menu's focusColor round the one under the mouse and on its name, outlinecolor round
// the chosen one, forecolor the name and the custom tile's plus; a click on a tile runs the item's
// action (the look's click sound). Where the item gives none, JK2's own list's colours.

#include "ui_local.h"
#include "../ghoul2/g2.h"

#define GRID_ROWS_MIN		4			// rows of tiles: four, or five smaller ones where that shows every head
#define GRID_ROWS_MAX		5
#define GRID_GAP			2.0f		// between tiles, menu units down (across: the same on screen)
#define GRID_FOOT			22.0f		// under the tiles: the slider and the name
#define GRID_MAX_COLS		24
#define RING_SHARE			0.75f		// the ring's diameter in its picture

// A grid and a standing character can be drawn by several menus at once (the PLAYER page, and the AI
// Padawan list over it): each menu's keeps its own state, or the one drawn behind would take the press
// state of the one in front every frame and no click would ever count.
#define SEL_SLOTS			8
#define SEL_GRID			0
#define SEL_STANDING		1

typedef struct {
	const menuDef_t	*menu;					// the menu that draws it, and which of the two it is
	int				kind;
	int				drawn;					// when last drawn
	qboolean		wasDown;				// the button, when last drawn
	qboolean		wasOnTop;				// its menu in front, when last drawn
	int				scroll;					// a grid's first column shown
	qboolean		dragging;				// a grid's slider knob, or the standing character, is held
} selState_t;

extern menuDef_t	*uiPaintingMenu;		// ui_shared.c: the menu being drawn
static selState_t	selStates[SEL_SLOTS];

static selState_t	*gridFront;				// the grid in front when last drawn (for the wheel)
static itemDef_t	*gridItem;				// its item (its look; its action on a click)
static rectDef_t	gridRect;				// where it was drawn, when, and whether its menu was in front
static qboolean		gridOnTop;
static int			gridDrawn;
static int			gridCols, gridTotalCols;
static int			gridSaid[5] = { -1, -1, -1, -1, -1 };	// what ui_cc_gridInfo and ui_cc_gridScroll last said
static char			gridCustomName[MAX_QPATH * 2];
static qhandle_t	gridCustomIcon;

static void			*selGhoul2;
static char			selShown[MAX_QPATH * 2];
static float		selYaw = 160.0f;
static float		selDragX;

static qboolean Sel_IsCustom( const char *model ) {
	return (qboolean)( model && !Q_stricmpn( model, "cc_", 3 ) );
}

/*
The player's custom character as a model name, "cc_<code>/<skin>", or "" where none was made:
the one worn now, else the one last applied in the Custom Character screen (ui_cc_applied).
*/
static const char *Sel_CustomModel( void ) {
	static char	model[MAX_QPATH * 2];
	const char	*current = UI_CC_CurrentModel();

	if ( Sel_IsCustom( current ) && strchr( current, '/' ) ) {
		Q_strncpyz( model, current, sizeof( model ) );
		return model;
	}
	trap_Cvar_VariableStringBuffer( "ui_cc_applied", model, sizeof( model ) );
	if ( !Sel_IsCustom( model ) || !strchr( model, '/' ) ) {
		model[0] = 0;
	}
	return model;
}

/*
Picks a tile: 0 the custom character, 1.. the heads of the list.
*/
void UI_CC_PickTile( int tile ) {
	if ( tile < 0 || tile > UI_CC_HeadCount() || ( tile == 0 && !UI_CC_Available() ) ) {
		return;
	}
	// the grid's item's action: the look's click
	if ( gridItem && gridOnTop && uiInfo.uiDC.realTime - gridDrawn <= 200 && gridItem->action ) {
		Item_RunScript( gridItem, gridItem->action );
	}
	if ( tile == 0 ) {
		const char *model = Sel_CustomModel();

		if ( !model[0] ) {			// none made yet: make one
			Menus_OpenByName( "cc_creator" );
			return;
		}
		trap_Cvar_Set( "model", model );
		trap_Cvar_Set( "team_model", model );
		return;
	}
	UI_CC_SelectHead( tile - 1 );
}

/*
A head's name for the line under the grid: "kyle/default" is KYLE, "kyle/fpls" KYLE (FPLS).
*/
static const char *Sel_TileLabel( int tile ) {
	static char	label[96];
	char		name[80];
	char		*slash;

	if ( tile == 0 ) {
		return Sel_CustomModel()[0] ? "CUSTOM CHARACTER" : "CUSTOM CHARACTER  (make one)";
	}
	Q_strncpyz( name, UI_CC_HeadName( tile - 1 ), sizeof( name ) );
	Q_strupr( name );
	slash = strchr( name, '/' );
	if ( slash ) {
		*slash = 0;
		if ( Q_stricmp( slash + 1, "DEFAULT" ) && Q_stricmp( slash + 1, "RED" ) && Q_stricmp( slash + 1, "BLUE" ) ) {
			Com_sprintf( label, sizeof( label ), "%s  (%s)", name, slash + 1 );
			return label;
		}
	}
	Q_strncpyz( label, name, sizeof( label ) );
	return label;
}

/*
The custom character's portrait: the picture kept when it was applied (the engine answers for
models/players/cc_<code>/icon_<skin> with it, or with the creator's own picture).
*/
static qhandle_t Sel_CustomIcon( void ) {
	const char	*model = Sel_CustomModel();
	char		name[MAX_QPATH * 2];
	char		*slash;

	if ( !model[0] ) {
		return 0;
	}
	if ( !strcmp( model, gridCustomName ) && gridCustomIcon ) {
		return gridCustomIcon;
	}
	Q_strncpyz( gridCustomName, model, sizeof( gridCustomName ) );
	Q_strncpyz( name, model, sizeof( name ) );
	slash = strchr( name, '/' );
	*slash = 0;
	gridCustomIcon = trap_R_RegisterShaderNoMip( va( "models/players/%s/icon_%s", name, slash + 1 ) );
	return gridCustomIcon;
}

/*
The state of the grid or standing character the menu being drawn has (a slot of its own, the one
drawn longest ago given up when all are taken).
*/
static selState_t *Sel_State( int kind ) {
	selState_t	*s, *oldest = &selStates[0];
	int			i;

	for ( i = 0; i < SEL_SLOTS; i++ ) {
		s = &selStates[i];
		if ( s->menu == uiPaintingMenu && s->kind == kind && s->drawn ) {
			return s;
		}
		if ( s->drawn < oldest->drawn ) {
			oldest = s;
		}
	}
	memset( oldest, 0, sizeof( *oldest ) );
	oldest->menu = uiPaintingMenu;
	oldest->kind = kind;
	return oldest;
}

/*
A press: the button going down while the menu is in front, and was in front when last drawn. A click
that closes a pop-up over it (YES of a question) closes it as the button goes down, before the frame is
drawn: it is in front again with the button just down, which is not a press. The button is followed
while a menu covers it, and after a time it was not drawn at all (the page just opened) a button already
down is not a press either.
*/
static qboolean Sel_Pressed( selState_t *s ) {
	qboolean	raw = UI_CC_RawMouseDown();
	qboolean	onTop = UI_CC_OnTop();
	qboolean	pressed;

	if ( uiInfo.uiDC.realTime - s->drawn > 200 ) {
		s->wasDown = raw;
		s->wasOnTop = qfalse;
	}
	pressed = (qboolean)( onTop && s->wasOnTop && raw && !s->wasDown );
	s->wasDown = raw;
	s->wasOnTop = onTop;
	s->drawn = uiInfo.uiDC.realTime ? uiInfo.uiDC.realTime : 1;
	return pressed;
}

/*
The grid. Tiles are square on screen (the menu's 640x480 is stretched on a wide screen), in rows;
the columns that fit the rectangle's width are shown, and the slider under them moves through the
rest. Rows are filled from the left, one after the other.
*/
// one colour of the grid's look: the item's, where it gives one, else JK2's
static void Sel_Colour( vec4_t out, const float *own, qboolean given, float r, float g, float b, float a ) {
	if ( own && given ) {
		Vector4Copy( own, out );
	} else {
		out[0] = r; out[1] = g; out[2] = b; out[3] = a;
	}
}

void UI_CC_DrawHeadGrid( rectDef_t *rect, int themeRows ) {
	itemDef_t	*item = uiPaintingItem;
	menuDef_t	*menu = item ? (menuDef_t *)item->parent : NULL;
	vec4_t		back, edge, hover, chosen, shade, grey, light;
	float		aspect = uiInfo.uiDC.yscale / uiInfo.uiDC.xscale;
	float		tileH, tileW, gapX, mx, my, barX, barY, footY;
	int			usedRows, forced;
	int			count, rows, cols, totalCols, maxScroll, tile, row, col, selected, over;
	qboolean	down, clicked, custom, onTop;
	const char	*model;
	selState_t	*grid = Sel_State( SEL_GRID );
	int			first = UI_CC_Available() ? 0 : 1;	// the first tile shown: the custom one only with a parts catalogue

	Sel_Colour( back, item ? item->window.backColor : NULL, item && item->window.backColor[3] > 0, 0, 0, 0, 0.25f );
	Sel_Colour( edge, item ? item->window.borderColor : NULL, item && item->window.borderColor[3] > 0, 0.5f, 0.5f, 0.5f, 0.5f );
	Sel_Colour( chosen, item ? item->window.outlineColor : NULL, item && item->window.outlineColor[3] > 0, 1, 1, 0, 1 );
	Sel_Colour( grey, item ? item->window.foreColor : NULL, item && ( item->window.flags & WINDOW_FORECOLORSET ), 1, 1, 1, 1 );
	Sel_Colour( light, menu ? menu->focusColor : NULL, menu && menu->focusColor[3] > 0, 1, 1, 1, 1 );
	Vector4Copy( light, hover );
	hover[3] *= 0.9f;
	Vector4Copy( back, shade );
	shade[3] = 0.8f;

	model = UI_CC_CurrentModel();
	custom = Sel_IsCustom( model );
	trap_Cvar_Set( "ui_cc_custom", custom && !first ? "1" : "0" );

	count = 1 - first + UI_CC_HeadCount();		// tiles shown
	gapX = GRID_GAP * aspect;
	// ui_cc_gridRows 1-5: that many rows whatever fits (fewer rows are larger tiles, and more to scroll);
	// else the theme's (the item's special 1-5: JK2's look is one row of portraits)
	forced = (int)trap_Cvar_VariableValue( "ui_cc_gridRows" );
	if ( forced < 1 || forced > GRID_ROWS_MAX ) {
		forced = themeRows;
	}
	for ( rows = forced >= 1 && forced <= GRID_ROWS_MAX ? forced : GRID_ROWS_MIN; ; rows++ ) {
		tileH = ( rect->h - GRID_FOOT - ( rows - 1 ) * GRID_GAP ) / rows;
		tileW = tileH * aspect;
		cols = (int)( ( rect->w + gapX ) / ( tileW + gapX ) );
		if ( cols < 1 ) {
			cols = 1;
		}
		if ( cols > GRID_MAX_COLS ) {
			cols = GRID_MAX_COLS;
		}
		if ( count <= rows * cols || rows >= GRID_ROWS_MAX || forced == rows ) {
			break;
		}
	}
	totalCols = ( count + rows - 1 ) / rows;
	if ( totalCols < cols ) {
		totalCols = cols;
	}
	maxScroll = totalCols - cols;
	if ( grid->scroll > maxScroll ) {
		grid->scroll = maxScroll;
	}
	if ( grid->scroll < 0 ) {
		grid->scroll = 0;
	}
	clicked = Sel_Pressed( grid );
	onTop = UI_CC_OnTop();
	if ( onTop ) {				// the grid in front: the wheel's, and what the cvars below tell
		gridFront = grid;
		gridItem = item;
		gridRect = *rect;
		gridDrawn = uiInfo.uiDC.realTime;
		gridOnTop = qtrue;
		gridCols = cols;
		gridTotalCols = totalCols;
	} else if ( gridFront == grid ) {
		gridOnTop = qfalse;
	}
	// for scripts and checks: the layout (rows, columns shown, columns in all, tiles) and where it is
	// scrolled to, of the grid in front
	if ( onTop && ( rows != gridSaid[0] || cols != gridSaid[1] || totalCols != gridSaid[2] || count != gridSaid[3] ) ) {
		gridSaid[0] = rows; gridSaid[1] = cols; gridSaid[2] = totalCols; gridSaid[3] = count;
		trap_Cvar_Set( "ui_cc_gridInfo", va( "%i %i %i %i", rows, cols, totalCols, count ) );
	}

	mx = UI_CC_CursorX() - rect->x;
	my = UI_CC_CursorY() - rect->y;
	down = UI_CC_MouseDown();

	// under the last row that has a tile: the slider (the settings pages' own bar and knob, while
	// there are columns out of sight) and the name
	usedRows = ( count + totalCols - 1 ) / totalCols;
	footY = rect->y + usedRows * ( tileH + GRID_GAP );
	barX = rect->x + ( rect->w - SLIDER_WIDTH ) * 0.5f;
	barY = footY + 1;
	if ( maxScroll > 0 ) {
		if ( clicked && UI_CC_CursorX() >= barX - 6 && UI_CC_CursorX() <= barX + SLIDER_WIDTH + 6
			&& UI_CC_CursorY() >= barY - 2 && UI_CC_CursorY() <= barY + SLIDER_HEIGHT + 2 ) {
			grid->dragging = qtrue;
		}
		if ( grid->dragging ) {
			if ( !down ) {
				grid->dragging = qfalse;
			} else {
				float at = ( UI_CC_CursorX() - barX ) / SLIDER_WIDTH;

				at = at < 0 ? 0 : at > 1 ? 1 : at;
				grid->scroll = (int)( at * maxScroll + 0.5f );
			}
		}
		UI_DrawHandlePic( barX, barY, SLIDER_WIDTH, SLIDER_HEIGHT, uiInfo.uiDC.Assets.sliderBar );
		UI_DrawHandlePic( barX + SLIDER_WIDTH * grid->scroll / (float)maxScroll - SLIDER_THUMB_WIDTH * 0.5f, barY - 2,
			SLIDER_THUMB_WIDTH, SLIDER_THUMB_HEIGHT, uiInfo.uiDC.Assets.sliderThumb );
	} else {
		grid->dragging = qfalse;
	}

	if ( onTop && grid->scroll != gridSaid[4] ) {
		gridSaid[4] = grid->scroll;
		trap_Cvar_Set( "ui_cc_gridScroll", va( "%i", grid->scroll ) );
	}
	selected = custom ? 0 : UI_CC_SelectedHead() + 1;
	over = -1;
	for ( row = 0; row < rows; row++ ) {
		for ( col = 0; col < cols; col++ ) {
			float		x = rect->x + col * ( tileW + gapX );
			float		y = rect->y + row * ( tileH + GRID_GAP );
			qhandle_t	icon;
			qboolean	inside;

			tile = row * totalCols + col + grid->scroll;
			if ( tile >= count ) {
				continue;
			}
			tile += first;
			inside = (qboolean)( !grid->dragging && mx >= x - rect->x && mx < x - rect->x + tileW
				&& my >= y - rect->y && my < y - rect->y + tileH );
			if ( inside ) {
				over = tile;
			}
			UI_FillRect( x, y, tileW, tileH, back );
			icon = tile == 0 ? Sel_CustomIcon() : UI_CC_HeadIcon( tile - 1 );
			if ( icon ) {
				trap_R_SetColor( NULL );
				UI_DrawHandlePic( x, y, tileW, tileH, icon );
			}
			if ( tile == 0 && icon ) {	// the custom character's tile says what it is
				float w = Text_Width( "CUSTOM", 0.36f, 2 );

				UI_FillRect( x, y + tileH - 8, tileW, 8, shade );
				UI_CC_Text( x + ( tileW - w ) * 0.5f, y + tileH - 8.5f, 0.36f, light, "CUSTOM", 2 );
			} else if ( tile == 0 ) {	// none made yet: a plus in the middle, drawn as two bars (a glyph's
										// own spacing put it off centre), square on screen
				float cx = x + tileW * 0.5f, cy = y + tileH * 0.5f;
				float arm = tileH * 0.36f, bar = tileH * 0.06f;

				UI_FillRect( cx - arm * aspect * 0.5f, cy - bar * 0.5f, arm * aspect, bar, grey );
				UI_FillRect( cx - bar * aspect * 0.5f, cy - arm * 0.5f, bar * aspect, ( arm - bar ) * 0.5f, grey );
				UI_FillRect( cx - bar * aspect * 0.5f, cy + bar * 0.5f, bar * aspect, ( arm - bar ) * 0.5f, grey );
			}
			if ( tile == selected ) {
				UI_DrawRect( x, y, tileW, tileH, chosen );
				UI_DrawRect( x + aspect, y + 1, tileW - 2 * aspect, tileH - 2, chosen );
			} else {
				UI_DrawRect( x, y, tileW, tileH, inside ? hover : edge );
			}
		}
	}
	if ( clicked && over >= 0 ) {
		UI_CC_PickTile( over );
	}
	// the name of the tile under the cursor, else of the chosen one
	tile = over >= 0 ? over : selected;
	if ( tile >= first && tile - first < count ) {
		UI_CC_Text( rect->x, footY + 2, 0.5f, over >= 0 ? light : grey, Sel_TileLabel( tile ), 2 );
	}
}

/*
The mouse wheel over the grid moves it a column. Returns qtrue when the grid took the key.
*/
qboolean UI_CC_SelectKeyEvent( int key, qboolean down ) {
	float x = UI_CC_RawCursorX() - gridRect.x, y = UI_CC_RawCursorY() - gridRect.y;

	if ( ( key != A_MWHEELUP && key != A_MWHEELDOWN ) || !gridFront || !gridOnTop || uiInfo.uiDC.realTime - gridDrawn > 200
		|| x < 0 || y < 0 || x >= gridRect.w || y >= gridRect.h ) {
		return qfalse;
	}
	if ( down ) {
		gridFront->scroll += key == A_MWHEELUP ? -1 : 1;
		if ( gridFront->scroll > gridTotalCols - gridCols ) {
			gridFront->scroll = gridTotalCols - gridCols;
		}
		if ( gridFront->scroll < 0 ) {
			gridFront->scroll = 0;
		}
	}
	return qtrue;
}

/*
A ring (the owner draw's item's picture: background, with style empty, so the menu does not stretch it
over the item), round on screen, in the middle of the rectangle: what a character model stands in front
of instead of a box. Nothing where the item has no picture.
*/
void UI_CC_DrawRing( rectDef_t *rect ) {
	float		aspect = uiInfo.uiDC.yscale / uiInfo.uiDC.xscale;
	float		high = rect->h, wide;
	qhandle_t	ring = uiPaintingItem && uiPaintingItem->window.style == WINDOW_STYLE_EMPTY ? uiPaintingItem->window.background : 0;

	if ( !ring ) {
		return;
	}

	if ( high * aspect > rect->w ) {
		high = rect->w / aspect;
	}
	high /= RING_SHARE;				// the picture is larger than the ring in it
	wide = high * aspect;
	trap_R_SetColor( NULL );
	UI_DrawHandlePic( rect->x + ( rect->w - wide ) * 0.5f, rect->y + ( rect->h - high ) * 0.5f, wide, high, ring );
}

void UI_CC_FreeSelected( void ) {
	if ( selGhoul2 ) {
		trap_CC_G2_CleanModels( &selGhoul2 );
	}
	selGhoul2 = NULL;
	selShown[0] = 0;
}

/*
Does this player model stand on the second skeleton a package brings (skeleton.cfg names it)? Its
file says which skeleton it is on (mdxmHeader_t: ident, version, name[64], animName[64]). Created
characters always do, and their file is one the engine joins on reading: not read for this.
*/
static qboolean Sel_OnSecondSkeleton( const char *name ) {
	fileHandle_t	f;
	char			header[136];
	int				len;
	const char		*skeleton;

	if ( !Q_stricmpn( name, "cc_", 3 ) ) {
		return qtrue;
	}
	skeleton = UI_CC_SkeletonName();
	if ( !skeleton[0] ) {
		return qfalse;
	}
	len = trap_FS_FOpenFile( va( "models/players/%s/model.glm", name ), &f, FS_READ );
	if ( !f ) {
		return qfalse;
	}
	if ( len < (int)sizeof( header ) ) {
		trap_FS_FCloseFile( f );
		return qfalse;
	}
	trap_FS_Read( header, sizeof( header ), f );
	trap_FS_FCloseFile( f );
	header[sizeof( header ) - 1] = 0;
	Q_strlwr( header + 72 );
	return (qboolean)( strstr( header + 72, skeleton ) != NULL );
}

/*
A player model's skin file, as the game finds it (bg_misc.c BG_PlayerSkinPath, which the menu
module of the engine alone does not have): a created character in chosen colours wears the colour
skin the renderer makes for its colour code, every other model its own model_<skin>.skin.
*/
static const char *Sel_SkinPath( const char *name, const char *skin ) {
	if ( !Q_stricmpn( name, "cc_", 3 ) && Q_stricmp( skin, "default" ) && Q_stricmp( skin, "red" ) && Q_stricmp( skin, "blue" ) ) {
		return va( "models/players/_cc/%s.skin", skin );
	}
	return va( "models/players/%s/model_%s.skin", name, skin );
}

/*
Makes the model shown the chosen character: its own player model in its skin, standing in its
skeleton's idle.
*/
static void Sel_Update( const char *model ) {
	char		name[MAX_QPATH * 2];
	char		*slash;
	const char	*skin;
	int			index, first, count;
	float		fps;

	if ( selGhoul2 && !strcmp( model, selShown ) ) {
		return;
	}
	UI_CC_FreeSelected();
	Q_strncpyz( selShown, model, sizeof( selShown ) );
	Q_strncpyz( name, model, sizeof( name ) );
	slash = strchr( name, '/' );
	if ( slash ) {
		*slash = 0;
	}
	skin = slash ? slash + 1 : "default";
	if ( !name[0] ) {
		return;
	}
	index = trap_CC_G2_InitModel( &selGhoul2, va( "models/players/%s/model.glm", name ), 0,
		trap_R_RegisterSkin( Sel_SkinPath( name, skin ) ), 0, 0, 0 );
	if ( index < 0 || !selGhoul2 ) {
		selGhoul2 = NULL;
		return;
	}
	UI_CC_Idle( Sel_OnSecondSkeleton( name ), &first, &count, &fps );
	trap_CC_G2_SetBoneAnim( selGhoul2, index, "model_root", first, first + count, BONE_ANIM_OVERRIDE_LOOP, fps / 20.0f,
		uiInfo.uiDC.realTime, -1, 0 );
}

/*
The chosen character, whole, on the page itself. Drag it to turn it.
*/
void UI_CC_DrawSelected( rectDef_t *rect ) {
	refdef_t	refdef;
	refEntity_t	ent;
	vec3_t		angles;
	float		mx = UI_CC_CursorX() - rect->x, my = UI_CC_CursorY() - rect->y;
	qboolean	down = UI_CC_MouseDown();
	selState_t	*sel = Sel_State( SEL_STANDING );
	const char	*model = UI_CC_CurrentModel();

	trap_Cvar_Set( "ui_cc_custom", Sel_IsCustom( model ) && UI_CC_Available() ? "1" : "0" );
	if ( Sel_Pressed( sel ) && mx >= 0 && my >= 0 && mx < rect->w && my < rect->h ) {	// as the grid's
		sel->dragging = qtrue;
		selDragX = UI_CC_CursorX();
	}
	if ( sel->dragging ) {
		if ( !down ) {
			sel->dragging = qfalse;
		} else {
			selYaw = AngleNormalize360( selYaw + ( UI_CC_CursorX() - selDragX ) * 1.5f );
			selDragX = UI_CC_CursorX();
		}
	}
	// (no ring behind it here: on the PLAYER pages it lay over the Force settings and the description
	// panel. The Custom Character screen, which has the room, keeps it: ui_charcreator.c)
	Sel_Update( model );
	if ( !selGhoul2 ) {
		return;
	}
	memset( &refdef, 0, sizeof( refdef ) );
	refdef.rdflags = RDF_NOWORLDMODEL;
	AxisClear( refdef.viewaxis );
	refdef.x = rect->x * uiInfo.uiDC.xscale;
	refdef.y = rect->y * uiInfo.uiDC.yscale;
	refdef.width = rect->w * uiInfo.uiDC.xscale;
	refdef.height = rect->h * uiInfo.uiDC.yscale;
	refdef.fov_y = 30;
	refdef.fov_x = RAD2DEG( 2 * atan2( tan( DEG2RAD( refdef.fov_y ) * 0.5 ) * refdef.width / refdef.height, 1 ) );
	refdef.time = uiInfo.uiDC.realTime;

	trap_R_ClearScene();
	memset( &ent, 0, sizeof( ent ) );
	VectorSet( angles, 0, selYaw, 0 );
	AnglesToAxis( angles, ent.axis );
	VectorCopy( angles, ent.angles );
	VectorSet( ent.origin, 138, 0, -8 );		// as the Custom Character screen's whole view
	VectorCopy( ent.origin, ent.lightingOrigin );
	VectorCopy( ent.origin, ent.oldorigin );
	ent.ghoul2 = selGhoul2;
	ent.radius = 64;
	ent.renderfx = RF_LIGHTING_ORIGIN | RF_NOSHADOW;
	ent.shaderRGBA[0] = ent.shaderRGBA[1] = ent.shaderRGBA[2] = ent.shaderRGBA[3] = 255;
	trap_R_AddRefEntityToScene( &ent );
	trap_R_RenderScene( &refdef );
}
