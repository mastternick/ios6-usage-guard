/*
 * UGGuardCore.h - deterministic usage/break cycle state machine.
 *
 * Pure C99: no Foundation, no UIKit, no allocation. This source is compiled
 * both into the tweak and into the host-side unit tests.
 */

#ifndef UG_GUARD_CORE_H
#define UG_GUARD_CORE_H

#include <stddef.h>

/* Serialized form fits comfortably in this buffer (worst case < 512 bytes). */
#define UG_STATE_BUFFER_SIZE 512

/* Largest wall-clock delta ever credited to usage in one tick. Ticks run at
 * 1 Hz, so a value of 2 covers a slightly late timer while never handing out a
 * free minute after the phone wakes from sleep. */
#define UG_MAX_CREDIT_SECONDS 2

/* Idle recovery factor, in tenths: idle seconds are divided by this to credit
 * usage seconds. Default ×2.0, range ×1.0 .. ×5.0 in steps of 0.5. */
#define UG_RECOVER_DEFAULT_TENTHS 20
#define UG_RECOVER_MIN_TENTHS     10
#define UG_RECOVER_MAX_TENTHS     50
#define UG_RECOVER_STEP_TENTHS     5

#define UG_DEFAULT_USAGE_MINUTES 20
#define UG_DEFAULT_BREAK_MINUTES 30
#define UG_MIN_MINUTES 1
#define UG_MAX_MINUTES 240

#define UG_MINUTES_PER_DAY 1440
#define UG_SLEEP_DEFAULT_START_MINUTE 1260
#define UG_SLEEP_DEFAULT_END_MINUTE 420

typedef enum {
    UGPhaseUsage = 0,
    UGPhaseBreak = 1
} UGPhase;

typedef enum {
    UGEventNone = 0,
    UGEventBreakBegan = 1 << 0,
    UGEventBreakEnded = 1 << 1,
    UGEventOverrideEnded = 1 << 2
} UGEvent;

typedef struct {
    int enabled;
    int phase;              /* UGPhase */
    int usageMinutes;
    int breakMinutes;
    long long remaining;    /* seconds left in the current phase */
    long long lastWall;     /* wall clock (epoch seconds) of the last tick */
    long long overrideUntil;/* wall clock when the parent override expires; 0 = none */
    int recoverTenths;      /* idle seconds per usage second ×10, 10..50 */
    long long idleTenths;   /* leftover idle time waiting for a whole credit second */
    int sleepEnabled;
    int sleepStartMinute;
    int sleepEndMinute;
    long long sleepOverrideUntil;
    long long sleepForceUntil;
} UGState;

/* Fresh state: enabled, usage phase, configured durations, full allowance. */
void ug_state_defaults(UGState *state, long long now);

/* Restores a state loaded from disk. An interrupted usage phase gets no credit
 * for the downtime; an interrupted break continues to elapse in real time. */
void ug_state_startup(UGState *state, long long now);

/* Handles a backwards wall-clock step (now < lastWall): rebases the pause and
 * sleep deadlines to keep their remaining time from the new clock, clears
 * deadlines already spent, and re-anchors lastWall to `now`. Returns 1 when a
 * rollback was handled, 0 when state is NULL or the clock did not go back. */
int ug_handle_clock_rollback(UGState *state, long long now);

/* Advances the machine. screenOn/unlocked gate usage accrual: when the device
 * is idle (screen off or locked) the elapsed wall time is credited back to the
 * usage allowance at the recovery factor instead of being spent; a break always
 * elapses in real time. A parent override is anchored in wall time: it
 * expires at exactly overrideUntil, so the break it paused still ends on time,
 * and a backwards clock jump shrinks it instead of extending it. Returns a
 * mask of UGEvent bits. */
int ug_tick(UGState *state, long long now, int screenOn, int unlocked);

/* Inactive -> active transition. In the usage phase the inactive gap is
 * credited back as usage allowance at the recovery factor (capped at the
 * configured duration), then the anchor moves to `now`: the inactive gap is
 * idle time, not usage spent. While disabled only the anchor moves; a live
 * pause is left untouched because ug_tick owns its expiry boundary. A break
 * keeps its anchor: it elapses in real time regardless. */
void ug_recover_idle_and_rebase(UGState *state, long long now);

/* True when the overlay must be visible. */
int ug_is_locked(const UGState *state, long long now);
int ug_is_overridden(const UGState *state, long long now);
long long ug_override_remaining(const UGState *state, long long now);

/* Parent actions. */
void ug_reset(UGState *state, long long now);
void ug_start_break(UGState *state, long long now);
void ug_pause(UGState *state, long long now, int minutes);

/* Ends a pause immediately. Clears overrideUntil and re-anchors lastWall to
 * `now`: the cycle was frozen while paused, so the first tick after a resume
 * must count only the time since the resume — never the pause itself, which
 * for a break would otherwise be subtracted from the countdown. Phase,
 * remaining, durations and enabled keep their values, so the cycle simply
 * resumes from where the pause froze it. No-op when not paused. */
void ug_resume(UGState *state, long long now);
void ug_set_enabled(UGState *state, int enabled, long long now);
void ug_set_usage_minutes(UGState *state, int minutes);
void ug_set_break_minutes(UGState *state, int minutes);

/* Sets the idle recovery factor, clamped to 10..50 and snapped to a multiple
 * of 5 (×1.0 .. ×5.0 in 0.5 steps). */
void ug_set_recover_tenths(UGState *state, int tenths);

/* Formats the factor as "2,5" (comma decimal separator). Returns the number
 * of bytes written (excluding the NUL), or 0 when the buffer is too small. */
size_t ug_format_recover_factor(int tenths, char *buffer, size_t capacity);

/* Strictly parses "1", "2,5" or "2.5" into tenths. Accepts only 10..50 that
 * are multiples of 5; returns 1 on success, 0 otherwise. */
int ug_parse_recover_factor(const char *text, int *tenths);

/* "key=value;" text form. Returns the number of bytes written (excluding the
 * NUL), or 0 when the buffer is too small. */
size_t ug_serialize(const UGState *state, char *buffer, size_t capacity);

/* Parses the output of ug_serialize. Returns 1 on success. Missing keys keep
 * the values already in *state; malformed input returns 0. */
int ug_deserialize(UGState *state, const char *text, long long now);

/* MM:SS for any non-negative second count ("00:00" .. "999:59"). */
size_t ug_format_mmss(long long seconds, char *buffer, size_t capacity);

/* "HH:MM" for a minute of day in 0..1439. Returns 5 on success, 0 when the
 * buffer is too small (capacity < 6) or the minute is out of range. */
size_t ug_format_hhmm(int minuteOfDay, char *buffer, size_t capacity);

/* Strictly parses a 24h "HH:MM" (exactly 5 chars, 00:00..23:59) into a
 * minute of day. Returns 1 on success, 0 otherwise; *minuteOfDay is left
 * untouched on failure. */
int ug_parse_hhmm(const char *text, int *minuteOfDay);

/* Pure schedule window check: 0 for an out-of-range minute or when start ==
 * end; otherwise [start, end) with midnight wrap when start > end. */
int ug_sleep_window_active(const UGState *state, int minuteOfDay);

/* True when the sleep schedule or a forced sleep is in effect. */
int ug_sleep_active(const UGState *state, long long now, int minuteOfDay);

/* Epoch of the next local minute-of-day == sleepEndMinute strictly after
 * `now`, aligned to a whole minute. */
long long ug_sleep_next_end_epoch(const UGState *state, long long now,
                                  int minuteOfDay);

/* True when the sleep schedule or a forced sleep covered any part of the
 * unticked interval (from, to), excluding time suppressed by a dismiss. The
 * scheduled window is walked in local calendar days so local-time bounds and
 * DST shifts stay correct even when no tick ran across the gap. */
int ug_sleep_overlaps_gap(const UGState *state, long long from, long long to);

/* Parent actions. Dismiss is a no-op unless sleep is active; it suppresses
 * sleep until the current/next wake boundary and clears any forced sleep. */
void ug_sleep_dismiss(UGState *state, long long now, int minuteOfDay);
void ug_sleep_force(UGState *state, long long now, int minuteOfDay);

/* Freezes the cycle while sleep is active: moves lastWall to `now` only. */
void ug_sleep_hold(UGState *state, long long now);

/* Clears expired sleep override/force deadlines (deadline <= now). */
void ug_sleep_prune(UGState *state, long long now);

void ug_set_sleep_enabled(UGState *state, int enabled);
void ug_set_sleep_start_minute(UGState *state, int minute);
void ug_set_sleep_end_minute(UGState *state, int minute);

#endif /* UG_GUARD_CORE_H */
