#include <windows.h>
#include <msdelta.h>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>
#include "XInputDevices.h"

namespace {
using Bytes = std::vector<BYTE>;
bool hudResourcesReady;
DWORD Word(const BYTE* p) { DWORD n; memcpy(&n, p, 4); return n; }

// Decode the outer JDLZ stream. Its contents include individually packed menus.
bool Unpack(const Bytes& in, Bytes& out) {
    if (in.size() < 16 || memcmp(in.data(), "JDLZ\x02\x10", 6)) return false;
    const DWORD size = Word(in.data() + 8);
    if (!size || size > 32 * 1024 * 1024) return false;
    out.reserve(size);
    size_t i = 16;
    unsigned flags = 1, matches = 1;
    while (out.size() < size) {
        if (flags == 1) {
            if (i == in.size()) return false;
            flags = in[i++] | 256;
        }
        if (matches == 1) {
            if (i == in.size()) return false;
            matches = in[i++] | 256;
        }
        if (flags & 1) {
            if (in.size() - i < 2) return false;
            unsigned x = in[i++], y = in[i++];
            unsigned count = (matches & 1) ? ((x & 240) << 4) + y + 3 : (x & 31) + 3;
            unsigned back = (matches & 1) ? (x & 15) + 1 : ((x & 224) << 3) + y + 17;
            if (back > out.size() || count > size - out.size()) return false;
            while (count--) out.push_back(out[out.size() - back]);
            matches >>= 1;
        } else {
            if (i == in.size()) return false;
            out.push_back(in[i++]);
        }
        flags >>= 1;
    }
    return true;
}

Bytes Pack(const BYTE* data, DWORD size) {
    Bytes out(17, 0);
    out.reserve(18 + size + size/8);
    memcpy(out.data(), "JDLZ\x02\x10", 6);
    memcpy(out.data()+8, &size, 4);
    for (DWORD i = 0; i < size; i += 8) {
        out.push_back(0);
        out.insert(out.end(), data+i, data+i+std::min<DWORD>(8, size-i));
    }
    if (!(size % 8)) out.push_back(0);
    DWORD packed = static_cast<DWORD>(out.size());
    memcpy(out.data()+12, &packed, 4);
    return out;
}
}

bool BuildSplitResource(HMODULE module, int id, const std::filesystem::path& path, Bytes& result) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size <= 0 || size > 32*1024*1024) return false;
    Bytes source(static_cast<size_t>(size));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(source.data()), size)) return false;
    const bool packed = path.extension() == L".lzc";
    if (packed) {
        Bytes decoded;
        if (!Unpack(source, decoded)) return false;
        source.swap(decoded);
    }
    auto resource = FindResourceW(module, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    if (!resource) return false;
    DELTA_INPUT patch = {LockResource(LoadResource(module, resource)), SizeofResource(module, resource), FALSE};
    DELTA_INPUT base = {source.data(), source.size(), FALSE};
    DELTA_OUTPUT target{};
    if (!patch.lpcStart || !ApplyDeltaB(0, base, patch, &target)) return false;
    const auto bytes = static_cast<const BYTE*>(target.lpStart);
    struct FreeTarget { void* p; ~FreeTarget() { DeltaFree(p); } } cleanup{target.lpStart};
    if (packed) result = Pack(bytes, static_cast<DWORD>(target.uSize));
    else result.assign(bytes, bytes + target.uSize);
    return true;
}

bool SplitHudResourcesReady() { return hudResourcesReady; }

void RegisterSplitResources(HMODULE module, const std::filesystem::path& root, PadLog log) {
    using Add = bool (WINAPI*)(const wchar_t*, const BYTE*, size_t, int);
    using Remove = void (WINAPI*)(const wchar_t*);
    const auto loader = GetModuleHandleW(L"dinput8.dll");
    auto add = reinterpret_cast<Add>(GetProcAddress(loader, "AddVirtualFileForOverloadW"));
    auto remove = reinterpret_cast<Remove>(GetProcAddress(loader, "RemoveVirtualFileFromOverloadW"));
    if (!add || !remove) { log("Missing in-memory resource API"); return; }
    const wchar_t* names[] = {L"fx/car.efx", L"fx/world.efx", L"fx/worldbone.efx",
        L"fx/worldheadlight.efx", L"fx/worldheadlightreflect.efx", L"fx/worldreflect.efx", L"FrontEnd/FrontB.lzc",
        L"Global/InGameB.lzc"};
    std::filesystem::path paths[std::size(names)];
    size_t registered = 0;
    try {
        for (auto name : names) {
            auto& path = paths[registered];
            path = root / name;
            path.make_preferred();
            Bytes image;
            if (!BuildSplitResource(module, static_cast<int>(101+registered), path, image) ||
                !add(path.c_str(), image.data(), image.size(), 0)) {
                log("Failed to build or register virtual resource: %ls", name);
                break;
            }
            ++registered;
        }
    } catch (const std::exception& ex) { log("Split resources: %s", ex.what()); }
    if (registered == std::size(names)) {
        hudResourcesReady = true;
        log("Split-Screen menu installed in memory");
        return;
    }
    while (registered) remove(paths[--registered].c_str());
}
