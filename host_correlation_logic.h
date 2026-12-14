// part of the aiterm project
// host_correlation_logic.h
// Header file
// Portable correlation rules; no GTK, database or AI dependencies.
// By: Peter Talbott
// Assisted By: OpenAI

#ifndef HOST_CORRELATION_LOGIC_H
#define HOST_CORRELATION_LOGIC_H

#include <stddef.h>
#include <time.h>

#define HOST_CORRELATION_MAX_EVENTS 512u
#define HOST_CORRELATION_WINDOW 900u
#define HOST_CORRELATION_LOOKBACK 3600u

enum {
    HOST_CORR_NONE = 0, HOST_CORR_SSH_FAILURE, HOST_CORR_LINK_DOWN,
    HOST_CORR_INTERFACE_ERRORS, HOST_CORR_MEMORY, HOST_CORR_DISK,
    HOST_CORR_SWAP, HOST_CORR_REBOOT
};

enum {
    HOST_CORR_FAMILY_NETWORK = 1, HOST_CORR_FAMILY_MEMORY,
    HOST_CORR_FAMILY_DISK, HOST_CORR_FAMILY_SWAP, HOST_CORR_FAMILY_REBOOT,
    HOST_CORR_FAMILY_LAST = HOST_CORR_FAMILY_REBOOT
};

int host_correlation_family(int kind);
int host_correlation_link_down(const char *value);

const char *host_correlation_kind_name(int kind);
const char *host_correlation_family_name(int family);


/* Latest qualifying window, at least two distinct names and one scoped event.
 * Input arrays share n indices; eligible excludes suppressed/invalid evidence.
 * Returns one index per distinct host, scoped representatives first. Output
 * capacity must be n. No transitive time chaining; no host alias resolution. */
size_t host_correlation_select(size_t n, const char *const hosts[],
    const time_t times[], const int kinds[], const unsigned char eligible[],
    const unsigned char scoped[], time_t now, int family, size_t output[]);


#endif
