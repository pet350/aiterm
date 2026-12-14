// Part of project: aiterm
// host_health_logic.c
// Pure infrastructure health classification
// By: Peter Talbott
// With assistance from OpenAI
// December 2026
#include "host_health_logic.h"
#include <math.h>
#include <limits.h>
double host_health_percent(double used,double total)
{
    return isfinite(used) && isfinite(total) && total>0 && used>=0 && used<=total ? 100.0*(used/total) : -1.0;
}
HostHealthState host_health_classify(int monitoring,int fresh_success,int issue,int expected_always)
{
    if(!monitoring) return HEALTH_PAUSED;
    if(issue || (!fresh_success && expected_always)) return HEALTH_ATTENTION;
    return fresh_success ? HEALTH_OBSERVED : HEALTH_UNKNOWN;
}
const char *host_health_name(HostHealthState state)
{
    static const char *const names[]={"Attention", "Observed", "Unknown", "Paused"};
    return state>=0 && state<HEALTH_COUNT ? names[state] : "Unknown";
}
unsigned host_health_window(unsigned interval)
{
    if(interval>UINT_MAX/3u) return UINT_MAX;
    unsigned age=interval*3u;
    return age<900u?900u:age;
}
