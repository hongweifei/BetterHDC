cmake_minimum_required(VERSION 3.20)

project(bhdc VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)

# 版本号与构建目标：唯一来源是 project() 的 VERSION。
set(BHDC_TARGET "${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}-${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")

# 静态发布优先取静态库，避免 find_package 选中 .so 后与 -static 冲突。
if(BHDC_STATIC AND NOT WIN32 AND NOT APPLE)
    set(CMAKE_FIND_LIBRARY_SUFFIXES ".a")
endif()

# GCC 12 才提供 __FILE_NAME__，更早的版本用 __FILE__ 顶上，保证较老发行版也能编译。
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 12)
    add_compile_definitions(__FILE_NAME__=__FILE__)
endif()

set(BHDC_DEPS_PREFIX "" CACHE PATH "Prefix containing libuv, OpenSSL, libusb and lz4")
set(BHDC_BUILD_TESTS ON CACHE BOOL "Build the fork test targets")
option(BHDC_STATIC "静态链接依赖，产出不依赖系统共享库的可执行文件（Linux 与 Windows）" OFF)

set(BHDC_HOST_SOURCES
    src/host/client.cpp
    src/host/host_app.cpp
    src/host/host_forward.cpp
    src/host/host_shell_option.cpp
    src/host/host_ssl.cpp
    src/host/host_tcp.cpp
    src/host/host_unity.cpp
    src/host/host_updater.cpp
    src/host/host_usb.cpp
    src/host/host_uart.cpp
    src/host/main.cpp
    src/host/runtime_config.cpp
    src/host/server.cpp
    src/host/server_for_client.cpp
    src/host/server_instance.cpp
    src/host/subserver/process_handle.cpp
    src/host/subserver/file_lock_util.cpp
    src/host/subserver/subserver_process_info.cpp
    src/host/subserver/subserver_manager.cpp
    src/host/translate.cpp
    src/host/better/agc.cpp
    src/host/better/auth.cpp
    src/host/better/commands.cpp
    src/host/better/crt_compat.cpp
    src/host/better/help.cpp
    src/host/better/http.cpp
    src/host/better/json.cpp
    src/host/better/runner.cpp
    src/host/better/store.cpp
    src/host/better/tools.cpp
)

set(BHDC_COMMON_SOURCES
    src/common/async_cmd.cpp
    src/common/auth.cpp
    src/common/extra_auth.cpp
    src/common/extra_auth_host.cpp
    src/common/base.cpp
    src/common/channel.cpp
    src/common/circle_buffer.cpp
    src/common/compress.cpp
    src/common/decompress.cpp
    src/common/entry.cpp
    src/common/hdc_statistic_reporter.cpp
    src/common/file.cpp
    src/common/file_descriptor.cpp
    src/common/forward.cpp
    src/common/header.cpp
    src/common/heartbeat.cpp
    src/common/memory_pool.cpp
    src/common/server_cmd_log.cpp
    src/common/session.cpp
    src/common/hdc_ssl.cpp
    src/common/task.cpp
    src/common/tcp.cpp
    src/common/tlv.cpp
    src/common/transfer.cpp
    src/common/usb.cpp
    src/common/uv_status.cpp
    src/common/uart.cpp
)

if(WIN32)
    list(APPEND BHDC_HOST_SOURCES
        src/host/subserver/process_handle_win.cpp
        src/host/subserver/file_lock_util_win.cpp
    )
else()
    list(APPEND BHDC_HOST_SOURCES
        src/host/subserver/process_handle_unix.cpp
        src/host/subserver/file_lock_util_unix.cpp
    )
endif()

file(GLOB BHDC_SECUREC_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/bounds_checking_function/src/*.c
)

# UCRT 自带 *_s 系列实现（stdio.h 里是静态内联包装），与上游 securec 的同名实现重复定义。
# 探测当前 C 运行时是否已经声明 fscanf_s：声明了就不编译这些文件，由 C 运行时提供实现。
include(CheckCSourceCompiles)
check_c_source_compiles("
#include <stdio.h>
int fscanf_s(FILE *stream, const char *format, ...)
{
    (void)stream;
    (void)format;
    return 0;
}
int main(void)
{
    return 0;
}" BHDC_SECUREC_CAN_DEFINE_FSCANF_S)
if(NOT BHDC_SECUREC_CAN_DEFINE_FSCANF_S)
    foreach(bhdc_crt_function fscanf_s fwscanf_s scanf_s snprintf_s sprintf_s sscanf_s swprintf_s
                            swscanf_s vfscanf_s vfwscanf_s vscanf_s vsnprintf_s vsprintf_s vsscanf_s
                            vswprintf_s vswscanf_s vwscanf_s wscanf_s)
        list(REMOVE_ITEM BHDC_SECUREC_SOURCES
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party/bounds_checking_function/src/${bhdc_crt_function}.c)
    endforeach()
endif()

find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(BHDC_GENERATED_DIR ${CMAKE_CURRENT_BINARY_DIR}/gen)
file(MAKE_DIRECTORY ${BHDC_GENERATED_DIR})
add_custom_command(
    OUTPUT ${BHDC_GENERATED_DIR}/hdc_hash_gen.h
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/hdc_hash_gen.py
            -f hdc_hash_gen.h
            -i ${CMAKE_CURRENT_SOURCE_DIR}
            -o ${BHDC_GENERATED_DIR}/
    DEPENDS
        ${CMAKE_CURRENT_SOURCE_DIR}/scripts/hdc_hash_gen.py
        ${CMAKE_CURRENT_SOURCE_DIR}/scripts/file_path.cfg
        ${CMAKE_CURRENT_SOURCE_DIR}/src/common/base.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/common/channel.h
        ${CMAKE_CURRENT_SOURCE_DIR}/src/common/session.h
        ${CMAKE_CURRENT_SOURCE_DIR}/src/common/transfer.h
    VERBATIM
)
add_custom_target(bhdc_hash DEPENDS ${BHDC_GENERATED_DIR}/hdc_hash_gen.h)

add_executable(bhdc
    ${BHDC_HOST_SOURCES}
    ${BHDC_COMMON_SOURCES}
    ${BHDC_SECUREC_SOURCES}
)

file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/include/libusb)
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/include/libusb/libusb.h
     "#pragma once\n#include <libusb.h>\n")

target_include_directories(bhdc PRIVATE
    src/common
    src/host
    src/host/better
    ${CMAKE_CURRENT_BINARY_DIR}/include
    ${BHDC_GENERATED_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/bounds_checking_function/include
)
add_dependencies(bhdc bhdc_hash)

target_compile_definitions(bhdc PRIVATE
    BHDC_VERSION="${PROJECT_VERSION}"
    BHDC_TARGET="${BHDC_TARGET}"
    HDC_HOST
    HARMONY_PROJECT
    USE_CONFIG_UV_THREADS
    SIZE_THREAD_POOL=128
    OPENSSL_SUPPRESS_DEPRECATED
    HDC_SUPPORT_ENCRYPT_TCP
    MEMORY_POOL_ENABLE
    HDC_SUPPORT_UART
)

if(WIN32)
    target_compile_definitions(bhdc PRIVATE HOST_MINGW WIN32_LEAN_AND_MEAN)
    # 依赖来自 MSYS2 的 mingw 包；需要指向其他前缀（例如交叉编译产物）时设置 BHDC_DEPS_PREFIX。
    # MinGW-w64 的 UCRT 与 MSVCRT 版本不能混链，因此统一按名字链接静态库。
    set(BHDC_DEPS_INCLUDE_HINTS)
    set(BHDC_DEPS_LIBRARY_HINTS)
    if(BHDC_DEPS_PREFIX)
        list(APPEND BHDC_DEPS_INCLUDE_HINTS ${BHDC_DEPS_PREFIX}/include ${BHDC_DEPS_PREFIX}/include/libusb-1.0)
        list(APPEND BHDC_DEPS_LIBRARY_HINTS ${BHDC_DEPS_PREFIX}/lib ${BHDC_DEPS_PREFIX}/lib64)
    endif()
    find_path(BHDC_LIBUV_INCLUDE_DIR uv.h HINTS ${BHDC_DEPS_INCLUDE_HINTS} REQUIRED)
    find_path(BHDC_OPENSSL_INCLUDE_DIR openssl/ssl.h HINTS ${BHDC_DEPS_INCLUDE_HINTS} REQUIRED)
    find_path(BHDC_LIBUSB_INCLUDE_DIR libusb.h HINTS ${BHDC_DEPS_INCLUDE_HINTS} REQUIRED)
    find_path(BHDC_LZ4_INCLUDE_DIR lz4.h HINTS ${BHDC_DEPS_INCLUDE_HINTS} REQUIRED)
    find_path(BHDC_ZLIB_INCLUDE_DIR zlib.h HINTS ${BHDC_DEPS_INCLUDE_HINTS} REQUIRED)
    target_link_directories(bhdc PRIVATE ${BHDC_DEPS_LIBRARY_HINTS})
    # 依赖头文件按系统头文件处理：既压掉第三方头文件的告警，也让 zig 先搜索自身的 libc++ 头文件。
    target_include_directories(bhdc SYSTEM PRIVATE
        ${BHDC_LIBUV_INCLUDE_DIR}
        ${BHDC_OPENSSL_INCLUDE_DIR}
        ${BHDC_LIBUSB_INCLUDE_DIR}
        ${BHDC_LZ4_INCLUDE_DIR}
        ${BHDC_ZLIB_INCLUDE_DIR}
    )
    # bcrypt 由静态 libcrypto 需要；libuv 需要 WaitOnAddress 与 WakeByAddressSingle，
    # 这两个符号在部分 mingw-w64 版本里只由 mincore 的导入库提供。
    set(BHDC_WIN_LIBRARIES
        ws2_32 setupapi iphlpapi userenv advapi32 shell32 ole32 uuid gdi32 crypt32 dbghelp bcrypt mincore)
    find_library(BHDC_WINPTHREAD_LIBRARY NAMES winpthread HINTS ${BHDC_DEPS_LIBRARY_HINTS})
    if(BHDC_WINPTHREAD_LIBRARY)
        list(APPEND BHDC_WIN_LIBRARIES winpthread)
    endif()
    target_link_libraries(bhdc PRIVATE ssl crypto uv usb-1.0 lz4 z ${BHDC_WIN_LIBRARIES})
    target_link_options(bhdc PRIVATE -static -static-libgcc -static-libstdc++)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LIBUV REQUIRED libuv)
    pkg_check_modules(OPENSSL REQUIRED openssl)
    pkg_check_modules(LIBUSB REQUIRED libusb-1.0)
    pkg_check_modules(LZ4 REQUIRED liblz4)
    find_package(ZLIB REQUIRED)
    target_include_directories(bhdc PRIVATE
        ${LIBUV_INCLUDE_DIRS}
        ${OPENSSL_INCLUDE_DIRS}
        ${LIBUSB_INCLUDE_DIRS}
        ${LZ4_INCLUDE_DIRS}
        ${ZLIB_INCLUDE_DIRS}
    )
    target_link_directories(bhdc PRIVATE
        ${LIBUV_LIBRARY_DIRS}
        ${OPENSSL_LIBRARY_DIRS}
        ${LIBUSB_LIBRARY_DIRS}
        ${LZ4_LIBRARY_DIRS}
    )
    target_link_libraries(bhdc PRIVATE
        ${LIBUV_LIBRARIES}
        ${OPENSSL_LIBRARIES}
        ${LIBUSB_LIBRARIES}
        ${LZ4_LIBRARIES}
        ${ZLIB_LIBRARIES}
        pthread
        dl
    )
    # HOST_MAC 与 HOST_LINUX 与上游 BUILD.gn 保持一致：平台相关的 socketpair、文件描述符清理与系统标识
    # 都由这两个宏选择，缺少它们时 macOS 会编译到 Linux 的实现。
    if(APPLE)
        target_compile_definitions(bhdc PRIVATE HOST_MAC)
        target_link_libraries(bhdc PRIVATE "-framework CoreFoundation" "-framework IOKit")
    else()
        target_compile_definitions(bhdc PRIVATE HOST_LINUX)
        target_link_libraries(bhdc PRIVATE rt)
        # 发布产物把依赖的共享库放在可执行文件旁的 lib/，用相对路径查找，换机器也能直接运行。
        # 用 RPATH 而不是 RUNPATH：被打包的库还要在自己的依赖里找到同一目录下的库。
        set_target_properties(bhdc PROPERTIES BUILD_RPATH "$ORIGIN/lib" INSTALL_RPATH "$ORIGIN/lib")
        target_link_options(bhdc PRIVATE "-Wl,--disable-new-dtags")
    endif()
    # 发布产物要求自包含：Linux 全静态链接，避免依赖目标机器的 libuv、OpenSSL 与 glibc。
    if(BHDC_STATIC AND NOT APPLE)
        target_link_options(bhdc PRIVATE -static)
    endif()
endif()

if(BHDC_BUILD_TESTS)
    enable_testing()
    add_executable(bhdc-tests
        tests/tools_test.cpp
        src/host/better/json.cpp
        src/host/better/runner.cpp
        src/host/better/store.cpp
        src/host/better/tools.cpp
    )
    target_include_directories(bhdc-tests PRIVATE
        src/host/better
        ${LIBUV_INCLUDE_DIRS}
        ${ZLIB_INCLUDE_DIRS}
    )
    target_compile_definitions(bhdc-tests PRIVATE
        BHDC_VERSION="${PROJECT_VERSION}"
        BHDC_TARGET="${BHDC_TARGET}"
        HDC_HOST
        HARMONY_PROJECT
        USE_CONFIG_UV_THREADS
        SIZE_THREAD_POOL=128
    )
    target_link_libraries(bhdc-tests PRIVATE ${LIBUV_LIBRARIES} ${ZLIB_LIBRARIES})
    if(WIN32)
        # 测试目标与主程序使用同一套依赖与系统库。
        target_link_directories(bhdc-tests PRIVATE ${BHDC_DEPS_LIBRARY_HINTS})
        target_include_directories(bhdc-tests SYSTEM PRIVATE ${BHDC_LIBUV_INCLUDE_DIR} ${BHDC_ZLIB_INCLUDE_DIR})
        target_link_libraries(bhdc-tests PRIVATE uv z ${BHDC_WIN_LIBRARIES})
        if(BHDC_WINPTHREAD_LIBRARY)
            target_link_libraries(bhdc-tests PRIVATE winpthread)
        endif()
        target_link_options(bhdc-tests PRIVATE -static -static-libgcc -static-libstdc++)
    else()
        # 依赖来自 pkg-config 时库目录不在系统默认路径上，macOS 的 Homebrew 尤其需要显式指定。
        target_link_directories(bhdc-tests PRIVATE
            ${LIBUV_LIBRARY_DIRS}
            ${OPENSSL_LIBRARY_DIRS}
            ${LIBUSB_LIBRARY_DIRS}
            ${LZ4_LIBRARY_DIRS}
        )
        if(APPLE)
            target_link_libraries(bhdc-tests PRIVATE "-framework CoreFoundation" "-framework IOKit")
        else()
            target_link_libraries(bhdc-tests PRIVATE rt)
        endif()
    endif()
    add_test(NAME bhdc-tools COMMAND bhdc-tests)
endif()
