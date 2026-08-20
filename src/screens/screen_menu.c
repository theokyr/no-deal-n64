#include "screen_menu.h"
#include "../game.h"
#include "../audio/sound.h"
#include <rdpq.h>
#include "../fonts.h"
#include "../rendering.h"
#include "../scene/scene.h"
#include "../ui/panel.h"
#include "../ui/prompt.h"

// The host's portrait. Owned by this screen because it is the only thing that
// draws it, unlike the set and the glyph atlas.
sprite_t *ferentinos;

// The menu is a column down the left of the frame, and the set is what fills
// the rest of it. That is not decoration: the four menu framings in
// src/scene/studio.c all put their subject centre or stage right, precisely so
// that this column has something to sit against rather than over.
//
// The column had a card behind it for an afternoon and it went for two reasons
// at once. It was 142 by 178 -- a rectangle over most of the left half of the
// picture, on the one screen whose whole job is to show the set off. And it was
// expensive: the 2D pass runs before the set and claims depth, so a panel is
// standard mode with a flat combiner rather than fill mode, at four times the
// cost, and a PAL console measured the menu's 2D pass at six to seven
// milliseconds of a twenty millisecond frame with it in. The menu was the only
// camera in the game missing its refresh rate again, for a rectangle.
//
// What is kept from that pass is the *layout*: a title, a framed portrait and a
// list down one side, rather than a face floating in the middle of the picture
// with the title drawn across its chin.
#define MENU_PANEL_LEFT 12
#define MENU_ROWS 3

typedef struct
{
    int titleBase;
    int portraitTop;
    int portraitSize;
    int firstRow;
    int rowPitch;
    int promptBase;
} MenuLayout;

// Worked out from the height the frame actually has, the way the settings list
// and the prize board are. In a widescreen mode there are sixty fewer lines,
// and a layout written down for 240 puts the last row off the bottom of them.
static MenuLayout menu_layout(void)
{
    const bool tall = screen_height() >= SCREEN_HEIGHT;

    MenuLayout out;
    out.titleBase = tall ? 56 : 44;
    out.portraitTop = out.titleBase + 8;
    out.portraitSize = tall ? 64 : 44;
    out.promptBase = screen_bottom_y(UI_PROMPT_BAR_BASELINE);

    // The list hangs from the bottom of the space, not from the top of it.
    // Anchored at the top with a minimum pitch, a 180-line frame put the last
    // row at y=150 against a prompt strip that starts at 150 -- and since the
    // 2D pass claims depth rather than sorting, whatever is drawn last simply
    // covers what is under it. "Settings" was painted over by its own prompt
    // bar. From the bottom, a short frame loses air above the list instead.
    const int listTop = out.portraitTop + out.portraitSize + 14;
    const int listBottom = screen_bottom_y(UI_PROMPT_BAR_HEIGHT + 8);
    int pitch = (listBottom - listTop) / MENU_ROWS;
    if (pitch > 24) pitch = 24;
    if (pitch < 16) pitch = 16;

    out.rowPitch = pitch;
    out.firstRow = listBottom - (MENU_ROWS - 1) * pitch;
    return out;
}

ScreenMenuState *screen_menu_create()
{
    ScreenMenuState *screen = (ScreenMenuState *)malloc(sizeof(*screen));
    if (!screen) return NULL;

    screen->cursorPosition = 0;
    screen->cursorPositionMin = 0;
    screen->cursorPositionMax = MENU_ROWS - 1;
    screen->inspectView = StudioView_Menu;
    return screen;
}

void screen_menu_init(ScreenMenuState *pScreenState)
{
    ferentinos = sprite_load("rom://ferentinos.sprite");
    (void)pScreenState; // the set is owned by State and is already loaded

    // Unconditional, because asking for the cue that is already playing does
    // nothing. That is what lets high scores and settings say nothing at all
    // and keep the theme running, while arriving from a finished game -- which
    // did change the cue -- replays the warmup that leads into it.
    sound_music(SoundMusic_Menu);
}

void screen_menu_destroy(ScreenMenuState *pScreenState)
{
    if (pScreenState)
    {
        free(pScreenState);
    }

    if (ferentinos) {
        sprite_free(ferentinos);
        ferentinos = NULL;
    }
}

void screen_menu_update(ScreenMenuState *pScreenState)
{
    Studio *studio = game_studio();
    if (!studio) return;

    // Reset the set. The studio outlives every screen, so without this the
    // menu inherits whatever the last game left it dressed as -- which after a
    // finished game is a board with no cases on it.
    StudioDressing dressing;
    studio_dressing_default(&dressing);
    studio_set_dressing(studio, &dressing);

    // The camera is chosen every frame rather than on the frame it changes, so
    // the studio decides whether that is a cut or a no-op.
    studio_camera_set(studio, pScreenState ? pScreenState->inspectView : StudioView_Menu);
    studio_update(studio);
}

// The 3D pass. Runs before the 2D menu is drawn over the top, and is what
// clears the framebuffer.
void screen_menu_draw_3d(ScreenMenuState *pScreenState)
{
    (void)pScreenState;

    Studio *studio = game_studio();
    if (studio) studio_draw(studio);
}

// The portrait, in a frame, so it reads as a monitor hanging on the set rather
// than as a head cut out and stuck on the picture.
static void screen_menu_draw_portrait(const MenuLayout *layout)
{
    if (!ferentinos) return;

    const int x = MENU_PANEL_LEFT + 10;
    const int y = layout->portraitTop;
    const int size = layout->portraitSize;

    // A frame, not a panel. The sprite is opaque and covers everything a panel
    // behind it would draw, and the frame is what makes the portrait read as a
    // monitor hanging on the set rather than as a head cut out and stuck on the
    // picture. Eight hundred pixels against four thousand nine hundred.
    ui_panel_frame(x - 3, y - 3, x + size + 2, y + size + 2, 3);

    // A sprite blit does not reset the colour combiner and rdpq_font does not
    // put the standard one back, so a portrait drawn after any text is a
    // silhouette in that text's colour. Nothing draws before this today; the
    // restore is here so that stays true of whatever is added tomorrow.
    scene_2d_restore();
    rdpq_sprite_blit(ferentinos, x, y, &(rdpq_blitparms_t){
        .scale_x = (float)size / 64.0f,
        .scale_y = (float)size / 64.0f,
    });
}

void screen_menu_draw(ScreenMenuState *pScreenState)
{
    // Camera inspection hides the menu. Judging a framing through a title, a
    // face sprite and three lines of text over the middle of it is guesswork,
    // and the set is the thing being looked at.
    if (pScreenState && pScreenState->inspectView != StudioView_Menu)
    {
        rdpq_text_printf(NULL, FONT_SIZE_SMALL, 6, screen_bottom_y(8), "^02camera %d",
                         (int)pScreenState->inspectView);
        return;
    }

    static const char *const rows[MENU_ROWS] = {"Start Game", "High Scores", "Settings"};
    const MenuLayout layout = menu_layout();
    const int cursor = pScreenState ? pScreenState->cursorPosition : 0;

    rdpq_text_printf(NULL, FONT_SIZE_H1, MENU_PANEL_LEFT + 10, layout.titleBase,
                     "^00NO DEAL");
    screen_menu_draw_portrait(&layout);

    for (int row = 0; row < MENU_ROWS; ++row)
    {
        const int y = layout.firstRow + row * layout.rowPitch;
        const bool selected = (row == cursor);

        // A bar rather than an arrow. "->" is two glyphs of a proportional
        // face that have to be positioned by hand and land differently in
        // every font; a filled rule is exactly where it is put, and it says
        // "this row" without competing with the word next to it.
        if (selected)
        {
            ui_panel_bar(MENU_PANEL_LEFT + 4, y - 11, MENU_PANEL_LEFT + 7, y + 1);
        }

        rdpq_text_printf(NULL, FONT_SIZE_BODY, MENU_PANEL_LEFT + 14, y,
                         selected ? "^01%s" : "^00%s", rows[row]);
    }

    static const UiPrompt prompts[] = {
        {UiButton_Dpad, "MOVE"},
        {UiButton_A, "SELECT"},
        {UiButton_C, "CAMERA"},
    };
    ui_prompt_bar();
    ui_prompt_row(SCREEN_SAFE_LEFT, layout.promptBase, prompts, 3);
}

void screen_menu_onCheckPressedUp(ScreenMenuState *pScreenState, struct controller_data keys)
{
    if (keys.c[0].up)
    {
        // A list cursor is pitched a little above the grid's, so the two menus
        // are distinguishable with your eyes shut. Same twenty-millisecond
        // sample; nothing else differs.
        sound_play_at(SoundFx_Tick, 1.14f, 0.85f);
        if (pScreenState->cursorPosition <= pScreenState->cursorPositionMin)
        {
            pScreenState->cursorPosition = pScreenState->cursorPositionMax; // jump to bottom
            return;
        }
        pScreenState->cursorPosition--;
    }
}

void screen_menu_onCheckPressedDown(ScreenMenuState *pScreenState, struct controller_data keys)
{
    if (keys.c[0].down)
    {
        sound_play_at(SoundFx_Tick, 1.14f, 0.85f);
        if (pScreenState->cursorPosition >= pScreenState->cursorPositionMax)
        {
            pScreenState->cursorPosition = pScreenState->cursorPositionMin; // return to start
            return;
        }
        pScreenState->cursorPosition++;
    }
}

void screen_menu_onCheckPressedA(ScreenMenuState *pScreenState, struct controller_data keys)
{
    if (keys.c[0].A)
    {
        sound_play(SoundFx_Blip);
        switch (pScreenState->cursorPosition)
        {
        case 0:
            game_change_screen(ScreenPlaying);
            break;
        case 1:
            game_change_screen(ScreenHighScores);
            break;
        case 2:
            game_change_screen(ScreenSettings);
            break;
        default:
            break;
        }
    }
}

// The C buttons walk the six cameras of docs/v2-presentation.md section 5.
//
// This is a set-inspection aid, not a game feature: every camera other than the
// menu orbit is otherwise only reachable by playing far enough into a game to
// trigger it, which makes framing one of them a ten-minute round trip. It lives
// on the menu because the menu is the one screen with no camera of its own to
// fight over.
static void screen_menu_onCheckInspectCamera(ScreenMenuState *pScreenState, struct controller_data keys)
{
    int view = pScreenState->inspectView;

    if (keys.c[0].C_right) view = (view + 1) % StudioView_Count;
    else if (keys.c[0].C_left) view = (view + StudioView_Count - 1) % StudioView_Count;
    else if (keys.c[0].C_down) view = StudioView_Menu;
    else return;

    pScreenState->inspectView = (StudioView)view;
    debugf("menu: camera %d\n", view);
}

void screen_menu_input(ScreenMenuState *pScreenState, struct controller_data keys)
{
    if (pScreenState == NULL)
    {
        return;
    }

    screen_menu_onCheckPressedUp(pScreenState, keys);
    screen_menu_onCheckPressedDown(pScreenState, keys);
    screen_menu_onCheckPressedA(pScreenState, keys);
    screen_menu_onCheckInspectCamera(pScreenState, keys);
}
