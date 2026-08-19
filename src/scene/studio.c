#include "studio.h"

#include <math.h>
#include <string.h>

// Positions in this file are written in metres, the same units the .blend
// files are authored in, and converted once on the way into a matrix. Writing
// them in scene units instead would mean every coordinate in the set being a
// multiple of 64 that has to be divided back out to be understood.
#define M(value) ((value) * SCENE_UNITS_PER_BLENDER_UNIT)

#define DEGREES(value) ((value) * (float)M_PI / 180.0f)

// Blender is Z-up and the exporter converts to Y-up, so a Blender +Y (further
// into the set) becomes a scene -Z. Everything below is already in scene axes:
// +X right, +Y up, +Z towards the viewer. The back wall is at z = -5.
#define STUDIO_BACK_Z (-5.0f)

// The table top, so the props standing on it do not have to repeat the number.
#define TABLE_TOP_Y 0.795f

typedef struct
{
    StudioModelId model;
    float position[3];        // metres, scene axes
    float rotationDegrees[3]; // XYZ Euler
    float scale;
} StudioPlacement;

// One row per copy of a model that appears on the set. A model with no row
// here is loaded but never drawn, which is how a work-in-progress asset stays
// out of the frame without being deleted.
static const StudioPlacement placements[] = {
    {StudioModel_Studio, {0.0f, 0.0f, 0.0f}, {0, 0, 0}, 1.0f},

    // Value boards flank the case grid, angled in towards the camera.
    {StudioModel_ValueBoard, {-3.7f, 0.4f, -3.1f}, {0, 22, 0}, 1.0f},
    {StudioModel_ValueBoard, {3.7f, 0.4f, -3.1f}, {0, -22, 0}, 1.0f},

    // The offer table, stage right and pushed back, with everything that
    // lives on it. Its position is chosen against the 2D menu, which occupies
    // the left third of the screen: the set is dressed so that what is worth
    // looking at lands in the part of the frame the text leaves alone.
    {StudioModel_Table, {2.9f, 0.0f, -0.9f}, {0, -22, 0}, 1.0f},
    {StudioModel_Phone, {2.60f, TABLE_TOP_Y, -0.68f}, {0, -22, 0}, 1.0f},
    {StudioModel_Button, {3.12f, TABLE_TOP_Y, -0.54f}, {0, -22, 0}, 1.0f},
    {StudioModel_Button, {3.42f, TABLE_TOP_Y, -0.66f}, {0, -22, 0}, 1.0f},
    {StudioModel_CaseOpen, {2.30f, TABLE_TOP_Y, -1.12f}, {0, -14, 0}, 1.0f},

    // Prizes and joke prizes, dressed on and beside the table.
    {StudioModel_CashSmall, {2.92f, TABLE_TOP_Y, -1.04f}, {0, -30, 0}, 1.0f},
    {StudioModel_CashMedium, {3.35f, TABLE_TOP_Y, -0.98f}, {0, -18, 0}, 1.0f},
    {StudioModel_CashLarge, {4.15f, 0.0f, -0.35f}, {0, -12, 0}, 1.0f},
    {StudioModel_TrashSpoon, {2.18f, TABLE_TOP_Y, -0.40f}, {0, 0, 0}, 1.0f},
    {StudioModel_TrashPencil, {2.38f, TABLE_TOP_Y, -0.34f}, {0, 0, 0}, 1.0f},
    {StudioModel_TrashDuck, {2.82f, TABLE_TOP_Y, -0.30f}, {0, 0, 0}, 1.0f},
    {StudioModel_TrashApple, {3.12f, TABLE_TOP_Y, -0.26f}, {0, 0, 0}, 1.0f},
    {StudioModel_TrashBanana, {3.42f, TABLE_TOP_Y, -0.30f}, {0, 0, 0}, 1.0f},

    // The host, front and centre-right, turned back into the set. He is the
    // most expensive character on screen, so he is also the one placed where
    // he can actually be seen.
    {StudioModel_Host, {1.15f, 0.0f, 1.35f}, {0, -34, 0}, 1.0f},

    // Two show models beside the grid. One mesh, one texture, two matrices.
    {StudioModel_ShowModel, {-4.0f, 0.0f, -2.1f}, {0, 28, 0}, 1.0f},
    {StudioModel_ShowModel, {4.0f, 0.0f, -2.1f}, {0, -28, 0}, 1.0f},

    // The banker's window, cut into the left wall: the office backdrop sits
    // just inside the wall and the silhouette just in front of it, so the
    // cutaway later is a camera move rather than a scene change.
    {StudioModel_BankerOffice, {-5.90f, 0.35f, -1.6f}, {0, 90, 0}, 0.62f},
    {StudioModel_Banker, {-5.55f, 0.55f, -1.6f}, {0, 90, 0}, 0.72f},
};

#define PLACEMENT_COUNT ((int)(sizeof(placements) / sizeof(placements[0])))

// Where the 26 cases go: four rows of 7, 7, 7 and 5, centred and rising.
#define CASE_COLUMNS 7
#define CASE_SPACING_X 0.60f
#define CASE_SPACING_Y 0.46f
#define CASE_BASE_Y 0.62f
#define CASE_Z (-3.0f)

static const int caseRowLengths[] = {7, 7, 7, 5};

static void case_position(int index, float outPosition[3])
{
    int row = 0;
    int column = index;
    while (column >= caseRowLengths[row])
    {
        column -= caseRowLengths[row];
        ++row;
    }

    float rowWidth = (caseRowLengths[row] - 1) * CASE_SPACING_X;
    outPosition[0] = column * CASE_SPACING_X - rowWidth * 0.5f;
    outPosition[1] = CASE_BASE_Y + row * CASE_SPACING_Y;
    outPosition[2] = CASE_Z;
}

// The number decal stands on the case's front face, in its upper half. The
// case is 0.11 thick and 0.34 tall (tools/blender_build_assets.py), so half
// the thickness plus a hair clears the surface without z-fighting.
#define CASE_NUMBER_OFFSET_Y 0.20f
#define CASE_NUMBER_OFFSET_Z 0.062f

static const char *const modelPaths[StudioModel_Count] = {
    [StudioModel_Studio] = "rom:/studio.t3dm",
    [StudioModel_ValueBoard] = "rom:/valueboard.t3dm",
    [StudioModel_CaseClosed] = "rom:/case_closed.t3dm",
    [StudioModel_CaseOpen] = "rom:/case_open.t3dm",
    [StudioModel_CaseNumber] = "rom:/casenumber.t3dm",
    [StudioModel_Table] = "rom:/table.t3dm",
    [StudioModel_Phone] = "rom:/phone.t3dm",
    [StudioModel_Button] = "rom:/button.t3dm",
    [StudioModel_Host] = "rom:/host.t3dm",
    [StudioModel_ShowModel] = "rom:/showmodel.t3dm",
    [StudioModel_Banker] = "rom:/banker.t3dm",
    [StudioModel_BankerOffice] = "rom:/bankeroffice.t3dm",
    [StudioModel_CashSmall] = "rom:/cash_s.t3dm",
    [StudioModel_CashMedium] = "rom:/cash_m.t3dm",
    [StudioModel_CashLarge] = "rom:/cash_l.t3dm",
    [StudioModel_TrashDuck] = "rom:/trash_duck.t3dm",
    [StudioModel_TrashApple] = "rom:/trash_apple.t3dm",
    [StudioModel_TrashBanana] = "rom:/trash_banana.t3dm",
    [StudioModel_TrashSpoon] = "rom:/trash_spoon.t3dm",
    [StudioModel_TrashPencil] = "rom:/trash_pencil.t3dm",
};

// --- Placement ------------------------------------------------------------

static void set_instance(Studio *pStudio, StudioModelId model, int index,
                         const float positionMetres[3],
                         const float rotationDegrees[3], float scale)
{
    const float position[3] = {
        M(positionMetres[0]), M(positionMetres[1]), M(positionMetres[2])};
    const float rotation[3] = {
        DEGREES(rotationDegrees[0]), DEGREES(rotationDegrees[1]),
        DEGREES(rotationDegrees[2])};
    scene_instance_set(&pStudio->placements[model], index, position, rotation, scale);
}

// Matrices are per framebuffer, so every placement has to be rewritten each
// frame into the slot that frame owns. The set is static, so this is a memcpy's
// worth of work rather than a simulation.
static void studio_place_everything(Studio *pStudio)
{
    int used[StudioModel_Count] = {0};

    for (int i = 0; i < PLACEMENT_COUNT; ++i)
    {
        const StudioPlacement *placement = &placements[i];
        set_instance(pStudio, placement->model, used[placement->model]++,
                     placement->position, placement->rotationDegrees,
                     placement->scale);
    }

    for (int i = 0; i < STUDIO_CASE_COUNT; ++i)
    {
        float position[3];
        case_position(i, position);
        set_instance(pStudio, StudioModel_CaseClosed, i, position,
                     (float[3]){0, 0, 0}, 1.0f);

        position[1] += CASE_NUMBER_OFFSET_Y;
        position[2] += CASE_NUMBER_OFFSET_Z;
        set_instance(pStudio, StudioModel_CaseNumber, i, position,
                     (float[3]){0, 0, 0}, 1.0f);
    }
}

// --- Lifetime -------------------------------------------------------------

static int placement_count_for(StudioModelId model)
{
    if (model == StudioModel_CaseClosed || model == StudioModel_CaseNumber)
    {
        return STUDIO_CASE_COUNT;
    }

    int count = 0;
    for (int i = 0; i < PLACEMENT_COUNT; ++i)
    {
        if (placements[i].model == model) ++count;
    }
    return count;
}

bool studio_init(Studio *pStudio)
{
    if (!pStudio) return false;
    memset(pStudio, 0, sizeof(*pStudio));

    int loaded = 0;
    for (int i = 0; i < StudioModel_Count; ++i)
    {
        int count = placement_count_for((StudioModelId)i);
        if (count == 0) continue;

        if (!scene_model_load(&pStudio->models[i], modelPaths[i]))
        {
            // Deliberately not fatal. An artist mid-way through replacing an
            // asset gets a set with a hole in it rather than a black screen.
            debugf("studio: missing %s\n", modelPaths[i]);
            continue;
        }
        if (!scene_instances_init(&pStudio->placements[i], count))
        {
            debugf("studio: out of memory placing %s\n", modelPaths[i]);
            scene_model_free(&pStudio->models[i]);
            continue;
        }
        // Worth the ROM space: when an asset silently fails to appear, this
        // line is the difference between "which of twenty models is it" and a
        // one-frame answer. Captured by tools/emu/n64emu.py as rom.log.
        debugf("studio: %-24s x%-3d %s %lu anim(s)\n", modelPaths[i], count,
               pStudio->models[i].skinned ? "rigged " : "static ",
               t3d_model_get_animation_count(pStudio->models[i].model));
        ++loaded;
    }

    if (loaded == 0)
    {
        debugf("studio: nothing loaded\n");
        return false;
    }

    scene_anim_start(&pStudio->models[StudioModel_Host],
                     &pStudio->hostIdle, "Idle", true);
    scene_anim_start(&pStudio->models[StudioModel_ShowModel],
                     &pStudio->showModelIdle, "Idle", true);
    scene_anim_start(&pStudio->models[StudioModel_Phone],
                     &pStudio->phoneRing, "Ring", true);
    scene_anim_start(&pStudio->models[StudioModel_Button],
                     &pStudio->buttonPress, "Press", true);
    scene_anim_start(&pStudio->models[StudioModel_Banker],
                     &pStudio->bankerIdle, "Idle", true);

    pStudio->ready = true;
    return true;
}

void studio_free(Studio *pStudio)
{
    if (!pStudio) return;

    scene_anim_stop(&pStudio->hostIdle);
    scene_anim_stop(&pStudio->showModelIdle);
    scene_anim_stop(&pStudio->phoneRing);
    scene_anim_stop(&pStudio->buttonPress);
    scene_anim_stop(&pStudio->bankerIdle);

    for (int i = 0; i < StudioModel_Count; ++i)
    {
        scene_instances_free(&pStudio->placements[i]);
        scene_model_free(&pStudio->models[i]);
    }
    pStudio->ready = false;
}

// --- Update ---------------------------------------------------------------

void studio_update(Studio *pStudio)
{
    if (!pStudio || !pStudio->ready) return;

    pStudio->orbit += 0.004f;
    if (pStudio->orbit > 2.0f * (float)M_PI) pStudio->orbit -= 2.0f * (float)M_PI;

    scene_anim_update(&pStudio->hostIdle, SCENE_FRAME_SECONDS);
    scene_anim_update(&pStudio->showModelIdle, SCENE_FRAME_SECONDS);
    scene_anim_update(&pStudio->phoneRing, SCENE_FRAME_SECONDS);
    scene_anim_update(&pStudio->buttonPress, SCENE_FRAME_SECONDS);
    scene_anim_update(&pStudio->bankerIdle, SCENE_FRAME_SECONDS);

    // One pose recalculation per rigged model, after every animation that
    // touches it has run.
    scene_model_pose_update(&pStudio->models[StudioModel_Host]);
    scene_model_pose_update(&pStudio->models[StudioModel_ShowModel]);
    scene_model_pose_update(&pStudio->models[StudioModel_Phone]);
    scene_model_pose_update(&pStudio->models[StudioModel_Button]);
    scene_model_pose_update(&pStudio->models[StudioModel_Banker]);
}

// --- Camera ---------------------------------------------------------------

// C6 MENU_ORBIT: a slow arc across the front of the set. It never swings round
// the back, because the set has three walls and no fourth one.
#define MENU_ORBIT_RADIUS 7.4f
#define MENU_ORBIT_SWEEP_DEGREES 20.0f
#define MENU_ORBIT_HEIGHT 2.5f

void studio_camera_menu(const Studio *pStudio)
{
    float angle = DEGREES(MENU_ORBIT_SWEEP_DEGREES) * sinf(pStudio ? pStudio->orbit : 0.0f);

    const float targetX = 0.0f;
    const float targetY = 1.15f;
    const float targetZ = -1.6f;

    fm_vec3_t eye = {{
        M(targetX + sinf(angle) * MENU_ORBIT_RADIUS),
        M(MENU_ORBIT_HEIGHT),
        M(targetZ + cosf(angle) * MENU_ORBIT_RADIUS),
    }};
    fm_vec3_t target = {{M(targetX), M(targetY), M(targetZ)}};

    scene_camera_look_at(&eye, &target, 60.0f);
}

// --- Draw -----------------------------------------------------------------

// Called between copies of the case-number quad. Every case shares one atlas
// and one two-triangle mesh; this is what makes each copy show a different
// number. Cases are numbered from one, in grid order.
static void select_case_number(void *userData, int index)
{
    (void)userData;
    scene_number_window(index + 1);
}

// The two buttons share one dome and one texture: DEAL is the left half of it,
// NO DEAL the right. Instance 0 is the deal button.
static void select_button_label(void *userData, int index)
{
    (void)userData;
    scene_atlas_window(SCENE_BUTTON_ANCHOR_X, 0,
                       index * SCENE_BUTTON_LABEL_WIDTH, 0);
}

static void draw_model(Studio *pStudio, StudioModelId model)
{
    scene_model_draw_all(&pStudio->models[model], &pStudio->placements[model]);
}

void studio_draw(Studio *pStudio)
{
    if (!pStudio || !pStudio->ready) return;

    studio_place_everything(pStudio);

    // Set and dressing first, then the props, then the people. Order is not
    // load-bearing -- everything is depth-tested and nothing is blended -- but
    // it keeps material changes grouped.
    draw_model(pStudio, StudioModel_Studio);
    draw_model(pStudio, StudioModel_ValueBoard);
    draw_model(pStudio, StudioModel_BankerOffice);

    draw_model(pStudio, StudioModel_CaseClosed);
    scene_model_draw_all_custom(&pStudio->models[StudioModel_CaseNumber],
                                &pStudio->placements[StudioModel_CaseNumber],
                                select_case_number, NULL);

    draw_model(pStudio, StudioModel_Table);
    draw_model(pStudio, StudioModel_CaseOpen);
    draw_model(pStudio, StudioModel_Phone);
    scene_model_draw_all_custom(&pStudio->models[StudioModel_Button],
                                &pStudio->placements[StudioModel_Button],
                                select_button_label, NULL);

    draw_model(pStudio, StudioModel_CashSmall);
    draw_model(pStudio, StudioModel_CashMedium);
    draw_model(pStudio, StudioModel_CashLarge);
    draw_model(pStudio, StudioModel_TrashSpoon);
    draw_model(pStudio, StudioModel_TrashPencil);
    draw_model(pStudio, StudioModel_TrashDuck);
    draw_model(pStudio, StudioModel_TrashApple);
    draw_model(pStudio, StudioModel_TrashBanana);

    draw_model(pStudio, StudioModel_Host);
    draw_model(pStudio, StudioModel_ShowModel);
    draw_model(pStudio, StudioModel_Banker);
}
