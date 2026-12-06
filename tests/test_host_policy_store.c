/* Run in an isolated temporary XDG config directory; no database or GTK UI. */
#include "../host_policy.h"
#include "../host_analysis.h"
#include <glib/gstdio.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>

gboolean host_analysis_is_enabled(AppContext *app) { return app->sys.host_analysis_enabled; }
static void expect(AppContext *app,const char *name,const char *needle)
{
    gchar *s=host_policy_describe(app,name);assert(strstr(s,needle));g_free(s);
}
int main(void)
{
    GError *err=NULL;
    gchar *dir=g_dir_make_tmp("aiterm-policy-XXXXXX",&err);assert(dir && !err);
    assert(g_setenv("XDG_CONFIG_HOME",dir,TRUE));
    AppContext *app=g_new0(AppContext,1);
    HostAnalysisContext *c=&app->host_analysis;
    assert(!pthread_mutex_init(&c->mutex,NULL));c->initialized=TRUE;c->running=TRUE;c->refresh_interval=300;app->sys.host_analysis_enabled=TRUE;
    host_policy_init(app);assert(c->policy.readable);
    HostPolicy p;host_policy_get(app,"xen.example",&p);assert(!strcmp(p.expectation,"unspecified"));
    assert(host_policy_set(app,"XEN.Example.","hypervisor","always",&err));assert(!err);
    host_policy_get(app,"xen.example",&p);assert(!strcmp(p.role,"hypervisor")&&!strcmp(p.expectation,"always"));
    assert(!host_policy_set(app,"*","server","always",&err));g_clear_error(&err);
    assert(!host_policy_set(app,"xen.example","invalid","always",&err));g_clear_error(&err);
    expect(app,"xen.example","no live evidence yet");
    HostDetails *h=&c->hosts[c->count++];g_strlcpy(h->hostname,"xen.example",sizeof(h->hostname));
    h->source_flags=HOST_COLLECTOR_SSH;h->remote_linux_collected_at=time(NULL);h->remote_linux_result=HOST_COLLECT_OK;
    expect(app,"xen.example","telemetry stale"); /* restored, not live */
    h->remote_linux_live=TRUE;expect(app,"xen.example","Recently observed");
    h->remote_linux_result=HOST_COLLECT_ERROR;expect(app,"xen.example","collection failed");
    c->snmp_observations=g_new0(HostSnmpObservation,1);c->snmp_observation_count=1;
    c->snmp_observations[0].sampled_at=time(NULL);c->snmp_observations[0].sample_valid=TRUE;
    expect(app,"xen.example","Recently observed");
    c->snmp_observations[0].sample_valid=FALSE;expect(app,"xen.example","collection failed");
    c->running=FALSE;expect(app,"xen.example","paused/stopped");c->running=TRUE;
    host_policy_destroy(app);host_policy_init(app);assert(c->policy.readable);
    host_policy_get(app,"XEN.EXAMPLE.",&p);assert(!strcmp(p.role,"hypervisor"));
    assert(host_policy_remove(app,"xen.example",&err));assert(!err);
    host_policy_destroy(app);host_policy_init(app);assert(c->policy.readable);
    host_policy_get(app,"xen.example",&p);assert(!strcmp(p.expectation,"unspecified"));
    char level[16];HostMaintenance w;gint64 utc;
    assert(host_maintenance_parse_utc("2027-01-02T03:04:05Z",&utc));
    assert(!host_maintenance_parse_utc("2027-02-30T03:04:05Z",&utc));
    assert(!host_maintenance_parse_utc("2027-01-02T03:04:05",&utc));
    assert(host_service_set(app,"XEN.Example.","sshd.service","critical",&err));
    assert(host_service_set(app,"xen.example","foo\\x2dbar.service","low",&err));
    host_service_get(app,"xen.example","sshd.service",level);assert(!strcmp(level,"critical"));
    host_service_get(app,"other.example","sshd.service",level);assert(!strcmp(level,"normal"));
    assert(!host_service_set(app,"xen.example","*.service","low",&err));g_clear_error(&err);
    gint64 now=time(NULL);assert(host_maintenance_set(app,"xen.example",now,now+3600,"test maintenance",&err));
    assert(!host_maintenance_set(app,"xen.example",now,now-1,"invalid",&err));g_clear_error(&err);
    assert(host_policy_set(app,"xen.example","server","always",&err));
    assert(host_policy_remove(app,"xen.example",&err)); /* independent groups */
    host_policy_destroy(app);host_policy_init(app);
    host_service_get(app,"XEN.Example.","sshd.service",level);assert(!strcmp(level,"critical"));
    host_service_get(app,"xen.example","foo\\x2dbar.service",level);assert(!strcmp(level,"low"));
    host_maintenance_get(app,"xen.example",&w);assert(w.start==now && w.end==now+3600 && !strcmp(w.reason,"test maintenance"));
    expect(app,"xen.example","ACTIVE");
    assert(host_service_set(app,"xen.example","sshd.service",NULL,&err));
    host_service_get(app,"xen.example","sshd.service",level);assert(!strcmp(level,"normal"));
    assert(host_maintenance_clear(app,"xen.example",&err));host_maintenance_get(app,"xen.example",&w);assert(w.start==0);
    puts("PASS: service and maintenance policy persistence, isolation, UTC parsing and reset");
    /* Failed save preserves in-memory state. */
    gchar *path=g_strdup(c->policy.path);assert(g_unlink(path)==0);assert(g_mkdir(path,0700)==0);
    assert(!host_policy_set(app,"xen.example","server","always",&err));g_clear_error(&err);
    host_policy_get(app,"xen.example",&p);assert(!strcmp(p.expectation,"unspecified"));
    assert(g_rmdir(path)==0);assert(g_file_set_contents(path,"[broken",-1,&err));assert(!err);
    host_policy_destroy(app);host_policy_init(app);assert(!c->policy.readable);
    assert(!host_policy_set(app,"xen.example","server","always",&err));g_clear_error(&err);
    host_policy_destroy(app);assert(g_unlink(path)==0);gchar *subdir=g_path_get_dirname(path);assert(g_rmdir(subdir)==0);assert(g_rmdir(dir)==0);
    g_free(subdir);g_free(path);g_free(dir);g_free(c->snmp_observations);pthread_mutex_destroy(&c->mutex);g_free(app);
    puts("PASS: policy persistence, normalization, validation, cached/live evidence, multi-source, pause, failed-save rollback, corrupt-file protection");return 0;
}
