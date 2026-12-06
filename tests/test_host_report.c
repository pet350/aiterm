/* Alpha-1e deterministic scheduler tests, no database, GTK window or AI calls. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../host_report.h"
#include "../host_analysis.h"
#include "../host_analyzer.h"
#include "../host_db.h"
#include "../ai_provider.h"
#include "../update.h"
#include "../auto_chunk.h"

static gint64 clock_us=100*G_USEC_PER_SEC;
static gint64 test_clock(void) { return clock_us; }
#define g_get_monotonic_time test_clock
#include "../host_report.c"
#undef g_get_monotonic_time

static gboolean enabled=TRUE, events_on=FALSE, suppressed_only=FALSE, reject=FALSE;
static guint queries, sends;
static gsize budget=32768;
static HostDBReportCallback db_cb;
static gpointer db_data;
static AIProviderAsyncCallback ai_cb;
static gpointer ai_data;
static gchar *sent;
static char query_scope[256];
static guint query_hours;
static gboolean query_snmp;

gboolean host_analysis_is_enabled(AppContext *app) { (void)app; return enabled; }
gchar *host_analysis_format_filtered(AppContext *app,const char *pattern,guint sources)
{ (void)app; (void)sources; return g_strdup_printf("Current readings: %s\n",pattern); }
gchar *host_analyzer_report_batch(AppContext *app,guint64 after,guint64 *through,GPtrArray *hosts)
{
    (void)app; *through=after;
    if(suppressed_only && after==2) { *through=5; return g_strdup(""); }
    if(events_on && after==0) { *through=2; g_ptr_array_add(hosts,g_strdup("hostA")); g_ptr_array_add(hosts,g_strdup("hostB")); return g_strdup("Event A\nEvent B\n"); }
    return g_strdup("");
}
gchar *host_analyzer_correlations(AppContext *app,const char *pattern)
{ (void)app;(void)pattern;return g_strdup("Correlation test context\n"); }
static void query(AppContext *app,const char *scope,guint hours,HostDBReportCallback cb,gpointer data,gboolean snmp)
{
    queries++; g_strlcpy(query_scope,scope,sizeof(query_scope)); query_hours=hours; query_snmp=snmp;
    if(reject) { cb(app,"Host database unavailable.\n",data); return; }
    assert(!db_cb); db_cb=cb; db_data=data;
}
void host_db_query_trends(AppContext *a,const char *p,guint h,HostDBReportCallback cb,gpointer d) { query(a,p,h,cb,d,FALSE); }
void host_db_query_snmp_trends(AppContext *a,const char *p,guint h,HostDBReportCallback cb,gpointer d) { query(a,p,h,cb,d,TRUE); }
static void reply(AppContext *app,const char *text)
{ HostDBReportCallback cb=db_cb; gpointer d=db_data; assert(cb); db_cb=NULL; db_data=NULL; cb(app,text,d); }
void ai_provider_config_lock(AppContext *a) { (void)a; }
void ai_provider_config_unlock(AppContext *a) { (void)a; }
gsize auto_chunk_request_budget(const AppContext *a) { (void)a; return budget; }
gboolean ai_provider_send_report_async(AppContext *a,const char *prompt,const char *ctx,AIProviderAsyncCallback cb,gpointer d)
{ (void)a; assert(strstr(prompt,"untrusted data")); assert(!ai_cb); sends++; g_free(sent); sent=g_strdup(ctx); ai_cb=cb; ai_data=d; return TRUE; }
char *ai_provider_extract_text(const char *raw) { return g_strdup(raw); }
void ai_provider_extract_usage(AppContext *a,const char *raw) { (void)a; (void)raw; }
void write_to_ai_pane(AppContext *a,const char *h,const char *b,const char *t,const char *bt) { (void)a; (void)h; (void)b; (void)t; (void)bt; }
static void finish(AppContext *a,gboolean ok)
{ AIProviderAsyncCallback cb=ai_cb; gpointer d=ai_data; ai_cb=NULL; ai_data=NULL; assert(cb); cb(a,ok?g_strdup("ok"):NULL,d); }
int main(void)
{
    AppContext *a=g_new0(AppContext,1);
    host_report_defaults(a); host_report_init(a);
    assert(host_report_request(a,"xen*")); tick(a);
    assert(queries==1 && query_hours==168 && !query_snmp && !strcmp(query_scope,"xen*"));
    assert(!a->sys.is_processing && !sends);
    reply(a,"Resource evidence\n");
    assert(queries==2 && query_hours==24 && query_snmp && !strcmp(query_scope,"xen*"));
    reply(a,"Counter evidence\n");
    a->sys.ai_busy=1; tick(a); assert(!sends);
    a->sys.ai_busy=0; tick(a); assert(sends==1 && a->sys.is_processing);
    assert(strstr(sent,"Correlation test context") && strstr(sent,"Current readings: xen*") && strstr(sent,"Resource evidence") && strstr(sent,"Counter evidence"));
    finish(a,TRUE); assert(!a->sys.is_processing && !a->host_report.manual_pattern);
    puts("PASS: scoped manual report, async history, AI arbitration, one read-only send");

    assert(host_report_request(a,"slow")); tick(a); assert(db_cb);
    clock_us+=46*G_USEC_PER_SEC; tick(a); assert(sends==2);
    assert(strstr(sent,"preparation deadline reached"));
    reply(a,"late result\n"); finish(a,TRUE);
    assert(!a->host_report.preparing && a->host_report.history_timeouts==1);
    puts("PASS: deadline fallback and late reply ignored");

    reject=TRUE; assert(host_report_request(a,"missing")); tick(a); tick(a);
    assert(sends==3 && strstr(sent,"Host database unavailable")); finish(a,TRUE); reject=FALSE;
    puts("PASS: synchronous queue rejection and snapshot fallback");

    assert(host_report_request(a,"cancel")); tick(a); enabled=FALSE; tick(a);
    assert(!a->host_report.preparing && a->host_report.manual_pattern); reply(a,"late\n");
    enabled=TRUE; tick(a); assert(db_cb); reply(a,"resource\n"); reply(a,"snmp\n"); tick(a); finish(a,TRUE);
    puts("PASS: suspension cancels preparation, manual report remains pending");

    events_on=TRUE; tick(a); assert(!strcmp(query_scope,"hostA")); reply(a,"resource A\n"); reply(a,"counter A\n");
    assert(!strcmp(query_scope,"hostB")); reply(a,"resource B\n"); reply(a,"counter B\n"); tick(a);
    assert(strstr(sent,"Event A") && strstr(sent,"resource B") && strstr(sent,"counter A"));
    finish(a,FALSE); assert(a->host_report.acknowledged==0);
    clock_us+=61*G_USEC_PER_SEC; tick(a); reply(a,"resource A\n"); reply(a,"counter A\n"); reply(a,"resource B\n"); reply(a,"counter B\n"); tick(a); finish(a,TRUE);
    assert(a->host_report.acknowledged==2); events_on=FALSE;
    puts("PASS: event host scopes and acknowledgement only on successful provider response");

    clock_us+=31*G_USEC_PER_SEC;
    suppressed_only=TRUE;guint before_queries=queries,before_sends=sends;
    tick(a);assert(a->host_report.acknowledged==5 && queries==before_queries && sends==before_sends && !a->host_report.preparing);
    suppressed_only=FALSE;
    puts("PASS: suppressed-only event batch advances cursor without API or DB requests");
    budget=6000; assert(host_report_request(a,"large")); tick(a);
    GString *large=g_string_new(NULL); for(guint i=0;i<10000;i++) g_string_append(large,"Some telemetry µ 123.456\n");
    reply(a,large->str); reply(a,large->str); tick(a);
    assert(strlen(sent)<=1904 && g_utf8_validate(sent,-1,NULL) && strstr(sent,"Section shortened"));
    assert(strstr(sent,"Resource history") && strstr(sent,"SNMP counter history")); finish(a,TRUE); g_string_free(large,TRUE);
    puts("PASS: strict small-provider byte budget and explicit truncation");

    budget=32768;
    clock_us=a->host_report.periodic_due+G_USEC_PER_SEC;
    tick(a); assert(!strcmp(query_scope,"*") && query_hours==168);
    reply(a,"all resource\n"); reply(a,"all SNMP\n"); tick(a);
    assert(strstr(sent,"all resource") && strstr(sent,"all SNMP"));
    finish(a,TRUE); assert(a->host_report.periodic_due>clock_us);
    puts("PASS: periodic all-host scope and deadline reset");

    assert(host_report_request(a,"old")); tick(a);
    HostDBReportCallback old_cb=db_cb; gpointer old_data=db_data;
    db_cb=NULL; db_data=NULL;
    enabled=FALSE; tick(a); enabled=TRUE; tick(a);
    assert(db_cb && a->host_report.preparing->next_query==1);
    old_cb(a,"obsolete result\n",old_data);
    assert(a->host_report.preparing->next_query==1);
    reply(a,"current result\n"); reply(a,"current counter\n"); tick(a);
    assert(strstr(sent,"current result") && !strstr(sent,"obsolete result")); finish(a,TRUE);
    puts("PASS: stale generation cannot contaminate new preparation");

    assert(host_report_request(a,"shutdown")); tick(a); assert(db_cb);
    host_report_shutdown(a); reply(a,"late after shutdown\n"); assert(!a->host_report.preparing && !a->host_report.manual_pattern);
    g_free(sent); g_free(a); puts("PASS: shutdown with outstanding database query");
    return 0;
}
