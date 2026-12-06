#include "host_correlation_logic.h"
#include <string.h>

int host_correlation_family(int kind)
{
    switch(kind) {
    case HOST_CORR_SSH_FAILURE: case HOST_CORR_LINK_DOWN: case HOST_CORR_INTERFACE_ERRORS: return HOST_CORR_FAMILY_NETWORK;
    case HOST_CORR_MEMORY: return HOST_CORR_FAMILY_MEMORY;
    case HOST_CORR_DISK: return HOST_CORR_FAMILY_DISK;
    case HOST_CORR_SWAP: return HOST_CORR_FAMILY_SWAP;
    case HOST_CORR_REBOOT: return HOST_CORR_FAMILY_REBOOT;
    default: return 0;
    }
}
const char *host_correlation_kind_name(int kind)
{
    switch(kind) {
    case HOST_CORR_SSH_FAILURE: return "SSH collection failed";
    case HOST_CORR_LINK_DOWN: return "interface operational down";
    case HOST_CORR_INTERFACE_ERRORS: return "interface error-rate alarm";
    case HOST_CORR_MEMORY: return "memory pressure";
    case HOST_CORR_DISK: return "root disk pressure";
    case HOST_CORR_SWAP: return "swap pressure";
    case HOST_CORR_REBOOT: return "possible reboot";
    default: return "unclassified";
    }
}
const char *host_correlation_family_name(int family)
{
    switch(family) {
    case HOST_CORR_FAMILY_NETWORK: return "Connectivity / interface symptoms";
    case HOST_CORR_FAMILY_MEMORY: return "Concurrent memory pressure";
    case HOST_CORR_FAMILY_DISK: return "Concurrent root disk pressure";
    case HOST_CORR_FAMILY_SWAP: return "Concurrent swap pressure";
    case HOST_CORR_FAMILY_REBOOT: return "Possible reboots";
    default: return "Unclassified";
    }
}
static int ascii_lower(int c) {return c>='A'&&c<='Z'?c-'A'+'a':c;}
static int same_host(const char *a,const char *b)
{
    size_t na=strlen(a),nb=strlen(b);
    while(na&&a[na-1]=='.') --na;
    while(nb&&b[nb-1]=='.') --nb;
    if(na!=nb) return 0;
    for(size_t i=0;i<na;i++) if(ascii_lower((unsigned char)a[i])!=ascii_lower((unsigned char)b[i]))return 0;
    return 1;
}
int host_correlation_link_down(const char *value)
{
    if(!value)return 0;
    while(*value==' '||*value=='\t')value++;
    if(!strncmp(value,"INTEGER:",8))value+=8;
    while(*value==' '||*value=='\t')value++;
    /* Net-SNMP numeric or enumerated ifOperStatus; do not treat a timeout,
     * unknown, dormant or administratively unobserved state as link down. */
    size_t n=strlen(value);
    while(n&&(value[n-1]==' '||value[n-1]=='\t'||value[n-1]=='\n'||value[n-1]=='\r'))n--;
    const char *const values[]={"2","7","down(2)","lowerLayerDown(7)","down","lowerLayerDown"};
    for(size_t i=0;i<sizeof(values)/sizeof(values[0]);i++)if(strlen(values[i])==n&&!memcmp(value,values[i],n))return 1;
    return 0;
}
size_t host_correlation_select(size_t n,const char *const hosts[],const time_t times[],
    const int kinds[],const unsigned char eligible[],const unsigned char scoped[],
    time_t now,int family,size_t output[])
{
    if(n>HOST_CORRELATION_MAX_EVENTS||family<1||family>HOST_CORR_FAMILY_LAST)return 0;
    size_t order[HOST_CORRELATION_MAX_EVENTS], count=0;
    for(size_t i=0;i<n;i++) {
        if(!eligible[i]||!hosts[i]||!*hosts[i]||times[i]<=0||times[i]>now||
           difftime(now,times[i])>HOST_CORRELATION_LOOKBACK||host_correlation_family(kinds[i])!=family)continue;
        size_t j=count++;
        while(j&&times[order[j-1]]<times[i]){order[j]=order[j-1];j--;}
        order[j]=i;
    }
    for(size_t end=0;end<count;end++) {
        size_t last=end+1;
        while(last<count&&difftime(times[order[end]],times[order[last]])<=HOST_CORRELATION_WINDOW)last++;
        /* Quickly reject unscoped and single-host windows; avoid repeatedly
         * building a host set for a large buffer of same-host observations. */
        int matched=0,distinct=0;
        for(size_t j=end;j<last;j++) {
            if(scoped[order[j]])matched=1;
            if(!same_host(hosts[order[end]],hosts[order[j]]))distinct=1;
            if(matched&&distinct)break;
        }
        if(!matched||!distinct)continue;
        size_t used=0;
        for(int pass=1;pass>=0;pass--)for(size_t j=end;j<last;j++) {
            size_t i=order[j];
            if((scoped[i]!=0)!=pass)continue;
            int seen=0;
            for(size_t k=0;k<used;k++)if(same_host(hosts[output[k]],hosts[i])){seen=1;break;}
            if(!seen)output[used++]=i;
        }
        return used;
    }
    return 0;
}
