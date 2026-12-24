/**
 * @file test_next_deadline.c
 * @brief SM_GetNextDeadline and SM_FEATURE_WATCHDOG (v4.2, W5 / D20a)
 *
 * SM_GetNextDeadline answers "when must SM_Process next run?" so a scheduler
 * can sleep in between. Wrong answers fail in one of two ways: too late (a
 * timer or timeout is missed while asleep) or never-idle. The cases below pin
 * each candidate source -- pending entry, on_execute, queued event, min_dwell,
 * state timeout, armed time events -- plus wrap-around and the "nothing due"
 * answer, and one end-to-end case that sleeps exactly as the answer says and
 * checks the work happened on time.
 *
 * The watchdog cases check the contract in sm_config.h: one kick per completed
 * SM_Process, none for a call that returns early.
 */
#include "unity.h"
#include "sm_framework/sm_framework.h"
#include "test_common.h"

#include <string.h>

/* ---- machine ------------------------------------------------------------ */
static void on_exec(SM_Handle_t sm) { (void)sm; }

/* S0 plain | S1 timeout 50 | S2 min_dwell 20 | S3 polls (on_execute) */
static const SM_StateDesc_t s_states[SM_STATE_COUNT] = {
    { NULL, NULL,    NULL,  0U,  0U },
    { NULL, NULL,    NULL, 50U,  0U },
    { NULL, NULL,    NULL,  0U, 20U },
    { NULL, on_exec, NULL,  0U,  0U },
};
static const SM_Transition_t s_trans[] = {
    { TEST_STATE_INIT,    TEST_EVT_START, TEST_STATE_RUNNING, 0U, NULL, NULL },
    { TEST_STATE_INIT,    TEST_EVT_STOP,  TEST_STATE_STOPPED, 0U, NULL, NULL },
    { TEST_STATE_INIT,    TEST_EVT_RESET, TEST_STATE_ERROR,   0U, NULL, NULL },
    { TEST_STATE_RUNNING, SM_EVT_TIMEOUT, TEST_STATE_INIT,    0U, NULL, NULL },
};

static SM_Config_t make_cfg(uint16_t initial)
{
    SM_Config_t c = {
        .states = s_states, .transitions = s_trans,
        .transition_count = sizeof(s_trans) / sizeof(s_trans[0]),
        .initial_state = initial,
    };
    return c;
}

static SM_Context_t s_ctx;
static SM_Handle_t  s_sm = &s_ctx;
static SM_Config_t  s_cfg;
static SM_TimeEvt_t s_te_a, s_te_b;

static void start(uint16_t initial)
{
    s_cfg = make_cfg(initial);
    TEST_ASSERT_TRUE(SM_Init(s_sm, &s_cfg));
}

static void advance(uint32_t ms)
{
    for (uint32_t i = 0U; i < ms; i++) {
        SM_Platform_SimTick();
    }
}

void setUp(void)
{
    test_sim_time_reset();
    test_assert_clear();
    test_watchdog_kicks = 0U;
    memset(&s_te_a, 0, sizeof(s_te_a));
    memset(&s_te_b, 0, sizeof(s_te_b));
}

void tearDown(void) { }

/* ---- argument and state guards ------------------------------------------ */
void test_null_and_uninitialised_return_false_and_leave_out_alone(void)
{
    uint32_t out = 0xAAAAAAAAU;
    TEST_ASSERT_FALSE(SM_GetNextDeadline(NULL, &out));
    start(TEST_STATE_INIT);
    TEST_ASSERT_FALSE(SM_GetNextDeadline(s_sm, NULL));
    SM_Context_t blank;
    memset(&blank, 0, sizeof(blank));
    TEST_ASSERT_FALSE(SM_GetNextDeadline(&blank, &out));
    TEST_ASSERT_EQUAL_HEX32(0xAAAAAAAAU, out);
}

void test_critical_lock_means_nothing_is_due(void)
{
    uint32_t out = 0xAAAAAAAAU;
    start(TEST_STATE_INIT);
    SM_Error_Report(s_sm, SM_ERROR_CRITICAL, 1U);
    TEST_ASSERT_TRUE(SM_Error_IsCriticalLock(s_sm));
    TEST_ASSERT_FALSE(SM_GetNextDeadline(s_sm, &out));
    TEST_ASSERT_EQUAL_HEX32(0xAAAAAAAAU, out);
}

/* ---- each wake-up source ------------------------------------------------ */
void test_initial_entry_pending_is_due_now(void)
{
    uint32_t out = 0U;
    start(TEST_STATE_INIT);
    advance(7U);
    TEST_ASSERT_TRUE(SM_GetNextDeadline(s_sm, &out));
    TEST_ASSERT_EQUAL_UINT32(7U, out);
}

void test_idle_machine_has_no_deadline(void)
{
    uint32_t out = 0xAAAAAAAAU;
    start(TEST_STATE_INIT);
    SM_Process(s_sm);
    TEST_ASSERT_FALSE(SM_GetNextDeadline(s_sm, &out));
    TEST_ASSERT_EQUAL_HEX32(0xAAAAAAAAU, out);
}

void test_queued_event_is_due_now(void)
{
    uint32_t out = 0U;
    start(TEST_STATE_INIT);
    SM_Process(s_sm);
    advance(3U);
    TEST_ASSERT_TRUE(SM_PostEvent(s_sm, TEST_EVT_ACK, 0U));
    TEST_ASSERT_TRUE(SM_GetNextDeadline(s_sm, &out));
    TEST_ASSERT_EQUAL_UINT32(3U, out);
}

void test_polling_state_is_always_due_now(void)
{
    uint32_t out = 0U;
    start(TEST_STATE_ERROR);          /* index 3: on_execute set */
    SM_Process(s_sm);
    advance(9U);
    TEST_ASSERT_TRUE(SM_GetNextDeadline(s_sm, &out));
    TEST_ASSERT_EQUAL_UINT32(9U, out);
}

void test_state_timeout_deadline_and_its_disappearance(void)
{
    uint32_t out = 0U;
    start(TEST_STATE_RUNNING);        /* timeout_ms = 50, entered at t=0 */
    SM_Process(s_sm);
    TEST_ASSERT_TRUE(SM_GetNextDeadline(s_sm, &out));
    TEST_ASSERT_EQUAL_UINT32(50U, out);

    advance(20U);
    TEST_ASSERT_TRUE(SM_GetNextDeadline(s_sm, &out));
    TEST_ASSERT_EQUAL_UINT32(50U, out);   /* absolute, not relative */

    advance(40U);                     /* t=60: overdue -> due now */
    TEST_ASSERT_TRUE(SM_GetNextDeadline(s_sm, &out));
    TEST_ASSERT_EQUAL_UINT32(60U, out);

    SM_Process(s_sm);                 /* posts TIMEOUT, goes to INIT */
    TEST_ASSERT_EQUAL_UINT16(TEST_STATE_INIT, SM_GetState(s_sm));
    TEST_ASSERT_FALSE(SM_GetNextDeadline(s_sm, &out));
}

void test_min_dwell_holds_a_queued_event_back(void)
{
    uint32_t out = 0U;
    start(TEST_STATE_STOPPED);        /* index 2: min_dwell_ms = 20 */
    SM_Process(s_sm);                 /* entry at t=0 */
    advance(5U);
    TEST_ASSERT_TRUE(SM_PostEvent(s_sm, TEST_EVT_ACK, 0U));
    TEST_ASSERT_TRUE(SM_GetNextDeadline(s_sm, &out));
    TEST_ASSERT_EQUAL_UINT32(20U, out);   /* entry + dwell, not "now" */
    advance(30U);
    TEST_ASSERT_TRUE(SM_GetNextDeadline(s_sm, &out));
    TEST_ASSERT_EQUAL_UINT32(35U, out);   /* dwell over: now */
}

void test_time_events_report_the_earliest_armed_one(void)
{
    uint32_t out = 0U;
    start(TEST_STATE_INIT);
    SM_Process(s_sm);
    SM_TimeEvt_Init(&s_te_a, s_sm, TEST_EVT_DATA, 0U);
    SM_TimeEvt_Init(&s_te_b, s_sm, TEST_EVT_ACK, 0U);
    TEST_ASSERT_TRUE(SM_TimeEvt_Arm(&s_te_a, 80U, 0U));
    TEST_ASSERT_TRUE(SM_TimeEvt_Arm(&s_te_b, 30U, 0U));
    TEST_ASSERT_TRUE(SM_GetNextDeadline(s_sm, &out));
    TEST_ASSERT_EQUAL_UINT32(30U, out);

    TEST_ASSERT_TRUE(SM_TimeEvt_Disarm(&s_te_b));
    TEST_ASSERT_TRUE(SM_GetNextDeadline(s_sm, &out));
    TEST_ASSERT_EQUAL_UINT32(80U, out);

    TEST_ASSERT_TRUE(SM_TimeEvt_Disarm(&s_te_a));
    TEST_ASSERT_FALSE(SM_GetNextDeadline(s_sm, &out));
}

void test_earliest_source_wins_across_timeout_and_timer(void)
{
    uint32_t out = 0U;
    start(TEST_STATE_RUNNING);        /* timeout at 50 */
    SM_Process(s_sm);
    SM_TimeEvt_Init(&s_te_a, s_sm, TEST_EVT_DATA, 0U);
    TEST_ASSERT_TRUE(SM_TimeEvt_Arm(&s_te_a, 35U, 0U));
    TEST_ASSERT_TRUE(SM_GetNextDeadline(s_sm, &out));
    TEST_ASSERT_EQUAL_UINT32(35U, out);
}

/* ---- wrap-around -------------------------------------------------------- */
void test_deadline_across_clock_wrap(void)
{
    uint32_t out = 0U;
    test_sim_time_set(0xFFFFFFF0U);
    start(TEST_STATE_INIT);
    SM_Process(s_sm);
    SM_TimeEvt_Init(&s_te_a, s_sm, TEST_EVT_DATA, 0U);
    TEST_ASSERT_TRUE(SM_TimeEvt_Arm(&s_te_a, 0x20U, 0U));
    TEST_ASSERT_TRUE(SM_GetNextDeadline(s_sm, &out));
    TEST_ASSERT_EQUAL_HEX32(0x10U, out);          /* 0xFFFFFFF0 + 0x20, wrapped */

    test_sim_time_set(0x00000015U);               /* past it, after the wrap */
    TEST_ASSERT_TRUE(SM_GetNextDeadline(s_sm, &out));
    TEST_ASSERT_EQUAL_HEX32(0x15U, out);          /* overdue -> now */
}

/* ---- sleep exactly as told ---------------------------------------------- */
void test_sleeping_to_the_answer_delivers_the_timer_on_time(void)
{
    uint32_t out = 0U;
    start(TEST_STATE_INIT);
    SM_Process(s_sm);
    SM_TimeEvt_Init(&s_te_a, s_sm, TEST_EVT_START, 0U);   /* INIT --START--> RUNNING */
    TEST_ASSERT_TRUE(SM_TimeEvt_Arm(&s_te_a, 40U, 0U));

    TEST_ASSERT_TRUE(SM_GetNextDeadline(s_sm, &out));
    TEST_ASSERT_EQUAL_UINT32(40U, out);
    while (SM_Platform_GetTimeMs() < out - 1U) {
        SM_Platform_SimTick();
    }
    SM_Process(s_sm);                                      /* one ms early */
    TEST_ASSERT_EQUAL_UINT16(TEST_STATE_INIT, SM_GetState(s_sm));
    SM_Platform_SimTick();
    SM_Process(s_sm);                                      /* exactly on it */
    TEST_ASSERT_EQUAL_UINT16(TEST_STATE_RUNNING, SM_GetState(s_sm));
}

/* ---- watchdog ----------------------------------------------------------- */
void test_watchdog_feature_is_on_in_this_build(void)
{
    TEST_ASSERT_EQUAL_UINT(1U, SM_FEATURE_WATCHDOG);
}

void test_each_completed_process_kicks_once(void)
{
    start(TEST_STATE_INIT);
    SM_Process(s_sm);
    TEST_ASSERT_EQUAL_UINT32(1U, test_watchdog_kicks);
    SM_Process(s_sm);
    SM_Process(s_sm);
    TEST_ASSERT_EQUAL_UINT32(3U, test_watchdog_kicks);
}

void test_busy_pass_still_kicks_once(void)
{
    start(TEST_STATE_INIT);
    SM_Process(s_sm);
    test_watchdog_kicks = 0U;
    TEST_ASSERT_TRUE(SM_PostEvent(s_sm, TEST_EVT_START, 0U));
    SM_Process(s_sm);                                      /* transition inside */
    TEST_ASSERT_EQUAL_UINT16(TEST_STATE_RUNNING, SM_GetState(s_sm));
    TEST_ASSERT_EQUAL_UINT32(1U, test_watchdog_kicks);
}

void test_no_kick_for_null_handle(void)
{
    /* (A zeroed, never-initialised context is not a valid SM_Process input:
     * the DIS check on it fires assertion 200 by design, so it is not used.) */
    SM_Process(NULL);
    TEST_ASSERT_EQUAL_UINT32(0U, test_watchdog_kicks);
}

void test_locked_machine_stops_feeding_the_watchdog(void)
{
    start(TEST_STATE_INIT);
    SM_Process(s_sm);
    TEST_ASSERT_EQUAL_UINT32(1U, test_watchdog_kicks);
    SM_Error_Report(s_sm, SM_ERROR_CRITICAL, 1U);
    TEST_ASSERT_TRUE(SM_Error_IsCriticalLock(s_sm));
    SM_Process(s_sm);
    SM_Process(s_sm);
    TEST_ASSERT_EQUAL_UINT32(1U, test_watchdog_kicks);     /* no further kicks */
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_null_and_uninitialised_return_false_and_leave_out_alone);
    RUN_TEST(test_critical_lock_means_nothing_is_due);
    RUN_TEST(test_initial_entry_pending_is_due_now);
    RUN_TEST(test_idle_machine_has_no_deadline);
    RUN_TEST(test_queued_event_is_due_now);
    RUN_TEST(test_polling_state_is_always_due_now);
    RUN_TEST(test_state_timeout_deadline_and_its_disappearance);
    RUN_TEST(test_min_dwell_holds_a_queued_event_back);
    RUN_TEST(test_time_events_report_the_earliest_armed_one);
    RUN_TEST(test_earliest_source_wins_across_timeout_and_timer);
    RUN_TEST(test_deadline_across_clock_wrap);
    RUN_TEST(test_sleeping_to_the_answer_delivers_the_timer_on_time);
    RUN_TEST(test_watchdog_feature_is_on_in_this_build);
    RUN_TEST(test_each_completed_process_kicks_once);
    RUN_TEST(test_busy_pass_still_kicks_once);
    RUN_TEST(test_no_kick_for_null_handle);
    RUN_TEST(test_locked_machine_stops_feeding_the_watchdog);
    return UNITY_END();
}
