cmake_minimum_required(VERSION 3.24)

project(xso-notify VERSION 0.2.0 LANGUAGES CXX RC)

if(NOT WIN32)
    message(FATAL_ERROR "xso-notify targets Windows only.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

# 1. nlohmann/json
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.12.0
    GIT_SHALLOW TRUE
)
set(JSON_BuildTests OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(nlohmann_json)

# 2. Dear ImGui (built directly as a static target with DX11 backend)
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.93.1
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR cmake_unused_subdir
)
FetchContent_MakeAvailable(imgui)

add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
)
target_include_directories(imgui PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)
target_compile_definitions(imgui PUBLIC UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
    target_compile_options(imgui PRIVATE /utf-8 /O2)
endif()

# 3. OpenVR SDK (headers + prebuilt win64/win32 import library & DLL)
FetchContent_Declare(
    openvr
    GIT_REPOSITORY https://github.com/ValveSoftware/openvr.git
    GIT_TAG v2.18.4
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR cmake_unused_subdir
)
FetchContent_MakeAvailable(openvr)

if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(OPENVR_ARCH "win64")
else()
    set(OPENVR_ARCH "win32")
endif()

add_library(openvr_api SHARED IMPORTED)
set_target_properties(openvr_api PROPERTIES
    IMPORTED_IMPLIB "${openvr_SOURCE_DIR}/lib/${OPENVR_ARCH}/openvr_api.lib"
    IMPORTED_LOCATION "${openvr_SOURCE_DIR}/bin/${OPENVR_ARCH}/openvr_api.dll"
    INTERFACE_INCLUDE_DIRECTORIES "${openvr_SOURCE_DIR}/headers"
)

add_executable(xso-notify WIN32
    src/main.cpp
    src/services/SettingsManager.cpp
    src/services/XSOverlayService.cpp
    src/services/NotificationListenerService.cpp
    src/services/SteamVRManager.cpp
    src/ui/SteamVRDashboardUI.cpp
    src/ui/TrayIcon.cpp
    resources/xso-notify.rc
    resources/app.manifest
)

target_include_directories(xso-notify PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/resources
)

target_compile_definitions(xso-notify PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    XSONOTIFY_VERSION="${PROJECT_VERSION}"
)

if(MSVC)
    target_compile_options(xso-notify PRIVATE
        /utf-8
        /W4
        /EHsc
        /permissive-
        /Zc:__cplusplus
        /bigobj
    )
endif()

target_link_libraries(xso-notify PRIVATE
    nlohmann_json::nlohmann_json
    imgui
    openvr_api
    d3d11
    dxgi
    windowscodecs
    ws2_32
    wevtapi
    windowsapp
    shell32
    user32
    ole32
)

# Copy openvr_api.dll and assets next to the built executable
add_custom_command(TARGET xso-notify POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${openvr_SOURCE_DIR}/bin/${OPENVR_ARCH}/openvr_api.dll"
        "$<TARGET_FILE_DIR:xso-notify>/openvr_api.dll"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets"
        "$<TARGET_FILE_DIR:xso-notify>/assets"
)
