#include "XboxWgi.cpp"
#include <wrl/implements.h>
#include <cstdio>

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "Failed line %d: %s\n", __LINE__, #test); return 1; } } while (0)

namespace WRL = Microsoft::WRL;
using WinRtStub = WRL::RuntimeClassFlags<WRL::WinRt | WRL::InhibitRoOriginateError>;
struct TestPad final : WRL::RuntimeClass<WinRtStub, IGamepad> {
    GamepadVibration motors{};
    int sends = 0;
    bool fail = false;
    bool drop = false;

    HRESULT STDMETHODCALLTYPE put_Vibration(GamepadVibration value) override {
        ++sends;
        if (fail) return E_FAIL;
        if (!drop) motors = value;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_Vibration(GamepadVibration* value) override {
        *value = motors;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentReading(GamepadReading*) override { return S_OK; }
};

int main() {
    auto device = WRL::Make<TestPad>();
    CHECK(device);
    Pad pad{};
    pad.gp = device.Get();
    const float strong[] = {1, 1, 0, 0}, weaker[] = {0.5f, 0, 0, 0}, stop[4]{};
    SendVibration(pad, strong, 100);
    SendVibration(pad, weaker, 110);
    CHECK(device->sends == 1 && device->motors.RightMotor == 1);

    device->fail = true;
    SendVibration(pad, stop, 111);
    CHECK(device->sends == 2 && device->motors.LeftMotor == 1);
    device->fail = false;
    SendVibration(pad, stop, 170);
    CHECK(device->sends == 2);
    device->drop = true;
    SendVibration(pad, stop, 171);
    CHECK(device->sends == 3 && device->motors.LeftMotor == 1);
    device->drop = false;
    SendVibration(pad, stop, 231);
    CHECK(device->sends == 4 && device->motors.LeftMotor == 0 && device->motors.RightMotor == 0);
    SendVibration(pad, stop, 291);
    SendVibration(pad, stop, 351);
    CHECK(device->sends == 5);

    InitializeCriticalSection(&g_lock);
    g_log = [](const char*, ...) {};
    Bind(pad);
    g_pads[0] = pad;
    g_padCount = 1;
    WgiSetVibration(0, 1, 1, 0, 0);
    Apply(400);
    CHECK(device->motors.LeftMotor == 1 && device->motors.RightMotor == 1);
    g_wantUpdatedAt[0] = GetTickCount() - 251;
    Apply(410);
    CHECK(device->motors.LeftMotor == 0 && device->motors.RightMotor == 0);

    WgiSetVibration(0, 1, 1, 0, 0);
    Apply(500);
    CHECK(device->motors.LeftMotor == 1);
    Unbind(g_pads[0]);
    CHECK(device->motors.LeftMotor == 0 && device->motors.RightMotor == 0);
    WgiSetVibration(0, 1, 1, 0, 0);
    Bind(g_pads[0]);
    Apply(550);
    CHECK(device->motors.LeftMotor == 0 && device->motors.RightMotor == 0);
    DeleteCriticalSection(&g_lock);
}
