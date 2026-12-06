# Extend the pinned camera implementation while retaining its input settings,
# mouse handling and Widescreen Fix chaining. Keep the two native lookups for
# solo/two-seat mode; P3/P4 live in the enlarged player array.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${src}")
file(READ "${src}" camera_source)
foreach(fragment IN ITEMS "static Orbit orbit[2]" "seat < 2" "((char **)0x7361bc)[seat]")
    string(FIND "${camera_source}" "${fragment}" position)
    if(position LESS 0)
        message(FATAL_ERROR "Unsupported split camera source: missing ${fragment}")
    endif()
endforeach()
string(REPLACE "static Orbit orbit[2]" "static Orbit orbit[4]" camera_source "${camera_source}")
string(REPLACE "seat < 2" "seat < 4" camera_source "${camera_source}")
string(REPLACE "((char **)0x7361bc)[seat]"
    "(seat < 2 ? ((char **)0x7361bc)[seat] : (char *)FourPlayerAt(seat))"
    camera_source "${camera_source}")
set(compile_src "${CMAKE_CURRENT_BINARY_DIR}/split-race/local_camera.c")
file(GENERATE OUTPUT "${compile_src}" CONTENT
    "extern void *FourPlayerAt(int);\n${camera_source}\nvoid FourPlayerCameraStick(int seat, short x, short y) {\n    if (seat == 2 || seat == 3) camera_stick(seat, x, y);\n}\n")
