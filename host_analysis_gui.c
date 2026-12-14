// part of the aiterm project
// host_analysis_gui.c - additive host telemetry collection
// aiterm The terminal emulator with an AI Pane
// AITerm Delta-2: read-only Host Analysis Manager.
// Shares the existing .session-dialog CSS class with other managers.
// GTK access is confined to the main thread; collector data is snapshotted.
// By: Peter Talbott
// Assisted by: OpenAI
// October 2026

#include <gtk/gtk.h>
#include <string.h>
#include <time.h>
#include "host_analysis_gui.h"
#include "host_analysis.h"
#include "host_analyzer.h"
#include "host_policy.h"
#include "host_linux_remote.h"
#include "host_ssh.h"
#include "host_db.h"
#include "host_report.h"
#include "host_trends_gui.h"
#include "host_health.h"
#include "config.h"
#include "utils.h"

enum { HOST_COL_NAME, HOST_COL_SOURCES, HOST_COL_STATE, HOST_COL_ROLE, HOST_COL_EXPECTED, HOST_COL_INDEX, HOST_COL_COUNT };

static gchar *source_list(guint flags)
{
    GString *s = g_string_new(NULL);
    const struct { guint flag; const char *name; } items[] = {
        { HOST_COLLECTOR_LOCAL, "Local" },
        { HOST_COLLECTOR_SYSTEMD, "Systemd" },
        { HOST_COLLECTOR_SNMP, "SNMP" },
        { HOST_COLLECTOR_SSH, "SSH" },
        { HOST_COLLECTOR_DATABASE, "Database" }
    };

    for (guint i = 0; i < G_N_ELEMENTS(items); ++i) {
        if (!(flags & items[i].flag)) continue;
        if (s->len) g_string_append(s, ", ");
        g_string_append(s, items[i].name);
    }

    if (!s->len) g_string_append(s, "None");
    return g_string_free(s, FALSE);
}

static const char *state_name(HostState state)
{
    switch (state) {
        case HOST_ONLINE: return "Online";
        case HOST_OFFLINE: return "Offline";
        case HOST_WARNING: return "Warning";
        case HOST_CRITICAL: return "Critical";
        default: return "Unknown";
    }
}

static void host_manager_show_details(HostManager *m, guint index)
{
    HostDetails host;
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(m->details));
    if (!host_analysis_get_host(m->app, index, &host)) {
        gtk_text_buffer_set_text(buffer, "Host record is no longer available. Refresh the list.", -1);
        return;
    }
    gchar *basic = host_analysis_format_host(&host);
    GString *s = g_string_new(basic ? basic : "");
    g_free(basic);
    gchar *policy=host_policy_describe(m->app,host.hostname);
    g_string_append_c(s,'\n');g_string_append(s,policy);g_free(policy);
    g_string_append_printf(s, "State: %s\n", state_name(host.state));
    if (host.source_flags & HOST_COLLECTOR_SYSTEMD) {
        g_string_append_printf(s, "\nSystemd: %d failed service(s)\n", host.failed_services);
        for (guint i = 0; i < host.systemd_failed_stored && i < HOST_SYSTEMD_MAX_FAILED; ++i) {
            char level[16];host_service_get(m->app,host.hostname,host.systemd_failed_units[i],level);
            g_string_append_printf(s, "  %s [severity=%s]\n", host.systemd_failed_units[i],level);
        }
        if (host.systemd_error[0])
            g_string_append_printf(s, "Systemd error: %s\n", host.systemd_error);
    }
    /* Copy matching observations while holding only the Host Analysis mutex. */
    HostAnalysisContext *ctx = &m->app->host_analysis;
    pthread_mutex_lock(&ctx->mutex);
    guint count = 0;
    for (guint i = 0; i < ctx->snmp_observation_count; ++i) {
        const HostSnmpObservation *o = &ctx->snmp_observations[i];
        if (o->host_index != index) continue;
        if (!count) g_string_append(s, "\nSNMP observations:\n");
        g_string_append_printf(s, "  %s [%s] = %s\n", o->label, o->oid, o->value);
        ++count;
    }
    pthread_mutex_unlock(&ctx->mutex);
    gtk_text_buffer_set_text(buffer, s->str, -1);
    g_string_free(s, TRUE);
}

static void on_host_selected(GtkTreeSelection *selection, gpointer user_data)
{
    HostManager *m = user_data;
    GtkTreeModel *model;
    GtkTreeIter iter;
    if (!gtk_tree_selection_get_selected(selection, &model, &iter)) return;
    guint index = 0;
    gtk_tree_model_get(model, &iter, HOST_COL_INDEX, &index, -1);
    host_manager_show_details(m, index);
}

static void host_manager_reload(HostManager *m)
{
    GtkTreeSelection *selection = NULL;
    gchar *selected_hostname = NULL;
    GtkWidget *tree = g_object_get_data(G_OBJECT(m->window), "host-tree");
    if (tree) {
        selection = gtk_tree_view_get_selection(GTK_TREE_VIEW(tree));
        GtkTreeModel *model;
        GtkTreeIter iter;
        if (gtk_tree_selection_get_selected(selection, &model, &iter))
            gtk_tree_model_get(model, &iter, HOST_COL_NAME, &selected_hostname, -1);
    }
    gtk_list_store_clear(m->store);
    guint n = 0;
    if (m->app->host_analysis.initialized) {
        pthread_mutex_lock(&m->app->host_analysis.mutex);
        n = (guint)CLAMP(m->app->host_analysis.count, 0, MAX_HOSTS);
        pthread_mutex_unlock(&m->app->host_analysis.mutex);
    }
    GtkWidget *search = g_object_get_data(G_OBJECT(m->window), "host-search");
    GtkWidget *source_filter = g_object_get_data(G_OBJECT(m->window), "host-source-filter");
    const gchar *query = search ? gtk_entry_get_text(GTK_ENTRY(search)) : "";
    gchar *pattern = *query ? g_strdup_printf("*%s*", query) : NULL;
    const guint masks[] = {0, HOST_COLLECTOR_LOCAL, HOST_COLLECTOR_SNMP, HOST_COLLECTOR_SSH, HOST_COLLECTOR_SYSTEMD, HOST_COLLECTOR_DATABASE};
    gint active = source_filter ? gtk_combo_box_get_active(GTK_COMBO_BOX(source_filter)) : 0;
    guint mask = active >= 0 && active < (gint)G_N_ELEMENTS(masks) ? masks[active] : 0;
    guint visible = 0;
    GtkTreeIter selected_iter;
    gboolean found_selected = FALSE;
    for (guint i = 0; i < n; ++i) {
        HostDetails host;
        if (!host_analysis_get_host(m->app, i, &host)) continue;
        if (!host_analysis_matches(&host, pattern, mask)) continue;
        ++visible;
        gchar *sources = source_list(host.source_flags);
        GtkTreeIter iter;
        HostPolicy policy;host_policy_get(m->app,host.hostname,&policy);
        gtk_list_store_append(m->store, &iter);
        gtk_list_store_set(m->store, &iter,
                           HOST_COL_NAME, host.hostname,
                           HOST_COL_SOURCES, sources,
                           HOST_COL_STATE, state_name(host.state),
                           HOST_COL_ROLE, policy.role, HOST_COL_EXPECTED, policy.expectation,
                           HOST_COL_INDEX, i, -1);
        if (selected_hostname && g_strcmp0(selected_hostname, host.hostname) == 0) {
            selected_iter = iter;
            found_selected = TRUE;
        }
        g_free(sources);
    }
    g_free(pattern);
    gchar *status = g_strdup_printf("%u of %u host(s)  |  Snapshot from Host Analysis", visible, n);
    gtk_label_set_text(GTK_LABEL(m->summary), status);
    g_free(status);
    if (selection && found_selected) gtk_tree_selection_select_iter(selection, &selected_iter);
    else if (selection && visible) {
        GtkTreeIter first;
        if (gtk_tree_model_get_iter_first(GTK_TREE_MODEL(m->store), &first))
            gtk_tree_selection_select_iter(selection, &first);
    } else {
        GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(m->details));
        gtk_text_buffer_set_text(buffer, "No matching hosts. Adjust filters or refresh collection.", -1);
    }
    g_free(selected_hostname);
}

static void on_filter_changed(GtkWidget *widget, gpointer user_data)
{
    (void)widget;
    host_manager_reload(user_data);
}

/* All GUI actions use the same collector/scheduler APIs as /hosts. */
static gchar *host_manager_selected_name(HostManager *m)
{
    GtkWidget *tree = g_object_get_data(G_OBJECT(m->window), "host-tree");
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(tree));
    GtkTreeModel *model;
    GtkTreeIter iter;
    gchar *hostname = NULL;
    if (gtk_tree_selection_get_selected(sel, &model, &iter))
        gtk_tree_model_get(model, &iter, HOST_COL_NAME, &hostname, -1);
    return hostname;
}

static void host_manager_message(HostManager *m, const gchar *message)
{
    GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(m->window),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_MESSAGE_INFO, GTK_BUTTONS_CLOSE, "%s", message ? message : "");
    gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
}

static void on_correlations(GtkButton *button,gpointer data)
{
    (void)button;HostManager *m=data;
    GtkWidget *search=g_object_get_data(G_OBJECT(m->window),"host-search");
    const gchar *query=search?gtk_entry_get_text(GTK_ENTRY(search)):"";
    gchar *pattern=*query?g_strdup_printf("*%s*",query):NULL;
    gchar *result=host_analyzer_correlations(m->app,pattern);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(m->details)),result,-1);
    g_free(result);g_free(pattern);
}

/* Event acknowledgement is a local operator action, not an AI command. */
static void on_report_events(GtkButton *button,gpointer data)
{
    (void)button;HostManager *m=data;
    GtkWidget *dialog=gtk_dialog_new_with_buttons("Host Events",GTK_WINDOW(m->window),
        GTK_DIALOG_MODAL|GTK_DIALOG_DESTROY_WITH_PARENT,"Close",GTK_RESPONSE_CLOSE,
        "Refresh",GTK_RESPONSE_APPLY,"Acknowledge ID",GTK_RESPONSE_ACCEPT,NULL);
    gtk_style_context_add_class(gtk_widget_get_style_context(dialog),"session-dialog");
    gtk_window_set_default_size(GTK_WINDOW(dialog),840,460);
    GtkWidget *box=gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    GtkWidget *pending=gtk_check_button_new_with_label("Pending automatic reports only");
    GtkWidget *scroll=gtk_scrolled_window_new(NULL,NULL),*view=gtk_text_view_new();
    GtkWidget *entry=gtk_entry_new(),*notice=gtk_label_new("Acknowledging an event does not resolve the fault or erase history.");
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry),"Event ID (number after #)");
    gtk_text_view_set_editable(GTK_TEXT_VIEW(view),FALSE);gtk_text_view_set_monospace(GTK_TEXT_VIEW(view),TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(view),GTK_WRAP_WORD_CHAR);
    gtk_container_add(GTK_CONTAINER(scroll),view);
    gtk_box_pack_start(GTK_BOX(box),pending,FALSE,FALSE,4);
    gtk_box_pack_start(GTK_BOX(box),scroll,TRUE,TRUE,4);
    gtk_box_pack_start(GTK_BOX(box),entry,FALSE,FALSE,4);
    gtk_box_pack_start(GTK_BOX(box),notice,FALSE,FALSE,4);
    gtk_widget_show_all(dialog);
    for(;;){
        gchar *events=host_analyzer_events_filtered(m->app,"*",gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(pending)));
        gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(view)),events,-1);g_free(events);
        gint response=gtk_dialog_run(GTK_DIALOG(dialog));
        if(response==GTK_RESPONSE_ACCEPT){
            gboolean ok=host_analyzer_ack_text(m->app,gtk_entry_get_text(GTK_ENTRY(entry)));
            gtk_label_set_text(GTK_LABEL(notice),ok?"Acknowledged locally; checkpoint queued. See Report Status for durability.":"Invalid or unavailable event ID.");
            if(ok)gtk_entry_set_text(GTK_ENTRY(entry),"");
        }else if(response!=GTK_RESPONSE_APPLY)break;
    }
    gtk_widget_destroy(dialog);
}

static void on_policy_edit(GtkButton *button,gpointer data)
{
    (void)button;HostManager *m=data;
    gchar *name=host_manager_selected_name(m);
    if(!name) {host_manager_message(m,"Select a host first.");return;}
    HostPolicy policy;host_policy_get(m->app,name,&policy);
    GtkWidget *dialog=gtk_dialog_new_with_buttons("Host Policy",GTK_WINDOW(m->window),
        GTK_DIALOG_MODAL|GTK_DIALOG_DESTROY_WITH_PARENT,"Cancel",GTK_RESPONSE_CANCEL,
        "Reset",GTK_RESPONSE_REJECT,"Save",GTK_RESPONSE_ACCEPT,NULL);
    gtk_style_context_add_class(gtk_widget_get_style_context(dialog),"session-dialog");
    GtkWidget *content=gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    gtk_style_context_add_class(gtk_widget_get_style_context(content),"session-dialog");
    GtkWidget *grid=gtk_grid_new();gtk_grid_set_row_spacing(GTK_GRID(grid),8);gtk_grid_set_column_spacing(GTK_GRID(grid),12);
    gtk_container_set_border_width(GTK_CONTAINER(grid),12);gtk_container_add(GTK_CONTAINER(content),grid);
    gtk_grid_attach(GTK_GRID(grid),gtk_label_new(name),0,0,2,1);
    GtkWidget *role=gtk_combo_box_text_new(),*expectation=gtk_combo_box_text_new();
    for(guint i=0;host_policy_roles[i];i++) {gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(role),host_policy_roles[i]);if(!strcmp(policy.role,host_policy_roles[i]))gtk_combo_box_set_active(GTK_COMBO_BOX(role),i);}
    for(guint i=0;host_policy_expectations[i];i++) {gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(expectation),host_policy_expectations[i]);if(!strcmp(policy.expectation,host_policy_expectations[i]))gtk_combo_box_set_active(GTK_COMBO_BOX(expectation),i);}
    gtk_grid_attach(GTK_GRID(grid),gtk_label_new("Role"),0,1,1,1);gtk_grid_attach(GTK_GRID(grid),role,1,1,1,1);
    gtk_grid_attach(GTK_GRID(grid),gtk_label_new("Expected availability"),0,2,1,1);gtk_grid_attach(GTK_GRID(grid),expectation,1,2,1,1);
    GtkWidget *note=gtk_label_new("Metadata only: collection and event recording continue. Missing telemetry does not prove an outage.");
    gtk_label_set_line_wrap(GTK_LABEL(note),TRUE);gtk_label_set_max_width_chars(GTK_LABEL(note),52);gtk_grid_attach(GTK_GRID(grid),note,0,3,2,1);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog),GTK_RESPONSE_CANCEL);gtk_widget_show_all(dialog);
    gint response=gtk_dialog_run(GTK_DIALOG(dialog));GError *error=NULL;gboolean changed=FALSE;
    if(response==GTK_RESPONSE_ACCEPT) {
        gchar *r=gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(role)),*e=gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(expectation));
        if(r && e) changed=host_policy_set(m->app,name,r,e,&error);
        g_free(r);g_free(e);
    } else if(response==GTK_RESPONSE_REJECT) changed=host_policy_remove(m->app,name,&error);
    gtk_widget_destroy(dialog);
    if(error) {host_manager_message(m,error->message);g_clear_error(&error);}
    if(changed)host_manager_reload(m);
    g_free(name);
}

/* Use the same dialog theme and store as the Host Policy editor. */
static GtkWidget *policy_editor(HostManager *m,const char *title,GtkWidget **grid)
{
    GtkWidget *dialog=gtk_dialog_new_with_buttons(title,GTK_WINDOW(m->window),
        GTK_DIALOG_MODAL|GTK_DIALOG_DESTROY_WITH_PARENT,"Cancel",GTK_RESPONSE_CANCEL,
        "Remove",GTK_RESPONSE_REJECT,"Save",GTK_RESPONSE_ACCEPT,NULL);
    gtk_style_context_add_class(gtk_widget_get_style_context(dialog),"session-dialog");
    GtkWidget *content=gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    gtk_style_context_add_class(gtk_widget_get_style_context(content),"session-dialog");
    *grid=gtk_grid_new();gtk_grid_set_row_spacing(GTK_GRID(*grid),8);gtk_grid_set_column_spacing(GTK_GRID(*grid),12);
    gtk_container_set_border_width(GTK_CONTAINER(*grid),12);gtk_container_add(GTK_CONTAINER(content),*grid);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog),GTK_RESPONSE_CANCEL);
    return dialog;
}
static void policy_editor_row(GtkWidget *grid,const char *label,GtkWidget *widget,int row)
{
    GtkWidget *l=gtk_label_new(label);gtk_widget_set_halign(l,GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid),l,0,row,1,1);gtk_widget_set_hexpand(widget,TRUE);
    gtk_grid_attach(GTK_GRID(grid),widget,1,row,1,1);
}
static void policy_editor_note(GtkWidget *grid,const char *note,int row)
{
    GtkWidget *label=gtk_label_new(note);gtk_label_set_line_wrap(GTK_LABEL(label),TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(label),60);gtk_label_set_xalign(GTK_LABEL(label),0);
    gtk_grid_attach(GTK_GRID(grid),label,0,row,2,1);
}
static void on_service_edit(GtkButton *button,gpointer data)
{
    (void)button;HostManager *m=data;gchar *host=host_manager_selected_name(m);
    if(!host){host_manager_message(m,"Select a host first.");return;}
    GtkWidget *grid,*dialog=policy_editor(m,"Service Criticality",&grid);
    policy_editor_note(grid,host,0);
    GtkWidget *unit=gtk_entry_new(),*level=gtk_combo_box_text_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(unit),"example.service");gtk_entry_set_max_length(GTK_ENTRY(unit),255);
    for(guint i=0;host_service_levels[i];i++)gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(level),host_service_levels[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(level),2);
    policy_editor_row(grid,"Exact unit",unit,1);policy_editor_row(grid,"Criticality",level,2);
    gchar *rules=host_service_list(m->app,host);policy_editor_note(grid,rules,3);g_free(rules);
    policy_editor_note(grid,"Normal, high and critical trigger event reports. Low and ignored remain in history. Remote unit state is not collected in this release. Remove resets the entered unit to normal.",4);
    gtk_widget_show_all(dialog);gint response=gtk_dialog_run(GTK_DIALOG(dialog));GError *error=NULL;gboolean changed=FALSE;
    if(response==GTK_RESPONSE_ACCEPT || response==GTK_RESPONSE_REJECT) {
        gchar *severity=gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(level));
        changed=host_service_set(m->app,host,gtk_entry_get_text(GTK_ENTRY(unit)),response==GTK_RESPONSE_REJECT?NULL:severity,&error);g_free(severity);
    }
    gtk_widget_destroy(dialog);if(error){host_manager_message(m,error->message);g_clear_error(&error);}if(changed)host_manager_reload(m);g_free(host);
}
static void on_maintenance_edit(GtkButton *button,gpointer data)
{
    (void)button;HostManager *m=data;gchar *host=host_manager_selected_name(m);
    if(!host){host_manager_message(m,"Select a host first.");return;}
    GtkWidget *grid,*dialog=policy_editor(m,"Host Maintenance",&grid);
    policy_editor_note(grid,host,0);
    gchar *summary=host_maintenance_list(m->app,host);policy_editor_note(grid,summary,1);g_free(summary);
    GtkWidget *start=gtk_entry_new(),*end=gtk_entry_new(),*duration=gtk_spin_button_new_with_range(1,43200,1),*reason=gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(start),"YYYY-MM-DDTHH:MM:SSZ (optional)");
    gtk_entry_set_placeholder_text(GTK_ENTRY(end),"YYYY-MM-DDTHH:MM:SSZ (optional)");
    gtk_entry_set_max_length(GTK_ENTRY(start),20);gtk_entry_set_max_length(GTK_ENTRY(end),20);gtk_entry_set_max_length(GTK_ENTRY(reason),255);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(duration),60);
    policy_editor_row(grid,"Start UTC",start,2);policy_editor_row(grid,"End UTC",end,3);
    policy_editor_row(grid,"Minutes if starting now",duration,4);policy_editor_row(grid,"Reason",reason,5);
    policy_editor_note(grid,"Leave both UTC fields empty to start now. Otherwise fill both. Save replaces the existing window; Remove clears it. Collection and history continue during maintenance.",6);
    gtk_widget_show_all(dialog);gint response=gtk_dialog_run(GTK_DIALOG(dialog));GError *error=NULL;gboolean changed=FALSE;
    if(response==GTK_RESPONSE_ACCEPT) {
        const char *a=gtk_entry_get_text(GTK_ENTRY(start)),*b=gtk_entry_get_text(GTK_ENTRY(end));gint64 from,to;
        if(!*a && !*b){from=time(NULL);to=from+(gint64)gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(duration))*60;}
        else if(!host_maintenance_parse_utc(a,&from)||!host_maintenance_parse_utc(b,&to)){from=to=0;}
        changed=host_maintenance_set(m->app,host,from,to,gtk_entry_get_text(GTK_ENTRY(reason)),&error);
    } else if(response==GTK_RESPONSE_REJECT)changed=host_maintenance_clear(m->app,host,&error);
    gtk_widget_destroy(dialog);if(error){host_manager_message(m,error->message);g_clear_error(&error);}if(changed)host_manager_reload(m);g_free(host);
}

static void on_ssh_test_complete(AppContext *app, const HostSSHResult *result, gpointer data)
{
    (void)app;
    /* Do not retain the manager pointer: the window may close before SSH finishes. */
    gchar *host = data;

    const char *lt_pl G_GNUC_UNUSED = global_app->ansi.lt_purple;
    const char *cy G_GNUC_UNUSED = global_app->ansi.cyan;
    const char *yl G_GNUC_UNUSED = global_app->ansi.yellow;
    const char *gr G_GNUC_UNUSED = global_app->ansi.green;
    const char *red G_GNUC_UNUSED = global_app->ansi.red;
    const char *nml G_GNUC_UNUSED = global_app->ansi.normal;

    char SUCCESS_VAL[64];
    char FAILURE_VAL[64];

    snprintf(SUCCESS_VAL, sizeof(SUCCESS_VAL), "%sSUCCESS%s", gr, nml);
    snprintf(FAILURE_VAL, sizeof(FAILURE_VAL), "%sFAILURE%s", red, nml);

    DEBUG_PRINT("[ %sDEBUG%s ]: [%sSSH%s] %sHost Analysis SSH test %s%s%s : %s %s(exit=%s%d%s) %s.\n",
	lt_pl, nml, cy, nml, yl,
        red, host, yl,
        result->success ? SUCCESS_VAL : FAILURE_VAL, yl,
        red, result->exit_status, yl, nml);

    g_free(host);



}

static void on_ssh_test(GtkButton *button, gpointer data)
{
    (void)button;
    HostManager *m = data;
    gchar *host = host_manager_selected_name(m);
    if (!host) { host_manager_message(m, "Select a host first."); return; }
    HostSSHProfile profile = {0};
    if (strlen(host) >= sizeof(profile.hostname) || host[0] == '-' ||
        strpbrk(host, "\\/;|&$`\'\"<>!(){}[] \t\r\n")) {
        host_manager_message(m, "Invalid SSH hostname.");
        g_free(host);
        return;
    }
    g_strlcpy(profile.hostname, host, sizeof(profile.hostname));
    profile.auth_method = HOST_SSH_CONFIG;
    profile.enabled = TRUE;
    GError *error = NULL;
    gchar *callback_host = g_strdup(host);
    if (!host_ssh_execute_async(m->app, &profile, "uname -s", host_ssh_adaptive_timeout(m->app, host, TRUE),
                                on_ssh_test_complete, callback_host, &error)) {
        g_free(callback_host);
        host_manager_message(m, error ? error->message : "SSH test could not start.");
        g_clear_error(&error);
    } else host_manager_message(m, "SSH test started. Result will appear in the debug log.");
    g_free(host);
}

static void on_collect(GtkButton *button, gpointer data)
{
    (void)button;
    HostManager *m = data;
    gchar *host = host_manager_selected_name(m);
    if (!host) { host_manager_message(m, "Select a host first."); return; }
    GError *error = NULL;
    if (!host_linux_remote_collect(m->app, host, &error)) {
        host_manager_message(m, error ? error->message : "Collection could not start.");
        g_clear_error(&error);
    } else host_manager_message(m, "Remote collection started. Refresh the display after completion.");
    g_free(host);
}

static void on_schedule_add(GtkButton *button, gpointer data)
{
    (void)button;
    HostManager *m = data;
    gchar *host = host_manager_selected_name(m);
    if (!host) { host_manager_message(m, "Select a host first."); return; }
    gboolean ok = host_analysis_schedule_add(m->app, host);
    host_manager_message(m, ok ? "Host enrolled for periodic SSH collection." : "Could not enroll host.");
    g_free(host);
}

static void on_schedule_remove(GtkButton *button, gpointer data)
{
    (void)button;
    HostManager *m = data;
    gchar *host = host_manager_selected_name(m);
    if (!host) { host_manager_message(m, "Select a host first."); return; }
    gboolean ok = host_analysis_schedule_remove(m->app, host);
    host_manager_message(m, ok ? "Host removed from SSH schedule." : "Host was not scheduled.");
    g_free(host);
}

static void on_schedule_list(GtkButton *button, gpointer data)
{
    (void)button;
    HostManager *m = data;
    gchar *report = host_analysis_schedule_list(m->app);
    host_manager_message(m, report);
    g_free(report);
}

static void on_status(GtkButton *button, gpointer data)
{
    (void)button;
    HostManager *m = data;
    gchar *report = host_analysis_format_status(m->app);
    host_manager_message(m, report);
    g_free(report);
}

static void on_collect_local(GtkButton *button, gpointer data)
{
    (void)button;
    HostManager *m = data;
    host_analysis_refresh_all(m->app);
    host_manager_reload(m);
}

static void on_reload(GtkButton *button, gpointer data)
{
    (void)button;
    host_manager_reload(data);
}

static void on_history_result(AppContext *app, const char *report, gpointer user_data)
{
    (void)app;
    GtkWidget *dialog = gtk_message_dialog_new(NULL, GTK_DIALOG_MODAL,
        GTK_MESSAGE_INFO, GTK_BUTTONS_CLOSE, "%s", report ? report : "No history returned.");
    gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
}

static void on_history(GtkButton *button, gpointer data)
{
    (void)button;
    HostManager *m = data;
    gchar *host = host_manager_selected_name(m);
    if (!host) { host_manager_message(m, "Select a host first."); return; }
    host_db_query_history(m->app, host, 24, 30, on_history_result, NULL);
    g_free(host);
}

static void on_db_status(GtkButton *button, gpointer data)
{
    (void)button;
    HostManager *m = data;
    gchar *report = host_db_format_status(m->app);
    host_manager_message(m, report);
    g_free(report);
}

static void on_db_cleanup(GtkButton *button, gpointer data)
{
    (void)button;
    HostManager *m = data;
    host_db_queue_cleanup(m->app);
    host_manager_message(m, "History cleanup queued on the Host DB worker.");
}

static void on_report_status(GtkButton *button, gpointer data)
{
    (void)button; HostManager *m=data;
    gchar *s=host_report_status(m->app); host_manager_message(m,s); g_free(s);
}
static void on_report_analyze(GtkButton *button, gpointer data)
{
    HostManager *m=data;
    gboolean selected=GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button),"selected-only"));
    gchar *name=selected?host_manager_selected_name(m):NULL;
    if(selected && !name) { host_manager_message(m,"Select a host first."); return; }
    gboolean ok=host_report_request(m->app,name);
    g_free(name);
    host_manager_message(m,ok?"Analysis queued. Results appear in the AI pane.":"Analysis unavailable or already queued.");
}
static void on_report_settings(GtkButton *button, gpointer data)
{
    (void)button; HostManager *m=data; AppContext *app=m->app;
    HostReportContext *r=&app->host_report;
    GtkWidget *d=gtk_dialog_new_with_buttons("AI Reporting Settings",GTK_WINDOW(m->window),GTK_DIALOG_MODAL|GTK_DIALOG_DESTROY_WITH_PARENT,"Cancel",GTK_RESPONSE_CANCEL,"Apply",GTK_RESPONSE_APPLY,"Apply and Save",GTK_RESPONSE_OK,NULL);
    gtk_style_context_add_class(gtk_widget_get_style_context(d),"session-dialog");
    GtkWidget *box=gtk_dialog_get_content_area(GTK_DIALOG(d));
    gtk_container_set_border_width(GTK_CONTAINER(box),12);
    GtkWidget *p=gtk_check_button_new_with_label("Enable periodic AI reports");
    GtkWidget *e=gtk_check_button_new_with_label("Enable significant-event AI reports");
    GtkWidget *n=gtk_spin_button_new_with_range(1,1440,1);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(p),r->periodic_enabled);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(e),r->event_enabled);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(n),r->interval_minutes);
    gtk_box_pack_start(GTK_BOX(box),p,FALSE,FALSE,4);
    gtk_box_pack_start(GTK_BOX(box),e,FALSE,FALSE,4);
    gtk_box_pack_start(GTK_BOX(box),gtk_label_new("Periodic interval (minutes)"),FALSE,FALSE,4);
    gtk_box_pack_start(GTK_BOX(box),n,FALSE,FALSE,4);
    gtk_box_pack_start(GTK_BOX(box),gtk_label_new("Automatic reports send telemetry to the selected AI provider.\nManual reports remain available when automatic reporting is off."),FALSE,FALSE,4);
    gtk_widget_show_all(d);
    gint response=gtk_dialog_run(GTK_DIALOG(d));
    if(response==GTK_RESPONSE_APPLY || response==GTK_RESPONSE_OK) {
        host_report_configure(app,gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(p)),gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(e)),gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(n)));
        if(response==GTK_RESPONSE_OK) save_config(app);
    }
    gtk_widget_destroy(d);
}

static void on_show_trends(GtkWidget *widget, gpointer data)
{
    (void)widget;
    HostManager *m=data;
    gchar *name=host_manager_selected_name(m);
    host_trends_manager_show_host(m->app,name?name:"*");
    g_free(name);
}

static void on_destroy(GtkWidget *widget, gpointer data)
{
    (void)widget;
    HostManager *m = data;
    m->app->manager.host_analysis = NULL;
    g_free(m);
}

void host_analysis_manager_show(AppContext *app)
{
    if (!app || !app->gui.window) return;
    HostManager *existing = app->manager.host_analysis;
    if (existing) {
        gtk_window_present(GTK_WINDOW(existing->window));
        return;
    }
    HostManager *m = g_new0(HostManager, 1);
    m->app = app;
    m->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(m->window), "Host Analysis Manager");
    gtk_window_set_default_size(GTK_WINDOW(m->window), 1000, 640);
    gtk_window_set_transient_for(GTK_WINDOW(m->window), GTK_WINDOW(app->gui.window));
    gtk_style_context_add_class(gtk_widget_get_style_context(m->window), "session-dialog");
    app->manager.host_analysis = m;
    g_signal_connect(m->window, "destroy", G_CALLBACK(on_destroy), m);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(root), 10);
    gtk_style_context_add_class(gtk_widget_get_style_context(root), "session-dialog");
    gtk_container_add(GTK_CONTAINER(m->window), root);
    m->summary = gtk_label_new("Host Analysis");
    gtk_widget_set_halign(m->summary, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(root), m->summary, FALSE, FALSE, 0);

    GtkWidget *filters = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *search = gtk_search_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(search), "Filter hostname");
    GtkWidget *source_filter = gtk_combo_box_text_new();
    const char *choices[] = {"All sources", "Local", "SNMP", "SSH", "Systemd", "Database"};
    for (guint i = 0; i < G_N_ELEMENTS(choices); ++i)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(source_filter), choices[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(source_filter), 0);
    g_object_set_data(G_OBJECT(m->window), "host-search", search);
    g_object_set_data(G_OBJECT(m->window), "host-source-filter", source_filter);
    gtk_box_pack_start(GTK_BOX(filters), search, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(filters), source_filter, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), filters, FALSE, FALSE, 0);

    GtkWidget *paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_box_pack_start(GTK_BOX(root), paned, TRUE, TRUE, 0);
    m->store = gtk_list_store_new(HOST_COL_COUNT, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_UINT);
    GtkWidget *tree = gtk_tree_view_new_with_model(GTK_TREE_MODEL(m->store));
    g_object_unref(m->store);
    g_object_set_data(G_OBJECT(m->window), "host-tree", tree);
    const struct { const char *title; gint column; } columns[] = {
        { "Hostname", HOST_COL_NAME }, { "Sources", HOST_COL_SOURCES }, { "State", HOST_COL_STATE }, { "Role", HOST_COL_ROLE }, { "Expected", HOST_COL_EXPECTED }
    };
    for (guint i = 0; i < G_N_ELEMENTS(columns); ++i) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        GtkTreeViewColumn *column = gtk_tree_view_column_new_with_attributes(
            columns[i].title, r, "text", columns[i].column, NULL);
        gtk_tree_view_column_set_sort_column_id(column, columns[i].column);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tree), column);
    }
    GtkTreeSelection *selection = gtk_tree_view_get_selection(GTK_TREE_VIEW(tree));
    gtk_tree_selection_set_mode(selection, GTK_SELECTION_SINGLE);
    g_signal_connect(selection, "changed", G_CALLBACK(on_host_selected), m);
    GtkWidget *left = gtk_scrolled_window_new(NULL, NULL);
    gtk_style_context_add_class(gtk_widget_get_style_context(left), "session-dialog");
    gtk_container_add(GTK_CONTAINER(left), tree);
    gtk_paned_pack1(GTK_PANED(paned), left, TRUE, FALSE);

    m->details = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(m->details), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(m->details), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(m->details), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(m->details), GTK_WRAP_WORD_CHAR);
    GtkWidget *right = gtk_scrolled_window_new(NULL, NULL);
    gtk_style_context_add_class(gtk_widget_get_style_context(right), "session-dialog");
    gtk_container_add(GTK_CONTAINER(right), m->details);
    gtk_paned_pack2(GTK_PANED(paned), right, TRUE, FALSE);
    gtk_paned_set_position(GTK_PANED(paned), 540);
    g_signal_connect(search, "search-changed", G_CALLBACK(on_filter_changed), m);
    g_signal_connect(source_filter, "changed", G_CALLBACK(on_filter_changed), m);

    GtkWidget *actions = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(actions), 6);
    gtk_grid_set_column_spacing(GTK_GRID(actions), 8);
    gtk_box_pack_start(GTK_BOX(root), actions, FALSE, FALSE, 0);
    const struct { const char *label; GCallback callback; } operations[] = {
        { "Status", G_CALLBACK(on_status) },
        { "Refresh Local", G_CALLBACK(on_collect_local) },
        { "SSH Test", G_CALLBACK(on_ssh_test) },
        { "Collect SSH", G_CALLBACK(on_collect) },
        { "Schedule +", G_CALLBACK(on_schedule_add) },
        { "Schedule -", G_CALLBACK(on_schedule_remove) },
        { "Schedules", G_CALLBACK(on_schedule_list) }
    };
    for (guint i = 0; i < G_N_ELEMENTS(operations); ++i) {
        GtkWidget *action = gtk_button_new_with_label(operations[i].label);
        gtk_widget_set_hexpand(action, TRUE);
        gtk_grid_attach(GTK_GRID(actions), action, i % 6, i / 6, 1, 1);
        g_signal_connect(action, "clicked", operations[i].callback, m);
    }
    GtkWidget *history = gtk_button_new_with_label("History 24h");
    gtk_grid_attach(GTK_GRID(actions), history, 2, 1, 1, 1);
    g_signal_connect(history, "clicked", G_CALLBACK(on_history), m);
    GtkWidget *db_status = gtk_button_new_with_label("DB Status");
    gtk_grid_attach(GTK_GRID(actions), db_status, 3, 1, 1, 1);
    g_signal_connect(db_status, "clicked", G_CALLBACK(on_db_status), m);
    GtkWidget *db_cleanup = gtk_button_new_with_label("DB Cleanup");
    gtk_grid_attach(GTK_GRID(actions), db_cleanup, 4, 1, 1, 1);
    g_signal_connect(db_cleanup, "clicked", G_CALLBACK(on_db_cleanup), m);
    GtkWidget *reload = gtk_button_new_with_label("Refresh Display");
    gtk_grid_attach(GTK_GRID(actions), reload, 1, 1, 1, 1);
    g_signal_connect(reload, "clicked", G_CALLBACK(on_reload), m);
    GtkWidget *close = gtk_button_new_with_label("Close");
    gtk_grid_attach(GTK_GRID(actions), close, 5, 1, 1, 1);
    g_signal_connect_swapped(close, "clicked", G_CALLBACK(gtk_widget_destroy), m->window);
    GtkWidget *reports=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);
    gtk_box_pack_start(GTK_BOX(root),reports,FALSE,FALSE,0);
    const struct { const char *label; GCallback cb; } report_actions[]={
        {"Report Settings",G_CALLBACK(on_report_settings)}, {"Report Status",G_CALLBACK(on_report_status)},
        {"Analyze Selected",G_CALLBACK(on_report_analyze)}, {"Analyze All",G_CALLBACK(on_report_analyze)},
        {"Trends",G_CALLBACK(on_show_trends)}, {"Host Policy",G_CALLBACK(on_policy_edit)}
    };
    for(guint i=0;i<G_N_ELEMENTS(report_actions);i++) {
        GtkWidget *b=gtk_button_new_with_label(report_actions[i].label);
        if(i==2) g_object_set_data(G_OBJECT(b),"selected-only",GINT_TO_POINTER(1));
        g_signal_connect(b,"clicked",report_actions[i].cb,m);
        gtk_box_pack_start(GTK_BOX(reports),b,TRUE,TRUE,0);
    }
    GtkWidget *policy_actions=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);
    gtk_box_pack_start(GTK_BOX(root),policy_actions,FALSE,FALSE,0);
    GtkWidget *services=gtk_button_new_with_label("Service Criticality"),*maintenance=gtk_button_new_with_label("Maintenance");
    g_signal_connect(services,"clicked",G_CALLBACK(on_service_edit),m);
    g_signal_connect(maintenance,"clicked",G_CALLBACK(on_maintenance_edit),m);
    gtk_box_pack_start(GTK_BOX(policy_actions),services,TRUE,TRUE,0);gtk_box_pack_start(GTK_BOX(policy_actions),maintenance,TRUE,TRUE,0);
    GtkWidget *correlations=gtk_button_new_with_label("Correlations");
    gtk_widget_set_tooltip_text(correlations,"Show cross-host event candidates in the details pane (hostname search scope; peers may be outside filter)");
    g_signal_connect(correlations,"clicked",G_CALLBACK(on_correlations),m);
    gtk_box_pack_start(GTK_BOX(policy_actions),correlations,TRUE,TRUE,0);
    GtkWidget *events=gtk_button_new_with_label("Host Events");
    g_signal_connect(events,"clicked",G_CALLBACK(on_report_events),m);
    gtk_box_pack_start(GTK_BOX(policy_actions),events,TRUE,TRUE,0);
    GtkWidget *health=gtk_button_new_with_label("Health Dashboard");
    g_signal_connect_swapped(health,"clicked",G_CALLBACK(host_health_manager_show),app);
    gtk_box_pack_start(GTK_BOX(policy_actions),health,TRUE,TRUE,0);
    gtk_widget_show_all(m->window);
    host_manager_reload(m);
}
