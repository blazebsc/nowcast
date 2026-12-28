cmake_minimum_required(VERSION 3.21)
project(nowcast VERSION 0.9.3 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if(APPLE)
    enable_language(OBJCXX)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network WebSockets)
if(UNIX AND NOT APPLE)
    find_package(Qt6 REQUIRED COMPONENTS DBus)
endif()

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
if(APPLE)
    target_sources(nowcast PRIVATE src/media_observer_mac.h src/media_observer_mac.mm)
elseif(WIN32)
    target_sources(nowcast PRIVATE src/media_observer_win.h)
else()
    target_sources(nowcast PRIVATE src/mpris_observer.h)
endif()

target_link_libraries(nowcast PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::WebSockets
    discord-rpc
)
if(UNIX AND NOT APPLE)
    target_link_libraries(nowcast PRIVATE Qt6::DBus)
endif()
if(APPLE)
    find_library(APPKIT_FRAMEWORK AppKit REQUIRED)
    target_link_libraries(nowcast PRIVATE ${APPKIT_FRAMEWORK})
    set_target_properties(nowcast PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "Nowcast"
        MACOSX_BUNDLE_GUI_IDENTIFIER "app.nowcast.nowcast"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    )
endif()
if(WIN32)
    target_compile_definitions(nowcast PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

target_include_directories(nowcast PRIVATE src ${DISCORD_RPC_DIR}/include thirdparty/cpp-httplib)
if(MSVC)
    target_compile_options(nowcast PRIVATE /W4 /utf-8)
else()
    target_compile_options(nowcast PRIVATE -Wall -Wextra)
endif()
target_sources(nowcast PRIVATE assets/icons.qrc assets/i18n.qrc)

# ---- install / packaging ---------------------------------------------------
install(TARGETS nowcast
    RUNTIME DESTINATION bin
    BUNDLE DESTINATION .
)
if(UNIX AND NOT APPLE)
    install(FILES packaging/nowcast.desktop DESTINATION share/applications)
    install(FILES assets/app-icon.png DESTINATION share/icons/hicolor/256x256/apps RENAME nowcast.png)
endif()
install(FILES README.md LICENSE DESTINATION share/doc/nowcast)

set(CPACK_PACKAGE_NAME "nowcast")
set(CPACK_PACKAGE_VENDOR "Nowcast contributors")
set(CPACK_PACKAGE_CONTACT "Nowcast contributors <noreply@github.com>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Shows what you're listening to on Discord")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "nowcast")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_PACKAGE_FILE_NAME "nowcast-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
set(CPACK_DEBIAN_PACKAGE_SECTION "sound")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_RPM_PACKAGE_SECTION "Applications/Multimedia")
set(CPACK_RPM_PACKAGE_AUTOREQ ON)
include(CPack)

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
if(MSVC)
    target_compile_options(nowcast_tests PRIVATE /W4 /utf-8)
else()
    target_compile_options(nowcast_tests PRIVATE -Wall -Wextra)
endif()
add_test(NAME core COMMAND nowcast_tests)

# MPRIS end-to-end tests: fake player + headless app + local API status check
# (Linux only, needs a D-Bus session).
find_program(DBUS_RUN_SESSION dbus-run-session)
find_program(PYTHON3 python3)
if (UNIX AND NOT APPLE AND DBUS_RUN_SESSION AND PYTHON3)
    add_test(NAME mpris_e2e
        COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e_mpris.sh
                $<TARGET_FILE:nowcast> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(mpris_e2e PROPERTIES TIMEOUT 90)
    add_test(NAME identity_e2e
        COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e_identity.sh
                $<TARGET_FILE:nowcast> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(identity_e2e PROPERTIES TIMEOUT 90)
endif()
