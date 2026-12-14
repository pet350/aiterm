#include "host_analyzer.h"
#include "file_upload.h"
// Part of aiterm project
// commands.c
// Local command handler / Registry / Wrappers
// By: Peter Talbott
// Assisted by: Gemini and OpenAI
// June 2026 - October 2026

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <gtk/gtk.h>
#include <unistd.h>

#include "commands.h"
#include "ratelimit.h"
#include "gui.h"
#include "utils.h"
#include "update.h"
#include "help.h"
#include "gemini.h"
#include "gemini_cache.h"
#include "session_manager.h"
#include "session_manager_gui.h"
#include "history_manager_gui.h"
#include "policy_manager_gui.h"
#include "noise_filter_manager_gui.h"
#include "crypto.h"
#include "noisefilter.h"
#include "status.h"
#include "config.h"
#include "menu.h"
#include "snmp_manager.h"
#include "snmp_forward.h"
#include "snmp_manager_gui.h"
#include "ai_provider.h"
#include "provider_manager_gui.h"
#include "autoexec.h"
#include "terminal.h"
#include "provider_keys.h"
#include "host_analysis.h"
#include "host_policy.h"
#include "host_report.h"
#include "host_ssh.h"
#include "host_linux_remote.h"
#include "host_db.h"
#include "host_trends_gui.h"
#include "host_health.h"

extern const char* HIGHLIGHT_STRING;
extern const char* GENERAL_DIRECTIVES;

void cmd_close_provider_manager_wrapper(AppContext *app, const char *args) {
    if (app->manager.provider != NULL) {
        write_to_ai_pane(app, "System: ", "Closing AI Provider Manager window", "ai_tag", "cmd_tag");
        close_provider_manager(app);
    } else {
        write_to_ai_pane(app, "System: ", "AI Provider Manager window is not open", "ai_tag", "cmd_tag");
    }
}

/* Terminal-tab command wrappers. User-facing tab numbers are 1-based. */
void cmd_open_tab_wrapper(AppContext *app, const char *args) {
    (void)args;
    if (!app || !app->gui.notebook) {
        if (app) write_to_ai_pane(app, "System: ", "Cannot open tab: terminal notebook is unavailable.\n", "ai_tag", "cmd_tag");
        return;
    }

    gint before = gtk_notebook_get_n_pages(GTK_NOTEBOOK(app->gui.notebook));
    add_terminal_tab(app);
    gint after = gtk_notebook_get_n_pages(GTK_NOTEBOOK(app->gui.notebook));
    if (after > before) {
        write_to_ai_pane(app, "System: ", "Opened a new terminal tab.\n", "ai_tag", "cmd_tag");
    } else {
        write_to_ai_pane(app, "System: ", "Could not open a new terminal tab; the tab limit may have been reached.\n", "ai_tag", "cmd_tag");
    }
}

void cmd_close_tab_wrapper(AppContext *app, const char *args) {
    (void)args;
    if (!app || !app->gui.notebook) {
        if (app) write_to_ai_pane(app, "System: ", "Cannot close tab: terminal notebook is unavailable.\n", "ai_tag", "cmd_tag");
        return;
    }

    gint page_num = gtk_notebook_get_current_page(GTK_NOTEBOOK(app->gui.notebook));
    gint page_count = gtk_notebook_get_n_pages(GTK_NOTEBOOK(app->gui.notebook));
    if (page_num < 0 || page_count == 0) {
        write_to_ai_pane(app, "System: ", "There is no active terminal tab to close.\n", "ai_tag", "cmd_tag");
        return;
    }

    /* Reuse the existing close callback so the TabSettings array stays aligned. */
    GtkWidget *close_button = (page_num < MAX_TABS) ? app->tabs[page_num].close_btn : NULL;
    if (close_button && GTK_IS_BUTTON(close_button)) {
        on_tab_close_clicked(GTK_BUTTON(close_button), app);
        write_to_ai_pane(app, "System: ", "Closed the active terminal tab.\n", "ai_tag", "cmd_tag");
    } else {
        write_to_ai_pane(app, "System: ", "Cannot close the active tab safely: its close-button state is unavailable.\n", "ai_tag", "cmd_tag");
    }
}

void cmd_change_tab_wrapper(AppContext *app, const char *args) {
    if (!app || !app->gui.notebook) {
        if (app) write_to_ai_pane(app, "System: ", "Cannot change tab: terminal notebook is unavailable.\n", "ai_tag", "cmd_tag");
        return;
    }

    while (args && g_ascii_isspace(*args)) args++;
    if (!args || !*args) {
        write_to_ai_pane(app, "System: ", "Usage: change tab <number> (tab numbers start at 1).\n", "ai_tag", "cmd_tag");
        return;
    }

    char *end = NULL;
    long requested_tab = strtol(args, &end, 10);
    while (end && g_ascii_isspace(*end)) end++;
    gint page_count = gtk_notebook_get_n_pages(GTK_NOTEBOOK(app->gui.notebook));
    if (end == args || (end && *end != '\0') || requested_tab < 1 || requested_tab > page_count) {
        char *message = g_strdup_printf("Invalid tab number. Choose a tab from 1 to %d.\n", page_count);
        write_to_ai_pane(app, "System: ", message, "ai_tag", "cmd_tag");
        g_free(message);
        return;
    }

    gint page_num = (gint)requested_tab - 1;
    gtk_notebook_set_current_page(GTK_NOTEBOOK(app->gui.notebook), page_num);
    if (page_num < MAX_TABS && app->tabs[page_num].vte && GTK_IS_WIDGET(app->tabs[page_num].vte)) {
        gtk_widget_grab_focus(app->tabs[page_num].vte);
    }

    char *message = g_strdup_printf("Switched to terminal tab %ld.\n", requested_tab);
    write_to_ai_pane(app, "System: ", message, "ai_tag", "cmd_tag");
    g_free(message);
}

// Parse command line options and handle early-exit CLI queries
void parse_command_line_options(AppContext *app, int argc, char *argv[]) {
    char *env_key = getenv("AITERM_MASTER_KEY");

    if (env_key) {
        app->security.master_key = strdup(env_key);
    }

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--debug") == 0) {
            print_version(app);
            app->sys.debug_mode = TRUE;
            app->sys.debug_mode_override = TRUE;
        } else if (strcmp(argv[i], "--version") == 0) {
            print_version(app);
            exit(0);
        } else if (strcmp(argv[i], "--color") == 0) {
	    app->sys.debug_color = TRUE;
        } else if (strcmp(argv[i], "--bw") == 0) {
	    app->sys.debug_color = FALSE;
	    app->sys.force_bw = TRUE;
        } else if (strcmp(argv[i], "--list-models") == 0) {
            load_config(app);
            print_version(app);
            if (!app->security.master_key) {
                printf("Error: no master key found!\n");
                exit(1);
            }
            char *models = gemini_list_models(app);
            printf("Gemini Model List:\n%s\n", models);
            if (app->security.master_key) {
                // Overwrite memory with zeros before freeing
                size_t len = strlen(app->security.master_key);
                memset(app->security.master_key, 0, len);
                free(app->security.master_key);
            }
            gemini_directive_invalidate(app);
            free_provider_config(&app->provider_config);
            g_free(app);
            exit(0);
        } else if (strcmp(argv[i], "--provider") == 0) {
            load_config(app);
            init_provider_config(app);
            print_version(app);
            char info[1024];
            snprintf(info, sizeof(info),
                     "Provider: %s\nModel: %s\nProtocol: %s\nBase URL: %s\nEndpoint: %s",
                     app->provider_config.provider ? app->provider_config.provider : "(none)",
                     app->provider_config.model ? app->provider_config.model : "(none)",
                     app->provider_config.kind == PROVIDER_KIND_GEMINI_GENERATE ?
                         "Gemini generateContent" : "OpenAI Chat Completions compatible",
                     app->provider_config.base_url ? app->provider_config.base_url : "(none)",
                     app->provider_config.endpoint ? app->provider_config.endpoint : "(none)");
            printf("%s\n", info);
            free_provider_config(&app->provider_config);
            exit(0);
        } else if (strcmp(argv[i], "--directives") == 0) {
            load_config(app);
            print_version(app);
            printf("\n%s\n", GENERAL_DIRECTIVES);
            exit(0);
        } else if (strcmp(argv[i], "--highlights") == 0) {
            load_config(app);
            print_version(app);
            printf("\n%s\n", HIGHLIGHT_STRING);
            exit(0);
        } else if (strcmp(argv[i], "--features") == 0) {
            printf("%s\n", get_features_text());
            exit(0);
        } else if (strcmp(argv[i], "--help") == 0) {
            print_version(app);
            printf("%s\n%s\n", get_cmd_help(), HIGHLIGHT_STRING);
            exit(0);
        // Added decrypt functionality 0.9.6-omega
        } else if (strcmp(argv[i], "--decrypt-pw") == 0) {
                if (!app->security.master_key) {
                fprintf(stderr, "Error: You must provide a master key (via --master or AITERM_MASTER_KEY) before encrypting.\n");
                exit(1);
            }
            print_version(app);
            load_config(app);

            const char *lt_pl G_GNUC_UNUSED = global_app->ansi.lt_purple;
            const char *cy G_GNUC_UNUSED = global_app->ansi.cyan;
            const char *yl G_GNUC_UNUSED = global_app->ansi.yellow;
            const char *gr G_GNUC_UNUSED = global_app->ansi.green;
            const char *red G_GNUC_UNUSED = global_app->ansi.red;
            const char *nml G_GNUC_UNUSED = global_app->ansi.normal;

	    app->sys.debug_mode = TRUE;            
            DEBUG_PRINT("[ %sDEBUG%s ]: [%sDecrypted%s] %sOPENAI_KEY:\t%s%s%s\n",
		lt_pl, nml, cy, nml, gr,
		red, app->security.openai_key ? app->security.openai_key : "", nml);

            DEBUG_PRINT("[ %sDEBUG%s ]: [%sDecrypted%s] %sGEMINI_KEY:\t%s%s%s\n",
                lt_pl, nml, cy, nml, gr,
 		red, app->security.gemini_key ? app->security.gemini_key : "", nml);

            DEBUG_PRINT("[ %sDEBUG%s ]: [%sDecrypted%s] %sGROQ_KEY:\t%s%s%s\n",
                lt_pl, nml, cy, nml, gr,
		red,  app->security.groq_key ? app->security.groq_key : "", nml);

            DEBUG_PRINT("[ %sDEBUG%s ]: [%sDecrypted%s] %sOPENROUTER_KEY:\t%s%s%s\n",
                lt_pl, nml, cy, nml, gr,
		red,  app->security.openrouter_key ? app->security.openrouter_key : "", nml);

            DEBUG_PRINT("[ %sDEBUG%s ]: [%sDecrypted%s] %sMISTRAL_KEY:\t%s%s%s\n",
                lt_pl, nml, cy, nml, gr,
		red,  app->security.mistral_key ? app->security.mistral_key : "", nml);

            DEBUG_PRINT("[ %sDEBUG%s ]: [%sDecrypted%s] %sCLAUDE_KEY:\t%s%s%s\n",
                lt_pl, nml, cy, nml, gr,
		red,  app->security.claude_key ? app->security.claude_key : "", nml);

            DEBUG_PRINT("[ %sDEBUG%s ]: [%sDecrypted%s] %sOLLAMA_KEY:\t%s%s%s\n",
                lt_pl, nml, cy, nml, gr,
		red,  app->security.ollama_key ? app->security.ollama_key : "", nml);

            DEBUG_PRINT("[ %sDEBUG%s ]: [%sDecrypted%s] %sCUSTOM_KEY:\t%s%s%s\n",
                lt_pl, nml, cy, nml, gr,
		red, app->security.custom_key ? app->security.custom_key : "", nml);

            DEBUG_PRINT("[ %sDEBUG%s ]: [%sDecrypted%s] %sDB Password:\t%s%s%s\n",
                lt_pl, nml, cy, nml, gr,
		red, app->database.db_pass, nml);


            exit(0);
        } else if (strncmp(argv[i], "--master=", 9) == 0) {
            app->security.master_key = strdup(argv[i] + 9);
        } else if (strncmp(argv[i], "--crypt-pw=", 11) == 0) {
            if (!app->security.master_key) {
                fprintf(stderr, "Error: You must provide a master key (via --master or AITERM_MASTER_KEY) before encrypting.\n");
        	exit(1);
    	    }
            char *plaintext = argv[i] + 11;
            char *encrypted = crypt_to_hex(plaintext, app->security.master_key);
            print_version(app);
	    app->sys.debug_mode = TRUE;

            const char *lt_pl G_GNUC_UNUSED = global_app->ansi.lt_purple;
            const char *cy G_GNUC_UNUSED = global_app->ansi.cyan;
            const char *yl G_GNUC_UNUSED = global_app->ansi.yellow;
            const char *gr G_GNUC_UNUSED = global_app->ansi.green;
            const char *red G_GNUC_UNUSED = global_app->ansi.red;
            const char *nml G_GNUC_UNUSED = global_app->ansi.normal;

            if (encrypted) {
        	DEBUG_PRINT("[ %sDEEBUG%s ]: [%sCrypt%s] %sEncrypted string: %s%s%s\n", 
			lt_pl, nml, cy, nml, gr, yl, encrypted, nml);
        	free(encrypted);
            } else {
        	DEBUG_PRINT("[ %sDEBUG%s ]: [%sCrypt%s] %sError%s:%s Encryption failed.%s\n",
			lt_pl, nml, cy, nml, red, nml, yl, nml);
            }


            exit(0);
       }
    }
    if (!app->security.master_key) {
	char *pwd = getpass("Enter Master Encryption Key: ");
	if (pwd) app->security.master_key = strdup(pwd);
    }
}

void cmd_hosts_dump(AppContext *app, const char *args)
{
    if (!app) return;
    gchar *filter = g_strdup(args ? args : "");
    g_strstrip(filter);
    guint sources = 0;
    const char *pattern = filter;
    if (g_str_has_prefix(filter, "source:")) {
        gchar *space = strpbrk(filter, " \t");
        if (space) { *space++ = 0; pattern = g_strstrip(space); }
        else pattern = NULL;
        const char *source = filter + 7;
        if (!g_ascii_strcasecmp(source, "local")) sources = HOST_COLLECTOR_LOCAL;
        else if (!g_ascii_strcasecmp(source, "snmp")) sources = HOST_COLLECTOR_SNMP;
        else if (!g_ascii_strcasecmp(source, "ssh")) sources = HOST_COLLECTOR_SSH;
        else if (!g_ascii_strcasecmp(source, "systemd")) sources = HOST_COLLECTOR_SYSTEMD;
        else if (!g_ascii_strcasecmp(source, "database")) sources = HOST_COLLECTOR_DATABASE;
        else {
            write_to_ai_pane(app, "System: ", "Usage: /hosts dump [source:local|snmp|ssh|systemd|database] [hostname/glob]\n", "ai_tag", "cmd_tag");
            g_free(filter);
            return;
        }
    }
    gchar *report = host_analysis_format_filtered(app, pattern, sources);
    g_free(filter);
    write_to_ai_pane(app, "Hosts: ", report, "system_tag", "body_tag");
    g_free(report);
}

void cmd_hosts_status(AppContext *app, const char *args)
{
    if (!app) return;
    while (args && g_ascii_isspace(*args)) ++args;
    if (args && *args) {
        write_to_ai_pane(app, "System: ", "Usage: /hosts status\n", "ai_tag", "cmd_tag");
        return;
    }
    gchar *report = host_analysis_format_status(app);
    write_to_ai_pane(app, "Hosts: ", report, "system_tag", "body_tag");
    g_free(report);
}

static void cmd_hosts_toggle(AppContext *app, const char *args)
{
    gchar *arg = g_strdup(args ? args : "");
    g_strstrip(arg);
    gboolean enabled = app->idle.suspended ? app->idle.saved_host_analysis : host_analysis_is_enabled(app);
    if (!g_ascii_strcasecmp(arg, "on")) enabled = TRUE;
    else if (!g_ascii_strcasecmp(arg, "off")) enabled = FALSE;
    else if (!g_ascii_strcasecmp(arg, "toggle")) enabled = !enabled;
    else { write_to_ai_pane(app, "Hosts: ", "Usage: /hosts on|off|toggle|status\n", "system_tag", "body_tag"); g_free(arg); return; }
    if (app->idle.suspended) app->idle.saved_host_analysis = enabled;
    else host_analysis_set_enabled(app, enabled);
    sync_toggle_ui_elements(app);
    write_to_ai_pane(app, "Hosts: ", enabled ? "Host Analysis enabled (when active).\n" : "Host Analysis disabled.\n", "system_tag", "body_tag");
    g_free(arg);
}

void cmd_hosts_refresh(AppContext *app, const char *args)
{
    if (!app) return;
    while (args && g_ascii_isspace(*args)) ++args;
    if (args && *args) {
        write_to_ai_pane(app, "System: ", "Usage: /hosts refresh\n", "ai_tag", "cmd_tag");
        return;
    }
    if (!app->host_analysis.initialized) {
        write_to_ai_pane(app, "Hosts: ", "Host Analysis is not initialized.\n", "system_tag", "body_tag");
        return;
    }
    if (!host_analysis_is_enabled(app)) {
        write_to_ai_pane(app, "Hosts: ", "Host Analysis is disabled.\n", "system_tag", "body_tag");
        return;
    }
    /* Reuse the existing collection/import path; never request SNMP polling. */
    host_analysis_refresh_all(app);
    write_to_ai_pane(app, "Hosts: ",
                     "Host Analysis refreshed from local metrics and existing SNMP samples.\n",
                     "system_tag", "body_tag");
}

static void cmd_hosts_ssh_collect(AppContext *app, const char *args)
{
    gchar *hostname = g_strdup(args ? args : "");
    g_strstrip(hostname);
    GError *error = NULL;
    if (!host_linux_remote_collect(app, hostname, &error)) {
        write_to_ai_pane(app, "Hosts: ", error ? error->message :
            "Usage: /hosts ssh collect <hostname>", "system_tag", "body_tag");
        g_clear_error(&error);
    } else {
        write_to_ai_pane(app, "Hosts: ", "Remote Linux collection started asynchronously.\n", "system_tag", "body_tag");
    }
    g_free(hostname);
}

/* Transport-only smoke test. No host registry modifications. */
static void ssh_test_finished(AppContext *app, const HostSSHResult *result, gpointer unused)
{
    (void)unused;
    gchar *report = g_strdup_printf("SSH test: %s (exit=%d%s)\n%s%s%s%s\n",
        result->success ? "SUCCESS" : "FAILED", result->exit_status,
        result->timed_out ? ", timeout" : "",
        result->stdout_text ? result->stdout_text : "",
        result->stderr_text ? result->stderr_text : "",
        result->error_message ? "Error: " : "",
        result->error_message ? result->error_message : "");
    write_to_ai_pane(app, "Hosts: ", report, "system_tag", "body_tag");
    g_free(report);
}

static void cmd_hosts_ssh_test(AppContext *app, const char *args)
{
    gchar **words = g_strsplit_set(args ? args : "", " \t\r\n", -1);
    const gchar *hostname = NULL;
    guint count = 0;
    for (guint i = 0; words[i]; ++i) {
        if (!words[i][0]) continue;
        hostname = words[i];
        ++count;
    }
    if (count != 1 || !hostname || hostname[0] == '-' ||
        strpbrk(hostname, "\\/;|&$`'\"<>!(){}[]") != NULL) {
        write_to_ai_pane(app, "Hosts: ", "Usage: /hosts ssh test <hostname>\n",
                         "system_tag", "body_tag");
        g_strfreev(words);
        return;
    }
    HostSSHProfile profile = {0};
    g_strlcpy(profile.hostname, hostname, sizeof(profile.hostname));
    profile.auth_method = HOST_SSH_CONFIG;
    profile.enabled = TRUE;
    GError *error = NULL;
    if (!host_ssh_execute_async(app, &profile, "uname -s", host_ssh_adaptive_timeout(app, hostname, TRUE),
                                ssh_test_finished, NULL, &error)) {
        write_to_ai_pane(app, "Hosts: ", error ? error->message : "SSH launch failed",
                         "system_tag", "body_tag");
        g_clear_error(&error);
    } else {
        write_to_ai_pane(app, "Hosts: ", "SSH test started asynchronously.\n",
                         "system_tag", "body_tag");
    }
    g_strfreev(words);
}

static void cmd_hosts_ssh_schedule(AppContext *app, const char *args)
{
    gchar **parts = g_strsplit_set(args ? args : "", " \t\r\n", -1);
    const char *words[3] = {0};
    guint n = 0;
    for (guint i = 0; parts[i]; i++)
        if (*parts[i]) { if (n < 3) words[n] = parts[i]; n++; }
    if (n == 1 && g_ascii_strcasecmp(words[0], "list") == 0) {
        gchar *report = host_analysis_schedule_list(app);
        write_to_ai_pane(app, "Hosts: ", report, "system_tag", "body_tag");
        g_free(report);
    } else if (n == 2 && g_ascii_strcasecmp(words[0], "add") == 0) {
        gboolean ok = host_analysis_schedule_add(app, words[1]);
        write_to_ai_pane(app, "Hosts: ", ok ? "SSH host added to schedule.\n" : "Invalid SSH hostname.\n", "system_tag", "body_tag");
    } else if (n == 2 && g_ascii_strcasecmp(words[0], "remove") == 0) {
        gboolean ok = host_analysis_schedule_remove(app, words[1]);
        write_to_ai_pane(app, "Hosts: ", ok ? "SSH host removed from schedule.\n" : "SSH host not scheduled.\n", "system_tag", "body_tag");
    } else
        write_to_ai_pane(app, "Hosts: ", "Usage: /hosts ssh schedule add|remove <hostname> OR /hosts ssh schedule list\n", "system_tag", "body_tag");
    g_strfreev(parts);
}

static void cmd_hosts_db(AppContext *app, const char *args)
{
    gchar *command = g_strdup(args ? args : "");
    g_strstrip(command);
    if (g_ascii_strcasecmp(command, "status") == 0) {
        gchar *report = host_db_format_status(app);
        write_to_ai_pane(app, "Host DB: ", report, "system_tag", "body_tag");
        g_free(report);
    } else if (g_ascii_strcasecmp(command, "cleanup") == 0) {
        host_db_queue_cleanup(app);
        write_to_ai_pane(app, "Host DB: ", "History cleanup queued.\n", "system_tag", "body_tag");
    } else {
        write_to_ai_pane(app, "Host DB: ", "Usage: /hosts db status|cleanup\n", "system_tag", "body_tag");
    }
    g_free(command);
}

static void history_to_ai(AppContext *app, const char *report, gpointer data)
{
    (void)data;
    write_to_ai_pane(app, "Host history: ", report, "system_tag", "body_tag");
}

static void cmd_hosts_history(AppContext *app, const char *args)
{
    gchar **words = g_strsplit_set(args ? args : "", " \t\r\n", -1);
    const char *tokens[3] = {0};
    guint count = 0;
    for (guint i = 0; words[i]; ++i)
        if (*words[i]) { if (count < 3) tokens[count] = words[i]; count++; }
    if (count < 1 || count > 2 || !tokens[0] ||
        strlen(tokens[0]) >= sizeof(((HostDetails *)0)->hostname) ||
        tokens[0][0] == '-' || strpbrk(tokens[0], "\\/;|&$`'\"<>!(){}[]") ||
        (count == 2 && (!g_ascii_isdigit(tokens[1][0]) ||
         strspn(tokens[1], "0123456789") != strlen(tokens[1])))) {
        write_to_ai_pane(app, "Hosts: ", "Usage: /hosts history <hostname> [hours]\n", "system_tag", "body_tag");
    } else {
        guint hours = count == 2 ? (guint)g_ascii_strtoull(tokens[1], NULL, 10) : 24;
        host_db_query_history(app, tokens[0], hours, 50, history_to_ai, NULL);
        write_to_ai_pane(app, "Hosts: ", "History query queued.\n", "system_tag", "body_tag");
    }
    g_strfreev(words);
}

static void cmd_hosts_dashboard(AppContext *app,const char *args)
{
    (void)args;host_health_manager_show(app);
}
static void cmd_hosts_health(AppContext *app,const char *args)
{
    gchar *pattern=g_strdup(args?args:"");g_strstrip(pattern);
    gchar *text=host_health_format(app,pattern);
    write_to_ai_pane(app,"Infrastructure health: ",text,"system_tag","body_tag");
    g_free(text);g_free(pattern);
}

static void cmd_hosts_charts(AppContext *app,const char *args)
{
    gchar *pattern=g_strdup(args?args:"");
    g_strstrip(pattern);
    if (strlen(pattern)>=sizeof(((HostDetails *)0)->hostname) || strpbrk(pattern," \t\r\n"))
        write_to_ai_pane(app,"Host charts: ","Usage: /hosts charts [hostname/glob]\n","system_tag","body_tag");
    else host_trends_manager_show_host(app,*pattern?pattern:NULL);
    g_free(pattern);
}

static void cmd_hosts_trends(AppContext *app,const char *args)
{
    gchar **words=g_strsplit_set(args?args:""," \t\r\n",-1);
    const char *tokens[3]={0}; guint n=0;
    gboolean snmp=FALSE, first=TRUE;
    for (guint i=0;words[i] && n<3;i++) if (*words[i]) {
        if (first && !g_ascii_strcasecmp(words[i],"snmp")) snmp=TRUE;
        else tokens[n++]=words[i];
        first=FALSE;
    }
    guint hours=24;
    gboolean valid=n<3;
    if (n==2) {
        const char *windows[]={"1h","6h","24h","7d","30d"};
        const guint durations[]={1,6,24,168,720};
        valid=FALSE;
        for (guint i=0;i<G_N_ELEMENTS(windows);i++) if (!strcmp(tokens[1],windows[i])) { hours=durations[i]; valid=TRUE; break; }
    }
    if (!valid || (n && strlen(tokens[0])>=sizeof(((HostDetails *)0)->hostname)))
        write_to_ai_pane(app,"Host trends: ","Usage: /hosts trends [snmp] [hostname/glob] [1h|6h|24h|7d|30d]\n","system_tag","body_tag");
    else {
        if (snmp) host_db_query_snmp_trends(app,n?tokens[0]:"*",hours,history_to_ai,NULL);
        else host_db_query_trends(app,n?tokens[0]:"*",hours,history_to_ai,NULL);
        write_to_ai_pane(app,"Host trends: ","Historical query queued.\n","system_tag","body_tag");
    }
    g_strfreev(words);
}

static void cmd_hosts_policy(AppContext *app,const char *args)
{
    gchar **words=NULL; gint n=0; GError *error=NULL; gchar *message=NULL;
    gchar *arg=g_strdup(args?args:"");g_strstrip(arg);
    if(!*arg || !strcmp(arg,"list")) message=host_policy_list(app);
    else if(g_shell_parse_argv(arg,&n,&words,&error)) {
        if(n==2 && !strcmp(words[0],"show")) message=host_policy_describe(app,words[1]);
        else if(n==4 && !strcmp(words[0],"set")) {
            if(host_policy_set(app,words[1],words[2],words[3],&error)) message=g_strdup("Host policy saved.\n");
        } else if(n==2 && !strcmp(words[0],"remove")) {
            if(host_policy_remove(app,words[1],&error)) message=g_strdup("Host policy removed; defaults restored.\n");
        }
    }
    if(!message) message=error?g_strdup_printf("Host policy: %s\n",error->message):g_strdup("Usage: /hosts policy list | show HOST | set HOST ROLE EXPECTATION | remove HOST\nRoles: unspecified, server, workstation, router, switch, firewall, hypervisor, storage, domain-controller, access-point, printer, other\nExpectations: unspecified, always, intermittent, unmanaged\n");
    write_to_ai_pane(app,"Hosts: ",message,"system_tag","body_tag");
    g_clear_error(&error);g_strfreev(words);g_free(arg);g_free(message);
}

static void cmd_hosts_service(AppContext *app,const char *args)
{
    gchar *arg=g_strdup(args?args:"");g_strstrip(arg);
    gchar **words=NULL,*message=NULL;gint n=0;GError *error=NULL;
    if(!*arg || !strcmp(arg,"list"))message=host_service_list(app,NULL);
    else if(g_shell_parse_argv(arg,&n,&words,&error)) {
        if(n==2 && !strcmp(words[0],"list"))message=host_service_list(app,words[1]);
        else if(n==4 && !strcmp(words[0],"set")) {
            if(host_service_set(app,words[1],words[2],words[3],&error))message=g_strdup("Service policy saved.\n");
        } else if(n==3 && !strcmp(words[0],"remove")) {
            if(host_service_set(app,words[1],words[2],NULL,&error))message=g_strdup("Service policy removed; normal default restored.\n");
        }
    }
    if(!message)message=error?g_strdup_printf("Service policy: %s\n",error->message):g_strdup("Usage: /hosts service list [HOST] | set HOST UNIT critical|high|normal|low|ignored | remove HOST UNIT\n");
    write_to_ai_pane(app,"Hosts: ",message,"system_tag","body_tag");g_free(message);g_free(arg);g_strfreev(words);g_clear_error(&error);
}
static void cmd_hosts_maintenance(AppContext *app,const char *args)
{
    gchar *arg=g_strdup(args?args:"");g_strstrip(arg);
    gchar **words=NULL,*message=NULL;gint n=0;GError *error=NULL;
    if(!*arg || !strcmp(arg,"list"))message=host_maintenance_list(app,NULL);
    else if(g_shell_parse_argv(arg,&n,&words,&error)) {
        if(n==2 && (!strcmp(words[0],"show")||!strcmp(words[0],"list")))message=host_maintenance_list(app,words[1]);
        else if(n==2 && !strcmp(words[0],"clear")) {
            if(host_maintenance_clear(app,words[1],&error))message=g_strdup("Maintenance cleared.\n");
        } else if((n==3||n==4) && !strcmp(words[0],"start")) {
            gchar *end=NULL;guint64 minutes=g_ascii_strtoull(words[2],&end,10);gint64 now=time(NULL);
            if(g_ascii_isdigit(words[2][0]) && end!=words[2] && !*end && minutes>=1 && minutes<=43200 &&
                host_maintenance_set(app,words[1],now,now+(gint64)minutes*60,n==4?words[3]:"",&error))message=g_strdup("Maintenance window saved.\n");
        } else if((n==4||n==5) && !strcmp(words[0],"schedule")) {
            gint64 start,end;
            if(host_maintenance_parse_utc(words[2],&start)&&host_maintenance_parse_utc(words[3],&end)&&
                host_maintenance_set(app,words[1],start,end,n==5?words[4]:"",&error))message=g_strdup("Maintenance window saved.\n");
        }
    }
    if(!message)message=error?g_strdup_printf("Maintenance: %s\n",error->message):g_strdup("Usage: /hosts maintenance list | show HOST | start HOST MINUTES [quoted reason] | schedule HOST START_UTC END_UTC [quoted reason] | clear HOST\nMinutes: 1..43200; UTC format: YYYY-MM-DDTHH:MM:SSZ\n");
    write_to_ai_pane(app,"Hosts: ",message,"system_tag","body_tag");g_free(message);g_free(arg);g_strfreev(words);g_clear_error(&error);
}

static void cmd_hosts_analyzer(AppContext *app, const char *args)
{
    gchar *a=g_strdup(args?args:""); g_strstrip(a); gchar *r;
    if (!*a || !strcmp(a,"status")) r=host_analyzer_status(app);
    else if (!strcmp(a,"start")) r=g_strdup(host_analyzer_start(app)?"Analyzer started.\n":"Analyzer start failed.\n");
    else if (!strcmp(a,"stop")) { host_analyzer_stop(app); r=g_strdup("Analyzer stopped.\n"); }
    else if (!strcmp(a,"run")) r=g_strdup(host_analyzer_run(app)?"Analysis queued.\n":"Analyzer is stopped or Host Analysis is disabled.\n");
    else r=g_strdup("Usage: /hosts analyzer status|start|stop|run\n");
    write_to_ai_pane(app,"Hosts: ",r,"system_tag","body_tag"); g_free(r); g_free(a);
}
static void cmd_hosts_events(AppContext *app, const char *args)
{
    gchar *a=g_strdup(args?args:""); g_strstrip(a); gchar *r;
    if (!strcmp(a,"clear")) { host_analyzer_clear(app); r=g_strdup("Buffered events cleared; database history retained. Checkpoint queued.\n"); }
    else if(g_str_has_prefix(a,"ack ")) r=g_strdup(host_analyzer_ack_text(app,a+4)?"Event acknowledged locally; checkpoint queued. Does not resolve the underlying fault. See /hosts report status.":"Invalid or unavailable event ID. Use /hosts events to list IDs.");
    else if(!strcmp(a,"pending") || g_str_has_prefix(a,"pending ")) r=host_analyzer_events_filtered(app,a[7]?a+8:"*",TRUE);
    else r=host_analyzer_events(app,a);
    write_to_ai_pane(app,"Hosts: ",r,"system_tag","body_tag"); g_free(r); g_free(a);
}

static void cmd_hosts_correlate(AppContext *app,const char *args)
{
    gchar *pattern=g_strdup(args?args:"");g_strstrip(pattern);
    gchar *result=host_analyzer_correlations(app,pattern);
    write_to_ai_pane(app,"Host Correlation: ",result,"system_tag","body_tag");
    g_free(result);g_free(pattern);
}

static void cmd_hosts_analyze(AppContext *app,const char *args)
{
    gchar *pattern=g_strdup(args?args:""); g_strstrip(pattern);
    gboolean ok=host_report_request(app,pattern);
    write_to_ai_pane(app,"Host Report: ",ok?"Analysis queued.":"Reporting disabled, unavailable, or a manual request is already queued.","system_tag","body_tag");
    g_free(pattern);
}
static void cmd_hosts_report(AppContext *app,const char *args)
{
    gchar *arg=g_strdup(args?args:""); g_strstrip(arg);
    if(!*arg || !g_ascii_strcasecmp(arg,"status")) {
        gchar *status=host_report_status(app); write_to_ai_pane(app,"Host Report: ",status,"system_tag","body_tag"); g_free(status);
    } else if(!g_ascii_strcasecmp(arg,"now")) cmd_hosts_analyze(app,"");
    else {
        HostReportContext *r=&app->host_report;
        gboolean periodic=r->periodic_enabled, events=r->event_enabled, valid=TRUE;
        guint minutes=r->interval_minutes;
        if(!strcmp(arg,"on")) periodic=events=TRUE;
        else if(!strcmp(arg,"off")) periodic=events=FALSE;
        else if(!strcmp(arg,"periodic on")) periodic=TRUE;
        else if(!strcmp(arg,"periodic off")) periodic=FALSE;
        else if(!strcmp(arg,"events on")) events=TRUE;
        else if(!strcmp(arg,"events off")) events=FALSE;
        else if(g_str_has_prefix(arg,"interval ")) {
            gchar *end=NULL; guint64 n=g_ascii_strtoull(arg+9,&end,10);
            valid=end!=arg+9 && !*end && n>=1 && n<=1440;
            if(valid) minutes=(guint)n;
        } else valid=FALSE;
        if(valid && host_report_configure(app,periodic,events,minutes))
            write_to_ai_pane(app,"Host Report: ","Settings applied. Use /save config to persist.","system_tag","body_tag");
        else write_to_ai_pane(app,"Host Report: ","Usage: /hosts report status|now|on|off|periodic on|periodic off|events on|events off|interval <1-1440 minutes>","system_tag","body_tag");
    }
    g_free(arg);
}

static CommandRegistry registry[] = {
    {"auto all", "Toggle (on/off/status): Tee, AutoReply, & AutoExecute", cmd_toggle_auto_all},
    {"autoreply", "Toggle real-time prompt analysis (on/off/status)", cmd_toggle_autoreply},
    {"autoretry", "Toggles auto AI retry (on/off/status)", cmd_toggle_autoretry},
    {"autoexe", "Toggle execution of AI payloads (on/off/status)", cmd_toggle_autoexe},
    {"clear", "Clear the contents of the AI pane", handle_clear_wrapper},
    {"close tab", "Close the currently selected terminal tab", cmd_close_tab_wrapper},
    {"close history manager", "Closes the history manager window", cmd_close_history_manager_wrapper},
    {"close noise manager", "Closes the noise filter manager window", cmd_close_noise_manager_wrapper},
    {"close provider manager", "Closes the AI provider manager window", cmd_close_provider_manager_wrapper},
    {"close policy manager", "Closes the policy manager window", cmd_close_policy_manager_wrapper},
    {"close session manager", "Closes the session manager window", cmd_close_session_manager_wrapper},
    {"close snmp manager", "Closes the snmp manager window", cmd_close_snmp_manager_wrapper},
    {"color", "Toggle colorized debug output text (on/off/status)", cmd_toggle_debug_color},
    {"command line help", "display all command line options", cmd_show_command_line_help_wrapper},
    {"debug", "Toggle debug mode out stderr (on/off/status)", cmd_toggle_debug},
    {"directives", "Display AI Directives", handle_directive_wrapper},
    {"change tab", "Switch to a terminal tab by number (1-based)", cmd_change_tab_wrapper},
    {"extended help", "Display extended help message", handle_extended_help},
    {"features", "Display new aiterm features", handle_features_wrapper},
    {"help", "Display this dynamic help menu", handle_help_wrapper},
    {"history", "Display mysql history", handle_history_wrapper},
    {"hosts report", "AI reporting status or immediate report", cmd_hosts_report},
    {"hosts service", "Manage exact systemd service criticality (list/set/remove)", cmd_hosts_service},
    {"hosts maintenance", "Manage maintenance windows (list/show/start/schedule/clear)", cmd_hosts_maintenance},
    {"hosts policy", "Manage host roles and expected availability (list/show/set/remove)", cmd_hosts_policy},
    {"hosts analyzer", "Local analyzer status/start/stop/run", cmd_hosts_analyzer},
    {"hosts analyze", "Queue read-only AI host analysis [hostname/glob]", cmd_hosts_analyze},
    {"hosts correlate", "Show recent cross-host event candidates [hostname/glob]", cmd_hosts_correlate},
    {"hosts events", "List, acknowledge, or clear analyzer events [hostname/glob]", cmd_hosts_events},
    {"hosts db", "Host Analysis database status and retention cleanup", cmd_hosts_db},
    {"hosts dashboard", "Open infrastructure health dashboard", cmd_hosts_dashboard},
    {"hosts health", "Local infrastructure health summary [hostname/glob]", cmd_hosts_health},
    {"hosts charts", "Open native Host Trends Manager [hostname/glob]", cmd_hosts_charts},
    {"hosts trends", "Historical resource or SNMP counter rates [snmp] [hostname/glob] [1h|6h|24h|7d|30d]", cmd_hosts_trends},
    {"hosts history", "Query stored Host Analysis SSH history", cmd_hosts_history},
    {"hosts ssh schedule", "Manage explicitly opted-in SSH collection hosts (add/remove/list)", cmd_hosts_ssh_schedule},
    {"hosts ssh collect", "Collect remote Linux telemetry over SSH", cmd_hosts_ssh_collect},
    {"hosts ssh test", "Test asynchronous SSH transport to a host", cmd_hosts_ssh_test},
    {"hosts refresh", "Refresh local Host Analysis and reimport existing SNMP samples", cmd_hosts_refresh},
    {"hosts dump", "Display Host Analysis data [source:TYPE] [hostname/glob]", cmd_hosts_dump},
    {"hosts status", "Display Host Analysis and SNMP collection status", cmd_hosts_status},
    {"hosts", "Host Analysis on/off/toggle", cmd_hosts_toggle},
    {"hw", "Display various hardware info", handle_hw_wrapper},
    {"idle", "Toggle automatic idle suspension (on/off/status)", cmd_toggle_idle},
    {"invalidate cache", "Force a reload of smart cache", cmd_invalidate_cache},
    {"list models", "Display all models from current provider", handle_list_models_wrapper},
    {"load config", "Loads configurations from aiterm.conf", handle_load_config_wrapper},
    {"noise filter", "Toggle noise filter (on/off/status)", cmd_toggle_noise_filter},
    {"noise add", "Add a pattern to the noise filter list", cmd_noise_add},
    {"noise delete", "Remove a pattern from the noise filter (TBA)", cmd_noise_delete},
    {"noise list", "List all active noise filter patterns (TBA)", cmd_noise_list},
    {"noise reload", "Reload noise filters from database", cmd_noisefilter_reload_wrapper},
    {"open history manager", "Open History Manager window", cmd_history_manager_wrapper},
    {"open noise manager", "Opens Noise Filter Manager window", cmd_noisefilter_manager_wrapper},
    {"open provider api keys", "Opens provider api key links window", provider_keys_show_wrapper},
    {"open provider manager", "Opens AI Provider Manager window", cmd_provider_manager_wrapper},
    {"open policy manager", "Open Policy Manager window", cmd_policy_manager_wrapper},
    {"open snmp manager", "Opens SNMP Target Manager window", cmd_snmp_manager_wrapper},
    {"open session manager", "Opens the session manager window", cmd_session_manager_wrapper},
    {"open tab", "Open a new terminal tab", cmd_open_tab_wrapper},
    {"save config", "Saves configuration to aiterm.conf", handle_save_config_wrapper},
    {"session config", "Toggle loading config per session (on/off/status)", cmd_toggle_session_config},
    {"session default", "Sets current or specified UUID as default", cmd_session_default},
    {"session delete", "Deletes a session from the database", cmd_session_delete},
    {"session description", "Sets a desctiption to current session",  cmd_session_description},
    {"session list", "Lists sessions stored in database", cmd_session_list},
    {"session load", "Loads a previous session from database", cmd_session_load},
    {"session new", "Starts a new AI session", cmd_session_new},
    {"session no default", "Sets no session tto default", cmd_session_no_default},
    {"session read from global", "Toggle reading from global (on/off/status)", cmd_session_read_from_gloal_toggle},
    {"session show", "shows the current session uuid and description", cmd_session_show},
    {"session sync", "Sync all settings to current session table", cmd_session_sync},
    {"session write to global", "Toggle writing to global (on/off/status)", cmd_session_write_to_global_toggle},
    {"show queue", "Display queue of commands Auto Execute is waiting to perform", cmd_show_queue_wrapper},
    {"smart cache", "Smart Cache Toggle (on/off/status)", cmd_toggle_smart_cache},
    {"snmp cmd", "SNMP management: list, add, edit, delete, manager", handle_snmp_command},
    {"snmp dump", "Dump Raw SNMP data to AI pane", dump_raw_snmp_payload_to_ai_wrapper},
    {"snmp enable", "Master SNMP AI forwarding toggle (on/off/status)", cmd_toggle_snmp_payload},
    {"snmp ai", "SNMP AI forwarding: status, on/off, auto on/off, interval, send, cancel, settings", snmp_forward_command},
    {"snmp hold", "Temporary timeout protection (status/threshold/duration/resume)", snmp_hold_command},
    {"snmp force", "Queue latest completed SNMP snapshot for AI (no extra poll)", cmd_force_snmp_flush},
    {"snmp poller", "SNMP Poller Service: start, stop, restart", handle_snmp_poller_command},
    {"snmp ticker", "Toggles SNMP Ticker (on/off/status)", cmd_toggle_snmp_ticker},
    {"provider", "Display AI provider [OpenAI/Gemini]", handle_provider_wrapper},
    {"ratelimit", "Toggle Raate Limiting (on/off/status)", cmd_toggle_ratelimit},
    {"reset db", "Reset database connection", cmd_reset_db_connect},
    {"upload file", "Upload a file for AI analysis", cmd_file_upload},
    {"upload status", "Show file analysis progress", file_upload_status},
    {"upload cancel", "Cancel active file analysis", file_upload_cancel},
    {"reset state", "Reeset current AI state back to ready", handle_reset_state_wrapper},
    {"retry times", "Set the number of time to Autorety", cmd_set_retry_times}, 
    {"retry delay", "Set the delay between retries", cmd_set_retry_delay},
    {"rpm", "Set ratelimit Requests Per Minute", cmd_set_rpm},
    {"status", "Display operational metrics", handle_status_wrapper},
    {"tee", "Toggle immediate terminal capturing (on/off/status)", cmd_toggle_tee},
    {"version", "Display running aiterm version, build ID, and build time", handle_version_wrapper},
    {"xml tagging", "Toggle XML Tagging of AI payloads (on/off/status)", cmd_toggle_xml_tagging},
    {NULL, NULL, NULL} // Sentinel
};

gboolean execute_command(AppContext *app, const char *input) {
    // Trim optional leading slash
    const char *cmd = (input[0] == '/') ? input + 1 : input;
    for (int i = 0; registry[i].name != NULL; i++) {
        // Use strncasecmp for case-insensitive command matching
        if (strncasecmp(cmd, registry[i].name, strlen(registry[i].name)) == 0) {
            // Found it! Trigger the handler
            registry[i].handler(app, cmd + strlen(registry[i].name));
            return TRUE; // Command handled, signal AI thread to skip
        }
    }
    return FALSE; // No command found, pass to AI
}

void handle_snmp_poller_command(AppContext *app, const char *args) {
    const char *ptr = args;
    while (ptr && *ptr == ' ') ptr++; // Strip leading spaces

    if (!ptr || strlen(ptr) == 0 ) {
         write_to_ai_pane(app, "System: ", "Missing required command: (start/restart)\n", "ai_tag", "cmd_tag");
         return;
//    Removed due to very glitchy results 8/31/2026
//    } else if (strcmp(ptr, "stop") ==  0 || strcmp(ptr, "restart") == 0) {
//         if (app->SnmpContext.loop_running) {
//             write_to_ai_pane(app, "System: ", "Stopping SNMP Poller.\n", "ai_tag", "cmd_tag");
//             snmp_stop_poller(app);
//             sleep(50);
//         } else {
//             write_to_ai_pane(app, "System: ", "SNMP Poller not running.\n", "ai_tag", "cmd_tag");
//             return;
//         }
    } else if (strcmp(ptr, "start") == 0  || strcmp(ptr, "restart") == 0) {
         if (!app->SnmpContext.loop_running) {
             write_to_ai_pane(app, "System: ", "Starting SNMP Poller.\n", "ai_tag", "cmd_tag");
             init_snmp_subsystem(app);
             snmp_load_targets_from_db(app);
             snmp_start_poller(app);
         } else {
             write_to_ai_pane(app, "System: ", "SNMP Poller already running.\n", "ai_tag", "cmd_tag");
             return;
         }
    }
}

void handle_snmp_command(AppContext *app, const char *args) {
    const char *ptr = args;
    while (ptr && *ptr == ' ') ptr++; // Strip leading spaces

    if (!ptr || strlen(ptr) == 0 || strcmp(ptr, "list") == 0) {
        pthread_mutex_lock(&app->SnmpContext.lock);
        append_ai_text(app, "\n--- Active SNMP Targets ---\n", "ai_tag");
        for (guint i = 0; i < app->SnmpContext.total_targets; i++) {
            char *formatted = g_strdup_printf("[%d] ID:%d | %s (%s) | OID: %s | Value: %s\n",
                                  i, app->SnmpMetric[i].id,
                                  app->SnmpMetric[i].label, 
                                  app->SnmpMetric[i].ip_address,
                                  app->SnmpMetric[i].oid_str, 
                                  app->SnmpMetric[i].last_value[0] ? app->SnmpMetric[i].last_value : "N/A");
            append_ai_text(app, formatted, "ai_tag");
            g_free(formatted);
        }
        pthread_mutex_unlock(&app->SnmpContext.lock);
        char *hold_status = snmp_hold_status(app);
        append_ai_text(app, hold_status, "body_tag");
        g_free(hold_status);
        return;
    }

    if (strncmp(ptr, "add ", 4) == 0) {
        char label[64], ip[64], community[64], oid_str[128];
        if (sscanf(ptr + 4, "%63s %63s %63s %127s", label, ip, community, oid_str) == 4) {
            pthread_mutex_lock(&app->access.db_mutex);
            char query[512];
            snprintf(query, sizeof(query),
                     "INSERT INTO snmp_targets (label, ip_address, community, oid_str, is_active) "
                     "VALUES ('%s', '%s', '%s', '%s', 1);",
                     label, ip, community, oid_str);
            
            if (mysql_query(app->database.global_db_conn, query) == 0) {
                append_ai_text(app, "[SNMP] Target inserted into DB. Reloading...\n", "ai_tag");
                pthread_mutex_unlock(&app->access.db_mutex);
                snmp_load_targets_from_db(app);
            } else {
                append_ai_text(app, "[SNMP] Failed to insert target into DB.\n", "ai_tag");
                pthread_mutex_unlock(&app->access.db_mutex);
            }
        } else {
            append_ai_text(app, "Usage: /snmp add <label> <ip> <community> <oid>\n", "ai_tag");
        }
        return;
    }

    if (strncmp(ptr, "edit ", 5) == 0) {
        int id = 0;
        char label[64], ip[64], community[64], oid_str[128];
        if (sscanf(ptr + 5, "%d %63s %63s %63s %127s", &id, label, ip, community, oid_str) == 5) {
            pthread_mutex_lock(&app->access.db_mutex);
            char query[512];
            snprintf(query, sizeof(query),
                     "UPDATE snmp_targets SET label='%s', ip_address='%s', community='%s', oid_str='%s' WHERE id=%d;",
                     label, ip, community, oid_str, id);
            
            if (mysql_query(app->database.global_db_conn, query) == 0) {
                append_ai_text(app, "[SNMP] Target updated in DB. Reloading...\n", "ai_tag");
                pthread_mutex_unlock(&app->access.db_mutex);
                snmp_load_targets_from_db(app);
            } else {
                append_ai_text(app, "[SNMP] Failed to update target in DB.\n", "ai_tag");
                pthread_mutex_unlock(&app->access.db_mutex);
            }
        } else {
            append_ai_text(app, "Usage: /snmp edit <id> <label> <ip> <community> <oid>\n", "ai_tag");
        }
        return;
    }

    if (strncmp(ptr, "delete ", 7) == 0 || strncmp(ptr, "del ", 4) == 0) {
        int id = 0;
        const char *id_ptr = (strncmp(ptr, "delete ", 7) == 0) ? ptr + 7 : ptr + 4;
        if (sscanf(id_ptr, "%d", &id) == 1) {
            pthread_mutex_lock(&app->access.db_mutex);
            char query[256];
            snprintf(query, sizeof(query), "DELETE FROM snmp_targets WHERE id=%d;", id);
            
            if (mysql_query(app->database.global_db_conn, query) == 0) {
                append_ai_text(app, "[SNMP] Target deleted from DB. Reloading...\n", "ai_tag");
                pthread_mutex_unlock(&app->access.db_mutex);
                snmp_load_targets_from_db(app);
            } else {
                append_ai_text(app, "[SNMP] Failed to delete target from DB.\n", "ai_tag");
                pthread_mutex_unlock(&app->access.db_mutex);
            }
        } else {
            append_ai_text(app, "Usage: /snmp delete <id>\n", "ai_tag");
        }
        return;
    }

    if (strcmp(ptr, "manager") == 0 || strcmp(ptr, "gui") == 0) {
        cmd_snmp_manager_wrapper(app, NULL);
        return;
    }
}

void dump_raw_snmp_payload_to_ai_wrapper(AppContext *app, const char *args) {
    write_to_ai_pane(app, "System: ", "Dump raw SNMP Payload:", "ai_tag", "cmd_tag");
    dump_raw_snmp_payload_to_ai(app);
}

void cmd_force_snmp_flush(AppContext *app, const char *args) {
    (void)args;
    if (!app) return;
    snmp_forward_request(app);
}

void cmd_snmp_manager_wrapper(AppContext *app, const char *args) {
    open_snmp_manager_window(app);
}

void cmd_close_snmp_manager_wrapper(AppContext *app, const char *args) {
    close_snmp_manager(app);
}

void cmd_show_queue_wrapper(AppContext *app, const char *args) {
    cmd_show_queue(app);
}

void provider_keys_show_wrapper(AppContext *app, const char *args) {
    provider_keys_show(app);
}

void cmd_file_upload(AppContext *app, const char *args) {
    (void)args;
    file_upload_show_chooser(app);
}

void display_dynamic_help(AppContext *app) {
    // 1. First, find the longest command name
    int max_len = 0;
    int current_len=0;
    int total;
    for (int i = 0; registry[i].name != NULL; i++) {    
        total = i + 1;
        int len = strlen(registry[i].name);
        if (len > max_len) max_len = len;
    }

    // 2. Build the format string dynamically (e.g., "%-25s")
    //char format[32];
    //snprintf(format, sizeof(format), "%%-%ds : %%s\n", max_len + 2);

    GString *help = g_string_new("--- Available Commands: ");
    g_string_append_printf(help, "%d ---\n", total);
    for (int i = 0; registry[i].name != NULL; i++) {
        current_len = strlen(registry[i].name);
	char *temp_name = g_strdup( (char *)registry[i].name);
        g_string_append_printf(help, "%s", temp_name);
       while(current_len < max_len+2) {
           current_len++;
           g_string_append_printf(help, ".");
       }
       g_string_append_printf(help, ": %s\n", registry[i].description);
       current_len=0;
    }

    write_to_ai_pane(app, "Help: ", help->str, "ai_tag", "body_tag");
    g_string_free(help, TRUE);
}

gboolean ui_display_list(gpointer data) {
    SessionListResult *res = (SessionListResult *)data;
    GList *iter = res->entries;
    while (iter != NULL) {
        SessionEntry *e = (SessionEntry *)iter->data;
        char *line = g_strdup_printf("%s : %s\n", e->uuid, e->description);
        write_to_ai_pane(global_app, "System: ", line, "ai_tag", "body_tag");
        g_free(line);
        // Clean up individual entry
        g_free(e->uuid);
        g_free(e->description);
        g_free(e);
        iter = iter->next;
    }
    g_list_free(res->entries);
    g_free(res);
    return FALSE; // Remove idle source
}

gboolean ui_display_show(gpointer data) {
    SessionShowResult *res = (SessionShowResult *)data;

    // 1. Prepare the content string
    char *desc = (res->description && strlen(res->description) > 0 && strcmp(res->description, "NULL") != 0) 
                 ? res->description
                 : "[No description set]";

    char *msg = g_strdup_printf("Session UUID: %s\nDescription: %s\n", res->uuid, desc);

    // 2. Render to the AI pane using the standard wrapper
    // This applies the "System: " prefix consistently
    write_to_ai_pane(global_app, "System: ", msg, "ai_tag", "body_tag");

    // 3. Cleanup
    g_free(msg);
    g_free(res->uuid);
    g_free(res->description);
    g_free(res);

    return FALSE; // Remove idle source
}

void cmd_invalidate_cache(AppContext *app, const char *args) {
    if (!app->sys.smart_cache_enabled) {
        write_to_ai_pane(app, "System: ", "Smart cache not enabled", "ai_tag", "cmd_tag");
        return;
    }

    // Force smartcace to be reloaded
    gemini_cache_invalidate(app);
    if (!app->gemini_cache.id) {
        write_to_ai_pane(app, "System: ", "Forced cache reload", "ai_tag", "cmd_tag");
    } else {
        write_to_ai_pane(app, "System: ", "Failed to force cache reload", "ai_tag", "cmd_tag");
    }
}

void cmd_session_sync(AppContext *app, const char *args) {
    session_sync_booleans_to_db(app);
    write_to_ai_pane(app, "System: ", "Synchronized settings with sesssion", "ai_tag", "cmd_tag");
}

void cmd_show_command_line_help_wrapper(AppContext *app, const char *args) {
    write_to_ai_pane(app, "AITerm Command Line Help: ", get_cmd_help(), "ai_tag", "cmd_tag");
}

void cmd_reset_db_connect(AppContext *app, const char *args) {
    (void)args;
    if (!app) return;

    write_to_ai_pane_wrapper(app, "Attempting to reset Global Database connection.");

    /* Never re-initialize a live mutex.  Doing so while DB workers may hold or
     * wait on it is undefined behaviour and was a major source of intermittent
     * corruption.  Serialize the complete connection replacement instead. */
    pthread_mutex_lock(&app->access.db_mutex);

    if (app->database.global_db_conn) {
        mysql_close(app->database.global_db_conn);
        app->database.global_db_conn = NULL;
    }

    mysql_thread_init();
    int connected = init_remote_db(app);
    mysql_thread_end();

    pthread_mutex_unlock(&app->access.db_mutex);

    if (connected && app->database.global_db_conn) {
        write_to_ai_pane_wrapper(app, "Global Database connection re-established.");
        gemini_cache_invalidate(app);
    } else {
        write_to_ai_pane_wrapper(app, "Global Database connection reset failed.");
    }
}

void cmd_close_policy_manager_wrapper(AppContext *app, const char *args) {
    if(app->manager.policy != NULL) {
        write_to_ai_pane(app, "System: ", "Closing Policy Manager window", "ai_tag", "cmd_tag");
        close_policy_manager(app);
    } else {
        write_to_ai_pane(app, "System: ", "Policy Manager window is not open", "ai_tag", "cmd_tag");
    }
}

void cmd_close_history_manager_wrapper(AppContext *app, const char *args) {
    if(app->manager.history != NULL) {
        write_to_ai_pane(app, "System: ", "Closing History Manager window", "ai_tag", "cmd_tag");
        close_history_manager(app);
    } else {
        write_to_ai_pane(app, "System: ", "history Manager window is not open", "ai_tag", "cmd_tag");
    }
}

void cmd_close_session_manager_wrapper(AppContext *app, const char *args) {
    if(app->manager.session != NULL) {
        write_to_ai_pane(app, "System: ", "Closing Session Manager window", "ai_tag", "cmd_tag");
        close_session_manager(app);
    } else {
        write_to_ai_pane(app, "System: ", "Session Manager window is not open", "ai_tag", "cmd_tag");
    }
}

void cmd_close_noise_manager_wrapper(AppContext *app, const char *args) {
    if(app->manager.noise != NULL) {
        write_to_ai_pane(app, "System: ", "Closing noise Manager window", "ai_tag", "cmd_tag");
        close_noise_manager(app);
    } else {
        write_to_ai_pane(app, "System: ", "noise Manager window is not open", "ai_tag", "cmd_tag");
    }
}



// command helper wrappers
void handle_help_wrapper(AppContext *app, const char *args) {
    write_to_ai_pane(app, "System: ", "==== Available Functions ====", "system_tag", "body_tag");
    display_dynamic_help(app);
}

void handle_status_wrapper(AppContext *app, const char *args) {
    write_to_ai_pane(app, "System: ", "==== System status ====", "system_tag", "body_tag");
    display_status(app);
}

void handle_features_wrapper(AppContext *app, const char *args) {
    write_to_ai_pane(app, "System: ", "==== System features ====", "system_tag", "body_tag");
   // 1. If get_features() prints to stdout, we need to redirect it or capture it.
    // Better: Refactor get_features() to return a GString or char* instead of printing.

    char *feature_text = g_strdup(get_features_text()); // You should create this!

    if (feature_text) {
        write_to_ai_pane(app, "Features: ", feature_text, "system_tag", "body_tag");
        g_free(feature_text);
    } else {
        write_to_ai_pane(app, "Error: ", "Could not retrieve features.", "error_tag", "body_tag");
    }
}

void handle_clear_wrapper(AppContext *app, const char *args) {

    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(app->gui.gemini_view));
    gtk_text_buffer_set_text(buf, "", -1);
}

void handle_provider_wrapper(AppContext *app, const char *args) {
    write_to_ai_pane(app, "System: ", "==== System provider ====", "system_tag", "body_tag");
    char info[512];
    snprintf(info, sizeof(info), "Provider: %s\nModel: %s", app->provider_config.provider, app->aiterm_runtime.model);
    write_to_ai_pane(app, "System: ", info, "cmd_tag", "cmd_tag");
}


void handle_directive_wrapper(AppContext *app, const char *args) {
    write_to_ai_pane(app, "System: ", "==== AI Directives ====", "system_tag", "body_tag");
    char info[1700];
    snprintf(info, sizeof(info), "\n%s\n", GENERAL_DIRECTIVES);
    write_to_ai_pane(app, "System: ", info, "cmd_tag", "cmd_tag");
}

void handle_list_models_wrapper(AppContext *app, const char *args) {
    write_to_ai_pane(app, "System: ", gemini_list_models(app), "system_tag", "ai_tag");
    g_idle_add((GSourceFunc)scroll_ai_pane_to_bottom, app);
}

void handle_reset_state_wrapper(AppContext *app, const char *args) {
    if (app->file_upload.job) { file_upload_cancel(app, NULL); return; }
    if (app->SnmpContext.forward.job) { write_to_ai_pane(app, "SNMP: ", "Wait for the active SNMP analysis before resetting AI state.", "system_tag", "body_tag"); return; }
    if(app->host_report.in_flight) { write_to_ai_pane(app,"Host Report: ","Wait for the active host report before resetting AI state.","system_tag","body_tag"); return; }
    const char *lt_pl G_GNUC_UNUSED = global_app->ansi.lt_purple;
    const char *cy G_GNUC_UNUSED = global_app->ansi.cyan;
    const char *yl G_GNUC_UNUSED = global_app->ansi.yellow;
    const char *gr G_GNUC_UNUSED = global_app->ansi.green;
    const char *red G_GNUC_UNUSED = global_app->ansi.red;
    const char *nml G_GNUC_UNUSED = global_app->ansi.normal;

    write_to_ai_pane(app, "AI State:", "Reset processing state", "system_tag", "ai_tag");
    if (g_atomic_int_get(&app->sys.is_processing)) {
        g_atomic_int_set(&app->sys.is_processing, 0);
        DEBUG_PRINT("[ %sDEBUG%s ]: [%sRESET STATE%s]: %scleared %sis_processing %sflag%s\n",
		lt_pl, nml, cy, nml, gr, yl, gr, nml);
    }
    if (g_atomic_int_get(&app->sys.ai_busy)) {
        g_atomic_int_set(&app->sys.ai_busy, 0);
        DEBUG_PRINT("[ %sDEBUG%s ]: [%sRESET STATE%s]: %scleared %sai_busy %sflag%s\n",
		lt_pl, nml, cy, nml, gr, yl, gr, nml);
    }


    gemini_cache_invalidate(app);
}

void handle_hw_wrapper(AppContext *app, const char *args) {
    write_to_ai_pane(app, "[ System Hardware ]\n", get_hw_stats(), "cmd_tag", "ai_tag");
}

void handle_history_wrapper(AppContext *app, const char *args) {
    display_all_history(app);
}

void handle_version_wrapper(AppContext *app, const char *args) {
    write_to_ai_pane(app, "System: ", get_version_info(), "cmd_tag", "cmd_tag");
}

void handle_load_config_wrapper(AppContext *app, const char *args) {
    if (app->file_upload.job) { write_to_ai_pane(app, "System: ", "Finish or cancel file analysis before reloading configuration.", "system_tag", "body_tag"); return; }
    write_to_ai_pane(app, "System: ", "Loaded settings from configuration file", "system_tag", "ai_tag");
    ai_provider_config_lock(app);
    load_config(app);
    init_provider_config(app);
    gemini_cache_invalidate(app);
    ai_provider_invalidate_directives(app);
    ai_provider_config_unlock(app);
    sync_toggle_ui_elements(app);
}

void handle_save_config_wrapper(AppContext *app, const char *args) {
    write_to_ai_pane(app, "System: ", "Saved settings to configuration file", "system_tag", "ai_tag");
    save_config(app);
}

void cmd_session_new(AppContext *app, const char *args) {
    SessionThreadData *std = g_malloc0(sizeof(SessionThreadData));
    std->app = app;
    std->type = CMD_SESSION_NEW;
    std->arg = g_strdup(args ? args : "No description"); // Use the user's description
    g_thread_new(AITERM_THREAD_SESSION_NEW, (GThreadFunc)session_db_worker, std);
    gemini_cache_invalidate(app);
}

void cmd_session_list(AppContext *app, const char *args) {
    SessionThreadData *std = g_malloc0(sizeof(SessionThreadData));
    std->app = app;
    std->type = CMD_SESSION_LIST;
    // No args needed for list
    g_thread_new(AITERM_THREAD_SESSION_LIST, (GThreadFunc)session_db_worker, std);
}

void cmd_session_show(AppContext *app, const char *args) {
    SessionThreadData *std = g_malloc0(sizeof(SessionThreadData));
    std->app = app;
    std->type = CMD_SESSION_SHOW;
    // We pass args as NULL since show doesn't require input,
    // but we ensure the struct pointer is safe.
    std->arg = NULL;

    g_thread_new(AITERM_THREAD_SESSION_SHOW, (GThreadFunc)session_db_worker, std);
}

void cmd_session_description(AppContext *app, const char *args) {
    const char *ptr = args;
    if (ptr && *ptr == ' ') {
        ptr++;
    }

    if (!ptr || strlen(ptr) == 0) {
        write_to_ai_pane_wrapper(app, ": Error: Provide a description.");
        return;
    }
    // std->arg needs to be the text provided after "session description"
    SessionThreadData *std = g_malloc0(sizeof(SessionThreadData));
    std->app = app;
    std->type = CMD_SESSION_DESCRIPTION;
    std->arg = g_strdup(ptr);
    g_thread_new(AITERM_THREAD_SESSION_DESC, (GThreadFunc)session_db_worker, std);
}

void cmd_session_load(AppContext *app, const char *args) {
    const char *ptr = args;
    if (ptr && *ptr == ' ') {
        ptr++;
    }

    if (!ptr || strlen(ptr) < 36) {
        write_to_ai_pane_wrapper(app, ": Error: Invalid UUID.");
        return;
    }

    SessionThreadData *std = g_malloc0(sizeof(SessionThreadData));
    std->app = app;
    std->type = CMD_SESSION_LOAD;
    std->arg = g_strdup(ptr); // The UUID to load
    g_thread_new(AITERM_THREAD_SESSION_LOAD, (GThreadFunc)session_db_worker, std);
    gemini_cache_invalidate(app);
}

void cmd_session_delete(AppContext *app, const char *args) {
    // 1. Skip the leading space
    const char *ptr = args;
    if (ptr && *ptr == ' ') {
        ptr++;
    }

    // 2. Validate that a UUID was provided (36 characters)
    if (!ptr || strlen(ptr) < 36) {
        write_to_ai_pane_wrapper(app, ": Error: You must provide a valid UUID to delete.");
        return;
    }

    // 3. Prevent deleting the currently active session
    if (strcmp(ptr, app->session.session_uuid) == 0) {
        write_to_ai_pane_wrapper(app, ": Error: Cannot delete the currently active session.");
        return;
    }

    // 4. Create the worker data
    SessionThreadData *std = g_malloc0(sizeof(SessionThreadData));
    std->app = app;
    std->type = CMD_SESSION_DELETE;
    std->arg = g_strdup(ptr); // Copy the UUID

    g_thread_new(AITERM_THREAD_SESSION_DELETE, (GThreadFunc)session_db_worker, std);
}

void cmd_session_default(AppContext *app, const char *args) {
    const char *ptr = args;
    // Skip leading space if it exists
    if (ptr && *ptr == ' ') {
        ptr++;
    }

    SessionThreadData *std = g_malloc0(sizeof(SessionThreadData));
    std->app = app;
    std->type = CMD_SESSION_DEFAULT;

    // Case 1: No args, use current session
    if (!ptr || strlen(ptr) == 0) {
        std->arg = g_strdup(app->session.session_uuid);
    }
    // Case 2: Provide specific UUID (36 chars)
    else if (strlen(ptr) >= 36) {
        std->arg = g_strdup(ptr);
    }
    else {
        write_to_ai_pane_wrapper(app, ": Error, invalid UUID.");
        g_free(std);
        return;
    }

    g_thread_new(AITERM_THREAD_SESSION_DEFAULT, (GThreadFunc)session_db_worker, std);
}

void cmd_session_no_default(AppContext *app, const char *args) {
    SessionThreadData *std = g_malloc0(sizeof(SessionThreadData));
    std->app = app;
    std->type = CMD_SESSION_NO_DEFAULT;
    // No arg needed
    g_thread_new(AITERM_THREAD_SESSION_NO_DEFAULT, (GThreadFunc)session_db_worker, std);
    write_to_ai_pane(app, "System: ", "No default session set", "ai_tag", "cmd_tag");
}

void cmd_session_manager_wrapper(AppContext *app, const char *args) {
    const char *lt_pl G_GNUC_UNUSED = app->ansi.lt_purple;
    const char *cy G_GNUC_UNUSED = app->ansi.cyan;
    const char *yl G_GNUC_UNUSED = app->ansi.yellow;
    const char *gr G_GNUC_UNUSED = app->ansi.green;
    const char *red G_GNUC_UNUSED = app->ansi.red;
    const char *nml G_GNUC_UNUSED = app->ansi.normal;

    DEBUG_PRINT("[ %sDEBUG%s ]: [%sCommands%s]: %sOpening Session Manager Window%s\n",
	lt_pl, nml, cy, nml, gr, nml);
    write_to_ai_pane(app, "System: ", "Opening session manager window", "ai_tag", "cmd_tag");
    open_session_manager_window(app);


}

void cmd_history_manager_wrapper(AppContext *app, const char *args) {
    const char *lt_pl G_GNUC_UNUSED = app->ansi.lt_purple;
    const char *cy G_GNUC_UNUSED = app->ansi.cyan;
    const char *yl G_GNUC_UNUSED = app->ansi.yellow;
    const char *gr G_GNUC_UNUSED = app->ansi.green;
    const char *red G_GNUC_UNUSED = app->ansi.red;
    const char *nml G_GNUC_UNUSED = app->ansi.normal;

    DEBUG_PRINT("[ %sDEBUG%s ]: [%sCommands%s]: %sOpening History Manager Window%s\n",
	lt_pl, nml, cy, nml, gr, nml);
    write_to_ai_pane(app, "System: ", "Opening history manager window", "ai_tag", "cmd_tag");
    open_history_manager_window(app);


}

void cmd_noisefilter_manager_wrapper(AppContext *app, const char *args) {
    const char *lt_pl G_GNUC_UNUSED = app->ansi.lt_purple;
    const char *cy G_GNUC_UNUSED = app->ansi.cyan;
    const char *yl G_GNUC_UNUSED = app->ansi.yellow;
    const char *gr G_GNUC_UNUSED = app->ansi.green;
    const char *red G_GNUC_UNUSED = app->ansi.red;
    const char *nml G_GNUC_UNUSED = app->ansi.normal;

    DEBUG_PRINT("[ %sDEBUG%s ]: [%sCommands%s]: %sOpening Noise Filter Manager Window%s\n",
	lt_pl, nml, cy, nml, gr, nml);
    noise_filter_load_from_db(app);
    write_to_ai_pane(app, "System: ", "Opening noise filter manager window", "ai_tag", "cmd_tag");
    open_noise_filter_manager_window(app);


}

void cmd_provider_manager_wrapper(AppContext *app, const char *args) {
    const char *lt_pl G_GNUC_UNUSED = app->ansi.lt_purple;
    const char *cy G_GNUC_UNUSED = app->ansi.cyan;
    const char *yl G_GNUC_UNUSED = app->ansi.yellow;
    const char *gr G_GNUC_UNUSED = app->ansi.green;
    const char *red G_GNUC_UNUSED = app->ansi.red;
    const char *nml G_GNUC_UNUSED = app->ansi.normal;

    DEBUG_PRINT("[ %sDEBUG%s ]: [%sCommands%s]: %sOpening AI Provider Manager Window%s\n",
	lt_pl, nml, cy, nml, gr, nml);
    write_to_ai_pane(app, "System: ", "Opening AI Provider Manager window", "ai_tag", "cmd_tag");
    open_provider_manager_window(app);


}

void cmd_policy_manager_wrapper(AppContext *app, const char *args) {
    const char *lt_pl G_GNUC_UNUSED = app->ansi.lt_purple;
    const char *cy G_GNUC_UNUSED = app->ansi.cyan;
    const char *yl G_GNUC_UNUSED = app->ansi.yellow;
    const char *gr G_GNUC_UNUSED = app->ansi.green;
    const char *red G_GNUC_UNUSED = app->ansi.red;
    const char *nml G_GNUC_UNUSED = app->ansi.normal;

    DEBUG_PRINT("[ %sDEBUG%s ]: [%sCommands%s]: %sOpening Policy Manager Window%s\n",
	lt_pl, nml, cy, nml, gr, nml);
    write_to_ai_pane(app, "System: ", "Opening policy manager window", "ai_tag", "cmd_tag");
    open_policy_manager_window(app);


}

// -------------------------------
// Commands setting integer values
// -------------------------------
void cmd_set_rpm(AppContext *app, const char *args) {
    const char *ptr = args;

    // 1. Skip any initial spaces after the command name (e.g., "/rpm 6" or "/rpm =6")
    while (ptr && *ptr == ' ') {
        ptr++;
    }

    // 2. If an equals sign is present, skip past it (e.g., "/rpm=6" or "/rpm =6")
    if (ptr && *ptr == '=') {
        ptr++;
    }

    // 3. Skip any spaces after the equals sign just in case (e.g., "/rpm = 6")
    while (ptr && *ptr == ' ') {
        ptr++;
    }

    // 4. Validation guard: Ensure we actually have characters left to parse
    if (!ptr || strlen(ptr) == 0 || !isdigit((unsigned char)*ptr)) {
        write_to_ai_pane_wrapper(app, ": Error: Required parameter missing or invalid. Provide a numeric RPM value.");
        return;
    }

    // 5. Safely convert the sanitized string to an integer
    app->limiter.requests_per_minute = atoi(ptr);
    DEBUG_PRINT("[ DEBUG ]: Ratelimit: Requests Per Minute set to %d (Parsed from raw input)\n", 
                app->limiter.requests_per_minute);

    // Re-initialize the rate limiter state with the newly validated RPM
    ratelimit_init(&app->limiter, app->limiter.requests_per_minute);

    GString *status_report = g_string_new(": Requests per minute is set to");
    char rpm_val[16];
    snprintf(rpm_val, sizeof(rpm_val), "%d", app->limiter.requests_per_minute);
    g_string_append_printf(status_report, ":\t%s\n", rpm_val);

    write_to_ai_pane_wrapper(app, status_report->str);
    g_string_free(status_report, TRUE);
}

void cmd_set_retry_times(AppContext *app, const char *args) {
    const char *ptr = args;

    // 1. Skip any initial spaces after the command name (e.g., "/rpm 6" or "/rpm =6")
    while (ptr && *ptr == ' ') {
        ptr++;
    }

    // 2. If an equals sign is present, skip past it (e.g., "/rpm=6" or "/rpm =6")
    if (ptr && *ptr == '=') {
        ptr++;
    }

    // 3. Skip any spaces after the equals sign just in case (e.g., "/rpm = 6")
    while (ptr && *ptr == ' ') {
        ptr++;
    }

    // 4. Validation guard: Ensure we actually have characters left to parse
    if (!ptr || strlen(ptr) == 0 || !isdigit((unsigned char)*ptr)) {
        write_to_ai_pane_wrapper(app, ": Error: Required parameter missing or invalid. Provide a numeric RPM value.");
        return;
    }

    // 5. Safely convert the sanitized string to an integer
    app->retry_config.max_retries = atoi(ptr);
    DEBUG_PRINT("[ DEBUG ]: [AutoRetry] Maximum retries set to %d (Parsed from raw input)\n", 
                app->retry_config.max_retries);

    GString *status_report = g_string_new(": Maximum retries is set to");
    char max_retries_val[16];
    snprintf(max_retries_val, sizeof(max_retries_val), "%d", app->retry_config.max_retries);
    g_string_append_printf(status_report, ":\t%s\n", max_retries_val);

    write_to_ai_pane_wrapper(app, status_report->str);
    g_string_free(status_report, TRUE);

}

void cmd_set_retry_delay(AppContext *app, const char *args) {
    const char *ptr = args;

    // 1. Skip any initial spaces after the command name (e.g., "/rpm 6" or "/rpm =6")
    while (ptr && *ptr == ' ') {
        ptr++;
    }

    // 2. If an equals sign is present, skip past it (e.g., "/rpm=6" or "/rpm =6")
    if (ptr && *ptr == '=') {
        ptr++;
    }

    // 3. Skip any spaces after the equals sign just in case (e.g., "/rpm = 6")
    while (ptr && *ptr == ' ') {
        ptr++;
    }

    // 4. Validation guard: Ensure we actually have characters left to parse
    if (!ptr || strlen(ptr) == 0 || !isdigit((unsigned char)*ptr)) {
        write_to_ai_pane_wrapper(app, ": Error: Required parameter missing or invalid. Provide a numeric value.");

        return;
    }

    // 5. Safely convert the sanitized string to an integer
    app->retry_config.delay_sec = atoi(ptr);
    DEBUG_PRINT("[ DEBUG ]: [AutoRetry] Delay set to %d seconds (Parsed from raw input)\n",
                app->retry_config.delay_sec);

    GString *status_report = g_string_new(": AutoReply delay is set to");
    char delay_sec_val[16];
    snprintf(delay_sec_val, sizeof(delay_sec_val), "%d", app->retry_config.delay_sec);
    g_string_append_printf(status_report, ":\t%s seconds\n", delay_sec_val);

    write_to_ai_pane_wrapper(app, status_report->str);
    g_string_free(status_report, TRUE);

}


// ================= Start of Toggle ON / OFF / STATUS functions  ======================
void cmd_toggle_session_config(AppContext *app, const char *args) {
    const char *ptr = args;
    gboolean state;

    if (ptr && *ptr == ' ') {
        ptr++;
    }

    if (!ptr || strlen(ptr) == 0) {
        write_to_ai_pane_wrapper(app,": Required parameter missing: ON, OFF, or STATUS");
        return;
    }

    if (strcmp(ptr, "on") == 0) {
        state = TRUE;
    } else if (strcmp(ptr, "off") == 0) {
        state = FALSE;
    } else if (strcmp(ptr, "status") == 0) {
        write_to_ai_pane_wrapper(app, app->sys.load_from_session ? ": Session based config Enabled" : ": Session based config Disabled");
        sync_toggle_ui_elements(app);
        return;
    } else {
        GString *msg = g_string_new(": Unknown parameter parsed: ");
        g_string_append_printf(msg, "%s ", ptr);
        write_to_ai_pane_wrapper(app, msg->str);
        return;
    }
    //gboolean state = (strstr(ptr, "on") != NULL);
    app->sys.load_from_session = state;
    write_to_ai_pane_wrapper(app, app->sys.load_from_session ? ": Session based config Enabled" : ": Session based config Disabled");
    sync_toggle_ui_elements(app);
}

void cmd_toggle_snmp_payload(AppContext *app, const char *args) {
    const char *ptr = args;
    gboolean state;

    if (ptr && *ptr == ' ') {
        ptr++;
    }

    if (!ptr || strlen(ptr) == 0) {
        write_to_ai_pane_wrapper(app,": Required parameter missing: ON, OFF, or STATUS");
        return;
    }

    if (strcmp(ptr, "on") == 0) {
        state = TRUE;
    } else if (strcmp(ptr, "off") == 0) {
        state = FALSE;
    } else if (strcmp(ptr, "status") == 0) {
        write_to_ai_pane_wrapper(app, app->SnmpContext.enable_gemini_feed ? ": Send SNMP Payloads Enabled" : ": Send SNMP Payloads Disabled");
        sync_toggle_ui_elements(app);
        return;
    } else {
        GString *msg = g_string_new(": Unknown parameter parsed: ");
        g_string_append_printf(msg, "%s ", ptr);
        write_to_ai_pane_wrapper(app, msg->str);
        g_string_free(msg, TRUE);
        return;
    }
    if (app->idle.suspended) app->idle.saved_snmp_payload = state;
    else snmp_forward_set_enabled(app, state);
    write_to_ai_pane_wrapper(app, app->SnmpContext.enable_gemini_feed ? ": Send SNMP Payloads Enabled" : ": Send SNMP Payloads Disabled");
    sync_toggle_ui_elements(app);
}

void cmd_toggle_snmp_ticker(AppContext *app, const char *args) {
    const char *ptr = args;
    gboolean state;

    if (ptr && *ptr == ' ') {
        ptr++;
    }

    if (!ptr || strlen(ptr) == 0) {
        write_to_ai_pane_wrapper(app,": Required parameter missing: ON, OFF, or STATUS");
        return;
    }

    if (strcmp(ptr, "on") == 0) {
        state = TRUE;
    } else if (strcmp(ptr, "off") == 0) {
        state = FALSE;
    } else if (strcmp(ptr, "status") == 0) {
        state = app->sys.snmp_ticker_enabled;
        write_to_ai_pane_wrapper(app, state ? ": SNMP Ticker Enabled" : ": SNMP Ticker Disabled");
        sync_toggle_ui_elements(app);
        return;
    } else {
        GString *msg = g_string_new(": Unknown parameter parsed: ");
        g_string_append_printf(msg, "%s ", ptr);
        write_to_ai_pane_wrapper(app, msg->str);
        return;
    }
    //gboolean state = (strstr(ptr, "on") != NULL);
    app->sys.snmp_ticker_enabled = state;
    write_to_ai_pane_wrapper(app, state ? ": SNMP Ticker Enabled" : ": SNMP Ticker Disabled");
    if (state && !app->gui.snmp_ticker_timer_id) {
        app->gui.snmp_ticker_timer_id = g_timeout_add(150, update_snmp_ticker_scroll, app);
        g_source_set_name_by_id(app->gui.snmp_ticker_timer_id, "aiterm-snmp-ticker");
        update_snmp_ticker_payload_wrapper(app);
    } else if (!state && app->gui.snmp_ticker_timer_id) {
        update_snmp_ticker_scroll(app);
        g_source_remove(app->gui.snmp_ticker_timer_id);
        app->gui.snmp_ticker_timer_id = 0;
    }
    sync_toggle_ui_elements(app);
}

void cmd_toggle_auto_all(AppContext *app, const char *args) {
    const char *ptr = args;
    gboolean state;

    if (ptr && *ptr == ' ') {
        ptr++;
    }

    if (!ptr || strlen(ptr) == 0) {
        write_to_ai_pane_wrapper(app,": Required parameter missing: ON, OFF, or STATUS");
        return;
    }

    if (strcmp(ptr, "on") == 0) {
	state = TRUE;
    } else if (strcmp(ptr, "off") == 0) {
        state = FALSE;
    } else if (strcmp(ptr, "status") == 0) {
        write_to_ai_pane_wrapper(app, app->sys.tee_enabled ?          ": Tee Collection Enabled" : ": Tee Collection Disabled");
        write_to_ai_pane_wrapper(app, app->sys.autoreply_enabled ?    ": Auto Reply Enabled"     : ": Auto Reply Disabled");
        write_to_ai_pane_wrapper(app, app->sys.auto_execute_enabled ? ": Auto Execute Enabled"   : ": Auto Execute Disabled");
        sync_toggle_ui_elements(app);
        return;
    } else {
        GString *msg = g_string_new(": Unknown parameter parsed: ");
        g_string_append_printf(msg, "%s ", ptr);
        write_to_ai_pane_wrapper(app, msg->str);
        return;
    }
    //gboolean state = (strstr(ptr, "on") != NULL);
    app->sys.tee_enabled = state;
    app->sys.autoreply_enabled = state;
    app->sys.auto_execute_enabled = state;
    write_to_ai_pane_wrapper(app, app->sys.tee_enabled ?          ": Tee Collection Enabled" : ": Tee Collection Disabled");
    write_to_ai_pane_wrapper(app, app->sys.autoreply_enabled ?    ": Auto Reply Enabled"     : ": Auto Reply Disabled");
    write_to_ai_pane_wrapper(app, app->sys.auto_execute_enabled ? ": Auto Execute Enabled"   : ": Auto Execute Disabled");
    sync_toggle_ui_elements(app);
}

void cmd_toggle_debug(AppContext *app, const char *args) {
    const char *ptr = args;
    gboolean state;

    if (ptr && *ptr == ' ') {
        ptr++;
    }

    if (!ptr || strlen(ptr) == 0) {
        write_to_ai_pane_wrapper(app,": Required parameter missing: ON, OFF, or STATUS");
        return;
    }

    if (strcmp(ptr, "on") == 0) {
        state = TRUE;
    } else if (strcmp(ptr, "off") == 0) {
        state = FALSE;
    } else if (strcmp(ptr, "status") == 0) {
        write_to_ai_pane_wrapper(app, app->sys.debug_mode ? ": Debug Mode Enabled" : ": Debug Mode Disabled");
        sync_toggle_ui_elements(app);
        return;
    } else {
        GString *msg = g_string_new(": Unknown parameter parsed: ");
        g_string_append_printf(msg, "%s ", ptr);
        write_to_ai_pane_wrapper(app, msg->str);
        return;
    }
    //gboolean state = (strstr(ptr, "on") != NULL);
    app->sys.debug_mode = state;
    write_to_ai_pane_wrapper(app, app->sys.debug_mode ? ": Debug Mode Enabled" : ": Debug Mode Disabled");
    sync_toggle_ui_elements(app);
}


void cmd_session_read_from_gloal_toggle(AppContext *app, const char *args) {
    const char *ptr = args;
    gboolean state = FALSE;

    if (ptr && *ptr == ' ') {
        ptr++;
    }

    if (!ptr || strlen(ptr) == 0) {
        write_to_ai_pane_wrapper(app,": Required parameter missing: ON, OFF, or STATUS");
        return;
    }

    if (strcmp(ptr, "on") == 0) {
        state = TRUE;
    } else if (strcmp(ptr, "off") == 0) {
        state = FALSE;
    } else if (strcmp(ptr, "status") == 0) {
        state = app->session.read_from_global;
        write_to_ai_pane_wrapper(app, state ? ": Reading from GLOBAL history." : ": Reading STRICT history.");
        sync_toggle_ui_elements(app);
        return;
    } else {
        GString *msg = g_string_new(": Unknown parameter parsed: ");
        g_string_append_printf(msg, "%s ", ptr);
        write_to_ai_pane_wrapper(app, msg->str);
        return;
    }

    app->session.read_from_global = state;
    write_to_ai_pane_wrapper(app, state ? ": Reading from GLOBAL history." : ": Reading STRICT history.");
    sync_toggle_ui_elements(app);
}

void cmd_session_write_to_global_toggle(AppContext *app, const char *args) {
    const char *ptr = args;
    gboolean state = FALSE;

    if (ptr && *ptr == ' ') {
        ptr++;
    }

    if (!ptr || strlen(ptr) == 0) {
        write_to_ai_pane_wrapper(app,": Required parameter missing: ON, OFF, or STATUS");
        return;
    }

    if (strcmp(ptr, "on") == 0) {
        state = TRUE;
    } else if (strcmp(ptr, "off") == 0) {
        state = FALSE;
    } else if (strcmp(ptr, "status") == 0) {
        state = app->session.write_to_global;
        write_to_ai_pane_wrapper(app, state ? ": Writing to GLOBAL session." : ": Writing to STRICT session.");
        sync_toggle_ui_elements(app);
        return;
    } else {
        GString *msg = g_string_new(": Unknown parameter parsed: ");
        g_string_append_printf(msg, "%s ", ptr);
        write_to_ai_pane_wrapper(app, msg->str);
        return;
    }

    app->session.write_to_global = state;
    write_to_ai_pane_wrapper(app, state ? ": Writing to GLOBAL session." : ": Writing to STRICT session.");
    sync_toggle_ui_elements(app);
}

void cmd_toggle_tee(AppContext *app, const char *args) {
    const char *ptr = args;
    gboolean state = FALSE;

    if (ptr && *ptr == ' ') {
        ptr++;
    }

    if (!ptr || strlen(ptr) == 0) {
        write_to_ai_pane_wrapper(app,": Required parameter missing: ON, OFF, or STATUS");
        return;
    }

    if (strcmp(ptr, "on") == 0) {
        state = TRUE;
    } else if (strcmp(ptr, "off") == 0) {
        state = FALSE;
    } else if (strcmp(ptr, "status") == 0) {
        state = app->sys.tee_enabled;
        write_to_ai_pane_wrapper(app, state ? ": Tee Collection Enabled" : ": Tee Collection Disabled");
        sync_toggle_ui_elements(app);
        return;
    } else {
        GString *msg = g_string_new(": Unknown parameter parsed: ");
        g_string_append_printf(msg, "%s ", ptr);
        write_to_ai_pane_wrapper(app, msg->str);
        return;
    }

    app->sys.tee_enabled = state;
    write_to_ai_pane_wrapper(app, state ? ": Tee Collection Enabled" : ": Tee Collection Disabled");
    sync_toggle_ui_elements(app);
}

void cmd_toggle_autoreply(AppContext *app, const char *args) {
    const char *ptr = args;
    gboolean state = FALSE;

    if (ptr && *ptr == ' ') {
        ptr++;
    }

    if (!ptr || strlen(ptr) == 0) {
        write_to_ai_pane_wrapper(app,": Required parameter missing: ON, OFF, or STATUS");
        return;
    }

    if (strcmp(ptr, "on") == 0) {
        state = TRUE;
    } else if (strcmp(ptr, "off") == 0) {
        state = FALSE;
    } else if (strcmp(ptr, "status") == 0) {
        state = app->sys.autoreply_enabled;
        write_to_ai_pane_wrapper(app, state ? ": Auto Reply Enabled" : ": Auto Reply Disabled");
        sync_toggle_ui_elements(app);
        return;
    } else {
        GString *msg = g_string_new(": Unknown parameter parsed: ");
        g_string_append_printf(msg, "%s ", ptr);
        write_to_ai_pane_wrapper(app, msg->str);
        return;
    }

    app->sys.autoreply_enabled = state;
    write_to_ai_pane_wrapper(app, state ? ": Auto Reply Enabled" : ": Auto Reply Disabled");
    sync_toggle_ui_elements(app);
}

void cmd_toggle_autoretry(AppContext *app, const char *args) {
    const char *ptr = args;
    gboolean state = FALSE;

    if (ptr && *ptr == ' ') {
        ptr++;
    }

    if (!ptr || strlen(ptr) == 0) {
        write_to_ai_pane_wrapper(app,": Required parameter missing: ON, OFF, or STATUS");
        return;
    }

    if (strcmp(ptr, "on") == 0) {
        state = TRUE;
    } else if (strcmp(ptr, "off") == 0) {
        state = FALSE;
    } else if (strcmp(ptr, "status") == 0) {
        state = app->retry_config.is_enabled;
        write_to_ai_pane_wrapper(app, state ? ": Auto Retry Enabled" : ": Auto Retry Disabled");
        sync_toggle_ui_elements(app);
        return;
    } else {
        GString *msg = g_string_new(": Unknown parameter parsed: ");
        g_string_append_printf(msg, "%s ", ptr);
        write_to_ai_pane_wrapper(app, msg->str);
        return;
    }

    app->retry_config.is_enabled = state;
    write_to_ai_pane_wrapper(app, state ? ": Auto Retry Enabled" : ": Auto Retry Disabled");
    sync_toggle_ui_elements(app);
}

void cmd_toggle_autoexe(AppContext *app, const char *args) {
    const char *ptr = args;
    gboolean state = FALSE;

    if (ptr && *ptr == ' ') {
        ptr++;
    }

    if (!ptr || strlen(ptr) == 0) {
        write_to_ai_pane_wrapper(app,": Required parameter missing: ON, OFF, or STATUS");
        return;
    }

    if (strcmp(ptr, "on") == 0) {
        state = TRUE;
    } else if (strcmp(ptr, "off") == 0) {
        state = FALSE;
    } else if (strcmp(ptr, "status") == 0) {
        state = app->sys.auto_execute_enabled;
        write_to_ai_pane_wrapper(app, state ? ": Auto Execute Enabled" : ": Auto Execute Disabled");
        sync_toggle_ui_elements(app);
        return;
    } else {
        GString *msg = g_string_new(": Unknown parameter parsed: ");
        g_string_append_printf(msg, "%s ", ptr);
        write_to_ai_pane_wrapper(app, msg->str);
        return;
    }

    app->sys.auto_execute_enabled = state;
    write_to_ai_pane_wrapper(app, state ? ": Auto Execute Enabled" : ": Auto Execute Disabled");
    sync_toggle_ui_elements(app);
}


void cmd_toggle_idle(AppContext *app, const char *args) {
    if (!app) return;
    while (args && *args == ' ') args++;
    if (!args || !*args || strcmp(args, "status") == 0) {
        write_to_ai_pane_wrapper(app, app->idle.enabled ? ": Idle suspension enabled." : ": Idle suspension disabled.");
        sync_toggle_ui_elements(app);
        return;
    }
    if (strcmp(args, "on") == 0) app->idle.enabled = TRUE;
    else if (strcmp(args, "off") == 0) { app->idle.enabled = FALSE; if (app->idle.suspended) idle_resume(app); }
    else { write_to_ai_pane_wrapper(app, ": Required parameter: on, off, or status."); return; }
    app->idle.last_activity_us = g_get_monotonic_time();
    save_config(app);
    write_to_ai_pane_wrapper(app, app->idle.enabled ? ": Idle suspension enabled." : ": Idle suspension disabled.");
    sync_toggle_ui_elements(app);
}

void cmd_toggle_ratelimit(AppContext *app, const char *args) {
    const char *ptr = args;
    gboolean state = FALSE;

    if (ptr && *ptr == ' ') {
        ptr++;
    }

    if (!ptr || strlen(ptr) == 0) {
        write_to_ai_pane_wrapper(app,": Required parameter missing: ON, OFF, or STATUS");
        return;
    }

    if (strcmp(ptr, "on") == 0) {
        state = TRUE;
    } else if (strcmp(ptr, "off") == 0) {
        state = FALSE;
    } else if (strcmp(ptr, "status") == 0) {
        state = app->sys.ratelimit_enabled;
        write_to_ai_pane_wrapper(app, state ? ": Rate Limiting Enabled." : ": Rate Limiting Disabled.");
        sync_toggle_ui_elements(app);
        return;
    } else {
        GString *msg = g_string_new(": Unknown parameter parsed: ");
        g_string_append_printf(msg, "%s ", ptr);
        write_to_ai_pane_wrapper(app, msg->str);
        return;
    }

    app->sys.ratelimit_enabled = state;
    write_to_ai_pane_wrapper(app, state ? ": Rate Limiting Enabled." : ": Rate Limiting Disabled.");
    sync_toggle_ui_elements(app);
}

void cmd_toggle_smart_cache(AppContext *app, const char *args) {
    const char *ptr = args;
    gboolean state = FALSE;

    if (ptr && *ptr == ' ') {
        ptr++;
    }

    if (!ptr || strlen(ptr) == 0) {
        write_to_ai_pane_wrapper(app,": Required parameter missing: ON, OFF, or STATUS");
        return;
    }

    if (strcmp(ptr, "on") == 0) {
        state = TRUE;
    } else if (strcmp(ptr, "off") == 0) {
        state = FALSE;
    } else if (strcmp(ptr, "status") == 0) {
        state = app->sys.smart_cache_enabled;
        write_to_ai_pane_wrapper(app, state ? ": Smart Cache Enabled." : ": Smart Cache Disabled.");
        sync_toggle_ui_elements(app);
        return;
    } else {
        GString *msg = g_string_new(": Unknown parameter parsed: ");
        g_string_append_printf(msg, "%s ", ptr);
        write_to_ai_pane_wrapper(app, msg->str);
        return;
    }

    app->sys.smart_cache_enabled = state;
    write_to_ai_pane_wrapper(app, state ? ": Smart Cache Enabled." : ": Smart Cache Disabled.");
    sync_toggle_ui_elements(app);
}

void cmd_toggle_noise_filter(AppContext *app, const char *args) {
    const char *ptr = args;
    gboolean state = FALSE;

    if (ptr && *ptr == ' ') {
        ptr++;
    }

    if (!ptr || strlen(ptr) == 0) {
        write_to_ai_pane_wrapper(app,": required parameter missing: ON, OFF, or STATUS");
        return;
    }

    if (strcmp(ptr, "on") == 0) {
        state = TRUE;
    } else if (strcmp(ptr, "off") == 0) {
        state = FALSE;
    } else if (strcmp(ptr, "status") == 0) {
        state = app->sys.noise_filter_enabled;
        write_to_ai_pane_wrapper(app, state ? ": Noise Block Enabled." : ": Noise Block Disabled.");
        sync_toggle_ui_elements(app);
        return;
    } else {
        GString *msg = g_string_new(": Unknown parameter parsed: ");
        g_string_append_printf(msg, "%s ", ptr);
        write_to_ai_pane_wrapper(app, msg->str);
        return;
    }

    app->sys.noise_filter_enabled = state;
    write_to_ai_pane_wrapper(app, state ? ": Noise Block Enabled." : ": Noise Block Disabled.");
    sync_toggle_ui_elements(app);
    noise_filter_load_from_db(app);
}

void cmd_toggle_xml_tagging(AppContext *app, const char *args) {
    const char *ptr = args;
    gboolean state = FALSE;

    if (ptr && *ptr == ' ') {
        ptr++;
    }

    if (!ptr || strlen(ptr) == 0) {
        write_to_ai_pane_wrapper(app,": required parameter missing: ON, OFF, or STATUS");
        return;
    }

    if (strcmp(ptr, "on") == 0) {
        state = TRUE;
    } else if (strcmp(ptr, "off") == 0) {
        state = FALSE;
    } else if (strcmp(ptr, "status") == 0) {
        state = app->xml.tagging_enabled;
        write_to_ai_pane_wrapper(app, state ? ": XML Payload Tagging Enabled." : ": XML Payload Tagging Disabled.");
        sync_toggle_ui_elements(app);
        return;
    } else {
        GString *msg = g_string_new(": Unknown parameter parsed: ");
        g_string_append_printf(msg, "%s ", ptr);
        write_to_ai_pane_wrapper(app, msg->str);
        return;
    }

    app->xml.tagging_enabled = state;
    write_to_ai_pane_wrapper(app, state ? ": XML Payload Tagging Enabled." : ": XML Payload Tagging Disabled.");
    sync_toggle_ui_elements(app);
    noise_filter_load_from_db(app);
}

void cmd_toggle_debug_color(AppContext *app, const char *args) {
    const char *ptr = args;
    gboolean state = FALSE;

    if (ptr && *ptr == ' ') {
        ptr++;
    }

    if (!ptr || strlen(ptr) == 0) {
        write_to_ai_pane_wrapper(app,": Required parameter missing: ON, OFF, or STATUS");
        return;
    }

    if (strcmp(ptr, "on") == 0) {
        state = TRUE;
    } else if (strcmp(ptr, "off") == 0) {
        state = FALSE;
    } else if (strcmp(ptr, "status") == 0) {
        state = app->sys.debug_color;
        write_to_ai_pane_wrapper(app, state ? ": Colorized debug text Enabled." : ": Colorized debug text Disabled.");
        sync_toggle_ui_elements(app);
        return;
    } else {
        GString *msg = g_string_new(": Unknown parameter parsed: ");
        g_string_append_printf(msg, "%s ", ptr);
        write_to_ai_pane_wrapper(app, msg->str);
        return;
    }

    app->sys.debug_color = state;
    write_to_ai_pane_wrapper(app, state ? ": Colorized debug text Enabled." : ": Colorized debug text Disabled.");
    init_colors(app);
    sync_toggle_ui_elements(app);
}

// ================= End of Toggle ON / OFF functions  ======================

void handle_extended_help(AppContext *app, const char *args) {
    write_to_ai_pane(app, "[ Extended Help System ]\n", get_help_text(), "cmd_tag", "cmd_tag");
}

void cmd_noise_add(AppContext *app, const char *args) {
    const char *ptr = args;

    // Skip the leading separator space if it exists
    if (ptr && *ptr == ' ') {
        ptr++;
    }

    if (!ptr || strlen(ptr) == 0) {
        write_to_ai_pane_wrapper(app, ": Error: You must provide a text pattern to filter.");
        return;
    }

    // Invoke our database/cache entry function
    noise_filter_add(app, ptr);

    char *msg = g_strdup_printf(": Success: Pattern '%s' added to noise filters.", ptr);
    write_to_ai_pane_wrapper(app, msg);
    noise_filter_load_from_db(app);
    g_free(msg);
}

void cmd_noise_list(AppContext *app, const char *args) {
    // We ignore 'args' because listing doesn't require extra parameters
    noise_filter_list(app);
}

void cmd_noise_delete(AppContext *app, const char *args) {
    // Placeholder stub until announced
    write_to_ai_pane_wrapper(app, ": System: 'noise delete' function is to be announced as of yet.");
    noise_filter_load_from_db(app);
}

void cmd_noisefilter_reload_wrapper(AppContext *app, const char *args) {
    noise_filter_load_from_db(app);
    write_to_ai_pane(app, "System: ", "Reloaded noise filters from database into running cache", "ai_tag", "cmd_tag");
}

void dispatch_command_to_pane(AppContext *app, int target_pane_id, const char *cmd) {
    if (!app || !cmd) return;

    GtkWidget *term_widget = NULL;

    if (app->gui.notebook && target_pane_id >= 0) {
        term_widget = gtk_notebook_get_nth_page(GTK_NOTEBOOK(app->gui.notebook), target_pane_id);
    }

    if (!term_widget) {
        term_widget = app->ui.vterm ? app->ui.vterm : app->gui.terminal_view;
    }

    if (term_widget && VTE_IS_TERMINAL(term_widget)) {
        vte_terminal_feed_child(VTE_TERMINAL(term_widget), cmd, -1);
        vte_terminal_feed_child(VTE_TERMINAL(term_widget), "\n", 1);
    }
}

