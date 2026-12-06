#include <d3d9.h>
#include "SplitGarage.h"

namespace {
bool active;
PadLog logView;
bool logged;
IDirect3DTexture9* pairTexture;
IDirect3DSurface9* pairSurface;
IDirect3DSurface9* resolved;
D3DSURFACE_DESC layout{};

template<class T> void Release(T*& object) {
    if (object) object->Release();
    object = nullptr;
}

void Discard() {
    Release(resolved);
    Release(pairSurface);
    Release(pairTexture);
}

bool Allocate(IDirect3DDevice9* device, const D3DSURFACE_DESC& desc) {
    if (pairSurface && layout.Width == desc.Width && layout.Height == desc.Height &&
        layout.Format == desc.Format && layout.MultiSampleType == desc.MultiSampleType)
        return true;
    Discard();
    layout = desc;
    if (FAILED(device->CreateTexture(desc.Width, desc.Height, 1, D3DUSAGE_RENDERTARGET,
                                      desc.Format, D3DPOOL_DEFAULT, &pairTexture, nullptr)) ||
        FAILED(pairTexture->GetSurfaceLevel(0, &pairSurface))) {
        Discard();
        return false;
    }
    if (desc.MultiSampleType != D3DMULTISAMPLE_NONE &&
        FAILED(device->CreateRenderTarget(desc.Width, desc.Height, desc.Format, D3DMULTISAMPLE_NONE,
                                          0, FALSE, &resolved, nullptr))) {
        Discard();
        return false;
    }
    return true;
}

bool CaptureHalf(IDirect3DDevice9* device, IDirect3DSurface9* scene, int seat) {
    if (resolved) {
        if (FAILED(device->StretchRect(scene, nullptr, resolved, nullptr, D3DTEXF_NONE))) return false;
        scene = resolved;
    }
    const LONG height = static_cast<LONG>(layout.Height);
    RECT area{0, seat ? height / 2 : 0, static_cast<LONG>(layout.Width),
              seat ? height : height / 2};
    HRESULT hr = device->StretchRect(scene, nullptr, pairSurface, &area, D3DTEXF_LINEAR);
    if (FAILED(hr)) hr = device->StretchRect(scene, nullptr, pairSurface, &area, D3DTEXF_NONE);
    return SUCCEEDED(hr);
}

// D3D9 permits resolving from a multisampled target but cannot StretchRect
// back into one. Draw the composed image through its ordinary texture stage.
HRESULT DrawToMultisampledTarget(IDirect3DDevice9* device, IDirect3DSurface9* scene) {
    IDirect3DStateBlock9* state = nullptr;
    IDirect3DSurface9* savedTarget = nullptr;
    HRESULT result = device->CreateStateBlock(D3DSBT_ALL, &state);
    if (FAILED(result)) return result;
    result = E_FAIL;
    if (SUCCEEDED(device->GetRenderTarget(0, &savedTarget)) &&
        SUCCEEDED(device->SetRenderTarget(0, scene))) {
        const float x = layout.Width - 0.5f;
        const float y = layout.Height - 0.5f;
        struct Vertex { float x, y, z, w, u, v; };
        const Vertex corners[] = {{-0.5f,-0.5f,0,1,0,0}, {x,-0.5f,0,1,1,0},
                                  {-0.5f,y,0,1,0,1}, {x,y,0,1,1,1}};
        device->SetVertexShader(nullptr);
        device->SetPixelShader(nullptr);
        device->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
        device->SetTexture(0, pairTexture);
        device->SetRenderState(D3DRS_ZENABLE, FALSE);
        device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        device->SetRenderState(D3DRS_FOGENABLE, FALSE);
        device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        device->SetRenderState(D3DRS_COLORWRITEENABLE, 15);
        device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        device->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
        device->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
        device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        result = device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, corners, sizeof(Vertex));
        device->SetRenderTarget(0, savedTarget);
        state->Apply();
    }
    Release(savedTarget);
    Release(state);
    return result;
}
}

void SetGarageViewLog(PadLog logger) {
    logView = logger;
}

extern "C" void ReportFourViewFrame(int width, int height, const int* cameras) {
    if (logView) logView("Split world: %d quadrants on %dx%d, cameras %08X %08X %08X %08X",
                         cameras[3] ? 4 : 3, width, height, cameras[0], cameras[1], cameras[2], cameras[3]);
}

extern "C" void GarageBeginFrame(void (*prepare)()) {
    active = SplitGarageHasPreviews();
    // Track select removes GarageMain_2P, leaving no world camera. On return
    // 0x408370 sees both newly registered cameras and chooses mode 3. The PC
    // target initializer (0x4084F7) implements only modes 0, 1 and 2. Both
    // garage draws use view 1, including its reflection and shadow targets.
    auto& requestedLayout = *reinterpret_cast<int*>(0x7364A8);
    const int cameraLayout = *reinterpret_cast<const int*>(0x7364A0);
    const bool preparePrimary = active && cameraLayout == 3 && requestedLayout == 0;
    if (preparePrimary) requestedLayout = 1;
    prepare();
    if (preparePrimary) {
        requestedLayout = 0;
        *reinterpret_cast<int*>(0x7364A4) = cameraLayout;
    }
    if (!active) {
        logged = false;
        if (pairTexture) Discard();
    }
}

extern "C" void GarageReleaseTargets() {
    Discard();
    active = false;
}

extern "C" void GarageAdjustLens(const float* view, float* projection) {
    if (!active) return;
    // The half-height image is composed after geometry and effects. Widen
    // the horizontal field of view before the native frustum calculation so
    // the car retains the original proportions at the new aspect ratio.
    if (view == *reinterpret_cast<float**>(0x7404C0) ||
        view == *reinterpret_cast<float**>(0x7405E0))
        projection[0] *= 0.5f;
}

extern "C" void GarageDrawWorld(void (*draw)()) {
    if (!active) {
        draw();
        return;
    }
    auto device = *reinterpret_cast<IDirect3DDevice9**>(0x73636C);
    auto target = *reinterpret_cast<void***>(0x740518);
    auto scene = target ? static_cast<IDirect3DSurface9*>(target[2]) : nullptr;
    D3DSURFACE_DESC desc;
    if (!device || !scene || FAILED(scene->GetDesc(&desc)) ||
        desc.Height < 2 || !Allocate(device, desc)) {
        SplitGarageRenderSeat(-1);
        draw();
        return;
    }
    SplitGarageRenderSeat(0);
    draw();
    const bool top = CaptureHalf(device, scene, 0);
    bool bottom = false;
    HRESULT result = E_FAIL;
    if (top) {
        SplitGarageRenderSeat(1);
        // Reset the depth and redraw the FE underlay exactly where the frame
        // runner does so for the first scene. HUD and controls run afterwards.
        device->SetRenderTarget(0, scene);
        device->SetDepthStencilSurface(static_cast<IDirect3DSurface9*>(target[3]));
        device->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xff000000, 1, 0);
        reinterpret_cast<void (__cdecl*)(int)>(0x409CD0)(1);
        draw();
        bottom = CaptureHalf(device, scene, 1);
        if (bottom) {
            result = resolved ? DrawToMultisampledTarget(device, scene) :
                device->StretchRect(pairSurface, nullptr, scene, nullptr, D3DTEXF_NONE);
        }
    }
    SplitGarageRenderSeat(-1);
    if (!logged && logView) {
        logView("Garage render %ux%u, upper=%d lower=%d composite=%08lX",
                desc.Width, desc.Height, top, bottom, result);
        logged = true;
    }
}
