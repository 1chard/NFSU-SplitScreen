# The viewport and camera routines use 32-bit GNU assembler. Compile these
# two dependency sources for the Microsoft ABI and link them into our ASI.
find_program(NFSU_ZIG NAMES zig REQUIRED)
get_filename_component(zig_dir "${NFSU_ZIG}" DIRECTORY)
get_filename_component(cl_bin "${CMAKE_C_COMPILER}" DIRECTORY)
get_filename_component(vc_tools "${cl_bin}/../../.." ABSOLUTE)
cmake_host_system_information(RESULT kit_root QUERY WINDOWS_REGISTRY
    "HKLM/SOFTWARE/Microsoft/Windows Kits/Installed Roots" VALUE KitsRoot10 VIEW 64)
file(TO_CMAKE_PATH "${kit_root}" kit_root)
set(sdk_version "${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}")
if(NOT sdk_version)
    set(sdk_version "$ENV{WindowsSDKVersion}")
endif()
set(sdk "${kit_root}/Include/${sdk_version}")
if(NOT EXISTS "${sdk}/shared/d3d9.h" OR NOT EXISTS "${vc_tools}/include/vcruntime.h")
    message(FATAL_ERROR "Use a Win32 Visual Studio generator or the x86 MSVC developer shell with the Windows SDK.")
endif()
foreach(unit IN ITEMS world_views local_camera)
    set(src "${u1split_SOURCE_DIR}/src/${unit}.c")
    set(compile_src "${src}")
    if(unit STREQUAL "world_views")
        set(compile_src "${CMAKE_CURRENT_LIST_DIR}/../src/GarageViewHooks.c")
    elseif(unit STREQUAL "local_camera")
        include("${CMAKE_CURRENT_LIST_DIR}/FourCamera.cmake")
    endif()
    set(obj "${CMAKE_CURRENT_BINARY_DIR}/split-race/${unit}.obj")
    add_custom_command(OUTPUT "${obj}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/split-race"
        COMMAND "${NFSU_ZIG}" clang -target i686-pc-windows-msvc -O2
            -fms-extensions -fms-compatibility -D_MT -D_CRT_SECURE_NO_WARNINGS
            # Clang's vadefs.h must wrap the MSVC header for x86 varargs.
            -resource-dir "${zig_dir}/lib" -isystem "${zig_dir}/lib/include"
            -isystem "${vc_tools}/include"
            -isystem "${sdk}/um" -isystem "${sdk}/ucrt" -isystem "${sdk}/shared"
            -I "${u1split_SOURCE_DIR}/src" -c "${compile_src}" -o "${obj}"
        DEPENDS "${src}" "${compile_src}" "${u1split_SOURCE_DIR}/src/local_camera.h"
        VERBATIM)
    set_source_files_properties("${obj}" PROPERTIES GENERATED TRUE EXTERNAL_OBJECT TRUE)
    target_sources(NFSUSplitScreen PRIVATE "${obj}")
endforeach()
target_sources(NFSUSplitScreen PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../src/SplitRace.cpp")
target_sources(NFSUSplitScreen PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../src/SplitOpponents.cpp")
target_sources(NFSUSplitScreen PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../src/GarageViews.cpp")
