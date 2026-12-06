// part of the aiterm project
// host_db.c
// aiterm The terminal emulator with an AI Pane
// AITerm Zeta-1: single-owner Host Analysis MariaDB worker.
// No SQL is issued from the GTK thread or while holding the host mutex.
// All queue jobs own their data.
// Enables host analysis rom multiple sources
// host_analysis.c - additive host telemetry collection
// Existing SNMP polling and terminal/TEE workflows remain independent.
// By: Peter Talbott
// Assisted by: OpenAI and MS Copilot
// October 2026

#include <string.h>
#include <mariadb/errmsg.h>
#include "host_db.h"
#include "host_trends.h"
#include <math.h>
#include "host_analysis.h"
#include "utils.h"
#include "gui.h"
#include "update.h"

/* Bound retained jobs (each contains a full HostDetails snapshot). No disk spool. */
#define HOST_DB_MAX_PENDING 1024u
#define HOST_DB_RETRY_MIN 5u
#define HOST_DB_RETRY_MAX 60u

#define HOSTDB_DEBUG(color, fmt, ...) \
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sHOSTDB%s] %s" fmt "%s\n", \
        global_app->ansi.lt_purple, global_app->ansi.normal, \
        global_app->ansi.cyan, global_app->ansi.normal, \
        global_app->ansi.color, ##__VA_ARGS__, global_app->ansi.normal)

static void trends_reply(AppContext *app, const HostDBJob *job, gchar *message);

static void chart_reply(AppContext *,const HostDBJob *,HostChartResult *,gchar *);

static gboolean is_read_job(const HostDBJob *job)
{
    return job->type == DB_HISTORY_QUERY || job->type == DB_TRENDS_QUERY ||
           job->type == DB_SNMP_TRENDS_QUERY;
}

static gboolean is_write_job(const HostDBJob *job)
{
    return job->type == DB_SCHEDULE || job->type == DB_TIMING ||
           job->type == DB_SAMPLE || job->type == DB_COLLECTION ||
           job->type == DB_OBSERVATION;
}

static void free_job(HostDBJob *job)
{
    if (job) { g_free(job->payload); g_free(job); }
}

/* Callbacks must run on GTK's main loop, never inline on the DB worker.
 * Keep source references so shutdown can cancel undelivered replies. */
static void post_reply(AppContext *app, GSourceFunc callback, gpointer data,
                       GDestroyNotify destroy)
{
    HostDBContext *db = &app->hostdb;
    GSource *source = g_idle_source_new();
    g_source_set_callback(source, callback, data, destroy);
    g_mutex_lock(&db->mutex);
    if (db->running) {
        for (guint i = db->reply_sources->len; i > 0; i--) {
            GSource *old = g_ptr_array_index(db->reply_sources, i - 1);
            if (g_source_is_destroyed(old))
                g_ptr_array_remove_index_fast(db->reply_sources, i - 1);
        }
        g_ptr_array_add(db->reply_sources, g_source_ref(source));
        g_source_attach(source, NULL);
    } else g_source_destroy(source);
    g_mutex_unlock(&db->mutex);
    g_source_unref(source);
}

static void queue_job(AppContext *app, HostDBJob *job)
{
    if (!app || !job || !app->hostdb.queue) {
        /* Public read commands are submitted on the GTK main thread. */
        if (app && job && job->chart_callback)
            job->chart_callback(app, NULL, "Host database unavailable.", job->callback_data);
        else if (app && job && is_read_job(job) && job->report_callback)
            job->report_callback(app, "Host database unavailable.\n", job->callback_data);
        free_job(job);
        return;
    }
    HostDBContext *db = &app->hostdb;
    g_mutex_lock(&db->mutex);
    gboolean accepted = db->running && db->pending_jobs < HOST_DB_MAX_PENDING;
    if (job->type == DB_SCHEDULE && !db->restore_complete && db->running)
        g_hash_table_add(db->schedule_overrides, g_ascii_strdown(job->host.hostname, -1));
    if (accepted) {
        db->pending_jobs++;
        g_async_queue_push(db->queue, job);
    } else {
        db->jobs_rejected++;
        if (db->jobs_rejected == 1 || db->jobs_rejected % 256 == 0)
            HOSTDB_DEBUG(red, "Queue full/stopped; rejected jobs=%" G_GUINT64_FORMAT, db->jobs_rejected);
    }
    g_mutex_unlock(&db->mutex);
    if (!accepted) {
        if (job->chart_callback)
            job->chart_callback(app, NULL, "Host database queue full or stopped. Try again later.", job->callback_data);
        else if (is_read_job(job) && job->report_callback)
            job->report_callback(app, "Host database queue full or stopped. Try again later.\n", job->callback_data);
        free_job(job);
    }
}

/* All strings are copied before queueing; no collector lock is held by SQL. */
static void save_observation(AppContext *app, const char *hostname,
                             const char *collector, const char *metric,
                             time_t sampled_at, gboolean success,
                             struct json_object *obj)
{
    if (hostname && *hostname && sampled_at > 0) {
        HostDBJob *job = g_new0(HostDBJob, 1);
        job->type = DB_OBSERVATION;
        g_strlcpy(job->host.hostname, hostname, sizeof(job->host.hostname));
        g_strlcpy(job->collector, collector, sizeof(job->collector));
        g_strlcpy(job->metric, metric, sizeof(job->metric));
        job->sampled_at = sampled_at;
        job->success = success;
        job->payload = g_strdup(json_object_to_json_string_ext(obj, JSON_C_TO_STRING_PLAIN));
        queue_job(app, job);
    }
    json_object_put(obj);
}

void host_db_save_event(AppContext *app, const char *hostname, const char *metric, time_t at, const char *message)
{
    struct json_object *o = json_object_new_object();
    json_object_object_add(o, "message", json_object_new_string(message));
    save_observation(app, hostname, "analyzer", metric, at, TRUE, o);
}

void host_db_save_local(AppContext *app, const HostDetails *h)
{
    struct json_object *o = json_object_new_object();
    json_object_object_add(o, "description", json_object_new_string(h->description));
    json_object_object_add(o, "load_avg", json_object_new_double(h->load_avg));
#define ADD_INT(field) json_object_object_add(o, #field, json_object_new_int64(h->field))
    ADD_INT(memory_used); ADD_INT(memory_total); ADD_INT(swap_used); ADD_INT(swap_total);
    ADD_INT(disk_used); ADD_INT(disk_total); ADD_INT(uptime_seconds); ADD_INT(state);
    save_observation(app, h->hostname, "local", "linux", h->last_update, TRUE, o);
    o = json_object_new_object();
    ADD_INT(systemd_result);
    json_object_object_add(o, "error", json_object_new_string(h->systemd_error));
    if (h->systemd_result == HOST_COLLECT_OK) {
        ADD_INT(failed_services);
        struct json_object *units = json_object_new_array();
        for (guint i = 0; i < MIN(h->systemd_failed_stored, HOST_SYSTEMD_MAX_FAILED); i++)
            json_object_array_add(units, json_object_new_string(h->systemd_failed_units[i]));
        json_object_object_add(o, "failed_units", units);
    }
#undef ADD_INT
    save_observation(app, h->hostname, "systemd", "failed_services", h->systemd_collected_at,
                     h->systemd_result == HOST_COLLECT_OK, o);
}

void host_db_save_snmp(AppContext *app, const HostSnmpObservation *o)
{
    /* A failed poll must not overwrite a successful historical observation
     * using that observation's old timestamp. */
    if (!o->sample_valid) return;
    struct json_object *obj = json_object_new_object();
    json_object_object_add(obj, "oid", json_object_new_string(o->oid));
    json_object_object_add(obj, "label", json_object_new_string(o->label));
    json_object_object_add(obj, "value", json_object_new_string(o->value));
    json_object_object_add(obj, "counter_bits", json_object_new_int(o->counter_bits));
    if (o->counter_bits) {
        char value[32];
        g_snprintf(value, sizeof(value), "%" G_GUINT64_FORMAT, o->counter_value);
        json_object_object_add(obj, "counter_value", json_object_new_string(value));
    }
    save_observation(app, o->target, "snmp", o->oid, o->sampled_at, TRUE, obj);
}

void host_db_save_schedule(AppContext *app, const char *hostname, gboolean enabled)
{
    if (!hostname || !*hostname) return;
    HostDBJob *job = g_new0(HostDBJob, 1);
    job->type = DB_SCHEDULE; job->enabled = enabled;
    g_strlcpy(job->host.hostname, hostname, sizeof(job->host.hostname));
    queue_job(app, job);
}

void host_db_save_timing(AppContext *app, const HostDetails *host)
{
    if (!host || !host->hostname[0]) return;
    HostDBJob *job = g_new0(HostDBJob, 1);
    job->type = DB_TIMING; job->host = *host;
    queue_job(app, job);
}

void host_db_save_sample(AppContext *app, const HostDetails *host)
{
    if (!host || !host->hostname[0]) return;
    HostDBJob *job = g_new0(HostDBJob, 1);
    job->type = DB_SAMPLE; job->host = *host;
    queue_job(app, job);
}

void host_db_save_collection_result(AppContext *app, const HostDetails *host,
                                    gboolean success, guint duration_ms,
                                    const char *error_message)
{
    if (!host || !host->hostname[0]) return;
    HostDBJob *job = g_new0(HostDBJob, 1);
    job->type = DB_COLLECTION;
    job->host = *host;  /* Independent, immutable snapshot for DB thread. */
    job->success = success;
    job->duration_ms = duration_ms;
    g_strlcpy(job->error_message, error_message ? error_message : "",
              sizeof(job->error_message));
    queue_job(app, job);
}

static gboolean query(MYSQL *conn, const char *sql);
static MYSQL_RES *store_result(MYSQL *conn);
static gchar *esc(MYSQL *conn, const char *value);

/* Zeta-3: read-only history reports and bounded retention, serialized by the
 * existing dedicated Host DB worker. Never query MariaDB from GTK callbacks. */
void host_db_query_history(AppContext *app, const char *hostname, guint hours,
                           guint limit, HostDBReportCallback callback, gpointer data)
{
    if (!hostname || !*hostname) return;
    HostDBJob *job = g_new0(HostDBJob, 1);
    job->type = DB_HISTORY_QUERY;
    g_strlcpy(job->host.hostname, hostname, sizeof(job->host.hostname));
    job->hours = CLAMP(hours, 1, 24 * 90);
    job->limit = CLAMP(limit, 1, 200);
    job->report_callback = callback;
    job->callback_data = data;
    queue_job(app, job);
}

void host_db_queue_cleanup(AppContext *app)
{
    HostDBJob *job = g_new0(HostDBJob, 1);
    job->type = DB_CLEANUP;
    queue_job(app, job);
}

gchar *host_db_format_status(AppContext *app)
{
    if (!app || !app->hostdb.queue) return g_strdup("Host database not initialized.\n");
    HostDBContext *db = &app->hostdb;
    g_mutex_lock(&db->mutex);
    gint64 retry = MAX((gint64)0, db->next_retry_us - g_get_monotonic_time());
    gchar *result = g_strdup_printf(
        "Host DB: %s (last known state)\nRestoration: %s\n"
        "Jobs processed: %" G_GUINT64_FORMAT "\nJobs failed: %" G_GUINT64_FORMAT
        "\nPending jobs: %u / %u (deferred: %u)\n"
        "Jobs rejected: %" G_GUINT64_FORMAT "\nJobs retried after disconnect: %" G_GUINT64_FORMAT
        "\nJobs dropped during shutdown: %" G_GUINT64_FORMAT
        "\nConnection attempts: %" G_GUINT64_FORMAT
        "\nConnections established: %" G_GUINT64_FORMAT
        "\nSuccessful reconnects: %" G_GUINT64_FORMAT
        "\nConnection losses: %" G_GUINT64_FORMAT
        "\nUncertain SSH commits (not replayed): %" G_GUINT64_FORMAT
        "\nNext reconnect in: %" G_GINT64_FORMAT "s\nLast error: %s\n"
        "Persistence: SSH, local Linux, systemd, SNMP, analyzer\n"
        "History retention: 30 days (successful), 90 days (failed)\n",
        db->connected ? "Connected" : "Disconnected",
        db->restore_complete ? "Complete" : "Pending",
        db->jobs_processed, db->jobs_failed, db->pending_jobs, HOST_DB_MAX_PENDING,
        db->deferred_jobs, db->jobs_rejected, db->jobs_retried, db->jobs_dropped,
        db->connect_attempts, db->connections_established,
        db->connections_established ? db->connections_established - 1 : 0,
        db->connection_losses, db->uncertain_commits,
        (retry + G_USEC_PER_SEC - 1) / G_USEC_PER_SEC,
        db->last_error[0] ? db->last_error : "None");
    g_mutex_unlock(&db->mutex);
    return result;
}

static gboolean report_on_main(gpointer data)
{
    HostDBReport *r = data;
    if (r->callback) r->callback(r->app, r->report, r->user_data);
    return G_SOURCE_REMOVE;
}

static void free_report(gpointer data)
{
    HostDBReport *r = data;
    g_free(r->report);
    g_free(r);
}

/* Historical load foundation: separate local and SSH series, no failed samples. */
static void trends_reply(AppContext *app,const HostDBJob *job,gchar *message)
{
    if (job->chart_callback) { chart_reply(app,job,NULL,message); return; }
    HostDBReport *r=g_new0(HostDBReport,1);
    r->app=app; r->report=message; r->callback=job->report_callback;
    r->user_data=job->callback_data;
    post_reply(app, report_on_main, r, free_report);
}

static gboolean chart_on_main(gpointer data)
{
    HostDBChartReply *r=data;
    r->callback(r->app,r->result,r->error,r->user_data);
    return G_SOURCE_REMOVE;
}

static void free_chart_reply(gpointer data)
{
    HostDBChartReply *r=data;
    if (r->result) { g_ptr_array_unref(r->result->series); g_free(r->result); }
    g_free(r->error); g_free(r);
}

static void chart_reply(AppContext *app,const HostDBJob *job,HostChartResult *result,gchar *error)
{
    HostDBChartReply *r=g_new0(HostDBChartReply,1);
    r->app=app; r->result=result; r->error=error;
    r->callback=job->chart_callback; r->user_data=job->callback_data;
    post_reply(app,chart_on_main,r,free_chart_reply);
}

/* Transfer the actual calculated series, not formatted report text. */
static void chart_from_series(AppContext *app,const HostDBJob *job,GHashTable *series,
                              gboolean snmp,gboolean row_cap,gint64 end)
{
    HostChartResult *result=g_new0(HostChartResult,1);
    result->series=g_ptr_array_new_with_free_func(host_trend_series_free);
    result->hours=job->hours; result->end=end; result->row_cap=row_cap;
    GList *keys=g_hash_table_get_keys(series);
    keys=g_list_sort(keys,(GCompareFunc)g_strcmp0);
    for (GList *l=keys;l;l=l->next) {
        HostCounterTrend *c=snmp?g_hash_table_lookup(series,l->data):NULL;
        HostTrendSeries *t=snmp?c->rates:g_hash_table_lookup(series,l->data);
        if (snmp && !c->samples) continue;
        if (result->series->len>=256) { result->series_cap=TRUE; break; }
        if (snmp) {
            t->label=g_strdup(c->label); t->counter_bits=c->bits;
            t->counter_samples=c->samples; t->counter_wraps=c->wraps;
            t->counter_decreases=c->decreases; t->counter_gaps=c->gaps;
            t->counter_invalid=c->invalid; t->counter_type_changes=c->type_changes;
            t->covered_seconds=c->covered_seconds;
            t->weighted_mean=c->covered_seconds?c->total_delta/c->covered_seconds:0;
            c->rates=NULL; /* transfer ownership */
        } else {
            g_hash_table_steal(series,l->data); g_free(l->data);
        }
        g_ptr_array_add(result->series,t);
    }
    g_list_free(keys); g_hash_table_destroy(series);
    chart_reply(app,job,result,NULL);
}

void host_db_query_chart(AppContext *app,const char *pattern,guint hours,gboolean snmp,
                         HostDBChartCallback callback,gpointer data)
{
    if (!callback) return;
    HostDBJob *job=g_new0(HostDBJob,1);
    job->type=snmp?DB_SNMP_TRENDS_QUERY:DB_TRENDS_QUERY;
    g_strlcpy(job->host.hostname,pattern?pattern:"*",sizeof(job->host.hostname));
    job->hours=CLAMP(hours,1,720); job->chart_callback=callback; job->callback_data=data;
    queue_job(app,job);
}

static gboolean trend_number(const char *str, double *v)
{
    if (!str) return FALSE;
    char *end=NULL; *v=g_ascii_strtod(str,&end);
    return end!=str && !*end && isfinite(*v) && *v>=0;
}

static void trend_sample(GHashTable *series, MYSQL_ROW row, const char *metric, double value)
{
    gchar *key=g_strdup_printf("%s/%s/%s",row[0],row[1],metric);
    HostTrendSeries *t=g_hash_table_lookup(series,key);
    if (!t) { t=host_trend_series_new(row[0],row[1],metric); g_hash_table_insert(series,key,t); }
    else g_free(key);
    host_trend_add(t,g_ascii_strtoll(row[2],NULL,10),value);
}

static gchar *trend_filter(MYSQL *conn, const char *pattern)
{
    /* Translate GLib glob to SQL LIKE, escaping SQL wildcard characters. */
    GString *like=g_string_new(NULL);
    for (const char *p=pattern; *p; p++) {
        if (*p=='*') g_string_append_c(like,'%');
        else if (*p=='?') g_string_append_c(like,'_');
        else { if (*p=='!' || *p=='%' || *p=='_') g_string_append_c(like,'!'); g_string_append_c(like,*p); }
    }
    gchar *filter=esc(conn,like->str); g_string_free(like,TRUE);
    return filter;
}

static gboolean trends_query(AppContext *app, MYSQL *conn,const HostDBJob *job)
{
    gchar *filter=trend_filter(conn,job->host.hostname);
    gchar *sql=g_strdup_printf(
        "SELECT samples.*,UNIX_TIMESTAMP() FROM (SELECT hostname,collector,collected_at,CAST(load_avg AS CHAR) AS load_value,"
        "mem_total,mem_total-mem_available AS mem_used,swap_total,swap_total-swap_free AS swap_used,disk_total,disk_used,uptime_seconds "
        "FROM host_analysis_history WHERE collector='ssh' AND success=1 "
        "AND collected_at BETWEEN UNIX_TIMESTAMP()-%u AND UNIX_TIMESTAMP() AND BINARY hostname LIKE '%s' ESCAPE '!' UNION ALL "
        "SELECT hostname,collector,collected_at,JSON_UNQUOTE(JSON_EXTRACT(payload,'$.load_avg')),"
        "JSON_UNQUOTE(JSON_EXTRACT(payload,'$.memory_total')),JSON_UNQUOTE(JSON_EXTRACT(payload,'$.memory_used')),"
        "JSON_UNQUOTE(JSON_EXTRACT(payload,'$.swap_total')),JSON_UNQUOTE(JSON_EXTRACT(payload,'$.swap_used')),"
        "JSON_UNQUOTE(JSON_EXTRACT(payload,'$.disk_total')),JSON_UNQUOTE(JSON_EXTRACT(payload,'$.disk_used')),JSON_UNQUOTE(JSON_EXTRACT(payload,'$.uptime_seconds')) "
        "FROM host_analysis_observation_history WHERE collector='local' AND metric='linux' AND success=1 "
        "AND collected_at BETWEEN UNIX_TIMESTAMP()-%u AND UNIX_TIMESTAMP() AND JSON_VALID(payload) "
        "AND BINARY hostname LIKE '%s' ESCAPE '!') AS samples ORDER BY collected_at DESC,hostname,collector LIMIT 200001",
        job->hours*3600,filter,job->hours*3600,filter);
    g_free(filter);
    gboolean ok=query(conn,sql); g_free(sql);
    MYSQL_RES *res=ok?store_result(conn):NULL;
    if (!res) return FALSE;
    GHashTable *series=g_hash_table_new_full(g_str_hash,g_str_equal,g_free,host_trend_series_free);
    my_ulonglong count=mysql_num_rows(res);
    gint64 end=g_get_real_time()/G_USEC_PER_SEC;
    if (count) { MYSQL_ROW first=mysql_fetch_row(res); if (first && first[11]) end=g_ascii_strtoll(first[11],NULL,10); }
    const char *metrics[]={"memory_pct","swap_pct","disk_pct"};
    for (my_ulonglong i=MIN(count,200000);i>0;i--) {
        mysql_data_seek(res,i-1); MYSQL_ROW row=mysql_fetch_row(res);
        if (!row || !row[0] || !row[1] || !row[2]) continue;
        double v,total,used;
        if (trend_number(row[3],&v)) trend_sample(series,row,"load_avg",v);
        /* Old local rows cannot distinguish failed /proc/uptime reads from zero.
         * Exclude ambiguous local zero values; successful SSH parses validate uptime. */
        if (job->chart_callback && trend_number(row[10],&v) &&
            (v>0 || !strcmp(row[1],"ssh")))
            trend_sample(series,row,"uptime_days",v/86400.0);
        for (guint j=0;j<3;j++) {
            if (trend_number(row[4+j*2],&total) && trend_number(row[5+j*2],&used) && total>0 && used<=total)
                trend_sample(series,row,metrics[j],100.0*(used/total));
        }
    }
    mysql_free_result(res);
    if (job->chart_callback) { chart_from_series(app,job,series,FALSE,count>200000,end); return TRUE; }
    GString *out=g_string_new(NULL);
    g_string_append_printf(out,"Historical resource trends (last %u hours; successful samples only)\n",job->hours);
    if (count>200000) g_string_append(out,"Row cap reached; results are incomplete. Narrow host pattern or window.\n");
    GList *keys=g_hash_table_get_keys(series); keys=g_list_sort(keys,(GCompareFunc)g_strcmp0);
    for (GList *l=keys;l;l=l->next) {
        HostTrendSeries *t=g_hash_table_lookup(series,l->data); HostTrendStats st;
        gboolean load=!strcmp(t->metric,"load_avg"), disk=!strcmp(t->metric,"disk_pct");
        double threshold=load?2.0:!strcmp(t->metric,"swap_pct")?50.0:90.0;
        gint64 gap_limit=900; /* conservative continuity bound, not a sampling guarantee */
        if (!host_trend_pressure(t,threshold,gap_limit,&st)) continue;
        gint64 age=MAX((gint64)0,g_get_real_time()/G_USEC_PER_SEC-st.last);
        g_string_append_printf(out,"%s [%s] %s: n=%u min=%.2f max=%.2f mean=%.2f latest=%.2f\n"
            "  span=%" G_GINT64_FORMAT "s max gap=%" G_GINT64_FORMAT "s latest age=%" G_GINT64_FORMAT "s%s\n"
            "  samples >= %.1f: %u; longest observed run=%" G_GINT64_FORMAT "s\n",
            t->host,t->collector,t->metric,st.count,st.minimum,st.maximum,st.average,st.latest,
            st.last-st.first,st.max_gap,age,age>gap_limit?" (older than 15m)":"",threshold,st.pressure_samples,st.longest_pressure);
        if (disk && st.count>=3 && st.last-st.first>=86400 && st.slope_per_day>0.01) {
            g_string_append_printf(out,"  linear trend: +%.3f percentage points/day",st.slope_per_day);
            if (st.latest<90) g_string_append_printf(out,"; estimated 90%% in %.1f days",(90-st.latest)/st.slope_per_day);
            if (st.latest<100) g_string_append_printf(out,"; estimated 100%% in %.1f days",(100-st.latest)/st.slope_per_day);
            g_string_append(out," (rough extrapolation)\n");
        }
    }
    if (!keys) g_string_append(out,"No matching valid resource samples in returned history.\n");
    g_string_append(out,"Pressure uses fixed illustrative thresholds; load is not CPU-normalized. Runs break at gaps over 15 minutes. Zero-capacity metrics omitted.\n");
    g_list_free(keys); g_hash_table_destroy(series);
    trends_reply(app,job,g_string_free(out,FALSE)); return TRUE;
}

void host_db_query_trends(AppContext *app,const char *pattern,guint hours,HostDBReportCallback callback,gpointer data)
{
    HostDBJob *job=g_new0(HostDBJob,1);job->type=DB_TRENDS_QUERY;
    g_strlcpy(job->host.hostname,pattern,sizeof(job->host.hostname));job->hours=CLAMP(hours,1,720);
    job->report_callback=callback;job->callback_data=data;
    queue_job(app,job);
}

static gboolean snmp_trends_query(AppContext *app, MYSQL *conn,const HostDBJob *job)
{
    gchar *filter=trend_filter(conn,job->host.hostname);
    gchar *sql=g_strdup_printf(
        "SELECT hostname,metric,collected_at,success,"
        "JSON_UNQUOTE(JSON_EXTRACT(payload,'$.counter_bits')) ,"
        "JSON_UNQUOTE(JSON_EXTRACT(payload,'$.counter_value')) ,"
        "JSON_UNQUOTE(JSON_EXTRACT(payload,'$.value')), "
        "JSON_UNQUOTE(JSON_EXTRACT(payload,'$.label')),UNIX_TIMESTAMP() "
        "FROM host_analysis_observation_history WHERE collector='snmp' "
        "AND collected_at BETWEEN UNIX_TIMESTAMP()-%u AND UNIX_TIMESTAMP() "
        "AND JSON_VALID(payload) AND BINARY hostname LIKE '%s' ESCAPE '!' "
        "ORDER BY collected_at DESC,hostname,metric LIMIT 200001",job->hours*3600,filter);
    g_free(filter);
    gboolean ok=query(conn,sql); g_free(sql);
    MYSQL_RES *res=ok?store_result(conn):NULL;
    if (!res) return FALSE;
    GHashTable *series=g_hash_table_new_full(g_str_hash,g_str_equal,g_free,host_counter_trend_free);
    my_ulonglong count=mysql_num_rows(res);
    gint64 end=g_get_real_time()/G_USEC_PER_SEC;
    if (count) { MYSQL_ROW first=mysql_fetch_row(res); if (first && first[8]) end=g_ascii_strtoll(first[8],NULL,10); }
    for (my_ulonglong i=MIN(count,200000);i>0;i--) {
        mysql_data_seek(res,i-1);
        MYSQL_ROW row=mysql_fetch_row(res);
        if (!row || !row[0] || !row[1] || !row[2]) continue;
        gchar *key=g_strdup_printf("%s/%s",row[0],row[1]);
        HostCounterTrend *c=g_hash_table_lookup(series,key);
        if (!c) { c=host_counter_trend_new(row[0],row[1]); g_hash_table_insert(series,key,c); }
        else g_free(key);
        guint bits=0; guint64 value=0;
        if (!row[3] || strcmp(row[3],"1") || !host_counter_parse(row[4],row[5],row[6],&bits,&value)) bits=0;
        host_counter_trend_add(c,g_ascii_strtoll(row[2],NULL,10),bits,value,900);
        if (bits) g_strlcpy(c->label,row[7]?row[7]:"",sizeof(c->label));
    }
    mysql_free_result(res);
    if (job->chart_callback) { chart_from_series(app,job,series,TRUE,count>200000,end); return TRUE; }
    GString *out=g_string_new(NULL);
    g_string_append_printf(out,"Historical SNMP counter rates (last %u hours)\n",job->hours);
    if (count>200000) g_string_append(out,"Row cap reached; results are incomplete. Narrow host pattern or window.\n");
    GList *keys=g_hash_table_get_keys(series); keys=g_list_sort(keys,(GCompareFunc)g_strcmp0);
    guint shown=0;
    for (GList *l=keys;l;l=l->next) {
        HostCounterTrend *c=g_hash_table_lookup(series,l->data);
        if (!c->samples) continue;
        if (shown>=256) { g_string_append(out,"Series display cap reached (256). Narrow host pattern.\n"); break; }
        shown++;
        HostTrendStats st;
        gint64 age=MAX((gint64)0,g_get_real_time()/G_USEC_PER_SEC-c->previous_time);
        g_string_append_printf(out,"%s OID %s [last Counter%u]: samples=%u intervals=%u latest sample age=%" G_GINT64_FORMAT "s%s\n",
            c->rates->host,c->rates->metric,c->bits,c->samples,c->rates->points->len,age,age>900?" (older than 15m)":"");
        if (c->label[0]) g_string_append_printf(out,"  label: %s\n",c->label);
        if (host_trend_stats(c->rates,&st))
            g_string_append_printf(out,"  count/s: min=%.3f max=%.3f time-weighted mean=%.3f latest interval=%.3f\n"
                "  covered=%" G_GINT64_FORMAT "s latest rate age=%" G_GINT64_FORMAT "s\n",
                st.minimum,st.maximum,c->total_delta/c->covered_seconds,st.latest,c->covered_seconds,
                MAX((gint64)0,g_get_real_time()/G_USEC_PER_SEC-st.last));
        else g_string_append(out,"  No valid rate interval. Need two compatible samples.\n");
        g_string_append_printf(out,"  possible wraps=%u reset/discontinuity candidates=%u gaps=%u type changes=%u invalid/untyped=%u\n",
            c->wraps,c->decreases,c->gaps,c->type_changes,c->invalid);
    }
    if (!shown) g_string_append(out,"No matching typed counter samples. Gauges, strings and untyped numbers are excluded.\n");
    g_string_append(out,"Rates use stored sample timestamps, not poll settings. Gaps over 15m and invalid/type-change intervals are excluded; unrecorded failed polls may be bridged. Near-boundary wraps are estimates, not confirmed; resets and hidden/multiple wraps can be indistinguishable. Counter32 rates may undercount. Units are raw counter increments/s (octets/s for octet counters).\n");
    g_list_free(keys); g_hash_table_destroy(series);
    trends_reply(app,job,g_string_free(out,FALSE)); return TRUE;
}

void host_db_query_snmp_trends(AppContext *app,const char *pattern,guint hours,HostDBReportCallback callback,gpointer data)
{
    HostDBJob *job=g_new0(HostDBJob,1); job->type=DB_SNMP_TRENDS_QUERY;
    g_strlcpy(job->host.hostname,pattern,sizeof(job->host.hostname)); job->hours=CLAMP(hours,1,720);
    job->report_callback=callback; job->callback_data=data;
    queue_job(app,job);
}

static gboolean history_query(AppContext *app, MYSQL *conn, const HostDBJob *job)
{
    gchar *name = esc(conn, job->host.hostname);
    gchar *sql = g_strdup_printf(
        "SELECT FROM_UNIXTIME(collected_at),success,duration_ms,load_avg,"
        "mem_total,mem_available,disk_total,disk_used,error_message "
        "FROM host_analysis_history WHERE hostname='%s' "
        "AND collected_at >= UNIX_TIMESTAMP() - %u "
        "ORDER BY collected_at DESC,id DESC LIMIT %u",
        name, job->hours * 3600, job->limit);
    g_free(name);
    gboolean ok = query(conn, sql);
    g_free(sql);
    if (!ok) return FALSE;
    MYSQL_RES *res = store_result(conn);
    if (!res) return FALSE;
    GString *out = g_string_new(NULL);
    g_string_append_printf(out, "History: %s (last %u hours, up to %u samples)\n\n",
                           job->host.hostname, job->hours, job->limit);
    MYSQL_ROW row;
    guint count = 0;
    while ((row = mysql_fetch_row(res))) {
        g_string_append_printf(out, "%s  %s  %s ms  load=%s  memory=%s/%s  disk=%s/%s%s%s\n",
            row[0] ? row[0] : "unknown", row[1] && atoi(row[1]) ? "OK" : "FAIL",
            row[2] ? row[2] : "?", row[3] ? row[3] : "?",
            row[5] ? row[5] : "?", row[4] ? row[4] : "?",
            row[7] ? row[7] : "?", row[6] ? row[6] : "?",
            row[8] && *row[8] ? "  error=" : "", row[8] ? row[8] : "");
        count++;
    }
    if (!count) g_string_append(out, "No SSH samples found.\n");
    mysql_free_result(res);
    name = esc(conn, job->host.hostname);
    sql = g_strdup_printf("SELECT FROM_UNIXTIME(collected_at),collector,metric,success,payload "
        "FROM host_analysis_observation_history WHERE hostname='%s' "
        "AND collected_at >= UNIX_TIMESTAMP() - %u ORDER BY collected_at DESC,collector,metric LIMIT %u",
        name, job->hours * 3600, job->limit);
    g_free(name);
    ok = query(conn, sql); g_free(sql);
    g_string_append(out, "\nLocal / systemd / SNMP history:\n");
    res = ok ? store_result(conn) : NULL;
    if (res) {
        count = 0;
        while ((row = mysql_fetch_row(res))) {
            g_string_append_printf(out, "%s %s/%s %s %s\n", row[0], row[1], row[2],
                atoi(row[3]) ? "OK" : "FAIL", row[4]);
            count++;
        }
        if (!count) g_string_append(out, "No observations found.\n");
        mysql_free_result(res);
    } else { g_string_free(out, TRUE); return FALSE; }
    trends_reply(app, job, g_string_free(out, FALSE));
    return TRUE;
}

static gboolean cleanup_history(MYSQL *conn)
{
    /* Delete in bounded batches to avoid long-running transactions. */
    gboolean extra = query(conn, "DELETE FROM host_analysis_observation_history WHERE "
        "(success=1 AND collected_at < UNIX_TIMESTAMP() - 30*86400) OR "
        "(success=0 AND collected_at < UNIX_TIMESTAMP() - 90*86400) LIMIT 1000");
    return query(conn, "DELETE FROM host_analysis_history WHERE "
        "(success=1 AND collected_at < UNIX_TIMESTAMP() - 30*86400) OR "
        "(success=0 AND collected_at < UNIX_TIMESTAMP() - 90*86400) LIMIT 1000") && extra;
}

static void remember_error(HostDBContext *db, const char *message)
{
    g_mutex_lock(&db->mutex);
    g_strlcpy(db->last_error, message ? message : "Unknown error", sizeof(db->last_error));
    g_mutex_unlock(&db->mutex);
}

static gboolean connection_error(unsigned int code)
{
    return code == CR_SERVER_GONE_ERROR || code == CR_SERVER_LOST ||
           code == CR_SERVER_LOST_EXTENDED || code == CR_CONNECTION_ERROR ||
           code == CR_CONN_HOST_ERROR || code == CR_TCP_CONNECTION;
}

/* The HOSTDB SQL helpers run exclusively on this worker. A failed rollback
 * must not erase the original connection-loss signal. */
static void sql_error(MYSQL *conn)
{
    HostDBContext *db = &global_app->hostdb;
    if (db->connection_lost) return;
    remember_error(db, mysql_error(conn));
    if (connection_error(mysql_errno(conn))) db->connection_lost = TRUE;
    else HOSTDB_DEBUG(red, "SQL error (%u): %s", mysql_errno(conn), mysql_error(conn));
}

static gboolean query(MYSQL *conn, const char *sql)
{
    HostDBContext *db = &global_app->hostdb;
    if (db->connection_lost) return FALSE;
    if (strcmp(sql, "COMMIT") == 0) db->commit_attempted = TRUE;
    if (mysql_query(conn, sql) == 0) return TRUE;
    sql_error(conn);
    /* Never reuse a connection with a potentially open transaction. */
    if (strcmp(sql, "ROLLBACK") == 0) db->connection_lost = TRUE;
    return FALSE;
}

static MYSQL_RES *store_result(MYSQL *conn)
{
    MYSQL_RES *res = mysql_store_result(conn);
    if (!res) sql_error(conn);
    return res;
}

static gchar *esc(MYSQL *conn, const char *value)
{
    const char *v = value ? value : "";
    gsize n = strlen(v);
    gchar *buf = g_malloc(2*n+1);
    mysql_real_escape_string(conn, buf, v, n);
    return buf;
}

static gboolean schema(MYSQL *conn)
{
    const char *stmts[] = {
        "CREATE TABLE IF NOT EXISTS host_analysis_hosts ("
        "hostname VARCHAR(255) PRIMARY KEY, ssh_scheduled TINYINT(1) NOT NULL DEFAULT 0, "
        "ssh_interval_seconds INT UNSIGNED NOT NULL DEFAULT 300, "
        "ssh_last_duration_ms INT UNSIGNED NOT NULL DEFAULT 0, "
        "ssh_recent_max_ms INT UNSIGNED NOT NULL DEFAULT 0, "
        "ssh_success_count INT UNSIGNED NOT NULL DEFAULT 0, "
        "ssh_timeout_count INT UNSIGNED NOT NULL DEFAULT 0, "
        "updated_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP) ENGINE=InnoDB",
        "CREATE TABLE IF NOT EXISTS host_analysis_latest ("
        "hostname VARCHAR(255) NOT NULL, collector VARCHAR(24) NOT NULL, "
        "collected_at BIGINT NOT NULL, kernel VARCHAR(128), load_avg DOUBLE, "
        "uptime_seconds BIGINT, mem_total BIGINT, mem_available BIGINT, "
        "swap_total BIGINT, swap_free BIGINT, disk_total BIGINT, disk_used BIGINT, "
        "PRIMARY KEY(hostname,collector)) ENGINE=InnoDB",
        "CREATE TABLE IF NOT EXISTS host_analysis_history ("
        "id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY, "
        "hostname VARCHAR(255) NOT NULL, collector VARCHAR(24) NOT NULL, "
        "collected_at BIGINT NOT NULL, success TINYINT(1) NOT NULL, "
        "duration_ms INT UNSIGNED, error_message VARCHAR(255), "
        "kernel VARCHAR(128), load_avg DOUBLE, uptime_seconds BIGINT, "
        "mem_total BIGINT, mem_available BIGINT, swap_total BIGINT, swap_free BIGINT, "
        "disk_total BIGINT, disk_used BIGINT, "
        "KEY idx_host_time(hostname,collected_at)) ENGINE=InnoDB",
        "CREATE TABLE IF NOT EXISTS host_analysis_observation_latest ("
        "hostname VARCHAR(255) NOT NULL, collector VARCHAR(24) NOT NULL, "
        "metric VARCHAR(192) NOT NULL, collected_at BIGINT NOT NULL, payload LONGTEXT NOT NULL, "
        "PRIMARY KEY(hostname,collector,metric)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
        "CREATE TABLE IF NOT EXISTS host_analysis_observation_history ("
        "hostname VARCHAR(255) NOT NULL, collector VARCHAR(24) NOT NULL, "
        "metric VARCHAR(192) NOT NULL, collected_at BIGINT NOT NULL, success TINYINT(1) NOT NULL, "
        "payload LONGTEXT NOT NULL, PRIMARY KEY(hostname,collector,metric,collected_at), "
        "KEY idx_observation_time(collected_at)) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
        NULL
    };
    for (int i=0; stmts[i]; i++) if (!query(conn, stmts[i])) return FALSE;
    /* Existing Zeta-1 databases have a minimal history table. Add telemetry
     * columns without dropping historical rows or changing its primary key.
     * ADD COLUMN IF NOT EXISTS is supported by MariaDB. */
    const char *columns[] = {
        "kernel VARCHAR(128)", "load_avg DOUBLE", "uptime_seconds BIGINT",
        "mem_total BIGINT", "mem_available BIGINT", "swap_total BIGINT",
        "swap_free BIGINT", "disk_total BIGINT", "disk_used BIGINT", NULL
    };
    for (int i = 0; columns[i]; i++) {
        gchar *sql = g_strdup_printf(
            "ALTER TABLE host_analysis_history ADD COLUMN IF NOT EXISTS %s", columns[i]);
        gboolean ok = query(conn, sql);
        g_free(sql);
        if (!ok) return FALSE;
    }
    return TRUE;
}

static void free_restore(gpointer data)
{
    HostDBRestoreResult *r = data;
    g_ptr_array_free(r->hosts, TRUE);
    g_ptr_array_free(r->timings, TRUE);
    g_ptr_array_free(r->snapshots, TRUE);
    g_free(r);
}

static gboolean restore_on_main(gpointer data)
{
    HostDBRestoreResult *r = data;
    AppContext *app = r->app;
    HostAnalysisContext *ctx = &app->host_analysis;
    if (!ctx->initialized) return G_SOURCE_REMOVE;

    char *lt_pl   = g_strdup(global_app->ansi.lt_purple);
    char *cy      = g_strdup(global_app->ansi.cyan);
    char *yl      = g_strdup(global_app->ansi.yellow);
    char *gr      = g_strdup(global_app->ansi.green);
    char *red     = g_strdup(global_app->ansi.red);
    char *nml     = g_strdup(global_app->ansi.normal);

    /* Schedules are only accessed on the main loop. Existing runtime changes win. */
    for (guint i=0; i<r->hosts->len; i++) {
        const char *name = g_ptr_array_index(r->hosts, i);
        gchar *key = g_ascii_strdown(name, -1);
        g_mutex_lock(&app->hostdb.mutex);
        gboolean present = g_hash_table_contains(app->hostdb.schedule_overrides, key);
        g_mutex_unlock(&app->hostdb.mutex);
        g_free(key);
        for (guint j=0; ctx->ssh_schedule.hosts && j<ctx->ssh_schedule.hosts->len; j++)
            if (!g_ascii_strcasecmp(name, g_ptr_array_index(ctx->ssh_schedule.hosts,j))) present=TRUE;
        if (!present) host_analysis_schedule_add(app, name);
    }
    pthread_mutex_lock(&ctx->mutex);
    for (guint i=0; i<r->timings->len; i++) {
        HostDetails *saved = g_ptr_array_index(r->timings,i);
        HostDetails *h = host_analysis_find_or_create_locked(ctx,saved->hostname);
        if (h) {
            h->ssh_recent_max_ms = MAX(h->ssh_recent_max_ms,saved->ssh_recent_max_ms);
            if (!h->ssh_success_count) h->ssh_last_duration_ms = saved->ssh_last_duration_ms;
            h->ssh_success_count = MAX(h->ssh_success_count,saved->ssh_success_count);
            h->ssh_timeout_count = MAX(h->ssh_timeout_count,saved->ssh_timeout_count);
        }
    }
    /* Restore cached SSH data only if no newer live sample exists. */
    for (guint i = 0; i < r->snapshots->len; i++) {
        HostDetails *saved = g_ptr_array_index(r->snapshots, i);
        HostDetails *h = host_analysis_find_or_create_locked(ctx, saved->hostname);
        if (!h || h->remote_linux_live || (h->remote_linux_valid &&
                   h->remote_linux_collected_at >= saved->remote_linux_collected_at))
            continue;
        h->source_flags |= HOST_COLLECTOR_SSH | HOST_COLLECTOR_DATABASE;
        if (!(h->source_flags & (HOST_COLLECTOR_LOCAL | HOST_COLLECTOR_SNMP)))
            h->source = HOST_SOURCE_SSH;
        h->remote_linux_valid = TRUE;
        h->remote_linux_result = HOST_COLLECT_OK;
        h->remote_linux_last_success = saved->remote_linux_collected_at;
        h->remote_linux_collected_at = saved->remote_linux_collected_at;
        g_strlcpy(h->remote_linux_kernel, saved->remote_linux_kernel,
                  sizeof(h->remote_linux_kernel));
        h->remote_linux_error[0] = '\0';
        h->remote_linux_load = saved->remote_linux_load;
        h->remote_linux_uptime = saved->remote_linux_uptime;
        h->remote_linux_mem_total = saved->remote_linux_mem_total;
        h->remote_linux_mem_available = saved->remote_linux_mem_available;
        h->remote_linux_swap_total = saved->remote_linux_swap_total;
        h->remote_linux_swap_free = saved->remote_linux_swap_free;
        h->remote_linux_disk_total = saved->remote_linux_disk_total;
        h->remote_linux_disk_used = saved->remote_linux_disk_used;
    }
    pthread_mutex_unlock(&ctx->mutex);
    g_mutex_lock(&app->hostdb.mutex);
    app->hostdb.restore_complete = TRUE;
    g_hash_table_remove_all(app->hostdb.schedule_overrides);
    g_mutex_unlock(&app->hostdb.mutex);
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sHOSTDB%s] %srestored [%s%u%s] scheduled hosts and [%s%u%s] timing profiles; cached SSH snapshots loaded.%s\n",
	lt_pl, nml, cy, nml, gr,
	red, r->hosts->len, gr,
	red, r->timings->len, gr, nml);


    g_free(lt_pl);
    g_free(cy);
    g_free(yl);
    g_free(gr);
    g_free(red);
    g_free(nml);

    return G_SOURCE_REMOVE;
}

static gboolean restore(AppContext *app, MYSQL *conn)
{
    HostDBRestoreResult *r = g_new0(HostDBRestoreResult,1);
    r->app=app;
    r->hosts=g_ptr_array_new_with_free_func(g_free);
    r->timings=g_ptr_array_new_with_free_func(g_free);
    r->snapshots=g_ptr_array_new_with_free_func(g_free);
    gboolean hosts_ok = FALSE, snapshots_ok = FALSE;
    if (query(conn,"SELECT hostname,ssh_scheduled,ssh_last_duration_ms,ssh_recent_max_ms,ssh_success_count,ssh_timeout_count FROM host_analysis_hosts")) {
        MYSQL_RES *res=store_result(conn);
        if (res) {
            MYSQL_ROW row;
            while ((row=mysql_fetch_row(res))) {
                if (!row[0]) continue;
                HostDetails *h=g_new0(HostDetails,1);
                g_strlcpy(h->hostname,row[0],sizeof(h->hostname));
                if (row[1] && atoi(row[1])) g_ptr_array_add(r->hosts,g_strdup(row[0]));
                h->ssh_last_duration_ms=row[2]?(guint)g_ascii_strtoull(row[2],NULL,10):0;
                h->ssh_recent_max_ms=row[3]?(guint)g_ascii_strtoull(row[3],NULL,10):0;
                h->ssh_success_count=row[4]?(guint)g_ascii_strtoull(row[4],NULL,10):0;
                h->ssh_timeout_count=row[5]?(guint)g_ascii_strtoull(row[5],NULL,10):0;
                if (h->ssh_last_duration_ms || h->ssh_recent_max_ms || h->ssh_success_count || h->ssh_timeout_count)
                    g_ptr_array_add(r->timings,h);
                else g_free(h);
            }
            hosts_ok = TRUE;
            mysql_free_result(res);
        }
    }
    /* MariaDB connection is exclusively owned by this worker thread.
     * Copy rows before dispatching to the GTK main context. */
    if (query(conn, "SELECT hostname,collected_at,kernel,load_avg,uptime_seconds,"
                    "mem_total,mem_available,swap_total,swap_free,disk_total,disk_used "
                    "FROM host_analysis_latest WHERE collector='ssh'")) {
        MYSQL_RES *res = store_result(conn);
        if (res) {
            MYSQL_ROW row;
            while ((row = mysql_fetch_row(res))) {
                if (!row[0] || !row[1]) continue;
                HostDetails *h = g_new0(HostDetails, 1);
                g_strlcpy(h->hostname, row[0], sizeof(h->hostname));
                h->remote_linux_collected_at = (time_t)g_ascii_strtoll(row[1], NULL, 10);
                if (row[2]) g_strlcpy(h->remote_linux_kernel, row[2], sizeof(h->remote_linux_kernel));
                h->remote_linux_load = row[3] ? g_ascii_strtod(row[3], NULL) : 0;
                h->remote_linux_uptime = row[4] ? g_ascii_strtoll(row[4], NULL, 10) : 0;
                h->remote_linux_mem_total = row[5] ? g_ascii_strtoll(row[5], NULL, 10) : 0;
                h->remote_linux_mem_available = row[6] ? g_ascii_strtoll(row[6], NULL, 10) : 0;
                h->remote_linux_swap_total = row[7] ? g_ascii_strtoll(row[7], NULL, 10) : 0;
                h->remote_linux_swap_free = row[8] ? g_ascii_strtoll(row[8], NULL, 10) : 0;
                h->remote_linux_disk_total = row[9] ? g_ascii_strtoll(row[9], NULL, 10) : 0;
                h->remote_linux_disk_used = row[10] ? g_ascii_strtoll(row[10], NULL, 10) : 0;
                g_ptr_array_add(r->snapshots, h);
            }
            snapshots_ok = TRUE;
            mysql_free_result(res);
        }
    }
    if (!hosts_ok || !snapshots_ok) { free_restore(r); return FALSE; }
    post_reply(app, restore_on_main, r, free_restore);
    return TRUE;
}

static gboolean process(AppContext *app, MYSQL *conn, const HostDBJob *job);

/* Zeta-2: append one event for each completed remote Linux collection.
 * A successful collection also updates latest in the SAME transaction.
 * Failures leave last-good measurements untouched. */
static gboolean save_collection(AppContext *app, MYSQL *conn, const HostDBJob *job)
{
    if (!query(conn, "START TRANSACTION")) return FALSE;
    gchar *inventory_name = esc(conn, job->host.hostname);
    gchar *inventory_sql = g_strdup_printf("INSERT INTO host_analysis_hosts(hostname) VALUES('%s') "
        "ON DUPLICATE KEY UPDATE hostname=hostname", inventory_name);
    gboolean ok = query(conn, inventory_sql);
    g_free(inventory_name); g_free(inventory_sql);
    if (ok && job->success) {
        HostDBJob latest = *job;
        latest.type = DB_SAMPLE;
        ok = process(app, conn, &latest);
    }
    if (ok) {
        const HostDetails *h = &job->host;
        gchar *name = esc(conn, h->hostname);
        gchar *error = esc(conn, job->error_message);
        gchar *kernel = esc(conn, job->success ? h->remote_linux_kernel : "");
        char load[G_ASCII_DTOSTR_BUF_SIZE];
        g_ascii_dtostr(load, sizeof(load), h->remote_linux_load);
        gchar *sql = g_strdup_printf(
            "INSERT INTO host_analysis_history "
            "(hostname,collector,collected_at,success,duration_ms,error_message,"
            "kernel,load_avg,uptime_seconds,mem_total,mem_available,swap_total,swap_free,disk_total,disk_used) "
            "VALUES('%s','ssh',%lld,%u,%u,'%s','%s',%s,%lld,%lld,%lld,%lld,%lld,%lld,%lld)",
            name, (long long)h->remote_linux_collected_at, job->success ? 1 : 0,
            job->duration_ms, error, kernel, job->success ? load : "NULL",
            job->success ? h->remote_linux_uptime : 0LL,
            job->success ? h->remote_linux_mem_total : 0LL,
            job->success ? h->remote_linux_mem_available : 0LL,
            job->success ? h->remote_linux_swap_total : 0LL,
            job->success ? h->remote_linux_swap_free : 0LL,
            job->success ? h->remote_linux_disk_total : 0LL,
            job->success ? h->remote_linux_disk_used : 0LL);
        ok = query(conn, sql);
        g_free(sql); g_free(name); g_free(error); g_free(kernel);
    }
    if (ok) ok = query(conn, "COMMIT");
    if (!ok) query(conn, "ROLLBACK");
    return ok;
}


static gboolean save_extra_observation(MYSQL *conn, const HostDBJob *job)
{
    gchar *name = esc(conn, job->host.hostname);
    gchar *collector = esc(conn, job->collector);
    gchar *metric = esc(conn, job->metric);
    gchar *payload = esc(conn, job->payload);
    gboolean ok = query(conn, "START TRANSACTION");
    if (ok) {
        gchar *sql = g_strdup_printf("INSERT INTO host_analysis_hosts(hostname) VALUES('%s') "
            "ON DUPLICATE KEY UPDATE hostname=hostname", name);
        ok = query(conn, sql); g_free(sql);
    }
    if (ok) {
        gchar *sql = g_strdup_printf("INSERT INTO host_analysis_observation_history "
            "(hostname,collector,metric,collected_at,success,payload) VALUES('%s','%s','%s',%lld,%u,'%s') "
            "ON DUPLICATE KEY UPDATE payload=VALUES(payload),success=VALUES(success)",
            name, collector, metric, (long long)job->sampled_at, job->success ? 1u : 0u, payload);
        ok = query(conn, sql); g_free(sql);
    }
    if (ok && job->success) {
        gchar *sql = g_strdup_printf("INSERT INTO host_analysis_observation_latest "
            "(hostname,collector,metric,collected_at,payload) VALUES('%s','%s','%s',%lld,'%s') "
            "ON DUPLICATE KEY UPDATE payload=IF(VALUES(collected_at)>=collected_at,VALUES(payload),payload), "
            "collected_at=GREATEST(collected_at,VALUES(collected_at))",
            name, collector, metric, (long long)job->sampled_at, payload);
        ok = query(conn, sql); g_free(sql);
    }
    if (ok) ok = query(conn, "COMMIT");
    if (!ok) query(conn, "ROLLBACK");
    g_free(name); g_free(collector); g_free(metric); g_free(payload);
    return ok;
}

static gboolean process(AppContext *app, MYSQL *conn, const HostDBJob *job)
{
    if (job->type==DB_OBSERVATION) return save_extra_observation(conn, job);
    if (job->type==DB_RESTORE) return restore(app,conn);
    if (job->type==DB_COLLECTION) return save_collection(app, conn, job);
    if (job->type==DB_TRENDS_QUERY) return trends_query(app,conn,job);
    if (job->type==DB_SNMP_TRENDS_QUERY) return snmp_trends_query(app,conn,job);
    if (job->type==DB_HISTORY_QUERY) return history_query(app, conn, job);
    if (job->type==DB_CLEANUP) return cleanup_history(conn);
    gchar *name=esc(conn,job->host.hostname);
    gchar *sql=NULL;
    switch (job->type) {
    case DB_SCHEDULE:
        sql=g_strdup_printf("INSERT INTO host_analysis_hosts(hostname,ssh_scheduled) VALUES('%s',%u) "
            "ON DUPLICATE KEY UPDATE ssh_scheduled=VALUES(ssh_scheduled)",name,job->enabled?1:0);
        break;
    case DB_TIMING:
        sql=g_strdup_printf("INSERT INTO host_analysis_hosts(hostname,ssh_last_duration_ms,ssh_recent_max_ms,ssh_success_count,ssh_timeout_count) "
            "VALUES('%s',%u,%u,%u,%u) ON DUPLICATE KEY UPDATE "
            "ssh_last_duration_ms=VALUES(ssh_last_duration_ms), "
            "ssh_recent_max_ms=GREATEST(ssh_recent_max_ms,VALUES(ssh_recent_max_ms)), "
            "ssh_success_count=GREATEST(ssh_success_count,VALUES(ssh_success_count)), "
            "ssh_timeout_count=GREATEST(ssh_timeout_count,VALUES(ssh_timeout_count))",
            name,job->host.ssh_last_duration_ms,job->host.ssh_recent_max_ms,
            job->host.ssh_success_count,job->host.ssh_timeout_count);
        break;
    case DB_SAMPLE: {
        const HostDetails *h=&job->host;
        gchar *kernel=esc(conn,h->remote_linux_kernel);
        char load[G_ASCII_DTOSTR_BUF_SIZE];
        g_ascii_dtostr(load, sizeof(load), h->remote_linux_load);
        sql=g_strdup_printf("INSERT INTO host_analysis_latest(hostname,collector,collected_at,kernel,load_avg,uptime_seconds,mem_total,mem_available,swap_total,swap_free,disk_total,disk_used) "
            "VALUES('%s','ssh',%lld,'%s',%s,%lld,%lld,%lld,%lld,%lld,%lld,%lld) "
            "ON DUPLICATE KEY UPDATE kernel=IF(VALUES(collected_at)>=collected_at,VALUES(kernel),kernel), "
            "load_avg=IF(VALUES(collected_at)>=collected_at,VALUES(load_avg),load_avg), "
            "uptime_seconds=IF(VALUES(collected_at)>=collected_at,VALUES(uptime_seconds),uptime_seconds), "
            "mem_total=IF(VALUES(collected_at)>=collected_at,VALUES(mem_total),mem_total), "
            "mem_available=IF(VALUES(collected_at)>=collected_at,VALUES(mem_available),mem_available), "
            "swap_total=IF(VALUES(collected_at)>=collected_at,VALUES(swap_total),swap_total), "
            "swap_free=IF(VALUES(collected_at)>=collected_at,VALUES(swap_free),swap_free), "
            "disk_total=IF(VALUES(collected_at)>=collected_at,VALUES(disk_total),disk_total), "
            "disk_used=IF(VALUES(collected_at)>=collected_at,VALUES(disk_used),disk_used), "
            "collected_at=GREATEST(collected_at,VALUES(collected_at))",
            name,(long long)h->remote_linux_collected_at,kernel,load,
            h->remote_linux_uptime,h->remote_linux_mem_total,h->remote_linux_mem_available,
            h->remote_linux_swap_total,h->remote_linux_swap_free,
            h->remote_linux_disk_total,h->remote_linux_disk_used);
        g_free(kernel); break;
    }
    default: break;
    }
    gboolean ok=sql && query(conn,sql);
    g_free(sql); g_free(name);
    return ok;
}

/* Connection ownership is unchanged: only the DB worker opens, uses and closes it. */
static MYSQL *host_db_connect(AppContext *app)
{
    HostDBContext *db = &app->hostdb;
    g_mutex_lock(&db->mutex);
    db->connect_attempts++;
    g_mutex_unlock(&db->mutex);
    db->connection_lost = FALSE;
    db->commit_attempted = FALSE;
    MYSQL *conn = mysql_init(NULL);
    if (!conn) { remember_error(db, "mysql_init failed"); return NULL; }
    unsigned int connect_timeout = 5, read_timeout = 15, write_timeout = 10;
    my_bool reconnect = 0; /* Never reconnect in the middle of a transaction. */
    if (mysql_options(conn, MYSQL_OPT_CONNECT_TIMEOUT, &connect_timeout) ||
        mysql_options(conn, MYSQL_OPT_READ_TIMEOUT, &read_timeout) ||
        mysql_options(conn, MYSQL_OPT_WRITE_TIMEOUT, &write_timeout) ||
        mysql_options(conn, MYSQL_OPT_RECONNECT, &reconnect) ||
        !mysql_real_connect(conn, app->database.db_host, app->database.db_user,
                            app->database.db_pass, app->database.db_name, 0, NULL, 0)) {
        remember_error(db, mysql_error(conn));
        mysql_close(conn);
        return NULL;
    }
    if (!db->restore_submitted && (!schema(conn) || !restore(app, conn))) {
        mysql_close(conn);
        return NULL;
    }
    db->restore_submitted = TRUE;
    g_mutex_lock(&db->mutex);
    db->connection = conn;
    db->connected = TRUE;
    db->next_retry_us = 0;
    guint64 established = ++db->connections_established;
    g_mutex_unlock(&db->mutex);
    HOSTDB_DEBUG(green, "%s", established == 1 ?
        "Dedicated MariaDB connection ready." : "MariaDB connection restored; resuming queued telemetry.");
    return conn;
}

static void host_db_disconnect(HostDBContext *db, MYSQL **conn, gboolean lost)
{
    g_mutex_lock(&db->mutex);
    db->connection = NULL;
    db->connected = FALSE;
    if (lost) db->connection_losses++;
    g_mutex_unlock(&db->mutex);
    if (*conn) mysql_close(*conn);
    *conn = NULL;
    if (lost) HOSTDB_DEBUG(red, "MariaDB connection lost: %s", db->last_error);
}

static gboolean worker_running(HostDBContext *db)
{
    g_mutex_lock(&db->mutex);
    gboolean running = db->running;
    g_mutex_unlock(&db->mutex);
    return running;
}

static void retry_later(HostDBContext *db, guint *delay)
{
    g_mutex_lock(&db->mutex);
    db->next_retry_us = g_get_monotonic_time() + (gint64)*delay * G_USEC_PER_SEC;
    g_mutex_unlock(&db->mutex);
    *delay = MIN(*delay * 2, HOST_DB_RETRY_MAX);
}

/* FIFO writes are retained during an outage; read requests fail explicitly.
 * Count all accepted jobs, including the local deferred queue, against the cap. */
static void defer_job(HostDBContext *db, GQueue *deferred, HostDBJob *job, gboolean front)
{
    if (front) g_queue_push_head(deferred, job);
    else g_queue_push_tail(deferred, job);
    g_mutex_lock(&db->mutex);
    db->deferred_jobs++;
    g_mutex_unlock(&db->mutex);
}

static void finish_job(HostDBContext *db, HostDBJob *job, gboolean ok, gboolean dropped)
{
    g_mutex_lock(&db->mutex);
    db->pending_jobs--;
    db->jobs_processed++;
    if (!ok) db->jobs_failed++;
    if (dropped) db->jobs_dropped++;
    g_mutex_unlock(&db->mutex);
    free_job(job);
}

static gpointer worker(gpointer data)
{
    AppContext *app = data;
    HostDBContext *db = &app->hostdb;
    MYSQL *conn = NULL;
    GQueue deferred = G_QUEUE_INIT;
    guint delay = HOST_DB_RETRY_MIN;
    guint completed_since_cleanup = 0;
    gboolean startup_cleanup = TRUE;
    for (;;) {
        gboolean running = worker_running(db);
        if (!conn && running && g_get_monotonic_time() >= db->next_retry_us) {
            conn = host_db_connect(app);
            if (conn) delay = HOST_DB_RETRY_MIN;
            else {
                HOSTDB_DEBUG(yellow, "Connection attempt failed: %s; retry in %us.", db->last_error, delay);
                retry_later(db, &delay);
            }
        }
        if (conn && running && (startup_cleanup || completed_since_cleanup >= 288)) {
            startup_cleanup = FALSE;
            completed_since_cleanup = 0;
            cleanup_history(conn);
            if (db->connection_lost) {
                host_db_disconnect(db, &conn, TRUE);
                retry_later(db, &delay);
            }
        }
        gboolean from_deferred = conn && !g_queue_is_empty(&deferred);
        HostDBJob *job = from_deferred ? g_queue_pop_head(&deferred) :
            g_async_queue_timeout_pop(db->queue, G_USEC_PER_SEC);
        if (!job) continue;
        if (from_deferred) {
            g_mutex_lock(&db->mutex);
            db->deferred_jobs--;
            g_mutex_unlock(&db->mutex);
        }
        if (job->type == DB_QUIT) { free_job(job); break; }
        running = worker_running(db);
        db->connection_lost = FALSE;
        db->commit_attempted = FALSE;
        if (conn && mysql_ping(conn) != 0) {
            remember_error(db, mysql_error(conn));
            host_db_disconnect(db, &conn, TRUE);
            retry_later(db, &delay);
        }
        if (!conn) {
            if (running && is_write_job(job)) { defer_job(db, &deferred, job, from_deferred); continue; }
            if (is_read_job(job)) trends_reply(app, job, g_strdup("Host database disconnected; historical query not executed.\n"));
            finish_job(db, job, FALSE, !running);
            continue;
        }
        gboolean ok = process(app, conn, job);
        if (!ok && db->connection_lost) {
            /* SSH history has an AUTO_INCREMENT key: an unacknowledged COMMIT
             * cannot be replayed safely. Other writes are ordered upserts. */
            gboolean uncertain = job->type == DB_COLLECTION && db->commit_attempted;
            host_db_disconnect(db, &conn, TRUE);
            retry_later(db, &delay);
            if (uncertain) {
                g_mutex_lock(&db->mutex);
                db->uncertain_commits++;
                g_mutex_unlock(&db->mutex);
                HOSTDB_DEBUG(red, "SSH history COMMIT outcome unknown; not replaying %s.", job->host.hostname);
            } else if (running && is_write_job(job)) {
                g_mutex_lock(&db->mutex);
                db->jobs_retried++;
                g_mutex_unlock(&db->mutex);
                /* This job precedes all other deferred or queued writes. */
                defer_job(db, &deferred, job, TRUE);
                continue;
            }
        }
        if (!ok && is_read_job(job)) trends_reply(app, job, g_strdup("Historical query failed: database unavailable or SQL error.\n"));
        finish_job(db, job, ok, FALSE);
        if (ok) completed_since_cleanup++;
    }
    /* Shutdown cannot wait indefinitely for an unavailable server. */
    while (!g_queue_is_empty(&deferred)) {
        HostDBJob *job = g_queue_pop_head(&deferred);
        g_mutex_lock(&db->mutex);
        db->deferred_jobs--;
        g_mutex_unlock(&db->mutex);
        finish_job(db, job, FALSE, TRUE);
    }
    host_db_disconnect(db, &conn, FALSE);
    mysql_thread_end();
    return NULL;
}

gboolean host_db_init(AppContext *app)
{
    if (!app) return FALSE;
    HostDBContext *db=&app->hostdb;
    g_mutex_init(&db->mutex);
    db->queue=g_async_queue_new();
    db->reply_sources = g_ptr_array_new_with_free_func((GDestroyNotify)g_source_unref);
    db->schedule_overrides = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    db->running=TRUE;
    db->thread=g_thread_new("host-db",worker,app);
    if (!db->thread) { db->running=FALSE; g_async_queue_unref(db->queue); db->queue=NULL; g_ptr_array_free(db->reply_sources, TRUE); g_hash_table_destroy(db->schedule_overrides); g_mutex_clear(&db->mutex); return FALSE; }
    return TRUE;
}

void host_db_shutdown(AppContext *app)
{
    if (!app || !app->hostdb.queue) return;

    HostDBContext *db=&app->hostdb;
    g_mutex_lock(&db->mutex);
    db->running=FALSE;
    HostDBJob *quit=g_new0(HostDBJob,1); quit->type=DB_QUIT;
    g_async_queue_push(db->queue,quit);
    g_mutex_unlock(&db->mutex);
    g_thread_join(db->thread);
    HOSTDB_DEBUG(yellow, "stopped, processed=%" G_GUINT64_FORMAT
        " failed=%" G_GUINT64_FORMAT " rejected=%" G_GUINT64_FORMAT
        " dropped=%" G_GUINT64_FORMAT, db->jobs_processed, db->jobs_failed,
        db->jobs_rejected, db->jobs_dropped);
    for (guint i = 0; i < db->reply_sources->len; i++)
        g_source_destroy(g_ptr_array_index(db->reply_sources, i));
    g_ptr_array_free(db->reply_sources, TRUE); db->reply_sources = NULL;
    g_hash_table_destroy(db->schedule_overrides); db->schedule_overrides = NULL;
    g_async_queue_unref(db->queue); db->queue=NULL;
    g_mutex_clear(&db->mutex);

}
