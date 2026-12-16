# Android port

A native Android build (arm64, Vulkan 1.1, Android 10+) of the same game: the original code runs on the emulated R3000, the
GPU commands are replayed at 1-4x resolution by a Vulkan renderer, and online play uses the same protocol as the PC build.
It plays against PC players of the same release and room.

The game is **not** included. The app imports your own disc image (or an extracted folder) into its private storage, like the
PC version's setup.

## Where things are

| Path | What |
|---|---|
| `android/` | Gradle project (open this folder in Android Studio) |
| `android/app/src/main/cpp/` | native code: `vk_renderer.cpp` + `vk_replay.cpp` (Vulkan), `game.cpp` (the game loop, the Android `main()`), `touch_controls.cpp`, `jni_bridge.cpp`, `CMakeLists.txt` |
| `android/app/src/main/shaders/` | GLSL 450, compiled to SPIR-V by the Android Gradle plugin (`assets/shaders/*.spv`) |
| `android/app/src/main/java/com/cb2/online/` | Kotlin: home screen, disc import, online lobby, key / game pad / touch forwarding |
| `src/` | the shared game code. Android compiles it as is (see "Changes to the shared code") |

The renderer follows `src/glrender.cpp` (polygon pass, uploads, blend modes) and the display shader of `src/play.cpp`
(nearest / bilinear / sharp bilinear). Only Vulkan 1.1 core, `VK_KHR_swapchain` and `VK_KHR_android_surface` are used: no
dynamic rendering, timeline semaphores or sync2; render passes and fences. The swap chain is made with an identity
pre-transform, three images, FIFO (or MAILBOX / IMMEDIATE with "vsync" off), and is rebuilt on `OUT_OF_DATE`.

## Building

Android Studio (or Gradle 8.7) with the Android SDK 34, NDK and CMake 3.22 from the SDK manager. Open `android/`, build, run.
Shaders are compiled by the plugin; the first sync may ask to install the NDK / CMake.

Lobby services: like the PC build, the app has no lobby address of its own. In **Play online** type the address of your own
rendezvous server (`cb2_server`, built from this repository) and/or lobby directory URL; they are remembered.
Without them only players on the same Wi-Fi find each other. Mobile networks often block direct connections, so for play over
the internet a rendezvous server that relays is the dependable choice.

## Controls

On-screen pad (D-pad, face buttons, L1/L2/R1/R2, Start, Select, MENU; opacity and size in Settings), Bluetooth / USB game pads
(same bindings as the PC build, remappable in the game menu), keyboards. Android's Back button opens the in-game menu. The
menu is the PC build's menu; touch works as the mouse.

## Changes to the shared code

* `net.cpp`: the networking was Winsock only; it now also builds on POSIX sockets (Linux, Android). Windows behaviour is unchanged.
* `directory.cpp`: endpoint parsing on POSIX; `setHttpHook()` lets the host program supply the HTTP client (on Android: Kotlin's
  `HttpURLConnection`, so HTTPS and the system's certificates work).
* `discimport.cpp`: the importer wrote `S1\S000001C.NSF` as a single file name off Windows; it now creates the S0..S3 folders.
* `psx.hpp`, `cdrom.hpp`: two stray carriage returns in comments broke GCC and Clang (MSVC ignored them).
* `ui.hpp` / `ui.cpp`: with `CB2_VULKAN_UI` the menu canvas draws through a sink interface instead of OpenGL (the OpenGL path is untouched).
* `bundle.cpp`: `showError` logs to logcat on Android.

`tests/` has checks that run anywhere with a C++17 compiler: `net_posix_test.cpp` (two sessions meet on loopback),
`import_posix_test.cpp` with `make_test_iso.py` (a synthetic disc image through the real importer).

## Not in the Android build (yet)

60 fps smoothing, native-world mode (both are marked unstable on PC), save-state hotkeys, the updater, crash reporter and
screenshot / recording tools. The experimental "native code" mode needs `tools/recomp.py` run on your own executable, so
Android uses the interpreter.

## Status

Verified in the development sandbox (no Android SDK / NDK, Vulkan headers or shader compiler there):
the shared code, the new POSIX networking, the importer fix and the game loop / JNI / touch code compile with GCC against the
real project headers; the network and importer tests pass.

**Not yet compiled or run on a device:** the Vulkan renderer (`vk_renderer.cpp`, `vk_replay.cpp`), the GLSL shaders, the
Kotlin app and the Gradle / CMake files. They were written carefully against the Vulkan 1.1 core API but expect to fix some
compile errors and then some on-device problems on the first build. Useful places to look first: `adb logcat -s CB2` (the
renderer logs the device, the swap chain and every failure), and the Vulkan validation layers.
