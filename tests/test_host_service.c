#include "../host_policy_logic.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    assert(host_service_level_valid("critical") && host_service_level_valid("normal") && host_service_level_valid("ignored"));
    assert(!host_service_level_valid(NULL) && !host_service_level_valid("CRITICAL"));
    assert(host_service_unit_valid("sshd.service") && host_service_unit_valid("getty@tty1.service") && host_service_unit_valid("foo\\x2dbar.service"));
    assert(!host_service_unit_valid("*.service") && !host_service_unit_valid("sshd") && !host_service_unit_valid("bad\n.service") && !host_service_unit_valid(".service"));
    puts("PASS: service identity and levels");
    assert(!host_maintenance_active(100,200,99) && host_maintenance_active(100,200,100));
    assert(host_maintenance_active(100,200,199) && !host_maintenance_active(100,200,200));
    assert(!host_maintenance_active(0,0,100) && !host_maintenance_active(200,100,150));
    puts("PASS: maintenance start inclusive/end exclusive");
    assert(!host_event_suppressed("critical",0) && !host_event_suppressed("high",0) && !host_event_suppressed("normal",0));
    assert(host_event_suppressed("ignored",0) && host_event_suppressed("low",0) && host_event_suppressed("critical",1));
    puts("PASS: event eligibility");
    assert(host_service_transition(0,0,1,1,0)==1);
    assert(host_service_transition(1,0,1,1,0)==0);
    assert(host_service_transition(1,1,1,1,0)==2);
    assert(host_service_transition(1,1,1,1,1)==0);
    assert(host_service_transition(1,0,0,0,0)==0);
    assert(host_service_transition(1,0,0,1,0)==3);
    puts("PASS: first observation, no duplicate, re-alert after suppression, incomplete list");
    return 0;
}
