/* Exercise the actual upload worker and GLib main loop with a mocked provider. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../file_upload.c"
static GThread *main_thread;
static gint mode, entered, release_worker;
static gchar *last_message;
void ai_provider_config_lock(AppContext *a) { (void)a; }
void ai_provider_config_unlock(AppContext *a) { (void)a; }
void ai_provider_snapshot_begin(AppContext *a) { (void)a; }
void ai_provider_snapshot_end(void) {}
void ai_provider_extract_usage(AppContext *a, const char *s) { (void)a; (void)s; }
char *ai_provider_extract_text(const char *s) { return g_strdup(s); }
char *ai_provider_send_with_context_types(AppContext *a, const char *p, const char *ctx, TagType pt, TagType ct) {
    (void)a; assert(g_thread_self()!=main_thread); assert(file_upload_worker_active());
    assert(pt==TAG_USER && ct==TAG_FILE && strlen(p)<512 && !strstr(p,"TEST_CONTENT"));
    assert(!strcmp(ctx,"TEST_CONTENT\n"));
    file_upload_progress(0,2); g_atomic_int_set(&entered,1);
    if (g_atomic_int_get(&mode)) {
        while (!file_upload_cancelled() && !g_atomic_int_get(&release_worker)) g_usleep(1000);
    }
    if (file_upload_cancelled()) return NULL;
    file_upload_progress(2,2); return g_strdup("analysis completed");
}
void write_to_ai_pane(AppContext *a,const char *h,const char *b,const char *ht,const char *bt) {
    (void)a; (void)h; (void)ht; (void)bt; assert(g_thread_self()==main_thread);
    g_free(last_message); last_message=g_strdup(b);
}
void update_status_label(AppContext *a,const char *s) { (void)a;(void)s; assert(g_thread_self()==main_thread); }
gboolean refresh_token_display(gpointer a) { (void)a; assert(g_thread_self()==main_thread); return FALSE; }
static void drain(AppContext *a) {
    gint64 until=g_get_monotonic_time()+5*G_USEC_PER_SEC;
    while(a->file_upload.job && g_get_monotonic_time()<until) {
        while(g_main_context_iteration(NULL,FALSE)) {} g_usleep(1000);
    }
    assert(!a->file_upload.job && !a->file_upload.worker && !a->file_upload.timer && !a->sys.is_processing);
}
static void wait_entered(void) {
    gint64 until=g_get_monotonic_time()+5*G_USEC_PER_SEC;
    while(!g_atomic_int_get(&entered) && g_get_monotonic_time()<until) g_usleep(1000);
    assert(g_atomic_int_get(&entered));
}
int main(void) {
    main_thread=g_thread_self(); AppContext *a=g_new0(AppContext,1);
    gchar *filename=NULL; GError *err=NULL; int fd=g_file_open_tmp("aiterm-test-upload-XXXXXX", &filename, &err);
    assert(fd>=0 && !err); assert(write(fd,"TEST_CONTENT\n",13)==13); close(fd);
    file_upload_start(a,filename); drain(a); assert(!strcmp(last_message,"analysis completed"));
    puts("PASS: background file read, typed context, GTK-thread completion and join");
    g_atomic_int_set(&mode,1); g_atomic_int_set(&entered,0);
    file_upload_start(a,filename); wait_entered();
    file_upload_start(a,filename); assert(a->file_upload.job && a->sys.is_processing);
    file_upload_status(a,NULL); assert(strstr(last_message,"0/2"));
    file_upload_cancel(a,NULL); drain(a); assert(strstr(last_message,"cancelled"));
    puts("PASS: single-worker arbitration, progress and cooperative cancellation");
    g_atomic_int_set(&entered,0); file_upload_start(a,filename); wait_entered();
    file_upload_shutdown(a); assert(!a->file_upload.job && !a->file_upload.timer && !a->sys.is_processing);
    puts("PASS: shutdown cancellation and join with outstanding work");
    unlink(filename); g_free(filename); file_upload_start(a,"/no/such/aiterm-test-file"); drain(a);
    assert(strstr(last_message,"Unable to read"));
    a->sys.is_processing=1; file_upload_start(a,"/no/such/file"); assert(!a->file_upload.job && a->sys.is_processing);
    puts("PASS: read failure and existing AI-slot ownership preserved");
    g_free(last_message); g_free(a); return 0;
}
