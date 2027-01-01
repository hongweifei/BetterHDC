cmake_minimum_required(VERSION 3.20)

project(bhdc LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)

set(BHDC_DEPS_PREFIX "" CACHE PATH "Prefix containing libuv, OpenSSL, libusb and lz4")
set(BHDC_BUILD_TESTS ON CACHE BOOL "Build the fork test targets")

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
    src/host/better/http.cpp
    src/host/better/json.cpp
    src/host/better/runner.cpp
    src/host/better/store.cpp
    src/host/better/tools.cpp
)

set(BHDC_COMMON_SOURCES
    src/common/async_cmd.cpp
    src/common/auth.cpp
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
    find_path(BHDC_LIBUV_INCLUDE_DIR uv.h PATHS ${BHDC_DEPS_PREFIX}/include NO_CMAKE_FIND_ROOT_PATH NO_DEFAULT_PATH REQUIRED)
    find_library(BHDC_LIBUV_LIBRARY NAMES uv libuv PATHS ${BHDC_DEPS_PREFIX}/lib NO_CMAKE_FIND_ROOT_PATH NO_DEFAULT_PATH REQUIRED)
    if(EXISTS ${BHDC_DEPS_PREFIX}/lib/libuv.a)
        set(BHDC_LIBUV_LIBRARY ${BHDC_DEPS_PREFIX}/lib/libuv.a)
    endif()
    find_path(BHDC_OPENSSL_INCLUDE_DIR openssl/ssl.h PATHS ${BHDC_DEPS_PREFIX}/include NO_CMAKE_FIND_ROOT_PATH NO_DEFAULT_PATH REQUIRED)
    find_library(BHDC_SSL_LIBRARY NAMES ssl libssl PATHS ${BHDC_DEPS_PREFIX}/lib ${BHDC_DEPS_PREFIX}/lib64 NO_CMAKE_FIND_ROOT_PATH NO_DEFAULT_PATH REQUIRED)
    find_library(BHDC_CRYPTO_LIBRARY NAMES crypto libcrypto PATHS ${BHDC_DEPS_PREFIX}/lib ${BHDC_DEPS_PREFIX}/lib64 NO_CMAKE_FIND_ROOT_PATH NO_DEFAULT_PATH REQUIRED)
    find_path(BHDC_LIBUSB_INCLUDE_DIR libusb.h PATHS ${BHDC_DEPS_PREFIX}/include/libusb-1.0 NO_CMAKE_FIND_ROOT_PATH NO_DEFAULT_PATH REQUIRED)
    find_library(BHDC_LIBUSB_LIBRARY NAMES usb-1.0 libusb-1.0 PATHS ${BHDC_DEPS_PREFIX}/lib NO_CMAKE_FIND_ROOT_PATH NO_DEFAULT_PATH REQUIRED)
    find_path(BHDC_LZ4_INCLUDE_DIR lz4.h PATHS ${BHDC_DEPS_PREFIX}/include NO_CMAKE_FIND_ROOT_PATH NO_DEFAULT_PATH REQUIRED)
    find_library(BHDC_LZ4_LIBRARY NAMES lz4 liblz4 PATHS ${BHDC_DEPS_PREFIX}/lib NO_CMAKE_FIND_ROOT_PATH NO_DEFAULT_PATH REQUIRED)
    find_path(BHDC_ZLIB_INCLUDE_DIR zlib.h PATHS ${BHDC_DEPS_PREFIX}/include NO_CMAKE_FIND_ROOT_PATH NO_DEFAULT_PATH REQUIRED)
    if(EXISTS ${BHDC_DEPS_PREFIX}/lib/libzlibstatic.a)
        set(BHDC_ZLIB_LIBRARY ${BHDC_DEPS_PREFIX}/lib/libzlibstatic.a)
    elseif(EXISTS ${BHDC_DEPS_PREFIX}/lib/libz.a)
        set(BHDC_ZLIB_LIBRARY ${BHDC_DEPS_PREFIX}/lib/libz.a)
    else()
        find_library(BHDC_ZLIB_LIBRARY NAMES z zlibstatic PATHS ${BHDC_DEPS_PREFIX}/lib NO_CMAKE_FIND_ROOT_PATH NO_DEFAULT_PATH REQUIRED)
    endif()
    target_include_directories(bhdc PRIVATE
        ${BHDC_LIBUV_INCLUDE_DIR}
        ${BHDC_OPENSSL_INCLUDE_DIR}
        ${BHDC_LIBUSB_INCLUDE_DIR}
        ${BHDC_LZ4_INCLUDE_DIR}
        ${BHDC_ZLIB_INCLUDE_DIR}
    )
    target_link_directories(bhdc PRIVATE ${BHDC_DEPS_PREFIX}/lib ${BHDC_DEPS_PREFIX}/lib64)
    target_link_libraries(bhdc PRIVATE
        ${BHDC_SSL_LIBRARY}
        ${BHDC_CRYPTO_LIBRARY}
        ${BHDC_LIBUV_LIBRARY}
        ${BHDC_LIBUSB_LIBRARY}
        ${BHDC_LZ4_LIBRARY}
        ${BHDC_ZLIB_LIBRARY}
        ws2_32 setupapi iphlpapi userenv advapi32 shell32 ole32 uuid gdi32 crypt32 dbghelp winpthread
    )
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
    if(APPLE)
        target_link_libraries(bhdc PRIVATE "-framework CoreFoundation" "-framework IOKit")
    else()
        target_link_libraries(bhdc PRIVATE rt)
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
        ${BHDC_LIBUV_INCLUDE_DIR}
        ${BHDC_ZLIB_INCLUDE_DIR}
        ${LIBUV_INCLUDE_DIRS}
        ${ZLIB_INCLUDE_DIRS}
    )
    target_compile_definitions(bhdc-tests PRIVATE
        HDC_HOST
        HARMONY_PROJECT
        USE_CONFIG_UV_THREADS
        SIZE_THREAD_POOL=128
    )
    target_link_libraries(bhdc-tests PRIVATE
        ${BHDC_LIBUV_LIBRARY}
        ${BHDC_ZLIB_LIBRARY}
        ${LIBUV_LIBRARIES}
        ${ZLIB_LIBRARIES}
    )
    if(WIN32)
        target_link_libraries(bhdc-tests PRIVATE
            ws2_32 setupapi iphlpapi userenv advapi32 shell32 ole32 uuid gdi32 crypt32 dbghelp winpthread)
        target_link_options(bhdc-tests PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
    add_test(NAME bhdc-tools COMMAND bhdc-tests)
endif()
