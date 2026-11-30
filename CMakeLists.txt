cmake_minimum_required(VERSION 3.28)
project(OpenElgatoStudio VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(CTest)
include(GNUInstallDirs)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GSTREAMER REQUIRED IMPORTED_TARGET
    gstreamer-1.0>=1.24 gstreamer-app-1.0>=1.24 gstreamer-video-1.0>=1.24)
pkg_check_modules(UDEV REQUIRED IMPORTED_TARGET libudev)

add_library(studio_media src/capture_session.cpp src/audio_monitor.cpp)
target_include_directories(studio_media PUBLIC src)
target_link_libraries(studio_media PUBLIC PkgConfig::GSTREAMER)

add_library(studio_devices src/video_devices.cpp)
target_include_directories(studio_devices PUBLIC src)
target_link_libraries(studio_devices PRIVATE PkgConfig::UDEV)

option(STUDIO_BUILD_DESKTOP "Build the Qt Quick desktop application" ON)
if(STUDIO_BUILD_DESKTOP)
    find_package(Qt6 6.4 REQUIRED COMPONENTS Concurrent Quick)
    add_executable(open-elgato-studio src/main.cpp src/desktop_controller.cpp src/desktop_controller.h)
    set_target_properties(open-elgato-studio PROPERTIES AUTOMOC ON)
    qt_add_resources(open-elgato-studio studio_ui PREFIX "/studio" FILES src/Main.qml)
    target_link_libraries(open-elgato-studio PRIVATE studio_media studio_devices Qt6::Concurrent Qt6::Quick)
    install(TARGETS open-elgato-studio RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(BUILD_TESTING)
    add_executable(capture_smoke tests/capture_smoke.cpp)
    target_link_libraries(capture_smoke PRIVATE studio_media)
    add_test(NAME synthetic_capture_snapshot COMMAND capture_smoke)
    set_tests_properties(synthetic_capture_snapshot PROPERTIES TIMEOUT 15)
endif()
