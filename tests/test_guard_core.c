/*
 * test_guard_core.c - host-side tests for the pure C cycle engine.
 * Plain C, no framework: every check returns a failure line on violation.
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "UGGuardCore.h"

static int failures = 0;

static void set_timezone(const char *tz)
{
    setenv("TZ", tz, 1);
    tzset();
}

/* Local wall-clock epoch under the timezone currently selected by set_timezone. */
static long long local_epoch(int year, int month, int day, int hour, int minute)
{
    struct tm tmValue;
    time_t result;

    memset(&tmValue, 0, sizeof tmValue);
    tmValue.tm_year = year - 1900;
    tmValue.tm_mon = month - 1;
    tmValue.tm_mday = day;
    tmValue.tm_hour = hour;
    tmValue.tm_min = minute;
    tmValue.tm_sec = 0;
    tmValue.tm_isdst = -1;
    result = mktime(&tmValue);
    return (long long)result;
}

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);\
            failures++;                                                         \
            return;                                                             \
        }                                                                       \
    } while (0)

/* Feeds one tick per simulated second so the per-tick credit cap never hides
 * a behaviour under test. Returns the OR of all events produced. */
static int advance(UGState *state, long long *now, long long seconds,
                   int screenOn, int unlocked)
{
    long long index;
    int events = UGEventNone;
    for (index = 0; index < seconds; index++) {
        *now += 1;
        events |= ug_tick(state, *now, screenOn, unlocked);
    }
    return events;
}

static void test_full_cycle_wrap(void)
{
    UGState state;
    long long now = 1000000;
    int events;

    ug_state_defaults(&state, now);
    CHECK(state.enabled == 1);
    CHECK(state.phase == UGPhaseUsage);
    CHECK(state.remaining == 20 * 60);

    events = advance(&state, &now, 1199, 1, 1);
    CHECK(events == UGEventNone);
    CHECK(state.phase == UGPhaseUsage);
    CHECK(state.remaining == 1);

    events = advance(&state, &now, 1, 1, 1);
    CHECK(events == UGEventBreakBegan);
    CHECK(state.phase == UGPhaseBreak);
    CHECK(state.remaining == 30 * 60);
    CHECK(ug_is_locked(&state, now));

    /* The screen being on during a break must not shorten it. */
    events = advance(&state, &now, 300, 1, 1);
    CHECK(events == UGEventNone);
    CHECK(state.remaining == 30 * 60 - 300);
    CHECK(ug_is_locked(&state, now));

    now += 30 * 60 - 300;
    events = ug_tick(&state, now, 1, 1);
    CHECK(events == UGEventBreakEnded);
    CHECK(state.phase == UGPhaseUsage);
    CHECK(state.remaining == 20 * 60);
    CHECK(!ug_is_locked(&state, now));

    /* A second full loop still works. */
    events = advance(&state, &now, 20 * 60, 1, 1) |
             advance(&state, &now, 30 * 60, 0, 0);
    CHECK((events & UGEventBreakBegan) != 0);
    CHECK((events & UGEventBreakEnded) != 0);
    CHECK(state.phase == UGPhaseUsage);
    CHECK(state.remaining == 20 * 60);
}

static void test_usage_gating(void)
{
    UGState state;
    long long now = 2000000;

    /* Idle wall time (screen off or locked) is credited at the recovery
     * factor, but the allowance starts full, so nothing changes here; usage
     * only accrues while the device is active. */
    ug_state_defaults(&state, now);

    advance(&state, &now, 300, 0, 1); /* screen off */
    CHECK(state.remaining == 20 * 60);
    CHECK(state.lastWall == now);

    advance(&state, &now, 300, 1, 0); /* locked */
    CHECK(state.remaining == 20 * 60);
    CHECK(state.lastWall == now);

    advance(&state, &now, 300, 0, 0); /* screen off and locked */
    CHECK(state.remaining == 20 * 60);

    ug_set_enabled(&state, 0, now);
    advance(&state, &now, 300, 1, 1); /* tweak disabled */
    CHECK(state.remaining == 20 * 60);
    CHECK(state.lastWall == now);

    ug_set_enabled(&state, 1, now);
    advance(&state, &now, 10, 1, 1);
    CHECK(state.remaining == 20 * 60 - 10);
}

static void test_override_pause_resume(void)
{
    UGState state;
    UGState breaking;
    long long now = 3000000;
    int events;

    ug_state_defaults(&state, now);
    advance(&state, &now, 100, 1, 1);
    CHECK(state.remaining == 20 * 60 - 100);

    ug_pause(&state, now, 15);
    CHECK(ug_is_overridden(&state, now));
    CHECK(ug_override_remaining(&state, now) == 15 * 60);

    events = advance(&state, &now, 60, 1, 1);
    CHECK(events == UGEventNone);
    CHECK(state.remaining == 20 * 60 - 100); /* frozen while overridden */
    CHECK(ug_override_remaining(&state, now) == 14 * 60);

    events = advance(&state, &now, 14 * 60, 1, 1);
    CHECK(events == UGEventOverrideEnded);
    CHECK(!ug_is_overridden(&state, now));
    CHECK(state.remaining == 20 * 60 - 100); /* resumes exactly where paused */

    advance(&state, &now, 10, 1, 1);
    CHECK(state.remaining == 20 * 60 - 110);

    /* Override also hides a running break and freezes its countdown. */
    ug_state_defaults(&breaking, now);
    ug_start_break(&breaking, now);
    CHECK(ug_is_locked(&breaking, now));
    ug_pause(&breaking, now, 30);
    CHECK(!ug_is_locked(&breaking, now));
    CHECK(ug_override_remaining(&breaking, now) == 30 * 60);
    advance(&breaking, &now, 30 * 60, 0, 0);
    /* The shared clock advanced past the override; the break must still be
     * at its full duration because nothing was consumed while paused. */
    CHECK(breaking.remaining == 30 * 60);
    CHECK(ug_is_locked(&breaking, now));
}

static void test_resume_clears_pause(void)
{
    UGState state;
    long long now = 3100000;

    ug_state_defaults(&state, now);
    advance(&state, &now, 100, 1, 1);
    CHECK(state.remaining == 20 * 60 - 100);

    ug_pause(&state, now, 30);
    CHECK(state.overrideUntil == now + 30 * 60);
    CHECK(ug_is_overridden(&state, now));

    advance(&state, &now, 10 * 60, 1, 1);
    CHECK(state.remaining == 20 * 60 - 100); /* frozen by the pause */
    CHECK(ug_is_overridden(&state, now));

    ug_resume(&state, now);
    CHECK(state.overrideUntil == 0);
    CHECK(!ug_is_overridden(&state, now));
    CHECK(ug_override_remaining(&state, now) == 0);
    CHECK(state.phase == UGPhaseUsage);
    CHECK(state.remaining == 20 * 60 - 100); /* resume credits no downtime */

    advance(&state, &now, 5, 1, 1);
    CHECK(state.remaining == 20 * 60 - 105); /* usage accrues normally again */

    /* Clearing an already cleared pause is harmless. */
    ug_resume(&state, now);
    CHECK(state.overrideUntil == 0);
    CHECK(state.remaining == 20 * 60 - 105);
}

/*
 * A resume that arrives while a break is paused must re-anchor the cycle: the
 * parent action works on a disk snapshot whose lastWall can be a minute old, so
 * without the anchor the first tick would subtract the whole pause from the
 * break. The timer is deliberately not advanced tick by tick here.
 */
static void test_resume_during_break_does_not_spend_the_pause(void)
{
    UGState state;
    long long now = 3300000;
    long long resumeWall;

    ug_state_defaults(&state, now);
    ug_start_break(&state, now);
    advance(&state, &now, 60, 1, 1);
    CHECK(state.phase == UGPhaseBreak);
    CHECK(state.remaining == 30 * 60 - 60);

    ug_pause(&state, now, 10);
    CHECK(!ug_is_locked(&state, now));

    /* The pause lasts five minutes and no tick runs meanwhile: this is the
     * stale snapshot a Settings-side resume actually sees. */
    now += 5 * 60;
    CHECK(state.remaining == 30 * 60 - 60);

    resumeWall = now;
    ug_resume(&state, now);
    CHECK(state.overrideUntil == 0);
    CHECK(state.lastWall == resumeWall);
    CHECK(ug_is_locked(&state, now));

    /* One second of real time costs exactly one second of the break. */
    now = resumeWall + 1;
    CHECK(ug_tick(&state, now, 1, 1) == UGEventNone);
    CHECK(state.remaining == 30 * 60 - 60 - 1);
    CHECK(ug_is_locked(&state, now));
}

static void test_resume_without_pause_changes_nothing(void)
{
    UGState state;
    UGState before;
    long long now = 3200000;

    ug_state_defaults(&state, now);
    advance(&state, &now, 30, 1, 1);
    before = state;

    ug_resume(&state, now);

    CHECK(state.enabled == before.enabled);
    CHECK(state.phase == before.phase);
    CHECK(state.usageMinutes == before.usageMinutes);
    CHECK(state.breakMinutes == before.breakMinutes);
    CHECK(state.remaining == before.remaining);
    CHECK(state.lastWall == before.lastWall);
    CHECK(state.overrideUntil == 0);
    CHECK(before.overrideUntil == 0);
}

static void test_reset_and_start_break(void)
{
    UGState state;
    long long now = 4000000;

    ug_state_defaults(&state, now);
    advance(&state, &now, 500, 1, 1);
    CHECK(state.remaining == 20 * 60 - 500);

    ug_reset(&state, now);
    CHECK(state.phase == UGPhaseUsage);
    CHECK(state.remaining == 20 * 60);
    CHECK(state.overrideUntil == 0);
    CHECK(!ug_is_locked(&state, now));

    ug_start_break(&state, now);
    CHECK(state.phase == UGPhaseBreak);
    CHECK(state.remaining == 30 * 60);
    CHECK(ug_is_locked(&state, now));

    ug_reset(&state, now);
    CHECK(state.phase == UGPhaseUsage);
    CHECK(state.remaining == 20 * 60);
    CHECK(!ug_is_locked(&state, now));
}

static void test_clock_jumps(void)
{
    UGState state;
    long long now = 5000000;
    long long jumped;

    /* At 1 Hz the per-tick credit must stay small enough that a resumed phone
     * cannot be handed a free minute. */
    CHECK(UG_MAX_CREDIT_SECONDS <= 2);

    ug_state_defaults(&state, now);

    jumped = now + 100000;
    ug_tick(&state, jumped, 1, 1);
    CHECK(state.remaining == 20 * 60 - UG_MAX_CREDIT_SECONDS);
    now = jumped;

    now += 1;
    ug_tick(&state, now, 1, 1);
    CHECK(state.remaining == 20 * 60 - UG_MAX_CREDIT_SECONDS - 1);

    /* Clock stepped backwards: nothing is credited and time restarts now. */
    now -= 5000;
    ug_tick(&state, now, 1, 1);
    CHECK(state.remaining == 20 * 60 - UG_MAX_CREDIT_SECONDS - 1);
    CHECK(state.lastWall == now);

    advance(&state, &now, 10, 1, 1);
    CHECK(state.remaining == 20 * 60 - UG_MAX_CREDIT_SECONDS - 11);

    /* A huge forward jump during a break ends it without overflowing. */
    ug_start_break(&state, now);
    jumped = now + 999999;
    ug_tick(&state, jumped, 1, 1);
    CHECK(state.phase == UGPhaseUsage);
    CHECK(state.remaining == 20 * 60);
    now = jumped;
    ug_tick(&state, now + 1, 1, 1);
    CHECK(state.remaining == 20 * 60 - 1);
}

/* Regression: a parent override must expire at its exact wall-clock end, so
 * the break it paused still ends on time. The old engine rewound the clock to
 * "now" on expiry and handed out a brand new break countdown. */
static void test_override_expiry_keeps_real_time(void)
{
    UGState state;
    long long now = 5500000;
    int events;

    ug_state_defaults(&state, now);
    ug_start_break(&state, now);
    ug_pause(&state, now, 15);
    CHECK(!ug_is_locked(&state, now));

    /* 15 min override + 30 min break + 90 min extra, in one tick. */
    now += 15 * 60 + 30 * 60 + 90 * 60;
    events = ug_tick(&state, now, 0, 0);
    CHECK((events & UGEventOverrideEnded) != 0);
    CHECK((events & UGEventBreakEnded) != 0);
    CHECK(state.phase == UGPhaseUsage);
    CHECK(state.remaining == 20 * 60);
    CHECK(!ug_is_locked(&state, now));

    /* Same clock after a restart: the break fell due while the tweak was down
     * and must not restart from a full countdown. */
    ug_state_defaults(&state, now);
    ug_start_break(&state, now);
    ug_pause(&state, now, 15);
    ug_state_startup(&state, now + 7200);
    events = ug_tick(&state, now + 7200, 0, 0);
    CHECK((events & UGEventOverrideEnded) != 0);
    CHECK(state.phase == UGPhaseUsage);
    CHECK(state.remaining == 20 * 60);

    /* Override expiring during a usage phase credits only the time after it,
     * still bounded by the per-tick credit cap. */
    ug_state_defaults(&state, now);
    advance(&state, &now, 100, 1, 1);
    ug_pause(&state, now, 15);
    now += 15 * 60 + 10;
    events = ug_tick(&state, now, 1, 1);
    CHECK((events & UGEventOverrideEnded) != 0);
    CHECK(state.remaining == 20 * 60 - 100 - UG_MAX_CREDIT_SECONDS);
}

/* Regression: setting the clock back must not extend an override. */
static void test_backward_clock_does_not_extend_override(void)
{
    UGState state;
    long long now = 1700000000; /* realistic wall clock, a year back stays > 0 */

    ug_state_defaults(&state, now);
    advance(&state, &now, 60, 1, 1);
    ug_pause(&state, now, 15);
    CHECK(ug_override_remaining(&state, now) == 15 * 60);

    /* The overlay is hidden during an override, so the child can reach
     * Settings and set the clock back a year. The override keeps the quarter
     * of an hour it had left; it is not re-anchored a year into the future. */
    now -= 365LL * 24 * 60 * 60;
    ug_tick(&state, now, 1, 1);
    CHECK(ug_is_overridden(&state, now));
    CHECK(ug_override_remaining(&state, now) == 15 * 60);

    /* Once those 15 minutes of the *new* clock pass, usage resumes: the year
     * the child wound back buys nothing. */
    advance(&state, &now, 15 * 60 + 600, 1, 1);
    CHECK(!ug_is_overridden(&state, now));
    CHECK(state.remaining == 20 * 60 - 60 - 600);

    /* A smaller backward jump is handled the same way: 15 minutes stay 15
     * minutes instead of growing to 20. */
    ug_pause(&state, now, 15);
    now -= 300;
    ug_tick(&state, now, 1, 1);
    CHECK(ug_override_remaining(&state, now) == 15 * 60);
    CHECK(state.lastWall == now);
}

static void test_rollback_before_restart_keeps_pause(void)
{
    UGState paused;
    UGState restored;
    char buffer[UG_STATE_BUFFER_SIZE];
    long long now = 1700000000;
    long long back;
    long long left;

    /* Parent pauses during a usage phase with 15 minutes on the clock. */
    ug_state_defaults(&paused, now);
    paused.remaining = 20 * 60 - 100;
    ug_pause(&paused, now, 15);
    CHECK(ug_override_remaining(&paused, now) == 900);

    /* The forced write lands before the child touches the clock. */
    CHECK(ug_tick(&paused, now, 1, 1) == UGEventNone);
    CHECK(ug_serialize(&paused, buffer, sizeof buffer) > 0);
    CHECK(strstr(buffer, "ovr=1700000900;") != NULL);
    CHECK(strstr(buffer, "last=1700000000;") != NULL);

    /* The clock is wound back a year and the device reboots without locking
     * first. The stale string is loaded, so the pause must keep the 900 s it
     * had left instead of stretching to the 240-minute clamp. */
    back = now - 365LL * 24 * 60 * 60;
    ug_state_defaults(&restored, back);
    CHECK(ug_deserialize(&restored, buffer, back) == 1);
    CHECK(restored.overrideUntil == now + 900);

    ug_state_startup(&restored, back);
    left = ug_override_remaining(&restored, back);
    CHECK(left == 900);
    CHECK(left <= (long long)UG_MAX_MINUTES * 60LL);
    CHECK(restored.remaining == 20 * 60 - 100);

    /* The re-anchored pause still freezes usage, and only the pause elapses. */
    CHECK(ug_is_overridden(&restored, back + 100));
    CHECK(ug_tick(&restored, back + 100, 1, 1) == UGEventNone);
    CHECK(restored.remaining == 20 * 60 - 100);
    CHECK(!ug_is_locked(&restored, back + 100));

    /* The startup re-anchor on its own: a stale in-memory lastWall must not
     * turn the leftover pause into a year either. */
    {
        UGState stale;

        ug_state_defaults(&stale, now);
        stale.remaining = 20 * 60 - 100;
        ug_pause(&stale, now, 15);
        CHECK(ug_tick(&stale, now, 1, 1) == UGEventNone);
        ug_state_startup(&stale, back);
        CHECK(ug_override_remaining(&stale, back) == 900);
        CHECK(stale.remaining == 20 * 60 - 100);
    }
}

static void test_rollback_clamp_uses_saved_clock(void)
{
    UGState state;
    long long now = 1700000000;
    long long back = now - 365LL * 24 * 60 * 60;

    /* The longest grant is capped relative to the clock the file was written
     * under, never relative to the rolled-back clock that reads it. */
    ug_state_defaults(&state, back);
    CHECK(ug_deserialize(&state,
                         "v=1;enabled=1;phase=0;usage=20;brk=30;rem=1100;"
                         "last=1700000100;ovr=999999999999;",
                         back) == 1);
    CHECK(state.overrideUntil ==
          1700000100 + (long long)UG_MAX_MINUTES * 60LL);
    /* Measured from the writer's clock, not from the rolled-back `now`. */
    CHECK(state.overrideUntil != now + (long long)UG_MAX_MINUTES * 60LL);
}

/* Regression: the 1 Hz timer stops while the phone sleeps; the first tick
 * after wake must not credit the whole sleep (or a free minute of it). */
static void test_sleep_does_not_credit_usage(void)
{
    UGState state;
    long long now = 5700000;

    ug_state_defaults(&state, now);
    advance(&state, &now, 100, 1, 1);
    CHECK(state.remaining == 20 * 60 - 100);

    now += 3600; /* asleep for an hour, one tick on wake */
    ug_tick(&state, now, 1, 1);
    CHECK(state.remaining == 20 * 60 - 100 - 2);

    now += 30; /* a late timer tick is bounded the same way */
    ug_tick(&state, now, 1, 1);
    CHECK(state.remaining == 20 * 60 - 100 - 4);
}

/* Regression: the 1 Hz timer stops while the device sleeps. Reactivation must
 * not spend the inactive gap as active usage; the gap is credited at the
 * recovery factor instead (nothing here, since the allowance is already full),
 * and only the following active second costs usage. */
static void test_reactivation_credits_no_free_usage(void)
{
    UGState state;
    long long now = 9400000;

    /* Locked-but-awake gap: 1 Hz idle ticks credit the gap at the factor
     * (nothing at a full allowance), then the reactivation re-anchor must
     * leave exactly the following second to count. */
    ug_state_defaults(&state, now);
    state.remaining = 1200;
    advance(&state, &now, 3600, 0, 0);
    CHECK(state.remaining == 1200);

    ug_recover_idle_and_rebase(&state, now);
    CHECK(state.lastWall == now);

    now += 1;
    CHECK(ug_tick(&state, now, 1, 1) == UGEventNone);
    CHECK(state.remaining == 1199); /* exactly 1 s, not 2 or 3 */

    /* Sleep gap: no ticks ran at all. The re-anchor credits the gap at the
     * factor (nothing: full allowance) and still leaves the first awake
     * second to cost exactly one second. */
    ug_state_defaults(&state, 9500000);
    state.remaining = 1200;
    now = 9503600;
    ug_recover_idle_and_rebase(&state, now);
    now += 1;
    CHECK(ug_tick(&state, now, 1, 1) == UGEventNone);
    CHECK(state.remaining == 1199);

    /* Without the re-anchor the same reactivation spends the gap as active
     * usage, bounded only by the per-tick credit cap. */
    ug_state_defaults(&state, 9600000);
    state.remaining = 1200;
    now = 9603600; /* woke up, no tick while asleep */
    now += 1;
    ug_tick(&state, now, 1, 1);
    CHECK(state.remaining == 1200 - UG_MAX_CREDIT_SECONDS);

    /* A break elapses in real time, so the re-anchor must not touch it. */
    ug_state_defaults(&state, 9700000);
    ug_start_break(&state, 9700000);
    ug_recover_idle_and_rebase(&state, 9700010);
    CHECK(state.lastWall == 9700000);
    CHECK(state.remaining == 30 * 60);
}

static void test_startup_restore(void)
{
    UGState state;
    long long now = 6000000;

    /* Interrupted usage phase: downtime is not credited. */
    ug_state_defaults(&state, now);
    state.remaining = 600;
    state.lastWall = now - 3600;
    ug_state_startup(&state, now);
    ug_tick(&state, now, 1, 1);
    CHECK(state.remaining == 600);
    CHECK(state.lastWall == now);

    /* Interrupted break: real elapsed time is applied. */
    ug_state_defaults(&state, now);
    state.phase = UGPhaseBreak;
    state.remaining = 30 * 60;
    state.lastWall = now - 3600;
    ug_state_startup(&state, now);
    ug_tick(&state, now, 0, 0);
    CHECK(state.phase == UGPhaseUsage);
    CHECK(state.remaining == 20 * 60);

    /* Partially elapsed break keeps the remainder left at the last tick. */
    ug_state_defaults(&state, now);
    state.phase = UGPhaseBreak;
    state.remaining = 1800;
    state.lastWall = now - 600;
    ug_state_startup(&state, now);
    ug_tick(&state, now, 0, 0);
    CHECK(state.phase == UGPhaseBreak);
    CHECK(state.remaining == 1200);
}

static void test_serialization_round_trip(void)
{
    UGState original;
    UGState restored;
    char buffer[UG_STATE_BUFFER_SIZE];
    char small[8];
    size_t length;

    memset(&original, 0, sizeof original);
    ug_state_defaults(&original, 7000000);
    original.phase = UGPhaseBreak;
    original.usageMinutes = 25;
    original.breakMinutes = 45;
    original.remaining = 777;
    original.lastWall = 7000123;
    original.overrideUntil = 7000999;

    length = ug_serialize(&original, buffer, sizeof buffer);
    CHECK(length > 0);
    CHECK(length < UG_STATE_BUFFER_SIZE);
    CHECK(strlen(buffer) == length);
    CHECK(strstr(buffer, "v=1;") == buffer);

    memset(&restored, 0, sizeof restored);
    CHECK(ug_deserialize(&restored, buffer, 7000500) == 1);
    CHECK(restored.enabled == original.enabled);
    CHECK(restored.phase == original.phase);
    CHECK(restored.usageMinutes == original.usageMinutes);
    CHECK(restored.breakMinutes == original.breakMinutes);
    CHECK(restored.remaining == original.remaining);
    CHECK(restored.lastWall == original.lastWall);
    CHECK(restored.overrideUntil == original.overrideUntil);

    /* Same bytes again: serialization is deterministic. */
    {
        char again[UG_STATE_BUFFER_SIZE];
        CHECK(ug_serialize(&restored, again, sizeof again) == length);
        CHECK(memcmp(buffer, again, length) == 0);
    }

    /* Buffer accounting and corrupt input. */
    CHECK(ug_serialize(&original, small, sizeof small) == 0);
    CHECK(small[0] == '\0');
    CHECK(ug_serialize(&original, buffer, 0) == 0);
    CHECK(ug_serialize(NULL, buffer, sizeof buffer) == 0);

    ug_state_defaults(&restored, 8000000);
    CHECK(ug_deserialize(&restored, "", 8000000) == 0);
    CHECK(ug_deserialize(&restored, "garbage", 8000000) == 0);
    CHECK(ug_deserialize(&restored, "enabled=1;phase=0;", 8000000) == 0);
    CHECK(ug_deserialize(&restored, "v=2;enabled=1;", 8000000) == 0);
    CHECK(ug_deserialize(&restored, "v=1;phase=9;", 8000000) == 0);
    CHECK(ug_deserialize(&restored, "v=1;enabled=0;phase=1;usage=20;brk=30;", 8000000) == 1);
    CHECK(restored.enabled == 0);
    CHECK(restored.phase == UGPhaseBreak);
    CHECK(restored.remaining == 20 * 60); /* clamped to the break allowance */

    /* Unknown keys (including non-numeric ones) are skipped. */
    ug_state_defaults(&restored, 9000000);
    restored.usageMinutes = 33;
    CHECK(ug_deserialize(&restored, "v=1;future=hello;enabled=1;", 9000000) == 1);
    CHECK(restored.usageMinutes == 33);
    CHECK(restored.enabled == 1);

    /* Missing keys keep the caller's existing values. */
    ug_state_defaults(&restored, 9000000);
    restored.usageMinutes = 33;
    CHECK(ug_deserialize(&restored, "v=1;enabled=1;", 9000000) == 1);
    CHECK(restored.usageMinutes == 33);
    CHECK(restored.breakMinutes == 30);

    /* Out-of-range values are clamped, never trusted. */
    CHECK(ug_deserialize(&restored, "v=1;usage=0;brk=9999;", 9000000) == 1);
    CHECK(restored.usageMinutes == UG_MIN_MINUTES);
    CHECK(restored.breakMinutes == UG_MAX_MINUTES);

    /* A persisted override is capped at the longest pause a parent can grant. */
    CHECK(ug_deserialize(&restored, "v=1;ovr=999999999999;", 9000000) == 1);
    CHECK(restored.overrideUntil == 9000000 + (long long)UG_MAX_MINUTES * 60LL);
}

static void test_duration_changes(void)
{
    UGState state;
    long long now = 9100000;
    int events;

    ug_state_defaults(&state, now);
    CHECK(state.remaining == 1200);
    ug_set_usage_minutes(&state, 10);
    CHECK(state.remaining == 600);
    ug_set_usage_minutes(&state, 30);
    CHECK(state.remaining == 600); /* raising the limit does not re-credit */
    CHECK(state.usageMinutes == 30);

    ug_set_usage_minutes(&state, 0);
    CHECK(state.usageMinutes == UG_MIN_MINUTES);
    CHECK(state.remaining == 60); /* clamped to the new one-minute allowance */
    ug_set_usage_minutes(&state, 1000);
    CHECK(state.usageMinutes == UG_MAX_MINUTES);
    ug_set_usage_minutes(&state, 20);
    CHECK(state.usageMinutes == 20);

    ug_start_break(&state, now);
    CHECK(state.remaining == 30 * 60);
    ug_set_break_minutes(&state, 25);
    CHECK(state.remaining == 25 * 60);
    ug_set_break_minutes(&state, 60);
    CHECK(state.remaining == 25 * 60);
    CHECK(state.breakMinutes == 60);

    /* The next break uses the configured (not the previous) duration. */
    now += 25 * 60;
    events = ug_tick(&state, now, 1, 1);
    CHECK(events == UGEventBreakEnded);
    CHECK(state.phase == UGPhaseUsage);
    CHECK(state.remaining == 20 * 60);

    events = advance(&state, &now, 20 * 60, 1, 1);
    CHECK(events == UGEventBreakBegan);
    CHECK(state.remaining == 60 * 60);
}

static void test_disabled_break_freeze(void)
{
    UGState state;
    long long now = 9200000;

    ug_state_defaults(&state, now);
    ug_start_break(&state, now);
    ug_set_enabled(&state, 0, now);
    CHECK(!ug_is_locked(&state, now));

    advance(&state, &now, 100, 1, 1);
    CHECK(state.remaining == 30 * 60); /* break frozen while disabled */
    CHECK(!ug_is_locked(&state, now));

    ug_set_enabled(&state, 1, now);
    advance(&state, &now, 10, 1, 1);
    CHECK(state.remaining == 30 * 60 - 10);
    CHECK(ug_is_locked(&state, now));
}

static void test_override_helpers(void)
{
    UGState state;
    long long now = 9300000;

    ug_state_defaults(&state, now);
    CHECK(!ug_is_overridden(&state, now));
    CHECK(ug_override_remaining(&state, now) == 0);

    ug_pause(&state, now, 1);
    CHECK(ug_override_remaining(&state, now) == 60);
    CHECK(ug_is_overridden(&state, now));

    /* The helper reports zero exactly when the override is over. */
    now += 60;
    CHECK(!ug_is_overridden(&state, now));
    CHECK(ug_override_remaining(&state, now) == 0);

    advance(&state, &now, 5, 1, 1);
    CHECK(state.remaining == 20 * 60 - 5);
}

static void test_mmss_formatting(void)
{
    char buffer[16];
    char small[4];

    CHECK(ug_format_mmss(0, buffer, sizeof buffer) == 5);
    CHECK(strcmp(buffer, "00:00") == 0);
    CHECK(ug_format_mmss(59, buffer, sizeof buffer) == 5);
    CHECK(strcmp(buffer, "00:59") == 0);
    CHECK(ug_format_mmss(60, buffer, sizeof buffer) == 5);
    CHECK(strcmp(buffer, "01:00") == 0);
    CHECK(ug_format_mmss(1200, buffer, sizeof buffer) == 5);
    CHECK(strcmp(buffer, "20:00") == 0);
    CHECK(ug_format_mmss(3599, buffer, sizeof buffer) == 5);
    CHECK(strcmp(buffer, "59:59") == 0);
    CHECK(ug_format_mmss(14400, buffer, sizeof buffer) == 6);
    CHECK(strcmp(buffer, "240:00") == 0);
    CHECK(ug_format_mmss(-5, buffer, sizeof buffer) == 5);
    CHECK(strcmp(buffer, "00:00") == 0);
    CHECK(ug_format_mmss(1200, small, sizeof small) == 0);
    CHECK(small[0] == '\0');
    CHECK(ug_format_mmss(1200, buffer, 0) == 0);
}

static void test_idle_recovery_ratio(void)
{
    UGState state;
    long long now = 10000000;

    ug_state_defaults(&state, now);
    ug_set_usage_minutes(&state, 30);
    ug_reset(&state, now);
    CHECK(state.recoverTenths == UG_RECOVER_DEFAULT_TENTHS);
    CHECK(state.remaining == 30 * 60);

    /* 20 min of use, then 40 idle min at ×2.0 restores the full allowance. */
    advance(&state, &now, 20 * 60, 1, 1);
    CHECK(state.remaining == 10 * 60);
    advance(&state, &now, 40 * 60, 0, 0);
    CHECK(state.remaining == 30 * 60);

    /* 39 idle min leaves a 30 s deficit. */
    advance(&state, &now, 20 * 60, 1, 1);
    CHECK(state.remaining == 10 * 60);
    advance(&state, &now, 39 * 60, 0, 0);
    CHECK(state.remaining == 30 * 60 - 30);

    /* ×1.0: 20 idle min return the 20 used minutes. */
    ug_set_recover_tenths(&state, UG_RECOVER_MIN_TENTHS);
    ug_reset(&state, now);
    advance(&state, &now, 20 * 60, 1, 1);
    CHECK(state.remaining == 10 * 60);
    advance(&state, &now, 20 * 60, 0, 0);
    CHECK(state.remaining == 30 * 60);
}

static void test_idle_recovery_fractional(void)
{
    UGState state;
    long long now = 10100000;

    ug_state_defaults(&state, now);
    state.remaining = 600;
    ug_set_recover_tenths(&state, 15); /* ×1.5 */

    /* 90 idle seconds at 1 Hz: exactly 60 s credited, no lost fraction. */
    advance(&state, &now, 90, 0, 0);
    CHECK(state.remaining == 660);
    CHECK(state.idleTenths == 0);

    /* One more idle second banks 10 tenths instead of being discarded. */
    advance(&state, &now, 1, 0, 0);
    CHECK(state.remaining == 660);
    CHECK(state.idleTenths == 10);

    /* Two more make 30 tenths = two whole seconds at ×1.5. */
    advance(&state, &now, 2, 0, 0);
    CHECK(state.remaining == 662);
    CHECK(state.idleTenths == 0);

    /* ×5.0: one credit second per five idle seconds. */
    ug_set_recover_tenths(&state, UG_RECOVER_MAX_TENTHS);
    advance(&state, &now, 5, 0, 0);
    CHECK(state.remaining == 663);
    advance(&state, &now, 10, 0, 0);
    CHECK(state.remaining == 665);
}

static void test_idle_recovery_cap(void)
{
    UGState state;
    long long now = 10200000;

    ug_state_defaults(&state, now);
    state.idleTenths = 7;

    /* Full allowance: idle does nothing and clears the accumulator. */
    advance(&state, &now, 1, 0, 0);
    CHECK(state.remaining == 20 * 60);
    CHECK(state.idleTenths == 0);

    /* A very long idle clamps to full, never above it. */
    state.remaining = 600;
    now += 3LL * 24 * 60 * 60;
    CHECK(ug_tick(&state, now, 0, 0) == UGEventNone);
    CHECK(state.remaining == 20 * 60);
    CHECK(state.idleTenths == 0);

    /* Even an absurd gap cannot overflow the allowance. */
    state.remaining = 600;
    now += 1000000000LL;
    ug_tick(&state, now, 0, 0);
    CHECK(state.remaining == 20 * 60);
    CHECK(state.idleTenths == 0);
}

static void test_idle_recovery_scope(void)
{
    UGState state;
    long long now = 10300000;

    /* Break phase: idle does not refill; the break still elapses. */
    ug_state_defaults(&state, now);
    ug_start_break(&state, now);
    advance(&state, &now, 60, 0, 0);
    CHECK(state.remaining == 30 * 60 - 60);
    CHECK(state.idleTenths == 0);

    /* Disabled: neither usage nor recovery, and the banked fraction clears. */
    ug_state_defaults(&state, now);
    state.remaining = 600;
    state.idleTenths = 12;
    ug_set_enabled(&state, 0, now);
    CHECK(state.idleTenths == 0);
    advance(&state, &now, 60, 0, 0);
    CHECK(state.remaining == 600);

    /* Active pause: the whole cycle is frozen, so no credit either. */
    ug_state_defaults(&state, now);
    state.remaining = 600;
    ug_pause(&state, now, 1);
    {
        long long pauseEnd = state.overrideUntil;

        advance(&state, &now, 60, 0, 0);
        CHECK(state.remaining == 600);
        CHECK(state.idleTenths == 0);

        /* After the pause expires, only time after overrideUntil counts. */
        now = pauseEnd + 100;
    }
    ug_tick(&state, now, 0, 0);
    CHECK(state.remaining == 600 + 50); /* 100 idle s / 2.0 */
    CHECK(state.idleTenths == 0);

    /* Every spec-required boundary clears a banked fraction. */
    ug_state_defaults(&state, now);
    state.idleTenths = 30;
    state.remaining = 1;
    CHECK(ug_tick(&state, ++now, 1, 1) == UGEventBreakBegan);
    CHECK(state.idleTenths == 0);

    state.idleTenths = 49;
    ug_start_break(&state, now);
    CHECK(state.idleTenths == 0);

    state.idleTenths = 49;
    ug_reset(&state, now);
    CHECK(state.idleTenths == 0);

    /* Lowering the factor bounds the bank, matching a reload. */
    state.idleTenths = 49;
    ug_set_recover_tenths(&state, 10);
    CHECK(state.recoverTenths == 10);
    CHECK(state.idleTenths == 10);
}

static void test_idle_recovery_reactivation(void)
{
    UGState state;
    long long now = 10400000;

    /* A sleep gap is credited once, at the factor. */
    ug_state_defaults(&state, now);
    state.remaining = 600;
    now += 600;
    ug_recover_idle_and_rebase(&state, now);
    CHECK(state.remaining == 900);
    CHECK(state.lastWall == now);

    /* Calling again at the same instant must not credit twice. */
    ug_recover_idle_and_rebase(&state, now);
    CHECK(state.remaining == 900);

    /* Breaks keep their anchor: they elapse in real time. */
    ug_state_defaults(&state, now);
    ug_start_break(&state, now);
    ug_recover_idle_and_rebase(&state, now + 10);
    CHECK(state.lastWall == now);
    CHECK(state.remaining == 30 * 60);

    /* A live pause is left alone: the tick owns the expiry boundary. */
    ug_state_defaults(&state, now);
    state.remaining = 600;
    ug_pause(&state, now, 10);
    ug_recover_idle_and_rebase(&state, now + 300);
    CHECK(state.remaining == 600);
    CHECK(state.lastWall == now);

    /* Once the pause expires the tick credits only the time after it. */
    now = state.overrideUntil + 100;
    ug_tick(&state, now, 0, 0);
    CHECK(state.remaining == 650);
}

static void test_idle_recovery_serialization(void)
{
    UGState state;
    UGState restored;
    char buffer[UG_STATE_BUFFER_SIZE];

    ug_state_defaults(&state, 10500000);
    ug_set_recover_tenths(&state, 25);
    state.remaining = 600;
    state.idleTenths = 7;
    CHECK(ug_serialize(&state, buffer, sizeof buffer) > 0);
    CHECK(strstr(buffer, "rec=25;idle=7;") != NULL);

    ug_state_defaults(&restored, 10500000);
    restored.remaining = 600;
    CHECK(ug_deserialize(&restored, buffer, 10500000) == 1);
    CHECK(restored.recoverTenths == 25);
    CHECK(restored.idleTenths == 7);

    /* Missing keys keep the caller's values, so a zeroed state starts at the
     * minimum factor with no banked fraction. */
    memset(&restored, 0, sizeof restored);
    CHECK(ug_deserialize(&restored,
                         "v=1;enabled=1;phase=0;usage=20;brk=30;rem=600;",
                         10500000) == 1);
    CHECK(restored.recoverTenths == UG_RECOVER_MIN_TENTHS);
    CHECK(restored.idleTenths == 0);

    /* Out-of-range factors clamp; off-grid values snap to 0.5. */
    ug_state_defaults(&restored, 10500000);
    CHECK(ug_deserialize(&restored, "v=1;rec=0;", 10500000) == 1);
    CHECK(restored.recoverTenths == UG_RECOVER_MIN_TENTHS);
    ug_state_defaults(&restored, 10500000);
    CHECK(ug_deserialize(&restored, "v=1;rec=999;", 10500000) == 1);
    CHECK(restored.recoverTenths == UG_RECOVER_MAX_TENTHS);
    ug_state_defaults(&restored, 10500000);
    CHECK(ug_deserialize(&restored, "v=1;rec=17;", 10500000) == 1);
    CHECK(restored.recoverTenths == 15);

    /* idle is bounded by the factor after the whole text is read, so key
     * order cannot matter. */
    ug_state_defaults(&restored, 10500000);
    CHECK(ug_deserialize(&restored, "v=1;idle=999;rec=20;", 10500000) == 1);
    CHECK(restored.idleTenths == 20);
    ug_state_defaults(&restored, 10500000);
    CHECK(ug_deserialize(&restored, "v=1;idle=-5;rec=20;", 10500000) == 1);
    CHECK(restored.idleTenths == 0);

    ug_state_defaults(&restored, 10500000);
    CHECK(ug_deserialize(&restored, "v=1;idle=7;rec=25;", 10500000) == 1);
    CHECK(restored.recoverTenths == 25);
    CHECK(restored.idleTenths == 7);
}

static void test_recover_factor_parse_format(void)
{
    char buffer[16];
    char small[2];
    int tenths = -1;

    CHECK(ug_parse_recover_factor("1", &tenths) == 1);
    CHECK(tenths == 10);
    CHECK(ug_parse_recover_factor(" 1,5 ", &tenths) == 1);
    CHECK(tenths == 15);
    CHECK(ug_parse_recover_factor("2.5", &tenths) == 1);
    CHECK(tenths == 25);
    CHECK(ug_parse_recover_factor("5", &tenths) == 1);
    CHECK(tenths == 50);

    CHECK(ug_parse_recover_factor("0", &tenths) == 0);
    CHECK(ug_parse_recover_factor("5,5", &tenths) == 0);
    CHECK(ug_parse_recover_factor("2,25", &tenths) == 0);
    CHECK(ug_parse_recover_factor("abc", &tenths) == 0);
    CHECK(ug_parse_recover_factor("", &tenths) == 0);
    CHECK(ug_parse_recover_factor("1,7", &tenths) == 0);
    CHECK(ug_parse_recover_factor("10", &tenths) == 0);
    CHECK(ug_parse_recover_factor("-1", &tenths) == 0);
    CHECK(ug_parse_recover_factor(NULL, &tenths) == 0);

    CHECK(ug_format_recover_factor(25, buffer, sizeof buffer) == 3);
    CHECK(strcmp(buffer, "2,5") == 0);
    CHECK(ug_format_recover_factor(10, buffer, sizeof buffer) == 3);
    CHECK(strcmp(buffer, "1,0") == 0);
    CHECK(ug_format_recover_factor(50, buffer, sizeof buffer) == 3);
    CHECK(strcmp(buffer, "5,0") == 0);
    CHECK(ug_format_recover_factor(25, small, sizeof small) == 0);
    CHECK(small[0] == '\0');
    CHECK(ug_format_recover_factor(25, buffer, 0) == 0);

    /* The setter clamps and snaps. */
    {
        UGState state;

        ug_state_defaults(&state, 0);
        ug_set_recover_tenths(&state, 0);
        CHECK(state.recoverTenths == UG_RECOVER_MIN_TENTHS);
        ug_set_recover_tenths(&state, 999);
        CHECK(state.recoverTenths == UG_RECOVER_MAX_TENTHS);
        ug_set_recover_tenths(&state, 17);
        CHECK(state.recoverTenths == 15);
        ug_set_recover_tenths(&state, 18);
        CHECK(state.recoverTenths == 20);
        ug_set_recover_tenths(&state, 12);
        CHECK(state.recoverTenths == 10);
        ug_set_recover_tenths(&state, 47);
        CHECK(state.recoverTenths == 45);
    }
}

static void test_hhmm_format_parse(void)
{
    char buffer[16];
    char small[6];
    int minute;

    CHECK(ug_format_hhmm(0, buffer, sizeof buffer) == 5);
    CHECK(strcmp(buffer, "00:00") == 0);
    CHECK(ug_format_hhmm(420, buffer, sizeof buffer) == 5);
    CHECK(strcmp(buffer, "07:00") == 0);
    CHECK(ug_format_hhmm(1260, buffer, sizeof buffer) == 5);
    CHECK(strcmp(buffer, "21:00") == 0);
    CHECK(ug_format_hhmm(1439, buffer, sizeof buffer) == 5);
    CHECK(strcmp(buffer, "23:59") == 0);
    CHECK(ug_format_hhmm(-1, buffer, sizeof buffer) == 0);
    CHECK(buffer[0] == '\0');
    CHECK(ug_format_hhmm(1440, buffer, sizeof buffer) == 0);
    CHECK(buffer[0] == '\0');
    CHECK(ug_format_hhmm(1260, small, 5) == 0);
    CHECK(ug_format_hhmm(1260, small, 6) == 5);
    CHECK(strcmp(small, "21:00") == 0);
    CHECK(ug_format_hhmm(1260, buffer, 0) == 0);
    CHECK(ug_format_hhmm(1260, NULL, sizeof buffer) == 0);

    minute = -1;
    CHECK(ug_parse_hhmm("00:00", &minute) == 1);
    CHECK(minute == 0);
    CHECK(ug_parse_hhmm("07:00", &minute) == 1);
    CHECK(minute == 420);
    CHECK(ug_parse_hhmm("21:00", &minute) == 1);
    CHECK(minute == 1260);
    CHECK(ug_parse_hhmm("23:59", &minute) == 1);
    CHECK(minute == 1439);

    {
        static const char *const invalid[] = {
            "24:00", "23:60", "7:00", "007:00", "12:3", "12:345", "",
            "12:0a", "ab:cd", "12-00", " 12:00", "12:00 ", "-1:00"
        };
        size_t index;

        for (index = 0; index < sizeof(invalid) / sizeof(invalid[0]); index++) {
            minute = 1234;
            CHECK(ug_parse_hhmm(invalid[index], &minute) == 0);
            CHECK(minute == 1234);
        }
    }
    minute = 1234;
    CHECK(ug_parse_hhmm(NULL, &minute) == 0);
    CHECK(minute == 1234);
    CHECK(ug_parse_hhmm("12:00", NULL) == 0);
}

static void test_sleep_defaults_and_setters(void)
{
    UGState state;
    long long now = 11000000;

    ug_state_defaults(&state, now);
    CHECK(state.sleepEnabled == 0);
    CHECK(state.sleepStartMinute == UG_SLEEP_DEFAULT_START_MINUTE);
    CHECK(state.sleepStartMinute == 1260);
    CHECK(state.sleepEndMinute == UG_SLEEP_DEFAULT_END_MINUTE);
    CHECK(state.sleepEndMinute == 420);
    CHECK(state.sleepOverrideUntil == 0);
    CHECK(state.sleepForceUntil == 0);

    ug_set_sleep_enabled(&state, 5);
    CHECK(state.sleepEnabled == 1);
    /* Normalization matches ug_set_enabled: any non-zero value means 1. */
    ug_set_sleep_enabled(&state, -3);
    CHECK(state.sleepEnabled == 1);
    ug_set_sleep_enabled(&state, 0);
    CHECK(state.sleepEnabled == 0);
    ug_set_sleep_enabled(&state, 1);
    CHECK(state.sleepEnabled == 1);

    ug_set_sleep_start_minute(&state, -1);
    CHECK(state.sleepStartMinute == 0);
    ug_set_sleep_start_minute(&state, 1500);
    CHECK(state.sleepStartMinute == 1439);
    ug_set_sleep_start_minute(&state, 780);
    CHECK(state.sleepStartMinute == 780);

    ug_set_sleep_end_minute(&state, -100);
    CHECK(state.sleepEndMinute == 0);
    ug_set_sleep_end_minute(&state, 2000);
    CHECK(state.sleepEndMinute == 1439);
    ug_set_sleep_end_minute(&state, 900);
    CHECK(state.sleepEndMinute == 900);

    /* start == end never gives an active window. */
    ug_set_sleep_start_minute(&state, 600);
    ug_set_sleep_end_minute(&state, 600);
    CHECK(ug_sleep_window_active(&state, 600) == 0);
    CHECK(ug_sleep_active(&state, now, 600) == 0);
    CHECK(ug_sleep_active(&state, now, 0) == 0);
}

static void test_sleep_window(void)
{
    UGState state;

    ug_state_defaults(&state, 0);
    state.sleepStartMinute = 1260; /* 21:00 */
    state.sleepEndMinute = 420;    /* 07:00 */

    CHECK(ug_sleep_window_active(&state, 1259) == 0); /* 20:59 */
    CHECK(ug_sleep_window_active(&state, 1260) == 1); /* 21:00 */
    CHECK(ug_sleep_window_active(&state, 1439) == 1); /* 23:59 */
    CHECK(ug_sleep_window_active(&state, 0) == 1);    /* 00:00 */
    CHECK(ug_sleep_window_active(&state, 419) == 1);  /* 06:59 */
    CHECK(ug_sleep_window_active(&state, 420) == 0);  /* 07:00 */
    CHECK(ug_sleep_window_active(&state, -1) == 0);
    CHECK(ug_sleep_window_active(&state, 1440) == 0);
    CHECK(ug_sleep_window_active(NULL, 1260) == 0);

    state.sleepStartMinute = 780;  /* 13:00 */
    state.sleepEndMinute = 900;    /* 15:00 */
    CHECK(ug_sleep_window_active(&state, 779) == 0);
    CHECK(ug_sleep_window_active(&state, 780) == 1);
    CHECK(ug_sleep_window_active(&state, 899) == 1);
    CHECK(ug_sleep_window_active(&state, 900) == 0);
}

static void test_sleep_active_gating(void)
{
    UGState state;
    long long now = 1200000000;

    ug_state_defaults(&state, now);
    state.sleepStartMinute = 1260;
    state.sleepEndMinute = 420;

    /* Schedule disabled. */
    CHECK(ug_sleep_active(&state, now, 1260) == 0);
    state.sleepEnabled = 1;
    CHECK(ug_sleep_active(&state, now, 1260) == 1);
    CHECK(ug_sleep_active(&state, now, 720) == 0);

    /* Master switch off. */
    state.enabled = 0;
    CHECK(ug_sleep_active(&state, now, 1260) == 0);
    state.enabled = 1;

    /* Override in the future hides the window; expiry restores it. */
    state.sleepOverrideUntil = now + 100;
    CHECK(ug_sleep_active(&state, now, 1260) == 0);
    CHECK(ug_sleep_active(&state, now + 99, 1260) == 0);
    CHECK(ug_sleep_active(&state, now + 100, 1260) == 1);
    state.sleepOverrideUntil = now - 1;
    CHECK(ug_sleep_active(&state, now, 1260) == 1);

    /* Force wins even outside the window and expires at its deadline. */
    state.sleepOverrideUntil = now + 1000;
    state.sleepForceUntil = now + 100;
    CHECK(ug_sleep_active(&state, now, 720) == 1);
    CHECK(ug_sleep_active(&state, now + 99, 720) == 1);
    CHECK(ug_sleep_active(&state, now + 100, 720) == 0);
    CHECK(ug_sleep_active(&state, now + 100, 1260) == 0);
    state.sleepOverrideUntil = 0;
    CHECK(ug_sleep_active(&state, now + 100, 1260) == 1);

    /* Force still requires both switches. */
    state.sleepForceUntil = now + 100;
    state.sleepEnabled = 0;
    CHECK(ug_sleep_active(&state, now, 720) == 0);
    state.sleepEnabled = 1;
    state.enabled = 0;
    CHECK(ug_sleep_active(&state, now, 720) == 0);
    state.enabled = 1;
    CHECK(ug_sleep_active(&state, now, 720) == 1);
    CHECK(ug_sleep_active(NULL, now, 720) == 0);
}

static void test_sleep_dismiss(void)
{
    UGState state;
    long long now = 1700000000; /* 2023-11-14 22:13:20 UTC */
    long long expected;

    /* No-op when sleep is not active. */
    ug_state_defaults(&state, now);
    state.sleepEnabled = 1;
    ug_sleep_dismiss(&state, now, 720);
    CHECK(state.sleepOverrideUntil == 0);
    CHECK(state.sleepForceUntil == 0);

    ug_set_sleep_enabled(&state, 0);
    ug_sleep_dismiss(&state, now, 1260);
    CHECK(state.sleepOverrideUntil == 0);

    /* Wrap window: dismiss at 21:00 suppresses sleep until 07:00. */
    ug_set_sleep_enabled(&state, 1);
    state.sleepStartMinute = 1260;
    state.sleepEndMinute = 420;
    expected = local_epoch(2023, 11, 15, 7, 0);
    CHECK(ug_sleep_next_end_epoch(&state, now, 1260) == expected);
    CHECK(ug_sleep_active(&state, now, 1260) == 1);

    ug_sleep_dismiss(&state, now, 1260);
    CHECK(state.sleepOverrideUntil == expected);
    CHECK(state.sleepForceUntil == 0);
    CHECK(ug_sleep_active(&state, now, 1260) == 0);
    CHECK(ug_sleep_active(&state, expected - 1, 1260) == 0);
    CHECK(ug_sleep_active(&state, expected, 420) == 0);
    /* The next night is enforced again. */
    CHECK(ug_sleep_active(&state, expected + 14 * 3600, 1260) == 1);

    /* Same-day window: 13:00-15:00. */
    {
        UGState day;
        long long dayNow = 1700100000; /* 2023-11-16 02:00:00 UTC */
        long long dayEnd = local_epoch(2023, 11, 16, 15, 0);

        ug_state_defaults(&day, dayNow);
        day.sleepEnabled = 1;
        day.sleepStartMinute = 780;
        day.sleepEndMinute = 900;
        CHECK(ug_sleep_active(&day, dayNow, 780) == 1);
        ug_sleep_dismiss(&day, dayNow, 780);
        CHECK(day.sleepOverrideUntil == dayEnd);
        CHECK(day.sleepForceUntil == 0);
        CHECK(ug_sleep_active(&day, dayNow, 780) == 0);
        CHECK(ug_sleep_active(&day, dayNow, 899) == 0);
        CHECK(ug_sleep_active(&day, dayEnd, 780) == 1);
        CHECK(ug_sleep_active(&day, dayEnd + 24 * 3600, 780) == 1);
    }

    /* Force active outside the window: dismiss clears it and suppresses the
     * next wake boundary computed from the current minute of day. */
    {
        UGState forced;
        long long forcedNow = 1700200000; /* 2023-11-17 05:46:40 UTC */

        ug_state_defaults(&forced, forcedNow);
        forced.sleepEnabled = 1;
        forced.sleepForceUntil = forcedNow + 100;
        CHECK(ug_sleep_active(&forced, forcedNow, 720) == 1);
        ug_sleep_dismiss(&forced, forcedNow, 720);
        CHECK(forced.sleepForceUntil == 0);
        CHECK(forced.sleepOverrideUntil == local_epoch(2023, 11, 17, 7, 0));
        CHECK(ug_sleep_active(&forced, forcedNow, 720) == 0);
    }

    /* End minute equal to the current minute means the next day's boundary. */
    {
        UGState edge;
        ug_state_defaults(&edge, now);
        edge.sleepStartMinute = 420;
        edge.sleepEndMinute = 420;
        CHECK(ug_sleep_next_end_epoch(&edge, now, 420) ==
              local_epoch(2023, 11, 15, 7, 0));
    }
}

static void test_sleep_force(void)
{
    UGState state;
    long long now = 1701000000; /* 2023-11-26 12:00:00 UTC */
    long long expectedWake;

    ug_state_defaults(&state, now);
    state.sleepEnabled = 1;
    state.sleepStartMinute = 1260;
    state.sleepEndMinute = 420;

    /* Forced during the day (12:00): active until the next 07:00. */
    expectedWake = local_epoch(2023, 11, 27, 7, 0);
    state.sleepOverrideUntil = now + 5000;
    CHECK(ug_sleep_active(&state, now, 720) == 0);
    ug_sleep_force(&state, now, 720);
    CHECK(state.sleepForceUntil == expectedWake);
    CHECK(state.sleepOverrideUntil == 0);
    CHECK(ug_sleep_active(&state, now, 720) == 1);
    CHECK(ug_sleep_active(&state, expectedWake - 1, 720) == 1);
    CHECK(ug_sleep_active(&state, expectedWake, 720) == 0);

    /* Forced inside the window: active until that window's wake boundary. */
    now = 1701100000; /* 2023-11-27 15:46:40 UTC */
    expectedWake = local_epoch(2023, 11, 28, 7, 0);
    ug_state_defaults(&state, now);
    state.sleepEnabled = 1;
    ug_sleep_force(&state, now, 1260);
    CHECK(state.sleepForceUntil == expectedWake);
    CHECK(ug_sleep_active(&state, now, 1260) == 1);
    CHECK(ug_sleep_active(&state, expectedWake - 1, 420) == 1);
    CHECK(ug_sleep_active(&state, expectedWake, 420) == 0);
}

static void test_sleep_hold(void)
{
    UGState state;
    long long now = 1702000000;
    long long heldAt = now + 3600;

    /* Usage phase: only lastWall moves, the gap is discarded. */
    ug_state_defaults(&state, now);
    advance(&state, &now, 100, 1, 1);
    CHECK(state.phase == UGPhaseUsage);
    CHECK(state.remaining == 20 * 60 - 100);
    state.idleTenths = 13;
    state.overrideUntil = heldAt + 9000;

    ug_sleep_hold(&state, heldAt);
    CHECK(state.lastWall == heldAt);
    CHECK(state.remaining == 20 * 60 - 100);
    CHECK(state.idleTenths == 13);
    CHECK(state.overrideUntil == heldAt + 9000);
    CHECK(state.phase == UGPhaseUsage);
    CHECK(state.usageMinutes == 20);
    CHECK(state.breakMinutes == 30);

    state.overrideUntil = 0;
    now = heldAt + 1;
    CHECK(ug_tick(&state, now, 1, 1) == UGEventNone);
    CHECK(state.remaining == 20 * 60 - 100 - 1);

    /* Break phase: remaining is frozen and the overnight gap is discarded. */
    ug_state_defaults(&state, now);
    ug_start_break(&state, now);
    state.remaining = 1500;
    state.idleTenths = 21;
    state.overrideUntil = now + 4000;
    heldAt = now + 3600;

    ug_sleep_hold(&state, heldAt);
    CHECK(state.lastWall == heldAt);
    CHECK(state.phase == UGPhaseBreak);
    CHECK(state.remaining == 1500);
    CHECK(state.idleTenths == 21);
    CHECK(state.overrideUntil == now + 4000);
    CHECK(state.usageMinutes == 20);
    CHECK(state.breakMinutes == 30);

    state.overrideUntil = 0;
    now = heldAt + 1;
    CHECK(ug_tick(&state, now, 1, 1) == UGEventNone);
    CHECK(state.remaining == 1499);
}

static void test_sleep_serialization(void)
{
    UGState state;
    UGState restored;
    char buffer[UG_STATE_BUFFER_SIZE];
    char exact[UG_STATE_BUFFER_SIZE];
    size_t length;
    long long now = 1703000000;

    ug_state_defaults(&state, now);
    state.sleepEnabled = 1;
    state.sleepStartMinute = 780;
    state.sleepEndMinute = 900;
    state.sleepOverrideUntil = 1703003600;
    state.sleepForceUntil = 1703007200;

    length = ug_serialize(&state, buffer, sizeof buffer);
    CHECK(length > 0);
    CHECK(length < UG_STATE_BUFFER_SIZE);
    CHECK(strlen(buffer) == length);
    CHECK(strstr(buffer,
                 "SleepEnabled=1;SleepStart=780;SleepEnd=900;") != NULL);
    CHECK(strstr(buffer, "SleepOverrideUntil=1703003600;") != NULL);
    CHECK(strstr(buffer, "SleepForceUntil=1703007200;") != NULL);

    ug_state_defaults(&restored, now);
    CHECK(ug_deserialize(&restored, buffer, now) == 1);
    CHECK(restored.sleepEnabled == 1);
    CHECK(restored.sleepStartMinute == 780);
    CHECK(restored.sleepEndMinute == 900);
    CHECK(restored.sleepOverrideUntil == 1703003600);
    CHECK(restored.sleepForceUntil == 1703007200);

    /* Legacy State string without sleep keys keeps the caller's defaults. */
    ug_state_defaults(&restored, now);
    CHECK(ug_deserialize(&restored,
                         "v=1;enabled=1;phase=0;usage=20;brk=30;rem=1100;"
                         "last=1703000000;ovr=0;rec=20;idle=0;",
                         now) == 1);
    CHECK(restored.sleepEnabled == 0);
    CHECK(restored.sleepStartMinute == UG_SLEEP_DEFAULT_START_MINUTE);
    CHECK(restored.sleepEndMinute == UG_SLEEP_DEFAULT_END_MINUTE);
    CHECK(restored.sleepOverrideUntil == 0);
    CHECK(restored.sleepForceUntil == 0);

    /* Missing sleep keys keep values already present in *state. */
    ug_state_defaults(&restored, now);
    restored.sleepEnabled = 1;
    restored.sleepStartMinute = 600;
    restored.sleepEndMinute = 700;
    restored.sleepOverrideUntil = 111;
    restored.sleepForceUntil = 222;
    CHECK(ug_deserialize(&restored,
                         "v=1;enabled=1;phase=0;usage=20;brk=30;rem=1100;"
                         "last=1703000000;ovr=0;rec=20;idle=0;",
                         now) == 1);
    CHECK(restored.sleepEnabled == 1);
    CHECK(restored.sleepStartMinute == 600);
    CHECK(restored.sleepEndMinute == 700);
    CHECK(restored.sleepOverrideUntil == 111);
    CHECK(restored.sleepForceUntil == 222);

    /* Boundary values parse. */
    ug_state_defaults(&restored, now);
    CHECK(ug_deserialize(&restored,
                         "v=1;SleepEnabled=1;SleepStart=0;SleepEnd=1439;"
                         "SleepOverrideUntil=0;SleepForceUntil=0;",
                         now) == 1);
    CHECK(restored.sleepEnabled == 1);
    CHECK(restored.sleepStartMinute == 0);
    CHECK(restored.sleepEndMinute == 1439);
    CHECK(restored.sleepOverrideUntil == 0);
    CHECK(restored.sleepForceUntil == 0);

    /* Malformed / out-of-range sleep values are rejected without mutation. */
    {
        static const char *const invalid[] = {
            "v=1;SleepEnabled=2;",
            "v=1;SleepEnabled=-1;",
            "v=1;SleepEnabled=yes;",
            "v=1;SleepStart=-1;",
            "v=1;SleepStart=1440;",
            "v=1;SleepStart=12:00;",
            "v=1;SleepEnd=-5;",
            "v=1;SleepEnd=1440;",
            "v=1;SleepOverrideUntil=-1;",
            "v=1;SleepForceUntil=-5;"
        };
        size_t index;

        for (index = 0; index < sizeof(invalid) / sizeof(invalid[0]); index++) {
            ug_state_defaults(&restored, now);
            restored.sleepEnabled = 1;
            restored.sleepStartMinute = 600;
            restored.sleepEndMinute = 700;
            restored.sleepOverrideUntil = 111;
            restored.sleepForceUntil = 222;
            CHECK(ug_deserialize(&restored, invalid[index], now) == 0);
            CHECK(restored.sleepEnabled == 1);
            CHECK(restored.sleepStartMinute == 600);
            CHECK(restored.sleepEndMinute == 700);
            CHECK(restored.sleepOverrideUntil == 111);
            CHECK(restored.sleepForceUntil == 222);
        }
    }

    /* Worst-case values still fit UG_STATE_BUFFER_SIZE. */
    {
        UGState big;
        size_t bigLength;

        ug_state_defaults(&big, now);
        big.enabled = 1;
        big.phase = UGPhaseBreak;
        big.usageMinutes = UG_MAX_MINUTES;
        big.breakMinutes = UG_MAX_MINUTES;
        big.remaining = 9223372036854775807LL;
        big.lastWall = 9223372036854775807LL;
        big.overrideUntil = 9223372036854775807LL;
        big.recoverTenths = UG_RECOVER_MAX_TENTHS;
        big.idleTenths = 9223372036854775807LL;
        big.sleepEnabled = 1;
        big.sleepStartMinute = 1439;
        big.sleepEndMinute = 1439;
        big.sleepOverrideUntil = 9223372036854775807LL;
        big.sleepForceUntil = 9223372036854775807LL;

        bigLength = ug_serialize(&big, buffer, sizeof buffer);
        CHECK(bigLength > 0);
        CHECK(bigLength < UG_STATE_BUFFER_SIZE);
        CHECK(strlen(buffer) == bigLength);
        CHECK(ug_serialize(&big, exact, bigLength + 1) == bigLength);
        CHECK(ug_serialize(&big, exact, bigLength) == 0);
        CHECK(exact[0] == '\0');
    }
}

static void test_sleep_prune(void)
{
    UGState state;
    long long now = 1704000000;

    ug_state_defaults(&state, now);
    state.sleepOverrideUntil = now + 100;
    state.sleepForceUntil = now + 200;

    /* Neither deadline is cleared one second before expiry. */
    ug_sleep_prune(&state, now + 99);
    CHECK(state.sleepOverrideUntil == now + 100);
    CHECK(state.sleepForceUntil == now + 200);

    /* Deadlines expire at exactly their timestamp. */
    ug_sleep_prune(&state, now + 100);
    CHECK(state.sleepOverrideUntil == 0);
    CHECK(state.sleepForceUntil == now + 200);

    ug_sleep_prune(&state, now + 200);
    CHECK(state.sleepForceUntil == 0);

    /* Expired force alone is cleared; zero deadlines stay zero. */
    state.sleepOverrideUntil = 0;
    state.sleepForceUntil = now - 1;
    ug_sleep_prune(&state, now);
    CHECK(state.sleepOverrideUntil == 0);
    CHECK(state.sleepForceUntil == 0);
}

static void test_sleep_tick_prunes_expired_deadlines(void)
{
    UGState state;
    long long now = 1705000000;

    ug_state_defaults(&state, now);
    state.sleepEnabled = 1;
    state.sleepOverrideUntil = now - 10;
    state.sleepForceUntil = now - 5;

    /* A tick clears expired sleep deadlines. */
    CHECK(ug_tick(&state, now, 1, 1) == UGEventNone);
    CHECK(state.sleepOverrideUntil == 0);
    CHECK(state.sleepForceUntil == 0);

    /* Future deadlines survive ticks until they expire. */
    state.sleepOverrideUntil = now + 100;
    state.sleepForceUntil = now + 200;
    CHECK(ug_tick(&state, now + 1, 1, 1) == UGEventNone);
    CHECK(state.sleepOverrideUntil == now + 100);
    CHECK(state.sleepForceUntil == now + 200);

    CHECK(ug_tick(&state, now + 100, 1, 1) == UGEventNone);
    CHECK(state.sleepOverrideUntil == 0);
    CHECK(state.sleepForceUntil == now + 200);

    CHECK(ug_tick(&state, now + 200, 1, 1) == UGEventNone);
    CHECK(state.sleepForceUntil == 0);
}

static void test_sleep_deserialize_bounds(void)
{
    UGState state;
    UGState restored;
    char buffer[UG_STATE_BUFFER_SIZE];
    long long savedWall = 1706000000;
    long long loadNow = 1705000000; /* clock wound back before the load */
    long long horizon = 2LL * UG_MINUTES_PER_DAY * 60LL;

    /* In-range sleep deadlines still round-trip unchanged. */
    ug_state_defaults(&state, savedWall);
    state.sleepEnabled = 1;
    state.sleepStartMinute = 780;
    state.sleepEndMinute = 900;
    state.sleepOverrideUntil = savedWall + 1800;
    state.sleepForceUntil = savedWall + 3600;
    CHECK(ug_serialize(&state, buffer, sizeof buffer) > 0);
    ug_state_defaults(&restored, loadNow);
    CHECK(ug_deserialize(&restored, buffer, loadNow) == 1);
    CHECK(restored.lastWall == savedWall);
    CHECK(restored.sleepOverrideUntil == savedWall + 1800);
    CHECK(restored.sleepForceUntil == savedWall + 3600);

    /* Oversized deadlines are clamped against lastWall, not `now`, and the
     * clamp is independent of key order. */
    ug_state_defaults(&restored, loadNow);
    CHECK(ug_deserialize(&restored,
                         "v=1;"
                         "SleepOverrideUntil=999999999999;"
                         "SleepForceUntil=999999999999;"
                         "last=1706000000;",
                         loadNow) == 1);
    CHECK(restored.lastWall == savedWall);
    CHECK(restored.sleepOverrideUntil == savedWall + horizon);
    CHECK(restored.sleepForceUntil == savedWall + horizon);

    /* The boundary itself is allowed; one second past it is clamped. */
    ug_state_defaults(&restored, loadNow);
    CHECK(ug_deserialize(&restored,
                         "v=1;last=1706000000;"
                         "SleepOverrideUntil=1706172800;"
                         "SleepForceUntil=1706172801;",
                         loadNow) == 1);
    CHECK(restored.sleepOverrideUntil == savedWall + horizon);
    CHECK(restored.sleepForceUntil == savedWall + horizon);
}

static void test_sleep_overlaps_gap(void)
{
    UGState state;
    long long from;
    long long to;
    long long wake;

    ug_state_defaults(&state, 0);
    state.sleepEnabled = 1;
    state.sleepStartMinute = 1260; /* 21:00 */
    state.sleepEndMinute = 420;    /* 07:00 */

    /* Wrap-midnight window that started the previous evening (regression). */
    from = local_epoch(2026, 3, 10, 2, 0);
    to = local_epoch(2026, 3, 10, 8, 0);
    CHECK(ug_sleep_overlaps_gap(&state, from, to) == 1);

    from = local_epoch(2026, 3, 10, 20, 0);
    to = local_epoch(2026, 3, 10, 20, 59);
    CHECK(ug_sleep_overlaps_gap(&state, from, to) == 0);

    from = local_epoch(2026, 3, 10, 21, 0);
    to = local_epoch(2026, 3, 10, 23, 0);
    CHECK(ug_sleep_overlaps_gap(&state, from, to) == 1);

    from = local_epoch(2026, 3, 10, 7, 0);
    to = local_epoch(2026, 3, 10, 8, 0);
    CHECK(ug_sleep_overlaps_gap(&state, from, to) == 0);

    /* A dismiss suppresses the window until its wake boundary. */
    wake = local_epoch(2026, 3, 11, 7, 0);
    state.sleepOverrideUntil = wake;
    from = local_epoch(2026, 3, 10, 22, 0);
    to = local_epoch(2026, 3, 11, 6, 0);
    CHECK(ug_sleep_overlaps_gap(&state, from, to) == 0);
    from = local_epoch(2026, 3, 11, 22, 0);
    to = local_epoch(2026, 3, 12, 6, 0);
    CHECK(ug_sleep_overlaps_gap(&state, from, to) == 1);
    /* Suppression ending exactly at the window end still covers that window. */
    from = local_epoch(2026, 3, 10, 21, 0);
    to = local_epoch(2026, 3, 11, 7, 0);
    CHECK(ug_sleep_overlaps_gap(&state, from, to) == 0);
    state.sleepOverrideUntil = 0;

    /* Forced sleep covers a gap outside the schedule. */
    from = local_epoch(2026, 3, 10, 12, 0);
    to = local_epoch(2026, 3, 10, 13, 0);
    CHECK(ug_sleep_overlaps_gap(&state, from, to) == 0);
    state.sleepForceUntil = from + 60;
    CHECK(ug_sleep_overlaps_gap(&state, from, to) == 1);
    state.sleepForceUntil = from;
    CHECK(ug_sleep_overlaps_gap(&state, from, to) == 0);

    /* Empty schedule and disabled switches never cover a gap. */
    state.sleepStartMinute = 600;
    state.sleepEndMinute = 600;
    from = local_epoch(2026, 3, 10, 21, 0);
    to = local_epoch(2026, 3, 11, 7, 0);
    CHECK(ug_sleep_overlaps_gap(&state, from, to) == 0);
    state.sleepStartMinute = 1260;
    state.sleepEndMinute = 420;
    state.sleepEnabled = 0;
    CHECK(ug_sleep_overlaps_gap(&state, from, to) == 0);
    state.sleepEnabled = 1;
    state.enabled = 0;
    CHECK(ug_sleep_overlaps_gap(&state, from, to) == 0);
    state.enabled = 1;
    CHECK(ug_sleep_overlaps_gap(&state, to, from) == 0);
}

static void test_sleep_deserialize_deadline_resurrection(void)
{
    UGState restored;
    long long savedWall = 1706000000;
    long long loadNow = 1705000000; /* clock wound back before the load */
    long long horizon = 2LL * UG_MINUTES_PER_DAY * 60LL;

    /* Deadlines at or behind lastWall are stale even on a rolled-back load. */
    ug_state_defaults(&restored, loadNow);
    CHECK(ug_deserialize(&restored,
                         "v=1;last=1706000000;"
                         "SleepOverrideUntil=1706000000;"
                         "SleepForceUntil=1705999999;",
                         loadNow) == 1);
    CHECK(restored.lastWall == savedWall);
    CHECK(restored.sleepOverrideUntil == 0);
    CHECK(restored.sleepForceUntil == 0);

    /* Future deadlines relative to lastWall survive. */
    ug_state_defaults(&restored, loadNow);
    CHECK(ug_deserialize(&restored,
                         "v=1;last=1706000000;"
                         "SleepOverrideUntil=1706000100;"
                         "SleepForceUntil=1706000200;",
                         loadNow) == 1);
    CHECK(restored.sleepOverrideUntil == savedWall + 100);
    CHECK(restored.sleepForceUntil == savedWall + 200);

    /* Future deadlines beyond the two-day horizon are clamped to it. */
    ug_state_defaults(&restored, loadNow);
    CHECK(ug_deserialize(&restored,
                         "v=1;last=1706000000;"
                         "SleepOverrideUntil=999999999999;"
                         "SleepForceUntil=999999999999;",
                         loadNow) == 1);
    CHECK(restored.sleepOverrideUntil == savedWall + horizon);
    CHECK(restored.sleepForceUntil == savedWall + horizon);
}

static void test_sleep_deadlines_clock_step_back(void)
{
    UGState state;
    long long now = 1700000000;
    long long back = now - 1000;

    /* Deadlines ahead of the old lastWall keep their remaining time. */
    ug_state_defaults(&state, now);
    state.sleepEnabled = 1;
    state.sleepOverrideUntil = now + 500;
    state.sleepForceUntil = now + 900;
    CHECK(ug_tick(&state, back, 1, 1) == UGEventNone);
    CHECK(state.lastWall == back);
    CHECK(state.sleepOverrideUntil == back + 500);
    CHECK(state.sleepForceUntil == back + 900);

    /* Deadlines at or behind the old lastWall are stale and clear. */
    ug_state_defaults(&state, now);
    state.sleepEnabled = 1;
    state.sleepOverrideUntil = now;    /* == lastWall, still > back */
    state.sleepForceUntil = now - 100; /* < lastWall, still > back */
    CHECK(ug_tick(&state, back, 1, 1) == UGEventNone);
    CHECK(state.lastWall == back);
    CHECK(state.sleepOverrideUntil == 0);
    CHECK(state.sleepForceUntil == 0);
}

static void test_sleep_next_end_epoch_dst(void)
{
    UGState state;
    long long now;
    long long expected;

    if (access("/usr/share/zoneinfo/Europe/Bucharest", R_OK) != 0) return;

    set_timezone("Europe/Bucharest");
    ug_state_defaults(&state, 0);
    state.sleepEnabled = 1;
    state.sleepStartMinute = 1260;
    state.sleepEndMinute = 420;

    /* Fall-back night: 22:00 EEST -> 07:00 EET. */
    now = local_epoch(2026, 10, 24, 22, 0);
    expected = local_epoch(2026, 10, 25, 7, 0);
    CHECK(ug_sleep_next_end_epoch(&state, now, 22 * 60) == expected);
    ug_sleep_dismiss(&state, now, 22 * 60);
    CHECK(state.sleepOverrideUntil == expected);

    /* Spring-forward night: 22:00 EET -> 07:00 EEST. */
    now = local_epoch(2026, 3, 28, 22, 0);
    expected = local_epoch(2026, 3, 29, 7, 0);
    state.sleepOverrideUntil = 0;
    CHECK(ug_sleep_next_end_epoch(&state, now, 22 * 60) == expected);
    ug_sleep_dismiss(&state, now, 22 * 60);
    CHECK(state.sleepOverrideUntil == expected);

    set_timezone("UTC");
}

static void test_handle_clock_rollback_noop(void)
{
    UGState state;
    UGState before;
    long long now = 1700000000;

    ug_state_defaults(&state, now);
    state.overrideUntil = now + 900;
    state.sleepOverrideUntil = now + 1800;
    state.sleepForceUntil = now + 3600;
    before = state;

    CHECK(ug_handle_clock_rollback(&state, now) == 0);
    CHECK(memcmp(&state, &before, sizeof state) == 0);

    CHECK(ug_handle_clock_rollback(&state, now + 1) == 0);
    CHECK(memcmp(&state, &before, sizeof state) == 0);

    CHECK(ug_handle_clock_rollback(NULL, now) == 0);
}

static void test_handle_clock_rollback_rebases(void)
{
    UGState state;
    long long now = 1700000000;
    long long back = now - 5000;

    ug_state_defaults(&state, now);
    state.overrideUntil = now + 900;
    state.sleepOverrideUntil = now + 1800;
    state.sleepForceUntil = now + 3600;

    CHECK(ug_handle_clock_rollback(&state, back) == 1);
    CHECK(state.lastWall == back);
    CHECK(state.overrideUntil == back + 900);
    CHECK(state.sleepOverrideUntil == back + 1800);
    CHECK(state.sleepForceUntil == back + 3600);

    /* Repeating with the same clock is a no-op: nothing shifts twice. */
    CHECK(ug_handle_clock_rollback(&state, back) == 0);
    CHECK(state.lastWall == back);
    CHECK(state.overrideUntil == back + 900);
    CHECK(state.sleepOverrideUntil == back + 1800);
    CHECK(state.sleepForceUntil == back + 3600);

    /* Deadlines at or behind the old lastWall are stale and clear. */
    ug_state_defaults(&state, now);
    state.overrideUntil = now;
    state.sleepOverrideUntil = now;
    state.sleepForceUntil = now - 100;
    CHECK(ug_handle_clock_rollback(&state, back) == 1);
    CHECK(state.lastWall == back);
    CHECK(state.overrideUntil == 0);
    CHECK(state.sleepOverrideUntil == 0);
    CHECK(state.sleepForceUntil == 0);
}

static void test_startup_clock_rollback_2026(void)
{
    UGState state;
    long long saved = local_epoch(2030, 6, 1, 12, 0);
    long long now = local_epoch(2026, 6, 1, 12, 0);
    long long back = now - 365LL * 24 * 60 * 60;

    /* Usage phase: live deadlines and pause rebase to the new clock. */
    ug_state_defaults(&state, saved);
    state.remaining = 20 * 60 - 100;
    state.overrideUntil = saved + 600;
    state.sleepOverrideUntil = saved + 1800;
    state.sleepForceUntil = saved + 3600;
    ug_state_startup(&state, back);
    CHECK(state.lastWall == back);
    CHECK(state.overrideUntil == back + 600);
    CHECK(state.sleepOverrideUntil == back + 1800);
    CHECK(state.sleepForceUntil == back + 3600);
    CHECK(state.remaining == 20 * 60 - 100);

    /* Usage phase: stale deadlines clear instead of surviving the rollback. */
    ug_state_defaults(&state, saved);
    state.sleepOverrideUntil = saved;
    state.sleepForceUntil = saved - 100;
    ug_state_startup(&state, back);
    CHECK(state.lastWall == back);
    CHECK(state.sleepOverrideUntil == 0);
    CHECK(state.sleepForceUntil == 0);

    /* Break phase: deadlines rebase and lastWall moves to now, no double
     * rebase of the same deadlines. */
    ug_state_defaults(&state, saved);
    ug_start_break(&state, saved);
    state.remaining = 1000;
    state.overrideUntil = saved + 600;
    state.sleepOverrideUntil = saved + 1800;
    state.sleepForceUntil = saved + 3600;
    ug_state_startup(&state, back);
    CHECK(state.lastWall == back);
    CHECK(state.phase == UGPhaseBreak);
    CHECK(state.remaining == 1000);
    CHECK(state.overrideUntil == back + 600);
    CHECK(state.sleepOverrideUntil == back + 1800);
    CHECK(state.sleepForceUntil == back + 3600);
    CHECK(ug_handle_clock_rollback(&state, back) == 0);

    /* Break phase: stale deadlines clear. */
    ug_state_defaults(&state, saved);
    ug_start_break(&state, saved);
    state.sleepOverrideUntil = saved;
    state.sleepForceUntil = saved - 100;
    ug_state_startup(&state, back);
    CHECK(state.lastWall == back);
    CHECK(state.sleepOverrideUntil == 0);
    CHECK(state.sleepForceUntil == 0);

    /* Forward and equal clocks leave startup unchanged. */
    ug_state_defaults(&state, now);
    state.sleepOverrideUntil = now + 1800;
    ug_state_startup(&state, now + 100);
    CHECK(state.lastWall == now + 100);
    CHECK(state.sleepOverrideUntil == now + 1800);
}

static void test_persisted_startup_clock_rollback(void)
{
    UGState state;
    UGState restored;
    char buffer[UG_STATE_BUFFER_SIZE];
    long long saved = local_epoch(2030, 6, 1, 12, 0);
    long long back = local_epoch(2026, 6, 1, 12, 0);

    /* Usage phase: serialize under the 2030 clock, restore and start in 2026. */
    ug_state_defaults(&state, saved);
    state.remaining = 1100;
    state.overrideUntil = saved + 900;
    state.sleepEnabled = 1;
    state.sleepOverrideUntil = saved + 1800;
    state.sleepForceUntil = saved + 3600;
    CHECK(ug_serialize(&state, buffer, sizeof buffer) > 0);
    ug_state_defaults(&restored, back);
    CHECK(ug_deserialize(&restored, buffer, back) == 1);
    CHECK(restored.lastWall == saved);
    ug_state_startup(&restored, back);
    CHECK(restored.lastWall == back);
    CHECK(restored.phase == UGPhaseUsage);
    CHECK(restored.remaining == 1100);
    CHECK(restored.overrideUntil == back + 900);
    CHECK(restored.sleepOverrideUntil == back + 1800);
    CHECK(restored.sleepForceUntil == back + 3600);

    /* Break phase round-trip does the same. */
    ug_state_defaults(&state, saved);
    ug_start_break(&state, saved);
    state.remaining = 1000;
    state.sleepEnabled = 1;
    state.sleepOverrideUntil = saved + 1800;
    state.sleepForceUntil = saved + 3600;
    CHECK(ug_serialize(&state, buffer, sizeof buffer) > 0);
    ug_state_defaults(&restored, back);
    CHECK(ug_deserialize(&restored, buffer, back) == 1);
    CHECK(restored.lastWall == saved);
    ug_state_startup(&restored, back);
    CHECK(restored.lastWall == back);
    CHECK(restored.phase == UGPhaseBreak);
    CHECK(restored.remaining == 1000);
    CHECK(restored.sleepOverrideUntil == back + 1800);
    CHECK(restored.sleepForceUntil == back + 3600);
}

int main(void)
{
    set_timezone("UTC");
    test_full_cycle_wrap();
    test_usage_gating();
    test_override_pause_resume();
    test_resume_clears_pause();
    test_resume_during_break_does_not_spend_the_pause();
    test_resume_without_pause_changes_nothing();
    test_reset_and_start_break();
    test_clock_jumps();
    test_override_expiry_keeps_real_time();
    test_backward_clock_does_not_extend_override();
    test_rollback_before_restart_keeps_pause();
    test_rollback_clamp_uses_saved_clock();
    test_sleep_does_not_credit_usage();
    test_reactivation_credits_no_free_usage();
    test_startup_restore();
    test_serialization_round_trip();
    test_duration_changes();
    test_disabled_break_freeze();
    test_override_helpers();
    test_mmss_formatting();
    test_idle_recovery_ratio();
    test_idle_recovery_fractional();
    test_idle_recovery_cap();
    test_idle_recovery_scope();
    test_idle_recovery_reactivation();
    test_idle_recovery_serialization();
    test_recover_factor_parse_format();
    test_hhmm_format_parse();
    test_sleep_defaults_and_setters();
    test_sleep_window();
    test_sleep_active_gating();
    test_sleep_dismiss();
    test_sleep_force();
    test_sleep_hold();
    test_sleep_serialization();
    test_sleep_prune();
    test_sleep_tick_prunes_expired_deadlines();
    test_sleep_deserialize_bounds();
    test_sleep_overlaps_gap();
    test_sleep_deserialize_deadline_resurrection();
    test_sleep_deadlines_clock_step_back();
    test_handle_clock_rollback_noop();
    test_handle_clock_rollback_rebases();
    test_startup_clock_rollback_2026();
    test_persisted_startup_clock_rollback();
    test_sleep_next_end_epoch_dst();

    if (failures != 0) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("all core checks passed\n");
    return 0;
}
