// Part of project: aiterm
// host_health.c
// Read-only infrastructure health aggregation
// By: Peter Talbott
// With assistance from OpenAI
// December 2026
#include "host_health.h"
#include "host_analysis.h"
#include "host_policy.h"
#include "host_policy_logic.h"
#include <string.h>

/* Name-to-index map; indices survive GArray reallocations. Never retain a
 * pointer to a row across a call which can append another row. */
static HostHealthRow *row_for(HostHealthSnapshot *s,GHashTable *map,const char *name)
{
    if(!name || !*name) return NULL;
    gchar *key=g_ascii_strdown(name,-1);
    gsize n=strlen(key);while(n>1 && key[n-1]=='.') key[--n]=0;
    guint index=GPOINTER_TO_UINT(g_hash_table_lookup(map,key));
    if(!index) {
        HostHealthRow row={0};
        g_strlcpy(row.hostname,name,sizeof(row.hostname));
        row.memory=row.disk=row.swap=-1;
        row.failed_services=-1; row.resource_source="none";
        g_array_append_val(s->rows,row);
        index=s->rows->len;
        g_hash_table_insert(map,key,GUINT_TO_POINTER(index));
    } else g_free(key);
    return &g_array_index(s->rows,HostHealthRow,index-1);
}
static void resources(HostHealthRow *r,time_t at,const char *source,double mem,double mt,double disk,double dt,double swap,double st)
{
    if(at<r->resource_at) return;
    r->resource_at=at;r->resource_source=source;
    r->memory=host_health_percent(mem,mt);r->disk=host_health_percent(disk,dt);r->swap=host_health_percent(swap,st);
}
HostHealthSnapshot *host_health_snapshot(AppContext *app)
{
    HostHealthSnapshot *s=g_new0(HostHealthSnapshot,1);
    s->rows=g_array_new(FALSE,TRUE,sizeof(HostHealthRow));s->at=time(NULL);
    GHashTable *map=g_hash_table_new_full(g_str_hash,g_str_equal,g_free,NULL);
    HostAnalysisContext *c=&app->host_analysis;
    s->host_window=900;s->snmp_window=900;
    s->checkpoint_status="unavailable";s->forwarding_status="unavailable";
    if(c->initialized) {
        pthread_mutex_lock(&c->mutex);
        s->host_running=c->running && host_analysis_is_enabled(app);
        s->analyzer_running=s->host_running && c->analyzer.running;
        s->policy_readable=c->policy.readable;
        const HostReportStoreContext *store=&c->analyzer.store;
        s->checkpoint_status=!store->writable||!c->analyzer.started?"runtime-only":store->revision==store->saved_revision?"saved":"pending write";
        s->host_window=host_health_window(c->refresh_interval);
        for(int i=0;i<c->count && i<MAX_HOSTS;i++) {
            const HostDetails *h=&c->hosts[i];
            HostHealthRow *r=row_for(s,map,h->hostname);if(!r) continue;
            r->sources|=h->source_flags;
            r->fresh_local=s->host_running && (h->source_flags&HOST_COLLECTOR_LOCAL) && host_policy_fresh(h->local_collected_at,s->at,s->host_window);
            r->fresh_ssh=s->host_running && h->remote_linux_live && h->remote_linux_valid && h->remote_linux_result==HOST_COLLECT_OK && host_policy_fresh(h->remote_linux_collected_at,s->at,s->host_window);
            r->ssh_error=s->host_running && h->remote_linux_live && h->remote_linux_result==HOST_COLLECT_ERROR && host_policy_fresh(h->remote_linux_collected_at,s->at,s->host_window);
            if(r->fresh_ssh) {
                r->last_live=MAX(r->last_live,h->remote_linux_collected_at);
                resources(r,h->remote_linux_collected_at,"SSH",(double)h->remote_linux_mem_total-h->remote_linux_mem_available,h->remote_linux_mem_total,h->remote_linux_disk_used,h->remote_linux_disk_total,(double)h->remote_linux_swap_total-h->remote_linux_swap_free,h->remote_linux_swap_total);
            }
            if(r->fresh_local) {
                r->last_live=MAX(r->last_live,h->local_collected_at);
                resources(r,h->local_collected_at,"Local",h->memory_used,h->memory_total,h->disk_used,h->disk_total,h->swap_used,h->swap_total);
            }
            if(s->host_running && host_policy_fresh(h->systemd_collected_at,s->at,s->host_window)) {
                if(h->systemd_result==HOST_COLLECT_OK) r->failed_services=h->failed_services;
                else if(h->systemd_result==HOST_COLLECT_ERROR) r->systemd_error=TRUE;
            }
        }
        for(GList *l=c->analyzer.events?c->analyzer.events->head:NULL;l;l=l->next) {
            const HostAnalyzerEvent *e=l->data;
            HostHealthRow *r=row_for(s,map,e->host);if(!r)continue;
            if(e->operator_ack){r->acknowledged++;s->acknowledged++;}
            else if(e->suppressed){r->suppressed++;s->suppressed++;}
            else if(e->sequence<=c->analyzer.store.delivered_through){r->reported++;s->reported++;}
            else {r->pending++;s->pending++;}
        }
        pthread_mutex_unlock(&c->mutex);
    }
    /* Current target inventory, including never-sampled and disabled OIDs.
     * Do not nest collector and SNMP locks, or expose community strings. */
    if(app->SnmpContext.initialized) {
        SnmpData *n=&app->SnmpContext;
        pthread_mutex_lock(&n->lock);
        s->snmp_running=n->loop_running;
        s->forwarding_status=!n->enable_gemini_feed?"off":n->forward.automatic?"automatic":"manual-only";
        s->snmp_window=host_health_window(n->poll_interval_sec>0?(unsigned)n->poll_interval_sec:0);
        gint64 now=g_get_monotonic_time()/G_USEC_PER_SEC;
        for(guint i=0;i<n->total_targets && i<MAX_SNMP_HOSTS;i++) {
            const SnmpHost *m=&app->SnmpMetric[i];
            if(!m->ip_address[0] || !m->oid_str[0])continue;
            HostHealthRow *r=row_for(s,map,m->ip_address);if(!r)continue;
            r->sources|=HOST_COLLECTOR_SNMP;
            if(!m->is_active){r->snmp_disabled++;continue;}
            r->snmp_active++;
            gboolean held=FALSE;
            if(n->timeout_threshold) for(guint j=0;j<n->hold_count && j<MAX_SNMP_HOSTS;j++) {
                const SnmpTimeoutHold *h=&n->holds[j];
                if(!g_ascii_strcasecmp(h->address,m->ip_address)&&!strcmp(h->community,m->community)) {held=h->retry_at>now;break;}
            }
            if(held)r->snmp_held++;
            else if(s->snmp_running && !m->hold_skipped && m->sample_valid && host_policy_fresh(m->last_updated,s->at,s->snmp_window)) {r->snmp_fresh++;r->last_live=MAX(r->last_live,m->last_updated);}
            else if(s->snmp_running && !m->hold_skipped && !m->sample_valid && m->last_value[0])r->snmp_errors++;
            else r->snmp_stale++;
        }
        pthread_mutex_unlock(&n->lock);
    }
    g_hash_table_unref(map);
    for(guint i=0;i<s->rows->len;i++) {
        HostHealthRow *r=&g_array_index(s->rows,HostHealthRow,i);
        HostPolicy p;HostMaintenance w;host_policy_get(app,r->hostname,&p);host_maintenance_get(app,r->hostname,&w);
        g_strlcpy(r->role,p.role,sizeof(r->role));g_strlcpy(r->expectation,p.expectation,sizeof(r->expectation));
        r->maintenance=host_maintenance_active(w.start,w.end,s->at);
        /* Event counts are history/delivery state, not active fault counts. */
        gboolean other=r->sources&(HOST_COLLECTOR_LOCAL|HOST_COLLECTOR_SSH|HOST_COLLECTOR_SYSTEMD|HOST_COLLECTOR_DATABASE);
        r->monitoring=(s->host_running && (other || !r->sources)) || (s->snmp_running && r->snmp_active);
        gboolean always=!strcmp(r->expectation,"always");
        gboolean fresh=r->fresh_local||r->fresh_ssh||r->snmp_fresh;
        gboolean collection_issue=r->ssh_error || (s->snmp_running && (r->snmp_errors||r->snmp_held));
        /* An absent intermittent/unmanaged host is not automatically a fault.
         * Partial failures with live evidence, or failed collections from an
         * always-expected/unspecified host, still merit operator attention. */
        gboolean expected_absence=!strcmp(r->expectation,"intermittent")||!strcmp(r->expectation,"unmanaged");
        gboolean issue=r->systemd_error || r->failed_services>0 || r->memory>=90 || r->disk>=90 || r->swap>=50 || (collection_issue && (fresh||!expected_absence));
        r->state=host_health_classify(r->monitoring,fresh,issue,always);
    }
    return s;
}
void host_health_snapshot_free(HostHealthSnapshot *s){if(s){g_array_free(s->rows,TRUE);g_free(s);}}
gchar *host_health_summary(const HostHealthSnapshot *s)
{
    guint counts[HEALTH_COUNT]={0},maintenance=0,held=0;
    for(guint i=0;i<s->rows->len;i++){const HostHealthRow *r=&g_array_index(s->rows,HostHealthRow,i);counts[r->state]++;maintenance+=r->maintenance;held+=r->snmp_held;}
    return g_strdup_printf("Hosts: %u | Attention: %u | Observed: %u | Unknown: %u | Paused: %u\nMaintenance: %u hosts | Held SNMP OIDs: %u | Events: %u pending / %u acknowledged / %u suppressed / %u reported\nHost collection: %s | Analyzer: %s | SNMP: %s | Policy: %s\nReporting checkpoint: %s | Direct SNMP AI: %s",
        s->rows->len,counts[HEALTH_ATTENTION],counts[HEALTH_OBSERVED],counts[HEALTH_UNKNOWN],counts[HEALTH_PAUSED],maintenance,held,s->pending,s->acknowledged,s->suppressed,s->reported,s->host_running?"running":"paused/stopped",s->analyzer_running?"running":"paused/stopped",s->snmp_running?"running":"stopped",s->policy_readable?"available":"unavailable",s->checkpoint_status,s->forwarding_status);
}
static void pct(char out[24],double v){if(v<0)g_strlcpy(out,"n/a",24);else g_snprintf(out,24,"%.1f%%",v);}
gchar *host_health_row_text(const HostHealthRow *r,time_t now)
{
    char mem[24],disk[24],swap[24];pct(mem,r->memory);pct(disk,r->disk);pct(swap,r->swap);
    GString *s=g_string_new(NULL);
    g_string_append_printf(s,"%s | %s | Role: %s | Expected: %s | Maintenance: %s\n",r->hostname,host_health_name(r->state),r->role,r->expectation,r->maintenance?"active":"no");
    if(r->last_live>0)g_string_append_printf(s,"Latest fresh success: %.0f seconds ago\n",MAX(0.0,difftime(now,r->last_live)));
    else g_string_append(s,"No fresh successful observation. Not proof of an outage.\n");
    g_string_append_printf(s,"Fresh local: %s | Fresh SSH: %s | SSH collection failure: %s\nResources (%s): memory %s | root disk %s | swap %s\n",r->fresh_local?"yes":"no",r->fresh_ssh?"yes":"no",r->ssh_error?"yes":"no",r->resource_source,mem,disk,swap);
    if(r->resource_at>0)g_string_append_printf(s,"Resource sample age: %.0f seconds\n",MAX(0.0,difftime(now,r->resource_at)));
    if(r->failed_services>=0)g_string_append_printf(s,"Failed systemd services: %d\n",r->failed_services);else g_string_append_printf(s,"Systemd: %s\n",r->systemd_error?"collection failed":"no fresh sample");
    g_string_append_printf(s,"SNMP OIDs: %u active, %u admin disabled, %u fresh, %u held, %u last attempt invalid, %u stale/unavailable\nEvents (buffered): %u pending, %u acknowledged, %u policy suppressed, %u reported\n",r->snmp_active,r->snmp_disabled,r->snmp_fresh,r->snmp_held,r->snmp_errors,r->snmp_stale,r->pending,r->acknowledged,r->suppressed,r->reported);
    return g_string_free(s,FALSE);
}
gchar *host_health_format(AppContext *app,const char *pattern)
{
    HostHealthSnapshot *s=host_health_snapshot(app);gchar *summary=host_health_summary(s);
    GString *out=g_string_new(summary);g_free(summary);
    g_string_append_printf(out,"\nSnapshot epoch: %lld\nFreshness: host %us / SNMP %us. Observed is not a guarantee of service health.\n",(long long)s->at,s->host_window,s->snmp_window);
    gchar *p=g_ascii_strdown(pattern&&*pattern?pattern:"*",-1);guint matched=0;
    for(guint i=0;i<s->rows->len;i++) {const HostHealthRow *r=&g_array_index(s->rows,HostHealthRow,i);gchar *name=g_ascii_strdown(r->hostname,-1);gboolean match=g_pattern_match_simple(p,name);g_free(name);if(!match)continue;if(++matched>200)continue;gchar *text=host_health_row_text(r,s->at);g_string_append_c(out,'\n');g_string_append(out,text);g_free(text);}
    if(!matched)g_string_append(out,"No matching hosts.\n");else if(matched>200)g_string_append_printf(out,"Showing 200 of %u matches; narrow the hostname filter.\n",matched);
    g_free(p);host_health_snapshot_free(s);return g_string_free(out,FALSE);
}
