// part of aiterm project
// menu.c
// Function for handling GUI Menu events, toggles, and AI Retry settings
// By: Peter Talbott
// Assisted by: Gemini
// August 2026

#include <vte/vte.h>
#include <mariadb/mysql.h>
#include <gtk/gtk.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include "menu.h"
#include "commands.h"
#include "gui.h"
#include "update.h"
#include "help.h"
#include "utils.h"
#include "terminal.h"
#include "tee_handler.h"
#include "toggles.h"
#include "config.h"
#include "status.h"
#include "ai_retry.h"
#include "history_manager_gui.h"
#include "noise_filter_manager_gui.h"
#include "policy_manager_gui.h"
#include "session_manager_gui.h"
#include "host_analysis_gui.h"
#include "host_trends_gui.h"
#include "host_health.h"
#include "host_analysis.h"
#include "provider_manager_gui.h"
#include "print.h"
#include "export.h"
#include "provider_keys.h"
#include "file_upload.h"

// Memory clean up helper for signal hooks
void free_menu_data(gpointer data, GClosure *closure) {
    MenuCommandData *mdata = (MenuCommandData *)data;
    if (mdata) {
        g_free(mdata->cmd_base);
        g_free(mdata);
    }
}

// Modal dialog generator to fetch runtime parameters for specialized commands
char* prompt_for_argument(GtkWindow *parent, char *action_title, char *placeholder) {
    GtkWidget *dialog = gtk_dialog_new_with_buttons(
        action_title,
        parent,
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "_Cancel", GTK_RESPONSE_CANCEL,
        "_Execute", GTK_RESPONSE_OK,
        NULL
    );

    GtkWidget *content_area = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    GtkWidget *label = gtk_label_new(placeholder);
    GtkWidget *entry = gtk_entry_new();

    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_box_pack_start(GTK_BOX(content_area), label, FALSE, FALSE, 8);
    gtk_box_pack_start(GTK_BOX(content_area), entry, FALSE, FALSE, 8);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_OK);

    gtk_widget_show_all(dialog);

    char *result = NULL;
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_OK) {
        const char *text = gtk_entry_get_text(GTK_ENTRY(entry));
        if (text && strlen(text) > 0) {
            result = g_strdup(text);
        }
    }

    gtk_widget_destroy(dialog);
    return result;
}

// --- Menu Callbacks ---

static void on_menu_upload_activate(GtkMenuItem *item, gpointer data) {
    (void)item;
    file_upload_show_chooser((AppContext *)data);
}

void on_print_activate(GtkMenuItem *item, gpointer user_data) {
    AppContext *app = (AppContext *)user_data;
    print_session(app);
}

void on_export_activate(GtkMenuItem *item, gpointer user_data) {
    AppContext *app = (AppContext *)user_data;
    export_session(app);
}

void on_menu_history_manager_activate(GtkMenuItem *menuitem, gpointer user_data) {
    AppContext *app = (AppContext *)user_data;
    open_history_manager_window(app);
}

void on_menu_noise_filter_manager_activate(GtkMenuItem *menuitem, gpointer user_data) {
    AppContext *app = (AppContext *)user_data;
    open_noise_filter_manager_window(app);
}

void on_menu_policy_manager_activate(GtkMenuItem *menuitem, gpointer user_data) {
    AppContext *app = (AppContext *)user_data;
    open_policy_manager_window(app);
}

void on_menu_provider_manager_activate(GtkMenuItem *menuitem, gpointer user_data) {
    AppContext *app = (AppContext *)user_data;
    open_provider_manager_window(app);
}

void on_menu_snmp_manager_activate(GtkMenuItem *menuitem, gpointer user_data) {
    AppContext *app = (AppContext *)user_data;
    cmd_snmp_manager_wrapper(app, NULL);
}

void on_clear(GtkWidget *widget, gpointer data) {
    AppContext *app = (AppContext *)data;
    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(app->gui.gemini_view));
    gtk_text_buffer_set_text(buf, "", -1);
}

void on_menu_exit(GtkWidget *widget, gpointer data) {
    gtk_main_quit();
}

void on_provider_api_keys(GtkWidget *widget, gpointer data) {
    AppContext *app = (AppContext *)data;
    provider_keys_show(app);
}


void on_help(GtkWidget *widget, gpointer data) {
    AppContext *app = (AppContext *)data;
    write_to_ai_pane(app, "[ Help System ]\n", get_help_text(), "cmd_tag", "cmd_tag");
}

void on_about(GtkWidget *widget, gpointer data) {
    AppContext *app = (AppContext *)data;
    write_to_ai_pane(app, "[ Version Info ]\n", get_version_info(), "cmd_tag", "cmd_tag");
}

void on_copy(GtkWidget *widget, gpointer data) {
    AppContext *app = (AppContext *)data;
    vte_terminal_copy_clipboard_format(VTE_TERMINAL(app->gui.terminal_view), VTE_FORMAT_TEXT);
}

void on_paste(GtkWidget *widget, gpointer data) {
    AppContext *app = (AppContext *)data;
    vte_terminal_paste_clipboard(VTE_TERMINAL(app->gui.terminal_view));
}

void on_show_status_activate(GtkMenuItem *item, gpointer user_data) {
    AppContext *app = (AppContext *)user_data;
    if (app) {
        display_status(app);
    }
}

void on_toggle_load_from_session(GtkCheckMenuItem *checkmenuitem, gpointer user_data) {
    AppContext *app = (AppContext *)user_data;
    if (!app) return;

    app->sys.load_from_session = gtk_check_menu_item_get_active(checkmenuitem);
    DEBUG_PRINT("[ DEBUG ]: Toggled load_from_session: %d\n", app->sys.load_from_session);

    // Sync state back to MariaDB
    session_sync_booleans_to_db(app);
}

// AI Retry Options Callbacks
void on_toggle_ai_retry_toggled(GtkCheckMenuItem *item, gpointer user_data) {
    AppContext *app = (AppContext *)user_data;
    if (!app) return;

    // Read the explicit active state straight from the GTK widget
    gboolean is_active = gtk_check_menu_item_get_active(item);

    // Prevent redundant execution if state hasn't actually changed
    if (app->retry_config.is_enabled == is_active) {
        return;
    }

    // Update config
    app->retry_config.is_enabled = is_active;

    // Optional: Keep active tab settings updated if tab state tracks retry
    guint current_page = gtk_notebook_get_current_page(GTK_NOTEBOOK(app->ui.notebook));
    if (current_page < MAX_TABS) {
        app->tabs[current_page].is_active = is_active;
    }

    // Output feedback to AI pane
    write_to_ai_pane_wrapper(app, is_active ? ": AI Retry Enabled." : ": AI Retry Disabled.");
}

static void on_set_max_retries_activate(GtkMenuItem *item, gpointer user_data) {
    AppContext *app = (AppContext *)user_data;
    if (!app) return;

    GtkWidget *dialog = gtk_dialog_new_with_buttons(
        "Set AI Max Retries",
        GTK_WINDOW(app->gui.window),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "_Cancel", GTK_RESPONSE_CANCEL,
        "_OK", GTK_RESPONSE_ACCEPT,
        NULL
    );

    GtkWidget *content_area = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    GtkWidget *label = gtk_label_new("Enter maximum retry attempts (1-10):");
    GtkWidget *spin_btn = gtk_spin_button_new_with_range(1, 10, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin_btn), app->retry_config.max_retries);

    gtk_box_pack_start(GTK_BOX(content_area), label, FALSE, FALSE, 5);
    gtk_box_pack_start(GTK_BOX(content_area), spin_btn, FALSE, FALSE, 5);
    gtk_widget_show_all(dialog);

    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        int new_val = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(spin_btn));
        app->retry_config.max_retries = new_val;
        app->retry_state.config.max_retries = new_val;
        DEBUG_PRINT("[ DEBUG ]: [MENU] AI Max Retries set to: %d\n", new_val);
        save_config(app);
    }

    gtk_widget_destroy(dialog);
}

static void on_set_retry_delay_activate(GtkMenuItem *item, gpointer user_data) {
    AppContext *app = (AppContext *)user_data;
    if (!app) return;

    GtkWidget *dialog = gtk_dialog_new_with_buttons(
        "Set AI Retry Delay",
        GTK_WINDOW(app->gui.window),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "_Cancel", GTK_RESPONSE_CANCEL,
        "_OK", GTK_RESPONSE_ACCEPT,
        NULL
    );

    GtkWidget *content_area = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    GtkWidget *label = gtk_label_new("Enter retry delay interval in seconds (1-60):");
    GtkWidget *spin_btn = gtk_spin_button_new_with_range(1, 60, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin_btn), app->retry_config.delay_sec);

    gtk_box_pack_start(GTK_BOX(content_area), label, FALSE, FALSE, 5);
    gtk_box_pack_start(GTK_BOX(content_area), spin_btn, FALSE, FALSE, 5);
    gtk_widget_show_all(dialog);

    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        int new_val = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(spin_btn));
        app->retry_config.delay_sec = new_val;
        app->retry_state.config.delay_sec = new_val;
        DEBUG_PRINT("[ DEBUG ]: [MENU] AI Retry Delay set to: %d sec\n", new_val);
        save_config(app);
    }

    gtk_widget_destroy(dialog);
}

// Forward declarations for mutual dependency blocking
void on_tee_toggle(GtkWidget *widget, gpointer data) {
    AppContext *app = (AppContext *)data;
    app->sys.tee_enabled = gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(widget));

    // LOGIC: If Tee goes OFF, Autoreply MUST go OFF
    if (!app->sys.tee_enabled && app->sys.autoreply_enabled) {
        app->sys.autoreply_enabled = FALSE;
        if (app->gui.autoreply_menu_item) {
            g_signal_handlers_block_by_func(app->gui.autoreply_menu_item, on_autoreply_toggle, app);
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(app->gui.autoreply_menu_item), FALSE);
            g_signal_handlers_unblock_by_func(app->gui.autoreply_menu_item, on_autoreply_toggle, app);
        }
    }
    write_to_ai_pane(app, "System: ", app->sys.tee_enabled ? "Tee Mode ENABLED" : "Tee & Autoreply DISABLED", "cmd_tag", "cmd_tag");
}

void on_autoreply_toggle(GtkWidget *widget, gpointer data) {
    AppContext *app = (AppContext *)data;
    app->sys.autoreply_enabled = gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(widget));

    // LOGIC: If Autoreply goes ON, Tee MUST go ON
    if (app->sys.autoreply_enabled && !app->sys.tee_enabled) {
        app->sys.tee_enabled = TRUE;
        if (app->gui.tee_menu_item) {
            g_signal_handlers_block_by_func(app->gui.tee_menu_item, on_tee_toggle, app);
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(app->gui.tee_menu_item), TRUE);
            g_signal_handlers_unblock_by_func(app->gui.tee_menu_item, on_tee_toggle, app);
        }
    }
    write_to_ai_pane(app, "System: ", app->sys.autoreply_enabled ? "Autoreply & Tee ENABLED" : "Autoreply DISABLED", "cmd_tag", "cmd_tag");
}

// --- Visual Preferences Callbacks ---
void on_transparency_changed(GtkRange *range, gpointer data) {
    AppContext *app = (AppContext *)data;
    app->gui.transparency = gtk_range_get_value(range);
    apply_visual_settings(app);
}

void on_ai_transparency_changed(GtkRange *range, gpointer data) {
    AppContext *app = (AppContext *)data;
    app->gui.ai_transparency = gtk_range_get_value(range);
    apply_visual_settings(app);
}

void on_terminal_font_set(GtkFontButton *btn, gpointer data) {
    AppContext *app = (AppContext *)data;
    if (app->gui.terminal_font) free(app->gui.terminal_font);
    app->gui.terminal_font = strdup(gtk_font_chooser_get_font(GTK_FONT_CHOOSER(btn)));
    apply_visual_settings(app);
}

void on_ai_font_set(GtkFontButton *btn, gpointer data) {
    AppContext *app = (AppContext *)data;
    if (app->gui.ai_font) free(app->gui.ai_font);
    app->gui.ai_font = strdup(gtk_font_chooser_get_font(GTK_FONT_CHOOSER(btn)));
    apply_visual_settings(app);
}

static void on_idle_timeout_changed(GtkRange *range, gpointer data) {
    AppContext *app = (AppContext *)data;
    if (app) idle_set_timeout_minutes(app, (guint)gtk_range_get_value(range));
}

static void on_preferences_response(GtkDialog *dialog, gint response_id, gpointer data) {
    AppContext *app = (AppContext *)data;

    if (response_id == GTK_RESPONSE_ACCEPT) {
        save_config(app);
    }
    gtk_widget_destroy(GTK_WIDGET(dialog));
}

void on_preferences(GtkWidget *widget, gpointer data) {
    AppContext *app = (AppContext *)data;

    GtkWidget *dialog = gtk_dialog_new_with_buttons("Preferences", 
                                                  GTK_WINDOW(app->gui.window),
                                                  GTK_DIALOG_DESTROY_WITH_PARENT,
                                                  "Save", GTK_RESPONSE_ACCEPT,
                                                  "Close", GTK_RESPONSE_CLOSE, 
                                                  NULL);

    GtkStyleContext *dialog_context = gtk_widget_get_style_context(dialog);
    gtk_style_context_add_class(dialog_context, "session-dialog");

    GtkWidget *content_area = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    GtkStyleContext *content_context = gtk_widget_get_style_context(content_area);
    gtk_style_context_add_class(content_context, "session-dialog");

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    GtkStyleContext *vbox_context = gtk_widget_get_style_context(vbox);
    gtk_style_context_add_class(vbox_context, "session-dialog");

    gtk_container_set_border_width(GTK_CONTAINER(vbox), 15);
    gtk_box_pack_start(GTK_BOX(content_area), vbox, TRUE, TRUE, 0);

    gtk_box_pack_start(GTK_BOX(vbox), gtk_label_new("Terminal Transparency:"), FALSE, FALSE, 0);
    GtkWidget *s1 = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0.1, 1.0, 0.05);
    gtk_range_set_value(GTK_RANGE(s1), app->gui.transparency);
    gtk_box_pack_start(GTK_BOX(vbox), s1, FALSE, FALSE, 0);
    g_signal_connect(s1, "value-changed", G_CALLBACK(on_transparency_changed), app);

    gtk_box_pack_start(GTK_BOX(vbox), gtk_label_new("AI Pane Transparency:"), FALSE, FALSE, 0);
    GtkWidget *s2 = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0.1, 1.0, 0.05);
    gtk_range_set_value(GTK_RANGE(s2), app->gui.ai_transparency);
    gtk_box_pack_start(GTK_BOX(vbox), s2, FALSE, FALSE, 0);
    g_signal_connect(s2, "value-changed", G_CALLBACK(on_ai_transparency_changed), app);

    /* Keep both transparency controls adjacent, with idle timeout below them. */
    gtk_box_pack_start(GTK_BOX(vbox), gtk_label_new("Idle Suspension Timeout (minutes, 0 = disabled):"), FALSE, FALSE, 0);
    GtkWidget *idle_scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 120, 1);
    gtk_scale_set_digits(GTK_SCALE(idle_scale), 0);
    gtk_scale_set_value_pos(GTK_SCALE(idle_scale), GTK_POS_RIGHT);
    gtk_range_set_value(GTK_RANGE(idle_scale), idle_get_timeout_minutes(app));
    gtk_box_pack_start(GTK_BOX(vbox), idle_scale, FALSE, FALSE, 0);
    g_signal_connect(idle_scale, "value-changed", G_CALLBACK(on_idle_timeout_changed), app);

    gtk_box_pack_start(GTK_BOX(vbox), gtk_label_new("Terminal Font:"), FALSE, FALSE, 0);
    GtkWidget *f1 = gtk_font_button_new_with_font(app->gui.terminal_font);
    gtk_box_pack_start(GTK_BOX(vbox), f1, FALSE, FALSE, 0);
    g_signal_connect(f1, "font-set", G_CALLBACK(on_terminal_font_set), app);

    gtk_box_pack_start(GTK_BOX(vbox), gtk_label_new("AI Pane Font:"), FALSE, FALSE, 0);
    GtkWidget *f2 = gtk_font_button_new_with_font(app->gui.ai_font);
    gtk_box_pack_start(GTK_BOX(vbox), f2, FALSE, FALSE, 0);
    g_signal_connect(f2, "font-set", G_CALLBACK(on_ai_font_set), app);

    g_signal_connect(dialog, "response", G_CALLBACK(on_preferences_response), app);
    gtk_widget_show_all(dialog);
}

void on_tee_flush(GtkWidget *widget, gpointer data) {
    AppContext *app = (AppContext *)data;
    tee_flush_timed(app);
    write_to_ai_pane(app, "System: ", "Tee buffer manual flush triggered.", "cmd_tag", "cmd_tag");
}

// Unified menu action handler routing commands back into the main engine pipeline
void on_menu_command_clicked(GtkMenuItem *menuitem, gpointer user_data) {
    MenuCommandData *data = (MenuCommandData *)user_data;
    AppContext *app = data->app;

    if (data->requires_arg) {
        char *prompt_msg = g_strdup_printf("Provide parameters for: /%s", data->cmd_base);
        char *arg = prompt_for_argument(GTK_WINDOW(app->gui.window), data->cmd_base, prompt_msg);
        g_free(prompt_msg);

        if (arg) {
            char *full_cmd = g_strdup_printf("%s %s", data->cmd_base, arg);
            execute_command(app, full_cmd);
            g_free(full_cmd);
            g_free(arg);
        }
    } else {
        execute_command(app, data->cmd_base);
    }
}

// Core abstract factory helper to map items safely into target submenus
void append_ai_action(GtkWidget *menu, const char *label, const char *cmd, gboolean requires_arg, AppContext *app) {
    GtkWidget *item = gtk_menu_item_new_with_label(label);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);

    MenuCommandData *data = g_new0(MenuCommandData, 1);
    data->app = app;
    data->cmd_base = g_strdup(cmd);
    data->requires_arg = requires_arg;

    g_signal_connect_data(item, "activate", G_CALLBACK(on_menu_command_clicked), data, (GClosureNotify)free_menu_data, 0);
}

// --- Toggle UI Synchronization ---
void sync_toggle_ui_elements(AppContext *app) {
    if (!app) return;

    if (app->ui.toggle_autoreply) {
        g_signal_handlers_block_by_func(app->ui.toggle_autoreply, G_CALLBACK(on_menu_toggle_item_toggled), app);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(app->ui.toggle_autoreply), app->sys.autoreply_enabled);
        g_signal_handlers_unblock_by_func(app->ui.toggle_autoreply, G_CALLBACK(on_menu_toggle_item_toggled), app);
    }

    if (app->ui.toggle_autoexe) {
        g_signal_handlers_block_by_func(app->ui.toggle_autoexe, G_CALLBACK(on_menu_toggle_item_toggled), app);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(app->ui.toggle_autoexe), app->sys.auto_execute_enabled);
        g_signal_handlers_unblock_by_func(app->ui.toggle_autoexe, G_CALLBACK(on_menu_toggle_item_toggled), app);
    }

    if (app->ui.toggle_tee) {
        g_signal_handlers_block_by_func(app->ui.toggle_tee, G_CALLBACK(on_menu_toggle_item_toggled), app);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(app->ui.toggle_tee), app->sys.tee_enabled);
        g_signal_handlers_unblock_by_func(app->ui.toggle_tee, G_CALLBACK(on_menu_toggle_item_toggled), app);
    }

    if (app->ui.toggle_noise_filter) {
        g_signal_handlers_block_by_func(app->ui.toggle_noise_filter, G_CALLBACK(on_menu_toggle_item_toggled), app);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(app->ui.toggle_noise_filter), app->sys.noise_filter_enabled);
        g_signal_handlers_unblock_by_func(app->ui.toggle_noise_filter, G_CALLBACK(on_menu_toggle_item_toggled), app);
    }

    if (app->ui.toggle_smart_cache) {
        g_signal_handlers_block_by_func(app->ui.toggle_smart_cache, G_CALLBACK(on_menu_toggle_item_toggled), app);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(app->ui.toggle_smart_cache), app->sys.smart_cache_enabled);
        g_signal_handlers_unblock_by_func(app->ui.toggle_smart_cache, G_CALLBACK(on_menu_toggle_item_toggled), app);
    }

    if (app->ui.toggle_ratelimit) {
        g_signal_handlers_block_by_func(app->ui.toggle_ratelimit, G_CALLBACK(on_menu_toggle_item_toggled), app);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(app->ui.toggle_ratelimit), app->sys.ratelimit_enabled);
        g_signal_handlers_unblock_by_func(app->ui.toggle_ratelimit, G_CALLBACK(on_menu_toggle_item_toggled), app);
    }

    if (app->ui.toggle_debug) {
        g_signal_handlers_block_by_func(app->ui.toggle_debug, G_CALLBACK(on_menu_toggle_item_toggled), app);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(app->ui.toggle_debug), app->sys.debug_mode);
        g_signal_handlers_unblock_by_func(app->ui.toggle_debug, G_CALLBACK(on_menu_toggle_item_toggled), app);
    }

    if (app->ui.toggle_idle) {
        // setup_menu_toggle() connects on_menu_toggle_item_toggled with NULL user
        // data, and g_signal_handlers_block_by_func() matches on func AND data,
        // so NULL must be passed here or the block silently matches nothing and
        // set_active() re-dispatches "idle on|off" through the command pipeline.
        g_signal_handlers_block_by_func(app->ui.toggle_idle, G_CALLBACK(on_menu_toggle_item_toggled), NULL);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(app->ui.toggle_idle), app->idle.enabled);
        g_signal_handlers_unblock_by_func(app->ui.toggle_idle, G_CALLBACK(on_menu_toggle_item_toggled), NULL);
    }

    if (app->ui.toggle_snmp_payload) {
        g_signal_handlers_block_by_func(app->ui.toggle_snmp_payload, G_CALLBACK(on_menu_toggle_item_toggled), NULL);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(app->ui.toggle_snmp_payload), app->SnmpContext.enable_gemini_feed);
        g_signal_handlers_unblock_by_func(app->ui.toggle_snmp_payload, G_CALLBACK(on_menu_toggle_item_toggled), NULL);
    }

    if (app->ui.toggle_host_analysis) {
        g_signal_handlers_block_by_func(app->ui.toggle_host_analysis, G_CALLBACK(on_menu_toggle_item_toggled), NULL);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(app->ui.toggle_host_analysis), host_analysis_is_enabled(app));
        g_signal_handlers_unblock_by_func(app->ui.toggle_host_analysis, G_CALLBACK(on_menu_toggle_item_toggled), NULL);
    }

    if (app->ui.toggle_snmp_ticker) {
        g_signal_handlers_block_by_func(app->ui.toggle_snmp_ticker, G_CALLBACK(on_menu_toggle_item_toggled), NULL);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(app->ui.toggle_snmp_ticker), app->sys.snmp_ticker_enabled);
        g_signal_handlers_unblock_by_func(app->ui.toggle_snmp_ticker, G_CALLBACK(on_menu_toggle_item_toggled), NULL);
    }

    if (app->ui.toggle_xml_payload_tagging) {
        g_signal_handlers_block_by_func(app->ui.toggle_xml_payload_tagging, G_CALLBACK(on_menu_toggle_item_toggled), app);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(app->ui.toggle_xml_payload_tagging), app->xml.tagging_enabled);
        g_signal_handlers_unblock_by_func(app->ui.toggle_xml_payload_tagging, G_CALLBACK(on_menu_toggle_item_toggled), app);
    }

    if (app->ui.toggle_session_write_global) {
        g_signal_handlers_block_by_func(app->ui.toggle_session_write_global, G_CALLBACK(on_menu_toggle_item_toggled), app);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(app->ui.toggle_session_write_global), app->session.write_to_global);
        g_signal_handlers_unblock_by_func(app->ui.toggle_session_write_global, G_CALLBACK(on_menu_toggle_item_toggled), app);
    }

    if (app->ui.toggle_session_read_global) {
        g_signal_handlers_block_by_func(app->ui.toggle_session_read_global, G_CALLBACK(on_menu_toggle_item_toggled), app);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(app->ui.toggle_session_read_global), app->session.read_from_global);
        g_signal_handlers_unblock_by_func(app->ui.toggle_session_read_global, G_CALLBACK(on_menu_toggle_item_toggled), app);
    }

    if (app->ui.toggle_session_config) {
        g_signal_handlers_block_by_func(app->ui.toggle_session_config, G_CALLBACK(on_menu_toggle_item_toggled), app);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(app->ui.toggle_session_config), app->sys.load_from_session);
        g_signal_handlers_unblock_by_func(app->ui.toggle_session_config, G_CALLBACK(on_menu_toggle_item_toggled), app);
    }

    if (app->gui.window && G_IS_OBJECT(app->gui.window)) {
        GtkWidget *retry_item = GTK_WIDGET(g_object_get_data(G_OBJECT(app->gui.window), "retry_toggle_menu_item"));
        if (retry_item) {
            g_signal_handlers_block_by_func(retry_item, G_CALLBACK(on_toggle_ai_retry_toggled), app);
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(retry_item), app->retry_config.is_enabled);
            g_signal_handlers_unblock_by_func(retry_item, G_CALLBACK(on_toggle_ai_retry_toggled), app);
        }
    }
}

void on_notebook_switch_page(GtkNotebook *notebook, GtkWidget *page, guint page_num, gpointer user_data) {
    AppContext *app = (AppContext *)user_data;
    if (page_num >= MAX_TABS) return;

    TabSettings *active_tab = &app->tabs[page_num];
    if (!active_tab->is_active) return;

    // 1. Update Active Session UUID
    pthread_mutex_lock(&app->access.session_mutex);
    if (app->session.session_uuid) g_free(app->session.session_uuid);
    app->session.session_uuid = g_strdup(active_tab->session_uuid);
    pthread_mutex_unlock(&app->access.session_mutex);

    // 2. Load tab's flags into global app->sys for active execution
    app->sys.debug_mode            = active_tab->enable_debug;
    app->sys.tee_enabled           = active_tab->enable_tee;
    app->sys.autoreply_enabled     = active_tab->enable_autoreply;
    app->sys.auto_execute_enabled  = active_tab->enable_autoexe;
    app->sys.noise_filter_enabled  = active_tab->enable_noise_filter;
    app->sys.smart_cache_enabled   = active_tab->enable_smart_cache;
    app->sys.ratelimit_enabled     = active_tab->enable_ratelimit;
    app->sys.session_write_global  = active_tab->enable_session_write_global;
    app->sys.session_read_global   = active_tab->enable_session_read_global;
    app->sys.snmp_ticker_enabled   = active_tab->enable_snmp_ticker;
    app->sys.xml_payload_tagging_enabled = active_tab->enable_xml_payload_tagging;

    // 3. Update GTK menu check items to match active tab state
    update_menu_toggles_from_app(app);

    DEBUG_PRINT("[ DEBUG ]: Switched to Tab %d (Session: %s)\n", page_num, active_tab->session_uuid);
}


void on_menu_rename_tab(GtkMenuItem *item, gpointer data) {
    AppContext *app = (AppContext *)data;
    if (!app) return;

    /* TODO: Implement tab rename dialog */
}

void on_menu_close_tab(GtkMenuItem *item, gpointer data) {
    AppContext *app = (AppContext *)data;
    if (!app) return;

    if (app->gui.notebook) {
        gint current_page = gtk_notebook_get_current_page(GTK_NOTEBOOK(app->gui.notebook));
        if (current_page != -1) {
            gtk_notebook_remove_page(GTK_NOTEBOOK(app->gui.notebook), current_page);
        }
    }
}

void export_to_console(AppContext *app) {
    if (!app || !app->gui.terminal_view) return;

    GtkFileChooserNative *native = gtk_file_chooser_native_new(
        "Export Console Output",
        GTK_WINDOW(app->gui.window),
        GTK_FILE_CHOOSER_ACTION_SAVE,
        "_Save",
        "_Cancel"
    );

    if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(native)) == GTK_RESPONSE_ACCEPT) {
        char *filename = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(native));
        
        // Example: Dumping terminal/tee accumulator context to file
        FILE *fp = fopen(filename, "w");
        if (fp) {
            if (app->aiterm_runtime.tee_accumulator) {
                fputs(app->aiterm_runtime.tee_accumulator->str, fp);
            }
            fclose(fp);
            g_print("[INFO]: Exported console output to %s\n", filename);
        }
        g_free(filename);
    }
    g_object_unref(native);
}

/* File -> Export -> AI */
void export_to_ai(AppContext *app) {
    if (!app || !app->gui.gemini_view) return;

    GtkFileChooserNative *native = gtk_file_chooser_native_new(
        "Export AI Conversation Context",
        GTK_WINDOW(app->gui.window),
        GTK_FILE_CHOOSER_ACTION_SAVE,
        "_Save",
        "_Cancel"
    );

    if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(native)) == GTK_RESPONSE_ACCEPT) {
        char *filename = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(native));

        GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(app->gui.gemini_view));
        GtkTextIter start, end;
        gtk_text_buffer_get_bounds(buffer, &start, &end);
        char *text = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);

        FILE *fp = fopen(filename, "w");
        if (fp) {
            fputs(text, fp);
            fclose(fp);
            g_print("[INFO]: Exported AI context to %s\n", filename);
        }
        g_free(text);
        g_free(filename);
    }
    g_object_unref(native);
}

/* Helper for GTK Print operation drawing */
static void draw_page_cb(GtkPrintOperation *operation, GtkPrintContext *context, gint page_nr, gpointer user_data) {
    char *text = (char *)user_data;
    cairo_t *cr = gtk_print_context_get_cairo_context(context);

    cairo_set_source_rgb(cr, 0, 0, 0);
    cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.0);

    cairo_move_to(cr, 50, 50);
    cairo_show_text(cr, text);
}

/* File -> Print */
void print_ai_pane(AppContext *app) {
    if (!app || !app->gui.gemini_view) return;

    GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(app->gui.gemini_view));
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(buffer, &start, &end);
    char *text = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);

    GtkPrintOperation *print_op = gtk_print_operation_new();
    gtk_print_operation_set_n_pages(print_op, 1);

    g_signal_connect(print_op, "draw-page", G_CALLBACK(draw_page_cb), text);

    GtkPrintOperationResult res = gtk_print_operation_run(
        print_op, 
        GTK_PRINT_OPERATION_ACTION_PRINT_DIALOG, 
        GTK_WINDOW(app->gui.window), 
        NULL
    );

    if (res == GTK_PRINT_OPERATION_RESULT_ERROR) {
        g_printerr("[ERROR]: Print Operation Failed\n");
    }

    g_object_unref(print_op);
    g_free(text);
}

// --- Menu Builder ---

GtkWidget* create_menu_bar(AppContext *app) {
    GtkWidget *menu_bar = gtk_menu_bar_new();

    // File Menu
    GtkWidget *file_menu = gtk_menu_new();
    GtkWidget *file_item = gtk_menu_item_new_with_label("File");
    GtkWidget *status_item = gtk_menu_item_new_with_label("System Status");
    GtkWidget *upload_item = gtk_menu_item_new_with_label("Analyze File…");
    g_signal_connect(upload_item, "activate", G_CALLBACK(on_menu_upload_activate), app);
    GtkWidget *clear_item = gtk_menu_item_new_with_label("Clear AI History");
    GtkWidget *print_item  = gtk_menu_item_new_with_label("Print…");
    GtkWidget *export_item = gtk_menu_item_new_with_label("Export Session…");
    GtkWidget *exit_item = gtk_menu_item_new_with_label("Exit");

    // Edit Menu
    GtkWidget *edit_menu = gtk_menu_new();
    GtkWidget *edit_item = gtk_menu_item_new_with_label("Edit");
    GtkWidget *copy_item = gtk_menu_item_new_with_label("Copy Terminal");
    GtkWidget *paste_item = gtk_menu_item_new_with_label("Paste Terminal");

    // Managers Menu
    GtkWidget *managers_menu = gtk_menu_new();
    GtkWidget *managers_root = gtk_menu_item_new_with_label("Managers");
    GtkWidget *session_item  = gtk_menu_item_new_with_label("Session Manager");
    GtkWidget *menu_item_history = gtk_menu_item_new_with_label("History Manager");
    GtkWidget *menu_item_noise   = gtk_menu_item_new_with_label("Noise Filter Manager");
    GtkWidget *menu_item_policy  = gtk_menu_item_new_with_label("Policy Manager");
    GtkWidget *menu_item_hosts   = gtk_menu_item_new_with_label("Host Analysis Manager");
    GtkWidget *menu_item_health = gtk_menu_item_new_with_label("Infrastructure Health Dashboard");
    GtkWidget *menu_item_trends  = gtk_menu_item_new_with_label("Host Trends Manager");
    GtkWidget *menu_item_snmp    = gtk_menu_item_new_with_label("SNMP Manager"); // Removed GtkWidget *
    GtkWidget *menu_item_provider = gtk_menu_item_new_with_label("AI Provider Manager");

    // Tools Menu
    GtkWidget *tools_menu = gtk_menu_new();
    GtkWidget *tools_item = gtk_menu_item_new_with_label("Tools");
    GtkWidget *tee_flush  = gtk_menu_item_new_with_label("Flush Tee Buffer");
    GtkWidget *key_item   = gtk_menu_item_new_with_label("Open api keys window");
    GtkWidget *pref_item  = gtk_menu_item_new_with_label("Preferences");

    // AI Root & Submenus
    GtkWidget *ai_root_item = gtk_menu_item_new_with_label("AI Controls");
    GtkWidget *ai_main_menu = gtk_menu_new();
    
    GtkWidget *sys_item  = gtk_menu_item_new_with_label("System & Help");
    GtkWidget *sys_menu  = gtk_menu_new();
    GtkWidget *cfg_item  = gtk_menu_item_new_with_label("Configuration");
    GtkWidget *cfg_menu  = gtk_menu_new();
    GtkWidget *toggle_item = gtk_menu_item_new_with_label("Toggles");
    GtkWidget *toggle_menu = gtk_menu_new();
    GtkWidget *sess_item = gtk_menu_item_new_with_label("Sessions");
    GtkWidget *sess_menu = gtk_menu_new();
    GtkWidget *noise_item = gtk_menu_item_new_with_label("Noise Filters");
    GtkWidget *noise_menu = gtk_menu_new();

    // AI Retry Submenu
    GtkWidget *retry_item = gtk_menu_item_new_with_label("AI Retry Options");
    GtkWidget *retry_menu = gtk_menu_new();

    GtkWidget *toggle_retry = gtk_check_menu_item_new_with_label("Enable Auto-Retry");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(toggle_retry), app->retry_config.is_enabled);
    g_signal_connect(toggle_retry, "toggled", G_CALLBACK(on_toggle_ai_retry_toggled), app);

    GtkWidget *max_attempts_item = gtk_menu_item_new_with_label("Set Max Retry Attempts...");
    g_signal_connect(max_attempts_item, "activate", G_CALLBACK(on_set_max_retries_activate), app);

    GtkWidget *delay_sec_item = gtk_menu_item_new_with_label("Set Retry Delay (Sec)...");
    g_signal_connect(delay_sec_item, "activate", G_CALLBACK(on_set_retry_delay_activate), app);

    gtk_menu_shell_append(GTK_MENU_SHELL(retry_menu), toggle_retry);
    gtk_menu_shell_append(GTK_MENU_SHELL(retry_menu), max_attempts_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(retry_menu), delay_sec_item);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(retry_item), retry_menu);

    // Help Menu
    GtkWidget *help_menu = gtk_menu_new();
    GtkWidget *help_item = gtk_menu_item_new_with_label("Help");
    GtkWidget *help_btn  = gtk_menu_item_new_with_label("Help Content");
    GtkWidget *about_btn = gtk_menu_item_new_with_label("About");

    // Populate AI System & Help
    append_ai_action(sys_menu, "Standard Help", "help", FALSE, app);
    append_ai_action(sys_menu, "Extended Help", "extended help", FALSE, app);
    append_ai_action(sys_menu, "Operational Status", "status", FALSE, app);
    append_ai_action(sys_menu, "Feature Changelog", "features", FALSE, app);
    append_ai_action(sys_menu, "Hardware Analysis", "hw", FALSE, app);
    append_ai_action(sys_menu, "Database History Logs", "history", FALSE, app);
    append_ai_action(sys_menu, "Application Version", "version", FALSE, app);
    append_ai_action(sys_menu, "Clear AI Response Pane", "clear", FALSE, app);
    append_ai_action(sys_menu, "Force Reset AI Async States", "reset state", FALSE, app);
    
    // Populate AI Configuration
    append_ai_action(cfg_menu, "Show Active Provider Info", "provider", FALSE, app);
    append_ai_action(cfg_menu, "Query Available Remote Models", "list models", FALSE, app);
    append_ai_action(cfg_menu, "Reload from Conf File", "load config", FALSE, app);
    append_ai_action(cfg_menu, "Save to Conf File", "save config", FALSE, app);
    append_ai_action(cfg_menu, "Configure Requests Per Minute (RPM)", "rpm", TRUE, app);
    append_ai_action(cfg_menu, "Force Re-establish Database Sockets", "reset db", FALSE, app);

    GtkWidget *item;

    // Idle suspension toggle is handled by the command registry
    // ("idle on|off|status" -> cmd_toggle_idle) via the unified toggle pipeline.
    item = gtk_check_menu_item_new_with_label("Idle Suspension");
    setup_menu_toggle(item, app, TOGGLE_IDLE, app->idle.enabled);
    gtk_menu_shell_append(GTK_MENU_SHELL(toggle_menu), item);
    gtk_widget_show(item);

    // Populate Toggles Submenu via setup_menu_toggle()
    item = gtk_check_menu_item_new_with_label("Toggle Real-Time Prompt Analysis");
    setup_menu_toggle(item, app, TOGGLE_AUTOREPLY, app->sys.autoreply_enabled);
    gtk_menu_shell_append(GTK_MENU_SHELL(toggle_menu), item);
    gtk_widget_show(item);

    item = gtk_check_menu_item_new_with_label("Toggle AI Payload Auto-Execution");
    setup_menu_toggle(item, app, TOGGLE_AUTOEXE, app->sys.auto_execute_enabled);
    gtk_menu_shell_append(GTK_MENU_SHELL(toggle_menu), item);
    gtk_widget_show(item);

    item = gtk_check_menu_item_new_with_label("Toggle Immediate Terminal Capturing (Tee)");
    setup_menu_toggle(item, app, TOGGLE_TEE, app->sys.tee_enabled);
    gtk_menu_shell_append(GTK_MENU_SHELL(toggle_menu), item);
    gtk_widget_show(item);

    item = gtk_check_menu_item_new_with_label("Toggle Debug mode");
    setup_menu_toggle(item, app, TOGGLE_DEBUG, app->sys.debug_mode);
    gtk_menu_shell_append(GTK_MENU_SHELL(toggle_menu), item);
    gtk_widget_show(item);

    item = gtk_check_menu_item_new_with_label("Toggle XML Payload Tagging");
    setup_menu_toggle(item, app, TOGGLE_XML, app->xml.tagging_enabled);
    gtk_menu_shell_append(GTK_MENU_SHELL(toggle_menu), item);
    gtk_widget_show(item);

    item = gtk_check_menu_item_new_with_label("Toggle Mitigation Noise Filters");
    setup_menu_toggle(item, app, TOGGLE_NOISE_FILTER, app->sys.noise_filter_enabled);
    gtk_menu_shell_append(GTK_MENU_SHELL(toggle_menu), item);
    gtk_widget_show(item);

    item = gtk_check_menu_item_new_with_label("Toggle Semantic Local Caching");
    setup_menu_toggle(item, app, TOGGLE_SMART_CACHE, app->sys.smart_cache_enabled);
    gtk_menu_shell_append(GTK_MENU_SHELL(toggle_menu), item);
    gtk_widget_show(item);

    item = gtk_check_menu_item_new_with_label("Toggle Active Rate Limiting Protection");
    setup_menu_toggle(item, app, TOGGLE_RATELIMIT, app->sys.ratelimit_enabled);
    gtk_menu_shell_append(GTK_MENU_SHELL(toggle_menu), item);
    gtk_widget_show(item);

    item = gtk_check_menu_item_new_with_label("Toggle read from global database");
    setup_menu_toggle(item, app, TOGGLE_SESSION_READ_GLOBAL, app->session.read_from_global);
    gtk_menu_shell_append(GTK_MENU_SHELL(toggle_menu), item);
    gtk_widget_show(item);

    item = gtk_check_menu_item_new_with_label("Toggle write to global database");
    setup_menu_toggle(item, app, TOGGLE_SESSION_WRITE_GLOBAL, app->session.write_to_global);
    gtk_menu_shell_append(GTK_MENU_SHELL(toggle_menu), item);
    gtk_widget_show(item);

    item = gtk_check_menu_item_new_with_label("SNMP AI Forwarding Enabled");
    setup_menu_toggle(item, app, TOGGLE_SNMP_PAYLOAD, app->SnmpContext.enable_gemini_feed);
    gtk_menu_shell_append(GTK_MENU_SHELL(toggle_menu), item);
    gtk_widget_show(item);

    item = gtk_check_menu_item_new_with_label("Toggle Host Analysis");
    setup_menu_toggle(item, app, TOGGLE_HOST_ANALYSIS, host_analysis_is_enabled(app));
    gtk_menu_shell_append(GTK_MENU_SHELL(toggle_menu), item);
    gtk_widget_show(item);

    item = gtk_check_menu_item_new_with_label("Toggle SNMP Ticker");
    setup_menu_toggle(item, app, TOGGLE_SNMP_TICKER, app->sys.snmp_ticker_enabled);
    gtk_menu_shell_append(GTK_MENU_SHELL(toggle_menu), item);
    gtk_widget_show(item);

    // Fixed: Connect directly to the AI Retry callback instead of TOGGLE_AUTOREPLY
    item = gtk_check_menu_item_new_with_label("Toggle AI retry");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(item), app->retry_config.is_enabled);
    g_signal_connect(item, "toggled", G_CALLBACK(on_toggle_ai_retry_toggled), app);
    gtk_menu_shell_append(GTK_MENU_SHELL(toggle_menu), item);
    gtk_widget_show(item);

    item = gtk_check_menu_item_new_with_label("Toggle session config");
    setup_menu_toggle(item, app, TOGGLE_SESSION_CONFIG, app->sys.load_from_session);
    gtk_menu_shell_append(GTK_MENU_SHELL(toggle_menu), item);
    gtk_widget_show(item);

    // Populate AI Context Submenu
    append_ai_action(sess_menu, "Initialize New Session Iteration", "session new", FALSE, app);
    append_ai_action(sess_menu, "List Saved Persistent Contexts", "session list", FALSE, app);
    append_ai_action(sess_menu, "Inspect Active Working Environment Metadata", "session show", FALSE, app);
    append_ai_action(sess_menu, "Load Previous Context via UUID", "session load", TRUE, app);
    append_ai_action(sess_menu, "Update Current Environment Description", "session description", TRUE, app);
    append_ai_action(sess_menu, "Persist Active Workspace Configuration As Default", "session default", TRUE, app);
    append_ai_action(sess_menu, "Clear Persistent Default Settings", "session no default", FALSE, app);
    append_ai_action(sess_menu, "Purge Historical Database Context Loop", "session delete", TRUE, app);
    append_ai_action(sess_menu, "Toggle Reading From Global Context (0000...)", "session read from global", FALSE, app);
    append_ai_action(sess_menu, "Toggle Writing Out into Global Broadcast Stream", "session write to global", FALSE, app);
    
    // Populate Noise Filters Submenu
    append_ai_action(noise_menu, "List Active Cleaning Filters", "noise list", FALSE, app);
    append_ai_action(noise_menu, "Register New Suppression Rule (Regex)", "noise add", TRUE, app);
    append_ai_action(noise_menu, "Remove Suppression Rule (ID/Pattern)", "noise delete", TRUE, app);

    // Signals Binding
    g_signal_connect(status_item, "activate", G_CALLBACK(on_show_status_activate), app);
    g_signal_connect(clear_item, "activate", G_CALLBACK(on_clear), app);
    g_signal_connect(print_item, "activate", G_CALLBACK(on_print_activate), app);
    g_signal_connect(export_item, "activate", G_CALLBACK(on_export_activate), app);
    g_signal_connect(exit_item, "activate", G_CALLBACK(on_menu_exit), app);
    g_signal_connect(copy_item, "activate", G_CALLBACK(on_copy), app);
    g_signal_connect(paste_item, "activate", G_CALLBACK(on_paste), app);
    g_signal_connect(G_OBJECT(menu_item_history), "activate", G_CALLBACK(on_menu_history_manager_activate), app);
    g_signal_connect(G_OBJECT(menu_item_noise), "activate", G_CALLBACK(on_menu_noise_filter_manager_activate), app);
    g_signal_connect(G_OBJECT(menu_item_policy), "activate", G_CALLBACK(on_menu_policy_manager_activate), app);
    g_signal_connect_swapped(menu_item_hosts, "activate", G_CALLBACK(host_analysis_manager_show), app);
    g_signal_connect_swapped(menu_item_health, "activate", G_CALLBACK(host_health_manager_show), app);
    g_signal_connect_swapped(menu_item_trends, "activate", G_CALLBACK(host_trends_manager_show), app);
    g_signal_connect(G_OBJECT(menu_item_snmp), "activate", G_CALLBACK(on_menu_snmp_manager_activate), app); // FIXED
    g_signal_connect(G_OBJECT(menu_item_provider), "activate", G_CALLBACK(on_menu_provider_manager_activate), app);
    g_signal_connect(session_item, "activate", G_CALLBACK(on_menu_session_manager), app);
    g_signal_connect(tee_flush, "activate", G_CALLBACK(on_tee_flush), app);
    g_signal_connect(key_item, "activate", G_CALLBACK(on_provider_api_keys), app);
    g_signal_connect(pref_item, "activate", G_CALLBACK(on_preferences), app);
    g_signal_connect(help_btn, "activate", G_CALLBACK(on_help), app);
    g_signal_connect(about_btn, "activate", G_CALLBACK(on_about), app);

    // Menu Assembly: Main menu_bar mapping
    gtk_menu_shell_append(GTK_MENU_SHELL(menu_bar), file_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu_bar), edit_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu_bar), managers_root);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu_bar), tools_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu_bar), ai_root_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu_bar), help_item);

    // Menu Assembly: Submenus
    gtk_menu_shell_append(GTK_MENU_SHELL(file_menu), status_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(file_menu), gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(file_menu), upload_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(file_menu), clear_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(file_menu), print_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(file_menu), export_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(file_menu), exit_item);

    gtk_menu_shell_append(GTK_MENU_SHELL(edit_menu), copy_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(edit_menu), paste_item);

    gtk_menu_shell_append(GTK_MENU_SHELL(managers_menu), session_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(managers_menu), menu_item_history);
    gtk_menu_shell_append(GTK_MENU_SHELL(managers_menu), menu_item_noise);
    gtk_menu_shell_append(GTK_MENU_SHELL(managers_menu), menu_item_policy);
    gtk_menu_shell_append(GTK_MENU_SHELL(managers_menu), menu_item_snmp);
    gtk_menu_shell_append(GTK_MENU_SHELL(managers_menu), menu_item_hosts);
    gtk_menu_shell_append(GTK_MENU_SHELL(managers_menu), menu_item_trends);
    gtk_menu_shell_append(GTK_MENU_SHELL(managers_menu), menu_item_health);
    gtk_menu_shell_append(GTK_MENU_SHELL(managers_menu), menu_item_provider);

    gtk_menu_shell_append(GTK_MENU_SHELL(tools_menu), tee_flush);
    gtk_menu_shell_append(GTK_MENU_SHELL(tools_menu), key_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(tools_menu), pref_item);

    gtk_menu_shell_append(GTK_MENU_SHELL(ai_main_menu), cfg_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(ai_main_menu), toggle_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(ai_main_menu), retry_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(ai_main_menu), sess_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(ai_main_menu), sys_item);
    gtk_menu_shell_append(GTK_MENU_SHELL(ai_main_menu), noise_item);

    gtk_menu_shell_append(GTK_MENU_SHELL(help_menu), help_btn);
    gtk_menu_shell_append(GTK_MENU_SHELL(help_menu), about_btn);

    // Attach submenus to parent menu items
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(file_item), file_menu);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(edit_item), edit_menu);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(tools_item), tools_menu);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(ai_root_item), ai_main_menu);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(managers_root), managers_menu);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(sys_item), sys_menu);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(cfg_item), cfg_menu);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(toggle_item), toggle_menu);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(noise_item), noise_menu);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(sess_item), sess_menu);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(help_item), help_menu);

    // Save dynamic reference to AI Retry toggle for sync_toggle_ui_elements
    if (app->gui.window && G_IS_OBJECT(app->gui.window)) {
        g_object_set_data(G_OBJECT(app->gui.window), "retry_toggle_menu_item", toggle_retry);
    }

    return menu_bar;
}

