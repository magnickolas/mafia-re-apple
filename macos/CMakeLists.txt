# The Windows targets preserve the original compiler and linker layout. Native
# builds share their sources, but have no PE post-link steps or SDK dependencies.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_OBJCXX_STANDARD 17)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
include_directories(compat . ../rw_data ../game ../ls3df ../ijoy)
add_compile_options(-fms-extensions -fno-strict-aliasing
    -Wno-ignored-attributes -Wno-ignored-pragmas -Wno-deprecated-declarations)

add_library(platform STATIC files.cpp)
add_library(rw_data STATIC ../rw_data/rw_data.cpp)
target_link_libraries(rw_data PUBLIC platform)

# Use only the SDK's data contracts, never its x86 import libraries.
set(dx "${CMAKE_SOURCE_DIR}/3rdparty/dx81sdk/include")
if(NOT EXISTS "${dx}/d3d8types.h")
    message(FATAL_ERROR "Run git submodule update --init 3rdparty/dx81sdk")
endif()
foreach(header d3d8types.h d3d8caps.h)
    configure_file("${dx}/${header}" "${header}" COPYONLY)
endforeach()
file(STRINGS "${dx}/dinput.h" scan_codes REGEX "^#define DIK_")
list(JOIN scan_codes "\n" scan_codes)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/scancodes.h" CONTENT "${scan_codes}\n")
include_directories(BEFORE compat . "${CMAKE_CURRENT_BINARY_DIR}")
add_compile_options(-Wno-microsoft-enum-value -Wno-pragma-pack -Wno-c++11-narrowing -ffp-contract=off -ferror-limit=0 -Wno-writable-strings -Wno-address-of-temporary)
add_subdirectory(../ls3df ls3df)
add_subdirectory(../game game)

# A Win32 BITMAP resource is the DIB after the 14-byte bitmap file header.
set(font "${CMAKE_SOURCE_DIR}/ls3df/res/font.bmp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${font}")
file(READ "${font}" dib OFFSET 14 HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," dib "${dib}")
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/font_data.h"
    CONTENT "alignas(4) static const unsigned char font_data[] = {${dib}};\n")

find_package(SDL3 CONFIG REQUIRED)
add_executable(Mafia main.cpp host.cpp sound.cpp)
target_link_libraries(Mafia PRIVATE game ls3df rw_data SDL3::SDL3)

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/fixed.metal")
file(READ fixed.metal shader)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/shader.h"
    CONTENT "static const char shaderSource[] = R\"metal(${shader})metal\";\n")
set_source_files_properties(metal.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_sources(Mafia PRIVATE metal.mm device.cpp)
target_link_libraries(Mafia PRIVATE "-framework Metal" "-framework QuartzCore"
    "-framework Foundation" "-framework CoreGraphics" "-framework ImageIO")
find_package(PkgConfig REQUIRED)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET
    libavformat libavcodec libavutil libswscale libswresample vorbisfile)
target_sources(Mafia PRIVATE show.cpp)
set_source_files_properties(show.cpp PROPERTIES COMPILE_DEFINITIONS LS3DF_ENGINE)
target_link_libraries(Mafia PRIVATE PkgConfig::FFMPEG)
target_sources(game PRIVATE collision.cpp diagnostics.cpp)

# A Finder app around the same executable: cmake --build build/macos --target app
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/Mafia.app/Contents/MacOS/Mafia"
    COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/make_app.py"
        "$<TARGET_FILE:Mafia>" "${CMAKE_BINARY_DIR}/Mafia.app"
    DEPENDS Mafia make_app.py
    COMMENT "Assembling Mafia.app")
add_custom_target(app DEPENDS "${CMAKE_BINARY_DIR}/Mafia.app/Contents/MacOS/Mafia")
