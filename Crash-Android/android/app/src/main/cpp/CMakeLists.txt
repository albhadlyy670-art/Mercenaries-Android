cmake_minimum_required(VERSION 3.22)
project(cb2android CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# the repository root: android/app/src/main/cpp -> five levels up
get_filename_component(CB2_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE)
set(CB2_SRC "${CB2_ROOT}/src")

file(STRINGS "${CB2_ROOT}/VERSION" CB2_VERSION LIMIT_COUNT 1)
string(STRIP "${CB2_VERSION}" CB2_VERSION)

# the emulator core and the parts of the game shell that do not depend on a window system.
# (play.cpp, glrender.cpp, lobby.cpp, setup.cpp, crashreport.cpp, updater.cpp, relaunch.cpp, nativeworld.cpp and interp.cpp are the
# desktop shell: OpenGL / GLFW / Windows. Their Android counterparts are the files below.)
set(CB2_CORE
  nsf nsd bundle net directory multiplayer props propasset entity model scenery scenery_edit
  gool gool_decode gool_asm gool_vm gool_native r3000 gte gpu game_profile disc cdrom spu memcard psx savestate recomp_stub)
set(CB2_SHELL audio config keymap pausemenu discimport roster hud runclock records runtracker ui)
set(CB2_FILES "")
foreach(n ${CB2_CORE} ${CB2_SHELL})
  list(APPEND CB2_FILES "${CB2_SRC}/${n}.cpp")
endforeach()

add_library(cb2android SHARED
  ${CB2_FILES}
  jni_bridge.cpp game.cpp vk_renderer.cpp vk_replay.cpp touch_controls.cpp)

target_include_directories(cb2android PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/shim"   # GLFW key numbers only (no GLFW)
  "${CB2_SRC}" "${CB2_ROOT}/third_party")

target_compile_definitions(cb2android PRIVATE
  CB2_ANDROID=1
  CB2_VULKAN_UI=1                       # cb2ui::Canvas draws through the Vulkan renderer, not OpenGL
  VK_USE_PLATFORM_ANDROID_KHR=1
  "CB2_VERSION=\"${CB2_VERSION}\""
  "CB2_UPDATE_REPO=\"\"")

# An emulator needs optimisation even in a debug build; the last -O flag wins.
target_compile_options(cb2android PRIVATE -O2 -fno-strict-aliasing -Wno-unused-parameter)
set_target_properties(cb2android PROPERTIES CXX_VISIBILITY_PRESET default)

find_library(LOG_LIB log)
find_library(ANDROID_LIB android)
find_library(VULKAN_LIB vulkan)
target_link_libraries(cb2android PRIVATE ${VULKAN_LIB} ${ANDROID_LIB} ${LOG_LIB} dl)
