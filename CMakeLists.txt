# Unifico -- the Open Doctrines launcher.
#
# SMALL AND FAST, AND THE BUILD IS WHERE THAT IS DECIDED
#
#   * raylib, static, with its audio and 3D modules compiled OUT. A launcher
#     that plays no sound and draws no models has no reason to carry either.
#   * No TLS library of its own. HTTPS goes through the operating system's
#     stack -- WinHTTP on Windows, the system libcurl everywhere else (macOS
#     ships one; every Linux and BSD desktop has one) -- so certificate stores
#     and proxies are the system's, and the binary carries no copy of either.
#   * Fonts and art are embedded, compressed, and subset to what is drawn.
#   * -Os, LTO and stripping in release.
cmake_minimum_required(VERSION 3.20)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" UNIFICO_VERSION_RAW)
string(STRIP "${UNIFICO_VERSION_RAW}" UNIFICO_VERSION)
project(Unifico VERSION ${UNIFICO_VERSION} LANGUAGES C CXX)

# ILLUMOS: the whole POSIX and extension API, for every target and every
# dependency fetched below. Code that asks for a narrow standard -- GLFW's
# posix_time.c sets _POSIX_C_SOURCE 199309L itself -- otherwise loses
# declarations illumos keeps behind __EXTENSIONS__ (clock_gettime there), and
# C treats the call as implicit, which raylib builds as an error. The usual
# illumos answer; pkgsrc and OmniOS build ports the same way.
#
# And the BSD socket calls (the TempleOS tool's serial-over-TCP) live in
# libsocket and libnsl there, not libc: every target links them, the tests too.
if(CMAKE_SYSTEM_NAME STREQUAL "SunOS")
    add_compile_definitions(__EXTENSIONS__)
    link_libraries(socket nsl)
endif()
# Haiku keeps the BSD socket API in libnetwork, not libc (as the game links it).
if(HAIKU)
    link_libraries(network)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "" FORCE)
endif()

# The account service and the keys its achievement grants verify against.
# The same two values the game is built with; see Open Doctrines'
# src/AccountIssuer.h.in. Both are public.
set(UNIFICO_ACCOUNT_ISSUER "https://opendoctrines-net.opendoctrines.workers.dev" CACHE STRING
    "Account service the launcher signs in to")
set(OD_ACHIEVEMENT_KEYS "" CACHE STRING
    "Achievement-grant public keys (base64url raw Ed25519, comma-separated)")
set(UNIFICO_GITHUB_REPO "Pr1nted/Open-Doctrines" CACHE STRING "Where game releases are published")
set(UNIFICO_SELF_REPO "Pr1nted/Unifico" CACHE STRING "Where launcher releases are published")
# Discord application for rich presence. Public (it travels in every presence
# payload); the same application the game uses, so one entry on a profile.
set(UNIFICO_DISCORD_APP_ID "1547303703370014830" CACHE STRING "Discord application id (empty = no presence)")
option(UNIFICO_WITH_DRAGOMAN "Build the map translator (fetches open-dragoman)" ON)
set(UNIFICO_DRAGOMAN_REF "v0.5.2" CACHE STRING "open-dragoman tag to build against")

configure_file(src/BuildInfo.h.in "${CMAKE_CURRENT_BINARY_DIR}/generated/BuildInfo.h" @ONLY)
configure_file(src/gen/AccountIssuer.h.in "${CMAKE_CURRENT_BINARY_DIR}/generated/AccountIssuer.h" @ONLY)

include(FetchContent)

# ── THE MSVC RUNTIME IS CHOSEN HERE, NOT ON THE TARGET ──
#
# "One self-contained exe" means /MT, and that was set as a property on the
# Unifico target alone -- below, after raylib and dragoman had already been
# declared. A FetchContent dependency is a target like any other: it took the
# default /MD, and the link then failed on every Windows runner with LNK2038,
# "MD_DynamicRelease doesn't match MT_StaticRelease in main.obj", once for
# every object in dragoman_static.lib.
#
# The runtime has to be one decision for the whole build, so it is made before
# anything is declared. CMP0091 (NEW since the 3.20 minimum above) is what
# makes this variable the default for targets created afterwards, including
# fetched ones.
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# ---- raylib, trimmed ----
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
set(CUSTOMIZE_BUILD ON CACHE BOOL "" FORCE)
set(SUPPORT_MODULE_RAUDIO OFF CACHE BOOL "" FORCE)
set(SUPPORT_MODULE_RMODELS OFF CACHE BOOL "" FORCE)
set(SUPPORT_FILEFORMAT_JPG ON CACHE BOOL "" FORCE)
set(SUPPORT_FILEFORMAT_GIF OFF CACHE BOOL "" FORCE)
set(SUPPORT_SCREEN_CAPTURE OFF CACHE BOOL "" FORCE)
set(SUPPORT_GIF_RECORDING OFF CACHE BOOL "" FORCE)
set(SUPPORT_TRACELOG ON CACHE BOOL "" FORCE)
# ---- the window and the renderer, per platform ----
#
# THE SAME CHOICES THE GAME MAKES (Open Doctrines' CMakeLists.txt), for the
# same reasons; see docs/platforms.md.
#
#   UNIFICO_GLES      Raspberry Pi OS. raylib on OpenGL ES 2.0 (the game's
#                     OD_GLES): a Pi 4/5 offers GL 3.1, not the 3.3 raylib's
#                     desktop default asks for. Also names the platform
#                     "raspios", so the launcher installs the game's GLES build.
#   HAIKU             SDL or nothing: GLFW has no Haiku backend. The system's
#                     SDL3 (pkgman install libsdl3_devel), as the game links it.
#   SerenityOS        SDL2 (SDL3 has no SerenityOS backend) from SerenityOS's
#                     own port, and raylib's software renderer rlsw
#                     (UNIFICO_SOFTWARE_RENDER), because its LibGL has no
#                     shaders -- the game's OD_SOFTWARE_RENDER.
#
# Everywhere else stays on raylib's GLFW backend: the launcher has no use for
# SDL's touch input, and GLFW is the smaller binary.
option(UNIFICO_GLES "Build for OpenGL ES 2.0 (Raspberry Pi OS); names the platform raspios-*" OFF)
if(CMAKE_SYSTEM_NAME STREQUAL "SerenityOS")
    set(unifico_sw_default ON)
else()
    set(unifico_sw_default OFF)
endif()
option(UNIFICO_SOFTWARE_RENDER "Render in software (raylib rlsw), with no OpenGL driver; SDL builds only" ${unifico_sw_default})
if(UNIFICO_GLES)
    set(OPENGL_VERSION "ES 2.0" CACHE STRING "raylib renderer: OpenGL ES 2.0" FORCE)
    add_compile_definitions(UNIFICO_GLES=1)
endif()
if(UNIFICO_SOFTWARE_RENDER)
    set(OPENGL_VERSION "Software" CACHE STRING "raylib renderer: rlsw software rasteriser" FORCE)
endif()
if(HAIKU)
    find_package(SDL3 REQUIRED CONFIG)
    set(PLATFORM "SDL" CACHE STRING "raylib platform: SDL3 (Haiku)" FORCE)
    message(STATUS "Unifico: raylib on the system SDL3 ${SDL3_VERSION} (Haiku)")
elseif(CMAKE_SYSTEM_NAME STREQUAL "SerenityOS")
    find_package(SDL2 REQUIRED CONFIG)
    if(NOT TARGET SDL2::SDL2 AND TARGET SDL2::SDL2-shared)
        add_library(SDL2::SDL2 ALIAS SDL2::SDL2-shared)
    endif()
    set(PLATFORM "SDL" CACHE STRING "raylib platform: SDL2 (SerenityOS)" FORCE)
    message(STATUS "Unifico: raylib on the system SDL2 ${SDL2_VERSION} (SerenityOS), renderer ${OPENGL_VERSION}")
endif()

FetchContent_Declare(raylib
    GIT_REPOSITORY https://github.com/raysan5/raylib.git
    GIT_TAG 6.2
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(raylib)

# ---- open-dragoman, for the map translator ----
if(UNIFICO_WITH_DRAGOMAN)
    set(DRAGOMAN_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(DRAGOMAN_BUILD_CLI OFF CACHE BOOL "" FORCE)
    set(DRAGOMAN_BUILD_SHARED OFF CACHE BOOL "" FORCE)
    if(DEFINED ENV{UNIFICO_DRAGOMAN_DIR})
        # A local checkout, for working on both at once.
        add_subdirectory($ENV{UNIFICO_DRAGOMAN_DIR} "${CMAKE_BINARY_DIR}/dragoman")
    else()
        FetchContent_Declare(dragoman
            GIT_REPOSITORY https://github.com/Pr1nted/dragoman.git
            GIT_TAG ${UNIFICO_DRAGOMAN_REF}
            GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(dragoman)
    endif()
endif()

# ---- embedded assets ----
# Every file under assets/ becomes a byte array, compressed where that helps.
# tools/embed.py writes one .c file per asset and an index header; nothing is
# read from disk at run time, so the launcher is one file to download.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
file(GLOB_RECURSE UNIFICO_ASSETS CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/assets/*.ttf"
     "${CMAKE_CURRENT_SOURCE_DIR}/assets/*.png"
     "${CMAKE_CURRENT_SOURCE_DIR}/assets/*.jpg"
     "${CMAKE_CURRENT_SOURCE_DIR}/lang/*.json")
set(UNIFICO_EMBED_C "${CMAKE_CURRENT_BINARY_DIR}/generated/embedded_assets.c")
add_custom_command(
    OUTPUT "${UNIFICO_EMBED_C}"
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${UNIFICO_EMBED_C}"
    DEPENDS ${UNIFICO_ASSETS} "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed.py"
    COMMENT "Embedding launcher assets")

set(UNIFICO_SOURCES
    src/main.cpp
    src/App.cpp
    src/core/Paths.cpp
    src/core/Fs.cpp
    src/core/Http.cpp
    src/core/Json.cpp
    src/core/Zip.cpp
    src/core/Process.cpp
    src/core/Jobs.cpp
    src/core/Settings.cpp
    src/core/Log.cpp
    src/core/Sha256.cpp
    src/core/Ed25519.cpp
    src/core/Assets.cpp
    src/core/FileDialog.cpp
    src/core/Window.cpp
    src/ui/Ui.cpp
    src/ui/Text.cpp
    src/ui/Arabic.cpp
    src/ui/Art.cpp
    src/ui/Strings.cpp
    src/od/Releases.cpp
    src/od/Installs.cpp
    src/od/Worlds.cpp
    src/od/Mods.cpp
    src/od/Servers.cpp
    src/od/GameConfig.cpp
    src/od/Account.cpp
    src/od/Admin.cpp
    src/od/Achievements.cpp
    src/od/GrantVerify.cpp
    src/od/News.cpp
    src/od/Analytics.cpp
    src/od/Feedback.cpp
    src/od/Support.cpp
    src/od/Discord.cpp
    src/od/Playtime.cpp
    src/od/Launch.cpp
    src/tools/Translate.cpp
    src/tools/OtherGames.cpp
    src/tools/TempleOS.cpp
    src/update/SelfUpdate.cpp
    src/update/Uninstall.cpp
    src/tabs/PlayTab.cpp
    src/tabs/InstallsTab.cpp
    src/tabs/WorldsTab.cpp
    src/tabs/ModsTab.cpp
    src/tabs/AchievementsTab.cpp
    src/tabs/ServersTab.cpp
    src/tabs/AccountTab.cpp
    src/tabs/AdminTab.cpp
    src/tabs/SettingsTab.cpp
    src/tabs/ToolsTab.cpp
    src/tabs/ConsolePanel.cpp
    src/tabs/OtherGame.cpp
    third_party/miniz/miniz.c
    third_party/miniz/miniz_tdef.c
    third_party/miniz/miniz_tinfl.c
    third_party/miniz/miniz_zip.c
    "${UNIFICO_EMBED_C}"
)

if(WIN32)
    list(APPEND UNIFICO_SOURCES packaging/windows/unifico.rc)
endif()

if(APPLE)
    set(MACOSX_BUNDLE_ICON_FILE unifico.icns)
    set(UNIFICO_ICNS "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/unifico.icns")
    set_source_files_properties(${UNIFICO_ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
    add_executable(Unifico MACOSX_BUNDLE ${UNIFICO_SOURCES} ${UNIFICO_ICNS})
    set_target_properties(Unifico PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Info.plist.in"
        MACOSX_BUNDLE_BUNDLE_VERSION "${UNIFICO_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${UNIFICO_VERSION}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.opendoctrines.unifico")
elseif(WIN32)
    add_executable(Unifico WIN32 ${UNIFICO_SOURCES})
else()
    add_executable(Unifico ${UNIFICO_SOURCES})
endif()

target_include_directories(Unifico PRIVATE src third_party third_party/miniz
                           "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_compile_definitions(Unifico PRIVATE MINIZ_NO_TIME=0)
target_link_libraries(Unifico PRIVATE raylib)
if(UNIFICO_WITH_DRAGOMAN)
    target_link_libraries(Unifico PRIVATE dragoman)
    target_compile_definitions(Unifico PRIVATE UNIFICO_HAS_DRAGOMAN=1)
endif()

if(WIN32)
    target_link_libraries(Unifico PRIVATE winhttp shell32 ole32 uuid comdlg32 psapi ws2_32)
    # Windows 10 is the floor (as for the game): IFileDialog and
    # GetUserDefaultLocaleName are Vista-era calls MinGW hides below 0x0600.
    target_compile_definitions(Unifico PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS _WIN32_WINNT=0x0A00 WINVER=0x0A00)
    # The runtime library (one self-contained exe, no VC++ redistributable) is
    # set once for the whole build, up beside FetchContent. Setting it on this
    # target alone is what broke the Windows link; see the note there.
    if(MSVC)
        # add_executable(... WIN32) above picks the windowed subsystem, which
        # is what stops a console appearing behind the launcher. It also makes
        # the linker look for WinMain(), which this program does not have -- it
        # has an ordinary main() -- so the link failed with "unresolved
        # external symbol WinMain". MinGW hides this behind a WinMain shim of
        # its own; MSVC does not.
        #
        # /ENTRY:mainCRTStartup keeps the windowed subsystem and points the
        # entry back at the CRT startup that calls main(), which is the
        # combination actually wanted. The game reached the same conclusion --
        # see the matching note in Open Doctrines' CMakeLists.txt.
        target_link_options(Unifico PRIVATE "/ENTRY:mainCRTStartup")
    endif()
else()
    find_package(CURL REQUIRED)
    target_link_libraries(Unifico PRIVATE CURL::libcurl)
    find_package(Threads REQUIRED)
    target_link_libraries(Unifico PRIVATE Threads::Threads)
    if(NOT APPLE)
        target_link_libraries(Unifico PRIVATE ${CMAKE_DL_LIBS})
    endif()
endif()
if(APPLE)
    target_link_libraries(Unifico PRIVATE "-framework CoreFoundation" "-framework AppKit")
endif()

# ---- release shrink ----
if(CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_BUILD_TYPE STREQUAL "MinSizeRel")
    include(CheckIPOSupported)
    check_ipo_supported(RESULT ipo_ok OUTPUT ipo_msg)
    # Not with GCC. Its LTO partitioning drops "[clone .lto_priv.N]" copies it
    # still references, and the link fails with hundreds of undefined symbols
    # -- on Linux x64 and MinGW reliably, on Linux arm64 only sometimes, which
    # is the worse kind of failure. Clang and MSVC keep it; -Os and section GC
    # still apply everywhere.
    if(ipo_ok AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        set_property(TARGET Unifico PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
    endif()
    if(NOT MSVC)
        target_compile_options(Unifico PRIVATE -Os -ffunction-sections -fdata-sections)
        if(APPLE)
            target_link_options(Unifico PRIVATE -Wl,-dead_strip)
        elseif(CMAKE_SYSTEM_NAME STREQUAL "SunOS")
            # illumos's own link-editor, not GNU ld: its name for dropping
            # unreferenced sections is -z ignore.
            target_link_options(Unifico PRIVATE -Wl,-z,ignore -s)
        else()
            target_link_options(Unifico PRIVATE -Wl,--gc-sections -s)
        endif()
    else()
        target_compile_options(Unifico PRIVATE /O1 /Gy)
        target_link_options(Unifico PRIVATE /OPT:REF /OPT:ICF)
    endif()
endif()

# ---- tests (no window) ----
add_executable(UnificoTest EXCLUDE_FROM_ALL
    tests/unifico_test.cpp
    src/core/Fs.cpp src/core/Json.cpp src/core/Zip.cpp src/core/Sha256.cpp src/core/Ed25519.cpp
    src/core/Paths.cpp src/core/Log.cpp src/core/Jobs.cpp
    src/od/GrantVerify.cpp src/od/Worlds.cpp src/od/GameConfig.cpp src/od/Releases.cpp
    src/od/Support.cpp src/update/SelfUpdate.cpp src/core/Http.cpp src/core/Process.cpp src/core/Settings.cpp
    src/tools/TempleOS.cpp src/tools/OtherGames.cpp src/od/Installs.cpp
    third_party/miniz/miniz.c third_party/miniz/miniz_tdef.c
    third_party/miniz/miniz_tinfl.c third_party/miniz/miniz_zip.c)
target_include_directories(UnificoTest PRIVATE src third_party third_party/miniz
                           "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_compile_definitions(UnificoTest PRIVATE UNIFICO_NO_UI=1)
if(WIN32)
    target_link_libraries(UnificoTest PRIVATE winhttp shell32 ole32 ws2_32)
    target_compile_definitions(UnificoTest PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00 WINVER=0x0A00)
else()
    target_link_libraries(UnificoTest PRIVATE CURL::libcurl Threads::Threads)
endif()
