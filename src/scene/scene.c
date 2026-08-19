#include "scene.h"

#include <malloc.h>
#include <string.h>

static T3DViewport viewport;
static int frameIndex = 0;
static bool initialised = false;

// Lighting is fixed for now: a bright key light plus enough ambient that the
// unlit side of a character does not go black on a CRT.
static const uint8_t colorAmbient[4] = {90, 90, 100, 0xFF};
static const uint8_t colorDirectional[4] = {0xFF, 0xF2, 0xE0, 0xFF};

void scene_init(void)
{
    if (initialised) return;

    t3d_init((T3DInitParams){});
    viewport = t3d_viewport_create_buffered(SCENE_FB_COUNT);

    // A sensible default so a screen that forgets to place the camera still
    // renders something recognisable rather than a blank frame.
    t3d_viewport_set_projection(&viewport, T3D_DEG_TO_RAD(60.0f),
                               SCENE_NEAR_PLANE, SCENE_FAR_PLANE);

    initialised = true;
}

void scene_shutdown(void)
{
    if (!initialised) return;
    t3d_viewport_destroy(&viewport);
    t3d_destroy();
    initialised = false;
}

T3DViewport *scene_viewport(void)
{
    return &viewport;
}

void scene_frame_begin(color_t clearColor)
{
    // Cycle the per-framebuffer slot before anything writes a matrix.
    frameIndex = (frameIndex + 1) % SCENE_FB_COUNT;

    t3d_frame_start();
    t3d_viewport_attach(&viewport);

    t3d_screen_clear_color(clearColor);
    t3d_screen_clear_depth();

    t3d_light_set_ambient(colorAmbient);
    t3d_light_set_count(0);
}

void scene_camera_look_at(const fm_vec3_t *eye, const fm_vec3_t *target, float fovDegrees)
{
    t3d_viewport_set_projection(&viewport, T3D_DEG_TO_RAD(fovDegrees),
                               SCENE_NEAR_PLANE, SCENE_FAR_PLANE);
    t3d_viewport_look_at(&viewport, eye, target, &(fm_vec3_t){{0, 1, 0}});
}

void scene_begin_2d(void)
{
    // t3d hands triangles to the RDP from the RSP, which rdpq's state tracking
    // knows nothing about, so it cannot insert the syncs it normally would.
    // Sync here before changing RDP state for the 2D pass.
    rdpq_sync_pipe();
    rdpq_sync_tile();

    // t3d leaves the RDP configured for 3D (depth test, its own combiner). The
    // sprite and text drawing assumes the plain 2D setup, and in particular
    // must not depth-test against the scene it is drawn over.
    rdpq_set_mode_standard();
    rdpq_mode_zbuf(false, false);
    rdpq_mode_alphacompare(1);
}

// --- Models ---------------------------------------------------------------

bool scene_model_load(SceneModel *out, const char *modelPath, const char *texturePath)
{
    if (!out || !modelPath) return false;
    memset(out, 0, sizeof(*out));

    out->model = t3d_model_load(modelPath);
    if (!out->model)
    {
        debugf("scene: failed to load model %s\n", modelPath);
        return false;
    }

    if (texturePath)
    {
        out->texture = sprite_load(texturePath);
        if (!out->texture)
        {
            debugf("scene: failed to load texture %s\n", texturePath);
            t3d_model_free(out->model);
            memset(out, 0, sizeof(*out));
            return false;
        }
    }

    // Matrices are DMA'd to the RSP, so they live in uncached memory.
    out->matrices = malloc_uncached(sizeof(T3DMat4FP) * SCENE_FB_COUNT);
    if (!out->matrices)
    {
        scene_model_free(out);
        return false;
    }

    return true;
}

void scene_model_free(SceneModel *model)
{
    if (!model) return;

    // The RSP may still be reading this model's data, so wait before freeing.
    rspq_wait();

    if (model->model) t3d_model_free(model->model);
    if (model->texture) sprite_free(model->texture);
    if (model->matrices) free_uncached(model->matrices);
    memset(model, 0, sizeof(*model));
}

void scene_model_draw(SceneModel *model, const float position[3], const float rotation[3], float scale)
{
    if (!model || !model->model || !model->matrices) return;

    t3d_mat4fp_from_srt_euler(&model->matrices[frameIndex],
                              (float[3]){scale, scale, scale},
                              (float[3]){rotation[0], rotation[1], rotation[2]},
                              (float[3]){position[0], position[1], position[2]});

    // Models are converted with --ignore-materials, so the .t3dm carries no
    // material state and we set it up here instead: textured, depth-tested,
    // modulated by the vertex shade the lighting produces.
    rdpq_set_mode_standard();
    rdpq_mode_zbuf(true, true);
    rdpq_mode_persp(true);

    if (model->texture)
    {
        rdpq_mode_combiner(RDPQ_COMBINER_TEX_SHADE);
        rdpq_mode_filter(FILTER_POINT);
        rdpq_sprite_upload(TILE0, model->texture, NULL);
    }
    else
    {
        rdpq_mode_combiner(RDPQ_COMBINER_SHADE);
    }

    // Models are converted with --ignore-materials, which writes a zeroed
    // material, and t3d_model_draw_material() skips its entire body when
    // colorCombiner is 0 -- including the t3d_state_set_drawflags() call that
    // tells the RSP which vertex attributes to emit. Nothing else sets them, so
    // without this the RSP produces triangles the RDP mode does not expect and
    // the RDP wedges silently, drawing nothing for the rest of the run.
    // Tiny3D's own material-less examples set the flags by hand the same way.
    t3d_state_set_drawflags(T3D_FLAG_DEPTH | T3D_FLAG_SHADED | T3D_FLAG_CULL_BACK
                            | (model->texture ? T3D_FLAG_TEXTURED : 0));

    t3d_matrix_push(&model->matrices[frameIndex]);
    t3d_model_draw(model->model);
    t3d_matrix_pop(1);
}
