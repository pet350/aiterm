// part of aiterm project
// snmp_manager.c
// Function for handling SNMP monitoring
// By: Peter Talbott
// Assisted by: Gemini
// August 2026

#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <pthread.h>
#include <sys/prctl.h>
#include <mariadb/mysql.h>
#include <net-snmp/net-snmp-config.h>
#include <net-snmp/net-snmp-includes.h>
#include <time.h>
#include <errno.h>

#include "gui.h"
#include "utils.h"
#include "snmp_manager.h"
#include "snmp_hold_logic.h"
#include "host_analysis.h"
#include "snmp_forward.h"

/* All table access below is protected by SnmpContext.lock. No network I/O
 * or GTK calls while holding it. Addresses are compared case-insensitively;
 * communities are case-sensitive, since they are separate polling identities. */
static int64_t hold_now(void) { return g_get_monotonic_time() / G_USEC_PER_SEC; }

static SnmpTimeoutHold *hold_find_locked(AppContext *app, const char *address,
                                        const char *community, gboolean create)
{
    SnmpData *ctx = &app->SnmpContext;
    for (guint i = 0; i < ctx->hold_count; ++i) {
        SnmpTimeoutHold *h = &ctx->holds[i];
        if (!g_ascii_strcasecmp(h->address, address) && !strcmp(h->community, community))
            return h;
    }
    if (!create || ctx->hold_count >= MAX_SNMP_HOSTS) return NULL;
    SnmpTimeoutHold *h = &ctx->holds[ctx->hold_count++];
    memset(h, 0, sizeof(*h));
    g_strlcpy(h->address, address, sizeof(h->address));
    g_strlcpy(h->community, community, sizeof(h->community));
    return h;
}

static void hold_prune_locked(AppContext *app)
{
    SnmpData *ctx = &app->SnmpContext;
    guint kept = 0;
    for (guint i = 0; i < ctx->hold_count; ++i) {
        SnmpTimeoutHold *h = &ctx->holds[i];
        for (guint j = 0; j < ctx->total_targets; ++j) {
            SnmpHost *m = &app->SnmpMetric[j];
            if (m->is_active && !g_ascii_strcasecmp(m->ip_address, h->address) &&
                !strcmp(m->community, h->community)) {
                if (i != kept) ctx->holds[kept] = *h;
                ++kept;
                break;
            }
        }
    }
    memset(&ctx->holds[kept], 0, (ctx->hold_count - kept) * sizeof(ctx->holds[0]));
    ctx->hold_count = kept;
}

void snmp_hold_get_config(AppContext *app, unsigned *threshold, unsigned *seconds)
{
    if (app->SnmpContext.initialized) pthread_mutex_lock(&app->SnmpContext.lock);
    *threshold = app->SnmpContext.timeout_threshold;
    *seconds = app->SnmpContext.timeout_hold_sec;
    if (app->SnmpContext.initialized) pthread_mutex_unlock(&app->SnmpContext.lock);
}

gboolean snmp_hold_configure(AppContext *app, unsigned threshold, unsigned seconds)
{
    if (threshold > SNMP_HOLD_MAX_THRESHOLD || seconds < SNMP_HOLD_MIN_SECONDS ||
        seconds > SNMP_HOLD_MAX_SECONDS) return FALSE;
    SnmpData *ctx = &app->SnmpContext;
    if (ctx->initialized) pthread_mutex_lock(&ctx->lock);
    if (ctx->timeout_threshold != threshold || ctx->timeout_hold_sec != seconds) {
        ctx->timeout_threshold = threshold;
        ctx->timeout_hold_sec = seconds;
        memset(ctx->holds, 0, sizeof(ctx->holds));
        ctx->hold_count = 0;
        ++ctx->hold_generation;
    }
    if (ctx->initialized) pthread_mutex_unlock(&ctx->lock);
    return TRUE;
}

unsigned snmp_hold_resume(AppContext *app, const char *address)
{
    SnmpData *ctx = &app->SnmpContext;
    if (!ctx->initialized) return 0;
    unsigned cleared = 0;
    pthread_mutex_lock(&ctx->lock);
    for (guint i = 0; i < ctx->hold_count; ++i) {
        SnmpTimeoutHold *h = &ctx->holds[i];
        if (address && g_ascii_strcasecmp(h->address, address)) continue;
        if (h->streak || h->retry_at) ++cleared;
        h->streak = 0;
        h->retry_at = 0;
        ++h->generation;
    }
    pthread_mutex_unlock(&ctx->lock);
    return cleared;
}

static void hold_describe_locked(AppContext *app, const char *address,
                                 const char *community, gboolean active,
                                 char *out, size_t size)
{
    SnmpTimeoutHold *h = hold_find_locked(app, address, community, FALSE);
    int64_t now = hold_now();
    if (!active) g_strlcpy(out, "Admin disabled", size);
    else if (!app->SnmpContext.timeout_threshold) g_strlcpy(out, "Eligible (hold off)", size);
    else if (h && snmp_hold_blocked(h->retry_at, now))
        g_snprintf(out, size, "Held (%llds)", (long long)(h->retry_at - now));
    else if (h && h->retry_at) g_strlcpy(out, "Probe due", size);
    else if (h && h->streak)
        g_snprintf(out, size, "Timeouts %u/%u", h->streak, app->SnmpContext.timeout_threshold);
    else g_strlcpy(out, "Eligible", size);
}

void snmp_hold_target_status(AppContext *app, const char *address,
                            const char *community, gboolean active,
                            char *out, size_t size)
{
    if (!app->SnmpContext.initialized) {
        g_strlcpy(out, active ? "Not initialized" : "Admin disabled", size);
        return;
    }
    pthread_mutex_lock(&app->SnmpContext.lock);
    hold_describe_locked(app, address, community, active, out, size);
    pthread_mutex_unlock(&app->SnmpContext.lock);
}

char *snmp_hold_status(AppContext *app)
{
    unsigned threshold, seconds;
    snmp_hold_get_config(app, &threshold, &seconds);
    GString *s = g_string_new(NULL);
    g_string_append_printf(s, "SNMP timeout protection: %s | threshold=%u | hold=%us\n",
                           threshold ? "ON" : "OFF", threshold, seconds);
    if (!app->SnmpContext.initialized) return g_string_free(s, FALSE);
    pthread_mutex_lock(&app->SnmpContext.lock);
    unsigned count = 0;
    for (guint i = 0; i < app->SnmpContext.hold_count; ++i) {
        SnmpTimeoutHold *h = &app->SnmpContext.holds[i];
        if (!h->streak && !h->retry_at) continue;
        char state[64];
        hold_describe_locked(app, h->address, h->community, TRUE, state, sizeof(state));
        g_string_append_printf(s, "%s: %s (consecutive timeouts=%u)\n", h->address, state, h->streak);
        ++count;
    }
    pthread_mutex_unlock(&app->SnmpContext.lock);
    if (!count) g_string_append(s, "No timeout holds or accumulated timeout counts.\n");
    g_string_append(s, "Holds expire for a probe on the next normal polling cycle.\n");
    return g_string_free(s, FALSE);
}

void snmp_hold_command(AppContext *app, const char *args)
{
    gchar *arg = g_strdup(args ? args : "");
    g_strstrip(arg);
    unsigned threshold, seconds, n;
    snmp_hold_get_config(app, &threshold, &seconds);
    if (!*arg || !strcmp(arg, "status")) {
        char *status = snmp_hold_status(app);
        append_ai_text(app, status, "body_tag");
        g_free(status);
    } else if (g_str_has_prefix(arg, "threshold ") &&
               snmp_hold_parse(arg + 10, 0, SNMP_HOLD_MAX_THRESHOLD, &n)) {
        snmp_hold_configure(app, n, seconds);
        append_ai_text(app, "SNMP timeout threshold updated. Changed policy clears holds. Use /save config to persist.\n", "body_tag");
    } else if (g_str_has_prefix(arg, "duration ") &&
               snmp_hold_parse(arg + 9, SNMP_HOLD_MIN_SECONDS, SNMP_HOLD_MAX_SECONDS, &n)) {
        snmp_hold_configure(app, threshold, n);
        append_ai_text(app, "SNMP timeout hold duration updated. Changed policy clears holds. Use /save config to persist.\n", "body_tag");
    } else if (g_str_has_prefix(arg, "resume ") && arg[7] && !strchr(arg + 7, ' ')) {
        n = snmp_hold_resume(app, !strcmp(arg + 7, "*") ? NULL : arg + 7);
        char buf[128];
        g_snprintf(buf, sizeof(buf), "Cleared %u timeout state(s); eligible targets resume on next poll.\n", n);
        append_ai_text(app, buf, "body_tag");
    } else {
        append_ai_text(app, "Usage: /snmp hold status | threshold 0-100 | duration 10-86400 | resume HOST|*\n", "body_tag");
    }
    g_free(arg);
}

// Initialize SNMP variables in AppContext
void init_snmp_subsystem(AppContext *app) {
    if (!app) return;

    // 1. Initialize Master Context
    pthread_mutex_init(&app->SnmpContext.lock, NULL);
    pthread_cond_init(&app->SnmpContext.poller_cond, NULL);

    DEBUG_PRINT("[%s DEBUG %s]: [%sSNMP Initialize%s] %spthread mutex/condition initialized%s\n",
	app->ansi.lt_purple, app->ansi.normal, app->ansi.cyan, app->ansi.normal,
	app->ansi.lt_green, app->ansi.normal);

    app->SnmpContext.initialized = TRUE;
    app->SnmpContext.metrics = NULL;
    app->SnmpContext.poller_thread = 0;
    app->SnmpContext.loop_running = FALSE;
    app->SnmpContext.total_targets = 0;
    app->SnmpContext.active_alerts = 0;
    app->SnmpContext.payload = NULL;
    app->SnmpContext.hold_count = 0;
    ++app->SnmpContext.hold_generation;

    // IF not enabled or initialized specify it as FALSE
    if (!app->SnmpContext.enable_gemini_feed) {
        app->SnmpContext.enable_gemini_feed = FALSE;
    }

    // IF not set. initialize it to 10 seconds
    if (!app->SnmpContext.poll_interval_sec) {
        app->SnmpContext.poll_interval_sec = 10;
    }

    // 2. Initialize Static Host Array
    for (int i = 0; i < MAX_SNMP_HOSTS; i++) {
        memset(&app->SnmpMetric[i], 0, sizeof(SnmpHost));
        app->SnmpMetric[i].is_active = FALSE;
        app->SnmpMetric[i].alert_flag = FALSE;
        app->SnmpMetric[i].last_updated = 0;
        
        // Default fallback community string
        snprintf(app->SnmpMetric[i].community, sizeof(app->SnmpMetric[i].community), "public");
    }
    DEBUG_PRINT("[%s DEBUG %s]: [%sSNMP Initialize%s] %sCompleted%s\n",
	app->ansi.lt_purple, app->ansi.normal, app->ansi.cyan, app->ansi.normal,
	app->ansi.lt_green, app->ansi.normal);
}

gboolean snmp_load_targets_from_db(AppContext *app) {
    if (!app || !app->database.global_db_conn) return FALSE;

    pthread_mutex_lock(&app->access.db_mutex);

    char query[256];
    snprintf(query, sizeof(query),
         "SELECT id, label, ip_address, community, oid_str, is_active "
         "FROM snmp_targets LIMIT %d;", MAX_SNMP_HOSTS);
    
    if (mysql_query(app->database.global_db_conn, query)) {
        DEBUG_PRINT("[%s DEBUG %s]: [%sSNMP%s] %sDB query failed: %s%s%s\n", 
	    app->ansi.lt_purple, app->ansi.normal, app->ansi.cyan, app->ansi.normal,
            app->ansi.lt_green, app->ansi.lt_red, 
	    mysql_error(app->database.global_db_conn), app->ansi.normal);
        pthread_mutex_unlock(&app->access.db_mutex);
        return FALSE;
    }

    MYSQL_RES *res = mysql_store_result(app->database.global_db_conn);
    if (!res) {
        pthread_mutex_unlock(&app->access.db_mutex);
        return FALSE;
    }

    pthread_mutex_lock(&app->SnmpContext.lock);
    
    MYSQL_ROW row;
    int count = 0;
    gboolean targets_changed = FALSE;
    while ((row = mysql_fetch_row(res)) && count < MAX_SNMP_HOSTS) {
        int id = row[0] ? atoi(row[0]) : 0;
        SnmpHost *slot = &app->SnmpMetric[count];
        /* Never attach a cached sample to a different target after reload. */
        gboolean identity_changed = slot->id != id ||
            strcmp(slot->ip_address, row[2] ? row[2] : "") ||
            strcmp(slot->community, row[3] ? row[3] : "public") ||
            strcmp(slot->oid_str, row[4] ? row[4] : "");
        if (identity_changed || strcmp(slot->label, row[1] ? row[1] : "") ||
            slot->is_active != (row[5] ? atoi(row[5]) : 1)) targets_changed = TRUE;
        if (identity_changed) memset(slot, 0, sizeof(*slot));
        app->SnmpMetric[count].id = id;
        snprintf(app->SnmpMetric[count].label, sizeof(app->SnmpMetric[count].label), "%s", row[1] ? row[1] : "");
        snprintf(app->SnmpMetric[count].ip_address, sizeof(app->SnmpMetric[count].ip_address), "%s", row[2] ? row[2] : "");
        snprintf(app->SnmpMetric[count].community, sizeof(app->SnmpMetric[count].community), "%s", row[3] ? row[3] : "public");
        snprintf(app->SnmpMetric[count].oid_str, sizeof(app->SnmpMetric[count].oid_str), "%s", row[4] ? row[4] : "");
        app->SnmpMetric[count].is_active = row[5] ? atoi(row[5]) : 1;
        count++;
    }

    for (guint i = (guint)count; i < app->SnmpContext.total_targets; i++)
        memset(&app->SnmpMetric[i], 0, sizeof(SnmpHost));
    if ((guint)count != app->SnmpContext.total_targets) targets_changed = TRUE;
    app->SnmpContext.total_targets = count;
    hold_prune_locked(app);
    /* Refreshing an unchanged inventory does not discard a valid snapshot. */
    if (targets_changed) {
        app->SnmpContext.forward.target_revision++;
        g_clear_pointer(&app->SnmpContext.forward.snapshot, g_free);
    }

    pthread_mutex_unlock(&app->SnmpContext.lock);
    mysql_free_result(res);
    pthread_mutex_unlock(&app->access.db_mutex);

    DEBUG_PRINT("[%s DEBUG %s]: [%sSNMP%s] %sLoaded %s%d%s target(s) from database.%s\n",
	app->ansi.lt_purple, app->ansi.normal, app->ansi.cyan, app->ansi.normal,
	app->ansi.lt_green, app->ansi.yellow, count, app->ansi.lt_green, app->ansi.normal);
    return TRUE;
}

gboolean update_snmp_ticker_payload_wrapper(gpointer data) {
    AppContext *app = (AppContext *)data;
    if (!app || !app->gui.snmp_ticker_label || !app->sys.snmp_ticker_enabled) {
        return FALSE;
    }

    /* Do not interrupt a ticker pass with a fresh SNMP poll.  The poller may
     * run more often than the ticker can traverse the full payload, so the
     * completed flag acts as a simple hand-off between the poller and the
     * scrolling display. */
    if (!app->aiterm_runtime.ticker_completed) {
        DEBUG_PRINT("[%s DEBUG %s]: [%sSNMP Ticker%s] %sCurrent payload still scrolling; %sdeferring poll update%s.\n",
	    app->ansi.lt_purple, app->ansi.normal, app->ansi.cyan, app->ansi.normal,
	    app->ansi.lt_green, app->ansi.lt_red, app->ansi.normal);
        return FALSE;
    }

    /*
     * Build the ticker from EVERY populated SNMP array entry, not just the
     * value returned by one OID.  Include the target label, address, OID,
     * latest value, active state, alert state and last-update timestamp.
     * This makes the ticker a moving view of the complete SNMP array.
     */
    GString *summary = g_string_new("SNMP: No configured targets");
    guint populated = 0;
    guint active = 0;

    pthread_mutex_lock(&app->SnmpContext.lock);

    g_string_truncate(summary, 0);

    for (guint i = 0; i < app->SnmpContext.total_targets && i < MAX_SNMP_HOSTS; i++) {
        SnmpHost *host = &app->SnmpMetric[i];

        /* A database-loaded target is considered populated when it has an ID,
         * address, label, OID, or an existing value. */
        if (host->id <= 0 && !host->label[0] && !host->ip_address[0] && !host->oid_str[0]) {
            continue;
        }

        /* The ticker is a live view of enabled SNMP targets only.
         * Disabled targets remain in the array/configuration but are skipped
         * completely so they do not consume ticker space. */
        if (!host->is_active) {
            continue;
        }

        const char *label = host->label[0] ? host->label : "(unnamed)";
        const char *ip = host->ip_address[0] ? host->ip_address : "(no address)";
        const char *oid = host->oid_str[0] ? host->oid_str : "(no OID)";
        char state[64];
        hold_describe_locked(app, host->ip_address, host->community, TRUE, state, sizeof(state));
        const char *value = host->hold_skipped ? "NOT POLLED (temporary hold)" :
                            host->last_value[0] ? host->last_value : "PENDING";
        const char *alert = host->alert_flag ? "ALERT" : "OK";

        if (populated > 0) {
            g_string_append(summary, "     ||     ");
        }

        if (host->last_updated > 0) {
            char timestamp[32];
            struct tm tm_buf;
            localtime_r(&host->last_updated, &tm_buf);
            strftime(timestamp, sizeof(timestamp), "%H:%M:%S", &tm_buf);

            g_string_append_printf(summary,
                "[%u] %s | IP=%s | OID=%s | VALUE=%s | STATE=ON | POLL=%s | %s | UPDATED=%s",
                i + 1, label, ip, oid, value, state, alert, timestamp);
        } else {
            g_string_append_printf(summary,
                "[%u] %s | IP=%s | OID=%s | VALUE=%s | STATE=ON | POLL=%s | %s | UPDATED=NEVER",
                i + 1, label, ip, oid, value, state, alert);
        }

        populated++;
        if (host->is_active) active++;
    }

    pthread_mutex_unlock(&app->SnmpContext.lock);

    if (populated == 0) {
        g_string_assign(summary, "SNMP: No configured targets");
    } else {
        /* Prefix the complete array payload with useful target counts. */
        GString *full = g_string_new(NULL);
        g_string_append_printf(full,
            "SNMP: %u Targets | %u Active     ||     %s",
            populated, active, summary->str);
        g_string_free(summary, TRUE);
        summary = full;
    }

    update_snmp_ticker_payload(app, summary->str);

    pthread_mutex_lock(&app->SnmpContext.lock);
    g_free(app->SnmpContext.payload);
    app->SnmpContext.payload = g_strdup(summary->str);
    pthread_mutex_unlock(&app->SnmpContext.lock);

    DEBUG_PRINT("[%s DEBUG %s]: [%sSNMP Ticker%s] %sUpdated complete array: %s%s%s\n", 
	app->ansi.lt_purple, app->ansi.normal, app->ansi.cyan, app->ansi.normal,
	app->ansi.lt_green, app->ansi.cyan, summary->str, app->ansi.normal);
    g_string_free(summary, TRUE);

    return FALSE;
}

void dump_raw_snmp_payload_to_ai(AppContext *app) {
    if (!app) return;

    /* Copy the payload while holding the same mutex used by the writer. */
    pthread_mutex_lock(&app->SnmpContext.lock);
    char *payload_copy = app->SnmpContext.forward.snapshot
        ? g_strdup(app->SnmpContext.forward.snapshot)
        : NULL;
    pthread_mutex_unlock(&app->SnmpContext.lock);

    if (!payload_copy) {
        DEBUG_PRINT("[%s DEBUG %s]: [%sDump SNMP%s] %sNo Payload to dump!%s\n",
	    app->ansi.lt_purple, app->ansi.normal, app->ansi.cyan, app->ansi.normal,
            app->ansi.lt_green, app->ansi.normal );
        append_ai_text(app, "No completed SNMP snapshot available.\n", "body_tag");
        return;
    }
    DEBUG_PRINT("[%s DEBUG %s]: [%sDump SNMP%s] %sRaw Payload: %s%s%s\n", 
	app->ansi.lt_purple, app->ansi.normal, app->ansi.cyan, app->ansi.normal,
	app->ansi.lt_green, app->ansi.cyan, payload_copy, app->ansi.normal);

    // Dispatch the insertion to the main GUI thread
    // Assuming 'append_ai_text' is the primary way to inject into the gemini_view
    // We pass the payload_copy to a callback that frees it after usage
    g_idle_add((GSourceFunc)append_raw_payload_idle, (gpointer)payload_copy);
}

gboolean append_raw_payload_idle(gpointer data) {
    char *text = (char *)data;
    // Assuming 'app' is accessible globally or passed in a custom struct
    // Ensure you target the correct pane if you have multiple
    append_ai_text(global_app, text, "body_tag");
    g_free(text);
    return FALSE;
}


gboolean update_ticker_idle_cb(gpointer data) {
    AppContext *app = (AppContext *)data;
    if (app && app->gui.status_label) {
        gtk_label_set_text(GTK_LABEL(app->gui.status_label), "SNMP: Idle");
    }
    return FALSE;
}

gboolean update_ticker_polling_cb(gpointer data) {
    AppContext *app = (AppContext *)data;
    if (app && app->gui.status_label) {
        gtk_label_set_text(GTK_LABEL(app->gui.status_label), "SNMP: Busy");
    }
    return FALSE;
}

void snmp_poll_all_targets(AppContext *app) {
    if (!app) return;

    pthread_mutex_lock(&app->SnmpContext.lock);
    guint64 target_revision = app->SnmpContext.forward.target_revision;
    pthread_mutex_unlock(&app->SnmpContext.lock);
    g_idle_add(update_ticker_polling_cb, app);
    const int64_t cycle_started = hold_now();

    /*
     * IMPORTANT: Never hold SnmpContext.lock while doing network I/O.
     * Net-SNMP's synchronous calls may block for several seconds on a bad
     * target.  The GTK thread also uses this mutex to build the ticker, so
     * holding it across snmp_synch_response() can freeze the entire UI.
     *
     * We snapshot one target's configuration, release the lock, perform the
     * network transaction, then briefly reacquire the lock only to publish
     * the result.
     */
    for (guint i = 0; i < MAX_SNMP_HOSTS; i++) {
        char ip_address[sizeof(app->SnmpMetric[i].ip_address)];
        char community[sizeof(app->SnmpMetric[i].community)];
        char oid_str[sizeof(app->SnmpMetric[i].oid_str)];
        gboolean is_active;
        int target_id;
        guint64 hold_generation, group_generation = 0;

        pthread_mutex_lock(&app->SnmpContext.lock);
        if (i >= app->SnmpContext.total_targets) {
            pthread_mutex_unlock(&app->SnmpContext.lock);
            break;
        }

        is_active = app->SnmpMetric[i].is_active;
        SnmpHost *metric = &app->SnmpMetric[i];
        SnmpTimeoutHold *hold = hold_find_locked(app, metric->ip_address, metric->community,
            is_active && app->SnmpContext.timeout_threshold);
        if (is_active && app->SnmpContext.timeout_threshold && hold &&
            snmp_hold_blocked(hold->retry_at, cycle_started)) {
            // Preserve the last real result/timestamp, but do not reuse it as a fresh sample.
            metric->sample_valid = FALSE;
            metric->hold_skipped = TRUE;
            pthread_mutex_unlock(&app->SnmpContext.lock);
            continue;
        }
        hold_generation = app->SnmpContext.hold_generation;
        if (hold) group_generation = hold->generation;
        target_id = app->SnmpMetric[i].id;
        snprintf(ip_address, sizeof(ip_address), "%s", app->SnmpMetric[i].ip_address);
        snprintf(community, sizeof(community), "%s", app->SnmpMetric[i].community);
        snprintf(oid_str, sizeof(oid_str), "%s", app->SnmpMetric[i].oid_str);
        pthread_mutex_unlock(&app->SnmpContext.lock);

        if (!is_active) continue;

        char result[sizeof(app->SnmpMetric[i].last_value)];
        time_t updated = 0;
        guint counter_bits = 0;
        guint64 counter_value = 0;
        int hold_result = SNMP_HOLD_OTHER;
        result[0] = '\0';

        netsnmp_session session, *ss = NULL;
        netsnmp_pdu *pdu = NULL, *response = NULL;
        oid name[MAX_OID_LEN];
        size_t name_length = MAX_OID_LEN;

        snmp_sess_init(&session);
        session.peername = ip_address;
        session.version = SNMP_VERSION_2c;
        session.community = (u_char *)community;
        session.community_len = strlen(community);
        // Keep an unresponsive device from monopolizing the poller. These
        // values affect only the worker thread, never the GTK event loop.
        session.timeout = 1500000L;  // 1.5 seconds
        session.retries = 1;

        DEBUG_PRINT("[%s DEBUG %s]: [%sSNMP%s] %sPolling target %s%u %s%s%s OID=%s%s%s\n",
	    app->ansi.lt_purple, app->ansi.normal, app->ansi.cyan, app->ansi.normal,
            app->ansi.lt_green, app->ansi.lt_red,  i + 1, app->ansi.yellow, ip_address,
	    app->ansi.lt_green, app->ansi.cyan,  oid_str, app->ansi.normal);

        ss = snmp_open(&session);
        if (!ss) {
            snprintf(result, sizeof(result), "SNMP OPEN ERROR");
        } else if (!read_objid(oid_str, name, &name_length)) {
            snprintf(result, sizeof(result), "INVALID OID");
        } else {
            pdu = snmp_pdu_create(SNMP_MSG_GET);
            if (!pdu) {
                snprintf(result, sizeof(result), "PDU ALLOCATION ERROR");
            } else {
                snmp_add_null_var(pdu, name, name_length);
                int status = snmp_synch_response(ss, pdu, &response);
                if (status == STAT_TIMEOUT) hold_result = SNMP_HOLD_TIMEOUT;
                else if (status == STAT_SUCCESS && response) hold_result = SNMP_HOLD_RESPONSE;
                if (status == STAT_SUCCESS && response && response->errstat == SNMP_ERR_NOERROR) {
                    for (netsnmp_variable_list *vars = response->variables; vars; vars = vars->next_variable) {
                        snprint_value(result, sizeof(result), vars->name, vars->name_length, vars);
                        if (vars->type != SNMP_NOSUCHOBJECT && vars->type != SNMP_NOSUCHINSTANCE &&
                            vars->type != SNMP_ENDOFMIBVIEW && vars->type != ASN_NULL && result[0]) {
                            updated = time(NULL);
                            if (vars->type == ASN_COUNTER && vars->val.integer) {
                                counter_bits = 32;
                                counter_value = (guint32)*vars->val.integer;
                            } else if (vars->type == ASN_COUNTER64 && vars->val.counter64) {
                                counter_bits = 64;
                                counter_value = ((guint64)(guint32)vars->val.counter64->high << 32) |
                                                 (guint32)vars->val.counter64->low;
                            }
                        }
                        break;
                    }
                    if (!result[0]) {
                        snprintf(result, sizeof(result), "NO VALUE");
                    }
                } else if (status == STAT_TIMEOUT) {
                    snprintf(result, sizeof(result), "TIMEOUT");
                } else {
                    snprintf(result, sizeof(result), "SNMP ERROR");
                }
            }
        }

        if (response) snmp_free_pdu(response);
        if (ss) snmp_close(ss);

        pthread_mutex_lock(&app->SnmpContext.lock);
        /* The target table can be reloaded while a request is in flight.
         * Only publish into the same array slot if it still represents the
         * same target ID/address/OID snapshot.  Otherwise discard the stale
         * result rather than corrupting a newly loaded configuration. */
        if (i < app->SnmpContext.total_targets &&
            app->SnmpMetric[i].is_active &&
            app->SnmpMetric[i].id == target_id &&
            strcmp(app->SnmpMetric[i].community, community) == 0 &&
            strcmp(app->SnmpMetric[i].ip_address, ip_address) == 0 &&
            strcmp(app->SnmpMetric[i].oid_str, oid_str) == 0) {
            snprintf(app->SnmpMetric[i].last_value,
                     sizeof(app->SnmpMetric[i].last_value), "%s", result);
            app->SnmpMetric[i].sample_valid = updated > 0;
            app->SnmpMetric[i].hold_skipped = FALSE;
            if (hold_generation == app->SnmpContext.hold_generation &&
                app->SnmpContext.timeout_threshold) {
                SnmpTimeoutHold *h = hold_find_locked(app, ip_address, community, FALSE);
                if (h && group_generation == h->generation) {
                    int change = snmp_hold_record(app->SnmpContext.timeout_threshold,
                        app->SnmpContext.timeout_hold_sec, hold_result, hold_now(),
                        &h->streak, &h->retry_at);
                    if (change > 0) {
                        DEBUG_PRINT("[%s DEBUG %s]: [SNMP HOLD] %s%s temporarily held for %us after %u timeout(s)%s\n",
                            app->ansi.lt_purple, app->ansi.normal, app->ansi.yellow,
                            ip_address, app->SnmpContext.timeout_hold_sec, h->streak, app->ansi.normal);
                    } else if (change < 0) {
                        DEBUG_PRINT("[%s DEBUG %s]: [SNMP HOLD] %s%s responded; normal polling resumed%s\n",
                            app->ansi.lt_purple, app->ansi.normal, app->ansi.lt_green,
                            ip_address, app->ansi.normal);
                    }
                }
            }
            app->SnmpMetric[i].counter_bits = counter_bits;
            app->SnmpMetric[i].counter_value = counter_value;
            if (updated > 0) app->SnmpMetric[i].last_updated = updated;
        }
        pthread_mutex_unlock(&app->SnmpContext.lock);
    }

    /* The worker thread must never touch GTK directly.  Schedule the ticker
     * update on the GTK main context after the poll has completed. */
    /* Publish independently of the ticker and AI forwarding switch. */
    snmp_forward_publish(app, target_revision);
    host_analysis_import_snmp(app);
    g_idle_add(update_snmp_ticker_payload_wrapper, app);
    g_idle_add(update_ticker_idle_cb, app);
}

void snmp_force_poll(AppContext *app) {
    if (app) snmp_poll_all_targets(app);
}

void *snmp_poller_worker(void *data) {
    AppContext *app = (AppContext *)data;
    if (!app) return NULL;
    SET_THREAD_NAME(AITERM_THREAD_SNMP);
    while (TRUE) {
        // 1. Check if we should stop
        pthread_mutex_lock(&app->SnmpContext.lock);
        if (!app->SnmpContext.loop_running) {
            pthread_mutex_unlock(&app->SnmpContext.lock);
            break;
        }
        
        // 2. Get poll interval
        int interval = app->SnmpContext.poll_interval_sec;
        if (interval <= 0) interval = 10;
        pthread_mutex_unlock(&app->SnmpContext.lock);
        
        // 3. Do polling work (outside the lock)
        snmp_poll_all_targets(app);
      
        // 4. Database updates
        for (guint i = 0; i < MAX_SNMP_HOSTS; i++) {
            int target_id;
            char last_value[256];

            pthread_mutex_lock(&app->SnmpContext.lock);
            if (i >= app->SnmpContext.total_targets) {
                pthread_mutex_unlock(&app->SnmpContext.lock);
                break;
            }
            if (app->SnmpMetric[i].hold_skipped) {
                pthread_mutex_unlock(&app->SnmpContext.lock);
                continue;
            }
            target_id = app->SnmpMetric[i].id;
            snprintf(last_value, sizeof(last_value), "%s", app->SnmpMetric[i].last_value);
            pthread_mutex_unlock(&app->SnmpContext.lock);

            // Update database if connected
            if (app->database.global_db_conn && target_id > 0) {
                pthread_mutex_lock(&app->access.db_mutex);
                char query[512];
                snprintf(query, sizeof(query),
                         "UPDATE snmp_targets SET last_value = '%s' WHERE id = %d;",
                         last_value, target_id);
                mysql_query(app->database.global_db_conn, query);
                pthread_mutex_unlock(&app->access.db_mutex);
            }
        }

        pthread_mutex_lock(&app->SnmpContext.lock);
        interval = app->SnmpContext.poll_interval_sec;
        pthread_mutex_unlock(&app->SnmpContext.lock);

        // 5. Wait for next poll interval (or shutdown signal)
        struct timespec wake_time;
        clock_gettime(CLOCK_REALTIME, &wake_time);
        wake_time.tv_sec += interval;

        pthread_mutex_lock(&app->SnmpContext.lock);
        if (app->SnmpContext.loop_running) {
            pthread_cond_timedwait(&app->SnmpContext.poller_cond,
                                   &app->SnmpContext.lock,
                                   &wake_time);
        }
        pthread_mutex_unlock(&app->SnmpContext.lock);
    }
    
    return NULL;
}


void snmp_start_poller(AppContext *app) {
    if (!app || !app->SnmpContext.initialized) return;

    pthread_mutex_lock(&app->SnmpContext.lock);
    if (app->SnmpContext.loop_running) {
        pthread_mutex_unlock(&app->SnmpContext.lock);
        return;
    }
    app->SnmpContext.loop_running = TRUE;
    pthread_mutex_unlock(&app->SnmpContext.lock);

    if (pthread_create(&app->SnmpContext.poller_thread, NULL, snmp_poller_worker, app) != 0) {
        pthread_mutex_lock(&app->SnmpContext.lock);
        app->SnmpContext.loop_running = FALSE;
        app->SnmpContext.poller_thread = 0;
        pthread_mutex_unlock(&app->SnmpContext.lock);
        DEBUG_PRINT("[ERROR]: [SNMP] Failed to spawn poller thread.\n");
        return;
    }
    DEBUG_PRINT("[%s DEBUG %s]: [%sSNMP%s] %sPoller thread spawned successfully.%s\n",
	app->ansi.lt_purple, app->ansi.normal, app->ansi.cyan, app->ansi.normal,
        app->ansi.lt_green, app->ansi.normal);
}

void snmp_stop_poller(AppContext *app) {
    if (!app || !app->SnmpContext.initialized) return;

    pthread_mutex_lock(&app->SnmpContext.lock);
    gboolean was_running = app->SnmpContext.loop_running;
    app->SnmpContext.loop_running = FALSE;
    pthread_cond_broadcast(&app->SnmpContext.poller_cond);
    pthread_t thread = app->SnmpContext.poller_thread;
    app->SnmpContext.poller_thread = 0;
    pthread_mutex_unlock(&app->SnmpContext.lock);

    if (was_running && thread != 0) {
        DEBUG_PRINT("[%s DEBUG %s]: [%sSNMP%s] %sJoining poller thread.%s\n",
	    app->ansi.lt_purple, app->ansi.normal, app->ansi.cyan, app->ansi.normal,
            app->ansi.lt_green, app->ansi.normal);
        pthread_join(thread, NULL);
    }

    snmp_shutdown("aiterm");
    pthread_cond_destroy(&app->SnmpContext.poller_cond);
    pthread_mutex_destroy(&app->SnmpContext.lock);
    app->SnmpContext.initialized = FALSE;
    g_free(app->SnmpContext.payload);
    app->SnmpContext.payload = NULL;
    g_clear_pointer(&app->SnmpContext.forward.snapshot, g_free);
}
