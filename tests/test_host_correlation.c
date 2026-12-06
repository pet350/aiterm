#include "../host_correlation_logic.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define N 10
int main(void)
{
    const char *hosts[N]={"xen.example","XEN.EXAMPLE.","router.example","server.example","old.example","maintenance.example","future.example","disk.example","other.example","restored.example"};
    time_t times[N]={9900,9950,9700,9000,6399,9990,10001,9900,9800,9900};
    int kinds[N]={HOST_CORR_SSH_FAILURE,HOST_CORR_SSH_FAILURE,HOST_CORR_LINK_DOWN,HOST_CORR_SSH_FAILURE,HOST_CORR_INTERFACE_ERRORS,HOST_CORR_SSH_FAILURE,HOST_CORR_LINK_DOWN,HOST_CORR_DISK,HOST_CORR_NONE,HOST_CORR_SSH_FAILURE};
    unsigned char eligible[N]={1,1,1,1,1,0,1,1,1,0}, scoped[N]={1,1,0,0,0,0,0,0,0,0};
    size_t out[N];
    size_t n=host_correlation_select(N,hosts,times,kinds,eligible,scoped,10000,HOST_CORR_FAMILY_NETWORK,out);
    assert(n==2 && out[0]==1 && out[1]==2);
    puts("PASS: latest fixed window, mixed connectivity, alias deduplication, suppressed/stale/future exclusion");
    scoped[0]=scoped[1]=0;scoped[3]=1;
    n=host_correlation_select(N,hosts,times,kinds,eligible,scoped,10000,HOST_CORR_FAMILY_NETWORK,out);
    assert(n==3 && out[0]==3 && out[1]==0 && out[2]==2);
    puts("PASS: scoped older anchor and inclusive 900-second boundary; peer names retained");
    times[3]=8999;
    n=host_correlation_select(N,hosts,times,kinds,eligible,scoped,10000,HOST_CORR_FAMILY_NETWORK,out);
    assert(n==2 && out[0]==3 && out[1]==2); /* no transitive chaining to xen */
    puts("PASS: no transitive time chaining");
    memset(scoped,0,sizeof(scoped));scoped[7]=1;
    assert(!host_correlation_select(N,hosts,times,kinds,eligible,scoped,10000,HOST_CORR_FAMILY_DISK,out));
    assert(!host_correlation_select(N,hosts,times,kinds,eligible,scoped,10000,HOST_CORR_FAMILY_NETWORK,out));
    kinds[8]=HOST_CORR_DISK;
    assert(host_correlation_select(N,hosts,times,kinds,eligible,scoped,10000,HOST_CORR_FAMILY_DISK,out)==2);
    puts("PASS: scope restriction, same-metric resource grouping, unrelated-family isolation");
    assert(host_correlation_link_down("INTEGER: down(2)"));
    assert(host_correlation_link_down("INTEGER: 7"));
    assert(host_correlation_link_down("lowerLayerDown(7)"));
    assert(!host_correlation_link_down("INTEGER: up(1)"));
    assert(!host_correlation_link_down("TIMEOUT"));
    assert(!host_correlation_link_down("INTEGER: unknown(4)"));
    puts("PASS: explicit interface-down decoding; no timeout or unknown inference");
    const char *many[HOST_CORRELATION_MAX_EVENTS];time_t t[HOST_CORRELATION_MAX_EVENTS];int k[HOST_CORRELATION_MAX_EVENTS];
    unsigned char e[HOST_CORRELATION_MAX_EVENTS],s[HOST_CORRELATION_MAX_EVENTS];size_t o[HOST_CORRELATION_MAX_EVENTS];
    for(size_t i=0;i<HOST_CORRELATION_MAX_EVENTS;i++){many[i]=i%2?"SAME.example.":"same.example";t[i]=10000-(time_t)i;k[i]=HOST_CORR_SSH_FAILURE;e[i]=s[i]=1;}
    assert(!host_correlation_select(HOST_CORRELATION_MAX_EVENTS,many,t,k,e,s,10000,HOST_CORR_FAMILY_NETWORK,o));
    many[511]="distinct.example";
    assert(host_correlation_select(HOST_CORRELATION_MAX_EVENTS,many,t,k,e,s,10000,HOST_CORR_FAMILY_NETWORK,o)==2);
    assert(!host_correlation_select(HOST_CORRELATION_MAX_EVENTS+1,many,t,k,e,s,10000,HOST_CORR_FAMILY_NETWORK,o));
    puts("PASS: 512-event bound and same-host rejection");
    return 0;
}
