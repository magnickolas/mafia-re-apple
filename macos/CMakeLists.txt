set(CMAKE_CXX_STANDARD 17)
set(CMAKE_OBJCXX_STANDARD 17)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
include_directories(compat . ../rw_data ../game ../ls3df ../ijoy)
add_compile_options(-fms-extensions -fno-strict-aliasing
    -Wno-ignored-attributes -Wno-ignored-pragmas -Wno-deprecated-declarations)

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    # macos/ios/deps.sh builds the device's static libraries into this prefix.
    set(MAFIA_IOS_PREFIX "${CMAKE_SOURCE_DIR}/build/ios-deps/prefix" CACHE PATH "iOS libraries")
    if(EXISTS "${MAFIA_IOS_PREFIX}/lib/libc++.a")   # not the Simulator's
        # iOS 12's own has no std::filesystem
        add_compile_options("$<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-nostdinc++>"
            "$<$<COMPILE_LANGUAGE:CXX,OBJCXX>:SHELL:-isystem ${MAFIA_IOS_PREFIX}/include/c++/v1>")
        link_libraries(-nostdlib++ "${MAFIA_IOS_PREFIX}/lib/libc++.a" -lc++abi)
        # SDL and FFmpeg name CoreMedia without using it, and the SDK links a Swift library of iOS 15 in its place
        add_link_options(-Wl,-dead_strip_dylibs)
    elseif(CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS 13)
        message(FATAL_ERROR "Run macos/ios/deps.sh again: the libraries are for iOS 15")
    endif()
endif()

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

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(IOS TRUE)
    list(APPEND CMAKE_FIND_ROOT_PATH "${MAFIA_IOS_PREFIX}")
    list(APPEND CMAKE_PREFIX_PATH "${MAFIA_IOS_PREFIX}")
    set(ENV{PKG_CONFIG_LIBDIR} "${MAFIA_IOS_PREFIX}/lib/pkgconfig")
    set(ENV{PKG_CONFIG_SYSROOT_DIR} "")
else()
    # For an app to share: SDK=macosx macos/ios/deps.sh builds the Mac's libraries for macOS 11 (LGPL FFmpeg with only
    # the movie decoders, OpenAL Soft and FFmpeg as dylibs), and -DMAFIA_DEPS_PREFIX=build/macos-deps/prefix uses
    # them instead of Homebrew's.
    set(MAFIA_DEPS_PREFIX "" CACHE PATH "Mac libraries from deps.sh, instead of Homebrew's")
    if(MAFIA_DEPS_PREFIX)
        list(PREPEND CMAKE_PREFIX_PATH "${MAFIA_DEPS_PREFIX}")
        set(ENV{PKG_CONFIG_LIBDIR} "${MAFIA_DEPS_PREFIX}/lib/pkgconfig")
    endif()
endif()
find_package(SDL3 CONFIG REQUIRED)
add_executable(Mafia main.cpp options.cpp host.cpp sound.cpp)
target_link_libraries(Mafia PRIVATE game ls3df rw_data SDL3::SDL3)
# OpenAL Soft, not Apple's deprecated OpenAL framework: the EAX reverb comes from its EFX extension. Homebrew keeps
# it out of the default prefix.
find_package(Threads REQUIRED)    # the static library's (iOS) link interface names it
find_package(OpenAL CONFIG REQUIRED HINTS /opt/homebrew/opt/openal-soft /usr/local/opt/openal-soft)
target_link_libraries(Mafia PRIVATE OpenAL::OpenAL)

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/fixed.metal" "${CMAKE_CURRENT_SOURCE_DIR}/water.metal"
    "${CMAKE_CURRENT_SOURCE_DIR}/cars.metal" "${CMAKE_CURRENT_SOURCE_DIR}/sun.metal")
file(READ fixed.metal shader)
file(READ water.metal water_shader)
file(READ cars.metal cars_shader)
file(READ sun.metal sun_shader)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/shader.h"
    CONTENT "static const char shaderSource[] = R\"metal(${shader}${water_shader}${cars_shader}${sun_shader})metal\";\n")
set_source_files_properties(metal.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_sources(Mafia PRIVATE metal.mm device.cpp)
if(NOT IOS)
    target_sources(Mafia PRIVATE options_menu.mm)
    target_link_libraries(Mafia PRIVATE "-framework AppKit")
    set_source_files_properties(options_menu.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
endif()
target_link_libraries(Mafia PRIVATE "-framework Metal" "-framework QuartzCore"
    "-framework Foundation" "-framework CoreGraphics" "-framework ImageIO")
find_package(PkgConfig REQUIRED)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET
    libavformat libavcodec libavutil libswscale libswresample vorbisfile)
target_sources(Mafia PRIVATE show.cpp)
set_source_files_properties(show.cpp PROPERTIES COMPILE_DEFINITIONS LS3DF_ENGINE)
if(IOS OR MAFIA_DEPS_PREFIX)
    # Static Vorbis (and on iOS FFmpeg): their private dependencies too.
    target_include_directories(Mafia PRIVATE ${FFMPEG_STATIC_INCLUDE_DIRS})
    target_link_directories(Mafia PRIVATE ${FFMPEG_STATIC_LIBRARY_DIRS})
    target_link_libraries(Mafia PRIVATE ${FFMPEG_STATIC_LIBRARIES})
endif()
if(IOS)
    target_sources(Mafia PRIVATE ios/ios.mm ios/airplay.mm ios/touch.mm ios/haptics.mm ios/midi_mouse/midi_mouse_coremidi.c)
    set_source_files_properties(ios/ios.mm ios/airplay.mm ios/touch.mm ios/haptics.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(Mafia PRIVATE "-framework UIKit" "-framework CoreMIDI" "-framework CoreFoundation"
        "-framework AVFoundation" "-framework CoreText" "-weak_framework CoreHaptics")
elseif(NOT MAFIA_DEPS_PREFIX)
    target_link_libraries(Mafia PRIVATE PkgConfig::FFMPEG)
endif()
target_sources(ls3df PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/water.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/sun.cpp")
target_sources(game PRIVATE collision.cpp cars.cpp diagnostics.cpp pad_controls.cpp vibration.cpp)

if(IOS)
    # Its libraries are static: a search path would only publish the builder's folders
    set_target_properties(Mafia PROPERTIES SKIP_BUILD_RPATH ON)
    # An unsigned .ipa without game data: cmake --build build/ios --target ipa
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_custom_target(ipa
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/ios/make_ipa.py"
            "$<TARGET_FILE:Mafia>" "${CMAKE_BINARY_DIR}/Mafia.ipa"
        DEPENDS Mafia ios/make_ipa.py ios/Info.plist ios/Launch.storyboard ios/icon1024.png ios/Settings.bundle/Root.plist
        COMMENT "Packaging Mafia.ipa")
    return()
endif()

# A Finder app around the same executable: cmake --build build/macos --target app
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/Mafia.app/Contents/MacOS/Mafia"
    COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/make_app.py"
        "$<TARGET_FILE:Mafia>" "${CMAKE_BINARY_DIR}/Mafia.app"
        "--icon=${CMAKE_CURRENT_SOURCE_DIR}/icon-mac1024.png"
        "$<$<BOOL:${MAFIA_DEPS_PREFIX}>:--licenses=${MAFIA_DEPS_PREFIX}/share/licenses>"
    DEPENDS Mafia make_app.py icon-mac1024.png
    COMMENT "Assembling Mafia.app" COMMAND_EXPAND_LISTS)
add_custom_target(app DEPENDS "${CMAKE_BINARY_DIR}/Mafia.app/Contents/MacOS/Mafia")
