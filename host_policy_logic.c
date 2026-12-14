// Part of project: aiterm
// host_policy_logic.c
// Functions for Host policy management
// By: Peter Talbott
// With assistance from OpenAI
// December 2026


#include "host_policy_logic.h"
#include <string.h>

int host_policy_fresh(time_t sample, time_t now, unsigned max_age)
{
    return sample > 0 && sample <= now && difftime(now, sample) <= max_age;
}

const char *host_policy_classify(const char *expectation, int enabled,
                                int fresh_success, int fresh_failure, int old_evidence)
{
    if (!enabled) return "Monitoring paused/stopped; current availability unknown";
    if (fresh_success) return "Recently observed (not a guarantee of service health)";
    if (!strcmp(expectation, "always")) {
        if (fresh_failure) return "Expected available; collection failed (verify connectivity)";
        if (old_evidence) return "Expected available; telemetry stale or cached (verify connectivity)";
        return "Expected available; no live evidence yet";
    }
    if (!strcmp(expectation, "intermittent")) {
        if (fresh_failure) return "Intermittent host; collection failed (absence may be expected)";
        if (old_evidence) return "Intermittent host; telemetry stale or cached";
        return "Intermittent host; no live evidence yet";
    }
    if (fresh_failure) return "Collection failed; availability unknown";
    if (old_evidence) return "Telemetry stale or cached; availability unknown";
    return "No live evidence; availability unknown";
}

int host_service_level_valid(const char *level)
{
    return level && (!strcmp(level,"critical") || !strcmp(level,"high") ||
        !strcmp(level,"normal") || !strcmp(level,"low") || !strcmp(level,"ignored"));
}

int host_service_unit_valid(const char *unit)
{
    if (!unit) return 0;
    size_t n=strlen(unit);
    if(n<=8 || n>255 || strcmp(unit+n-8,".service")) return 0;
    for(size_t i=0;i<n;i++) {
        unsigned char c=unit[i];
        if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||strchr("._@:-\\",c))) return 0;
    }
    return 1;
}

int host_maintenance_active(time_t start,time_t end,time_t now)
{ return start>0 && end>start && now>=start && now<end; }
int host_event_suppressed(const char *level,int maintenance)
{ return maintenance || (level && (!strcmp(level,"low") || !strcmp(level,"ignored"))); }
int host_service_transition(int previous,int was_suppressed,int current,int complete,int suppressed)
{
    if(current && !previous) return 1;
    if(current && was_suppressed && !suppressed) return 2;
    if(!current && previous && complete) return 3;
    return 0;
}
