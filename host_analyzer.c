// part of the aiterm project
// host_analyzer.c
// aiterm The terminal emulator with an AI Pane
// AITerm zeta-4c: local, read-only change detection.
// By: Peter Talbott
// Assisted by: OpenAI
// November 2026

#include "host_analyzer.h"
#include "host_analysis.h"
#include "host_db.h"
#include <string.h>
#include <errno.h>
#include <math.h>

static void baseline_free(gpointer p) {
    HostAnalyzerBaseline *b=p;
    g_free(b->text);
    g_free(b); 
}

static void event_free(gpointer p) {
    HostAnalyzerEvent *e=p;
    g_free(e->host);
    g_free(e->metric);
    g_free(e->message);
    g_free(e); 
}

static void emit(AppContext *app,const char *host,const char *metric,const char *message)
{
    HostAnalysisContext *c=&app->host_analysis;
    HostAnalyzerEvent *e=g_new0(HostAnalyzerEvent,1); e->at=time(NULL); e->host=g_strdup(host); e->metric=g_strdup(metric); e->message=g_strdup(message);
    host_db_save_event(app,host,metric,e->at,message);
    pthread_mutex_lock(&c->mutex);
    e->sequence = ++c->analyzer.total_events; g_queue_push_tail(c->analyzer.events,e);
    if(g_queue_get_length(c->analyzer.events)>512) event_free(g_queue_pop_head(c->analyzer.events));
    pthread_mutex_unlock(&c->mutex);
}

/* Baselines are owned exclusively by the analyzer thread. First sample is silent. */
static HostAnalyzerBaseline *sample(AppContext *app,const char *host,const char *metric,time_t at,double value,gboolean *fresh,gboolean *first)
{
    *fresh=FALSE; *first=FALSE;
    if(at<=0 || !isfinite(value)) return NULL;
    GHashTable *table=app->host_analysis.analyzer.baselines;
    gchar *key=g_strdup_printf("%s\n%s",host,metric);
    HostAnalyzerBaseline *b=g_hash_table_lookup(table,key);
    if(!b) { b=g_new0(HostAnalyzerBaseline,1); b->at=at; b->value=value; g_hash_table_insert(table,key,b); *first=TRUE; *fresh=TRUE; }
    else { g_free(key); if(at>b->at) *fresh=TRUE; }
    return b;
}

static void threshold(AppContext *app,const char *host,const char *metric,time_t at,double value,double high,double low)
{
    gboolean fresh,first; HostAnalyzerBaseline *b=sample(app,host,metric,at,value,&fresh,&first);
    if(!fresh) return;
    gboolean alarm=b->alarm ? value>low : value>=high;
    if(!first && alarm!=b->alarm) { gchar *m=g_strdup_printf("%s: %.1f%% (%s)",metric,value,alarm?"high":"recovered"); emit(app,host,metric,m); g_free(m); }
    b->alarm=alarm; b->at=at; b->value=value;
}

static void change(AppContext *app,const char *host,const char *metric,time_t at,double value,const char *text,gboolean uptime)
{
    gboolean fresh,first; HostAnalyzerBaseline *b=sample(app,host,metric,at,value,&fresh,&first);
    if(!fresh) return;
    if(!first && (uptime ? value<b->value : g_strcmp0(text,b->text)!=0)) {
        gchar *m=uptime?g_strdup_printf("Uptime decreased from %.0f to %.0f seconds; possible reboot",b->value,value):g_strdup_printf("%s: %s -> %s",metric,b->text?b->text:"unknown",text?text:"unknown");
        emit(app,host,metric,m); g_free(m);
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
    if(fresh && !first && count>=b->value) {
        double rate=(count-b->value)/difftime(o->sampled_at,b->at);
        gboolean alarm=b->alarm?rate>0.2:rate>=1.0;
        if(alarm!=b->alarm) { gchar *m=g_strdup_printf("%s: %.2f errors/sec (%s)",o->label,rate,alarm?"high":"recovered"); emit(app,o->target,metric,m); g_free(m); }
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

static void evaluate(AppContext *app)
{
    HostAnalysisContext *c=&app->host_analysis;
    pthread_mutex_lock(&c->mutex);
    guint n=CLAMP(c->count,0,MAX_HOSTS), ns=c->snmp_observation_count;
    HostDetails *hosts=g_new(HostDetails,n); if(n) memcpy(hosts,c->hosts,n*sizeof(*hosts));
    HostSnmpObservation *obs=g_new(HostSnmpObservation,ns); if(ns) memcpy(obs,c->snmp_observations,ns*sizeof(*obs));
    pthread_mutex_unlock(&c->mutex);
    for(guint i=0;i<n;i++) {
        HostDetails *h=&hosts[i]; const char *name=h->hostname;
        if(h->source_flags & HOST_COLLECTOR_LOCAL) {
            time_t at=h->last_update;
            ratio(app,name,"local.memory",at,h->memory_used,h->memory_total,90,80);
            ratio(app,name,"local.disk",at,h->disk_used,h->disk_total,90,85);
            ratio(app,name,"local.swap",at,h->swap_used,h->swap_total,50,35);
            if(h->uptime_seconds>0) change(app,name,"local.uptime",at,h->uptime_seconds,NULL,TRUE);
            change(app,name,"local.kernel",at,0,h->description,FALSE);
        }
        if(h->systemd_result==HOST_COLLECT_OK) {
            GPtrArray *units=g_ptr_array_new();
            for(guint j=0;j<MIN(h->systemd_failed_stored,HOST_SYSTEMD_MAX_FAILED);j++) g_ptr_array_add(units,h->systemd_failed_units[j]);
            /* Canonical order avoids events caused only by unit ordering. */
            for(guint j=0;j<units->len;j++) for(guint k=j+1;k<units->len;k++) if(g_strcmp0(units->pdata[j],units->pdata[k])>0) { gpointer t=units->pdata[j]; units->pdata[j]=units->pdata[k]; units->pdata[k]=t; }
            GString *s=g_string_new(NULL); g_string_append_printf(s,"%d failed",h->failed_services);
            for(guint j=0;j<units->len;j++) g_string_append_printf(s," %s",(char*)units->pdata[j]);
            change(app,name,"systemd.failed",h->systemd_collected_at,0,s->str,FALSE); g_string_free(s,TRUE); g_ptr_array_free(units,TRUE);
        }
        if(h->remote_linux_result!=HOST_COLLECT_NOT_RUN) change(app,name,"ssh.visibility",h->remote_linux_collected_at,0,h->remote_linux_result==HOST_COLLECT_OK?"collection successful":"collection failed",FALSE);
        if(h->remote_linux_valid && h->remote_linux_result==HOST_COLLECT_OK) {
            time_t at=h->remote_linux_collected_at;
            ratio(app,name,"ssh.memory",at,(double)h->remote_linux_mem_total-h->remote_linux_mem_available,h->remote_linux_mem_total,90,80);
            ratio(app,name,"ssh.disk",at,h->remote_linux_disk_used,h->remote_linux_disk_total,90,85);
            ratio(app,name,"ssh.swap",at,(double)h->remote_linux_swap_total-h->remote_linux_swap_free,h->remote_linux_swap_total,50,35);
            if(h->remote_linux_uptime>0) change(app,name,"ssh.uptime",at,h->remote_linux_uptime,NULL,TRUE);
            change(app,name,"ssh.kernel",at,0,h->remote_linux_kernel,FALSE);
        }
    }
    for(guint i=0;i<ns;i++) {
        HostSnmpObservation *o=&obs[i]; const char *oid=o->oid; if(*oid=='.') oid++;
        if(g_str_has_prefix(oid,"1.3.6.1.2.1.2.2.1.8.") || g_str_has_prefix(oid,"IF-MIB::ifOperStatus.")) {
            gchar *metric=g_strdup_printf("snmp.%s",oid); change(app,o->target,metric,o->sampled_at,0,o->value,FALSE); g_free(metric);
        } else if(g_str_has_prefix(oid,"1.3.6.1.2.1.2.2.1.14.") || g_str_has_prefix(oid,"1.3.6.1.2.1.2.2.1.20.") || g_str_has_prefix(oid,"IF-MIB::ifInErrors.") || g_str_has_prefix(oid,"IF-MIB::ifOutErrors.")) errors(app,o,oid);
    }
    g_free(hosts); g_free(obs);
    pthread_mutex_lock(&c->mutex); c->analyzer.runs++; c->analyzer.last_run=time(NULL); pthread_mutex_unlock(&c->mutex);
}

static void *worker(void *arg)
{
    AppContext *app=arg; HostAnalysisContext *c=&app->host_analysis;
    pthread_mutex_lock(&c->mutex);
    while(c->analyzer.running) {
        while(c->analyzer.running && !host_analysis_is_enabled(app)) pthread_cond_wait(&c->condition,&c->mutex);
        if(!c->analyzer.running) break;
        struct timespec deadline; clock_gettime(CLOCK_REALTIME,&deadline); deadline.tv_sec+=c->analyzer.interval?c->analyzer.interval:600;
        int rc=0; while(c->analyzer.running && host_analysis_is_enabled(app) && !c->analyzer.requested && rc==0) rc=pthread_cond_timedwait(&c->condition,&c->mutex,&deadline);
        if(!c->analyzer.running) break;
        if(!host_analysis_is_enabled(app)) continue;
        c->analyzer.requested=FALSE; pthread_mutex_unlock(&c->mutex); evaluate(app); pthread_mutex_lock(&c->mutex);
    }
    pthread_mutex_unlock(&c->mutex); return NULL;
}

gboolean host_analyzer_start(AppContext *app)
{
    HostAnalysisContext *c=&app->host_analysis; if(!c->initialized) return FALSE;
    pthread_mutex_lock(&c->mutex);
    if(c->analyzer.started) { pthread_mutex_unlock(&c->mutex); return TRUE; }
    if(!c->analyzer.baselines) c->analyzer.baselines=g_hash_table_new_full(g_str_hash,g_str_equal,g_free,baseline_free);
    if(!c->analyzer.events) c->analyzer.events=g_queue_new();
    c->analyzer.running=TRUE; c->analyzer.requested=TRUE;
    c->analyzer.started=pthread_create(&c->analyzer.thread,NULL,worker,app)==0;
    if(!c->analyzer.started) c->analyzer.running=FALSE;
    gboolean ok=c->analyzer.started; pthread_mutex_unlock(&c->mutex); return ok;
}

void host_analyzer_stop(AppContext *app)
{
    HostAnalysisContext *c=&app->host_analysis; if(!c->initialized) return;
    pthread_mutex_lock(&c->mutex); gboolean join=c->analyzer.started; c->analyzer.running=FALSE; pthread_cond_broadcast(&c->condition); pthread_mutex_unlock(&c->mutex);
    if(join) pthread_join(c->analyzer.thread,NULL);
    pthread_mutex_lock(&c->mutex); c->analyzer.started=FALSE; pthread_mutex_unlock(&c->mutex);
}

void host_analyzer_destroy(AppContext *app)
{
    HostAnalysisContext *c=&app->host_analysis; host_analyzer_stop(app);
    if(c->analyzer.baselines) g_hash_table_destroy(c->analyzer.baselines);
    if(c->analyzer.events) g_queue_free_full(c->analyzer.events,event_free);
    c->analyzer.baselines=NULL; c->analyzer.events=NULL;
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

gchar *host_analyzer_events(AppContext *app,const char *pattern)
{
    HostAnalysisContext *c=&app->host_analysis; if(!c->initialized) return g_strdup("Analyzer unavailable\n");
    GString *s=g_string_new(NULL); gchar *p=g_ascii_strdown(pattern&&*pattern?pattern:"*",-1);
    pthread_mutex_lock(&c->mutex);
    for(GList *l=c->analyzer.events?c->analyzer.events->head:NULL;l;l=l->next) { HostAnalyzerEvent *e=l->data; gchar *h=g_ascii_strdown(e->host,-1); gboolean match=g_pattern_match_simple(p,h); g_free(h); if(match) g_string_append_printf(s,"%lld | %s | %s | %s\n",(long long)e->at,e->host,e->metric,e->message); }
    pthread_mutex_unlock(&c->mutex); g_free(p); if(!s->len) g_string_append(s,"No matching events.\n"); return g_string_free(s,FALSE);
}

void host_analyzer_clear(AppContext *app)
{
    HostAnalysisContext *c=&app->host_analysis; if(!c->initialized) return;
    pthread_mutex_lock(&c->mutex); if(c->analyzer.events) while(!g_queue_is_empty(c->analyzer.events)) event_free(g_queue_pop_head(c->analyzer.events)); pthread_mutex_unlock(&c->mutex);
}

/* Copy a bounded batch of events and their hostnames under the analyzer lock. */
gchar *host_analyzer_report_batch(AppContext *app, guint64 after, guint64 *through, GPtrArray *hosts)
{
    HostAnalysisContext *c=&app->host_analysis;
    GString *out=g_string_new(NULL);
    *through=after;
    pthread_mutex_lock(&c->mutex);
    guint n=0;
    for(GList *l=c->analyzer.events?c->analyzer.events->head:NULL;l && n<2;l=l->next) {
        HostAnalyzerEvent *e=l->data;
        if(e->sequence<=after) continue;
        if(!n && e->sequence>after+1) g_string_append_printf(out,"Earlier events unavailable: %" G_GUINT64_FORMAT "\n",e->sequence-after-1);
        gchar *short_message=g_utf8_make_valid(e->message,-1);
        if(strlen(short_message)>384) { gchar *end=short_message+384; while(end>short_message && (((guchar)*end & 0xc0)==0x80)) --end; *end=0; }
        g_string_append_printf(out,"%" G_GUINT64_FORMAT " | %lld | %s | %s | %s%s\n",e->sequence,(long long)e->at,e->host,e->metric,short_message,strlen(e->message)>384?" [message shortened]":"");
        g_free(short_message);
        gboolean found=FALSE;
        for(guint i=0;i<hosts->len;i++) if(!g_strcmp0(hosts->pdata[i],e->host)) found=TRUE;
        if(!found) g_ptr_array_add(hosts,g_strdup(e->host));
        *through=e->sequence; n++;
    }
    if(!n && c->analyzer.total_events>after) {
        *through=c->analyzer.total_events;
        g_string_append_printf(out,"%" G_GUINT64_FORMAT " events unavailable (cleared or evicted).\n",*through-after);
    }
    pthread_mutex_unlock(&c->mutex);
    return g_string_free(out,FALSE);
}
