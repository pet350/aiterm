// AITerm alpha-1f: draw actual timestamped resource and SNMP rate series.
#include "host_chart.h"
#include "host_trends.h"
#include <math.h>
#include <string.h>

#define LEFT 88.0
#define RIGHT 18.0
#define TOP 24.0
#define BOTTOM 40.0
#define MAX_RESOURCE_GAP 900

static gboolean is_snmp(const HostTrendSeries *s) { return !strcmp(s->collector,"snmp"); }
static gboolean uptime(const HostTrendSeries *s) { return !strcmp(s->metric,"uptime_days"); }
static gboolean percent(const HostTrendSeries *s) { return g_str_has_suffix(s->metric,"_pct"); }
static double x_at(gint64 t,gint64 start,double span,double width)
{
    return LEFT+(double)(t-start)/span*(width-LEFT-RIGHT);
}
static double y_at(double v,double max,double height)
{
    return TOP+(1.0-v/max)*(height-TOP-BOTTOM);
}
static double axis_max(const HostTrendSeries *s)
{
    if (percent(s)) return 100;
    HostTrendStats st;
    if (!host_trend_stats(s,&st) || st.maximum<=0) return 1;
    double power=pow(10,floor(log10(st.maximum)));
    double norm=st.maximum/power;
    double top=(norm<=1?1:norm<=2?2:norm<=5?5:10)*power;
    return isfinite(top) && top>0 ? top : st.maximum;
}
static void tick_text(cairo_t *cr,double x,double y,const char *text,double align)
{
    cairo_text_extents_t ext;
    cairo_text_extents(cr,text,&ext);
    cairo_move_to(cr,x-align*ext.width-ext.x_bearing,y);
    cairo_show_text(cr,text);
}
static void format_tick(gint64 at,guint hours,char *buf,size_t size)
{
    GDateTime *dt=g_date_time_new_from_unix_local(at);
    gchar *text=dt?g_date_time_format(dt,hours<=24?"%H:%M":"%m-%d %H:%M"):NULL;
    g_strlcpy(buf,text?text:"?",size);
    g_free(text); if(dt)g_date_time_unref(dt);
}

/* Deterministic colors shared by legend and plot; retain index when hidden. */
void host_chart_color(guint index,gboolean dark,double *r,double *g,double *b)
{
    double h=fmod(index*0.618033988749895+0.58,1.0)*6.0;
    double v=dark?0.98:0.70, c=v*0.72, x=c*(1-fabs(fmod(h,2.0)-1)), m=v-c;
    double rr=0,gg=0,bb=0;
    switch ((int)h) {
        case 0: rr=c; gg=x; break;
        case 1: rr=x; gg=c; break;
        case 2: gg=c; bb=x; break;
        case 3: gg=x; bb=c; break;
        case 4: rr=x; bb=c; break;
        default: rr=c; bb=x; break;
    }
    *r=rr+m; *g=gg+m; *b=bb+m;
}
static HostTrendPoint latest(const HostTrendSeries *s)
{
    return g_array_index(s->points,HostTrendPoint,s->points->len-1);
}
GArray *host_chart_select(const GPtrArray *data,const char *metric)
{
    GArray *out=g_array_new(FALSE,FALSE,sizeof(HostChartSelection));
    if (!data || !metric) return out;
    for (guint i=0;i<data->len;i++) {
        const HostTrendSeries *s=g_ptr_array_index(data,i);
        if (strcmp(s->metric,metric) || !s->points->len) continue;
        guint j=0;
        for (;j<out->len;j++) {
            HostChartSelection *e=&g_array_index(out,HostChartSelection,j);
            if (strcmp(e->series->host,s->host)) continue;
            gint64 old=latest(e->series).timestamp, now=latest(s).timestamp;
            if (now>old || (now==old && !strcmp(s->collector,"local"))) { e->series=s; e->axis_max=axis_max(s); }
            break;
        }
        if (j==out->len) { HostChartSelection e={s,axis_max(s),TRUE}; g_array_append_val(out,e); }
    }
    return out;
}
guint host_chart_visible_count(const GArray *selection)
{
    guint n=0;
    if (selection) for (guint i=0;i<selection->len;i++)
        if (g_array_index(selection,HostChartSelection,i).visible) n++;
    return n;
}
static const HostTrendSeries *first_visible(const GArray *selection)
{
    if (selection) for (guint i=0;i<selection->len;i++) {
        HostChartSelection e=g_array_index(selection,HostChartSelection,i);
        if (e.visible) return e.series;
    }
    return NULL;
}
static double comparison_max(const GArray *selection)
{
    double max=0;
    for (guint i=0;i<selection->len;i++) {
        HostChartSelection e=g_array_index(selection,HostChartSelection,i);
        if (e.visible) max=MAX(max,e.axis_max);
    }
    return max>0?max:1;
}

static void draw_lines(cairo_t *cr,const HostTrendSeries *s,const GArray *selection,gint64 end,guint hours,
                     double width,double height,const GdkRGBA *fg)
{
    if (!cr || !fg || width<180 || height<120) return;
    cairo_save(cr);
    cairo_set_source_rgb(cr,fg->red,fg->green,fg->blue);
    cairo_select_font_face(cr,"Sans",CAIRO_FONT_SLANT_NORMAL,CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr,11);
    if (!s || !s->points->len || !hours) {
        tick_text(cr,width/2,height/2,"No chartable samples in this series",0.5);
        cairo_restore(cr); return;
    }
    double span=(double)hours*3600.0, max=selection?comparison_max(selection):axis_max(s);
    gint64 start=end-(gint64)span;
    double plot_right=width-RIGHT, plot_bottom=height-BOTTOM;
    char buf[64];
    cairo_set_line_width(cr,1);
    for (int i=0;i<=4;i++) {
        double y=TOP+(plot_bottom-TOP)*i/4.0;
        cairo_set_source_rgba(cr,fg->red,fg->green,fg->blue,0.17);
        cairo_move_to(cr,LEFT,y); cairo_line_to(cr,plot_right,y); cairo_stroke(cr);
        cairo_set_source_rgb(cr,fg->red,fg->green,fg->blue);
        g_snprintf(buf,sizeof(buf),percent(s)?"%.0f%%":"%.4g",max*(1.0-i/4.0));
        tick_text(cr,LEFT-8,y+4,buf,1);
    }
    int ticks=width<480?2:4;
    for (int i=0;i<=ticks;i++) {
        double x=LEFT+(plot_right-LEFT)*i/ticks;
        cairo_set_source_rgba(cr,fg->red,fg->green,fg->blue,0.13);
        cairo_move_to(cr,x,TOP); cairo_line_to(cr,x,plot_bottom); cairo_stroke(cr);
        cairo_set_source_rgb(cr,fg->red,fg->green,fg->blue);
        format_tick(start+(gint64)(span*i/ticks),hours,buf,sizeof(buf));
        tick_text(cr,x,plot_bottom+18,buf,i==0?0:i==ticks?1:0.5);
    }
    tick_text(cr,LEFT,14,is_snmp(s)?"Counter increments / second":percent(s)?"Utilization (%)":uptime(s)?"Uptime (days)":"Load average",0);
    tick_text(cr,plot_right,height-5,"Local time",1);
    cairo_save(cr);
    cairo_rectangle(cr,LEFT-1,TOP-1,plot_right-LEFT+2,plot_bottom-TOP+2); cairo_clip(cr);
    if (percent(s)) {
        double threshold=!strcmp(s->metric,"swap_pct")?50:90;
        double dash[]={5,4};
        cairo_set_source_rgb(cr,0.85,0.52,0.14); cairo_set_dash(cr,dash,2,0);
        cairo_move_to(cr,LEFT,y_at(threshold,max,height)); cairo_line_to(cr,plot_right,y_at(threshold,max,height));
        cairo_stroke(cr); cairo_set_dash(cr,NULL,0,0);
    }
    for (guint index=0;index<(selection?selection->len:1);index++) {
        if (selection) {
            HostChartSelection entry=g_array_index(selection,HostChartSelection,index);
            if (!entry.visible) continue;
            s=entry.series;
        }
        /* Use a contrasting blue in either light or dark GTK themes. */
        gboolean dark=(fg->red+fg->green+fg->blue)>1.5;
        double red=dark?0.35:0.06, green=dark?0.75:0.38, blue=dark?0.98:0.72;
        if (selection) host_chart_color(index,dark,&red,&green,&blue);
        cairo_set_source_rgb(cr,red,green,blue); cairo_set_line_width(cr,1.6);
        cairo_set_line_join(cr,CAIRO_LINE_JOIN_ROUND);
        if (is_snmp(s)) {
            /* Each interval is independent; never interpolate across resets or gaps. */
            for (guint i=0;i<s->points->len;i++) {
                HostTrendPoint p=g_array_index(s->points,HostTrendPoint,i);
                if (p.interval_start<=0 || p.interval_start>=p.timestamp) continue;
                if (p.estimated) { double dash[]={4,3}; if (!selection) cairo_set_source_rgb(cr,0.85,0.52,0.14); else cairo_set_source_rgb(cr,red,green,blue); cairo_set_dash(cr,dash,2,0); }
                else { cairo_set_source_rgb(cr,red,green,blue); cairo_set_dash(cr,NULL,0,0); }
                double y=y_at(p.value,max,height);
                cairo_move_to(cr,x_at(p.interval_start,start,span,width),y);
                cairo_line_to(cr,x_at(p.timestamp,start,span,width),y); cairo_stroke(cr);
            }
            cairo_set_dash(cr,NULL,0,0);
        } else {
            HostTrendPoint previous={0};
            for (guint i=0;i<s->points->len;i++) {
                HostTrendPoint p=g_array_index(s->points,HostTrendPoint,i);
                double x=x_at(p.timestamp,start,span,width), y=y_at(p.value,max,height);
                if (i && p.timestamp-previous.timestamp<=MAX_RESOURCE_GAP) cairo_line_to(cr,x,y);
                else cairo_move_to(cr,x,y);
                previous=p;
            }
            cairo_stroke(cr);
            /* Mark isolated samples, and all samples at manageable density. */
            for (guint i=0;i<s->points->len;i++) {
                HostTrendPoint p=g_array_index(s->points,HostTrendPoint,i);
                gboolean isolated=(i==0 || p.timestamp-g_array_index(s->points,HostTrendPoint,i-1).timestamp>MAX_RESOURCE_GAP) &&
                    (i+1==s->points->len || g_array_index(s->points,HostTrendPoint,i+1).timestamp-p.timestamp>MAX_RESOURCE_GAP);
                if (isolated || s->points->len<250) {
                    cairo_new_sub_path(cr); cairo_arc(cr,x_at(p.timestamp,start,span,width),y_at(p.value,max,height),2,0,2*G_PI);
                }
            }
            cairo_fill(cr);
        }
    }
    cairo_restore(cr);
    cairo_restore(cr);
}

/* Nearest resource point, or the rate interval actually containing the cursor.
 * No extrapolation through a counter discontinuity. Binary search for hover. */
gboolean host_chart_lookup(const HostTrendSeries *s,gint64 end,guint hours,
                           double width,double height,double x,HostTrendPoint *out)
{
    if (!s || !out || !s->points->len || !hours || width<180 || height<120 || x<LEFT || x>width-RIGHT) return FALSE;
    double span=(double)hours*3600.0;
    gint64 t=end-(gint64)span+(gint64)llround((x-LEFT)/(width-LEFT-RIGHT)*span);
    guint lo=0,hi=s->points->len;
    while(lo<hi) {
        guint mid=lo+(hi-lo)/2;
        if(g_array_index(s->points,HostTrendPoint,mid).timestamp<t)lo=mid+1;else hi=mid;
    }
    if(is_snmp(s)) {
        if(lo==s->points->len)return FALSE;
        HostTrendPoint p=g_array_index(s->points,HostTrendPoint,lo);
        if(p.interval_start<=0 || t<p.interval_start)return FALSE;
        *out=p; return TRUE;
    }
    if(lo==s->points->len || (lo>0 && t-g_array_index(s->points,HostTrendPoint,lo-1).timestamp<g_array_index(s->points,HostTrendPoint,lo).timestamp-t))lo--;
    HostTrendPoint p=g_array_index(s->points,HostTrendPoint,lo);
    /* Don't offer a stale point in the middle of a large blank area. */
    if(fabs((double)(p.timestamp-t))>MAX(1.0,MIN(450.0,span*12/(width-LEFT-RIGHT))))return FALSE;
    *out=p;return TRUE;
}

void host_chart_draw(cairo_t *cr,const HostTrendSeries *s,gint64 end,guint hours,
                     double width,double height,const GdkRGBA *fg)
{
    draw_lines(cr,s,NULL,end,hours,width,height,fg);
}
#define BAR_LEFT 190.0
#define BAR_RIGHT 78.0
static double bars_max(const GArray *selection)
{
    const HostTrendSeries *s=first_visible(selection);
    if (s && percent(s)) return 100;
    double max=0;
    for (guint i=0;i<selection->len;i++) {
        HostChartSelection e=g_array_index(selection,HostChartSelection,i);
        if (e.visible) max=MAX(max,latest(e.series).value);
    }
    return max>0?max:1;
}
void host_chart_compare_draw(cairo_t *cr,const GArray *selection,gint64 end,guint hours,
                             double width,double height,const GdkRGBA *fg,gboolean bars)
{
    const HostTrendSeries *s=first_visible(selection);
    if (!bars || !s) { draw_lines(cr,s,selection,end,hours,width,height,fg); return; }
    if (width<BAR_LEFT+BAR_RIGHT+30 || height<120) return;
    cairo_save(cr);
    cairo_set_font_size(cr,11);
    cairo_set_source_rgb(cr,fg->red,fg->green,fg->blue);
    tick_text(cr,BAR_LEFT,18,uptime(s)?"Latest uptime (days)":percent(s)?"Latest utilization (%)":is_snmp(s)?"Latest counter increments/s":"Latest load average",0);
    double max=bars_max(selection), plot=width-BAR_LEFT-BAR_RIGHT;
    guint n=host_chart_visible_count(selection), row=0;
    for (guint i=0;i<selection->len;i++) {
        HostChartSelection e=g_array_index(selection,HostChartSelection,i);
        if (!e.visible) continue;
        HostTrendPoint p=latest(e.series);
        double y=HOST_CHART_BAR_TOP+row++*HOST_CHART_BAR_ROW;
        double r,g,b; host_chart_color(i,(fg->red+fg->green+fg->blue)>1.5,&r,&g,&b);
        cairo_set_source_rgb(cr,fg->red,fg->green,fg->blue);
        cairo_save(cr); cairo_rectangle(cr,0,y,BAR_LEFT-8,HOST_CHART_BAR_ROW); cairo_clip(cr);
        tick_text(cr,4,y+17,e.series->host,0); cairo_restore(cr);
        cairo_set_source_rgba(cr,r,g,b,end-p.timestamp>900?0.45:0.95);
        cairo_rectangle(cr,BAR_LEFT,y+4,p.value/max*plot,18); cairo_fill(cr);
        if (p.estimated) { double dash[]={3,2}; cairo_set_dash(cr,dash,2,0); cairo_set_source_rgb(cr,fg->red,fg->green,fg->blue); cairo_rectangle(cr,BAR_LEFT,y+4,p.value/max*plot,18); cairo_stroke(cr); cairo_set_dash(cr,NULL,0,0); }
        char label[64]; g_snprintf(label,sizeof(label),"%.4g%s%s",p.value,percent(s)?"%":uptime(s)?"d":"",p.estimated?"*":"");
        cairo_set_source_rgb(cr,fg->red,fg->green,fg->blue);
        tick_text(cr,width-6,y+17,label,1);
    }
    for (guint i=0;i<=4;i++) {
        char text[32]; g_snprintf(text,sizeof(text),"%.4g",max*i/4.0);
        tick_text(cr,BAR_LEFT+plot*i/4.0,HOST_CHART_BAR_TOP+n*HOST_CHART_BAR_ROW+16,text,0.5);
    }
    cairo_restore(cr);
}
const HostTrendSeries *host_chart_compare_lookup(const GArray *selection,gint64 end,guint hours,
                             double width,double height,double x,double y,gboolean bars,HostTrendPoint *out)
{
    if (!selection || !out) return NULL;
    const HostTrendSeries *best=NULL; double distance=INFINITY;
    if (bars && (y<HOST_CHART_BAR_TOP || x<0 || x>width)) return NULL;
    if (!bars && (y<TOP || y>height-BOTTOM)) return NULL;
    double max=comparison_max(selection); guint row=0;
    for (guint i=0;i<selection->len;i++) {
        HostChartSelection e=g_array_index(selection,HostChartSelection,i);
        if (!e.visible) continue;
        if (bars) {
            if (floor((y-HOST_CHART_BAR_TOP)/HOST_CHART_BAR_ROW)==row++) { *out=latest(e.series); return e.series; }
        } else {
            HostTrendPoint p;
            if (host_chart_lookup(e.series,end,hours,width,height,x,&p)) {
                double d=fabs(y_at(p.value,max,height)-y);
                if (d<distance) { distance=d; *out=p; best=e.series; }
            }
        }
    }
    return best;
}
