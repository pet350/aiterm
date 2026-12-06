// part of aiterm project
// file_upload_dialog.c
// File selection belongs to GTK's main thread; analysis belongs to the worker.
// By: Peter Talbott
// Assisted by: OpenAI
// December 2026

#include "file_upload.h"
#include "utils.h"
#include "update.h"

/* Keep ordinary GtkButton input handling; diagnostics never consume events. */
void upload_button_mapped(GtkWidget *widget, gpointer data) {
    AppContext *app = (AppContext *)data;

    char *lt_pl   = g_strdup(app->ansi.lt_purple);
    char *cy      = g_strdup(app->ansi.cyan);
    char *yl      = g_strdup(app->ansi.yellow);
    char *gr      = g_strdup(app->ansi.green);
    char *red     = g_strdup(app->ansi.red);
    char *nml     = g_strdup(app->ansi.normal);

    (void)data;
    GtkAllocation allocation;
    gtk_widget_get_allocation(widget, &allocation);
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sUPLOAD BUTTON%s] %smapped=[%s%d%s] sensitive=[%s%d%s] focusable=[%s%d%s] allocation=[%s%d,%d %dx%d%s]%s\n",
	lt_pl, nml, cy, nml, gr,
        red, gtk_widget_get_mapped(widget), gr,
	red, gtk_widget_is_sensitive(widget), gr,
        red, gtk_widget_get_can_focus(widget), gr,
	red, allocation.x, allocation.y, allocation.width, 
	allocation.height, gr, nml);

    g_free(lt_pl);
    g_free(cy);
    g_free(yl);
    g_free(gr);
    g_free(red);
    g_free(nml);
}

static void upload_button_pressed(GtkButton *button, gpointer data) {
    AppContext *app = (AppContext *)data;

    char *lt_pl   = g_strdup(app->ansi.lt_purple);
    char *cy      = g_strdup(app->ansi.cyan);
    char *yl      = g_strdup(app->ansi.yellow);
    char *gr      = g_strdup(app->ansi.green);
    char *red     = g_strdup(app->ansi.red);
    char *nml     = g_strdup(app->ansi.normal);

    (void)button; (void)data;
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sUPLOAD BUTTON%s] %spressed%s\n",
	lt_pl, nml, cy, nml, gr, nml);

    g_free(lt_pl);
    g_free(cy);
    g_free(yl);
    g_free(gr);
    g_free(red);
    g_free(nml);

}

static void upload_button_released(GtkButton *button, gpointer data) {
    AppContext *app = (AppContext *)data;

    char *lt_pl   = g_strdup(app->ansi.lt_purple);
    char *cy      = g_strdup(app->ansi.cyan);
    char *yl      = g_strdup(app->ansi.yellow);
    char *gr      = g_strdup(app->ansi.green);
    char *red     = g_strdup(app->ansi.red);
    char *nml     = g_strdup(app->ansi.normal);

    (void)button; (void)data;
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sUPLOAD BUTTON%s] %sreleased%s\n",
	lt_pl, nml, cy, nml, gr, nml);

    g_free(lt_pl);
    g_free(cy);
    g_free(yl);
    g_free(gr);
    g_free(red);
    g_free(nml);

}

GtkWidget *file_upload_create_button(AppContext *app, GCallback clicked) {
    char *lt_pl   = g_strdup(app->ansi.lt_purple);
    char *cy      = g_strdup(app->ansi.cyan);
    char *yl      = g_strdup(app->ansi.yellow);
    char *gr      = g_strdup(app->ansi.green);
    char *red     = g_strdup(app->ansi.red);
    char *nml     = g_strdup(app->ansi.normal);

    GtkWidget *button = gtk_button_new_from_icon_name(
        "mail-attachment-symbolic", GTK_ICON_SIZE_BUTTON);
    gtk_style_context_add_class(gtk_widget_get_style_context(button), "flat");
    gtk_widget_set_name(button, "aiterm-upload-button");
    gtk_widget_set_can_focus(button, TRUE);
    gtk_widget_set_tooltip_text(button, "Analyze a text file in the background; /upload cancel to cancel");
    g_signal_connect(button, "map", G_CALLBACK(upload_button_mapped), app);
    g_signal_connect(button, "pressed", G_CALLBACK(upload_button_pressed), app);
    g_signal_connect(button, "released", G_CALLBACK(upload_button_released), app);
    gulong id = g_signal_connect(button, "clicked", clicked, app);
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sUPLOAD BUTTON%s] %sconnected clicked handler=[%s%lu%s] widget=[%s%p%s]%s\n", 
	lt_pl, nml, cy, nml, gr, 
	red, id, gr,
	red, (void *)button, gr, nml);

    g_free(lt_pl);
    g_free(cy);
    g_free(yl);
    g_free(gr);
    g_free(red);
    g_free(nml);

    return button;
}

static void chooser_destroyed(GtkWidget *widget, gpointer data) {
    AppContext *app = (AppContext *)data;

    char *lt_pl   = g_strdup(app->ansi.lt_purple);
    char *cy      = g_strdup(app->ansi.cyan);
    char *yl      = g_strdup(app->ansi.yellow);
    char *gr      = g_strdup(app->ansi.green);
    char *red     = g_strdup(app->ansi.red);
    char *nml     = g_strdup(app->ansi.normal);

    if (app->file_upload.chooser == widget)
        app->file_upload.chooser = NULL;
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sUPLOAD%s] %sFile chooser destroyed.%s\n",
	lt_pl, nml, cy, nml, gr, nml);

    g_free(lt_pl);
    g_free(cy);
    g_free(yl);
    g_free(gr);
    g_free(red);
    g_free(nml);

}

static void chooser_response(GtkDialog *dialog, gint response, gpointer data) {
    AppContext *app = (AppContext *)data;

    char *lt_pl   = g_strdup(app->ansi.lt_purple);
    char *cy      = g_strdup(app->ansi.cyan);
    char *yl      = g_strdup(app->ansi.yellow);
    char *gr      = g_strdup(app->ansi.green);
    char *red     = g_strdup(app->ansi.red);
    char *nml     = g_strdup(app->ansi.normal);

    gchar *filename = NULL;
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sUPLOAD%s] %sFile chooser response=[%s%d%s]%s.\n", 
	lt_pl, nml, cy, nml, gr, 
	red, response, gr, nml);

    if (response == GTK_RESPONSE_ACCEPT)
        filename = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
    gtk_widget_destroy(GTK_WIDGET(dialog));
    if (filename) {
        DEBUG_PRINT("[ %sDEBUG%s ]: [%sUPLOAD%s] %sFile selected; dispatching worker.%s\n",
	    lt_pl, nml, cy, nml, gr, nml);

        file_upload_start(app, filename);
        g_free(filename);
    } else if (response == GTK_RESPONSE_ACCEPT) {
        write_to_ai_pane(app, "System: ", "Select a local text file for analysis.",
                         "system_tag", "body_tag");
    }

    g_free(lt_pl);
    g_free(cy);
    g_free(yl);
    g_free(gr);
    g_free(red);
    g_free(nml);

}

void file_upload_show_chooser(AppContext *app) {
    if (!app) return;

    char *lt_pl   = g_strdup(app->ansi.lt_purple);
    char *cy      = g_strdup(app->ansi.cyan);
    char *yl      = g_strdup(app->ansi.yellow);
    char *gr      = g_strdup(app->ansi.green);
    char *red     = g_strdup(app->ansi.red);
    char *nml     = g_strdup(app->ansi.normal);


    DEBUG_PRINT("[ %sDEBUG%s ]: [%sUPLOAD%s] %sChooser requested (active=[%s%d%s], chooser=[%s%p%s])%s.\n",
	lt_pl, nml, cy, nml, gr, 
        red, app->file_upload.job != NULL, gr,
	red, (void *)app->file_upload.chooser, gr, nml);

    if (app->file_upload.job) {
        file_upload_status(app, NULL);
        return;
    }
    if (app->file_upload.chooser) {
        gtk_window_present(GTK_WINDOW(app->file_upload.chooser));
        return;
    }
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sUPLOAD%s] %sCreating file chooser.%s\n",
	lt_pl, nml, cy, nml, gr, nml);
    GtkWidget *dialog = gtk_file_chooser_dialog_new("Analyze File",
                        GTK_WINDOW(app->gui.window), GTK_FILE_CHOOSER_ACTION_OPEN,
                        "_Cancel", GTK_RESPONSE_CANCEL,
                        "_Open", GTK_RESPONSE_ACCEPT, NULL);
    if (!dialog) {
        DEBUG_PRINT("[ %sDEBUG%s ]: [%sUPLOAD%s] %sFile chooser construction failed.%s\n",
	    lt_pl, nml, cy, nml, gr, nml);
        write_to_ai_pane(app, "System: ", "Unable to create file chooser.",
                         "system_tag", "body_tag");
        return;
    }
    /* Reuse the manager-window theme, including the chooser's internal widgets. */
    GtkStyleContext *style = gtk_widget_get_style_context(dialog);
    gtk_style_context_add_class(style, "session-dialog");
    gtk_style_context_add_class(style, "file-upload-dialog");
    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    gtk_style_context_add_class(gtk_widget_get_style_context(content), "session-dialog");

    app->file_upload.chooser = dialog;
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog), TRUE);
    gtk_window_set_modal(GTK_WINDOW(dialog), FALSE);
    gtk_file_chooser_set_local_only(GTK_FILE_CHOOSER(dialog), TRUE);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    g_signal_connect(dialog, "destroy", G_CALLBACK(chooser_destroyed), app);
    g_signal_connect(dialog, "response", G_CALLBACK(chooser_response), app);
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sUPLOAD%s] %sFile chooser created; showing window.%s\n",
	lt_pl, nml, cy, nml, gr, nml);
    gtk_widget_show_all(dialog);
    gtk_window_present(GTK_WINDOW(dialog));
    DEBUG_PRINT("[ %sDEBUG%s ]: [%sUPLOAD%s] %sFile chooser presented (mapped=[%s%d%s]).%s\n",
	lt_pl, nml, cy, nml, gr, 
        red, gtk_widget_get_mapped(dialog), gr, nml);

    g_free(lt_pl);
    g_free(cy);
    g_free(yl);
    g_free(gr);
    g_free(red);
    g_free(nml);


}

void file_upload_close_chooser(AppContext *app) {
    if (app && app->file_upload.chooser)
        gtk_widget_destroy(app->file_upload.chooser);
}
