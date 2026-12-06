#ifndef FONTS_H
#define FONTS_H

// The three fonts, registered in game_init. Font 0 is rdpq's built-in debug
// font and is never registered by us, so ours start at 1.
//
// The escape code at the start of an rdpq_text_printf format string selects a
// *style within the font passed as the id argument* -- "^01" is style 1, not
// font 1. The font itself is the id you pass, which is why every call site
// names one of these three.
#define FONT_ID_DISPLAY 1 // Anton 28px, outlined: headings and the logo
#define FONT_ID_UI 2      // Pixel Operator Bold 16px: everything the player reads
#define FONT_ID_SMALL 3   // Pixel Operator 8px: the prize board's 26 rows

// Styles, registered on every font so a style id means the same thing
// everywhere.
#define FONT_STYLE_WHITE 0
#define FONT_STYLE_HIGHLIGHT 1 // yellow: the current selection
#define FONT_STYLE_DIM 2       // grey: struck-off values, unavailable actions
#define FONT_STYLE_MONEY 3     // green: prize values
#define FONT_STYLE_COUNT 4

// Semantic aliases. Unlike the single-font setup these replaced, these now
// really do differ: H1 is a different typeface from BODY, not the same one at
// the same size.
#define FONT_SIZE_H1 FONT_ID_DISPLAY
#define FONT_SIZE_H2 FONT_ID_DISPLAY
#define FONT_SIZE_BODY FONT_ID_UI
#define FONT_SIZE_SMALL FONT_ID_SMALL
#define FONT_SIZE_DEBUG FONT_ID_UI

#endif // FONTS_H
