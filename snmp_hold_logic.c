// part of aiterm project
// snmp_hold_logic.c
// Functions for temporarily 
// disabling unresponsive SNMP hosts
// By: Peter Talbott
// Assisted by: OpenAI

#include "snmp_hold_logic.h"
#include <errno.h>
#include <stdlib.h>
#include <limits.h>

int snmp_hold_blocked(int64_t deadline, int64_t now)
{
    return deadline > 0 && now < deadline;
}

int snmp_hold_record(unsigned threshold, unsigned seconds, int result,
                     int64_t now, unsigned *streak, int64_t *deadline)
{
    if (!threshold) { *streak = 0; *deadline = 0; return 0; }
    if (result == SNMP_HOLD_RESPONSE) {
        int recovered = *deadline != 0;
        *streak = 0; *deadline = 0;
        return recovered ? -1 : 0;
    }
    if (result != SNMP_HOLD_TIMEOUT) return 0;
    if (*streak < UINT_MAX) ++*streak;
    if (*deadline || *streak >= threshold) {
        *deadline = now > INT64_MAX - (int64_t)seconds ? INT64_MAX : now + seconds;
        return 1;
    }
    return 0;
}

int snmp_hold_parse(const char *text, unsigned minimum, unsigned maximum,
                    unsigned *value)
{
    if (!text || !*text || !value) return 0;
    for (const char *p = text; *p; ++p)
        if (*p < '0' || *p > '9') return 0;
    errno = 0;
    char *end;
    unsigned long n = strtoul(text, &end, 10);
    if (errno || *end || n < minimum || n > maximum) return 0;
    *value = (unsigned)n;
    return 1;
}
