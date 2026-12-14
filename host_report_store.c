// Part of the aiterm project
// host_report_store.c - atomic versioned local analyzer/report checkpoints
// By: Peter Talbott
// Assisted by: OpenAI
// December 2026
#include "host_report_store.h"
#include "host_correlation_logic.h"
#include <glib/gstdio.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <math.h>
#include <string.h>

#define STATE_MAX_BYTES (64u * 1024u * 1024u)
#define BASELINE_TEXT_MAX 65536u
#define EVENT_TEXT_MAX 16384u

void host_report_store_baseline_free(gpointer data)
{
    HostAnalyzerBaseline *b=data; g_free(b->text); g_free(b);
}
void host_report_store_event_free(gpointer data)
{
    HostAnalyzerEvent *e=data; g_free(e->host); g_free(e->metric); g_free(e->message); g_free(e);
}

static gboolean number(GKeyFile *k,const char *group,const char *key,guint64 *out)
{
    gchar *s=g_key_file_get_value(k,group,key,NULL),*end=NULL;
    errno=0;
    guint64 n=s && g_ascii_isdigit(*s)?g_ascii_strtoull(s,&end,10):0;
    gboolean ok=s && end && !*end && !errno;
    if(ok) *out=n;
    g_free(s); return ok;
}
static gboolean string_field(GKeyFile *k,const char *group,const char *key,gchar **out,gsize max,gboolean empty)
{
    gchar *s=g_key_file_get_string(k,group,key,NULL);
    if(!s || (!empty && !*s) || strlen(s)>max || !g_utf8_validate(s,-1,NULL)) {g_free(s);return FALSE;}
    *out=s;return TRUE;
}
static gboolean real_field(GKeyFile *k,const char *group,const char *key,double *out)
{
    gchar *s=g_key_file_get_value(k,group,key,NULL),*end=NULL;
    errno=0; double v=s?g_ascii_strtod(s,&end):0;
    gboolean ok=s && end!=s && !*end && !errno && isfinite(v);
    if(ok)*out=v;
    g_free(s);return ok;
}
static gboolean epoch(guint64 n) {return n<=G_MAXINT64 && (time_t)n>=0 && (guint64)(time_t)n==n;}

/* Restore into scratch containers, then publish all-or-nothing. Invalid files
 * are left untouched; no partially restored cursor can hide pending events. */
static gboolean restore(HostAnalyzerContext *a,GKeyFile *k)
{
    guint64 version,nb,ne,total,through,success,periodic;
    if(!number(k,"state","version",&version)||version!=1 ||
       !number(k,"state","baselines",&nb)||nb>HOST_REPORT_BASELINE_MAX ||
       !number(k,"state","events",&ne)||ne>HOST_CORRELATION_MAX_EVENTS ||
       !number(k,"state","sequence",&total)||total==G_MAXUINT64 ||
       !number(k,"state","delivered",&through)||through>total ||
       !number(k,"state","last-success",&success)||!epoch(success) ||
       !number(k,"state","last-periodic",&periodic)||!epoch(periodic)) return FALSE;
    GHashTable *btable=g_hash_table_new_full(g_str_hash,g_str_equal,g_free,host_report_store_baseline_free);
    GQueue *queue=g_queue_new(); gboolean ok=TRUE; time_t now=time(NULL); guint64 prev=0;
    for(guint i=0;ok && i<nb;i++) {
        char group[32];g_snprintf(group,sizeof(group),"baseline-%u",i);
        gchar *key=NULL,*text=NULL;guint64 at,alarm,has_text;double value;
        ok=string_field(k,group,"key",&key,1024,FALSE) && strchr(key,'\n') &&
           number(k,group,"at",&at)&&epoch(at)&&at>0 &&
           number(k,group,"alarm",&alarm)&&alarm<=1 &&
           number(k,group,"has-text",&has_text)&&has_text<=1 &&
           real_field(k,group,"value",&value) &&
           (!has_text||string_field(k,group,"text",&text,BASELINE_TEXT_MAX,TRUE)) &&
           !g_hash_table_contains(btable,key);
        if(ok && (time_t)at<=now && difftime(now,(time_t)at)<=HOST_REPORT_BASELINE_AGE) {
            HostAnalyzerBaseline *b=g_new0(HostAnalyzerBaseline,1);
            b->at=(time_t)at;b->value=value;b->alarm=alarm;b->text=text;b->restored=TRUE;
            g_hash_table_insert(btable,key,b);key=text=NULL;
        }
        g_free(key);g_free(text);
    }
    for(guint i=0;ok && i<ne;i++) {
        char group[32];g_snprintf(group,sizeof(group),"event-%u",i);
        HostAnalyzerEvent *e=g_new0(HostAnalyzerEvent,1);guint64 id,at,observed,suppressed,ack,kind;
        ok=number(k,group,"id",&id)&&id>prev&&id<=total &&
           number(k,group,"at",&at)&&epoch(at)&&at>0 &&
           number(k,group,"observed",&observed)&&epoch(observed) &&
           number(k,group,"suppressed",&suppressed)&&suppressed<=1 &&
           number(k,group,"operator-ack",&ack)&&ack<=1 &&
           number(k,group,"kind",&kind)&&kind<=HOST_CORR_REBOOT &&
           string_field(k,group,"host",&e->host,1024,FALSE) &&
           string_field(k,group,"metric",&e->metric,1024,FALSE) &&
           string_field(k,group,"message",&e->message,EVENT_TEXT_MAX,TRUE);
        if(ok) {e->sequence=id;e->at=(time_t)at;e->observed_at=(time_t)observed;e->suppressed=suppressed;e->operator_ack=ack;e->correlation_kind=(int)kind;e->restored=TRUE;prev=id;g_queue_push_tail(queue,e);}
        else host_report_store_event_free(e);
    }
    if(!ok){g_hash_table_destroy(btable);g_queue_free_full(queue,host_report_store_event_free);return FALSE;}
    g_hash_table_destroy(a->baselines);g_queue_free_full(a->events,host_report_store_event_free);
    a->baselines=btable;a->events=queue;a->total_events=total;
    a->store.delivered_through=through;a->store.last_success=(time_t)success;a->store.last_periodic=(time_t)periodic;
    a->store.restored_baselines=g_hash_table_size(btable);a->store.restored_events=g_queue_get_length(queue);
    return TRUE;
}

static void fail_open(HostReportStoreContext *s,const char *message)
{
    s->writable=FALSE;g_free(s->error);s->error=g_strdup(message);
    g_warning("Host report checkpoint unavailable: %s (runtime-only state)",message);
}
void host_report_store_open(HostAnalyzerContext *a,const char *path)
{
    HostReportStoreContext *s=&a->store;
    if(s->opened)return;
    s->opened=TRUE;s->lock_fd=-1;s->path=g_strdup(path);
    gchar *dir=g_path_get_dirname(path);
    if(g_mkdir_with_parents(dir,0700)!=0){g_free(dir);fail_open(s,g_strerror(errno));return;}
    g_free(dir);
    gchar *lock=g_strconcat(path,".lock",NULL);
    s->lock_fd=g_open(lock,O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);g_free(lock);
    if(s->lock_fd<0){fail_open(s,g_strerror(errno));return;}
    if(flock(s->lock_fd,LOCK_EX|LOCK_NB)!=0){close(s->lock_fd);s->lock_fd=-1;fail_open(s,"checkpoint locked by another instance or lock unavailable");return;}
    struct stat st;
    if(g_lstat(path,&st)!=0){if(errno==ENOENT){s->writable=TRUE;return;}fail_open(s,g_strerror(errno));return;}
    if(!S_ISREG(st.st_mode)||st.st_uid!=geteuid()||(st.st_mode&0077)||st.st_size<=0||st.st_size>STATE_MAX_BYTES){fail_open(s,"checkpoint must be an owned private regular file within size limit");return;}
    GKeyFile *k=g_key_file_new();GError *error=NULL;
    if(g_key_file_load_from_file(k,path,G_KEY_FILE_NONE,&error)&&restore(a,k))s->writable=TRUE;
    else fail_open(s,error?error->message:"unsupported or invalid checkpoint; original retained");
    g_clear_error(&error);g_key_file_unref(k);
}
void host_report_store_close(HostAnalyzerContext *a)
{
    HostReportStoreContext *s=&a->store;
    if(s->opened && s->lock_fd>=0)close(s->lock_fd);
    g_free(s->path);g_free(s->error);memset(s,0,sizeof(*s));s->lock_fd=-1;
}

static void put_string(GKeyFile *k,const char *group,const char *key,const char *value)
{
    gchar *valid=g_utf8_make_valid(value?value:"",-1);g_key_file_set_string(k,group,key,valid);g_free(valid);
}
GKeyFile *host_report_store_snapshot(const HostAnalyzerContext *a)
{
    GKeyFile *k=g_key_file_new(); const HostReportStoreContext *s=&a->store;
    g_key_file_set_uint64(k,"state","version",1);
    g_key_file_set_uint64(k,"state","sequence",a->total_events);
    g_key_file_set_uint64(k,"state","delivered",s->delivered_through);
    g_key_file_set_uint64(k,"state","last-success",s->last_success);
    g_key_file_set_uint64(k,"state","last-periodic",s->last_periodic);
    GHashTableIter iter;gpointer key,value;guint n=0;time_t now=time(NULL);
    g_hash_table_iter_init(&iter,a->baselines);
    while(n<HOST_REPORT_BASELINE_MAX && g_hash_table_iter_next(&iter,&key,&value)) {
        HostAnalyzerBaseline *b=value;
        if(b->at<=0||b->at>now||difftime(now,b->at)>HOST_REPORT_BASELINE_AGE||!isfinite(b->value)||strlen(key)>1024||(b->text&&strlen(b->text)>BASELINE_TEXT_MAX))continue;
        char group[32];g_snprintf(group,sizeof(group),"baseline-%u",n++);
        put_string(k,group,"key",key);g_key_file_set_uint64(k,group,"at",b->at);
        g_key_file_set_uint64(k,group,"alarm",!!b->alarm);g_key_file_set_double(k,group,"value",b->value);
        g_key_file_set_uint64(k,group,"has-text",b->text!=NULL);if(b->text)put_string(k,group,"text",b->text);
    }
    g_key_file_set_uint64(k,"state","baselines",n);n=0;
    for(GList *l=a->events->head;l;l=l->next) {
        HostAnalyzerEvent *e=l->data;char group[32];g_snprintf(group,sizeof(group),"event-%u",n++);
        g_key_file_set_uint64(k,group,"id",e->sequence);g_key_file_set_uint64(k,group,"at",e->at);
        g_key_file_set_uint64(k,group,"observed",e->observed_at>0?e->observed_at:0);
        g_key_file_set_uint64(k,group,"suppressed",!!e->suppressed);g_key_file_set_uint64(k,group,"operator-ack",!!e->operator_ack);
        g_key_file_set_uint64(k,group,"kind",e->correlation_kind);
        put_string(k,group,"host",e->host);put_string(k,group,"metric",e->metric);put_string(k,group,"message",e->message);
    }
    g_key_file_set_uint64(k,"state","events",n);return k;
}
gboolean host_report_store_write(const HostAnalyzerContext *a,GKeyFile *snapshot,GError **error)
{
    if(!a->store.writable)return FALSE;
    gsize len=0;gchar *data=g_key_file_to_data(snapshot,&len,error);if(!data)return FALSE;
    gboolean ok=FALSE;
    if(len<=STATE_MAX_BYTES)ok=g_file_set_contents_full(a->store.path,data,len,G_FILE_SET_CONTENTS_CONSISTENT|G_FILE_SET_CONTENTS_DURABLE,0600,error);
    else g_set_error_literal(error,G_FILE_ERROR,G_FILE_ERROR_FAILED,"Checkpoint exceeds size limit");
    g_free(data);return ok;
}
