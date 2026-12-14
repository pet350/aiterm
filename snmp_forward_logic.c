// part of aiterm project
// snmp_forward_logic.c
// Provider-independent SNMP forwarding scheduler logic
// By: Peter Talbott
// Assisted by: OpenAI
// December 2026

#include "snmp_forward_logic.h"
#include <stdlib.h>
#include <errno.h>

bool snmp_forward_parse_interval(const char *text, int *seconds)
{
    if (!text || !*text || !seconds) return false;
    for (const char *p = text; *p; ++p)
        if (*p < '0' || *p > '9') return false;
    errno = 0;
    long value = strtol(text, NULL, 10);
    if (errno || value < SNMP_FORWARD_MIN_SEC || value > SNMP_FORWARD_MAX_SEC)
        return false;
    *seconds = (int)value;
    return true;
}

bool snmp_forward_due(bool enabled, bool automatic, bool pending,
                      bool suspended, bool busy, uint64_t batch,
                      uint64_t last_batch, int64_t now_us,
                      int64_t last_attempt_us, int seconds,
                      int64_t retry_after_us)
{
    if (!enabled || suspended || busy || !batch || now_us < retry_after_us)
        return false;
    if (pending) return true;
    if (!automatic || batch == last_batch) return false;
    if (seconds < SNMP_FORWARD_MIN_SEC || seconds > SNMP_FORWARD_MAX_SEC)
        seconds = SNMP_FORWARD_DEFAULT_SEC;
    return !last_attempt_us || (now_us >= last_attempt_us &&
           now_us - last_attempt_us >= (int64_t)seconds * 1000000);
}
