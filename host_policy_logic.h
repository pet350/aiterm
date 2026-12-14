// Part of project: aiterm
// host_policy_logic.h
// Header file for Host policy management
// By: Peter Talbott
// With assistance from OpenAI
// December 2026

#ifndef HOST_POLICY_LOGIC_H
#define HOST_POLICY_LOGIC_H

#include <time.h>

/* Pure availability classification, independent of GTK, DB and AI. */
int host_policy_fresh(time_t sample, time_t now, unsigned max_age);

const char *host_policy_classify(const char *expectation, int enabled,
                                int fresh_success, int fresh_failure, int old_evidence);

/* Normal/high/critical notify; low/ignored are retained without automatic reports. */
int host_service_level_valid(const char *level);
int host_service_unit_valid(const char *unit);
int host_maintenance_active(time_t start, time_t end, time_t now);
int host_event_suppressed(const char *level, int maintenance);

/* 0=no event, 1=new observation, 2=still failed after suppression, 3=no longer listed. */
int host_service_transition(int previously_failed, int previously_suppressed,
                            int currently_failed, int complete, int suppressed);

#endif
