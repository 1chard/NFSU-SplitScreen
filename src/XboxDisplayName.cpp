// Use the same WGI object that supplies this slot's input, including when
// two identical gamepads are connected. The upstream backend owns its refs.
#include "./XboxWgi.cpp"
#include <wrl/client.h>

bool ReadWgiDisplayName(int pad, char* name, size_t capacity) {
    using Microsoft::WRL::ComPtr;
    if (!WgiLive() || pad < 0 || pad >= kPads || !capacity) return false;
    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(apartment) && apartment != RPC_E_CHANGED_MODE) return false;
    bool found = false;
    {
        ComPtr<IGamepad> gp;
        EnterCriticalSection(&g_lock);
        gp = g_slotPad[pad];
        LeaveCriticalSection(&g_lock);
        ComPtr<IGameController> controller;
        ComPtr<IRawGameControllerStatics> factory;
        factory.Attach(Factory<IRawGameControllerStatics>(L"Windows.Gaming.Input.RawGameController"));
        ComPtr<IRawGameController> raw;
        ComPtr<IRawGameController2> info;
        HSTRING display = nullptr;
        if (gp && factory && SUCCEEDED(gp.As(&controller)) &&
            SUCCEEDED(factory->FromGameController(controller.Get(), &raw)) && raw &&
            SUCCEEDED(raw.As(&info)) && SUCCEEDED(info->get_DisplayName(&display)) && display) {
            auto wide = g_stringBuffer(display, nullptr);
            char label[256]{};
            if (wide && *wide && WideCharToMultiByte(CP_ACP, 0, wide, -1, label,
                                                     sizeof(label), nullptr, nullptr) > 0) {
                strncpy_s(name, capacity, label, _TRUNCATE);
                found = true;
            }
        }
        if (display) g_deleteString(display);
    }
    if (SUCCEEDED(apartment)) CoUninitialize();
    return found;
}
