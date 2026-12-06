/* GTK smoke test: actual dialog, mocked worker dispatch; run with a display. */
#include <assert.h>
#include <string.h>
#include <unistd.h>
#include "../file_upload.h"
#include "../utils.h"
#include "../update.h"
AppContext *global_app;
static guint starts, statuses;
static gchar *chosen;
void file_upload_start(AppContext *app, const char *filename) {
    assert(!app->file_upload.chooser);
    ++starts; g_free(chosen); chosen = g_strdup(filename);
}
void file_upload_status(AppContext *app, const char *args) {
    (void)app; (void)args; ++statuses;
}
void write_to_ai_pane(AppContext *a, const char *h, const char *b, const char *ht, const char *bt) {
    (void)a; (void)h; (void)b; (void)ht; (void)bt;
}
static void test_upload_clicked(GtkButton *button, gpointer data) {
    (void)button;
    file_upload_show_chooser(data);
}
static void pump(void) { while (g_main_context_iteration(NULL, FALSE)) {} }
int main(int argc, char **argv) {
    if (!gtk_init_check(&argc, &argv)) { fprintf(stderr,"A GTK display is required.\n"); return 1; }
    AppContext *app = g_new0(AppContext, 1);
    global_app = app; app->sys.debug_mode = TRUE;
    app->gui.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    gtk_container_add(GTK_CONTAINER(app->gui.window), row);
    GtkWidget *upload = file_upload_create_button(app, G_CALLBACK(test_upload_clicked));
    gtk_box_pack_start(GTK_BOX(row), upload, FALSE, FALSE, 5);
    gtk_widget_show_all(app->gui.window); pump();
    assert(gtk_widget_get_mapped(upload) && gtk_widget_is_sensitive(upload));
    gtk_button_clicked(GTK_BUTTON(upload)); pump();
    GtkWidget *first = app->file_upload.chooser;
    assert(first && gtk_widget_get_visible(first) && gtk_widget_get_mapped(first));
    assert(!gtk_window_get_modal(GTK_WINDOW(first)));
    GtkStyleContext *style = gtk_widget_get_style_context(first);
    assert(gtk_style_context_has_class(style, "session-dialog"));
    assert(gtk_style_context_has_class(style, "file-upload-dialog"));
    assert(gtk_style_context_has_class(gtk_widget_get_style_context(
        gtk_dialog_get_content_area(GTK_DIALOG(first))), "session-dialog"));
    puts("PASS: shared manager theme and scoped file chooser theme classes");
    file_upload_show_chooser(app); assert(app->file_upload.chooser == first);
    gtk_dialog_response(GTK_DIALOG(first), GTK_RESPONSE_CANCEL); pump();
    assert(!app->file_upload.chooser && !starts);
    puts("PASS: mapped upload control, clicked signal, visible nonmodal chooser, duplicate request, cancel");
    gchar *filename = NULL;
    int fd = g_file_open_tmp("aiterm-chooser-XXXXXX", &filename, NULL);
    assert(fd >= 0); close(fd);
    file_upload_show_chooser(app);
    assert(gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(app->file_upload.chooser), filename));
    gint64 deadline = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
    gboolean selected = FALSE;
    while (g_get_monotonic_time() < deadline) {
        pump();
        gchar *actual = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(app->file_upload.chooser));
        selected = actual && !strcmp(actual, filename); g_free(actual);
        if (selected) break;
        g_usleep(10000);
    }
    assert(selected);
    gtk_dialog_response(GTK_DIALOG(app->file_upload.chooser), GTK_RESPONSE_ACCEPT);
    pump(); assert(!app->file_upload.chooser && starts == 1 && !strcmp(chosen, filename));
    puts("PASS: selected file handed off after chooser destruction");
    FileUploadJob dummy = {0}; app->file_upload.job = &dummy;
    file_upload_show_chooser(app); assert(!app->file_upload.chooser && statuses == 1);
    app->file_upload.job = NULL;
    file_upload_show_chooser(app); file_upload_close_chooser(app);
    assert(!app->file_upload.chooser);
    file_upload_show_chooser(app); gtk_widget_destroy(app->gui.window); pump();
    assert(!app->file_upload.chooser);
    puts("PASS: active-worker guard, explicit close, parent destruction");
    unlink(filename); g_free(filename); g_free(chosen); global_app = NULL; g_free(app);
    return 0;
}
