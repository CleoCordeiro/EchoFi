#include "schedule.h"

bool schedule_time_is_valid(time_t now)
{
    /* 2025-01-01 00:00:00 UTC. Antes disso o relógio ainda não foi acertado. */
    return now >= 1735689600;
}

bool schedule_in_quiet(time_t t, int quiet_start_h, int quiet_end_h)
{
    if (quiet_start_h == quiet_end_h) return false;
    struct tm lt;
    localtime_r(&t, &lt);
    int h = lt.tm_hour;
    if (quiet_start_h < quiet_end_h) {
        return h >= quiet_start_h && h < quiet_end_h;
    }
    return h >= quiet_start_h || h < quiet_end_h;
}

uint32_t schedule_seconds_until_hour(time_t now, int hour)
{
    struct tm lt;
    localtime_r(&now, &lt);
    lt.tm_hour = hour;
    lt.tm_min = 0;
    lt.tm_sec = 0;
    lt.tm_isdst = -1;
    time_t target = mktime(&lt);
    if (target <= now) {
        lt.tm_mday += 1;
        lt.tm_isdst = -1;
        target = mktime(&lt);
    }
    return (uint32_t) (target - now);
}

uint32_t schedule_next_sleep_s(time_t now, uint32_t interval_s,
                               int quiet_start_h, int quiet_end_h)
{
    if (schedule_in_quiet(now + interval_s, quiet_start_h, quiet_end_h)) {
        return schedule_seconds_until_hour(now, quiet_end_h);
    }
    return interval_s;
}
