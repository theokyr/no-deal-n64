#include "video.h"

#include <libdragon.h>

#include "rendering.h"
#include "scene/scene.h"

// 320 wide throughout. Only the height changes, which is what makes the whole
// thing a display_change rather than a reallocation: 320x180 fits inside the
// memory 320x240 was allocated with, and libdragon's display_change is
// explicitly allowed to shrink into what display_init took.
#define VIDEO_HEIGHT_4X3 SCREEN_HEIGHT
#define VIDEO_HEIGHT_16X9 180

// The narrow raster is 288 rather than 320: still a multiple of four, which
// display_change requires, and 576 bytes of line stride rather than the 512 a
// 256-wide buffer would give -- a power-of-two stride invites RDRAM row
// conflicts between the colour and depth streams, which is the same reason
// libdragon places the Z buffer at the top of the heap.
#define VIDEO_WIDTH_NARROW 288

static VideoAspect currentAspect = VideoAspect_4x3;
static bool rasterNarrow = false;
static int viewportHeight = 0;
static int viewportWidth = 0;

// The display aspect ratio each mode produces on the viewer's television --
// which is what the camera has to project for, and is not the framebuffer's
// own shape. See the note in video.h.
static float aspect_ratio_for(VideoAspect aspect)
{
    return (aspect == VideoAspect_4x3) ? (4.0f / 3.0f) : (16.0f / 9.0f);
}

static int width_for(void)
{
    return rasterNarrow ? VIDEO_WIDTH_NARROW : SCREEN_WIDTH;
}

int video_width(void)
{
    const int width = (int)display_get_width();
    return width > 0 ? width : SCREEN_WIDTH;
}

bool video_raster_narrow(void)
{
    return rasterNarrow;
}

static resolution_t resolution_for(VideoAspect aspect)
{
    switch (aspect)
    {
    case VideoAspect_16x9:
        // Same raster as 4:3. The widescreen is entirely in the projection:
        // all 240 lines are displayed, so there is nothing to gain by drawing
        // fewer of them and a quarter of the picture to lose.
        return (resolution_t){.width = width_for(), .height = VIDEO_HEIGHT_4X3};

    case VideoAspect_16x9Box:
        // The VI is asked for a 16:9 picture area, which on a 4:3 raster is a
        // window 180 scanlines tall. Drawing 180 is therefore drawing exactly
        // what will be shown -- and a quarter fewer pixels than 4:3.
        return (resolution_t){.width = width_for(), .height = VIDEO_HEIGHT_16X9,
                              .aspect_ratio = 16.0f / 9.0f};

    case VideoAspect_4x3:
    default:
        return (resolution_t){.width = width_for(), .height = VIDEO_HEIGHT_4X3};
    }
}

void video_init(void)
{
    // The largest mode, whatever the game will settle on, because every later
    // change has to fit in the framebuffers and the Z-buffer this allocates.
    //
    // FILTERS_RESAMPLE and not one of the antialiasing filters, which is the
    // other half of a decision made in scene_frame_begin: the RDP's coverage
    // antialiasing on external edges has to be finished by the VI, this does
    // not finish it, and so it was being computed and thrown away.
    display_init(resolution_for(VideoAspect_4x3), DEPTH_16_BPP, SCENE_FB_COUNT,
                 GAMMA_NONE, FILTERS_RESAMPLE);
    currentAspect = VideoAspect_4x3;
}

VideoAspect video_aspect(void)
{
    return currentAspect;
}

const char *video_aspect_name(VideoAspect aspect)
{
    switch (aspect)
    {
    // Short on purpose: this is drawn in a settings row at sixteen pixels,
    // inside a safe area two hundred and seventy pixels wide.
    case VideoAspect_16x9: return "16:9";
    case VideoAspect_16x9Box: return "16:9 BOX";
    case VideoAspect_4x3:
    default: return "4:3";
    }
}

int video_height(void)
{
    const int height = (int)display_get_height();
    return height > 0 ? height : VIDEO_HEIGHT_4X3;
}

void video_set_aspect(VideoAspect aspect)
{
    if (aspect < 0 || aspect >= VideoAspect_Count) return;
    if (aspect == currentAspect) return;

    // Frames already handed out finish at the size they were handed out at, so
    // the RCP is drained first rather than left holding a buffer whose
    // dimensions are about to change under it.
    rspq_wait();

    currentAspect = aspect;
    display_change(resolution_for(aspect), DEPTH_16_BPP, SCENE_FB_COUNT,
                   GAMMA_NONE, FILTERS_RESAMPLE);
    viewportHeight = 0; // force video_update to reapply, height or not
    video_update();

    debugf("video: %s, %lux%lu\n", video_aspect_name(aspect),
           (unsigned long)display_get_width(), (unsigned long)display_get_height());
}

// The layout anchors declared in rendering.h. They live here because they are
// answers about the current video mode, and this is the module that owns it.
int screen_height(void)
{
    return video_height();
}

int screen_bottom_y(int fromBottom)
{
    return video_height() - fromBottom;
}

int screen_middle_y(int yAt240)
{
    return yAt240 - (SCREEN_HEIGHT - video_height()) / 2;
}

void video_set_raster_narrow(bool narrow)
{
    if (narrow == rasterNarrow) return;

    // Same reason as video_set_aspect: a frame already handed out finishes at
    // the size it was handed out at.
    rspq_wait();

    rasterNarrow = narrow;
    display_change(resolution_for(currentAspect), DEPTH_16_BPP, SCENE_FB_COUNT,
                   GAMMA_NONE, FILTERS_RESAMPLE);
    viewportHeight = 0;
    video_update();

    debugf("video: raster %lux%lu (%s)\n",
           (unsigned long)display_get_width(), (unsigned long)display_get_height(),
           narrow ? "narrow" : "full");
}

void video_update(void)
{
    const int height = video_height();
    const int width = video_width();
    if (height == viewportHeight && width == viewportWidth) return;
    viewportHeight = height;
    viewportWidth = width;

    // Two separate facts, and keeping them separate is the whole trick: the
    // renderer clips to the framebuffer it has, and projects for the shape the
    // television will show. In 16:9 those are 320x240 and 1.78 at the same
    // time, which is exactly the case a viewport-derived aspect ratio cannot
    // express.
    // The raster and the shape stay separate, which is what lets the narrow
    // mode exist at all: the buffer is 288 wide and the projection is still
    // being built for a 4:3 (or 16:9) television.
    scene_set_viewport_size(width, height);
    scene_set_projection_aspect(aspect_ratio_for(currentAspect));
}
