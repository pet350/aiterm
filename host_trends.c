// part of the aiterm project
// host_trends.c
// Header file for AI Host Trend analysis
// By: Peter Talbott
// Assisted by: OpenAI               
// aiterm The terminal emulator with an AI Pane
// October 2026, November 2026


#include "host_trends.h"
#include <math.h>
#include <errno.h>
#include <string.h>

HostTrendSeries *host_trend_series_new(const char *h,const char *c,const char *m) {
    HostTrendSeries *s=g_new0(HostTrendSeries,1);
    s->host=g_strdup(h); s->collector=g_strdup(c); s->metric=g_strdup(m);
    s->points=g_array_new(FALSE,FALSE,sizeof(HostTrendPoint)); return s;
}
void host_trend_series_free(gpointer p) {
    HostTrendSeries *s=p; if(!s)return;
    g_free(s->host); g_free(s->collector); g_free(s->metric); g_free(s->label); g_array_unref(s->points); g_free(s);
}
gboolean host_trend_add(HostTrendSeries *s,gint64 t,double v) {
    if(!s || t<=0 || !isfinite(v))return FALSE;
    if(s->points->len && t<=g_array_index(s->points,HostTrendPoint,s->points->len-1).timestamp)return FALSE;
    HostTrendPoint p={.timestamp=t,.value=v}; g_array_append_val(s->points,p); return TRUE;
}
gboolean host_trend_pressure(const HostTrendSeries *s, double threshold,
                             gint64 gap_limit, HostTrendStats *o) {
    if (!o) return FALSE;
    *o = (HostTrendStats){0};
    if (!s || !s->points->len) return FALSE;
    o->count = s->points->len;
    HostTrendPoint p = g_array_index(s->points, HostTrendPoint, 0), prev = p;
    o->first = p.timestamp;
    o->minimum = o->maximum = p.value;
    double mx=0, my=0, xx=0, xy=0;
    gint64 run=0;
    for (guint i=0; i<o->count; i++) {
        p = g_array_index(s->points, HostTrendPoint, i);
        double x=(p.timestamp-o->first)/86400.0, dx=x-mx, dy=p.value-my;
        mx += dx/(i+1); my += dy/(i+1);
        xx += dx*(x-mx); xy += dx*(p.value-my);
        o->minimum=MIN(o->minimum,p.value); o->maximum=MAX(o->maximum,p.value);
        gint64 gap=p.timestamp-prev.timestamp;
        o->max_gap=MAX(o->max_gap,gap);
        if (p.value>=threshold) {
            o->pressure_samples++;
            if (i && prev.value>=threshold && gap<=gap_limit) run+=gap;
            else run=0;
            o->longest_pressure=MAX(o->longest_pressure,run);
        } else run=0;
        prev=p;
    }
    o->average=my; o->last=p.timestamp; o->latest=p.value;
    o->slope_per_day=xx>0?xy/xx:0;
    return TRUE;
}

gboolean host_trend_stats(const HostTrendSeries *s, HostTrendStats *o) {
    return host_trend_pressure(s, INFINITY, 0, o);
}

/* New observations store an exact decimal string plus an explicit width.
 * Older rows are accepted only when Net-SNMP printed a typed counter. */
gboolean host_counter_parse(const char *bits_text, const char *raw, const char *display,
                            guint *bits, guint64 *value)
{
    if (!bits || !value) return FALSE;
    *bits = 0; *value = 0;
    guint width = 0;
    const char *p = NULL;
    if (bits_text && strcmp(bits_text, "null")) {
        if (!strcmp(bits_text,"32")) width=32;
        else if (!strcmp(bits_text,"64")) width=64;
        else return FALSE;
        p=raw;
    } else if (display) {
        if (g_str_has_prefix(display,"Counter32:")) { width=32; p=display+10; }
        else if (g_str_has_prefix(display,"Counter64:")) { width=64; p=display+10; }
        else if (g_str_has_prefix(display,"Counter:")) { width=32; p=display+8; }
    }
    if (!p) return FALSE;
    while (g_ascii_isspace(*p)) p++;
    if (!g_ascii_isdigit(*p)) return FALSE;
    errno=0;
    char *end=NULL;
    guint64 v=g_ascii_strtoull(p,&end,10);
    if (errno || end==p || (width==32 && v>G_MAXUINT32)) return FALSE;
    while (g_ascii_isspace(*end)) end++;
    if (*end) return FALSE;
    *bits=width; *value=v;
    return TRUE;
}

HostCounterTrend *host_counter_trend_new(const char *host,const char *oid)
{
    HostCounterTrend *c=g_new0(HostCounterTrend,1);
    c->rates=host_trend_series_new(host,"snmp",oid);
    return c;
}

void host_counter_trend_free(gpointer ptr)
{
    HostCounterTrend *c=ptr;
    if (!c) return;
    host_trend_series_free(c->rates);
    g_free(c);
}

void host_counter_trend_add(HostCounterTrend *c,gint64 at,guint bits,guint64 value,gint64 gap_limit)
{
    if (!c || at<=0) return;
    if (c->last && at<=c->last) return;
    c->last=at;
    if ((bits!=32 && bits!=64) || (bits==32 && value>G_MAXUINT32)) {
        c->invalid++; c->have_previous=FALSE; return;
    }
    if (!c->samples) c->first=at;
    c->samples++;
    gboolean changed=c->bits && c->bits!=bits;
    if (changed) c->type_changes++;
    if (c->have_previous && !changed) {
        gint64 gap=at-c->previous_time;
        guint64 delta=0;
        gboolean usable=TRUE, estimated=FALSE;
        if (gap>gap_limit) { c->gaps++; usable=FALSE; }
        else if (value>=c->previous_value) delta=value-c->previous_value;
        else {
            guint64 max=bits==32 ? G_MAXUINT32 : G_MAXUINT64;
            /* A decrease is not proof of a wrap. Only infer one near both
             * boundaries; other decreases are excluded as reset candidates. */
            if (c->previous_value>=max-max/10 && value<=max/10) {
                delta=(max-c->previous_value)+1+value;
                c->wraps++; estimated=TRUE;
            } else { c->decreases++; usable=FALSE; }
        }
        if (usable && host_trend_add(c->rates,at,(double)delta/(double)gap)) {
            HostTrendPoint *point=&g_array_index(c->rates->points,HostTrendPoint,c->rates->points->len-1);
            point->interval_start=c->previous_time;
            point->estimated=estimated;
            c->covered_seconds+=gap;
            c->total_delta+=(double)delta;
        }
    }
    c->bits=bits; c->previous_value=value; c->previous_time=at; c->have_previous=TRUE;
}
