#ifndef SCENE_H
#define SCENE_H

#include <libdragon.h>
#include <stdbool.h>
#include <t3d/t3d.h>
#include <t3d/t3danim.h>
#include <t3d/t3dmodel.h>
#include <t3d/t3dskeleton.h>

// Tiny3D setup shared by every screen that draws 3D.
//
// Screens do not talk to t3d directly. game_draw() calls scene_frame_begin()
// once per frame, before anything is drawn; a screen's 3D pass then draws its
// models and its 2D pass its HUD. The clear is the frame's rather than a
// screen's precisely so that the HUD can be drawn between the two -- see
// scene_begin_2d_depth.

// Must match the buffer count passed to display_init. Matrices, viewports and
// skeleton poses are allocated per framebuffer so the CPU cannot overwrite
// data the RSP is still reading.
#define SCENE_FB_COUNT 3

void scene_init(void);
void scene_shutdown(void);

// Starts the 3D frame: t3d frame start, viewport attach, colour and depth
// clear, and the default lighting. Call it once per frame, after rdpq_attach
// and before any drawing. This replaces rdpq_attach_clear.
void scene_frame_begin(color_t clearColor);

// What the frame is cleared to. One colour for every screen: the set is behind
// all of them, and where the set does not reach, this is the room's shadow.
#define SCENE_CLEAR_COLOR RGBA32(12, 14, 34, 0xFF)

// Puts rdpq back into the plain 2D state the sprite and text drawing expects.
// Call after the last model and before drawing the HUD.
void scene_begin_2d(void);

// The same 2D state, for a HUD drawn *before* the set instead of after it.
//
// Why a frame would want that is measured rather than theoretical. rdpq_font
// uploads its atlas by replaying a recorded rspq block, and running a block
// switches the RDP's command buffer -- which cannot happen until the RDP has
// consumed the buffer it is on. Called after the set has been queued, that is
// a wait for twelve milliseconds of triangles, and it costs this game 5.2 ms
// of a 20 ms frame with the CPU stalled and the RDP then idle. Called between
// the depth clear (which already fences the RDP) and the first model, it costs
// nothing at all.
//
// Drawing the HUD first means "on top" can no longer be draw order, so it is
// depth instead: every pixel the HUD writes claims the nearest depth there is
// and writes it, and the set that follows fails the depth test against it.
// Glyph pixels that fail the alpha compare are discarded before the depth
// write (RDP_Pipeline: alpha compare is stage 30, depth image write is 35), so
// only the ink claims depth, not the glyph's box.
void scene_begin_2d_depth(void);

// Puts the depth bits back, and nothing else.
//
// rdpq_font resets the whole render mode from inside its atlas block -- every
// font type's setup calls rdpq_set_mode_standard() -- which wipes the depth
// override the early 2D pass depends on. libdragon's own hook for this is the
// `custom` callback on a font style, which apply_style() calls after the mode
// setup and before the first glyph rectangle; game.c registers one on every
// style of every face and it calls this. Touches only the Z bits, so the
// font's combiner, TLUT and alpha compare survive.
void scene_2d_depth_reapply(void);

// Restores the render state the set expects: depth test and write back on,
// depth back to per-pixel. Call after the last HUD primitive.
void scene_end_2d_depth(void);

// The depth test and the depth write, separately, for the one model that wants
// them apart. An eight-triangle shell covering the screen reads and writes two
// bytes of depth per pixel on top of the two it writes of colour, and drawn
// last there is nothing left to read what it writes -- so it tests and does
// not write. See studio_draw_shell.
void scene_set_depth(bool compare, bool write);

// Puts the 2D pass back into the state a sprite or a panel expects, whichever
// order it is running in -- the depth-claiming one or the plain one.
//
// It is not paranoia. `rdpq_font` sets its own combiner from inside its atlas
// block (a monochrome face is drawn as the style's colour multiplied by the
// glyph's alpha), and it does not put the standard one back. A sprite drawn
// after a line of text therefore comes out as a silhouette in whatever colour
// that text was -- the button glyphs arrived flat grey, which is the dim style
// wearing the atlas's shape.
void scene_2d_restore(void);

// Several panels for the price of one render-mode change.
//
// A slab is cheap to fill and not cheap to *set up*: drawn before the set it
// has to be standard mode with a flat combiner (fill mode writes no depth), so
// each one ends by putting the 2D state back with a full rdpq_set_mode_standard
// -- and rdpq's autosync inserts a pipeline sync around a mode change, which
// drains the RDP. Five decorative rectangles on the menu therefore cost five
// drains, which a PAL console measured in milliseconds rather than
// microseconds.
//
// Bracket a group with these and the mode is set once for all of them.
void scene_slab_begin(void);
void scene_slab_at(int x0, int y0, int x1, int y1, color_t color);
void scene_slab_end(void);

// A flat panel behind text, drawn in whichever way the current 2D order needs.
//
// Late, over a finished scene, fill mode is four times faster and depth is
// irrelevant. Early, under the scene, fill mode is useless: it is a different
// cycle type and writes no depth whatever the Z bits say, so the panel would
// be painted straight over by the set. This picks.
void scene_slab(int x0, int y0, int x1, int y1, color_t color);

T3DViewport *scene_viewport(void);

// Tells the renderer how big the framebuffer is, which is what t3d clips to.
void scene_set_viewport_size(int width, int height);

// The aspect ratio the camera projects for, which is a different number from
// the framebuffer's own -- and keeping them apart is the whole of how
// widescreen works on a machine with a 4:3 signal.
//
// The VI always scales the framebuffer into a 4:3 picture. A television set to
// stretch then pulls that picture out to 16:9, so a *pixel* is no longer
// square and the framebuffer's own width over height says nothing about the
// shape of what the viewer sees. Anamorphic widescreen is therefore a
// projection change and not a resolution change: the same 320x240 raster, a
// wider horizontal frustum, and the television undoing the squeeze. It costs
// no fill rate at all, which is the opposite of what it sounds like.
//
// t3d_viewport_set_projection would work this out from the viewport's size,
// which is exactly the assumption that has to be broken here.
void scene_set_projection_aspect(float aspect);

// --- Lighting -------------------------------------------------------------
//
// Two directional lights and an ambient term, because a game show set is the
// most theatrically lit room there is and one fixed key plus a lot of ambient
// is the lighting of a car park. The key is warm and comes from the front; the
// fill is cool, comes from the other side, and exists to keep the shadow side
// of a character from going to a flat block of ambient.
//
// `direction` is the direction the light *travels*, not the direction it comes
// from -- a key from the front left points right, down and away.
//
// The second light is not free: t3d lights per vertex on the RSP, so it is
// paid on every vertex of every model in shot. It is behind PerfPart_Light for
// exactly that reason, and switching that off falls back to the single key.
typedef struct
{
    color_t ambient;
    color_t key;
    float keyDirection[3];
    color_t fill;
    float fillDirection[3];
} SceneLighting;

// Applied by the next scene_frame_begin. A screen sets this once a frame from
// wherever its camera is, in the same place and for the same reason it sets
// the camera: both are properties of the shot rather than of the geometry.
void scene_set_lighting(const SceneLighting *lighting);

// Whether the RDP computes coverage antialiasing.
//
// It is off by default, and that is a measurement rather than a taste. t3d asks
// for AA_STANDARD; antialiasing on *external* edges -- the silhouettes, which
// is the half anybody would notice -- is only prepared by the RDP and has to be
// finished by the VI, and this game asks the VI for FILTERS_RESAMPLE, which does
// not finish it. So the expensive half was being computed and thrown away. On a
// PAL console the wide grid spends 3.9 ms of a 25.9 ms frame on it, which is
// fifteen per cent of the game for antialiasing on internal edges.
void scene_set_antialias(bool on);
bool scene_antialias(void);

// Which of the SCENE_FB_COUNT slots this frame is writing. Only needed by code
// that keeps its own per-framebuffer data.
int scene_frame_index(void);

// One world unit is one int16 step of a model's vertex positions, and
// gltf_to_t3d multiplies Blender units by its --base-scale (64) to produce
// those. So a character exported 1.8 Blender units tall is 115 units tall
// here, and cameras have to be placed at tens or hundreds of units, not at
// single digits. Getting this wrong puts the camera inside the model.
#define SCENE_UNITS_PER_BLENDER_UNIT 64.0f

// Near and far planes for every screen's camera. The near plane has to stay
// well clear of the geometry: a near plane close to zero makes t3d emit
// triangles whose screen coordinates overflow, which wedges the RDP with no
// diagnostic at all (see AGENTS.md). The far plane has to clear the whole
// studio, which is twelve Blender units -- 768 of these -- across.
#define SCENE_NEAR_PLANE 30.0f
// The set is twelve Blender units across, which is 768 of these, and the
// furthest thing any camera looks at is about 530 away. 3000 was generous to
// the point of costing something: the depth buffer is 16 bits and its
// resolution is spent over whatever range this covers, which is what let a
// decal four tenths of a unit off a surface z-fight with it.
#define SCENE_FAR_PLANE 1200.0f

// Points the camera at a target. Angles in the projection are degrees.
void scene_camera_look_at(const fm_vec3_t *eye, const fm_vec3_t *target, float fovDegrees);

// Screen position of a world point, for hanging 2D text and sprites on 3D
// things. Returns false when the point is behind the camera, in which case the
// outputs are untouched.
//
// The guard is the whole reason this exists rather than callers using
// t3d_viewport_calc_viewspace_pos directly: that function divides by w without
// telling the caller its sign, so a point behind the camera comes back as a
// plausible on-screen position, mirrored through the centre. A case number
// would then be drawn over the far side of the set rather than not at all.
// scene_camera_look_at records the eye and forward vector, and this rejects
// anything nearer than the near plane along it.
bool scene_project(const fm_vec3_t *world, float *outX, float *outY);

// --- Models ---------------------------------------------------------------
//
// A model is geometry plus, for a rigged one, a pose. It carries no transform:
// the same model is drawn at many places by pairing it with a SceneInstances
// (26 briefcases are one SceneModel and one 26-entry SceneInstances).
//
// Textures are not mentioned anywhere here. Each material in the .t3dm names
// its own `rom:/<name>.sprite`, and Tiny3D loads and caches it -- so two models
// that share a texture atlas share one copy of it in memory and one upload to
// the RDP.

typedef struct
{
    T3DModel *model;
    // Only meaningful when `skinned`. A rigged model must be drawn through its
    // skeleton even when nothing is animating it, because the rest pose lives
    // in the skeleton rather than in the vertices.
    T3DSkeleton skeleton;
    bool skinned;
} SceneModel;

// Loads a .t3dm, and its skeleton if it has one. Returns false and leaves the
// struct zeroed on failure.
bool scene_model_load(SceneModel *out, const char *modelPath);
void scene_model_free(SceneModel *model);

// --- Instances ------------------------------------------------------------
//
// Tiny3D has no instancing, so drawing one mesh in 26 places means one
// recorded mesh and 26 matrices. This owns the matrices.

typedef struct
{
    // count * SCENE_FB_COUNT matrices, in uncached memory because the RSP
    // DMAs them.
    T3DMat4FP *matrices;
    int count;

    // How many of them to draw, from index 0. Defaults to `count`.
    //
    // This is how a case leaves the grid. Tiny3D draws a contiguous run of
    // matrices, so hiding an arbitrary subset means packing the survivors to
    // the front each frame and shortening the run -- not branching per copy,
    // which would cost the batching that makes 26 cases affordable in the
    // first place.
    int visibleCount;
} SceneInstances;

bool scene_instances_init(SceneInstances *out, int count);
void scene_instances_free(SceneInstances *instances);

// Sets how many instances the next draw covers. Clamped to [0, count].
void scene_instances_set_visible(SceneInstances *instances, int visible);

// Rotation is in radians, XYZ Euler. Position is in scene units.
void scene_instance_set(SceneInstances *instances, int index,
                        const float position[3], const float rotation[3], float scale);

// Draws the model once, at one instance's transform.
void scene_model_draw(SceneModel *model, const SceneInstances *instances, int index);

// Draws the model at every visible instance, setting up its material once
// rather than once per copy. This is the whole reason a 26-case grid is
// affordable: the texture is uploaded to the RDP a single time.
void scene_model_draw_all(SceneModel *model, const SceneInstances *instances);

// As scene_model_draw_all, but calls back between copies so the caller can
// change RDP state per instance. Used for case numbers.
typedef void (*SceneInstanceCallback)(void *userData, int index);
void scene_model_draw_all_custom(SceneModel *model, const SceneInstances *instances,
                                 SceneInstanceCallback callback, void *userData);

// --- Animation ------------------------------------------------------------
//
// Animation is skeletal, and only skeletal: Tiny3D's converter reads glTF
// animation channels that target a bone and silently drops every other kind,
// so an object-level keyframe in Blender produces a model with no animation in
// it at all. Anything that has to move gets an armature, even a telephone.

typedef struct
{
    T3DAnim anim;
    // What is playing, so scene_anim_play can tell "already running" from
    // "switch to a different clip". Points into the model's own string table,
    // so it is not owned and never freed.
    const char *name;
    bool valid;
} SceneAnim;

// Starts a named animation on a model's skeleton. The name is the Blender
// action's name. Returns false if the model has no such animation, which is
// not fatal: the model then simply stays in its rest pose.
bool scene_anim_start(SceneModel *model, SceneAnim *out, const char *name, bool loop);

// Switches a slot to a different animation, or does nothing if that one is
// already playing. This is what lets the host react to the game: the studio
// calls it every frame with whichever pose the beat calls for, and only a
// change costs anything.
bool scene_anim_play(SceneModel *model, SceneAnim *anim, const char *name, bool loop);

void scene_anim_stop(SceneAnim *anim);
void scene_anim_update(SceneAnim *anim, float deltaSeconds);

// Restarts an animation from the beginning, and marks it playing again.
//
// A non-looping clip stops itself at the end, so a one-shot -- a case lid, a
// gesture -- needs this to be able to happen twice.
//
// Note there is deliberately no "seek to a fraction" here, tempting as it is
// for a beat whose length the game already knows. Setting the time only moves
// t3d's clock, and making it evaluate the pose means calling t3d_anim_update,
// which walks the keyframe stream from wherever it was and divides by the gap
// between the two keyframes it lands between. Jumping near the end of a clip
// lands on the final keyframe, where that gap is zero, and the CPU takes a
// floating-point divide-by-zero exception.
void scene_anim_rewind(SceneAnim *anim);

// Recalculates a rigged model's matrices from its current pose. Call once per
// frame after updating every animation attached to it, and before drawing.
void scene_model_pose_update(SceneModel *model);

// One frame at the display's rate, for the animation clock. Timing everywhere
// else in this game is counted in frames (see AGENTS.md), so this keeps
// animation speed consistent with that rather than with wall-clock time.
#define SCENE_FRAME_SECONDS (1.0f / 60.0f)

// --- Texture atlases ------------------------------------------------------
//
// Several models draw the same mesh many times against different parts of one
// texture: 26 case numbers from one atlas, two button labels from one dome.
// The selection is made by moving the RDP tile's origin, which costs a single
// command per copy and no extra texture memory or geometry.
//
// **The origin moves backwards.** The RDP addresses the texture as (S - SL),
// where SL is the tile's origin, so raising SL samples *earlier* in the
// texture, not later. A model whose UVs sit on the first cell can therefore
// only ever reach that cell and the ones before it, which is none -- it just
// samples out of range and draws nothing.
//
// So every atlased model is authored with its UVs on the *last* cell it will
// ever need, the anchor below, and the window slides back from there. Get this
// backwards and the model renders as a blank rectangle with no error anywhere.

// Where each atlased model's UVs are authored. These have to match
// tools/blender_build_assets.py and tools/gen_model_textures.py.
#define SCENE_NUMBER_CELL_WIDTH 12
#define SCENE_NUMBER_CELL_HEIGHT 10
#define SCENE_NUMBER_COLUMNS 5
#define SCENE_NUMBER_ANCHOR_X 48
#define SCENE_NUMBER_ANCHOR_Y 50

// The two buttons: DEAL is the left half of the texture, NO DEAL the right,
// and the dome's UVs are authored on the right half.
#define SCENE_BUTTON_LABEL_WIDTH 32
#define SCENE_BUTTON_ANCHOR_X 32

// The value board's ladder: twenty-three amounts in a two-column grid, with
// the anchor on the spare twenty-fourth cell. It is the cell at the largest
// offset in both axes rather than the last one used, because a window that can
// only move backwards cannot reach the column to the right of its anchor.
#define SCENE_VALUE_CELL_WIDTH 31
#define SCENE_VALUE_CELL_HEIGHT 5
#define SCENE_VALUE_COLUMNS 2
#define SCENE_VALUE_ANCHOR_X 31
#define SCENE_VALUE_ANCHOR_Y 55

// Selects the atlas cell at (cellX, cellY) for a model whose UVs are authored
// at (anchorX, anchorY). Only valid after the model's material has been
// applied, i.e. from inside a scene_model_draw_all_custom callback.
void scene_atlas_window(int anchorX, int anchorY, int cellX, int cellY);

// Selects a case number, 1..26.
void scene_number_window(int number);

// Selects a value-board entry, by its index in the ladder (0 is the junk
// entry, then the money values ascending).
void scene_value_window(int index);

// Tints whatever is drawn next, for materials whose combiner multiplies the
// texture by the primitive colour. Like scene_atlas_window, this is only valid
// between copies inside a scene_model_draw_all_custom callback.
void scene_prim_color(color_t color);

#endif // SCENE_H
