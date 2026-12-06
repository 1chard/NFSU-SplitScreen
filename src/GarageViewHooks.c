/* The pinned renderer already installs and validates these call sites.
   Rename its function definitions, leaving the function pointers in its hook
   table bound to the small dispatchers below. This keeps one owner per site. */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>

static void draw_world(void);
static void begin_frame(void);
static void release_effects(void);
static float *WINAPI multiply_camera(float *, const float *, float *);
static HRESULT WINAPI restore_viewport(IDirect3DDevice9 *, const D3DVIEWPORT9 *);
#define select_half(...) race_select_half(__VA_ARGS__)
#define restore_viewport(...) race_restore_viewport(__VA_ARGS__)
#define draw_world(...) race_draw_world(__VA_ARGS__)
#define begin_frame(...) race_begin_frame(__VA_ARGS__)
#define release_effects(...) race_release_effects(__VA_ARGS__)
#define multiply_camera(...) race_multiply_camera(__VA_ARGS__)
#include "world_views.c"
#undef select_half
#undef restore_viewport
#undef multiply_camera
#undef release_effects
#undef begin_frame
#undef draw_world

void GarageBeginFrame(void (*prepare)(void));
void GarageDrawWorld(void (*draw)(void));
void GarageReleaseTargets(void);
void GarageAdjustLens(const float *view, float *projection);
void ReportFourViewFrame(int width, int height, const int *cameras);

static int primary_only;
static BYTE lower_enabled_before_intro;

// Slots 6 and 7 belong to the native array of sixteen views but have no
// camera or render target in the PC initializer (0x40A7F0). Camera movers
// on those views are updated by the regular per-view loop at 0x48E8C2.
static BYTE extra_cameras[2][0x2d0] __attribute__((aligned(16)));
static int cameras_prepared;
static int quadrant_frame, quadrant_row, full_width;
static unsigned drawn_quadrants;
static int reported_frame;

int FourPlayerView(int seat) {
    static const int ids[] = {1, 2, 6, 7};
    return (unsigned)seat < 4 ? ids[seat] : -1;
}

static int *race_view(int id) {
    return (int *)(0x740460u + (unsigned)id * 0x60u);
}

void ReleaseFourPlayerViews(void);

int PrepareFourPlayerViews(int seats) {
    if (cameras_prepared && cameras_prepared != seats) ReleaseFourPlayerViews();
    if (seats < 3 || seats > 4 || (cameras_prepared && seats != cameras_prepared)) return 0;
    for (int seat = 2; seat < seats; ++seat) {
        int *v = race_view(FourPlayerView(seat));
        int expected = cameras_prepared ? (int)(uintptr_t)extra_cameras[seat-2] : 0;
        if (!v[0] || v[1] != FourPlayerView(seat) || v[16] != expected ||
            v[22] || ((BYTE *)v)[8] ||
            (!cameras_prepared && (v[17] != (int)(uintptr_t)&v[17] || v[18] != v[17]))) return 0;
    }
    if (cameras_prepared) return 1;
    typedef void (__attribute__((thiscall)) *CameraCtor)(void *);
    for (int seat = 2; seat < seats; ++seat) {
        BYTE *camera = extra_cameras[seat-2];
        memset(camera, 0, sizeof extra_cameras[0]);
        ((CameraCtor)0x47cf30)(camera);
        race_view(FourPlayerView(seat))[16] = (int)(uintptr_t)camera;
    }
    cameras_prepared = seats;
    reported_frame = 0;
    return 1;
}

void ReleaseFourPlayerViews(void) {
    if (!cameras_prepared) return;
    // Movers keep pointers to their camera until their destructor has run.
    for (int seat = 2; seat < cameras_prepared; ++seat) {
        int *v = race_view(FourPlayerView(seat));
        if (v[17] != (int)(uintptr_t)&v[17] || v[18] != v[17]) return;
    }
    for (int seat = 2; seat < cameras_prepared; ++seat) {
        int *v = race_view(FourPlayerView(seat));
        if (v[16] == (int)(uintptr_t)extra_cameras[seat-2]) v[16] = 0;
    }
    cameras_prepared = quadrant_frame = 0;
}

static int quadrant_count_ready(void) {
    if (!cameras_prepared) return 0;
    for (int seat = 2; seat < cameras_prepared; ++seat) {
        int *v = race_view(FourPlayerView(seat));
        if (v[16] != (int)(uintptr_t)extra_cameras[seat-2] ||
            v[17] == (int)(uintptr_t)&v[17] || !v[17]) return 0;
    }
    return 1;
}

static D3DVIEWPORT9 quadrant_viewport(const int *target) {
    D3DVIEWPORT9 vp = {target == bottom_target ? full_width / 2 : 0,
                      quadrant_row ? full_height / 2 : 0,
                      target[5], target[6], 0, 1};
    return vp;
}

// Called by the pinned bind_world assembly after it has bound the target.
__attribute__((used)) static void select_half(int *target, int clear) {
    if (!quadrant_frame || (target != top_target && target != bottom_target)) {
        race_select_half(target, clear);
        return;
    }
    IDirect3DDevice9 *device = *(IDirect3DDevice9 **)0x73636c;
    D3DVIEWPORT9 vp = quadrant_viewport(target);
    if (SUCCEEDED(IDirect3DDevice9_SetViewport(device, &vp))) {
        drawn_quadrants |= 1u << (quadrant_row * 2 + (target == bottom_target));
        if (clear)
            IDirect3DDevice9_Clear(device, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER |
                                   D3DCLEAR_STENCIL, 0xff000000, 1, 0);
    }
}

static HRESULT WINAPI restore_viewport(IDirect3DDevice9 *device, const D3DVIEWPORT9 *vp) {
    const int *target = *(int **)0x736458;
    if (quadrant_frame && (target == top_target || target == bottom_target)) {
        D3DVIEWPORT9 quadrant = quadrant_viewport(target);
        quadrant.MinZ = vp->MinZ;
        quadrant.MaxZ = vp->MaxZ;
        return IDirect3DDevice9_SetViewport(device, &quadrant);
    }
    return race_restore_viewport(device, vp);
}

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
    quadrant_frame = 0;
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
        } else if ((phase == 4 || phase == 7 || phase == 11) &&
                   top_target[5] >= 2 && quadrant_count_ready()) {
            full_width = top_target[5];
            top_target[5] = full_width / 2;
            bottom_target[5] = full_width - top_target[5];
            bottom_target[6] = top_target[6];
            quadrant_row = 0;
            drawn_quadrants = 0;
            quadrant_frame = 1;
        }
    }
}
static void draw_world(void) {
    if (quadrant_frame) {
        int *left = race_view(1), *right = race_view(2);
        int left_camera = left[16], right_camera = right[16];
        const int effects = INT_AT(0x736384), streaks = INT_AT(0x700e9c);
        // Full-screen effects have one accumulation surface. Keep the four
        // direct scene rectangles isolated, including in the no-effects mode.
        INT_AT(0x736384) = INT_AT(0x700e9c) = 0;
        frame_presented = full_effects = 0;
        prepare_lights();
        draw_player_worlds();
        quadrant_row = 1;
        top_target[6] = bottom_target[6] = full_height - full_height / 2;
        left[16] = race_view(6)[16];
        BYTE right_enabled = ((BYTE *)right)[8];
        if (cameras_prepared == 4) right[16] = race_view(7)[16];
        else ((BYTE *)right)[8] = 0;
        // 0x40DD00 builds the full view/projection, derived matrices and
        // culling planes used by each native draw. Keep IDs 1/2, which also
        // select the stock world, road, lighting and car paths.
        update_face(left);
        if (cameras_prepared == 4) update_face(right);
        draw_player_worlds();
        if (cameras_prepared == 3) {
            IDirect3DDevice9 *device = *(IDirect3DDevice9 **)0x73636c;
            D3DVIEWPORT9 empty = quadrant_viewport(bottom_target);
            if (SUCCEEDED(IDirect3DDevice9_SetViewport(device, &empty)))
                IDirect3DDevice9_Clear(device, 0, NULL, D3DCLEAR_TARGET, 0xff000000, 1, 0);
        }
        ((BYTE *)right)[8] = right_enabled;
        if (!reported_frame && drawn_quadrants == (1u << cameras_prepared) - 1u) {
            const int cameras[] = {left_camera, right_camera, left[16], cameras_prepared == 4 ? right[16] : 0};
            ReportFourViewFrame(full_width, full_height, cameras);
            reported_frame = 1;
        }
        left[16] = left_camera;
        right[16] = right_camera;
        quadrant_row = 0;
        top_target[6] = bottom_target[6] = full_height / 2;
        update_face(left);
        update_face(right);
        dual_lights = 0;
        INT_AT(0x736384) = effects;
        INT_AT(0x700e9c) = streaks;
        quadrant_frame = 0;
        restore_views();
        IDirect3DDevice9 *device = *(IDirect3DDevice9 **)0x73636c;
        D3DVIEWPORT9 full = {0, 0, full_width, full_height, 0, 1};
        IDirect3DDevice9_SetViewport(device, &full);
    } else {
        GarageDrawWorld(race_draw_world);
    }
    restore_intro_view();
}

static int frame_racing_car(const float *view, float *projection) {
    if (!split || quadrant_frame) return 0;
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
