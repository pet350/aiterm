// part of the aiterm project
// host_analyzer.c
// aiterm The terminal emulator with an AI Pane
// AITerm zeta-4c: local, read-only change detection.
// By: Peter Talbott
// Assisted by: OpenAI
// November 2026

#include "thread_names.h"
#include "host_analyzer.h"
#include "host_analysis.h"
#include "host_policy.h"
#include "host_policy_logic.h"
#include "host_correlation_logic.h"
#include "host_db.h"
#include "host_report_store.h"
#include <string.h>
#include <errno.h>
#include <math.h>
#include <unistd.h>

/* The host mutex protects revision changes and the event queue. The worker
 * owns baseline mutations and is the only checkpoint writer. */
#define baseline_free host_report_store_baseline_free
#define event_free host_report_store_event_free
static void dirty_locked(HostAnalysisContext *c)
{
    ++c->analyzer.store.revision;
    if(c->analyzer.store.opened) pthread_cond_broadcast(&c->condition);
}

static void emit_classified(AppContext *app,const char *host,const char *metric,const char *message,const char *level,gboolean maintenance,time_t observed_at,int kind)
{
    HostAnalysisContext *c=&app->host_analysis;
    HostPolicy policy; host_policy_get(app,host,&policy);
    HostAnalyzerEvent *e=g_new0(HostAnalyzerEvent,1); e->at=time(NULL); e->host=g_strdup(host); e->metric=g_strdup(metric);
    e->suppressed=host_event_suppressed(level,maintenance);
    e->observed_at=observed_at; e->correlation_kind=kind;
    e->message=g_strdup_printf("[role=%s, expected=%s, severity=%s, maintenance=%s, auto-report=%s] %s",policy.role,policy.expectation,level,maintenance?"active":"no",e->suppressed?"suppressed":"eligible",message);
    host_db_save_event(app,host,metric,e->at,e->message);
    pthread_mutex_lock(&c->mutex);
    e->sequence = ++c->analyzer.total_events; g_queue_push_tail(c->analyzer.events,e);
    if(g_queue_get_length(c->analyzer.events)>HOST_CORRELATION_MAX_EVENTS) event_free(g_queue_pop_head(c->analyzer.events));
    pthread_mutex_unlock(&c->mutex);
}

static void emit(AppContext *app,const char *host,const char *metric,const char *message,time_t at,int kind)
{
    HostMaintenance w;host_maintenance_get(app,host,&w);
    emit_classified(app,host,metric,message,"normal",host_maintenance_active(w.start,w.end,time(NULL)) || host_maintenance_active(w.start,w.end,at),at,kind);
}

/* Baselines are owned exclusively by the analyzer thread. Resource and
 * generic change detectors are silent on first sample; service failures are
 * explicitly recorded as first observations, not inferred transitions. */
static HostAnalyzerBaseline *sample(AppContext *app,const char *host,const char *metric,time_t at,double value,gboolean *fresh,gboolean *first)
{
    *fresh=FALSE; *first=FALSE;
    if(at<=0 || !isfinite(value)) return NULL;
    GHashTable *table=app->host_analysis.analyzer.baselines;
    gchar *key=g_strdup_printf("%s\n%s",host,metric);
    HostAnalyzerBaseline *b=g_hash_table_lookup(table,key);
    if(!b) { if(g_hash_table_size(table)>=HOST_REPORT_BASELINE_MAX) {g_free(key);return NULL;} b=g_new0(HostAnalyzerBaseline,1); b->at=at; b->value=value; g_hash_table_insert(table,key,b); *first=TRUE; *fresh=TRUE; }
    else { g_free(key); if(at>b->at) *fresh=TRUE; }
    return b;
}

static void threshold(AppContext *app,const char *host,const char *metric,time_t at,double value,double high,double low)
{
    gboolean fresh,first; HostAnalyzerBaseline *b=sample(app,host,metric,at,value,&fresh,&first);
    if(!fresh) return;
    gboolean alarm=b->alarm ? value>low : value>=high;
    if(!first && alarm!=b->alarm) { gchar *m=g_strdup_printf("%s: %.1f%% (%s)",metric,value,alarm?"high":"recovered"); emit(app,host,metric,m,at,alarm ? (g_str_has_suffix(metric,".memory")?HOST_CORR_MEMORY:g_str_has_suffix(metric,".disk")?HOST_CORR_DISK:HOST_CORR_SWAP) : HOST_CORR_NONE); g_free(m); }
    b->alarm=alarm; b->at=at; b->value=value;
}

static void change(AppContext *app,const char *host,const char *metric,time_t at,double value,const char *text,gboolean uptime)
{
    gboolean fresh,first; HostAnalyzerBaseline *b=sample(app,host,metric,at,value,&fresh,&first);
    if(!fresh) return;
    if(!first && (uptime ? value<b->value : g_strcmp0(text,b->text)!=0)) {
        gchar *m=uptime?g_strdup_printf("Uptime decreased from %.0f to %.0f seconds; possible reboot",b->value,value):g_strdup_printf("%s: %s -> %s",metric,b->text?b->text:"unknown",text?text:"unknown");
        int kind=uptime?HOST_CORR_REBOOT:HOST_CORR_NONE;
        if(!uptime && !strcmp(metric,"ssh.visibility") && !g_strcmp0(text,"collection failed")) kind=HOST_CORR_SSH_FAILURE;
        if(!uptime && g_str_has_prefix(metric,"snmp.") && host_correlation_link_down(text)) kind=HOST_CORR_LINK_DOWN;
        emit(app,host,metric,m,at,kind); g_free(m);
    }
    b->at=at; b->value=value; g_free(b->text); b->text=g_strdup(text);
}

/* Only standard IF-MIB error counters; decreases rebaseline (reset/wrap ambiguous). */
static void errors(AppContext *app,const HostSnmpObservation *o,const char *oid)
{
    const char *v=o->value; if(g_str_has_prefix(v,"Counter32:")) v+=10;
    while(g_ascii_isspace(*v)) v++;
    if(!g_ascii_isdigit(*v)) return;
    char *end; errno=0; guint64 count=g_ascii_strtoull(v,&end,10);
    while(g_ascii_isspace(*end)) end++;
    if(errno || *end || count>G_MAXUINT32) return;
    gchar *metric=g_strdup_printf("snmp.errors.%s",oid);
    gboolean fresh,first; HostAnalyzerBaseline *b=sample(app,o->target,metric,o->sampled_at,(double)count,&fresh,&first);
    if(fresh && b->restored) {
        /* A restart may span missing samples, wraps, or resets. Do not
         * infer a rate until two fresh samples exist in this process. */
        b->restored=FALSE; b->at=o->sampled_at; b->value=count;
        g_free(metric);return;
    }
    if(fresh && !first && count>=b->value) {
        double rate=(count-b->value)/difftime(o->sampled_at,b->at);
        gboolean alarm=b->alarm?rate>0.2:rate>=1.0;
        if(alarm!=b->alarm) { gchar *m=g_strdup_printf("%s: %.2f errors/sec (%s)",o->label,rate,alarm?"high":"recovered"); emit(app,o->target,metric,m,o->sampled_at,alarm?HOST_CORR_INTERFACE_ERRORS:HOST_CORR_NONE); g_free(m); }
        b->alarm=alarm;
    } else if(fresh) b->alarm=FALSE;
    if(fresh) { b->at=o->sampled_at; b->value=count; }
    g_free(metric);
}

static void ratio(AppContext *app,const char *host,const char *metric,time_t at,double used,double total,double high,double low)
{ 
    if(total>0 && used>=0 && used<=total) {
        threshold(app,host,metric,at,100.0*used/total,high,low);
    }
}

/* Only successful fresh failed-unit lists can alter service baselines. A
 * missing unit in a truncated list is unknown, not recovered. Keep at most
 * 256 previously observed failed units per host to bound memory. */
static void emit_unit(AppContext *app,const char *host,const char *unit,const char *message,const char *level,gboolean maintenance,time_t at)
{
    /* HostDBJob.metric is 192 bytes. Preserve full unit in the message and
     * hash long names so distinct long units do not share a DB key. */
    gchar *metric;
    if(strlen(unit)+strlen("systemd.unit.")<192) metric=g_strdup_printf("systemd.unit.%s",unit);
    else {gchar *digest=g_compute_checksum_for_string(G_CHECKSUM_SHA256,unit,-1);metric=g_strdup_printf("systemd.unit.sha256.%s",digest);g_free(digest);}
    gchar *text=g_strdup_printf("%s: %s",unit,message);
    emit_classified(app,host,metric,text,level,maintenance,at,HOST_CORR_NONE);g_free(text);g_free(metric);
}
static void evaluate_services(AppContext *app,const HostDetails *h)
{
    gboolean fresh,first;
    HostAnalyzerBaseline *b=sample(app,h->hostname,"systemd.failed",h->systemd_collected_at,h->failed_services,&fresh,&first);
    if(!fresh)return;
    HostMaintenance w;host_maintenance_get(app,h->hostname,&w);
    gboolean maintenance=host_maintenance_active(w.start,w.end,time(NULL)) || host_maintenance_active(w.start,w.end,h->systemd_collected_at);
    GHashTable *previous=g_hash_table_new_full(g_str_hash,g_str_equal,g_free,NULL);
    gchar **lines=g_strsplit(b->text?b->text:"","\n",-1);
    for(guint i=0;lines[i];i++) {
        if((lines[i][0]=='1'||lines[i][0]=='2') && host_service_unit_valid(lines[i]+1))
            g_hash_table_insert(previous,g_strdup(lines[i]+1),GINT_TO_POINTER(lines[i][0]-'0'));
    }
    g_strfreev(lines);
    GString *next=g_string_new(NULL);
    guint stored=MIN(h->systemd_failed_stored,HOST_SYSTEMD_MAX_FAILED),known=0;
    GHashTable *seen=g_hash_table_new(g_str_hash,g_str_equal);
    for(guint i=0;i<stored;i++) {
        const char *unit=h->systemd_failed_units[i];
        if(!host_service_unit_valid(unit)||g_hash_table_contains(seen,unit))continue;
        g_hash_table_add(seen,(gpointer)unit);known++;
        char level[16];host_service_get(app,h->hostname,unit,level);
        gboolean suppressed=host_event_suppressed(level,maintenance);
        int old=GPOINTER_TO_INT(g_hash_table_lookup(previous,unit));
        int transition=host_service_transition(old!=0,old==2,TRUE,FALSE,suppressed);
        if(transition) {
            emit_unit(app,h->hostname,unit,transition==2?"Unit still listed failed after alert suppression ended":"Unit observed in failed state",level,maintenance,h->systemd_collected_at);
        }
        g_string_append_printf(next,"%d%s\n",suppressed?2:1,unit);
        g_hash_table_remove(previous,unit);
    }
    gboolean complete=h->failed_services>=0 && (guint)h->failed_services==known;
    GHashTableIter iter;gpointer key,value;g_hash_table_iter_init(&iter,previous);
    while(g_hash_table_iter_next(&iter,&key,&value)) {
        if(host_service_transition(TRUE,GPOINTER_TO_INT(value)==2,FALSE,complete,FALSE)==3) {
            char level[16];host_service_get(app,h->hostname,key,level);
            emit_unit(app,h->hostname,key,"Unit no longer listed failed (not proof it is running)",level,maintenance,h->systemd_collected_at);
        } else if(known<256) {g_string_append_printf(next,"%d%s\n",GPOINTER_TO_INT(value),(char*)key);known++;}
    }
    if(!complete && (first || !b->alarm || b->value!=h->failed_services)) {
        gchar *m=g_strdup_printf("Failed-unit list incomplete: %d reported, %u stored; additional unit severity unknown",h->failed_services,stored);
        emit_classified(app,h->hostname,"systemd.failed",m,"normal",maintenance,h->systemd_collected_at,HOST_CORR_NONE);g_free(m);
    }
    b->at=h->systemd_collected_at;b->value=h->failed_services;b->alarm=!complete;g_free(b->text);b->text=g_string_free(next,FALSE);
    g_hash_table_destroy(previous);g_hash_table_destroy(seen);
}

static void evaluate(AppContext *app)
{
    HostAnalysisContext *c=&app->host_analysis;
    pthread_mutex_lock(&c->mutex);
    c->analyzer.store.evaluating=TRUE;
    guint n=CLAMP(c->count,0,MAX_HOSTS), ns=c->snmp_observation_count;
    HostDetails *hosts=g_new(HostDetails,n); if(n) memcpy(hosts,c->hosts,n*sizeof(*hosts));
    HostSnmpObservation *obs=g_new(HostSnmpObservation,ns); if(ns) memcpy(obs,c->snmp_observations,ns*sizeof(*obs));
    pthread_mutex_unlock(&c->mutex);
    GHashTableIter prune; gpointer value;
    time_t now=time(NULL);
    g_hash_table_iter_init(&prune,c->analyzer.baselines);
    while(g_hash_table_iter_next(&prune,NULL,&value)) {
        HostAnalyzerBaseline *b=value;
        if(b->at>now || difftime(now,b->at)>HOST_REPORT_BASELINE_AGE)g_hash_table_iter_remove(&prune);
    }
    for(guint i=0;i<n;i++) {
        HostDetails *h=&hosts[i]; const char *name=h->hostname;
        if(h->source_flags & HOST_COLLECTOR_LOCAL) {
            time_t at=h->local_collected_at;
            ratio(app,name,"local.memory",at,h->memory_used,h->memory_total,90,80);
            ratio(app,name,"local.disk",at,h->disk_used,h->disk_total,90,85);
            ratio(app,name,"local.swap",at,h->swap_used,h->swap_total,50,35);
            if(h->uptime_seconds>0) change(app,name,"local.uptime",at,h->uptime_seconds,NULL,TRUE);
            change(app,name,"local.kernel",at,0,h->description,FALSE);
        }
        if(h->systemd_result==HOST_COLLECT_OK) evaluate_services(app,h);
        if(h->remote_linux_live && h->remote_linux_result!=HOST_COLLECT_NOT_RUN) change(app,name,"ssh.visibility",h->remote_linux_collected_at,0,h->remote_linux_result==HOST_COLLECT_OK?"collection successful":"collection failed",FALSE);
        if(h->remote_linux_live && h->remote_linux_valid && h->remote_linux_result==HOST_COLLECT_OK) {
            time_t at=h->remote_linux_collected_at;
            ratio(app,name,"ssh.memory",at,(double)h->remote_linux_mem_total-h->remote_linux_mem_available,h->remote_linux_mem_total,90,80);
            ratio(app,name,"ssh.disk",at,h->remote_linux_disk_used,h->remote_linux_disk_total,90,85);
            ratio(app,name,"ssh.swap",at,(double)h->remote_linux_swap_total-h->remote_linux_swap_free,h->remote_linux_swap_total,50,35);
            if(h->remote_linux_uptime>0) change(app,name,"ssh.uptime",at,h->remote_linux_uptime,NULL,TRUE);
            change(app,name,"ssh.kernel",at,0,h->remote_linux_kernel,FALSE);
        }
    }
    for(guint i=0;i<ns;i++) {
        HostSnmpObservation *o=&obs[i]; if(!o->sample_valid) continue; const char *oid=o->oid; if(*oid=='.') oid++;
        if(g_str_has_prefix(oid,"1.3.6.1.2.1.2.2.1.8.") || g_str_has_prefix(oid,"IF-MIB::ifOperStatus.")) {
            gchar *metric=g_strdup_printf("snmp.%s",oid); change(app,o->target,metric,o->sampled_at,0,o->value,FALSE); g_free(metric);
        } else if(g_str_has_prefix(oid,"1.3.6.1.2.1.2.2.1.14.") || g_str_has_prefix(oid,"1.3.6.1.2.1.2.2.1.20.") || g_str_has_prefix(oid,"IF-MIB::ifInErrors.") || g_str_has_prefix(oid,"IF-MIB::ifOutErrors.")) errors(app,o,oid);
    }
    g_free(hosts); g_free(obs);
    pthread_mutex_lock(&c->mutex); c->analyzer.runs++; c->analyzer.last_run=time(NULL); c->analyzer.store.evaluating=FALSE; dirty_locked(c); pthread_mutex_unlock(&c->mutex);
}

/* A checkpoint captures baselines and their corresponding event queue in one
 * transaction. Serialize under the host mutex; release it before filesystem I/O.
 * Concurrent acknowledgement edits advance revision and get another checkpoint. */
static gboolean checkpoint(AppContext *app)
{
    HostAnalysisContext *c=&app->host_analysis;
    HostAnalyzerContext *a=&c->analyzer;HostReportStoreContext *s=&a->store;
    pthread_mutex_lock(&c->mutex);
    if(!s->writable || s->revision==s->saved_revision) {pthread_mutex_unlock(&c->mutex);return TRUE;}
    guint64 revision=s->revision;
    GKeyFile *snapshot=host_report_store_snapshot(a);
    pthread_mutex_unlock(&c->mutex);
    GError *error=NULL;gboolean ok=host_report_store_write(a,snapshot,&error);g_key_file_unref(snapshot);
    pthread_mutex_lock(&c->mutex);
    if(ok){s->saved_revision=revision;g_clear_pointer(&s->error,g_free);}
    else {g_free(s->error);s->error=g_strdup(error?error->message:"checkpoint write failed");}
    pthread_mutex_unlock(&c->mutex);
    if(!ok)g_warning("Host report checkpoint write failed: %s",error?error->message:"unknown error");
    g_clear_error(&error);return ok;
}

static void *worker(void *arg)
{
    SET_THREAD_NAME(AITERM_THREAD_ANALYZER);
    AppContext *app=arg; HostAnalysisContext *c=&app->host_analysis;
    HostAnalyzerContext *a=&c->analyzer;
    gint64 next_run=0,retry=0;
    pthread_mutex_lock(&c->mutex);
    while(!a->store.shutdown_requested) {
        gint64 now=g_get_monotonic_time();
        gboolean enabled=a->running && host_analysis_is_enabled(app);
        if(enabled && (a->requested || now>=next_run)) {
            a->requested=FALSE;a->store.evaluating=TRUE;pthread_mutex_unlock(&c->mutex);
            evaluate(app);
            pthread_mutex_lock(&c->mutex);
            next_run=g_get_monotonic_time()+(gint64)(a->interval?a->interval:600)*G_USEC_PER_SEC;
            continue;
        }
        if(!enabled)next_run=0;
        gboolean dirty=a->store.writable && a->store.revision!=a->store.saved_revision;
        if(dirty && now>=retry) {
            pthread_mutex_unlock(&c->mutex);
            gboolean ok=checkpoint(app);
            pthread_mutex_lock(&c->mutex);
            retry=ok?0:g_get_monotonic_time()+60*G_USEC_PER_SEC;
            continue;
        }
        if(!enabled && !dirty){pthread_cond_wait(&c->condition,&c->mutex);continue;}
        gint64 due=enabled?next_run:retry;
        if(dirty && retry<due)due=retry;
        gint64 wait=MAX((gint64)1,due-now);
        struct timespec deadline;clock_gettime(CLOCK_REALTIME,&deadline);
        deadline.tv_sec+=wait/G_USEC_PER_SEC;
        deadline.tv_nsec+=(wait%G_USEC_PER_SEC)*1000;
        if(deadline.tv_nsec>=1000000000L){deadline.tv_nsec-=1000000000L;deadline.tv_sec++;}
        pthread_cond_timedwait(&c->condition,&c->mutex,&deadline);
    }
    pthread_mutex_unlock(&c->mutex);
    checkpoint(app); /* final attempt; do not loop forever on disk errors */
    return NULL;
}

gboolean host_analyzer_start(AppContext *app)
{
    HostAnalysisContext *c=&app->host_analysis; if(!c->initialized) return FALSE;
    pthread_mutex_lock(&c->mutex);
    if(c->analyzer.started) { c->analyzer.running=TRUE;c->analyzer.requested=TRUE;pthread_cond_broadcast(&c->condition);pthread_mutex_unlock(&c->mutex);return TRUE; }
    if(!c->analyzer.baselines) c->analyzer.baselines=g_hash_table_new_full(g_str_hash,g_str_equal,g_free,baseline_free);
    if(!c->analyzer.events) c->analyzer.events=g_queue_new();
    if(!c->analyzer.store.opened) {
        /* Scope local state to the monitoring machine and database, not the
         * current AI session. Do not include database credentials in the file. */
        gchar *scope=g_strdup_printf("%lu\n%s\n%s\n%s",(unsigned long)geteuid(),g_get_host_name(),app->database.db_host?app->database.db_host:"",app->database.db_name?app->database.db_name:"");
        gchar *digest=g_compute_checksum_for_string(G_CHECKSUM_SHA256,scope,-1);
        gchar *name=g_strdup_printf("host-report-state-%s.ini",digest);
        gchar *path=g_build_filename(g_get_user_config_dir(),"aiterm",name,NULL);
        host_report_store_open(&c->analyzer,path);
        g_free(path);g_free(name);g_free(digest);g_free(scope);
    }
    c->analyzer.running=TRUE; c->analyzer.requested=TRUE;
    c->analyzer.started=pthread_create(&c->analyzer.thread,NULL,worker,app)==0;
    if(!c->analyzer.started) {c->analyzer.running=FALSE;g_free(c->analyzer.store.error);c->analyzer.store.error=g_strdup("analyzer worker could not start; checkpoint unavailable");}
    gboolean ok=c->analyzer.started; pthread_mutex_unlock(&c->mutex); return ok;
}

void host_analyzer_stop(AppContext *app)
{
    HostAnalysisContext *c=&app->host_analysis; if(!c->initialized) return;
    /* Stop evaluation, not the checkpoint service: operator acknowledgements
     * and report completions still need persistence while analysis is paused. */
    pthread_mutex_lock(&c->mutex);c->analyzer.running=FALSE;c->analyzer.requested=FALSE;
    pthread_cond_broadcast(&c->condition);
    while(c->analyzer.started && c->analyzer.store.evaluating)pthread_cond_wait(&c->condition,&c->mutex);
    pthread_mutex_unlock(&c->mutex);
}

void host_analyzer_destroy(AppContext *app)
{
    HostAnalysisContext *c=&app->host_analysis;host_analyzer_stop(app);
    pthread_mutex_lock(&c->mutex);gboolean join=c->analyzer.started;c->analyzer.store.shutdown_requested=TRUE;
    pthread_cond_broadcast(&c->condition);pthread_mutex_unlock(&c->mutex);
    if(join)pthread_join(c->analyzer.thread,NULL);
    else if(c->analyzer.baselines && c->analyzer.events)checkpoint(app);
    c->analyzer.started=FALSE;
    if(c->analyzer.baselines) g_hash_table_destroy(c->analyzer.baselines);
    if(c->analyzer.events) g_queue_free_full(c->analyzer.events,event_free);
    c->analyzer.baselines=NULL; c->analyzer.events=NULL;
    host_report_store_close(&c->analyzer);
}

gboolean host_analyzer_run(AppContext *app)
{
    HostAnalysisContext *c=&app->host_analysis; if(!c->initialized) return FALSE;
    pthread_mutex_lock(&c->mutex); gboolean ok=c->analyzer.running && host_analysis_is_enabled(app); if(ok) { c->analyzer.requested=TRUE; pthread_cond_broadcast(&c->condition); } pthread_mutex_unlock(&c->mutex); return ok;
}

gchar *host_analyzer_status(AppContext *app)
{
    HostAnalysisContext *c=&app->host_analysis; if(!c->initialized) return g_strdup("Analyzer unavailable\n");
    pthread_mutex_lock(&c->mutex); gchar *s=g_strdup_printf("Analyzer: %s\nInterval: %u seconds\nRuns: %" G_GUINT64_FORMAT "\nEvents generated: %" G_GUINT64_FORMAT "\nBuffered events: %u / 512\nLast run (epoch): %lld\nAI reporting: see /hosts report status\n",c->analyzer.running?(host_analysis_is_enabled(app)?"running":"suspended"):"stopped",c->analyzer.interval,c->analyzer.runs,c->analyzer.total_events,c->analyzer.events?g_queue_get_length(c->analyzer.events):0,(long long)c->analyzer.last_run); pthread_mutex_unlock(&c->mutex); return s;
}

static const char *event_state(const HostAnalyzerContext *a,const HostAnalyzerEvent *e)
{
    if(e->operator_ack)return "operator-ack";
    if(e->suppressed)return "policy-suppressed";
    if(e->sequence<=a->store.delivered_through)return "reported";
    return "pending";
}
gchar *host_analyzer_events_filtered(AppContext *app,const char *pattern,gboolean pending_only)
{
    HostAnalysisContext *c=&app->host_analysis; if(!c->initialized) return g_strdup("Analyzer unavailable\n");
    GString *s=g_string_new(NULL); gchar *p=g_ascii_strdown(pattern&&*pattern?pattern:"*",-1);
    pthread_mutex_lock(&c->mutex);
    for(GList *l=c->analyzer.events?c->analyzer.events->head:NULL;l;l=l->next) {
        HostAnalyzerEvent *e=l->data; gchar *h=g_ascii_strdown(e->host,-1); gboolean match=g_pattern_match_simple(p,h); g_free(h);
        const char *state=event_state(&c->analyzer,e);
        if(match && (!pending_only || !strcmp(state,"pending")))g_string_append_printf(s,"#%" G_GUINT64_FORMAT " | %s%s | %lld | %s | %s | %s\n",e->sequence,state,e->restored?" (restored)":"",(long long)e->at,e->host,e->metric,e->message);
    }
    pthread_mutex_unlock(&c->mutex); g_free(p); if(!s->len) g_string_append(s,"No matching events.\n"); return g_string_free(s,FALSE);
}
gchar *host_analyzer_events(AppContext *app,const char *pattern)
{return host_analyzer_events_filtered(app,pattern,FALSE);}

gboolean host_analyzer_ack_event(AppContext *app,guint64 id)
{
    HostAnalysisContext *c=&app->host_analysis;if(!c->initialized || !id)return FALSE;
    gboolean found=FALSE;pthread_mutex_lock(&c->mutex);
    for(GList *l=c->analyzer.events?c->analyzer.events->head:NULL;l;l=l->next){
        HostAnalyzerEvent *e=l->data;if(e->sequence!=id)continue;
        found=TRUE;if(!e->operator_ack){e->operator_ack=TRUE;++c->analyzer.store.event_revision;dirty_locked(c);}break;
    }
    pthread_mutex_unlock(&c->mutex);return found;
}
/* Strict decimal ID parser shared by CLI and GUI. */
gboolean host_analyzer_ack_text(AppContext *app,const char *text)
{
    if(!text||!g_ascii_isdigit(*text))return FALSE;
    gchar *end=NULL;errno=0;guint64 id=g_ascii_strtoull(text,&end,10);
    return !errno && end && !*end && host_analyzer_ack_event(app,id);
}
void host_analyzer_clear(AppContext *app)
{
    HostAnalysisContext *c=&app->host_analysis; if(!c->initialized) return;
    pthread_mutex_lock(&c->mutex);
    if(c->analyzer.events)while(!g_queue_is_empty(c->analyzer.events))event_free(g_queue_pop_head(c->analyzer.events));
    c->analyzer.store.delivered_through=c->analyzer.total_events;
    ++c->analyzer.store.event_revision;dirty_locked(c);pthread_mutex_unlock(&c->mutex);
}
void host_analyzer_report_progress(AppContext *app,guint64 through,time_t success,gboolean periodic)
{
    HostAnalysisContext *c=&app->host_analysis;if(!c->initialized)return;
    pthread_mutex_lock(&c->mutex);HostReportStoreContext *s=&c->analyzer.store;
    guint64 cursor=MIN(through,c->analyzer.total_events);
    if(cursor>s->delivered_through || success>0){s->delivered_through=MAX(s->delivered_through,cursor);if(success>0){s->last_success=success;if(periodic)s->last_periodic=success;}dirty_locked(c);}
    pthread_mutex_unlock(&c->mutex);
}
void host_analyzer_report_state(AppContext *app,guint64 *through,time_t *success,time_t *periodic,guint64 *revision)
{
    HostAnalysisContext *c=&app->host_analysis;if(!c->initialized)return;
    pthread_mutex_lock(&c->mutex);HostReportStoreContext *s=&c->analyzer.store;
    if(through)*through=s->delivered_through;
    if(success)*success=s->last_success;
    if(periodic)*periodic=s->last_periodic;
    if(revision)*revision=s->event_revision;
    pthread_mutex_unlock(&c->mutex);
}
gchar *host_analyzer_store_status(AppContext *app)
{
    HostAnalysisContext *c=&app->host_analysis;if(!c->initialized)return g_strdup("Reporting checkpoint: unavailable\n");
    pthread_mutex_lock(&c->mutex);HostAnalyzerContext *a=&c->analyzer;HostReportStoreContext *s=&a->store;
    guint pending=0,acked=0;
    for(GList *l=a->events?a->events->head:NULL;l;l=l->next){HostAnalyzerEvent *e=l->data;if(e->operator_ack)acked++;else if(!e->suppressed && e->sequence>s->delivered_through)pending++;}
    gchar *out=g_strdup_printf("Reporting checkpoint: %s\nState file: %s\nRestored baselines/events: %u/%u\nDelivery cursor: %" G_GUINT64_FORMAT "\nEligible pending events: %u\nBuffered operator acknowledgements: %u\nLast periodic success (epoch): %lld\nCheckpoint error: %s\n",!s->writable||!a->started?"runtime-only":s->revision==s->saved_revision?"saved":"pending write",s->path?s->path:"none",s->restored_baselines,s->restored_events,s->delivered_through,pending,acked,(long long)s->last_periodic,s->error?s->error:"none");
    pthread_mutex_unlock(&c->mutex);return out;
}

/* Read-only correlation over the existing event buffer. Caller holds the
 * host mutex: pointers remain valid through selection and formatting. The
 * core selects one representative per name, not one per metric. No event is
 * inserted, acknowledged, or replayed by this operation. */
static gchar *correlations_locked(HostAnalysisContext *c,const char *pattern,
                                  gboolean batch,guint64 after,guint64 through)
{
    const char *hosts[HOST_CORRELATION_MAX_EVENTS];
    time_t times[HOST_CORRELATION_MAX_EVENTS];
    int kinds[HOST_CORRELATION_MAX_EVENTS];
    unsigned char eligible[HOST_CORRELATION_MAX_EVENTS],scoped[HOST_CORRELATION_MAX_EVENTS];
    const HostAnalyzerEvent *events[HOST_CORRELATION_MAX_EVENTS];
    size_t selected[HOST_CORRELATION_MAX_EVENTS],n=0;
    gchar *p=g_ascii_strdown(pattern&&*pattern?pattern:"*",-1);
    for(GList *l=c->analyzer.events?c->analyzer.events->head:NULL;l && n<HOST_CORRELATION_MAX_EVENTS;l=l->next) {
        const HostAnalyzerEvent *e=l->data;
        hosts[n]=e->host; times[n]=e->observed_at; kinds[n]=e->correlation_kind;
        eligible[n]=!e->suppressed && !e->restored; events[n]=e;
        if(batch) scoped[n]=!e->operator_ack && e->sequence>after && e->sequence<=through;
        else { gchar *h=g_ascii_strdown(e->host,-1); scoped[n]=g_pattern_match_simple(p,h); g_free(h); }
        n++;
    }
    g_free(p);
    GString *out=g_string_new(NULL);
    time_t now=time(NULL);
    for(int family=1;family<=HOST_CORR_FAMILY_LAST;family++) {
        size_t count=host_correlation_select(n,hosts,times,kinds,eligible,scoped,now,family,selected);
        if(count<2)continue;
        if(!out->len)g_string_append(out,"Recent cross-host correlation candidates (observed within 15 min; last 60 min of buffered events). Temporal association only; not confirmed causation or current outage.\n");
        time_t first=times[selected[0]],last=first;
        for(size_t i=1;i<count;i++){time_t at=times[selected[i]];if(at<first)first=at;if(at>last)last=at;}
        g_string_append_printf(out,"%s: %zu distinct host names, representative observation span %.0f s.\n",host_correlation_family_name(family),count,difftime(last,first));
        for(size_t i=0;i<count && i<6;i++) {
            const HostAnalyzerEvent *e=events[selected[i]];
            g_string_append_printf(out,"  #%" G_GUINT64_FORMAT " | %s | %s | %s | observed=%lld\n",e->sequence,e->host,host_correlation_kind_name(e->correlation_kind),e->metric,(long long)e->observed_at);
        }
        if(count>6)g_string_append_printf(out,"  %zu additional host names omitted.\n",count-6);
    }
    return g_string_free(out,FALSE);
}

gchar *host_analyzer_correlations(AppContext *app,const char *pattern)
{
    HostAnalysisContext *c=&app->host_analysis;
    if(!c->initialized)return g_strdup("Analyzer unavailable.\n");
    pthread_mutex_lock(&c->mutex);
    gchar *out=correlations_locked(c,pattern,FALSE,0,0);
    pthread_mutex_unlock(&c->mutex);
    if(!*out){g_free(out);return g_strdup("No matching recent cross-host correlation candidates. Insufficient evidence is not proof of health.\n");}
    return out;
}

/* Copy a bounded batch of events and their hostnames under the analyzer lock. */
gchar *host_analyzer_report_batch(AppContext *app, guint64 after, guint64 *through, GPtrArray *hosts)
{
    HostAnalysisContext *c=&app->host_analysis;
    GString *out=g_string_new(NULL);
    *through=after;
    pthread_mutex_lock(&c->mutex);
    if(c->analyzer.store.evaluating){pthread_mutex_unlock(&c->mutex);return g_string_free(out,FALSE);}
    guint n=0;
    for(GList *l=c->analyzer.events?c->analyzer.events->head:NULL;l && n<2;l=l->next) {
        HostAnalyzerEvent *e=l->data;
        if(e->sequence<=after) continue;
        if(e->sequence>*through+1) g_string_append_printf(out,"Earlier events unavailable: %" G_GUINT64_FORMAT "\n",e->sequence-*through-1);
        *through=e->sequence;
        if(e->suppressed || e->operator_ack) continue;
        gchar *short_message=g_utf8_make_valid(e->message,-1);
        if(strlen(short_message)>384) { gchar *end=short_message+384; while(end>short_message && (((guchar)*end & 0xc0)==0x80)) --end; *end=0; }
        g_string_append_printf(out,"%" G_GUINT64_FORMAT " | %lld | %s | %s | %s%s%s\n",e->sequence,(long long)e->at,e->host,e->metric,short_message,strlen(e->message)>384?" [message shortened]":"",e->restored?" [restored historical event]":"");
        g_free(short_message);
        gboolean found=FALSE;
        for(guint i=0;i<hosts->len;i++) if(!g_strcmp0(hosts->pdata[i],e->host)) found=TRUE;
        if(!found) g_ptr_array_add(hosts,g_strdup(e->host));
        n++;
    }
    if(n<2 && c->analyzer.total_events>*through) {
        g_string_append_printf(out,"%" G_GUINT64_FORMAT " events unavailable (cleared or evicted).\n",c->analyzer.total_events-*through);
        *through=c->analyzer.total_events;
    }
    if(n) {
        gchar *related=correlations_locked(c,NULL,TRUE,after,*through);
        if(*related) {g_string_append_c(out,'\n');g_string_append(out,related);}
        g_free(related);
    }
    pthread_mutex_unlock(&c->mutex);
    return g_string_free(out,FALSE);
}
