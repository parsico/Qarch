cmake_minimum_required(VERSION 3.18)

project(QarchDesktop
    VERSION 1.1.0
    DESCRIPTION "Qarch Desktop - Native C99 + CUI Proxy & Tunnel Client"
    LANGUAGES C RC)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(CUI_BUILD_EXAMPLES OFF CACHE BOOL "Disable CUI standalone examples" FORCE)
set(CUI_BUILD_TESTS    OFF CACHE BOOL "Disable CUI standalone tests" FORCE)
set(CUI_TEXT_SHAPING   ON  CACHE BOOL "Enable Arabic/Persian BiDi + OpenType shaping" FORCE)

add_subdirectory(third_party/CUI)
add_subdirectory(third_party/plutosvg)

# Embed the audited hotspot worker script; no script installation is required.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/scripts/hotspot.ps1")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/scripts/hotspot.ps1" QARCH_HOTSPOT_SCRIPT)
string(REPLACE "\\" "\\\\" QARCH_HOTSPOT_SCRIPT "${QARCH_HOTSPOT_SCRIPT}")
string(REPLACE "\"" "\\\"" QARCH_HOTSPOT_SCRIPT "${QARCH_HOTSPOT_SCRIPT}")
string(REPLACE "\r" "" QARCH_HOTSPOT_SCRIPT "${QARCH_HOTSPOT_SCRIPT}")
string(REPLACE "\n" "\\n\"\n\"" QARCH_HOTSPOT_SCRIPT "${QARCH_HOTSPOT_SCRIPT}")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/qarch_hotspot_script.h" "static const char qarch_hotspot_script[] = \"${QARCH_HOTSPOT_SCRIPT}\";\n")

# ---- Core & Platform Static Library ----
add_library(qarch_corelib STATIC
    src/util/str_util.c
    src/util/json.c
    src/util/qr.c
    src/util/persian_obfs.c
    src/ipc/libcore_pb.c
    src/ipc/named_pipe_win.c
    src/ipc/core_manager.c
    src/sys/win_sys.c
    src/sys/win_http.c
    src/sys/geo_ip.c
    src/sys/app_discovery_win.c
    src/sys/power_win.c
    src/sys/ai_enforcer_win.c
    src/sys/hotspot_win.c
    src/core/models.c
    src/core/policy.c
    src/core/updater.c
    src/core/storage.c
    src/core/link_parser.c
    src/core/config_gen.c
    src/core/backup_qarch.c
    src/core/push_client.c)

target_include_directories(qarch_corelib PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_include_directories(qarch_corelib PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src)

set(QARCH_UPDATE_REPOSITORY "parsico/Qarch" CACHE STRING "Public GitHub owner/repository for releases")
if(QARCH_UPDATE_REPOSITORY)
    target_compile_definitions(qarch_corelib PUBLIC
        QARCH_UPDATE_MANIFEST_URL="https://github.com/${QARCH_UPDATE_REPOSITORY}/releases/latest/download/update-manifest.json"
        QARCH_RELEASES_URL="https://github.com/${QARCH_UPDATE_REPOSITORY}/releases/latest")
endif()
target_compile_definitions(qarch_corelib PUBLIC
    QARCH_APP_VERSION="${PROJECT_VERSION}"
    _WIN32_WINNT=0x0601
    WIN32_LEAN_AND_MEAN
    NOMINMAX)

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(qarch_corelib PRIVATE
        $<$<COMPILE_LANGUAGE:C>:-Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -ffunction-sections -fdata-sections>)
endif()

if(WIN32)
    target_link_libraries(qarch_corelib PUBLIC
        advapi32 bcrypt wininet rasapi32 winhttp shell32 user32 ws2_32 iphlpapi gdi32 comdlg32 ole32)
endif()

# ---- Desktop GUI Executable ----
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/qarch_version.h"
    "#define QARCH_RC_VERSION ${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0\n#define QARCH_RC_VERSION_STR \"${PROJECT_VERSION}.0\"\n")
set(QARCH_RC_OBJ "${CMAKE_CURRENT_BINARY_DIR}/qarch.res.obj")
if(WIN32 AND MINGW)
    set(QARCH_DM_DIR "${CMAKE_CURRENT_BINARY_DIR}/dm_stub")
    file(MAKE_DIRECTORY "${QARCH_DM_DIR}")
    file(WRITE "${QARCH_DM_DIR}/empty_dm.c" "typedef int qarch_empty_dm_unused;\n")
    set(QARCH_DM_OBJ "${QARCH_DM_DIR}/default-manifest.o")
    add_custom_command(
        OUTPUT "${QARCH_DM_OBJ}"
        COMMAND "${CMAKE_C_COMPILER}" -c "${QARCH_DM_DIR}/empty_dm.c" -o "${QARCH_DM_OBJ}"
        DEPENDS "${QARCH_DM_DIR}/empty_dm.c"
        COMMENT "Building empty default-manifest.o stub")

    file(RELATIVE_PATH QARCH_RC_INCLUDE_REL "${CMAKE_CURRENT_SOURCE_DIR}/resources" "${CMAKE_CURRENT_BINARY_DIR}/generated")
    file(RELATIVE_PATH QARCH_RC_OBJ_REL "${CMAKE_CURRENT_SOURCE_DIR}/resources" "${QARCH_RC_OBJ}")
    add_custom_command(
        OUTPUT "${QARCH_RC_OBJ}"
        COMMAND "${CMAKE_RC_COMPILER}" --use-temp-file -O coff
                "-I${QARCH_RC_INCLUDE_REL}"
                -i qarch.rc
                -o "${QARCH_RC_OBJ_REL}"
        DEPENDS
            "${CMAKE_CURRENT_BINARY_DIR}/generated/qarch_version.h"
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/qarch.rc"
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/qarch.ico"
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/qarch.manifest"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/resources"
        COMMENT "Compiling Windows resource qarch.rc")
    add_executable(QarchDesktop
        src/main.c
        src/sys/tray_win.c
        src/ui/app_state.c
        src/ui/app_ui.c
        src/ui/svg_assets.c
        "${QARCH_RC_OBJ}"
        "${QARCH_DM_OBJ}")
    set_source_files_properties("${QARCH_DM_OBJ}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
    set_source_files_properties("${QARCH_RC_OBJ}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
    target_link_options(QarchDesktop PRIVATE "-Bdm_stub/")
else()
    add_executable(QarchDesktop
        src/main.c
        src/sys/tray_win.c
        src/ui/app_state.c
        src/ui/app_ui.c
        src/ui/svg_assets.c
        resources/qarch.rc)
endif()

target_include_directories(QarchDesktop PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_BINARY_DIR}/generated)

target_compile_definitions(QarchDesktop PRIVATE
    QARCH_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(QarchDesktop PRIVATE
    qarch_corelib
    cui::cui
    plutosvg::plutosvg
    user32
    dwmapi)

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(QarchDesktop PRIVATE
        $<$<COMPILE_LANGUAGE:C>:-Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -ffunction-sections -fdata-sections>)
endif()

if(WIN32 AND MINGW)
    target_link_options(QarchDesktop PRIVATE -static -static-libgcc)
endif()

cui_app_target(QarchDesktop)

# Ensure QarchCore.exe, libcronet.dll & vector/font assets sit beside QarchDesktop.exe when present
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/runtime/QarchCore.exe")
    add_custom_command(TARGET QarchDesktop POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/runtime/QarchCore.exe"
            "$<TARGET_FILE_DIR:QarchDesktop>/QarchCore.exe")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/runtime/libcronet.dll")
    add_custom_command(TARGET QarchDesktop POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/runtime/libcronet.dll"
            "$<TARGET_FILE_DIR:QarchDesktop>/libcronet.dll")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/runtime/libwinpthread-1.dll")
    add_custom_command(TARGET QarchDesktop POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/runtime/libwinpthread-1.dll"
            "$<TARGET_FILE_DIR:QarchDesktop>/libwinpthread-1.dll")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/qarch_flags.pak")
    add_custom_command(TARGET QarchDesktop POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:QarchDesktop>/assets"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/qarch_flags.pak"
            "$<TARGET_FILE_DIR:QarchDesktop>/assets/qarch_flags.pak"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/flag-icons-LICENSE"
            "$<TARGET_FILE_DIR:QarchDesktop>/assets/flag-icons-LICENSE")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/AppleColorEmoji.ttf")
    add_custom_command(TARGET QarchDesktop POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:QarchDesktop>/assets/fonts"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/AppleColorEmoji.ttf"
            "$<TARGET_FILE_DIR:QarchDesktop>/assets/fonts/AppleColorEmoji.ttf")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/YekanBakh-Regular.ttf")
    add_custom_command(TARGET QarchDesktop POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:QarchDesktop>/assets/fonts"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/YekanBakh-Regular.ttf"
            "$<TARGET_FILE_DIR:QarchDesktop>/assets/fonts/YekanBakh-Regular.ttf")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/YekanBakh-SemiBold.ttf")
    add_custom_command(TARGET QarchDesktop POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:QarchDesktop>/assets/fonts"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/YekanBakh-SemiBold.ttf"
            "$<TARGET_FILE_DIR:QarchDesktop>/assets/fonts/YekanBakh-SemiBold.ttf")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/resources/qarch_connected.svg")
    add_custom_command(TARGET QarchDesktop POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:QarchDesktop>/resources"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/qarch_connected.svg"
            "$<TARGET_FILE_DIR:QarchDesktop>/resources/qarch_connected.svg"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/qarch_disconnected.svg"
            "$<TARGET_FILE_DIR:QarchDesktop>/resources/qarch_disconnected.svg")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/resources/qarch_brand.svg")
    add_custom_command(TARGET QarchDesktop POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:QarchDesktop>/resources"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/qarch_brand.svg"
            "$<TARGET_FILE_DIR:QarchDesktop>/resources/qarch_brand.svg")
endif()

# ---- Unit & Core IPC Integration Tests ----
add_executable(qarch_tests
    tests/qarch_tests.c
    src/ui/svg_assets.c)

target_link_libraries(qarch_tests PRIVATE
    qarch_corelib
    cui::cui
    plutosvg::plutosvg)

target_compile_definitions(qarch_tests PRIVATE
    QARCH_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(qarch_tests PRIVATE
        $<$<COMPILE_LANGUAGE:C>:-Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers>)
endif()

if(WIN32 AND MINGW)
    target_link_options(qarch_tests PRIVATE -static -static-libgcc)
endif()

enable_testing()
add_test(NAME qarch_tests COMMAND qarch_tests)

# Headless interaction regressions for the profile list and its context menus.
add_executable(qarch_ui_tests
    tests/qarch_ui_tests.c
    src/ui/app_ui.c
    src/ui/app_state.c
    src/ui/svg_assets.c)
target_include_directories(qarch_ui_tests PRIVATE third_party/CUI/src)
if(CUI_TEXT_SHAPING)
    target_compile_definitions(qarch_ui_tests PRIVATE CUI_TEXT_SHAPING)
endif()
target_compile_definitions(qarch_ui_tests PRIVATE QARCH_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(qarch_ui_tests PRIVATE qarch_corelib cui::cui plutosvg::plutosvg)
if(WIN32 AND MINGW)
    target_link_options(qarch_ui_tests PRIVATE -static -static-libgcc)
endif()
add_test(NAME qarch_ui_tests COMMAND qarch_ui_tests)

if(WIN32)
    add_test(NAME hotspot_sharing_tests COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/tests/hotspot_tests.ps1")
endif()

add_custom_command(TARGET QarchDesktop POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/assets/iconsax" "$<TARGET_FILE_DIR:QarchDesktop>/assets/iconsax")

# Bundle the reference-inspired vector artwork with the native application.
add_custom_command(TARGET QarchDesktop POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/resources/qarch_globe.svg" "$<TARGET_FILE_DIR:QarchDesktop>/resources/qarch_globe.svg"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/resources/qarch_world.svg" "$<TARGET_FILE_DIR:QarchDesktop>/resources/qarch_world.svg")
