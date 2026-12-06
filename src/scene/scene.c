#include "scene.h"

#include <malloc.h>
#include <string.h>

#include "../perf.h"

static T3DViewport viewport;
static int frameIndex = 0;
static bool initialised = false;

// The last camera placement, kept for scene_project's behind-the-camera test.
static fm_vec3_t cameraEye = {{0, 0, 0}};
static fm_vec3_t cameraForward = {{0, 0, -1}};

// 4:3 until something says otherwise, and deliberately not derived from the
// viewport's size. See scene_set_projection_aspect.
static float projectionAspect = 4.0f / 3.0f;
static bool antialias = false;

// Whether the 2D pass currently running is the one drawn before the set, and
// therefore has to claim depth. See scene_begin_2d_depth.
static bool twoDepth = false;

// What the set is lit by this frame. The studio rewrites it per camera; this
// is what a screen that never says anything gets, and it is the lighting the
// game had for its whole life before there was a second light: one warm key
// from the front left, and enough ambient that the unlit side of a character
// does not go black on a CRT.
static SceneLighting lighting = {
    .ambient = {118, 116, 132, 0xFF},
    .key = {0xFF, 0xF2, 0xE0, 0xFF},
    .keyDirection = {0.4f, -0.8f, -0.45f},
    .fill = {0, 0, 0, 0xFF},
    .fillDirection = {-0.6f, -0.3f, 0.5f},
};

void scene_set_lighting(const SceneLighting *next)
{
    if (next) lighting = *next;
}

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

void scene_set_viewport_size(int width, int height)
{
    if (width <= 0 || height <= 0) return;
    t3d_viewport_set_area(&viewport, 0, 0, width, height);
}

void scene_set_projection_aspect(float aspect)
{
    if (aspect <= 0.0f) return;
    projectionAspect = aspect;

    // The projection is rebuilt every frame by scene_camera_look_at, but a
    // screen that never places a camera would otherwise keep whatever shape it
    // booted with.
    t3d_viewport_set_perspective(&viewport, T3D_DEG_TO_RAD(60.0f), projectionAspect,
                                 SCENE_NEAR_PLANE, SCENE_FAR_PLANE);
}

void scene_set_antialias(bool on)
{
    antialias = on;
}

bool scene_antialias(void)
{
    return antialias;
}

int scene_frame_index(void)
{
    return frameIndex;
}

// The render state the set is drawn in. t3d_frame_start is a pure rdpq mode
// block -- combiner, blender, TLUT, depth, filter, dither -- and asking for it
// again is the only honest way to undo a 2D pass, because the alternative is a
// hand-written list that drifts from t3d's the first time t3d changes.
//
// It has to be undone rather than assumed: a material only re-applies what its
// own mask covers, and the converter's mask is alpha compare, the sampler and
// ZMODE. A blender left multiplying by a glyph's alpha, or a TLUT left on from
// a monochrome atlas, therefore survives into the set -- which is what the
// first version of the early 2D pass did, and it drew the whole studio dark.
static void apply_3d_render_mode(void)
{
    t3d_frame_start();

    // t3d_frame_start asks the RDP for coverage antialiasing (AA_STANDARD),
    // and this is where that is undone. See scene_set_antialias for why it is
    // off by default; the profiler can force it either way.
    if (!antialias || !perf_part_enabled(PerfPart_Aa)) rdpq_mode_antialias(AA_NONE);

    // The other two per-pixel settings t3d asks for, so the profiler can price
    // them. Both change the picture rather than what is on screen, which is
    // why they are variants rather than parts being removed.
    if (!perf_part_enabled(PerfPart_Filter)) rdpq_mode_filter(FILTER_POINT);
    if (!perf_part_enabled(PerfPart_Dither)) rdpq_mode_dithering(DITHER_NONE_NONE);
}

void scene_set_depth(bool compare, bool write)
{
    rdpq_sync_pipe();
    rdpq_mode_zbuf(compare, write);
}

void scene_frame_begin(color_t clearColor)
{
    // Cycle the per-framebuffer slot before anything writes a matrix.
    frameIndex = (frameIndex + 1) % SCENE_FB_COUNT;

    apply_3d_render_mode();

    t3d_viewport_attach(&viewport);

    if (perf_part_enabled(PerfPart_Clear)) t3d_screen_clear_color(clearColor);
    t3d_screen_clear_depth();

    // The lights are set after the clears rather than before, because
    // t3d_screen_clear_* do not touch them and this keeps the whole of the
    // frame's setup in the order it is read in.
    fm_vec3_t keyDirection = {{lighting.keyDirection[0], lighting.keyDirection[1],
                               lighting.keyDirection[2]}};
    fm_vec3_norm(&keyDirection, &keyDirection);

    t3d_light_set_ambient((const uint8_t *)&lighting.ambient);
    t3d_light_set_directional(0, (const uint8_t *)&lighting.key, &keyDirection);

    // The fill costs a per-vertex lighting pass on the RSP across every model
    // in shot, which is the one thing in this game's presentation that is
    // charged by the vertex rather than by the pixel. The profiler can take it
    // away, and until a console has priced it that is the only honest thing to
    // say about what it costs.
    if (perf_part_enabled(PerfPart_Light))
    {
        fm_vec3_t fillDirection = {{lighting.fillDirection[0], lighting.fillDirection[1],
                                    lighting.fillDirection[2]}};
        fm_vec3_norm(&fillDirection, &fillDirection);
        t3d_light_set_directional(1, (const uint8_t *)&lighting.fill, &fillDirection);
        t3d_light_set_count(2);
    }
    else
    {
        t3d_light_set_count(1);
    }
}

void scene_camera_look_at(const fm_vec3_t *eye, const fm_vec3_t *target, float fovDegrees)
{
    // The aspect ratio is the one the display will present, not the one the
    // framebuffer happens to be -- see scene_set_projection_aspect.
    t3d_viewport_set_perspective(&viewport, T3D_DEG_TO_RAD(fovDegrees), projectionAspect,
                                 SCENE_NEAR_PLANE, SCENE_FAR_PLANE);
    t3d_viewport_look_at(&viewport, eye, target, &(fm_vec3_t){{0, 1, 0}});

    cameraEye = *eye;
    fm_vec3_sub(&cameraForward, target, eye);
    fm_vec3_norm(&cameraForward, &cameraForward);
}

bool scene_project(const fm_vec3_t *world, float *outX, float *outY)
{
    if (!world) return false;

    // Depth along the view direction. t3d_viewport_calc_viewspace_pos divides
    // by w and discards its sign, so a point behind the camera would come back
    // as a mirrored on-screen position rather than as a failure.
    fm_vec3_t toPoint;
    fm_vec3_sub(&toPoint, world, &cameraEye);
    if (fm_vec3_dot(&toPoint, &cameraForward) <= SCENE_NEAR_PLANE) return false;

    fm_vec3_t screen = {{0, 0, 0}};
    t3d_viewport_calc_viewspace_pos(&viewport, &screen, world);

    if (outX) *outX = screen.v[0];
    if (outY) *outY = screen.v[1];
    return true;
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
    twoDepth = false;
    rdpq_set_mode_standard();
    rdpq_mode_zoverride(false, 0.0f, 0);
    rdpq_mode_zbuf(false, false);
    rdpq_mode_alphacompare(1);
}

// The render state a depth-priority 2D pass draws in, without the syncs --
// so that scene_slab can get back to it after a panel without draining the
// pipeline for the second time in three commands.
static void apply_2d_depth_state(void)
{
    rdpq_set_mode_standard();
    // Nearest depth there is, and the same for every pixel: a rectangle has no
    // per-vertex Z to interpolate, so the only depth it can have is this one.
    rdpq_mode_zoverride(true, 0.0f, 0);
    // Write it, but do not test against it. Nothing has been drawn yet, and a
    // HUD element may legitimately overlap another one.
    rdpq_mode_zbuf(false, true);
    rdpq_mode_alphacompare(1);
}

void scene_begin_2d_depth(void)
{
    // Nothing of t3d's is in flight here -- this runs before the first model --
    // but the depth clear is, and it is an RSP DMA rather than an RDP fill.
    rdpq_sync_pipe();
    rdpq_sync_tile();

    twoDepth = true;
    apply_2d_depth_state();
}

void scene_2d_depth_reapply(void)
{
    if (!twoDepth) return;
    rdpq_mode_zoverride(true, 0.0f, 0);
    rdpq_mode_zbuf(false, true);

    // And a cutout, which the outlined face does not otherwise get.
    //
    // An aliased-outline font has no alpha compare: its transparency is the
    // blender multiplying by a combined alpha of zero, which leaves the colour
    // alone and still *writes the pixel* -- and therefore its depth. Drawn
    // after the set that is invisible; drawn before it, every heading punches
    // a rectangle of clear colour out of the scene behind it, which is exactly
    // what the first version of this did. A threshold of one discards only the
    // fully transparent texels, so partially covered edges still blend and the
    // outline is unchanged.
    rdpq_mode_alphacompare(1);
}

void scene_end_2d_depth(void)
{
    rdpq_sync_pipe();
    rdpq_sync_tile();

    twoDepth = false;

    // Everything the 2D pass touched, back to what the set expects. The depth
    // source is not part of that block, so it is undone by hand.
    apply_3d_render_mode();
    rdpq_mode_zoverride(false, 0.0f, 0);
}

void scene_2d_restore(void)
{
    if (twoDepth)
    {
        apply_2d_depth_state();
        return;
    }

    rdpq_set_mode_standard();
    rdpq_mode_zbuf(false, false);
    rdpq_mode_alphacompare(1);
}

void scene_slab_begin(void)
{
    // Standard mode with a flat combiner rather than fill mode. It costs four
    // times the fill -- about 230 us of full-width panel becomes about 900 --
    // and it is the only way a panel drawn before the set survives it, which is
    // worth five milliseconds.
    //
    // Late, over a finished scene, fill mode is right and the colour is part of
    // the mode, so there is nothing to set up until there is a rectangle.
    if (twoDepth) rdpq_mode_combiner(RDPQ_COMBINER_FLAT);
}

void scene_slab_at(int x0, int y0, int x1, int y1, color_t color)
{
    if (twoDepth)
    {
        rdpq_set_prim_color(color);
        rdpq_fill_rectangle(x0, y0, x1, y1);
        return;
    }

    rdpq_set_mode_fill(color);
    rdpq_fill_rectangle(x0, y0, x1, y1);
}

void scene_slab_end(void)
{
    // Back to the state the text drawing expects. The fill mode above is a
    // different cycle type, and leaving it set turns every glyph after it into
    // a solid rectangle; the flat combiner is subtler and turns every glyph
    // into a solid rectangle of the last primitive colour.
    scene_2d_restore();
}

void scene_slab(int x0, int y0, int x1, int y1, color_t color)
{
    scene_slab_begin();
    scene_slab_at(x0, y0, x1, y1, color);
    scene_slab_end();
}

// --- Models ---------------------------------------------------------------

bool scene_model_load(SceneModel *out, const char *modelPath)
{
    if (!out || !modelPath) return false;
    memset(out, 0, sizeof(*out));

    out->model = t3d_model_load(modelPath);
    if (!out->model)
    {
        debugf("scene: failed to load model %s\n", modelPath);
        return false;
    }

    // A model exported from an armature carries a skeleton chunk, and its
    // vertices are stored relative to their bone -- so it has to be drawn
    // through a skeleton instance whether or not anything animates it.
    if (t3d_model_get_skeleton(out->model) != NULL)
    {
        out->skeleton = t3d_skeleton_create_buffered(out->model, SCENE_FB_COUNT);
        out->skinned = true;
        t3d_skeleton_update(&out->skeleton);
    }

    return true;
}

void scene_model_free(SceneModel *model)
{
    if (!model) return;

    // The RSP may still be reading this model's data, so wait before freeing.
    rspq_wait();

    if (model->skinned) t3d_skeleton_destroy(&model->skeleton);
    if (model->model) t3d_model_free(model->model);
    memset(model, 0, sizeof(*model));
}

// --- Instances ------------------------------------------------------------

bool scene_instances_init(SceneInstances *out, int count)
{
    if (!out || count <= 0) return false;
    memset(out, 0, sizeof(*out));

    // Matrices are DMA'd to the RSP, so they live in uncached memory.
    out->matrices = malloc_uncached(sizeof(T3DMat4FP) * count * SCENE_FB_COUNT);
    if (!out->matrices) return false;

    out->count = count;
    out->visibleCount = count;
    return true;
}

void scene_instances_set_visible(SceneInstances *instances, int visible)
{
    if (!instances) return;
    if (visible < 0) visible = 0;
    if (visible > instances->count) visible = instances->count;
    instances->visibleCount = visible;
}

void scene_instances_free(SceneInstances *instances)
{
    if (!instances) return;
    rspq_wait();
    if (instances->matrices) free_uncached(instances->matrices);
    memset(instances, 0, sizeof(*instances));
}

// The matrices for one frame sit together so that a whole grid can be written
// without touching the slots the RSP is still reading for the previous frames.
static T3DMat4FP *instance_matrix(const SceneInstances *instances, int index)
{
    return &instances->matrices[frameIndex * instances->count + index];
}

void scene_instance_set(SceneInstances *instances, int index,
                        const float position[3], const float rotation[3], float scale)
{
    if (!instances || !instances->matrices) return;
    if (index < 0 || index >= instances->count) return;

    t3d_mat4fp_from_srt_euler(instance_matrix(instances, index),
                              (float[3]){scale, scale, scale},
                              (float[3]){rotation[0], rotation[1], rotation[2]},
                              (float[3]){position[0], position[1], position[2]});
}

// Where a skinned model's bone matrices come from. With more than one buffer
// the RSP reads them through a segment register, which t3d_skeleton_use points
// at the current frame's copy.
static const T3DMat4FP *bone_matrices(const SceneModel *model)
{
    if (!model->skinned) return NULL;
    if (model->skeleton.bufferCount == 1) return model->skeleton.boneMatricesFP;
    return (const T3DMat4FP *)t3d_segment_placeholder(T3D_SEGMENT_SKELETON);
}

void scene_model_draw(SceneModel *model, const SceneInstances *instances, int index)
{
    if (!model || !model->model || !instances || !instances->matrices) return;
    if (index < 0 || index >= instances->count) return;

    if (model->skinned) t3d_skeleton_use(&model->skeleton);

    t3d_matrix_push(instance_matrix(instances, index));
    t3d_model_draw_custom(model->model, (T3DModelDrawConf){
        .matrices = bone_matrices(model),
    });
    t3d_matrix_pop(1);
}

void scene_model_draw_all_custom(SceneModel *model, const SceneInstances *instances,
                                 SceneInstanceCallback callback, void *userData)
{
    if (!model || !model->model || !instances || !instances->matrices) return;
    if (instances->visibleCount <= 0) return;

    if (model->skinned) t3d_skeleton_use(&model->skeleton);
    const T3DMat4FP *bones = bone_matrices(model);

    // Walk the model's objects rather than calling t3d_model_draw once per
    // copy. t3d_model_draw sets up the material every time -- including
    // re-uploading the texture to the RDP -- and doing that 26 times a frame is
    // the difference between a grid of cases being cheap and being the most
    // expensive thing on screen.
    T3DModelState state = t3d_model_state_create();
    T3DModelIter iter = t3d_model_iter_create(model->model, T3D_CHUNK_TYPE_OBJECT);

    // One stack slot for the whole batch, reused. Every copy sits at the same
    // level of the matrix stack -- they are siblings, not a hierarchy -- so a
    // push and a pop per copy is a stack operation each way that changes
    // nothing. t3d says as much in its own header: push_pos once, then set,
    // then pop once, is "the most efficient way to set multiple matrices at the
    // same level". Across the grid, its numbers and the value ladder that is
    // seventy-eight push/pop pairs a frame replaced by three.
    t3d_matrix_push_pos(1);
    while (t3d_model_iter_next(&iter))
    {
        t3d_model_draw_material(iter.object->material, &state);

        for (int i = 0; i < instances->visibleCount; ++i)
        {
            if (callback) callback(userData, i);
            t3d_matrix_set(instance_matrix(instances, i), true);
            t3d_model_draw_object(iter.object, bones);
        }
    }
    t3d_matrix_pop(1);
}

void scene_model_draw_all(SceneModel *model, const SceneInstances *instances)
{
    scene_model_draw_all_custom(model, instances, NULL, NULL);
}

// --- Animation ------------------------------------------------------------

bool scene_anim_start(SceneModel *model, SceneAnim *out, const char *name, bool loop)
{
    if (!model || !out || !name) return false;
    memset(out, 0, sizeof(*out));

    if (!model->skinned)
    {
        debugf("scene: %s has no skeleton, cannot play '%s'\n", "model", name);
        return false;
    }
    if (!t3d_model_get_animation(model->model, name))
    {
        debugf("scene: no animation named '%s'\n", name);
        return false;
    }

    out->anim = t3d_anim_create(model->model, name);
    t3d_anim_set_looping(&out->anim, loop);
    t3d_anim_attach(&out->anim, &model->skeleton);
    out->name = name;
    out->valid = true;
    return true;
}

bool scene_anim_play(SceneModel *model, SceneAnim *anim, const char *name, bool loop)
{
    if (!model || !anim || !name) return false;

    // Compared by pointer first because every caller passes a string literal
    // from the same translation unit, which makes the common "nothing changed"
    // case free.
    if (anim->valid && (anim->name == name || strcmp(anim->name, name) == 0)) return true;

    scene_anim_stop(anim);
    return scene_anim_start(model, anim, name, loop);
}

void scene_anim_stop(SceneAnim *anim)
{
    if (!anim || !anim->valid) return;
    rspq_wait();
    t3d_anim_destroy(&anim->anim);
    memset(anim, 0, sizeof(*anim));
}

void scene_anim_update(SceneAnim *anim, float deltaSeconds)
{
    if (!anim || !anim->valid) return;
    t3d_anim_update(&anim->anim, deltaSeconds);
}

void scene_anim_rewind(SceneAnim *anim)
{
    if (!anim || !anim->valid) return;
    t3d_anim_set_time(&anim->anim, 0.0f);
    t3d_anim_set_playing(&anim->anim, true);
}

void scene_model_pose_update(SceneModel *model)
{
    if (!model || !model->skinned) return;
    t3d_skeleton_update(&model->skeleton);
}

// --- Texture atlases ------------------------------------------------------

void scene_atlas_window(int anchorX, int anchorY, int cellX, int cellY)
{
    // The tile origin is subtracted from the incoming texture coordinates, so
    // to reach a cell *earlier* in the atlas than the one the UVs point at, the
    // origin moves forward by the difference. See the note in scene.h.
    int originX = anchorX - cellX;
    int originY = anchorY - cellY;
    if (originX < 0) originX = 0;
    if (originY < 0) originY = 0;

    // The sync is not optional: triangles from the previous copy may still be
    // in flight, and this changes the tile they are reading. The profiler can
    // take it away, which draws the wrong thing -- that is what it is for. It
    // is the only way to find out what fifty-two RDP drains a frame are worth
    // before deciding whether to engineer around them.
    if (perf_part_enabled(PerfPart_TileSync)) rdpq_sync_tile();
    rdpq_set_tile_size(TILE0, originX, originY, 64, 64);
}

void scene_value_window(int index)
{
    if (index < 0) index = 0;
    scene_atlas_window(SCENE_VALUE_ANCHOR_X, SCENE_VALUE_ANCHOR_Y,
                       (index % SCENE_VALUE_COLUMNS) * SCENE_VALUE_CELL_WIDTH,
                       (index / SCENE_VALUE_COLUMNS) * SCENE_VALUE_CELL_HEIGHT);
}

void scene_prim_color(color_t color)
{
    // No sync, unlike scene_atlas_window, and the difference is in the
    // hardware rather than in how careful this is being. The RDP interlocks
    // four attributes on its own -- primitive colour, primitive depth, the
    // scissor and the tile size -- and a primitive colour is one of them
    // (n64brew's RDP_Pipeline, "Synchronization"). libdragon says the same in
    // one line above rdpq_set_prim_color, and Tiny3D sets it per material with
    // no sync at all.
    //
    // This did sync, on the assumption that changing it under triangles in
    // flight was the same hazard as changing a tile. That was wrong, and it is
    // the premise the value ladder's colour grouping was built on -- the
    // grouping is still worth having for the pipeline stalls it does *not*
    // cause, but it was never buying twenty-six pipe syncs.
    rdpq_set_prim_color(color);
}

void scene_number_window(int number)
{
    // The profiler's fourth per-pixel row: every case number is one two-
    // triangle quad and twenty-six of them cost 1.8 ms, which is far more than
    // two thousand pixels. Pinning all twenty-six to the same cell draws the
    // wrong numbers and prices the window change that is the obvious suspect.
    if (!perf_part_enabled(PerfPart_NumWindow)) number = 1;
    if (number < 1) number = 1;
    int index = number - 1;
    scene_atlas_window(SCENE_NUMBER_ANCHOR_X, SCENE_NUMBER_ANCHOR_Y,
                       (index % SCENE_NUMBER_COLUMNS) * SCENE_NUMBER_CELL_WIDTH,
                       (index / SCENE_NUMBER_COLUMNS) * SCENE_NUMBER_CELL_HEIGHT);
}
