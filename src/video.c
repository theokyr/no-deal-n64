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

static VideoAspect currentAspect = VideoAspect_4x3;
static int viewportHeight = 0;

static resolution_t resolution_for(VideoAspect aspect)
{
    switch (aspect)
    {
    case VideoAspect_16x9Stretch:
        // No aspect_ratio: the VI scales the framebuffer across the whole 4:3
        // raster, and a television set to 16:9 stretches that into shape. The
        // picture fills a widescreen set with no bars.
        return (resolution_t){.width = SCREEN_WIDTH, .height = VIDEO_HEIGHT_16X9};

    case VideoAspect_16x9Letterbox:
        // The VI is asked for a 16:9 picture area instead, so the bars are in
        // the signal and the geometry is right on any television.
        return (resolution_t){.width = SCREEN_WIDTH, .height = VIDEO_HEIGHT_16X9,
                              .aspect_ratio = 16.0f / 9.0f};

    case VideoAspect_4x3:
    default:
        return (resolution_t){.width = SCREEN_WIDTH, .height = VIDEO_HEIGHT_4X3};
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
    case VideoAspect_16x9Stretch: return "16:9 WIDE";
    case VideoAspect_16x9Letterbox: return "16:9 BOX";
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

void video_update(void)
{
    const int height = video_height();
    if (height == viewportHeight) return;
    viewportHeight = height;

    // t3d derives the projection's aspect ratio from the viewport's size, and
    // the scissor from it too, so this has to happen before a camera is placed
    // rather than at draw time. A 320x180 viewport asks for 16:9 by arithmetic;
    // there is no separate widescreen flag anywhere in the renderer.
    scene_set_viewport_size(SCREEN_WIDTH, height);
}
