#ifndef RENDERING_H
#define RENDERING_H

#define SCREEN_WIDTH 320

// The 4:3 framebuffer, and the number every 2D coordinate in this game was
// written against. It is still a constant because src/ui/grid.c is compiled by
// the host tests and cannot ask the video hardware anything -- and because the
// cursor grid it lays out is never drawn, only stepped through.
#define SCREEN_HEIGHT 240

// What the framebuffer actually is right now, which in a widescreen mode is
// 180 (see src/video.h). Anything that draws has to ask.
int screen_height(void);

// The three anchors a 2D layout needs once the frame can be two heights.
//
// Losing sixty lines is not a scale factor: a heading at the top belongs at the
// top in both, a caption bar belongs against the bottom edge in both, and a
// menu that reads as centred has to stay centred. So a coordinate declares
// which edge it is measured from rather than being multiplied by anything.
#define SCREEN_TOP_Y(y) (y)
int screen_bottom_y(int fromBottom);
// For content authored to sit around the middle of a 240-line frame: it moves
// up by half of whatever height was lost.
int screen_middle_y(int yAt240);

// A television throws the edges of the picture away. How much varies by set,
// but five per cent a side is the figure libdragon offers as VI_CRT_MARGIN and
// is the one worth designing to: anything a player has to *read* stays inside
// this, and anything decorative may run to the edge.
//
// This is not hypothetical. The settings screen's help text ran to x=292 and
// came back off the end of a real CRT.
#define SCREEN_SAFE_LEFT 24
#define SCREEN_SAFE_RIGHT (SCREEN_WIDTH - 24)
#define SCREEN_SAFE_WIDTH (SCREEN_SAFE_RIGHT - SCREEN_SAFE_LEFT)

// Box sprite dimensions, matching assets/box_sealed.png.
#define BOX_SPRITE_WIDTH 24
#define BOX_SPRITE_HEIGHT 16

#endif // RENDERING_H
