# Maintained FishyDsLib bot showcase.

find_package(Threads REQUIRED)

function(fishyds_add_example target source)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${source}")
        return()
    endif()

    add_executable(${target} ${source})
    target_link_libraries(${target} PRIVATE discordc Threads::Threads)
    target_compile_options(${target} PRIVATE ${FISHYDS_COMPILE_FLAGS})
    if(UNIX)
        target_compile_definitions(${target} PRIVATE _POSIX_C_SOURCE=200809L)
    endif()
    if(FISHYDS_ENABLE_SANITIZERS AND FISHYDS_LINK_FLAGS)
        target_link_options(${target} PRIVATE ${FISHYDS_LINK_FLAGS})
    endif()

    install(TARGETS ${target} RUNTIME DESTINATION bin/examples)
endfunction()

fishyds_add_example(showcase_bot showcase_bot.c)

if(FISHYDS_ENABLE_TESTS)
    add_test(NAME showcase_components_tests COMMAND showcase_bot --self-test)
endif()

# Local experimental examples are built automatically when their files exist.
fishyds_add_example(simple_bot simple_bot.c)
fishyds_add_example(simple_bot_2 simple_bot_2.c)
fishyds_add_example(simple_bot_3 simple_bot_3.c)
fishyds_add_example(upd_simple_bot upd_simple_bot.c)
fishyds_add_example(api_test_bot api_test_bot.c)
fishyds_add_example(trnascii_bot trnascii_bot.c)
