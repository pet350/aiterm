/* Analyzer integration with real GLib, a fake policy and a fake DB sink. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../host_analyzer.c"
static gboolean maintenance_on=FALSE, ignored=TRUE;
static guint writes;
void host_policy_get(AppContext *app,const char *name,HostPolicy *p)
{ (void)app;(void)name;g_strlcpy(p->role,"server",32);g_strlcpy(p->expectation,"always",32); }
void host_maintenance_get(AppContext *app,const char *name,HostMaintenance *w)
{ (void)app;(void)name;memset(w,0,sizeof(*w));if(maintenance_on){w->start=time(NULL)-100;w->end=time(NULL)+100;} }
void host_service_get(AppContext *app,const char *name,const char *unit,char level[16])
{ (void)app;(void)name;g_strlcpy(level,!strcmp(unit,"ignored.service")&&ignored?"ignored":"critical",16); }
void host_db_save_event(AppContext *app,const char *host,const char *metric,time_t at,const char *message)
{ (void)app;(void)host;(void)at;assert(strlen(metric)<192);assert(strstr(message,"auto-report="));writes++; }
gboolean host_analysis_is_enabled(AppContext *app){(void)app;return TRUE;}
static void snapshot(AppContext *app,HostDetails *h,int total,const char *unit)
{
    h->systemd_collected_at++;h->failed_services=total;h->systemd_failed_stored=unit?1:0;
    if(unit)g_strlcpy(h->systemd_failed_units[0],unit,HOST_SYSTEMD_UNIT_NAME_MAX);
    evaluate_services(app,h);
}
static gchar *batch(AppContext *app,guint64 after,guint64 *through,guint *host_count)
{
    GPtrArray *hosts=g_ptr_array_new_with_free_func(g_free);
    gchar *out=host_analyzer_report_batch(app,after,through,hosts);*host_count=hosts->len;g_ptr_array_free(hosts,TRUE);return out;
}
int main(void)
{
    AppContext *app=g_new0(AppContext,1);HostAnalysisContext *c=&app->host_analysis;
    assert(!pthread_mutex_init(&c->mutex,NULL));c->initialized=TRUE;
    c->analyzer.baselines=g_hash_table_new_full(g_str_hash,g_str_equal,g_free,baseline_free);c->analyzer.events=g_queue_new();
    HostDetails h={0};g_strlcpy(h.hostname,"host.example",sizeof(h.hostname));h.systemd_collected_at=time(NULL)-10;
    guint64 through=0;guint hosts=0;gchar *out;
    snapshot(app,&h,1,"ignored.service");assert(writes==1);
    out=batch(app,0,&through,&hosts);assert(!*out && through==1 && hosts==0);g_free(out);
    snapshot(app,&h,1,"ignored.service");assert(writes==1);
    ignored=FALSE;snapshot(app,&h,1,"ignored.service");assert(writes==2);
    out=batch(app,0,&through,&hosts);assert(strstr(out,"suppression ended") && through==2 && hosts==1);g_free(out);
    puts("PASS: suppressed-only batch, eligibility change and no duplicate");
    maintenance_on=TRUE;snapshot(app,&h,1,"critical.service");assert(writes==4);
    out=batch(app,2,&through,&hosts);assert(!*out && through==4 && hosts==0);g_free(out);
    maintenance_on=FALSE;snapshot(app,&h,1,"critical.service");assert(writes==5);
    out=batch(app,2,&through,&hosts);assert(strstr(out,"critical.service")&&strstr(out,"suppression ended")&&through==5);g_free(out);
    puts("PASS: maintenance suppresses failure/recovery; still-failed unit re-alerts");
    snapshot(app,&h,40,NULL);assert(writes==6); /* truncated; preserve known failure */
    snapshot(app,&h,0,NULL);assert(writes==7);
    out=batch(app,5,&through,&hosts);assert(strstr(out,"incomplete")&&strstr(out,"no longer listed failed")&&through==7);g_free(out);
    puts("PASS: incomplete list is not recovery; complete list permits recovery");
    char long_name[256];memset(long_name,'x',246);strcpy(long_name+246,".service");snapshot(app,&h,1,long_name);assert(writes==8);
    out=batch(app,7,&through,&hosts);assert(strstr(out,"systemd.unit.sha256.")&&through==8);g_free(out);
    out=host_analyzer_events(app,"*");assert(strstr(out,"auto-report=suppressed"));g_free(out);
    puts("PASS: bounded DB metric key and suppressed events retained");
    /* Explicit observations (not detection time); maintenance events cannot
     * join a candidate or turn a suppressed-only batch into an AI request. */
    host_analyzer_clear(app); guint64 begin=c->analyzer.total_events;
    time_t now=time(NULL);
    emit(app,"xen.example","ssh.visibility","SSH failed",now-30,HOST_CORR_SSH_FAILURE);
    maintenance_on=TRUE;emit(app,"ignored.example","ssh.visibility","SSH failed",now-20,HOST_CORR_SSH_FAILURE);maintenance_on=FALSE;
    out=host_analyzer_correlations(app,"xen*");assert(strstr(out,"No matching"));g_free(out);
    emit(app,"router.example","snmp.IF-MIB::ifOperStatus.1","Interface down",now-25,HOST_CORR_LINK_DOWN);
    out=host_analyzer_correlations(app,"xen*");assert(strstr(out,"2 distinct host names")&&strstr(out,"router.example")&&!strstr(out,"ignored.example"));g_free(out);
    out=batch(app,begin,&through,&hosts);assert(through==begin+3&&hosts==2&&strstr(out,"cross-host correlation candidates"));g_free(out);
    assert(c->analyzer.total_events==begin+3);
    host_analyzer_clear(app);out=host_analyzer_correlations(app,"*");assert(strstr(out,"No matching"));g_free(out);
    puts("PASS: read-only correlated batch, scoped peers, maintenance exclusion and clear");
    /* Exercise real detector paths: restored SSH and invalid SNMP cannot
     * establish a live baseline or manufacture a connectivity transition. */
    HostDetails *remote=&c->hosts[0];memset(remote,0,sizeof(*remote));c->count=1;
    g_strlcpy(remote->hostname,"remote.example",sizeof(remote->hostname));
    remote->remote_linux_result=HOST_COLLECT_OK;remote->remote_linux_collected_at=now-60;
    HostSnmpObservation observation={0};c->snmp_observations=&observation;c->snmp_observation_count=1;
    g_strlcpy(observation.target,"switch.example",sizeof(observation.target));
    g_strlcpy(observation.oid,"IF-MIB::ifOperStatus.1",sizeof(observation.oid));
    g_strlcpy(observation.value,"INTEGER: up(1)",sizeof(observation.value));observation.sampled_at=now-60;
    begin=c->analyzer.total_events;evaluate(app);
    remote->remote_linux_live=TRUE;remote->remote_linux_result=HOST_COLLECT_ERROR;remote->remote_linux_collected_at=now-50;
    observation.sample_valid=TRUE;observation.sampled_at=now-50;g_strlcpy(observation.value,"INTEGER: down(2)",sizeof(observation.value));
    evaluate(app);assert(c->analyzer.total_events==begin); /* first live evidence */
    remote->remote_linux_result=HOST_COLLECT_OK;remote->remote_linux_collected_at=now-40;
    observation.sampled_at=now-40;g_strlcpy(observation.value,"INTEGER: up(1)",sizeof(observation.value));evaluate(app);
    remote->remote_linux_result=HOST_COLLECT_ERROR;remote->remote_linux_collected_at=now-30;
    observation.sampled_at=now-29;g_strlcpy(observation.value,"INTEGER: lowerLayerDown(7)",sizeof(observation.value));evaluate(app);
    out=host_analyzer_correlations(app,"remote*");assert(strstr(out,"2 distinct host names")&&strstr(out,"switch.example")&&strstr(out,"span 1 s"));g_free(out);
    c->snmp_observations=NULL;c->snmp_observation_count=0;c->count=0;
    puts("PASS: live-only SSH/SNMP detector transitions use observation timestamps");
    g_hash_table_destroy(c->analyzer.baselines);g_queue_free_full(c->analyzer.events,event_free);pthread_mutex_destroy(&c->mutex);g_free(app);return 0;
}
