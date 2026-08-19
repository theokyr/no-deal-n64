#ifndef SCENE_H
#define SCENE_H

#include <libdragon.h>
#include <stdbool.h>
#include <t3d/t3d.h>
#include <t3d/t3dmodel.h>

// Tiny3D setup shared by every screen that draws 3D.
//
// Screens do not talk to t3d directly. They call scene_frame_begin() once per
// frame before drawing (which also clears the framebuffer, so the 2D screens
// depend on it too), then draw any models, then let their normal rdpq drawing
// run on top.

// Must match the buffer count passed to display_init. Matrices and viewports
// are allocated per framebuffer so the CPU cannot overwrite data the RSP is
// still reading.
#define SCENE_FB_COUNT 3

void scene_init(void);
void scene_shutdown(void);

// Starts the 3D frame: t3d frame start, viewport attach, colour and depth
// clear, and the default lighting. Call it once per frame, after rdpq_attach
// and before any drawing. This replaces rdpq_attach_clear.
void scene_frame_begin(color_t clearColor);

// Puts rdpq back into the plain 2D state the sprite and text drawing expects.
// Call after the last model and before drawing the HUD.
void scene_begin_2d(void);

T3DViewport *scene_viewport(void);

// One world unit is one int16 step of a model's vertex positions, and
// gltf_to_t3d multiplies Blender units by its --base-scale (64) to produce
// those. So a character exported 1.8 Blender units tall is 115 units tall
// here, and cameras have to be placed at tens or hundreds of units, not at
// single digits. Getting this wrong puts the camera inside the model.
#define SCENE_UNITS_PER_BLENDER_UNIT 64.0f

// Near and far planes for every screen's camera. The near plane has to stay
// well clear of the geometry: a near plane close to zero makes t3d emit
// triangles whose screen coordinates overflow, which wedges the RDP with no
// diagnostic at all (see AGENTS.md).
#define SCENE_NEAR_PLANE 20.0f
#define SCENE_FAR_PLANE 600.0f

// Points the camera at a target. Angles in the projection are degrees.
void scene_camera_look_at(const fm_vec3_t *eye, const fm_vec3_t *target, float fovDegrees);

// --- Models ---------------------------------------------------------------

typedef struct
{
    T3DModel *model;
    sprite_t *texture;
    // One matrix per framebuffer, cycled by scene_frame_begin.
    T3DMat4FP *matrices;
} SceneModel;

// Loads a .t3dm and its texture. `texturePath` may be NULL for an untextured
// model. Returns false and leaves the struct zeroed on failure.
bool scene_model_load(SceneModel *out, const char *modelPath, const char *texturePath);
void scene_model_free(SceneModel *model);

// Draws a model with the given transform. Rotation is in radians, XYZ Euler.
void scene_model_draw(SceneModel *model, const float position[3], const float rotation[3], float scale);

#endif // SCENE_H
