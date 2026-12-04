#ifndef SAREWRITE_GAME_CLOCK_H
#define SAREWRITE_GAME_CLOCK_H

#include <stdint.h>

typedef struct {
    unsigned hour, minute, day, month, weekday;
    uint32_t minutes_passed;
} sa_clock;

// One GTA game minute elapses per real second. Returns true on an hour boundary.
static inline int sa_clock_next_minute(sa_clock *clock) {
    static const uint8_t days[12] = {31, 29, 31, 30, 31, 30,
                                     31, 31, 30, 31, 30, 31};
    clock->minutes_passed++;
    if (++clock->minute < 60) return 0;
    clock->minute = 0;
    if (++clock->hour < 24) return 1;
    clock->hour = 0;
    if (!clock->month || clock->month > 12) clock->month = 1;
    if (!clock->day) clock->day = 1;
    clock->weekday = clock->weekday >= 7 ? 1 : clock->weekday + 1;
    if (++clock->day > days[clock->month - 1]) {
        clock->day = 1;
        clock->month = clock->month >= 12 ? 1 : clock->month + 1;
    }
    return 1;
}

#endif
