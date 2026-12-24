cmake_minimum_required(VERSION 3.15)

# =============================================================================
# UNITY TEST FRAMEWORK (via FetchContent)
# =============================================================================

include(FetchContent)

FetchContent_Declare(
    unity
    URL https://github.com/ThrowTheSwitch/Unity/archive/refs/tags/v2.6.0.tar.gz
    URL_HASH MD5=12e245d902fb33d0187b2a55a7769b89
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(unity)

# Build Unity as a simple library from its source
add_library(unity_lib STATIC ${unity_SOURCE_DIR}/src/unity.c)
target_include_directories(unity_lib PUBLIC ${unity_SOURCE_DIR}/src)

# =============================================================================
# TEST-CONFIGURED FRAMEWORK LIBRARY
#
# Recompiles the framework sources with ALL features enabled and links
# against test_platform.c instead of sm_platform_weak.c. The FSM dimensions are
# NOT written here: they come from SM_DIMENSION_DEFS (root CMakeLists.txt), the
# same variable the shipped library uses, so a non-default configure
# (-DSM_STATE_COUNT=6 ...) reaches the tests too. test_real_library links the
# shipped target itself. This avoids
# duplicate-symbol issues on Windows (SM_WEAK is empty on PE/COFF).
# =============================================================================

set(SM_TEST_DEFS_DEFAULT
    SM_PLATFORM_SIM=1
    SM_FEATURE_WATCHDOG=1U
    SM_EVENT_QUEUE_SIZE=8U
    SM_DEFER_QUEUE_SIZE=4U
    SM_ERROR_HISTORY_SIZE=8U
    SM_ERROR_MAX_RECOVERY=3U
    SM_STATE_HISTORY_DEPTH=4U
    SM_MAX_TRANSITIONS=32U
    SM_FEATURE_RUNTIME_TRANSITIONS=1U
    SM_FEATURE_STATISTICS=1U
    SM_FEATURE_DEBUG=1U
    SM_FEATURE_ASSERT=1U
    SM_FEATURE_TIME_EVENTS=1U
    SM_FEATURE_DEFER=1U
    SM_FEATURE_MAX_TIME_EVENTS=16U
    SM_DEBUG_LEVEL=4U
    SM_DEBUG_BUFFER_SIZE=256U
    SM_DEBUG_MSG_MAX_LEN=128U
)

# Feature matrix (W8): SM_EXTRA_DEFS (root CMakeLists.txt) overrides these
# defaults by NAME, so a configuration is never defined twice. The dimensions
# and the extras themselves arrive through SM_BUILD_DEFS. The function returns
# only the surviving defaults.
function(sm_apply_overrides OUT)
    set(result)
    foreach(d IN LISTS ARGN)
        string(REGEX REPLACE "=.*$" "" name "${d}")
        set(overridden FALSE)
        foreach(e IN LISTS SM_EXTRA_DEFS)
            string(REGEX REPLACE "=.*$" "" ename "${e}")
            if(name STREQUAL ename)
                set(overridden TRUE)
            endif()
        endforeach()
        if(NOT overridden)
            list(APPEND result ${d})
        endif()
    endforeach()
    set(${OUT} ${result} PARENT_SCOPE)
endfunction()

sm_apply_overrides(SM_TEST_DEFS_KEPT ${SM_TEST_DEFS_DEFAULT})
set(SM_TEST_DEFS_COMMON ${SM_BUILD_DEFS} ${SM_TEST_DEFS_KEPT})

# The main test library is flat (no parent field). The one parent-fallback
# configuration is a second library below. graphify's G10 reads the last
# `SM_FEATURE_PARENT_FALLBACK=` line in this file, so the =1U line stays last.
sm_apply_overrides(SM_TEST_DEFS_FLAT SM_FEATURE_PARENT_FALLBACK=0U)
set(SM_TEST_DEFS ${SM_TEST_DEFS_COMMON} ${SM_TEST_DEFS_FLAT})
sm_apply_overrides(SM_TEST_DEFS_PFONLY
    SM_PARENT_MAX_DEPTH=3U
    SM_FEATURE_PARENT_FALLBACK=1U
)
set(SM_TEST_DEFS_PF ${SM_TEST_DEFS_COMMON} ${SM_TEST_DEFS_PFONLY})

add_library(sm_framework_test STATIC
    ${CMAKE_SOURCE_DIR}/src/core/sm_engine.c
    ${CMAKE_SOURCE_DIR}/src/core/sm_error.c
    ${CMAKE_SOURCE_DIR}/src/core/sm_debug.c
    test_platform.c
)

target_include_directories(sm_framework_test PUBLIC
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_compile_definitions(sm_framework_test PUBLIC ${SM_TEST_DEFS})

# Same sources, parent fallback compiled in (v4.2, W4 / D19). Adding a `parent`
# field changes SM_StateDesc_t, so this cannot share a library with the flat
# tests: their initialisers would silently get parent = 0.
add_library(sm_framework_test_pf STATIC
    ${CMAKE_SOURCE_DIR}/src/core/sm_engine.c
    ${CMAKE_SOURCE_DIR}/src/core/sm_error.c
    ${CMAKE_SOURCE_DIR}/src/core/sm_debug.c
    test_platform.c
)
target_include_directories(sm_framework_test_pf PUBLIC
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_compile_definitions(sm_framework_test_pf PUBLIC ${SM_TEST_DEFS_PF})

# =============================================================================
# TEST HELPER FUNCTION
# =============================================================================

# A feature the matrix turned off through SM_EXTRA_DEFS (NAME=0U / NAME=0).
function(sm_feature_is_off NAME OUT)
    set(${OUT} FALSE PARENT_SCOPE)
    foreach(e IN LISTS SM_EXTRA_DEFS)
        if(e MATCHES "^${NAME}=\\(?0U?\\)?$")
            set(${OUT} TRUE PARENT_SCOPE)
        endif()
    endforeach()
endfunction()

# SM_EVENT_QUEUE_SIZE of this build (the test default unless the matrix set it).
set(SM_TEST_QUEUE_SIZE 8)
foreach(e IN LISTS SM_EXTRA_DEFS)
    if(e MATCHES "^SM_EVENT_QUEUE_SIZE=\\(?([0-9]+)U?\\)?$")
        set(SM_TEST_QUEUE_SIZE ${CMAKE_MATCH_1})
    endif()
endforeach()

# add_sm_test(NAME SOURCE [REQUIRES FEATURE...] [MIN_QUEUE N]): a test that
# exercises an optional feature is not built when the matrix turns that feature
# off, and a test written around a queue of N or more is not built for a
# shallower queue. Both say so at configure time. Nothing is weakened: where
# the test is built it is the same test.
function(add_sm_test TEST_NAME TEST_SOURCE)
    cmake_parse_arguments(T "" "MIN_QUEUE" "REQUIRES" ${ARGN})
    if(T_MIN_QUEUE AND SM_TEST_QUEUE_SIZE LESS T_MIN_QUEUE)
        message(STATUS "test ${TEST_NAME} not built: written for SM_EVENT_QUEUE_SIZE >= ${T_MIN_QUEUE}, this build has ${SM_TEST_QUEUE_SIZE}")
        return()
    endif()
    foreach(feature IN LISTS T_REQUIRES)
        sm_feature_is_off(${feature} feature_is_off)
        if(feature_is_off)
            message(STATUS "test ${TEST_NAME} not built: ${feature} is off in this configuration")
            return()
        endif()
    endforeach()
    add_executable(${TEST_NAME} ${TEST_SOURCE})
    target_link_libraries(${TEST_NAME} PRIVATE sm_framework_test unity_lib)
    add_test(NAME ${TEST_NAME} COMMAND ${TEST_NAME})
endfunction()

# =============================================================================
# TEST EXECUTABLES
# =============================================================================

add_sm_test(test_event_queue  test_event_queue.c MIN_QUEUE 8)
add_sm_test(test_engine       test_engine.c)
add_sm_test(test_time_events  test_time_events.c REQUIRES SM_FEATURE_TIME_EVENTS)
add_sm_test(test_deferred     test_deferred.c REQUIRES SM_FEATURE_DEFER)
add_sm_test(test_error        test_error.c)
add_sm_test(test_debug        test_debug.c REQUIRES SM_FEATURE_DEBUG)
add_sm_test(test_safety       test_safety.c)
add_sm_test(test_hal          test_hal.c)
add_sm_test(test_integration  test_integration.c
    REQUIRES SM_FEATURE_TIME_EVENTS SM_FEATURE_STATISTICS SM_FEATURE_DEBUG)

# -----------------------------------------------------------------------------
# ABI GUARD (v4.2, W1 / D23)
#
# The same source compiled twice. The second target is the reproduction: its
# translation unit sets SM_EVENT_QUEUE_SIZE=16 while sm_framework_test was
# compiled at 8, so the application's SM_Context_t is a different shape from the
# one the library writes into. Assertions 105 and 106 do not see it -- the two
# count macros still agree -- and before v4.2 nothing else did either.
#
# Do not "fix" the mismatched target by aligning its definitions. Being wrong is
# its entire job.
# -----------------------------------------------------------------------------

add_sm_test(test_abi_guard  test_abi_guard.c)
add_sm_test(test_isr_interleave test_isr_interleave.c MIN_QUEUE 8)

# -----------------------------------------------------------------------------
# SHIPPED LIBRARY (v4.2, W7 / F-B)
#
# Every other test links sm_framework_test, a private copy of the engine. This
# one links the real `sm_framework` target so ctest exercises the PUBLIC
# propagation of SM_STATE_COUNT / SM_EVENT_COUNT -- the v4.1 fix itself. It gets
# its dimensions from the library target alone; the expected values below are
# the same root cache variables, so a non-default configure is checked too.
# -----------------------------------------------------------------------------
add_executable(test_real_library test_real_library.c)
target_link_libraries(test_real_library PRIVATE sm_framework unity_lib)
target_compile_definitions(test_real_library PRIVATE
    SM_TEST_EXPECT_STATE_COUNT=${SM_STATE_COUNT}U
    SM_TEST_EXPECT_EVENT_COUNT=${SM_EVENT_COUNT}U)
add_test(NAME test_real_library COMMAND test_real_library)

# v4.2 W5: SM_GetNextDeadline and the opt-in watchdog kick
add_sm_test(test_next_deadline test_next_deadline.c REQUIRES SM_FEATURE_TIME_EVENTS)
if(TARGET tickless_idle_example)
    add_test(NAME tickless_idle_example COMMAND tickless_idle_example)
endif()

# -----------------------------------------------------------------------------
# PARENT FALLBACK (v4.2, W4 / D19): the only configuration with the feature on.
# test_parent_alias proves the deprecated v4.1 names still select it. It takes
# the header only (no library), so the new names are NOT on its command line.
# SM_NO_DEPRECATION_WARNINGS keeps the build warning-free; the warning itself is
# checked by hand in the W4 commit notes.
# -----------------------------------------------------------------------------
# These two own SM_FEATURE_PARENT_FALLBACK. A matrix configuration that names it
# in SM_EXTRA_DEFS has chosen the setting itself (the sweep does that for
# compile coverage only), so they are not built there.
set(SM_PF_OWNED_BY_MATRIX FALSE)
foreach(e IN LISTS SM_EXTRA_DEFS)
    if(e MATCHES "^SM_FEATURE_PARENT_FALLBACK=")
        set(SM_PF_OWNED_BY_MATRIX TRUE)
    endif()
endforeach()

if(NOT SM_PF_OWNED_BY_MATRIX)
add_executable(test_parent_fallback test_parent_fallback.c)
target_link_libraries(test_parent_fallback PRIVATE sm_framework_test_pf unity_lib)
add_test(NAME test_parent_fallback COMMAND test_parent_fallback)

add_executable(test_parent_alias test_parent_alias.c)
target_include_directories(test_parent_alias PRIVATE
    ${CMAKE_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(test_parent_alias PRIVATE
    ${SM_TEST_DEFS_COMMON} SM_FEATURE_HSM=1U SM_HSM_MAX_DEPTH=3U
    SM_NO_DEPRECATION_WARNINGS)
target_link_libraries(test_parent_alias PRIVATE unity_lib)
add_test(NAME test_parent_alias COMMAND test_parent_alias)
else()
    message(STATUS "tests test_parent_fallback, test_parent_alias not built: SM_FEATURE_PARENT_FALLBACK is set by the matrix")
endif()

# It sanity-checks that the library was built with a queue of 8, so it only
# makes sense for that queue size.
if(SM_TEST_QUEUE_SIZE EQUAL 8)
add_executable(test_abi_guard_mismatch test_abi_guard.c)
target_link_libraries(test_abi_guard_mismatch PRIVATE sm_framework_test unity_lib)
# The divergence itself is declared at the top of test_abi_guard.c, where a
# reader will see it. This flag only selects which half of the file compiles.
target_compile_definitions(test_abi_guard_mismatch PRIVATE SM_TEST_ABI_MISMATCH=1)
add_test(NAME test_abi_guard_mismatch COMMAND test_abi_guard_mismatch)
else()
    message(STATUS "test test_abi_guard_mismatch not built: written for SM_EVENT_QUEUE_SIZE == 8, this build has ${SM_TEST_QUEUE_SIZE}")
endif()

# =============================================================================
# SMGEN MODEL TOOLING TESTS (Python, optional -- skipped without Python 3.11+)
# =============================================================================

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND AND NOT Python3_VERSION VERSION_LESS "3.11")
    add_test(NAME test_smgen_unit
             COMMAND ${Python3_EXECUTABLE} -m unittest discover
                     -s ${CMAKE_SOURCE_DIR}/smgen/tests -t ${CMAKE_SOURCE_DIR})
    add_test(NAME test_smgen_models
             COMMAND ${Python3_EXECUTABLE} -m smgen validate --strict
                     ${CMAKE_SOURCE_DIR}/models/blinky.toml
                     ${CMAKE_SOURCE_DIR}/models/basic.toml
                     ${CMAKE_SOURCE_DIR}/models/sensor_pipeline.toml
             WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    # graphify: extractor unit tests + real-repo invariants (state writer
    # set, ISR contracts, model round-trip, no call cycles, G-check plumbing)
    add_test(NAME test_graphify_unit
             COMMAND ${Python3_EXECUTABLE} -m unittest discover
                     -s ${CMAKE_SOURCE_DIR}/graphify/tests -t ${CMAKE_SOURCE_DIR}
             WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
endif()

add_sm_test(test_rt_transition    test_rt_transition.c REQUIRES SM_FEATURE_RUNTIME_TRANSITIONS)
add_sm_test(test_post_event_guards test_post_event_guards.c)
add_sm_test(test_error_null_api    test_error_null_api.c)
add_sm_test(test_stats_bounds      test_stats_bounds.c)
add_sm_test(test_state_query_null  test_state_query_null.c)
add_sm_test(test_reset_extras      test_reset_extras.c)
add_sm_test(test_process_null      test_process_null.c)
add_sm_test(test_queue_null_api    test_queue_null_api.c)
add_sm_test(test_debug_null_safe   test_debug_null_safe.c REQUIRES SM_FEATURE_DEBUG)
add_sm_test(test_recovery_edges    test_recovery_edges.c)

add_sm_test(test_lifecycle_hardening test_lifecycle_hardening.c)
