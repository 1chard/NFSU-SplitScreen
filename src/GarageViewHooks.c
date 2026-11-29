/* The pinned renderer already installs and validates these call sites.
   Rename its function definitions, leaving the function pointers in its hook
   table bound to the small dispatchers below. This keeps one owner per site. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static void draw_world(void);
static void begin_frame(void);
static void release_effects(void);
static float *WINAPI multiply_camera(float *, const float *, float *);
#define draw_world(...) race_draw_world(__VA_ARGS__)
#define begin_frame(...) race_begin_frame(__VA_ARGS__)
#define release_effects(...) race_release_effects(__VA_ARGS__)
#define multiply_camera(...) race_multiply_camera(__VA_ARGS__)
#include "world_views.c"
#undef multiply_camera
#undef release_effects
#undef begin_frame
#undef draw_world

void GarageBeginFrame(void (*prepare)(void));
void GarageDrawWorld(void (*draw)(void));
void GarageReleaseTargets(void);
void GarageAdjustLens(const float *view, float *projection);

static int primary_only;
static BYTE lower_enabled_before_intro;

static void restore_intro_view(void) {
    if (primary_only) {
        *(BYTE *)0x740528 = lower_enabled_before_intro;
        primary_only = 0;
    }
}

static int race_phase(const int *race) {
    // State 1 is a transition. Its destination is already known.
    return !race ? 0 : race[0] == 1 ? race[5] : race[0];
}

static void begin_frame(void) {
    restore_intro_view();  // A lost device can skip the preceding world draw.
    GarageBeginFrame(race_begin_frame);
    if (split) {
        int phase = race_phase(*(const int **)0x7361f0);
        if (phase >= 0 && phase <= 3) {
            // Undo the two temporary targets and the translated P2 director
            // camera before the engine calculates this frame's view matrices.
            restore_views();
            previous_split = 0;
            lower_enabled_before_intro = *(BYTE *)0x740528;
            *(BYTE *)0x740528 = 0;
            primary_only = 1;
        }
    }
}
static void draw_world(void) {
    GarageDrawWorld(race_draw_world);
    restore_intro_view();
}

static int frame_racing_car(const float *view, float *projection) {
    if (!split) return 0;
    const int *race = *(const int **)0x7361f0;
    int phase = race_phase(race);
    if (phase != 4 && phase != 7 && phase != 11) return 0;
    for (int seat = 0; seat < 2; ++seat) {
        const uintptr_t entry = 0x7404c0 + seat * 0x60;
        if (view != *(const float **)entry) continue;
        const uintptr_t player = ((const uintptr_t *)0x7361bc)[seat];
        const uintptr_t mover = player ? *(const uintptr_t *)(player + 0x27c) : 0;
        if (!mover || *(const unsigned *)(mover + 0x40) > 1) break;
        const uintptr_t camera = *(const uintptr_t *)(entry + 0x40);
        const unsigned fov = camera ? *(const unsigned short *)(camera + 0xc4) : 0;
        if (!fov || fov >= 32768) break;
        const int height = seat ? full_height - full_height / 2 : full_height / 2;
        const float scale = (float)full_height / height;
        const float vertical = (4.0f / 3.0f) / tanf(fov * (3.14159265f / 65536.0f));
        // Match the car's full-screen pixel scale in each half. Use the final
        // viewport dimensions even when bloom draws into full-height scratch.
        projection[0] = vertical * full_height / top_target[5];
        projection[5] = -vertical * scale;
        // Zoom around 59% of the seat's height, keeping the rear bumper visible.
        projection[9] += 0.18f * (scale - 1.0f) * projection[11];
        return 1;
    }
    return 0;
}

static float *WINAPI multiply_camera(float *out, const float *view, float *projection) {
    if (frame_racing_car(view, projection))
        return ((MatrixMultiply)0x5ac69c)(out, view, projection);
    GarageAdjustLens(view, projection);
    return race_multiply_camera(out, view, projection);
}
static void release_effects(void) {
    GarageReleaseTargets();
    race_release_effects();
}
