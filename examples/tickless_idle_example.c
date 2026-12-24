/**
 * @file tickless_idle_example.c
 * @brief Tickless idle with SM_GetNextDeadline (v4.2, W5 / D20a)
 *
 * The same machine is run twice for 1000 ms of simulated time:
 *
 *   1. POLLING   -- SM_Process every millisecond (the classic super-loop).
 *   2. TICKLESS  -- SM_Process only when SM_GetNextDeadline says something is
 *                   due; the time in between is spent "asleep".
 *
 * Both runs must end in the same state with the same count of handled ticks;
 * the only difference is how many times SM_Process had to run.
 *
 * The framework never sleeps on its own. Sleeping is the scheduler's decision,
 * made here in idle_until(). On hardware that function would mask interrupts,
 * program a wake-up timer for the deadline, and execute WFI through
 * SM_Platform_EnterSleep(); in this simulation "sleeping" means advancing the
 * simulated clock, because nothing else moves it.
 *
 * Machine: WAITING (200 ms state timeout) --SM_EVT_TIMEOUT--> WORKING, where a
 * periodic 100 ms time event posts EVT_TICK and WORKING counts each one.
 */

#include "sm_framework/sm_framework.h"

#include <stdio.h>

enum { STATE_WAITING = 0, STATE_WORKING = 1 };
enum { EVT_TICK = 0 };

static uint32_t ticks_counted;

static void action_count(SM_Handle_t sm, uint16_t event, uint32_t data)
{
    (void)sm; (void)event; (void)data;
    ticks_counted++;
}

static const SM_StateDesc_t states[2] = {
    /* on_entry, on_execute, on_exit, timeout_ms, min_dwell_ms
     * No on_execute anywhere: a state that polls would answer "now" to
     * SM_GetNextDeadline every time and the machine could never idle. */
    { NULL, NULL, NULL, 200U, 0U },
    { NULL, NULL, NULL,   0U, 0U },
};

static const SM_Transition_t transitions[] = {
    { STATE_WAITING, SM_EVT_TIMEOUT, STATE_WORKING, 0U, NULL, NULL },
    { STATE_WORKING, EVT_TICK,       STATE_WORKING, 0U, NULL, action_count },
};

static const SM_Config_t config = {
    .states           = states,
    .transitions      = transitions,
    .transition_count = (uint16_t)(sizeof(transitions) / sizeof(transitions[0])),
    .initial_state    = STATE_WAITING,
};

/** Wrap-safe "a is at or before b". */
static bool time_reached(uint32_t now, uint32_t target)
{
    return (uint32_t)(now - target) < 0x80000000UL;
}

/** Simulation stand-in for: arm wake-up timer, WFI, wake. */
static void sleep_until(uint32_t target)
{
    while (!time_reached(SM_Platform_GetTimeMs(), target)) {
        SM_Platform_SimTick();
    }
}

/**
 * Idle until the machine has work or `limit` is reached.
 * Returns after at most one sleep; the caller runs SM_Process again.
 */
static void idle_until(SM_Handle_t sm, uint32_t limit)
{
    uint32_t wake = 0U;

    /* Query and sleep with interrupts masked, so an ISR cannot post an event
     * between the answer and the WFI (a pending interrupt ends WFI on
     * Cortex-M even while masked). */
    SM_Platform_EnterCritical();
    bool timed = SM_GetNextDeadline(sm, &wake);
    if (!timed || !time_reached(SM_Platform_GetTimeMs(), wake)) {
        uint32_t target = (timed && time_reached(limit, wake)) ? wake : limit;
        sleep_until(target);
    }
    SM_Platform_ExitCritical();
}

static uint32_t run(bool tickless, uint16_t *final_state)
{
    static SM_Context_t ctx;
    static SM_TimeEvt_t tick_timer;
    SM_Handle_t sm = &ctx;
    uint32_t process_calls = 0U;

    ticks_counted = 0U;
    if (!SM_Init(sm, &config)) {
        printf("SM_Init failed\n");
        return 0U;
    }
    SM_TimeEvt_Init(&tick_timer, sm, (uint16_t)EVT_TICK, 0U);
    (void)SM_TimeEvt_Arm(&tick_timer, 100U, 100U);

    const uint32_t end = SM_Platform_GetTimeMs() + 1000U;

    SM_Process(sm);
    process_calls++;

    if (tickless) {
        while (!time_reached(SM_Platform_GetTimeMs(), end)) {
            idle_until(sm, end);
            SM_Process(sm);
            process_calls++;
        }
    } else {
        while (!time_reached(SM_Platform_GetTimeMs(), end)) {
            SM_Platform_SimTick();
            SM_Process(sm);
            process_calls++;
        }
    }

    (void)SM_TimeEvt_Disarm(&tick_timer);
    *final_state = SM_GetState(sm);
    return process_calls;
}

int main(void)
{
    printf("\n================================================\n");
    printf(" State Machine Framework v%s -- Tickless Idle Example\n",
           SM_FRAMEWORK_VERSION_STRING);
    printf("================================================\n\n");

    uint16_t poll_state = 0U, idle_state = 0U;

    uint32_t poll_calls = run(false, &poll_state);
    uint32_t poll_ticks = ticks_counted;
    uint32_t idle_calls = run(true, &idle_state);
    uint32_t idle_ticks = ticks_counted;

    printf("polling : %4lu SM_Process calls, %lu ticks handled, final state %u\n",
           (unsigned long)poll_calls, (unsigned long)poll_ticks, (unsigned)poll_state);
    printf("tickless: %4lu SM_Process calls, %lu ticks handled, final state %u\n",
           (unsigned long)idle_calls, (unsigned long)idle_ticks, (unsigned)idle_state);

    bool same = (poll_state == idle_state) && (poll_ticks == idle_ticks) &&
                (poll_calls != 0U) && (idle_calls != 0U);
    printf("\nBehaviour %s; tickless ran SM_Process %lu times instead of %lu.\n",
           same ? "identical" : "DIFFERS", (unsigned long)idle_calls,
           (unsigned long)poll_calls);
    printf("================================================\n\n");

    return same ? 0 : 1;
}
