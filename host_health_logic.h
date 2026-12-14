// Part of project: aiterm
// host_health_logic.h
// Pure infrastructure health classification
// By: Peter Talbott
// With assistance from OpenAI
// December 2026

#ifndef HOST_HEALTH_LOGIC_H
#define HOST_HEALTH_LOGIC_H

#include <time.h>

typedef enum { 
    HEALTH_ATTENTION, 
    HEALTH_OBSERVED, 
    HEALTH_UNKNOWN, 
    HEALTH_PAUSED, 
    HEALTH_COUNT 
} HostHealthState;

double host_health_percent(double used, double total);

HostHealthState host_health_classify(int monitoring, int fresh_success, int issue, int expected_always);

const char *host_health_name(HostHealthState state);

unsigned host_health_window(unsigned interval);

#endif
