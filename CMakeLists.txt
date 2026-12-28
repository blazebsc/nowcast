cmake_minimum_required(VERSION 3.21)
project(nowcast VERSION 0.7.0 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets DBus Network WebSockets)

set(DISCORD_RPC_DIR ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/discord-rpc CACHE PATH "")
add_subdirectory(${DISCORD_RPC_DIR} discord-rpc-build EXCLUDE_FROM_ALL)
# the fork's CMakeLists doesn't add its vendored rapidjson itself
target_include_directories(discord-rpc PUBLIC ${DISCORD_RPC_DIR}/thirdparty/rapidjson/include)
# silence the fork's examples
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)

add_executable(nowcast
    src/main.cpp
    src/logging.cpp
    src/mpris_id.h
    src/brand.h
    src/stats.h
    src/ui_widgets.h
    src/settings_window.h
    src/local_api.h
    src/services.h
    src/loon_client.h
    src/application.h
    src/settings.h
    src/media.h
    src/system_media_observer.h
    src/pipeline.h
    src/edits_engine.h
    src/presence_format.h
    src/music_api.h
    src/discord_presence.h
    src/tray.h
)
target_link_libraries(nowcast PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::DBus Qt6::Network Qt6::WebSockets
    discord-rpc
)
target_include_directories(nowcast PRIVATE src ${DISCORD_RPC_DIR}/include thirdparty/cpp-httplib)
target_compile_options(nowcast PRIVATE -Wall -Wextra)
target_sources(nowcast PRIVATE assets/icons.qrc assets/i18n.qrc)

# ---- tests -----------------------------------------------------------------
enable_testing()

add_executable(nowcast_tests
    tests/test_core.cpp
    src/loon_client.h
    src/services.h
    src/pipeline.h
    src/stats.h
    assets/icons.qrc
)
target_link_libraries(nowcast_tests PRIVATE Qt6::Core Qt6::Network Qt6::WebSockets)
target_include_directories(nowcast_tests PRIVATE src)
target_compile_options(nowcast_tests PRIVATE -Wall -Wextra)
add_test(NAME core COMMAND nowcast_tests)

# MPRIS end-to-end tests: fake player + headless app + local API status check.
find_program(DBUS_RUN_SESSION dbus-run-session)
find_program(PYTHON3 python3)
if (DBUS_RUN_SESSION AND PYTHON3)
    add_test(NAME mpris_e2e
        COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e_mpris.sh
                $<TARGET_FILE:nowcast> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(mpris_e2e PROPERTIES TIMEOUT 90)
    add_test(NAME identity_e2e
        COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e_identity.sh
                $<TARGET_FILE:nowcast> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(identity_e2e PROPERTIES TIMEOUT 90)
endif()
