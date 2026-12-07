/*
 * UGGuardCore.h - deterministic usage/break cycle state machine.
 *
 * Pure C99: no Foundation, no UIKit, no allocation. This source is compiled
 * both into the tweak and into the host-side unit tests.
 */

#ifndef UG_GUARD_CORE_H
#define UG_GUARD_CORE_H

#include <stddef.h>

/* Serialized form fits comfortably in this buffer (worst case < 128 bytes). */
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
} UGState;

/* Fresh state: enabled, usage phase, configured durations, full allowance. */
void ug_state_defaults(UGState *state, long long now);

/* Restores a state loaded from disk. An interrupted usage phase gets no credit
 * for the downtime; an interrupted break continues to elapse in real time. */
void ug_state_startup(UGState *state, long long now);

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

#endif /* UG_GUARD_CORE_H */
