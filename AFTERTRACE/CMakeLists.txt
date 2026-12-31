cmake_minimum_required(VERSION 3.24)
project(Aftertrace VERSION 1.0.0 LANGUAGES C CXX)

# Shown in the menu and window title so every player can confirm they run the same build. Players with different
# versions cannot join each other: raise the version whenever the network format changes.
set(AT_VERSION "${PROJECT_VERSION}")
file(WRITE "${CMAKE_BINARY_DIR}/version.txt" "${AT_VERSION}")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static CRT: the packaged game needs no Visual C++ redistributable installer.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# ---------------------------------------------------------------- third-party libraries
# ENet 1.3.18 (MIT) - reliable/unreliable UDP messaging.
file(GLOB ENET_SOURCES CONFIGURE_DEPENDS third_party/enet/*.c)
add_library(enet STATIC ${ENET_SOURCES})
target_include_directories(enet PUBLIC third_party/enet/include)
target_compile_definitions(enet PRIVATE _WINSOCK_DEPRECATED_NO_WARNINGS _CRT_SECURE_NO_WARNINGS)
target_compile_options(enet PRIVATE /W0)
target_link_libraries(enet PUBLIC ws2_32 winmm)

# Dear ImGui 1.93.1 (MIT) - menus, lobby, HUD, debug panels.
add_library(imgui STATIC
    third_party/imgui/imgui.cpp third_party/imgui/imgui_draw.cpp
    third_party/imgui/imgui_tables.cpp third_party/imgui/imgui_widgets.cpp
    third_party/imgui/backends/imgui_impl_win32.cpp third_party/imgui/backends/imgui_impl_dx11.cpp)
target_include_directories(imgui PUBLIC third_party/imgui third_party/imgui/backends)
target_compile_definitions(imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
target_compile_options(imgui PRIVATE /W0)
target_link_libraries(imgui PUBLIC d3d11 d3dcompiler dwmapi)

# ---------------------------------------------------------------- game code
set(AT_DEFINES UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN AT_VERSION_STRING="${AT_VERSION}")
set(AT_OPTIONS /W4 /permissive- /utf-8 /MP /wd4127)  # 4127: "if (kWebVersion && ...)" is meant to be constant

# Simulation library: rules, movement, collision, maps. No graphics, window or network code.
file(GLOB_RECURSE AT_SIM_SOURCES CONFIGURE_DEPENDS
    src/core/*.cpp src/core/*.h src/sim/*.cpp src/sim/*.h)
add_library(AftertraceSim STATIC ${AT_SIM_SOURCES})
target_include_directories(AftertraceSim PUBLIC src)
target_compile_definitions(AftertraceSim PUBLIC ${AT_DEFINES})
target_compile_options(AftertraceSim PUBLIC ${AT_OPTIONS})

# Network library: protocol, host server, client, discovery, prediction.
file(GLOB_RECURSE AT_NET_SOURCES CONFIGURE_DEPENDS src/net/*.cpp src/net/*.h)
add_library(AftertraceNet STATIC ${AT_NET_SOURCES})
target_link_libraries(AftertraceNet PUBLIC AftertraceSim enet iphlpapi)

# Asset library: glTF models, skeletons and animation sampling. No graphics API code.
file(GLOB_RECURSE AT_ASSET_SOURCES CONFIGURE_DEPENDS src/asset/*.cpp src/asset/*.h)
add_library(AftertraceAsset STATIC ${AT_ASSET_SOURCES})
target_link_libraries(AftertraceAsset PUBLIC AftertraceSim)

# The game executable.
file(GLOB_RECURSE AT_GAME_SOURCES CONFIGURE_DEPENDS
    src/main.cpp src/platform/*.cpp src/platform/*.h src/render/*.cpp src/render/*.h
    src/audio/*.cpp src/audio/*.h
    src/game/*.cpp src/game/*.h)
add_executable(Aftertrace WIN32 ${AT_GAME_SOURCES})
target_link_libraries(Aftertrace PRIVATE AftertraceNet AftertraceAsset imgui
    d3d11 dxgi d3dcompiler winmm ole32 windowscodecs shell32 xaudio2)

set_target_properties(Aftertrace PROPERTIES
    OUTPUT_NAME "AFTERTRACE"
    VS_DEBUGGER_WORKING_DIRECTORY "$<TARGET_FILE_DIR:Aftertrace>")

# Game data lives next to the exe, exactly as in the shipped ZIP.
add_custom_command(TARGET Aftertrace POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:Aftertrace>/assets")

# ---------------------------------------------------------------- automated tests
# Run:  ctest -C Release  in build\  (or run the test executables directly).
enable_testing()
add_executable(AftertraceTests tests/sim_tests.cpp)
target_link_libraries(AftertraceTests PRIVATE AftertraceSim)
target_compile_definitions(AftertraceTests PRIVATE AT_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME simulation COMMAND AftertraceTests)

add_executable(AftertraceNetTests tests/net_tests.cpp)
target_link_libraries(AftertraceNetTests PRIVATE AftertraceNet)
target_compile_definitions(AftertraceNetTests PRIVATE AT_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME network COMMAND AftertraceNetTests)

add_executable(AftertraceAssetTests tests/asset_tests.cpp)
target_link_libraries(AftertraceAssetTests PRIVATE AftertraceAsset)
target_compile_definitions(AftertraceAssetTests PRIVATE AT_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME assets COMMAND AftertraceAssetTests)
