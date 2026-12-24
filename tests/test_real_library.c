/**
 * @file test_real_library.c
 * @brief ctest against the SHIPPED sm_framework target (v4.2, W7 / finding F-B)
 *
 * Every other test links sm_framework_test, a second copy of the engine built
 * with a test-specific configuration. That copy cannot tell you whether the
 * product works the way consumers get it: since v4.1 the whole build-dimension
 * fix is `target_compile_definitions(sm_framework PUBLIC ...)`, and nothing in
 * ctest touched that target.
 *
 * This executable links the real `sm_framework` (and, through it, the real
 * weak platform defaults) and compiles WITHOUT defining SM_STATE_COUNT or
 * SM_EVENT_COUNT. If the PUBLIC propagation breaks, sm_config.h's #error
 * stops this file compiling; if the values drift apart, SM_Init refuses the
 * build or the range checks below fail. No assertion path is exercised --
 * the real platform's SM_Platform_Assert halts -- so everything here is a
 * return-value check.
 *
 * The expected values come from the root CMake cache variables via
 * SM_TEST_EXPECT_STATE_COUNT / SM_TEST_EXPECT_EVENT_COUNT, so configuring the
 * whole build with different dimensions exercises different numbers.
 */
#include "unity.h"
#include "sm_framework/sm_framework.h"

#ifndef SM_TEST_EXPECT_STATE_COUNT
#error "tests/CMakeLists.txt must pass SM_TEST_EXPECT_STATE_COUNT"
#endif
#ifndef SM_TEST_EXPECT_EVENT_COUNT
#error "tests/CMakeLists.txt must pass SM_TEST_EXPECT_EVENT_COUNT"
#endif

#define LAST_STATE ((uint16_t)(SM_STATE_COUNT - 1U))
#define LAST_EVENT ((uint16_t)(SM_EVENT_COUNT - 1U))

static const SM_StateDesc_t s_states[SM_STATE_COUNT] = { { 0 } };
static const SM_Transition_t s_trans[] = {
    { 0U, LAST_EVENT, LAST_STATE, 0U, NULL, NULL },
};
static const SM_Config_t s_cfg = {
    .states = s_states,
    .transitions = s_trans,
    .transition_count = 1U,
    .initial_state = 0U,
};

static SM_Context_t s_ctx;
static SM_Handle_t  s_sm = &s_ctx;

void setUp(void)
{
    TEST_ASSERT_TRUE(SM_Init(s_sm, &s_cfg));
}

void tearDown(void) { }

void test_dimensions_came_from_the_build_not_from_this_file(void)
{
    TEST_ASSERT_EQUAL_UINT32(SM_TEST_EXPECT_STATE_COUNT, SM_STATE_COUNT);
    TEST_ASSERT_EQUAL_UINT32(SM_TEST_EXPECT_EVENT_COUNT, SM_EVENT_COUNT);
}

void test_init_accepts_this_build_and_starts_in_the_initial_state(void)
{
    TEST_ASSERT_EQUAL_UINT16(0U, SM_GetState(s_sm));
}

void test_init_range_check_uses_the_library_dimension(void)
{
    /* initial_state == SM_STATE_COUNT is out of range; the library's own
     * check (SM_REQUIRE 104) would fire, and the real platform halts on that,
     * so only the in-range edge is exercised here. It must be accepted. */
    SM_Config_t edge = s_cfg;
    edge.initial_state = LAST_STATE;
    SM_Context_t other;
    TEST_ASSERT_TRUE(SM_Init(&other, &edge));
    TEST_ASSERT_EQUAL_UINT16(LAST_STATE, SM_GetState(&other));
}

void test_post_accept_range_uses_the_library_dimension(void)
{
    TEST_ASSERT_TRUE(SM_PostEvent(s_sm, LAST_EVENT, 0U));
    TEST_ASSERT_FALSE(SM_PostEvent(s_sm, (uint16_t)SM_EVENT_COUNT, 0U));
    TEST_ASSERT_FALSE(SM_PostEvent(s_sm, SM_EVT_TIMEOUT, 0U));
}

void test_event_round_trips_through_the_real_engine(void)
{
    SM_Process(s_sm);                               /* initial entry */
    TEST_ASSERT_TRUE(SM_PostEvent(s_sm, LAST_EVENT, 0U));
    SM_Process(s_sm);
    TEST_ASSERT_EQUAL_UINT16(LAST_STATE, SM_GetState(s_sm));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_dimensions_came_from_the_build_not_from_this_file);
    RUN_TEST(test_init_accepts_this_build_and_starts_in_the_initial_state);
    RUN_TEST(test_init_range_check_uses_the_library_dimension);
    RUN_TEST(test_post_accept_range_uses_the_library_dimension);
    RUN_TEST(test_event_round_trips_through_the_real_engine);
    return UNITY_END();
}
