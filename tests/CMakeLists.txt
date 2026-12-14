# Tests CMakeLists.txt

# Test utilities
add_library(test_utils STATIC test_utils.c)
target_link_libraries(test_utils discordc)
target_compile_options(test_utils PRIVATE ${FISHYDS_COMPILE_FLAGS})

# Core tests
add_executable(test_core 
    test_status.c
    test_alloc.c
    test_string.c
    test_vec.c
    test_snowflake.c
    test_time.c
    test_optional.c
    test_format.c
    test_allowed_mentions.c
    test_cdn.c
    test_data_uri.c
    test_attachments.c
    test_env.c
    test_permissions.c
    test_core_main.c
)
target_link_libraries(test_core discordc test_utils)
target_compile_options(test_core PRIVATE ${FISHYDS_COMPILE_FLAGS})

# JSON tests
add_executable(test_json
    test_json.c
    test_json_main.c
)
target_link_libraries(test_json discordc test_utils)
target_compile_options(test_json PRIVATE ${FISHYDS_COMPILE_FLAGS})

# HTTP tests
add_executable(test_http
    test_http.c
    test_multipart.c
    test_http_main.c
)
target_link_libraries(test_http discordc test_utils)
target_compile_options(test_http PRIVATE ${FISHYDS_COMPILE_FLAGS})

# REST tests
add_executable(test_rest
    test_rest.c
    test_rest_main.c
)
target_link_libraries(test_rest discordc test_utils)
target_compile_options(test_rest PRIVATE ${FISHYDS_COMPILE_FLAGS})

# Gateway tests
add_executable(test_gateway
    test_gateway.c
    test_gateway_main.c
)
target_link_libraries(test_gateway discordc test_utils)
target_compile_options(test_gateway PRIVATE ${FISHYDS_COMPILE_FLAGS})

# Gateway events expansion tests
add_executable(test_events_expansion
    test_events_expansion.c
    test_events_expansion_main.c
)
target_link_libraries(test_events_expansion discordc test_utils)
target_compile_options(test_events_expansion PRIVATE ${FISHYDS_COMPILE_FLAGS})

# Client API tests
add_executable(test_client_api
    test_client_api.c
)
target_link_libraries(test_client_api discordc test_utils)
target_compile_options(test_client_api PRIVATE ${FISHYDS_COMPILE_FLAGS})

# High-level typed message payload tests
add_executable(test_message_payload
    test_message_payload.c
)
target_link_libraries(test_message_payload discordc test_utils)
target_compile_options(test_message_payload PRIVATE ${FISHYDS_COMPILE_FLAGS})

# Command router behavior and event-dispatch tests
add_executable(test_commands_extended
    test_commands_extended.c
)
target_link_libraries(test_commands_extended discordc test_utils)
target_compile_options(test_commands_extended PRIVATE ${FISHYDS_COMPILE_FLAGS})

# Network-free validation depth for typed/raw client wrappers
add_executable(test_client_validation_extended
    test_client_validation_extended.c
)
target_link_libraries(test_client_validation_extended discordc test_utils)
target_compile_options(test_client_validation_extended PRIVATE ${FISHYDS_COMPILE_FLAGS})

# Exhaustive, network-free lifecycle and route-wrapper guard matrix
add_executable(test_client_routes_extended
    test_client_routes_extended.c
)
target_link_libraries(test_client_routes_extended discordc test_utils)
target_compile_options(test_client_routes_extended PRIVATE ${FISHYDS_COMPILE_FLAGS})

# Reproducible reference-model and stress tests for core data structures
add_executable(test_properties_extended
    test_properties_extended.c
)
target_link_libraries(test_properties_extended discordc test_utils)
target_compile_options(test_properties_extended PRIVATE ${FISHYDS_COMPILE_FLAGS})

# Full model lifecycle, parsing, serialization, and permission tests
add_executable(test_models_extended
    test_models_extended.c
)
target_link_libraries(test_models_extended discordc test_utils)
target_compile_options(test_models_extended PRIVATE ${FISHYDS_COMPILE_FLAGS})

# HTTP/REST, Gateway events, typed Components V2, and payload boundary tests
add_executable(test_transport_gateway_extended
    test_transport_gateway_extended.c
)
target_link_libraries(test_transport_gateway_extended discordc test_utils)
target_compile_options(test_transport_gateway_extended PRIVATE ${FISHYDS_COMPILE_FLAGS})

# Exhaustive core and immutable/mutable JSON contract tests
add_executable(test_core_json_extended
    test_core_json_extended.c
)
target_link_libraries(test_core_json_extended discordc test_utils)
target_compile_options(test_core_json_extended PRIVATE ${FISHYDS_COMPILE_FLAGS})

# Deterministic nth-allocation failure sweeps and ownership accounting
add_executable(test_failure_injection_extended
    test_failure_injection_extended.c
)
target_link_libraries(test_failure_injection_extended discordc test_utils)
target_compile_options(test_failure_injection_extended PRIVATE ${FISHYDS_COMPILE_FLAGS})

# Rewritten high-performance low-level API verification suite
add_executable(test_lowlevel_v2
    test_lowlevel_v2.c
)
target_link_libraries(test_lowlevel_v2 discordc test_utils)
target_compile_options(test_lowlevel_v2 PRIVATE ${FISHYDS_COMPILE_FLAGS})

# Add tests to CTest
add_test(NAME core_tests COMMAND test_core)
add_test(NAME json_tests COMMAND test_json)
add_test(NAME http_tests COMMAND test_http)
add_test(NAME rest_tests COMMAND test_rest)
add_test(NAME gateway_tests COMMAND test_gateway)
add_test(NAME events_expansion_tests COMMAND test_events_expansion)
add_test(NAME client_api_tests COMMAND test_client_api)
add_test(NAME message_payload_tests COMMAND test_message_payload)
add_test(NAME commands_extended_tests COMMAND test_commands_extended)
add_test(NAME client_validation_extended_tests COMMAND test_client_validation_extended)
add_test(NAME client_routes_extended_tests COMMAND test_client_routes_extended)
add_test(NAME properties_extended_tests COMMAND test_properties_extended)
add_test(NAME models_extended_tests COMMAND test_models_extended)
add_test(NAME transport_gateway_extended_tests COMMAND test_transport_gateway_extended)
add_test(NAME core_json_extended_tests COMMAND test_core_json_extended)
add_test(NAME failure_injection_extended_tests COMMAND test_failure_injection_extended)
add_test(NAME lowlevel_v2_tests COMMAND test_lowlevel_v2)

# Developer-side public API regression gate. The script is intentionally kept
# Unix-only until its inventory implementation has a portable C replacement.
if(UNIX)
    find_program(_fishyds_bash_executable bash)
    find_program(_fishyds_rg_executable rg)
    find_program(_fishyds_perl_executable perl)
    if(_fishyds_bash_executable AND _fishyds_rg_executable AND _fishyds_perl_executable)
        add_test(
            NAME public_api_reference_audit
            COMMAND "${_fishyds_bash_executable}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/audit_public_api_coverage.sh"
                    "${PROJECT_SOURCE_DIR}"
        )
    endif()
endif()

if(WIN32)
    set(_fishyds_test_path "$ENV{PATH}")
    foreach(_fishyds_prefix IN LISTS CMAKE_PREFIX_PATH)
        if(EXISTS "${_fishyds_prefix}/bin")
            set(_fishyds_test_path "${_fishyds_prefix}/bin;${_fishyds_test_path}")
        endif()
        if(EXISTS "${_fishyds_prefix}/debug/bin")
            set(_fishyds_test_path "${_fishyds_prefix}/debug/bin;${_fishyds_test_path}")
        endif()
    endforeach()
    if(DEFINED VCPKG_TARGET_TRIPLET)
        set(_fishyds_vcpkg_bin_dir "${CMAKE_BINARY_DIR}/vcpkg_installed/${VCPKG_TARGET_TRIPLET}/bin")
        set(_fishyds_vcpkg_debug_bin_dir "${CMAKE_BINARY_DIR}/vcpkg_installed/${VCPKG_TARGET_TRIPLET}/debug/bin")
        if(EXISTS "${_fishyds_vcpkg_bin_dir}")
            set(_fishyds_test_path "${_fishyds_vcpkg_bin_dir};${_fishyds_test_path}")
        endif()
        if(EXISTS "${_fishyds_vcpkg_debug_bin_dir}")
            set(_fishyds_test_path "${_fishyds_vcpkg_debug_bin_dir};${_fishyds_test_path}")
        endif()
    endif()
    string(REPLACE ";" "\\;" _fishyds_test_path_escaped "${_fishyds_test_path}")
    set_tests_properties(
        core_tests
        json_tests
        http_tests
        rest_tests
        gateway_tests
        events_expansion_tests
        client_api_tests
        message_payload_tests
        commands_extended_tests
        client_validation_extended_tests
        client_routes_extended_tests
        properties_extended_tests
        models_extended_tests
        transport_gateway_extended_tests
        core_json_extended_tests
        failure_injection_extended_tests
        lowlevel_v2_tests
        PROPERTIES
        ENVIRONMENT "PATH=${_fishyds_test_path_escaped}"
    )
endif()

# Install tests
install(TARGETS test_core test_json test_http test_rest test_gateway test_events_expansion test_client_api
                test_message_payload test_commands_extended test_client_validation_extended
                test_client_routes_extended test_properties_extended test_models_extended test_transport_gateway_extended
                test_core_json_extended test_failure_injection_extended test_lowlevel_v2
    RUNTIME DESTINATION bin/tests
)
