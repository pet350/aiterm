// part of aiterm project
// tee_handler.c
// Logic for capturing terminal streams and backgrounding AI analysis
// By: Peter Talbott
// Assisted by: Gemini
// May 2026

#include <string.h>
#include <stdlib.h>
#include "tee_handler.h"
#include "update.h"
#include "gemini.h"
#include "openai.h"
#include "ai_provider.h"
#include "utils.h"
#include "session_manager.h"
#include "noisefilter.h"
#include "snmp_manager.h"
#include "terminal.h"

static gboolean reset_ai_status_idle(gpointer data) {
    AppContext *app = (AppContext *)data;
    if (app) update_status_label(app, "Ready");
    return FALSE;
}



void tee_handler_init(AppContext *app) {
    if (!app) return;

    const char *lt_pl G_GNUC_UNUSED = app->ansi.lt_purple;
    const char *cy G_GNUC_UNUSED = app->ansi.cyan;
    const char *yl G_GNUC_UNUSED = app->ansi.yellow;
    const char *gr G_GNUC_UNUSED = app->ansi.green;
    const char *red G_GNUC_UNUSED = app->ansi.red;
    const char *nml G_GNUC_UNUSED = app->ansi.normal;

    app->aiterm_runtime.tee_accumulator = g_string_new("");
    g_mutex_init(&app->access.buffer_mutex);
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sTee Handler%s] %sinitialized.%s\n",
	lt_pl, nml, cy, nml, gr, nml);


}

// ATOMIC SNAPSHOT (The 0.8.2 fix):
// Grabs text and clears the buffer in one locked operation
// to prevent splicing and duplication bugs.
/*
 * Return a snapshot of the pending Tee accumulator without consuming it.
 * This is used when a human asks the AI a question after terminal output has
 * arrived but before the timed Tee flush has persisted/forwarded it.
 */
char* tee_peek_for_ai(AppContext *app) {
    if (!app || !app->aiterm_runtime.tee_accumulator) return NULL;

    char *snapshot = NULL;
    g_mutex_lock(&app->access.buffer_mutex);

    if (app->aiterm_runtime.tee_accumulator->len > 0) {
        snapshot = g_strdup(app->aiterm_runtime.tee_accumulator->str);
    }

    g_mutex_unlock(&app->access.buffer_mutex);

    if (!snapshot || !*snapshot) {
        g_free(snapshot);
        return NULL;
    }

    char *clean = strip_blank_lines(snapshot);
    g_free(snapshot);
    return clean;
}

/*
 * Return the newest persisted terminal TEE row for the current session.
 *
 * The manual AI path can arrive after the timed TEE flush has already moved
 * the accumulator into MariaDB. In that case tee_peek_for_ai() is empty, but
 * the newest terminal capture is still the most relevant context. Do not use
 * the VTE widget snapshot in preference to this row because VTE scrollback
 * can contain substantially older output and duplicate the capture.
 */
char* tee_get_latest_for_ai(AppContext *app) {
    if (!app || !app->database.global_db_conn || !app->session.session_uuid)
        return NULL;

    const char *lt_pl G_GNUC_UNUSED = app->ansi.lt_purple;
    const char *cy G_GNUC_UNUSED = app->ansi.cyan;
    const char *yl G_GNUC_UNUSED = app->ansi.yellow;
    const char *gr G_GNUC_UNUSED = app->ansi.green;
    const char *red G_GNUC_UNUSED = app->ansi.red;
    const char *nml G_GNUC_UNUSED = app->ansi.normal;

    MYSQL *db = app->database.global_db_conn;
    const char *uuid = app->session.write_to_global
                     ? GLOBAL_SESSION_UUID
                     : app->session.session_uuid;

    mysql_thread_init();
    pthread_mutex_lock(&app->access.db_mutex);

    char *escaped_uuid = g_malloc((strlen(uuid) * 2) + 1);
    if (!escaped_uuid) {
        pthread_mutex_unlock(&app->access.db_mutex);
        mysql_thread_end();
        return NULL;
    }

    unsigned long escaped_len = mysql_real_escape_string(
        db, escaped_uuid, uuid, (unsigned long)strlen(uuid));
    escaped_uuid[escaped_len] = '\0';

    /* Scope to the focused tab: captures are stamped "[tab pts/N]" by
     * terminal_capture_pending_tee(), so a manual question asked from one tab
     * never gets another tab's (or a noisy log tab's) newest row. */
    const char *tab = terminal_active_tab_name(app);
    char *tab_filter = tab ? g_strdup_printf("AND content LIKE '%%[tab %s]%%' ", tab)
                           : g_strdup("");
    char *query = g_strdup_printf(
        "SELECT content, sequence_id FROM aiterm_history "
        "WHERE session_uuid = '%s' AND is_tee = 1 AND role = 'terminal' %s"
        "ORDER BY id DESC LIMIT 1",
        escaped_uuid, tab_filter);
    g_free(tab_filter);

    char *snapshot = NULL;
    if (query && mysql_query(db, query) == 0) {
        MYSQL_RES *res = mysql_store_result(db);
        if (res) {
            MYSQL_ROW row = mysql_fetch_row(res);
            if (row && row[0] && *row[0]) {
                snapshot = g_strdup(row[0]);
                DEBUG_PRINT("[ %sDEBUG%s ]: [%sTEE DB%s] %sLatest persisted terminal snapshot=[%s%zu%s] bytes sequence=[%s%s%s]%s\n",
		    lt_pl, nml, cy, nml, gr,
                    red, strlen(snapshot), gr,
		    red, row[1] ? row[1] : "?", gr, nml);
            }
            mysql_free_result(res);
        }
    } else if (query) {
        DEBUG_PRINT("[ %sDEBUG%s ]: [%sTEE DB%s] %sLatest snapshot query %sfailed: %s%s%s\n",
		lt_pl, nml, cy, nml, gr, yl,
                red, mysql_error(db), nml);
    }

    g_free(query);
    g_free(escaped_uuid);
    pthread_mutex_unlock(&app->access.db_mutex);
    mysql_thread_end();


    return snapshot;
}

char* tee_extract_for_ai(AppContext *app) {
    if (!app || !app->aiterm_runtime.tee_accumulator) return NULL;
    char *snapshot = NULL;

    const char *lt_pl G_GNUC_UNUSED = app->ansi.lt_purple;
    const char *cy G_GNUC_UNUSED = app->ansi.cyan;
    const char *yl G_GNUC_UNUSED = app->ansi.yellow;
    const char *gr G_GNUC_UNUSED = app->ansi.green;
    const char *red G_GNUC_UNUSED = app->ansi.red;
    const char *nml G_GNUC_UNUSED = app->ansi.normal;

    g_mutex_lock(&app->access.buffer_mutex);
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sTEE_EXTRACT_FOR_AI%s]: %sLocked buffer mutex%s\n",
	lt_pl, nml, cy, nml, gr, nml);
    if (app->aiterm_runtime.tee_accumulator->len > 5) {
        snapshot = g_strdup(app->aiterm_runtime.tee_accumulator->str);
        DEBUG_PRINT("[ %sDEBUG%s ]: [%sTEE_EXTRACT%s ] %sSnapshot=%s%zu%s bytes%s\n",
		lt_pl, nml, cy, nml, gr,
                red, snapshot ? strlen(snapshot) : 0UL,
		gr, nml);
        g_string_assign(app->aiterm_runtime.tee_accumulator, "");
    } else {
        DEBUG_PRINT("[ %sDEBUG%s ]: [%sTEE_EXTRACT%s ] %saccumulator only %s%zu%s bytes; %snothing to flush%s\n",
		lt_pl, nml, cy, nml, gr,
                red, app->aiterm_runtime.tee_accumulator->len,
		gr, red, nml);
    }
    g_mutex_unlock(&app->access.buffer_mutex);
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sTEE_EXTRACT_FOR_AI%s]: %sUnlocked buffer mutex%s\n",
	lt_pl, nml, cy, nml, gr, nml);


    return strip_blank_lines(snapshot);
}

// THREADED FLUSH (The 0.8.3 fix):
// This returns INSTANTLY to the UI thread, spawning a background
// worker to handle the network latency of the AI API.
void tee_flush_pending_to_history(AppContext *app) {
    if (!app || !app->aiterm_runtime.tee_accumulator)
        return;

    const char *lt_pl G_GNUC_UNUSED = global_app->ansi.lt_purple;
    const char *cy G_GNUC_UNUSED = global_app->ansi.cyan;
    const char *yl G_GNUC_UNUSED = global_app->ansi.yellow;
    const char *gr G_GNUC_UNUSED = global_app->ansi.green;
    const char *red G_GNUC_UNUSED = global_app->ansi.red;
    const char *nml G_GNUC_UNUSED = global_app->ansi.normal;

    char *local_out = tee_extract_for_ai(app);
    if (!local_out || !*local_out) {
        g_free(local_out);
        DEBUG_PRINT("[ %sDEBUG%s ]: [%sTEE FLUSH%s] %sNo pending TEE data to persist.%s\n",
	   lt_pl, nml, cy, nml, yl, nml);
        return;
    }

    DEBUG_PRINT("[ %sDEBUG%s ]: [%sTEE FLUSH%s] %sPersisting [%s%zu%s] bytes without AI dispatch.%s\n",
		lt_pl, nml, cy, nml, gr,
                red, strlen(local_out), gr, nml);\

    save_tee_to_history(local_out, NULL, "terminal");


    g_free(local_out);
}

void tee_flush_timed(AppContext *app) {
    if (!app) return;
    if (!g_atomic_int_compare_and_exchange(&app->sys.is_processing, 0, 1))
        return;

    const char *lt_pl G_GNUC_UNUSED = app->ansi.lt_purple;
    const char *cy G_GNUC_UNUSED = app->ansi.cyan;
    const char *yl G_GNUC_UNUSED = app->ansi.yellow;
    const char *gr G_GNUC_UNUSED = app->ansi.green;
    const char *red G_GNUC_UNUSED = app->ansi.red;
    const char *nml G_GNUC_UNUSED = app->ansi.normal;

    // Grab the text snapshot safely
    char *local_out = tee_extract_for_ai(app);
    if (!local_out) {
        g_atomic_int_set(&app->sys.is_processing, 0);
        return;
    }

    DEBUG_PRINT("[ %sDEBUG%s ]: [%sTimed Tee Flush%s] %sProcessing Payload%s\n",
	lt_pl, nml, cy, nml, yl, nml);

    /* Tee collection and AutoReply are deliberately separate functions:
     *   - Tee ON + AutoReply OFF: capture and save terminal data only.
     *   - Tee ON + AutoReply ON: capture, save, and send the data to AI.
     *
     * The accumulator must still be flushed when Tee is enabled by itself,
     * otherwise terminal history never reaches the database.  What caused
     * the regression was making that flush unconditional AI work. */
    if (!app->sys.autoreply_enabled) {
        DEBUG_PRINT("[ %sDEBUG%s ]: [%sTimed Tee Flush%s] %sAutoReply OFF: saving terminal data only%s\n",
            lt_pl, nml, cy, nml, gr, nml);

        save_tee_to_history(local_out, NULL, "terminal");
        g_free(local_out);
        g_atomic_int_set(&app->sys.is_processing, 0);
        update_status_label(app, "Ready");

        return;
    }

    update_status_label(app, "AI is analyzing (Background)...");

    // Package data for the background thread
    TeeResponseData *trd = g_malloc0(sizeof(TeeResponseData));
    trd->app = app;
    trd->history_role = g_strdup("terminal");
    char *clean_local = strip_blank_lines(local_out);
    trd->terminal_output = clean_local;
    trd->context_type = TAG_LOG_DUMP;
    g_free(local_out);

    // START BACKGROUND THREAD: This is what stops the terminal from hanging!
    g_thread_unref(g_thread_new(AITERM_THREAD_TEE, (GThreadFunc)tee_ai_thread_func, trd));


}

// BACKGROUND WORKER:
// This runs on a separate CPU thread. It can "hang" waiting for
// the internet/API without affecting the terminal UI responsiveness.
gpointer tee_ai_thread_func(gpointer data) {
    TeeResponseData *trd = (TeeResponseData*)data;
    AppContext *app = trd->app;

    /* Terminal/SNMP data is supplied separately as typed XML context. Keep the
     * instruction itself small so the source payload is not duplicated. */
    char *final_prompt = g_strdup(
        "Analyze the supplied terminal context concisely. Focus on hardware IDs, "
        "network configurations, errors, and other actionable evidence.");

    char *clean_prompt = strip_blank_lines(final_prompt);
    TagType context_type = trd->context_type ? trd->context_type : TAG_LOG_DUMP;
    char *response = ai_provider_send_with_context_types(
        app, clean_prompt, trd->terminal_output, TAG_USER, context_type);
    g_free(clean_prompt);

    if (response) {
        trd->response_text = strip_blank_lines(response);
        // Signal the UI thread to display results safely
        g_idle_add(update_tee_ui, trd);
    } else {
        // RESET FLAG on failure so the app doesn't stay locked forever
        g_atomic_int_set(&app->sys.is_processing, 0);
        g_idle_add(reset_ai_status_idle, app);
        g_free(trd->terminal_output);
        g_free(trd->history_role);
        g_free(trd);
    }

    g_free(final_prompt);
    return NULL;
}

// GUI UPDATE CALLBACK:
// Safely runs on the Main UI Thread to update GTK widgets.
gboolean update_tee_ui(gpointer data) {
    TeeResponseData *trd = (TeeResponseData *)data;
    if (!trd || !trd->app) return FALSE;

    const char *lt_pl G_GNUC_UNUSED = global_app->ansi.lt_purple;
    const char *cy G_GNUC_UNUSED = global_app->ansi.cyan;
    const char *yl G_GNUC_UNUSED = global_app->ansi.yellow;
    const char *gr G_GNUC_UNUSED = global_app->ansi.green;
    const char *red G_GNUC_UNUSED = global_app->ansi.red;
    const char *nml G_GNUC_UNUSED = global_app->ansi.normal;

    DEBUG_PRINT("[ %sDEBUG%s ]: [%sTEE_UI%s] %strd=[%s%p%s] terminal=[%s%p%s] response=[%s%p%s]%s\n",
	lt_pl, nml, cy, nml, yl,
        red, (void*)trd, yl,
        red, (void*)trd->terminal_output, yl,
	red, (void*)trd->response_text, yl, nml);
    char *ai_text = extract_ai_text(trd->response_text);
    DEBUG_PRINT("[ %sDEBUG%s]: [%sTEE_UI%s] %sextract_ai_text -> [%s%p%s]%s\n",
	lt_pl, nml, cy, nml, gr,
	red,  (void*)ai_text, gr, nml);

    if (ai_text) {
        // Display in AI Pane
        write_to_ai_pane(trd->app, "AI (Auto-Reply): ", ai_text, "user_tag", "ai_tag");

        // SAVE TO DATABASE: Ensure automated insights are in the 100-msg history
        DEBUG_PRINT("[ %sDEBUG%s ]: [%sTEE_UI%s] %sBEFORE save_tee_to_history terminal=[%s%p%s] ai=[%s%p%s]%s\n",
		lt_pl, nml, cy, nml, gr,
                red, (void*)trd->terminal_output, gr,
		red, (void*)ai_text, gr, nml);

        save_tee_to_history(trd->terminal_output, ai_text,
                            trd->history_role ? trd->history_role : "terminal");

        DEBUG_PRINT("[ %sDEBUG%s ]: [%sTEE_UI%s] %sAFTER save_tee_to_history ai=[%s%p%s]%s\n",
		lt_pl, nml, cy, nml, gr, 
		red, (void*)ai_text, gr, nml);

        DEBUG_PRINT("[ %sDEBUG%s ]: [%sTEE_UI%s] %sFREE ai_text=[%s%p%s]%s\n", 
		lt_pl, nml, cy, nml, gr, 
		red, (void*)ai_text, gr, nml);

        g_free(ai_text);
    } else {
        write_to_ai_pane(trd->app, "System: ", "Tee Analysis failed to return text.", "cmd_tag", "cmd_tag");
    }

    // --- CRITICAL: Reset processing flag so next timer tick can trigger ---
    update_status_label(trd->app, "Ready");
    g_atomic_int_set(&trd->app->sys.is_processing, 0);

    // Final memory cleanup
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sTEE_UI%s] %sFREE response_text=[%s%p%s]%s\n",
	lt_pl, nml, cy, nml, gr, 
	red, (void*)trd->response_text, gr, nml);

    if (trd->response_text) g_free(trd->response_text);
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sTEE_UI%s] %sFREE terminal_output=[%s%p%s]%s\n",
	lt_pl, nml, cy, nml, gr,
	red,  (void*)trd->terminal_output, gr, nml);

    if (trd->terminal_output) g_free(trd->terminal_output);
    if (trd->history_role) g_free(trd->history_role);
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sTEE_UI%s] %sFREE trd=[%s%p%s]%s\n", 
	lt_pl, nml, cy, nml, gr,
	red, (void*)trd, gr, nml);

    g_free(trd);


    return FALSE;
}

void tee_handle_input(AppContext *app, const char *text) {
    if (!text || !app->aiterm_runtime.tee_accumulator) return;

    const char *lt_pl G_GNUC_UNUSED = global_app->ansi.lt_purple;
    const char *cy G_GNUC_UNUSED = global_app->ansi.cyan;
    const char *yl G_GNUC_UNUSED = global_app->ansi.yellow;
    const char *gr G_GNUC_UNUSED = global_app->ansi.green;
    const char *red G_GNUC_UNUSED = global_app->ansi.red;
    const char *nml G_GNUC_UNUSED = global_app->ansi.normal;

    char *clean_text = strip_blank_lines(text);
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sTEE_HANDLE_INPUT%s] %sLocked buffer mutex%s\n",
	lt_pl, nml, cy, nml, gr, nml);
    g_mutex_lock(&app->access.buffer_mutex);
    g_string_append(app->aiterm_runtime.tee_accumulator, clean_text);
    g_mutex_unlock(&app->access.buffer_mutex);
    g_free(clean_text);
    DEBUG_PRINT("[%s DEBUG%s ]: [%sTEE_HANDLE_INPUT%s] %sUnlocked buffer mutex%s\n",
	lt_pl, nml, cy, nml, gr, nml);


}

void tee_handle_output(AppContext *app, const char *text_in) {
    if (!text_in || !app->aiterm_runtime.tee_accumulator) return;
    if (text_in[0] == '\n' && text_in[1] == '\0') return;
    char *blank_clean = strip_blank_lines(text_in);
    char *text = noise_filter_apply(app, blank_clean);
    g_free(blank_clean);
    if (!text) return;

    const char *lt_pl G_GNUC_UNUSED = app->ansi.lt_purple;
    const char *cy G_GNUC_UNUSED = app->ansi.cyan;
    const char *yl G_GNUC_UNUSED = app->ansi.yellow;
    const char *gr G_GNUC_UNUSED = app->ansi.green;
    const char *red G_GNUC_UNUSED = app->ansi.red;
    const char *nml G_GNUC_UNUSED = app->ansi.normal;

    DEBUG_PRINT("[ %sDEBUG%s ]: [%sTee Handler%s] %s%s%s\n", 
	lt_pl, nml, cy, nml, gr, text, nml);

    g_mutex_lock(&app->access.buffer_mutex);
    DEBUG_PRINT("[ %sEBUG%s ]: [%sTEE_HANDLE_OUTPUT%s] %sLocked buffer mutex%s\n",
	lt_pl, nml, cy, nml, gr, nml);

    // Delta Upgrade: If AI is already busy, ignore heavy stream chatter
    // to protect context integrity and memory.
    if (g_atomic_int_get(&app->sys.is_processing) && app->aiterm_runtime.tee_accumulator->len > 51200) {
        g_mutex_unlock(&app->access.buffer_mutex);
        g_free(text);
	DEBUG_PRINT("[ %sDEBUG%s ]: [%sTEE_HANDLE_OUTPUT%s] %sUnlocked buffer mutex%s\n",
	    lt_pl, nml, cy, nml, gr, nml);
        return;
    }
    char *clean_text = strip_blank_lines(text);
    g_string_append(app->aiterm_runtime.tee_accumulator, clean_text);

    // Hard limit safety: 64KB max buffer per flush
    if (app->aiterm_runtime.tee_accumulator->len > 65536) {
        char *first_newline = strchr(app->aiterm_runtime.tee_accumulator->str, '\n');
        if (first_newline) {
            size_t offset = first_newline - app->aiterm_runtime.tee_accumulator->str + 1;
            g_string_erase(app->aiterm_runtime.tee_accumulator, 0, offset);
        } else {
            g_string_erase(app->aiterm_runtime.tee_accumulator, 0, 8192);
        }
    }

    g_mutex_unlock(&app->access.buffer_mutex);
    g_free(clean_text);
    g_free(text);
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sTEE_HANDLE_OUTPUT%s] %sUnlocked buffer mutex%s\n",
	lt_pl, nml, cy, nml, gr, nml);

}

