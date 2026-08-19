#ifndef VIDEO_H
#define VIDEO_H

#include <stdbool.h>

// The video mode, and the one thing in this game that changes the size of a
// frame.
//
// A console session with the profiler settled what the frame is spent on: the
// RDP is busy for four fifths of it, `tmem` is a flat quarter of a millisecond,
// and every part of the set costs almost exactly what it covers. The studio
// shell is eight triangles and the most expensive thing in the game. That is a
// fill-rate frame, and the only lever on a fill-rate frame that does not cost
// something on screen is drawing fewer pixels.
//
// Widescreen draws a quarter fewer of them, and it is a feature rather than a
// compromise -- which is the rare case where the cheap thing and the wanted
// thing are the same thing.
//
// ## How 16:9 works on a machine with a 4:3 signal
//
// The VI always outputs a 4:3 picture; what it scales into that picture is our
// framebuffer, whatever shape it is. So a 16:9 mode is a 320x180 framebuffer
// rendered with a 16:9 projection, and the only question is what the VI does
// with it:
//
//   * **Stretch** displays it across the whole 4:3 raster. A television set to
//     16:9 then stretches that back out, and the geometry comes out right. This
//     is the mode for a widescreen television, and the picture fills it.
//   * **Letterbox** asks the VI for a 16:9 picture area, which puts bars above
//     and below on a 4:3 screen. The geometry is right on *any* television, and
//     it is what a 4:3 CRT owner wants.
//
// Both draw the same 57,600 pixels instead of 76,800, so both are the same
// saving. The concession is a hundred and eighty lines where there were two
// hundred and forty; on a 16:9 display, 4:3 content has to lose something at
// the sides or the top anyway.
typedef enum
{
    VideoAspect_4x3 = 0,
    VideoAspect_16x9Stretch,   // fills a widescreen television
    VideoAspect_16x9Letterbox, // correct on any television, with bars
    VideoAspect_Count
} VideoAspect;

// Brings up the display. Always allocates for the largest mode, because
// display_change reuses the memory display_init allocated and may only ever
// shrink into it.
void video_init(void);

VideoAspect video_aspect(void);
const char *video_aspect_name(VideoAspect aspect);
void video_set_aspect(VideoAspect aspect);

// The framebuffer the game is currently drawing into. Width never changes.
int video_height(void);

// Keeps the 3D viewport in step with the framebuffer. Called once a frame,
// before anything places a camera: t3d works its aspect ratio out from the
// viewport's size, so a camera placed against a stale one is a stretched shot.
void video_update(void);

#endif // VIDEO_H
