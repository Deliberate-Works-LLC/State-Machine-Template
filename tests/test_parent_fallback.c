/**
 * @file test_parent_fallback.c
 * @brief SM_FEATURE_PARENT_FALLBACK: parent-chain handler lookup (v4.2, W4 / D19)
 *
 * Built against sm_framework_test_pf, the only test library compiled with
 * SM_FEATURE_PARENT_FALLBACK=1U and SM_PARENT_MAX_DEPTH=3U (see
 * tests/CMakeLists.txt). Everything else is compiled with the feature off.
 *
 * Chain under test (parent -> child, 4 states, the test build's SM_STATE_COUNT):
 *
 *     S0  <-  S1  <-  S2  <-  S3          S3 is the initial state
 *     (root)
 *
 * With SM_PARENT_MAX_DEPTH = 3 the lookup examines S3, S2, S1 and stops: S0,
 * the great-grandparent, is out of reach.
 *
 * WHAT THIS FEATURE IS NOT. It is handler lookup, not a UML hierarchical
 * state machine. A transition found in an ancestor exits the CURRENT state and
 * enters the target. The ancestors between them never run on_exit or on_entry.
 * The tests below that assert those counters stay at zero pin the DOCUMENTED
 * LIMIT of v4.2; they are not describing a bug. When real hierarchy lands
 * (planned v5.0) those assertions are meant to change.
 */
#include "unity.h"
#include "sm_framework/sm_framework.h"
#include "test_common.h"

#include <string.h>

#if !SM_FEATURE_PARENT_FALLBACK
#error "test_parent_fallback.c must be built against the parent-fallback test library"
#endif

#define S0 0U
#define S1 1U
#define S2 2U
#define S3 3U
#define NO_PARENT UINT16_MAX

static int s_entry[SM_STATE_COUNT];
static int s_exit[SM_STATE_COUNT];

static void en0(SM_Handle_t sm) { (void)sm; s_entry[0]++; }
static void en1(SM_Handle_t sm) { (void)sm; s_entry[1]++; }
static void en2(SM_Handle_t sm) { (void)sm; s_entry[2]++; }
static void en3(SM_Handle_t sm) { (void)sm; s_entry[3]++; }
static void ex0(SM_Handle_t sm) { (void)sm; s_exit[0]++; }
static void ex1(SM_Handle_t sm) { (void)sm; s_exit[1]++; }
static void ex2(SM_Handle_t sm) { (void)sm; s_exit[2]++; }
static void ex3(SM_Handle_t sm) { (void)sm; s_exit[3]++; }

/* Field order: on_entry, on_execute, on_exit, timeout_ms, min_dwell_ms, parent */
static const SM_StateDesc_t s_states[SM_STATE_COUNT] = {
    { en0, NULL, ex0, 0U, 0U, NO_PARENT },
    { en1, NULL, ex1, 0U, 0U, S0 },
    { en2, NULL, ex2, 0U, 0U, S1 },
    { en3, NULL, ex3, 0U, 0U, S2 },
};

/* Where each handler lives, relative to the initial state S3:
 *   EVT_START  handled by S2 (parent)          -> S0
 *   EVT_STOP   handled by S1 (grandparent)     -> S0
 *   EVT_RESET  handled by S0 (great-grandparent, beyond depth 3) -> S2
 *   EVT_DATA   handled by S3 itself AND by S2: the child's handler must win
 *   EVT_ACK    handled by nobody
 */
static const SM_Transition_t s_trans[] = {
    { S2, TEST_EVT_START, S0, 0U, NULL, NULL },
    { S1, TEST_EVT_STOP,  S0, 0U, NULL, NULL },
    { S0, TEST_EVT_RESET, S2, 0U, NULL, NULL },
    { S3, TEST_EVT_DATA,  S1, 0U, NULL, NULL },
    { S2, TEST_EVT_DATA,  S0, 0U, NULL, NULL },
};

static const SM_Config_t s_cfg = {
    .states = s_states,
    .transitions = s_trans,
    .transition_count = sizeof(s_trans) / sizeof(s_trans[0]),
    .initial_state = S3,
};

static SM_Context_t s_ctx;
static SM_Handle_t  s_sm = &s_ctx;

static void settle_in_s3(void)
{
    SM_Process(s_sm);   /* runs the initial state's entry */
    TEST_ASSERT_EQUAL_UINT16(S3, SM_GetState(s_sm));
    memset(s_entry, 0, sizeof(s_entry));
    memset(s_exit, 0, sizeof(s_exit));
}

static void fire(uint16_t evt)
{
    TEST_ASSERT_TRUE(SM_PostEvent(s_sm, evt, 0U));
    SM_Process(s_sm);
}

void setUp(void)
{
    test_sim_time_reset();
    test_assert_clear();
    memset(s_entry, 0, sizeof(s_entry));
    memset(s_exit, 0, sizeof(s_exit));
    TEST_ASSERT_TRUE(SM_Init(s_sm, &s_cfg));
    settle_in_s3();
}

void tearDown(void) { }

void test_feature_is_on_and_depth_is_three(void)
{
    TEST_ASSERT_EQUAL_UINT(1U, SM_FEATURE_PARENT_FALLBACK);
    TEST_ASSERT_EQUAL_UINT(3U, SM_PARENT_MAX_DEPTH);
}

void test_handler_found_at_parent(void)
{
    fire(TEST_EVT_START);
    TEST_ASSERT_EQUAL_UINT16(S0, SM_GetState(s_sm));
}

void test_handler_found_at_grandparent(void)
{
    fire(TEST_EVT_STOP);
    TEST_ASSERT_EQUAL_UINT16(S0, SM_GetState(s_sm));
}

void test_depth_bound_respected_great_grandparent_not_reached(void)
{
    /* The only handler is at S0, four states up the chain from S3. */
    fire(TEST_EVT_RESET);
    TEST_ASSERT_EQUAL_UINT16(S3, SM_GetState(s_sm));
}

void test_childs_own_handler_wins_over_parents(void)
{
    fire(TEST_EVT_DATA);
    TEST_ASSERT_EQUAL_UINT16(S1, SM_GetState(s_sm));   /* S3's rule, not S2's (-> S0) */
}

void test_unhandled_event_leaves_state_unchanged(void)
{
    fire(TEST_EVT_ACK);
    TEST_ASSERT_EQUAL_UINT16(S3, SM_GetState(s_sm));
}

/* ---- Documented limit: no entry/exit for the states in between ---------- */

void test_limit_grandparent_handler_runs_no_intermediate_entry_exit(void)
{
    fire(TEST_EVT_STOP);   /* S3 -> S0, handler owned by S1; S2 is in between */

    TEST_ASSERT_EQUAL_INT(1, s_exit[S3]);    /* the CURRENT state exits */
    TEST_ASSERT_EQUAL_INT(1, s_entry[S0]);   /* the target enters */

    /* Documented limit, not a bug: UML would exit S2 and S1 as well. */
    TEST_ASSERT_EQUAL_INT(0, s_exit[S2]);
    TEST_ASSERT_EQUAL_INT(0, s_exit[S1]);
    TEST_ASSERT_EQUAL_INT(0, s_entry[S2]);
    TEST_ASSERT_EQUAL_INT(0, s_entry[S1]);
}

void test_limit_parent_handler_does_not_exit_the_owning_parent(void)
{
    fire(TEST_EVT_START);  /* S3 -> S0, handler owned by S2 */

    TEST_ASSERT_EQUAL_INT(1, s_exit[S3]);
    TEST_ASSERT_EQUAL_INT(1, s_entry[S0]);
    /* Documented limit, not a bug: the state that owns the handler is left
     * without its on_exit running. */
    TEST_ASSERT_EQUAL_INT(0, s_exit[S2]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_feature_is_on_and_depth_is_three);
    RUN_TEST(test_handler_found_at_parent);
    RUN_TEST(test_handler_found_at_grandparent);
    RUN_TEST(test_depth_bound_respected_great_grandparent_not_reached);
    RUN_TEST(test_childs_own_handler_wins_over_parents);
    RUN_TEST(test_unhandled_event_leaves_state_unchanged);
    RUN_TEST(test_limit_grandparent_handler_runs_no_intermediate_entry_exit);
    RUN_TEST(test_limit_parent_handler_does_not_exit_the_owning_parent);
    return UNITY_END();
}
