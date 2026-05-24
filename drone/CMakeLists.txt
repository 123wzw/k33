cmake_minimum_required(VERSION 3.16)
project(drone_streamer)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(PkgConfig REQUIRED)

pkg_check_modules(GSTREAMER REQUIRED gstreamer-1.0)
pkg_check_modules(GSTREAMER_WEBRTC REQUIRED gstreamer-webrtc-1.0)
pkg_check_modules(GSTREAMER_SDP REQUIRED gstreamer-sdp-1.0)
pkg_check_modules(LIBSOUP REQUIRED libsoup-3.0)
pkg_check_modules(JSON_GLIB REQUIRED json-glib-1.0)

include_directories(
    ${GSTREAMER_INCLUDE_DIRS}
    ${GSTREAMER_WEBRTC_INCLUDE_DIRS}
    ${GSTREAMER_SDP_INCLUDE_DIRS}
    ${LIBSOUP_INCLUDE_DIRS}
    ${JSON_GLIB_INCLUDE_DIRS}
)

link_directories(
    ${GSTREAMER_LIBRARY_DIRS}
    ${GSTREAMER_WEBRTC_LIBRARY_DIRS}
    ${GSTREAMER_SDP_LIBRARY_DIRS}
    ${LIBSOUP_LIBRARY_DIRS}
    ${JSON_GLIB_LIBRARY_DIRS}
)

add_executable(drone_streamer
    main.cpp
    websocket_client.cpp
    webrtc_manager.cpp
    mavlink_handler.cpp
)

target_link_libraries(drone_streamer
    ${GSTREAMER_LIBRARIES}
    ${GSTREAMER_WEBRTC_LIBRARIES}
    ${GSTREAMER_SDP_LIBRARIES}
    ${LIBSOUP_LIBRARIES}
    ${JSON_GLIB_LIBRARIES}
)

target_compile_options(drone_streamer PRIVATE
    ${GSTREAMER_CFLAGS_OTHER}
    ${LIBSOUP_CFLAGS_OTHER}
)
