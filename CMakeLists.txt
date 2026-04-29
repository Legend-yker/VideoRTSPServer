cmake_minimum_required(VERSION 3.16)
project(VideoRTSPServer)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 仅支持 Windows + MSVC
if(NOT WIN32)
    message(FATAL_ERROR "This project only supports Windows (requires WinSock2, IOCP, MSVC)")
endif()

add_executable(VideoRTSPServer
    VideoRTSPServer.cpp
    RTSPServer.cpp
    RTPHelper.cpp
    MideaFile.cpp
)

# 链接 Winsock2 和 RPC（UUID生成）
target_link_libraries(VideoRTSPServer PRIVATE ws2_32 rpcrt4)

# 关闭 MSVC 安全函数警告（fopen/sprintf等）
target_compile_definitions(VideoRTSPServer PRIVATE _CRT_SECURE_NO_WARNINGS)

# 将 test.h264 复制到构建目录，让程序运行时能找到 ./test.h264
configure_file(${CMAKE_SOURCE_DIR}/test.h264 ${CMAKE_BINARY_DIR}/test.h264 COPYONLY)
