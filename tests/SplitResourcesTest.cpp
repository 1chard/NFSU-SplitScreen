#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

bool BuildSplitResource(HMODULE, int, const std::filesystem::path&, std::vector<BYTE>&);

int wmain(int argc, wchar_t** argv) {
    if (argc != 4) return 2;
    auto module = LoadLibraryExW(argv[1], nullptr, LOAD_LIBRARY_AS_DATAFILE);
    if (!module) return 1;
    int id = 101;
    for (auto name : {L"fx/car.efx", L"fx/world.efx", L"fx/worldbone.efx", L"fx/worldheadlight.efx",
                      L"fx/worldheadlightreflect.efx", L"fx/worldreflect.efx", L"FrontEnd/FrontB.lzc", L"Global/InGameB.lzc"}) {
        std::vector<BYTE> actual;
        if (!BuildSplitResource(module, id++, std::filesystem::path(argv[2])/name, actual)) return 1;
        std::ifstream file(std::filesystem::path(argv[3])/name, std::ios::binary);
        std::vector<BYTE> expected{std::istreambuf_iterator<char>(file), {}};
        if (!file || expected != actual) return 1;
        std::wcout << name << L" OK\n";
    }
    FreeLibrary(module);
}
