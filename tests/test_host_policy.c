#include "../host_policy_logic.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void)
{
    assert(host_policy_fresh(100,1000,900));
    assert(!host_policy_fresh(99,1000,900));
    assert(!host_policy_fresh(1001,1000,900));
    assert(!host_policy_fresh(0,1000,900));
    assert(strstr(host_policy_classify("always",1,0,1,1),"collection failed"));
    assert(strstr(host_policy_classify("always",1,0,0,1),"stale"));
    assert(strstr(host_policy_classify("always",1,0,0,0),"no live evidence"));
    assert(strstr(host_policy_classify("intermittent",1,0,1,1),"absence may be expected"));
    assert(strstr(host_policy_classify("unmanaged",1,0,1,1),"unknown"));
    assert(strstr(host_policy_classify("unspecified",1,0,0,0),"unknown"));
    assert(strstr(host_policy_classify("always",1,1,1,1),"Recently observed"));
    assert(strstr(host_policy_classify("always",0,1,1,1),"paused/stopped"));
    puts("PASS: 12 availability and freshness assertions");
    return 0;
}
