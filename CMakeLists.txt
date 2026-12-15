cmake_minimum_required(VERSION 3.16)

set(FISHYDS_C_COMPILER "clang" CACHE STRING
    "Preferred C compiler alias or executable path (clang, clang-cl, auto, gcc, cc, cl)")
set_property(CACHE FISHYDS_C_COMPILER PROPERTY STRINGS clang clang-cl auto gcc cc cl)

find_program(FISHYDS_CLANG_C_COMPILER NAMES clang)
find_program(FISHYDS_CLANG_CL_C_COMPILER NAMES clang-cl)
find_program(FISHYDS_GCC_C_COMPILER NAMES gcc)
find_program(FISHYDS_CC_C_COMPILER NAMES cc)
find_program(FISHYDS_CL_C_COMPILER NAMES cl)

set(FISHYDS_DISCOVERED_C_COMPILERS "")
if(FISHYDS_CLANG_C_COMPILER)
    list(APPEND FISHYDS_DISCOVERED_C_COMPILERS clang)
endif()
if(FISHYDS_CLANG_CL_C_COMPILER)
    list(APPEND FISHYDS_DISCOVERED_C_COMPILERS clang-cl)
endif()
if(FISHYDS_GCC_C_COMPILER)
    list(APPEND FISHYDS_DISCOVERED_C_COMPILERS gcc)
endif()
if(FISHYDS_CC_C_COMPILER)
    list(APPEND FISHYDS_DISCOVERED_C_COMPILERS cc)
endif()
if(FISHYDS_CL_C_COMPILER)
    list(APPEND FISHYDS_DISCOVERED_C_COMPILERS cl)
endif()

if(NOT DEFINED CMAKE_C_COMPILER AND "$ENV{CC}" STREQUAL "")
    if(FISHYDS_C_COMPILER STREQUAL "auto")
        if(FISHYDS_CLANG_C_COMPILER)
            set(CMAKE_C_COMPILER "${FISHYDS_CLANG_C_COMPILER}" CACHE FILEPATH "C compiler selected by fishydslib" FORCE)
        elseif(FISHYDS_CLANG_CL_C_COMPILER)
            set(CMAKE_C_COMPILER "${FISHYDS_CLANG_CL_C_COMPILER}" CACHE FILEPATH "C compiler selected by fishydslib" FORCE)
        elseif(FISHYDS_GCC_C_COMPILER)
            set(CMAKE_C_COMPILER "${FISHYDS_GCC_C_COMPILER}" CACHE FILEPATH "C compiler selected by fishydslib" FORCE)
        elseif(FISHYDS_CC_C_COMPILER)
            set(CMAKE_C_COMPILER "${FISHYDS_CC_C_COMPILER}" CACHE FILEPATH "C compiler selected by fishydslib" FORCE)
        elseif(FISHYDS_CL_C_COMPILER)
            set(CMAKE_C_COMPILER "${FISHYDS_CL_C_COMPILER}" CACHE FILEPATH "C compiler selected by fishydslib" FORCE)
        endif()
    elseif(EXISTS "${FISHYDS_C_COMPILER}")
        set(CMAKE_C_COMPILER "${FISHYDS_C_COMPILER}" CACHE FILEPATH "C compiler selected by fishydslib" FORCE)
    elseif(FISHYDS_C_COMPILER STREQUAL "clang" AND FISHYDS_CLANG_C_COMPILER)
        set(CMAKE_C_COMPILER "${FISHYDS_CLANG_C_COMPILER}" CACHE FILEPATH "C compiler selected by fishydslib" FORCE)
    elseif(FISHYDS_C_COMPILER STREQUAL "clang-cl" AND FISHYDS_CLANG_CL_C_COMPILER)
        set(CMAKE_C_COMPILER "${FISHYDS_CLANG_CL_C_COMPILER}" CACHE FILEPATH "C compiler selected by fishydslib" FORCE)
    elseif(FISHYDS_C_COMPILER STREQUAL "gcc" AND FISHYDS_GCC_C_COMPILER)
        set(CMAKE_C_COMPILER "${FISHYDS_GCC_C_COMPILER}" CACHE FILEPATH "C compiler selected by fishydslib" FORCE)
    elseif(FISHYDS_C_COMPILER STREQUAL "cc" AND FISHYDS_CC_C_COMPILER)
        set(CMAKE_C_COMPILER "${FISHYDS_CC_C_COMPILER}" CACHE FILEPATH "C compiler selected by fishydslib" FORCE)
    elseif(FISHYDS_C_COMPILER STREQUAL "cl" AND FISHYDS_CL_C_COMPILER)
        set(CMAKE_C_COMPILER "${FISHYDS_CL_C_COMPILER}" CACHE FILEPATH "C compiler selected by fishydslib" FORCE)
    else()
        message(FATAL_ERROR
            "Requested FISHYDS_C_COMPILER='${FISHYDS_C_COMPILER}', but it was not found. "
            "Discovered compiler aliases: ${FISHYDS_DISCOVERED_C_COMPILERS}")
    endif()
endif()

if(WIN32
   AND CMAKE_C_COMPILER MATCHES "clang(\\.exe)?$"
   AND NOT CMAKE_C_COMPILER MATCHES "clang-cl(\\.exe)?$"
   AND CMAKE_GENERATOR MATCHES "Visual Studio")
    message(FATAL_ERROR
        "LLVM clang (GNU driver) is not supported with the Visual Studio generator on Windows. "
        "Reconfigure with -G Ninja (recommended) or use -DFISHYDS_C_COMPILER=clang-cl.")
endif()

project(fishydslib VERSION 0.2.0 LANGUAGES C)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(FISHYDS_USING_LLVM OFF)
if(CMAKE_C_COMPILER_ID MATCHES "Clang|AppleClang|IntelLLVM")
    set(FISHYDS_USING_LLVM ON)
endif()

if(FISHYDS_USING_LLVM)
    get_filename_component(_fishyds_llvm_bin_dir "${CMAKE_C_COMPILER}" DIRECTORY)
    find_program(FISHYDS_LLVM_AR NAMES llvm-ar HINTS "${_fishyds_llvm_bin_dir}")
    find_program(FISHYDS_LLVM_RANLIB NAMES llvm-ranlib HINTS "${_fishyds_llvm_bin_dir}")
    find_program(FISHYDS_LLD_LINKER NAMES lld ld.lld lld-link HINTS "${_fishyds_llvm_bin_dir}")
    if(FISHYDS_LLVM_AR AND NOT DEFINED CMAKE_AR)
        set(CMAKE_AR "${FISHYDS_LLVM_AR}" CACHE FILEPATH "LLVM archiver" FORCE)
    endif()
    if(FISHYDS_LLVM_RANLIB AND NOT DEFINED CMAKE_RANLIB)
        set(CMAKE_RANLIB "${FISHYDS_LLVM_RANLIB}" CACHE FILEPATH "LLVM ranlib" FORCE)
    endif()
endif()

# Set C17 standard
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# Build options
option(FISHYDS_ENABLE_SANITIZERS "Enable AddressSanitizer and UBSan" OFF)
option(FISHYDS_ENABLE_LTO "Enable LLVM ThinLTO/LTO for optimized builds" OFF)
option(FISHYDS_ENABLE_TESTS "Build tests" ON)
option(FISHYDS_ENABLE_CORE_BENCHMARKS "Build zero-dependency C17 low-level benchmarks" ON)
option(FISHYDS_ENABLE_EXAMPLES "Build examples" OFF)
option(FISHYDS_ENABLE_BENCHMARKS "Build benchmarks" OFF)
option(FISHYDS_USE_LLD "Use LLVM lld linker when available" ON)

include(CheckCCompilerFlag)

set(FISHYDS_C_COMPILER_FRONTEND "")
if(DEFINED CMAKE_C_COMPILER_FRONTEND_VARIANT)
    set(FISHYDS_C_COMPILER_FRONTEND "${CMAKE_C_COMPILER_FRONTEND_VARIANT}")
endif()

if(FISHYDS_DISCOVERED_C_COMPILERS)
    string(REPLACE ";" ", " _fishyds_discovered_c_compilers "${FISHYDS_DISCOVERED_C_COMPILERS}")
    message(STATUS "fishydslib detected C compiler candidates: ${_fishyds_discovered_c_compilers}")
endif()

message(STATUS
    "fishydslib selected C compiler: ${CMAKE_C_COMPILER} ${CMAKE_C_COMPILER_ARG1} "
    "(${CMAKE_C_COMPILER_ID}, frontend: ${FISHYDS_C_COMPILER_FRONTEND})")

function(fishyds_append_supported_c_flags out_var)
    set(_fishyds_supported_flags "${${out_var}}")

    foreach(_flag IN LISTS ARGN)
        string(MAKE_C_IDENTIFIER "fishyds_has_${_flag}" _flag_cache_var)
        set(CMAKE_REQUIRED_QUIET TRUE)
        check_c_compiler_flag("${_flag}" "${_flag_cache_var}")
        if(${_flag_cache_var})
            list(APPEND _fishyds_supported_flags "${_flag}")
        endif()
    endforeach()

    list(REMOVE_DUPLICATES _fishyds_supported_flags)
    set(${out_var} "${_fishyds_supported_flags}" PARENT_SCOPE)
endfunction()

# Compiler flags for hardening and warnings
set(FISHYDS_COMPILE_FLAGS "")
set(FISHYDS_LINK_FLAGS "")

if(FISHYDS_C_COMPILER_FRONTEND STREQUAL "GNU"
   OR (CMAKE_C_COMPILER_ID MATCHES "GNU|Clang|AppleClang|IntelLLVM"
       AND NOT FISHYDS_C_COMPILER_FRONTEND STREQUAL "MSVC"))
    fishyds_append_supported_c_flags(FISHYDS_COMPILE_FLAGS
        -Wall
        -Wextra
        -Wpedantic
        -Wformat=2
        -Wformat-security
        -Wnull-dereference
        -Wstack-protector
        -Wtrampolines
        -Walloca
        -Wvla
        -Warray-bounds=2
        -Wimplicit-fallthrough
        -Wtraditional-conversion
        -Wshift-overflow=2
        -Wcast-qual
        -Wstringop-overflow=4
        -Wconversion
        -Warith-conversion
        -Wlogical-op
        -Wduplicated-cond
        -Wduplicated-branches
        -Wformat-overflow=2
        -Wformat-truncation=2
        -Wstringop-truncation
        -fno-common
        -fstack-protector-strong
    )
    if(NOT WIN32)
        fishyds_append_supported_c_flags(FISHYDS_COMPILE_FLAGS -fPIC)
    endif()

    if(FISHYDS_USING_LLVM AND FISHYDS_USE_LLD AND FISHYDS_LLD_LINKER)
        list(APPEND FISHYDS_LINK_FLAGS -fuse-ld=lld)
    endif()

    if(FISHYDS_ENABLE_LTO)
        if(FISHYDS_USING_LLVM)
            fishyds_append_supported_c_flags(FISHYDS_COMPILE_FLAGS -flto=thin)
            list(APPEND FISHYDS_LINK_FLAGS -flto=thin)
        else()
            fishyds_append_supported_c_flags(FISHYDS_COMPILE_FLAGS -flto)
            list(APPEND FISHYDS_LINK_FLAGS -flto)
        endif()
    endif()

    if(FISHYDS_ENABLE_SANITIZERS)
        fishyds_append_supported_c_flags(FISHYDS_COMPILE_FLAGS
            -fsanitize=address
            -fsanitize=undefined
            -fno-sanitize-recover=all
            -fsanitize-address-use-after-scope
        )

        list(APPEND FISHYDS_LINK_FLAGS
            -fsanitize=address
            -fsanitize=undefined
        )
    endif()
elseif(FISHYDS_C_COMPILER_FRONTEND STREQUAL "MSVC" OR MSVC)
    fishyds_append_supported_c_flags(FISHYDS_COMPILE_FLAGS
        /W4
        /sdl
    )

    if(FISHYDS_ENABLE_LTO AND FISHYDS_USING_LLVM)
        fishyds_append_supported_c_flags(FISHYDS_COMPILE_FLAGS -flto=thin)
    endif()

    if(FISHYDS_ENABLE_SANITIZERS)
        fishyds_append_supported_c_flags(FISHYDS_COMPILE_FLAGS /fsanitize=address)
        list(APPEND FISHYDS_LINK_FLAGS /fsanitize=address)
    endif()
endif()

# Find dependencies
find_package(PkgConfig QUIET)

set(FISHYDS_DEP_LINK_LIBS "")
set(FISHYDS_DEP_INCLUDE_DIRS "")
set(FISHYDS_DEP_COMPILE_DEFINITIONS "")

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/fishyds_dependencies.cmake")

# Include directories
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/core)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/json)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/http)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/gw)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/model)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/client)

# Source files
set(FISHYDS_SOURCES
    # Core utilities
    core/dc_status.c
    core/dc_alloc.c
    core/dc_arena.c
    core/dc_ring.c
    core/dc_slab.c
    core/dc_spsc.c
    core/dc_runtime.c
    core/dc_log.c
    core/dc_platform.c
    core/dc_allowed_mentions.c
    core/dc_attachments.c
    core/dc_cdn.c
    core/dc_data_uri.c
    core/dc_env.c
    core/dc_string.c
    core/dc_vec.c
    core/dc_snowflake.c
    core/dc_time.c
    core/dc_format.c

    # JSON layer
    json/dc_json.c
    json/dc_json_model.c
    json/dc_json_component.c

    # HTTP client
    http/dc_http.c
    http/dc_http_pool.c
    http/dc_ratelimit.c
    http/dc_rest.c
    http/dc_async_rest.c
    http/dc_http_compliance.c
    http/dc_multipart.c

    # Gateway client
    gw/dc_gateway.c
    gw/dc_gateway_fsm.c
    gw/dc_shard_manager.c
    gw/dc_events.c
    gw/dc_gateway_codes.c

    # Models
    model/dc_user.c
    model/dc_role.c
    model/dc_guild_member.c
    model/dc_channel.c
    model/dc_component.c
    model/dc_attachment.c
    model/dc_embed.c
    model/dc_message.c
    model/dc_interaction.c
    model/dc_guild.c
    model/dc_voice_state.c
    model/dc_presence.c
    model/dc_permissions.c

    # Client
    client/dc_client.c
    client/dc_commands.c
    client/dc_components_v2.c
    client/dc_message_payload.c
)

# Create static library
add_library(discordc STATIC ${FISHYDS_SOURCES})
add_library(fishydslib::discordc ALIAS discordc)

# Apply compile flags
target_compile_options(discordc PRIVATE ${FISHYDS_COMPILE_FLAGS})
if(FISHYDS_DEP_COMPILE_DEFINITIONS)
    target_compile_definitions(discordc PRIVATE ${FISHYDS_DEP_COMPILE_DEFINITIONS})
endif()
if(FISHYDS_LINK_FLAGS)
    target_link_options(discordc INTERFACE ${FISHYDS_LINK_FLAGS})
endif()
if(UNIX)
    target_compile_definitions(discordc PRIVATE _POSIX_C_SOURCE=200809L)
endif()
if(WIN32)
    target_compile_definitions(discordc PUBLIC _CRT_SECURE_NO_WARNINGS)
endif()

# Link dependencies
target_link_libraries(discordc
    PRIVATE
    ${FISHYDS_DEP_LINK_LIBS}
)

# Include directories for dependencies
target_include_directories(discordc
    PRIVATE
    ${FISHYDS_DEP_INCLUDE_DIRS}
)

# Export includes
target_include_directories(discordc
    PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<INSTALL_INTERFACE:include/fishydslib>
)

# Enable CTest before adding optional example self-tests.
if(FISHYDS_ENABLE_TESTS)
    enable_testing()
endif()

# Examples
if(FISHYDS_ENABLE_EXAMPLES)
    set(_ex_dir "${CMAKE_CURRENT_SOURCE_DIR}/examples")
    if(EXISTS "${_ex_dir}/CMakeLists.txt")
        add_subdirectory(examples)
    else()
        message(STATUS "Examples enabled, but '${_ex_dir}' is missing or has no CMakeLists.txt - skipping examples")
    endif()
endif()

# Tests
if(FISHYDS_ENABLE_TESTS)
    add_subdirectory(tests)
endif()

# Zero-dependency C17 low-level microbenchmark suite
if(FISHYDS_ENABLE_CORE_BENCHMARKS)
    add_executable(bench_lowlevel_v2 benchmarks/bench_lowlevel_v2.c)
    target_link_libraries(bench_lowlevel_v2 PRIVATE discordc)
    target_compile_options(bench_lowlevel_v2 PRIVATE ${FISHYDS_COMPILE_FLAGS})
    if(FISHYDS_C_COMPILER_FRONTEND STREQUAL "GNU"
       OR (CMAKE_C_COMPILER_ID MATCHES "GNU|Clang|AppleClang|IntelLLVM"
           AND NOT FISHYDS_C_COMPILER_FRONTEND STREQUAL "MSVC"))
        target_compile_options(bench_lowlevel_v2 PRIVATE -O3 -DNDEBUG)
    endif()
endif()

# Benchmarks (Google Benchmark C++ suite)
if(FISHYDS_ENABLE_BENCHMARKS)
    enable_language(CXX)
    add_subdirectory(benchmarks)
endif()

# Install targets
install(TARGETS discordc
    EXPORT fishydslibTargets
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
    INCLUDES DESTINATION include
)

# Install headers while preserving the directory prefixes used by public
# includes (for example, "core/dc_status.h" and "model/dc_user.h").
foreach(_fishyds_header_dir core json http gw model client)
    install(DIRECTORY "${_fishyds_header_dir}/"
        DESTINATION "include/fishydslib/${_fishyds_header_dir}"
        FILES_MATCHING PATTERN "*.h"
    )
endforeach()

# Export configuration
install(EXPORT fishydslibTargets
    FILE fishydslibTargets.cmake
    NAMESPACE fishydslib::
    DESTINATION lib/cmake/fishydslib
)

# Create config file
include(CMakePackageConfigHelpers)

set(FISHYDS_PACKAGE_NEEDS_CURL_TARGET OFF)
if(TARGET CURL::libcurl)
    set(FISHYDS_PACKAGE_NEEDS_CURL_TARGET ON)
endif()

set(FISHYDS_PACKAGE_NEEDS_ZLIB_TARGET OFF)
if(TARGET ZLIB::ZLIB)
    set(FISHYDS_PACKAGE_NEEDS_ZLIB_TARGET ON)
endif()

set(FISHYDS_PACKAGE_USES_PKGCONFIG_LIBWEBSOCKETS OFF)
if(TARGET PkgConfig::LIBWEBSOCKETS)
    set(FISHYDS_PACKAGE_USES_PKGCONFIG_LIBWEBSOCKETS ON)
endif()

set(FISHYDS_PACKAGE_USES_CONFIG_LIBWEBSOCKETS OFF)
if(DEFINED FISHYDS_LIBWEBSOCKETS_TARGET AND FISHYDS_LIBWEBSOCKETS_TARGET)
    set(FISHYDS_PACKAGE_USES_CONFIG_LIBWEBSOCKETS ON)
endif()

set(FISHYDS_PACKAGE_USES_PKGCONFIG_YYJSON OFF)
if(TARGET PkgConfig::YYJSON)
    set(FISHYDS_PACKAGE_USES_PKGCONFIG_YYJSON ON)
endif()

set(FISHYDS_PACKAGE_USES_CONFIG_YYJSON OFF)
if((DEFINED FISHYDS_YYJSON_TARGET AND FISHYDS_YYJSON_TARGET)
   OR (DEFINED FISHYDS_YYJSON_FETCHED_TARGET AND FISHYDS_YYJSON_FETCHED_TARGET))
    set(FISHYDS_PACKAGE_USES_CONFIG_YYJSON ON)
endif()

set(FISHYDS_PACKAGE_USES_PKGCONFIG_ZSTD OFF)
if(TARGET PkgConfig::ZSTD)
    set(FISHYDS_PACKAGE_USES_PKGCONFIG_ZSTD ON)
endif()

set(FISHYDS_PACKAGE_USES_CONFIG_ZSTD OFF)
if(DEFINED FISHYDS_ZSTD_TARGET AND FISHYDS_ZSTD_TARGET)
    set(FISHYDS_PACKAGE_USES_CONFIG_ZSTD ON)
endif()

configure_package_config_file(
    cmake/fishydslibConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/fishydslibConfig.cmake"
    INSTALL_DESTINATION lib/cmake/fishydslib
)

write_basic_package_version_file(
    fishydslibConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY AnyNewerVersion
)

install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/fishydslibConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/fishydslibConfigVersion.cmake
    DESTINATION lib/cmake/fishydslib
)
