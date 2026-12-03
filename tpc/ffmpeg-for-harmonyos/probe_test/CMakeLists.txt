cmake_minimum_required(VERSION 3.16)
project(probe_test CXX)

if(NOT FFMPEG_INCLUDE_DIR OR NOT FFMPEG_LIB_DIR)
    message(FATAL_ERROR "FFMPEG_INCLUDE_DIR and FFMPEG_LIB_DIR are required")
endif()

add_executable(probe_test
    main.cpp
    ../harmony/ffmpeg_ohos/src/main/cpp/capability_report.cpp
)

target_include_directories(probe_test PRIVATE
    ${FFMPEG_INCLUDE_DIR}
    ../harmony/ffmpeg_ohos/src/main/cpp
)

target_link_libraries(probe_test PRIVATE
    ${FFMPEG_LIB_DIR}/libavcodec.so.63
    ${FFMPEG_LIB_DIR}/libavformat.so.63
    ${FFMPEG_LIB_DIR}/libavutil.so.61
    ${FFMPEG_LIB_DIR}/libswresample.so.7
)
