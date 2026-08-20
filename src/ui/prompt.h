#ifndef UI_PROMPT_H
#define UI_PROMPT_H

// Button prompts: a controller glyph and the word it does.
//
// Every prompt in this game used to be prose -- "A  OPEN     Z  BOARD     R
// PIN" -- which is legible and is not what a console game looks like. A player
// finds the blue button on the pad by its colour before they have read
// anything, and a row of coloured glyphs is the only version of a prompt that
// survives being glanced at.
//
// The glyphs come from one 64x32 atlas (assets/buttons.png, written by
// tools/gen_ui_sprites.py) of 12x12 cells, five to a row. The three numbers
// below and the order of UiButton are the C half of that agreement; the
// generator is the other half.

// In atlas order, which is the order GLYPHS is written in tools/gen_ui_sprites.py.
typedef enum
{
    UiButton_A = 0,
    UiButton_B,
    UiButton_Start,
    UiButton_Z,
    UiButton_Dpad,
    UiButton_C,
    UiButton_L,
    UiButton_R,
    UiButton_Stick,
    UiButton_Count
} UiButton;

#define UI_GLYPH_SIZE 12
#define UI_GLYPH_COLUMNS 5

typedef struct
{
    UiButton button;
    const char *label; // may be NULL for a glyph with no word beside it
} UiPrompt;

// Loads the atlas. Called once from game_init, because the sprite outlives
// every screen exactly as the fonts and the set do.
void ui_prompt_init(void);
void ui_prompt_free(void);

// Draws a row of prompts left to right from `x`, with `y` the text baseline.
//
// The labels are laid out first and the glyphs second, which is not an
// accident. rdpq_font resets the whole render mode from inside its atlas block
// and a sprite upload sets a TLUT, so interleaving the two would mean one
// texture load per glyph instead of one for the row. Pass one records where
// each glyph goes while it prints; pass two uploads the atlas once and draws
// every glyph as a textured rectangle out of it.
//
// At most UI_PROMPT_MAX items; anything past that is dropped rather than
// overrunning the position array.
#define UI_PROMPT_MAX 6

// How far apart the prompts sit. Fixed columns rather than natural flow, so
// that the whole row is one text call -- see ui_prompt_row -- and so that the
// prompts stay put between beats instead of shuffling sideways as the words
// change. Wide enough for the longest label in the game plus its glyph.
#define UI_PROMPT_COLUMN 72

void ui_prompt_row(int x, int y, const UiPrompt *items, int count);

// One glyph on its own, top-left positioned rather than on a baseline. For a
// prompt that is part of a sentence rather than a row of its own.
void ui_prompt_glyph(int x, int y, UiButton button);

#endif // UI_PROMPT_H
