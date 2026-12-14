// part of aiterm project
// snmp_forward_logic.h
// SNMP forwarding scheduling interface
// By: Peter Talbott
// Assisted by: OpenAI
// December 2026

/* Provider-independent SNMP forwarding admission rules. */
#ifndef SNMP_FORWARD_LOGIC_H
#define SNMP_FORWARD_LOGIC_H

#include <stdint.h>
#include <stdbool.h>

#define SNMP_FORWARD_DEFAULT_SEC 300
#define SNMP_FORWARD_MIN_SEC 10
#define SNMP_FORWARD_MAX_SEC 86400

bool snmp_forward_parse_interval(const char *text, int *seconds);
bool snmp_forward_due(bool enabled, bool automatic, bool pending,
                      bool suspended, bool busy, uint64_t batch,
                      uint64_t last_batch, int64_t now_us,
                      int64_t last_attempt_us, int seconds,
                      int64_t retry_after_us);

#endif
