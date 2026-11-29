# 007: Nightfire (original Xbox), statically recompiled

cmake_minimum_required(VERSION 3.25)
project(nightfire LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# the SDK: sdk/ here, two folders up inside the SDK's templates, a checkout beside this repository, else downloaded
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/sdk/cmake/XbeRecomp.cmake)
    set(SDK ${CMAKE_CURRENT_SOURCE_DIR}/sdk)
elseif(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/XbeRecomp.cmake)
    set(SDK ${CMAKE_CURRENT_SOURCE_DIR}/../..)
elseif(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/../XboxXBE-Recomp/cmake/XbeRecomp.cmake)
    set(SDK ${CMAKE_CURRENT_SOURCE_DIR}/../XboxXBE-Recomp)
else()
    include(FetchContent)
    FetchContent_Declare(xbe_sdk GIT_REPOSITORY https://github.com/TGP482/XboxXBE-Recomp.git GIT_TAG main)
    FetchContent_MakeAvailable(xbe_sdk)
    set(SDK ${xbe_sdk_SOURCE_DIR})
endif()
include(${SDK}/cmake/XbeRecomp.cmake)

include(cmake/image_module.cmake)

file(GLOB XBE_HOST_SOURCES CONFIGURE_DEPENDS src/*/*.cpp)
list(FILTER XBE_HOST_SOURCES EXCLUDE REGEX "/src/(game|driving|launcher)/")
# SDL's headers go to the gyro code and the compiler window too (SDL is linked LINK_ONLY)
set_source_files_properties(src/common/gyro.cpp src/app/game_code.cpp
                            PROPERTIES INCLUDE_DIRECTORIES "${sdl3_SOURCE_DIR}/include")
# src/d3d, src/dsound and src/audio replace the SDK's Direct3D, renderers, render thread, DirectSound and audio
# output; src/app and src/kernel its code builder, game check and relaunch, which go through nightfire.exe
list(FILTER XBE_RUNTIME_SOURCES EXCLUDE REGEX "/(xdk/dsound|xdk/d3d8|gpu/d3d12|gpu/d3d11|gpu/vulkan|gpu/vulkan_api|gpu/spirv|gpu/backend_common|gpu/render_thread|audio/xaudio2|app/game_code|app/game_files|kernel/boot)\\.cpp$")
# no Vulkan renderer: its ImGui backend needs the Vulkan headers
list(FILTER XBE_IMGUI_SOURCES EXCLUDE REGEX "imgui_impl_vulkan\\.cpp$")

# partitions as xbe_symbols wrote them into config/game.toml
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS config/game.toml)
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/config/game.toml)
    file(STRINGS config/game.toml GAME_PARTITIONS REGEX "^partitions *=")
    string(REGEX MATCH "[0-9]+" GAME_PARTITIONS "${GAME_PARTITIONS}")
endif()
# no config yet: build.bat writes it with xbe_symbols, the change reconfigures
if(NOT GAME_PARTITIONS)
    set(GAME_PARTITIONS 8)
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS config/driving.toml)
file(STRINGS config/driving.toml DRIVING_PARTITIONS REGEX "^partitions *=")
string(REGEX MATCH "[0-9]+" DRIVING_PARTITIONS "${DRIVING_PARTITIONS}")

# target name = GAME_EXE in build.bat, xbe = GAME_XBE
add_image_module(nightfire default.xbe game.toml ${GAME_PARTITIONS} game)
# the driving missions, a second engine the game launches as its own image
add_image_module(driving Driving.xbe driving.toml ${DRIVING_PARTITIONS} driving)

# nightfire.exe starts either image's runtime
add_executable(launcher WIN32 src/launcher/main.cpp)
set_target_properties(launcher PROPERTIES OUTPUT_NAME nightfire)
target_compile_definitions(launcher PRIVATE UNICODE _UNICODE)
target_link_options(launcher PRIVATE -fuse-ld=lld)
add_dependencies(launcher nightfire driving)

# build_info.h for the version resource, rewritten only when the commit changes
find_package(Git QUIET)
set(BUILD_INFO ${CMAKE_CURRENT_BINARY_DIR}/build_info.h)
add_custom_target(build_info
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -DOUT=${BUILD_INFO} -DGIT=${GIT_EXECUTABLE}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/build_info.cmake
    BYPRODUCTS ${BUILD_INFO}
    VERBATIM)
set_source_files_properties(src/common/version.rc PROPERTIES
    INCLUDE_DIRECTORIES ${CMAKE_CURRENT_BINARY_DIR} OBJECT_DEPENDS ${BUILD_INFO})
target_sources(launcher PRIVATE src/common/version.rc)
add_dependencies(launcher build_info)
