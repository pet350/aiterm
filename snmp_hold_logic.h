// part of aiterm project
// snmp_hold_logic.h
// Header file for temporarily 
// disabling unresponsive SNMP hosts
// By: Peter Talbott
// Assisted by: OpenAI

#ifndef SNMP_HOLD_LOGIC_H
#define SNMP_HOLD_LOGIC_H

#include <stdint.h>

#define SNMP_HOLD_DEFAULT_THRESHOLD 3u
#define SNMP_HOLD_DEFAULT_SECONDS 900u
#define SNMP_HOLD_MAX_THRESHOLD 100u
#define SNMP_HOLD_MIN_SECONDS 10u
#define SNMP_HOLD_MAX_SECONDS 86400u
#define SNMP_HOLD_TIMEOUT (-1)
#define SNMP_HOLD_OTHER 0
#define SNMP_HOLD_RESPONSE 1

/* Monotonic seconds; zero deadline means no hold. Caller serializes state. */
int snmp_hold_blocked(int64_t deadline, int64_t now);

int snmp_hold_record(unsigned threshold, unsigned seconds, int result,
                     int64_t now, unsigned *streak, int64_t *deadline);

int snmp_hold_parse(const char *text, unsigned minimum, unsigned maximum,
                    unsigned *value);

#endif
