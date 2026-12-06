// Alpha-2a: persistent operator-defined host roles and availability expectations.
#include "host_policy.h"
#include "host_analysis.h"
#include "host_policy_logic.h"
#include <string.h>
#include <errno.h>
#include <glib/gstdio.h>

const char *const host_policy_roles[]={"unspecified","server","workstation","router","switch","firewall","hypervisor","storage","domain-controller","access-point","printer","other",NULL};
const char *const host_service_levels[]={"critical","high","normal","low","ignored",NULL};
const char *const host_policy_expectations[]={"unspecified","always","intermittent","unmanaged",NULL};

static gboolean allowed(const char *value,const char *const *choices)
{
    for(guint i=0;value && choices[i];i++) if(!strcmp(value,choices[i])) return TRUE;
    return FALSE;
}
static gchar *host_key(const char *name)
{
    if(!name || !*name || strlen(name)>255) return NULL;
    gchar *key=g_ascii_strdown(name,-1);
    gsize n=strlen(key); while(n && key[n-1]=='.') key[--n]=0;
    if(!n || key[0]=='-') { g_free(key); return NULL; }
    for(gsize i=0;i<n;i++) if(!g_ascii_isalnum(key[i]) && !strchr("._-:%",key[i])) { g_free(key); return NULL; }
    return key;
}
void host_policy_init(AppContext *app)
{
    HostPolicyContext *p=&app->host_analysis.policy;
    p->entries=g_key_file_new();
    p->path=g_build_filename(g_get_user_config_dir(),"aiterm","host-policies.ini",NULL);
    GError *err=NULL;
    p->readable=g_key_file_load_from_file(p->entries,p->path,G_KEY_FILE_NONE,&err);
    if(!p->readable && g_error_matches(err,G_FILE_ERROR,G_FILE_ERROR_NOENT)) p->readable=TRUE;
    if(!p->readable) g_warning("Host policies not loaded: %s; edits disabled to protect existing file",err?err->message:"unknown error");
    g_clear_error(&err);
}
void host_policy_destroy(AppContext *app)
{
    HostPolicyContext *p=&app->host_analysis.policy;
    if(p->entries) g_key_file_unref(p->entries);
    g_free(p->path); memset(p,0,sizeof(*p));
}
static void get_locked(HostPolicyContext *p,const char *key,HostPolicy *out)
{
    g_strlcpy(out->role,"unspecified",sizeof(out->role));
    g_strlcpy(out->expectation,"unspecified",sizeof(out->expectation));
    if(!p->readable || !key || !p->entries) return;
    gchar *role=g_key_file_get_string(p->entries,key,"role",NULL);
    gchar *exp=g_key_file_get_string(p->entries,key,"expectation",NULL);
    if(allowed(role,host_policy_roles)) g_strlcpy(out->role,role,sizeof(out->role));
    if(allowed(exp,host_policy_expectations)) g_strlcpy(out->expectation,exp,sizeof(out->expectation));
    g_free(role);g_free(exp);
}
void host_policy_get(AppContext *app,const char *hostname,HostPolicy *out)
{
    gchar *key=host_key(hostname);
    if(app && app->host_analysis.initialized) {
        pthread_mutex_lock(&app->host_analysis.mutex);
        get_locked(&app->host_analysis.policy,key,out);
        pthread_mutex_unlock(&app->host_analysis.mutex);
    } else { g_strlcpy(out->role,"unspecified",sizeof(out->role)); g_strlcpy(out->expectation,"unspecified",sizeof(out->expectation)); }
    g_free(key);
}
/* Copy-on-write: a failed save must not change the active policy. Main-thread
 * only. File writes never hold the collector/analyzer mutex. */
static gboolean edit_group(AppContext *app,const char *hostname,const char *prefix,const char *const *keys,const char *const *values,guint count,GError **error)
{
    gchar *key=host_key(hostname);
    if(!app || !app->host_analysis.initialized || !key) {
        g_set_error_literal(error,G_FILE_ERROR,G_FILE_ERROR_INVAL,"Invalid hostname, role, expectation, or uninitialized Host Analysis."); g_free(key); return FALSE;
    }
    if(prefix) { gchar *group=g_strconcat(prefix,key,NULL);g_free(key);key=group; }
    HostPolicyContext *p=&app->host_analysis.policy;
    if(!p->readable) { g_set_error_literal(error,G_FILE_ERROR,G_FILE_ERROR_FAILED,"Host policy file could not be loaded; repair it and restart AITerm before editing.");g_free(key);return FALSE; }
    pthread_mutex_lock(&app->host_analysis.mutex);
    gsize len=0; gchar *data=g_key_file_to_data(p->entries,&len,NULL);
    pthread_mutex_unlock(&app->host_analysis.mutex);
    GKeyFile *next=g_key_file_new();
    gboolean ok=!len || g_key_file_load_from_data(next,data,len,G_KEY_FILE_NONE,error);
    g_free(data);
    if(ok) {
        if(!count) g_key_file_remove_group(next,key,NULL);
        for(guint i=0;i<count;i++) {
            if(values[i]) g_key_file_set_string(next,key,keys[i],values[i]);
            else g_key_file_remove_key(next,key,keys[i],NULL);
        }
        gchar *dir=g_path_get_dirname(p->path);
        if(g_mkdir_with_parents(dir,0700)!=0) { g_set_error(error,G_FILE_ERROR,g_file_error_from_errno(errno),"Cannot create host policy directory: %s",g_strerror(errno));ok=FALSE; }
        g_free(dir);
        if(ok) { data=g_key_file_to_data(next,&len,NULL);ok=g_file_set_contents_full(p->path,data,len,G_FILE_SET_CONTENTS_CONSISTENT|G_FILE_SET_CONTENTS_DURABLE,0600,error);g_free(data); }
    }
    if(ok) { pthread_mutex_lock(&app->host_analysis.mutex);GKeyFile *old=p->entries;p->entries=next;pthread_mutex_unlock(&app->host_analysis.mutex);g_key_file_unref(old); }
    else g_key_file_unref(next);
    g_free(key);return ok;
}
gboolean host_policy_set(AppContext *app,const char *hostname,const char *role,const char *expectation,GError **error)
{
    if(!allowed(role,host_policy_roles)||!allowed(expectation,host_policy_expectations)) {
        g_set_error_literal(error,G_FILE_ERROR,G_FILE_ERROR_INVAL,"Invalid role or expectation.");return FALSE;
    }
    const char *keys[]={"role","expectation"},*values[]={role,expectation};
    return edit_group(app,hostname,NULL,keys,values,2,error);
}
gboolean host_policy_remove(AppContext *app,const char *hostname,GError **error)
{ return edit_group(app,hostname,NULL,NULL,NULL,0,error); }

gchar *host_policy_list(AppContext *app)
{
    if(!app || !app->host_analysis.initialized) return g_strdup("Host Analysis not initialized.\n");
    HostPolicyContext *p=&app->host_analysis.policy;
    GString *s=g_string_new("Host policies (operator-defined, per local user):\n");
    pthread_mutex_lock(&app->host_analysis.mutex);
    if(!p->readable) g_string_append(s,"Policy file unreadable; edits disabled.\n");
    else {
        gsize n=0;gchar **keys=g_key_file_get_groups(p->entries,&n);
        guint shown=0;
        for(gsize i=0;i<n;i++) { if(strchr(keys[i],' ')) continue; shown++; HostPolicy policy;get_locked(p,keys[i],&policy);g_string_append_printf(s,"  %s | %s | %s\n",keys[i],policy.role,policy.expectation); }
        if(!shown) g_string_append(s,"No explicit policies. Hosts default to unspecified.\n");
        g_strfreev(keys);
    }
    pthread_mutex_unlock(&app->host_analysis.mutex);
    return g_string_free(s,FALSE);
}

gchar *host_policy_describe(AppContext *app,const char *hostname)
{
    if(!app || !app->host_analysis.initialized) return g_strdup("Host policy unavailable.\n");
    HostAnalysisContext *c=&app->host_analysis;
    gchar *key=host_key(hostname);HostPolicy p;
    time_t now=time(NULL),local=0,ssh=0,snmp=0,failed=0;gboolean old=FALSE;
    pthread_mutex_lock(&c->mutex);
    get_locked(&c->policy,key,&p);
    gboolean enabled=c->running && host_analysis_is_enabled(app);
    gboolean readable=c->policy.readable;
    unsigned age=MAX(900u,c->refresh_interval*3u);
    for(int i=0;key && i<c->count && i<MAX_HOSTS;i++) {
        HostDetails *h=&c->hosts[i];gchar *candidate=host_key(h->hostname);
        gboolean match=!g_strcmp0(candidate,key);g_free(candidate);if(!match) continue;
        if(h->source_flags & HOST_COLLECTOR_LOCAL) local=h->local_collected_at;
        if(h->source_flags & HOST_COLLECTOR_SSH) {
            if(h->remote_linux_live && h->remote_linux_result==HOST_COLLECT_OK) ssh=h->remote_linux_collected_at;
            if(h->remote_linux_live && h->remote_linux_result==HOST_COLLECT_ERROR) failed=h->remote_linux_collected_at;
            old=h->remote_linux_collected_at>0;
        }
        for(guint j=0;j<c->snmp_observation_count;j++) {
            HostSnmpObservation *o=&c->snmp_observations[j];if(o->host_index!=(guint)i) continue;
            if(o->sample_valid && o->sampled_at<=now) snmp=MAX(snmp,o->sampled_at);
            if(o->sampled_at>0) old=TRUE;
        }
        break;
    }
    pthread_mutex_unlock(&c->mutex);
    gboolean success=host_policy_fresh(local,now,age)||host_policy_fresh(ssh,now,age)||host_policy_fresh(snmp,now,age);
    gboolean failure=host_policy_fresh(failed,now,age);
    gchar *result=g_strdup_printf("Role: %s | Expected availability: %s%s\nAvailability: %s\nLive evidence timestamps (epoch seconds, 0=none): local=%lld SSH success=%lld SNMP success=%lld SSH failure=%lld; freshness window=%u seconds\n",p.role,p.expectation,readable?"":" (policy file unreadable)",host_policy_classify(p.expectation,enabled,success,failure,old||local>0||ssh>0||snmp>0||failed>0),(long long)local,(long long)ssh,(long long)snmp,(long long)failed,age);
    gchar *maintenance=host_maintenance_list(app,hostname);
    gchar *services=host_service_list(app,hostname);
    gchar *combined=g_strconcat(result,maintenance,services,NULL);
    g_free(result);g_free(maintenance);g_free(services);g_free(key);return combined;
}

/* Service and maintenance groups use a space separator, impossible in a valid
 * hostname. Existing 2a host role groups stay unchanged. */
static gchar *policy_group(const char *prefix,const char *host)
{
    gchar *key=host_key(host);if(!key)return NULL;
    gchar *group=g_strconcat(prefix,key,NULL);g_free(key);return group;
}
void host_service_get(AppContext *app,const char *host,const char *unit,char level[16])
{
    g_strlcpy(level,"normal",16);
    gchar *group=policy_group("service ",host);
    if(group && app && app->host_analysis.initialized && host_service_unit_valid(unit)) {
        HostAnalysisContext *c=&app->host_analysis;
        pthread_mutex_lock(&c->mutex);
        gchar *v=c->policy.readable?g_key_file_get_string(c->policy.entries,group,unit,NULL):NULL;
        if(host_service_level_valid(v))g_strlcpy(level,v,16);
        g_free(v);pthread_mutex_unlock(&c->mutex);
    }
    g_free(group);
}
gboolean host_service_set(AppContext *app,const char *host,const char *unit,const char *level,GError **error)
{
    if(!host_service_unit_valid(unit) || (level && !host_service_level_valid(level))) {
        g_set_error_literal(error,G_FILE_ERROR,G_FILE_ERROR_INVAL,"Expected an exact systemd .service unit and critical/high/normal/low/ignored.");return FALSE;
    }
    const char *keys[]={unit},*values[]={level};
    return edit_group(app,host,"service ",keys,values,1,error);
}
static void append_services(GString *s,GKeyFile *file,const char *group)
{
    gsize n=0;gchar **keys=g_key_file_get_keys(file,group,&n,NULL);
    for(gsize i=0;i<n;i++) {
        gchar *v=g_key_file_get_string(file,group,keys[i],NULL);
        if(host_service_unit_valid(keys[i]) && host_service_level_valid(v))
            g_string_append_printf(s,"  %s | %s | %s\n",group+8,keys[i],v);
        g_free(v);
    }
    g_strfreev(keys);
}
gchar *host_service_list(AppContext *app,const char *host)
{
    GString *s=g_string_new("Service policy (default normal; local systemd evidence only):\n");gsize initial=s->len;
    if(app && app->host_analysis.initialized) {
        HostAnalysisContext *c=&app->host_analysis;
        gchar *group=host?policy_group("service ",host):NULL;
        pthread_mutex_lock(&c->mutex);
        if(!c->policy.readable)g_string_append(s,"  Policy file unreadable.\n");
        else if(host) {if(group)append_services(s,c->policy.entries,group);}
        else {gchar **groups=g_key_file_get_groups(c->policy.entries,NULL);for(guint i=0;groups[i];i++)if(g_str_has_prefix(groups[i],"service "))append_services(s,c->policy.entries,groups[i]);g_strfreev(groups);}
        pthread_mutex_unlock(&c->mutex);g_free(group);
    }
    if(s->len==initial)g_string_append(s,"  No explicit service rules.\n");
    return g_string_free(s,FALSE);
}
static void maintenance_locked(HostPolicyContext *p,const char *group,HostMaintenance *out)
{
    memset(out,0,sizeof(*out));if(!p->readable || !group)return;
    gint64 start=g_key_file_get_int64(p->entries,group,"start",NULL),end=g_key_file_get_int64(p->entries,group,"end",NULL);
    if(start<=0 || end<=start || end-start>30LL*86400 || end>253402300799LL)return;
    out->start=start;out->end=end;
    gchar *reason=g_key_file_get_string(p->entries,group,"reason",NULL);
    if(reason && g_utf8_validate(reason,-1,NULL))g_strlcpy(out->reason,reason,sizeof(out->reason));
    g_free(reason);
}
void host_maintenance_get(AppContext *app,const char *host,HostMaintenance *out)
{
    memset(out,0,sizeof(*out));gchar *group=policy_group("maintenance ",host);
    if(group && app && app->host_analysis.initialized) {
        HostAnalysisContext *c=&app->host_analysis;pthread_mutex_lock(&c->mutex);
        maintenance_locked(&c->policy,group,out);pthread_mutex_unlock(&c->mutex);
    }
    g_free(group);
}
gboolean host_maintenance_set(AppContext *app,const char *host,gint64 start,gint64 end,const char *reason,GError **error)
{
    if(start<=0 || end<=start || end-start>30LL*86400 || end>253402300799LL || end<=time(NULL) || (reason && (strlen(reason)>255 || !g_utf8_validate(reason,-1,NULL) || strpbrk(reason,"\r\n\t")))) {
        g_set_error_literal(error,G_FILE_ERROR,G_FILE_ERROR_INVAL,"Invalid window: end must be future, duration at most 30 days; reason must be a single line <=255 bytes.");return FALSE;
    }
    gchar *a=g_strdup_printf("%" G_GINT64_FORMAT,start),*b=g_strdup_printf("%" G_GINT64_FORMAT,end);
    const char *keys[]={"start","end","reason"},*values[]={a,b,reason?reason:""};
    gboolean ok=edit_group(app,host,"maintenance ",keys,values,3,error);g_free(a);g_free(b);return ok;
}
gboolean host_maintenance_clear(AppContext *app,const char *host,GError **error)
{ return edit_group(app,host,"maintenance ",NULL,NULL,0,error); }
gboolean host_maintenance_parse_utc(const char *text,gint64 *out)
{
    if(!text || strlen(text)!=20 || text[19]!='Z' || text[10]!='T')return FALSE;
    GDateTime *d=g_date_time_new_from_iso8601(text,NULL);if(!d)return FALSE;
    gchar *canonical=g_date_time_format(d,"%Y-%m-%dT%H:%M:%SZ");
    gboolean ok=!strcmp(canonical,text);if(ok)*out=g_date_time_to_unix(d);
    g_free(canonical);g_date_time_unref(d);return ok;
}
static void append_window(GString *s,const char *host,const HostMaintenance *w)
{
    if(!w->start)return;
    time_t now=time(NULL);const char *state=host_maintenance_active(w->start,w->end,now)?"ACTIVE":now<w->start?"scheduled":"expired";
    GDateTime *a=g_date_time_new_from_unix_utc(w->start),*b=g_date_time_new_from_unix_utc(w->end);
    gchar *start=g_date_time_format(a,"%Y-%m-%dT%H:%M:%SZ"),*end=g_date_time_format(b,"%Y-%m-%dT%H:%M:%SZ");
    g_string_append_printf(s,"  %s | %s | %s to %s | %s\n",host,state,start,end,w->reason);
    g_free(start);g_free(end);g_date_time_unref(a);g_date_time_unref(b);
}
gchar *host_maintenance_list(AppContext *app,const char *host)
{
    GString *s=g_string_new("Maintenance (UTC; automatic event reports suppressed while active):\n");gsize initial=s->len;
    if(app && app->host_analysis.initialized) {
        HostAnalysisContext *c=&app->host_analysis;gchar *group=host?policy_group("maintenance ",host):NULL;
        pthread_mutex_lock(&c->mutex);
        if(!c->policy.readable)g_string_append(s,"  Policy file unreadable; no suppression assumed.\n");
        else if(host) {HostMaintenance w;maintenance_locked(&c->policy,group,&w);append_window(s,host,&w);}
        else {gchar **groups=g_key_file_get_groups(c->policy.entries,NULL);for(guint i=0;groups[i];i++)if(g_str_has_prefix(groups[i],"maintenance ")){HostMaintenance w;maintenance_locked(&c->policy,groups[i],&w);append_window(s,groups[i]+12,&w);}g_strfreev(groups);}
        pthread_mutex_unlock(&c->mutex);g_free(group);
    }
    if(s->len==initial)g_string_append(s,"  No maintenance window.\n");
    return g_string_free(s,FALSE);
}
