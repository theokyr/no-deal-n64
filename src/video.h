#ifndef VIDEO_H
#define VIDEO_H

#include <stdbool.h>

// The video mode: what shape the picture is, and how many lines it is drawn in.
//
// ## Widescreen on a machine with a 4:3 signal
//
// The VI always scales the framebuffer into a 4:3 picture, so the framebuffer's
// own width over height says nothing about the shape the viewer sees. A
// television set to stretch pulls that 4:3 picture out to 16:9, which makes a
// pixel non-square -- and the way to be *correct* under that stretch is to
// render a 16:9 frustum squeezed into the same raster, so the television's
// stretch undoes the squeeze. That is anamorphic widescreen, it is what the
// N64 games that offered widescreen did, and on this machine it is a change to
// the projection matrix and to nothing else. It costs no fill rate.
//
// Letterbox is a different arrangement of the same idea for a 4:3 set: ask the
// VI for a 16:9 picture area, and the bars are in the signal. What matters for
// this game is a detail of it -- that window is only ever 180 scanlines tall
// (240 * (9/16) / (3/4)), so rendering 240 lines into it is work the VI throws
// away on the way out. 320x180 is the *natively correct* height for letterbox,
// not a compromise, and it is a quarter fewer pixels through the unit a console
// session showed to be four fifths busy.
typedef enum
{
    // 320x240, 4:3. What the game was built in.
    VideoAspect_4x3 = 0,
    // 320x240, 16:9 frustum, full raster. For a television set to stretch or
    // "full". Every one of the 240 lines is displayed, so nothing is lost.
    VideoAspect_16x9 = 1,
    // 320x180 in a 16:9 window, bars above and below. Right on any television,
    // and the only mode that draws fewer pixels.
    VideoAspect_16x9Box = 2,
    VideoAspect_Count
} VideoAspect;

// Brings up the display. Always allocates for the largest mode, because
// display_change reuses the memory display_init allocated and may only ever
// shrink into it.
void video_init(void);

VideoAspect video_aspect(void);
const char *video_aspect_name(VideoAspect aspect);
void video_set_aspect(VideoAspect aspect);

// Draw into a narrower raster without changing the shape of the picture.
//
// The VI computes its horizontal scale from the framebuffer's own width and
// stretches whatever it is given into the same picture area, so a 288-wide
// buffer fills the screen a 320-wide one does. Ten per cent fewer pixels, for
// ten per cent less horizontal resolution -- which on a fill-bound frame is
// the largest lever left, and on a television is a softer picture.
//
// Not a VideoAspect, deliberately: the settings screen cycles the aspect enum
// and this is not a shape, it is a sharpness. It exists to be measured before
// anybody decides whether it is worth offering.
//
// **The 2D layout is not adjusted for it and will not be until it has a
// number.** Every HUD coordinate in this game was written against a 320-wide
// raster, and the attach scissor silently clips whatever runs past 288 -- the
// corner status line at x=234 loses its last two characters, which an ares
// capture shows plainly. Reachable only from the sweep for that reason.
void video_set_raster_narrow(bool narrow);
bool video_raster_narrow(void);
int video_width(void);

// The framebuffer the game is currently drawing into. Width never changes.
int video_height(void);

// Keeps the renderer in step with the mode. Called once a frame, before
// anything places a camera: a shot placed against a stale aspect ratio is a
// stretched shot.
void video_update(void);

#endif // VIDEO_H
