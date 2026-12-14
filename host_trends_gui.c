// part of the aiterm project
// host_trends.c
// AITerm alpha-1f: GTK3 chart window. All widgets and callbacks are main-thread owned.
// By: Peter Talbott
// Assisted by: OpenAI
// aiterm The terminal emulator with an AI Pane
// October 2026, November 2026, December 2026

#include "host_trends_gui.h"
#include "host_db.h"
#include "host_trends.h"
#include "host_chart.h"
#include <string.h>

static const char *metric_name(const HostTrendSeries *s)
{
    if (!strcmp(s->metric,"uptime_days"))return "Uptime (days)";
    if (!strcmp(s->metric,"load_avg"))return "Load average";
    if (!strcmp(s->metric,"memory_pct"))return "Memory utilization";
    if (!strcmp(s->metric,"swap_pct"))return "Swap utilization";
    if (!strcmp(s->metric,"disk_pct"))return "Root disk utilization";
    return s->label && *s->label?s->label:s->metric;
}

static HostTrendSeries *selected(HostTrendsManager *m)
{
    gint n=gtk_combo_box_get_active(GTK_COMBO_BOX(m->series));
    return m->data && n>=0 && (guint)n<m->data->len ? g_ptr_array_index(m->data,n) : NULL;
}

static gchar *series_id(const HostTrendSeries *s)
{
    return g_strdup_printf("%s/%s/%s",s->host,s->collector,s->metric);
}

static gchar *format_time(gint64 t)
{
    GDateTime *dt=g_date_time_new_from_unix_local(t);
    gchar *str=dt ? g_date_time_format(dt,"%Y-%m-%d %H:%M:%S %Z") : g_strdup("Unknown");
    if(dt) g_date_time_unref(dt);
    return str;
}

static gint view_mode(HostTrendsManager *m)
{
    return gtk_combo_box_get_active(GTK_COMBO_BOX(m->mode));
}

static const char *series_unit(const HostTrendSeries *s)
{
    return g_str_has_suffix(s->metric,"_pct") ? "%" : !strcmp(s->metric,"uptime_days") ? " days" : !strcmp(s->collector,"snmp") ? " count/s":"";
}

static void update_comparison_summary(HostTrendsManager *m)
{
    guint shown = host_chart_visible_count(m->comparison);
    guint available = m->comparison ? m->comparison->len : 0;
    guint stale = 0;
    GHashTable *hosts = g_hash_table_new(g_str_hash,g_str_equal);
    if (m->data) for (guint i=0;i<m->data->len;i++) {
        HostTrendSeries *s=g_ptr_array_index(m->data,i);
        if (s->points->len) g_hash_table_add(hosts,s->host);
    }
    guint returned=g_hash_table_size(hosts);g_hash_table_destroy(hosts);
    if (m->comparison) for (guint i=0;i<m->comparison->len;i++) {
        HostChartSelection e=g_array_index(m->comparison,HostChartSelection,i);
        if (e.visible && m->end-g_array_index(e.series->points,HostTrendPoint,e.series->points->len-1).timestamp>900) stale++;
    }
    gchar *msg=g_strdup_printf("%u of %u returned hosts have this metric | %u displayed | %u displayed samples older than 15 min at query time\n%s\nOne source per exact hostname; freshest valid series wins (local on ties). SNMP compares exact OIDs, not verified interface equivalence.",available,returned,shown,stale,
        view_mode(m)==2?"Latest stored values, not simultaneous readings. Dim bars = stale; * = estimated wrap.":"Shared time and value axes. Resource gaps >15 min break lines; dashed SNMP intervals = possible wraps.");
    gtk_label_set_text(GTK_LABEL(m->summary),msg);g_free(msg);
    gtk_label_set_text(GTK_LABEL(m->hover),"Move over a line or bar to inspect its host and sample time.");
    gtk_widget_set_size_request(m->drawing,320,view_mode(m)==2?MAX(240,(gint)(HOST_CHART_BAR_TOP+shown*HOST_CHART_BAR_ROW+HOST_CHART_BAR_BOTTOM)):240);
    gtk_widget_queue_draw(m->drawing);
}

static void legend_toggled(GtkToggleButton *button,gpointer data)
{
    HostTrendsManager *m=data;
    guint i=GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button),"chart-index"));
    if (!m->comparison || i>=m->comparison->len) return;
    g_array_index(m->comparison,HostChartSelection,i).visible=gtk_toggle_button_get_active(button);
    update_comparison_summary(m);
}

static void rebuild_comparison(HostTrendsManager *m)
{
    GList *children=gtk_container_get_children(GTK_CONTAINER(m->legend));
    for (GList *l=children;l;l=l->next) gtk_widget_destroy(GTK_WIDGET(l->data));
    g_list_free(children);
    if (m->comparison) g_array_unref(m->comparison);
    m->comparison=host_chart_select(m->data,gtk_combo_box_get_active_id(GTK_COMBO_BOX(m->metric)));
    GdkRGBA fg; GtkStyleContext *style=gtk_widget_get_style_context(m->drawing);
    gtk_style_context_get_color(style,gtk_style_context_get_state(style),&fg);
    for (guint i=0;i<m->comparison->len;i++) {
        HostChartSelection e=g_array_index(m->comparison,HostChartSelection,i);
        const HostTrendSeries *s=e.series;
        HostTrendPoint p=g_array_index(s->points,HostTrendPoint,s->points->len-1);
        gchar *at=format_time(p.timestamp);
        gchar *desc=g_strdup_printf("%s [%s]\n%.5g%s%s%s",s->host,s->collector,p.value,series_unit(s),p.estimated?" (estimated)":"",m->end-p.timestamp>900?" (stale)":"");
        gchar *escaped=g_markup_escape_text(desc,-1);
        double r,g,b;host_chart_color(i,(fg.red+fg.green+fg.blue)>1.5,&r,&g,&b);
        gchar *markup=g_strdup_printf("<span foreground=\"#%02x%02x%02x\">■</span> %s",(guint)(r*255),(guint)(g*255),(guint)(b*255),escaped);
        GtkWidget *check=gtk_check_button_new(), *label=gtk_label_new(NULL);
        gtk_label_set_markup(GTK_LABEL(label),markup);gtk_label_set_xalign(GTK_LABEL(label),0);
        gtk_container_add(GTK_CONTAINER(check),label);
        gchar *tooltip=g_strdup_printf("%s | %s | %s",at,metric_name(s),s->metric);
        gtk_widget_set_tooltip_text(check,tooltip);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(check),TRUE);
        g_object_set_data(G_OBJECT(check),"chart-index",GUINT_TO_POINTER(i));
        g_signal_connect(check,"toggled",G_CALLBACK(legend_toggled),m);
        gtk_box_pack_start(GTK_BOX(m->legend),check,FALSE,FALSE,0);
        g_free(at);g_free(desc);g_free(escaped);g_free(markup);g_free(tooltip);
    }
    gtk_widget_show_all(m->legend);
    GtkWidget *viewport=gtk_bin_get_child(GTK_BIN(m->legend_scroll));
    if (viewport) gtk_widget_show(viewport);
}

static void update_summary(HostTrendsManager *m);
static void on_view_changed(GtkComboBox *box,gpointer data)
{
    AppContext *app=data;HostTrendsManager *m=app->manager.host_trends;
    if (!m || m->loading) return;
    gboolean compare=view_mode(m)>0;
    gtk_widget_set_visible(m->series,!compare);
    gtk_widget_set_visible(m->metric,compare);
    gtk_widget_set_visible(m->legend_scroll,compare);
    if (compare) {
        if (GTK_WIDGET(box)==m->metric || !m->comparison) rebuild_comparison(m);
        update_comparison_summary(m);
    } else {gtk_widget_set_size_request(m->drawing,320,240);update_summary(m);}
}

static void update_summary(HostTrendsManager *m)
{
    if (view_mode(m)>0) {update_comparison_summary(m);return;}
    HostTrendSeries *s=selected(m); HostTrendStats st;
    GString *text=g_string_new(NULL);
    gtk_label_set_text(GTK_LABEL(m->hover),"Move over the plot to inspect a sample or interval.");
    if(s) {
        gboolean snmp=!strcmp(s->collector,"snmp");
        const char *unit=series_unit(s);
        g_string_append_printf(text,"%s  |  %s  |  %s",s->host,s->collector,metric_name(s));
        if(snmp)g_string_append_printf(text,"  (OID %s; last Counter%u)",s->metric,s->counter_bits);
        g_string_append_c(text,'\n');
        if(host_trend_stats(s,&st)) {
            gchar *at=format_time(st.last);
            g_string_append_printf(text,"%s: %u   Min: %.4g%s   Max: %.4g%s   %s mean: %.4g%s   Latest: %.4g%s\nLatest: %s",
                snmp?"Valid intervals":"Samples",st.count,st.minimum,unit,st.maximum,unit,
                snmp?"Time-weighted":"Sample",snmp?s->weighted_mean:st.average,unit,st.latest,unit,at);
            if(m->end-st.last>900)g_string_append(text,"  (older than 15 minutes at query time)");
            g_free(at);
        } else g_string_append(text,"No valid rate interval. Need two compatible counter samples.");
        if(snmp)g_string_append_printf(text,"\nCounter samples: %u   Possible wraps: %u   Other decreases: %u   Gaps: %u   Invalid/untyped: %u   Type changes: %u\nCoverage: %" G_GINT64_FORMAT " seconds. Dashed amber = estimated wrap; missing intervals are not plotted.",
            s->counter_samples,s->counter_wraps,s->counter_decreases,s->counter_gaps,s->counter_invalid,s->counter_type_changes,s->covered_seconds);
        else g_string_append(text,"\nLines break at gaps over 15 minutes. Dashed amber = fixed pressure threshold (utilization only).");
    } else g_string_append(text,"No selected series. Choose a host filter and load historical data.");
    gtk_label_set_text(GTK_LABEL(m->summary),text->str);g_string_free(text,TRUE);
    gtk_widget_queue_draw(m->drawing);
}

static void on_series_changed(GtkComboBox *box,gpointer data)
{
    AppContext *app=data; HostTrendsManager *m=app->manager.host_trends;
    if(m && GTK_WIDGET(box)==m->series && !m->loading)update_summary(m);
}

static gboolean on_draw(GtkWidget *widget,cairo_t *cr,gpointer data)
{
    AppContext *app=data;HostTrendsManager *m=app->manager.host_trends;
    if(!m || widget!=m->drawing)return FALSE;
    GtkStyleContext *style=gtk_widget_get_style_context(widget); GdkRGBA fg;
    gtk_style_context_get_color(style,gtk_style_context_get_state(style),&fg);
    gint w=gtk_widget_get_allocated_width(widget),h=gtk_widget_get_allocated_height(widget);
    gtk_render_background(style,cr,0,0,w,h);
    if (view_mode(m)>0) host_chart_compare_draw(cr,m->comparison,m->end,m->hours,w,h,&fg,view_mode(m)==2);
    else host_chart_draw(cr,selected(m),m->end,m->hours,w,h,&fg);
    return FALSE;
}

static gboolean on_motion(GtkWidget *widget,GdkEventMotion *event,gpointer data)
{
    AppContext *app=data;HostTrendsManager *m=app->manager.host_trends;
    if(!m || widget!=m->drawing)return FALSE;
    const HostTrendSeries *s=selected(m); HostTrendPoint p;
    gint w=gtk_widget_get_allocated_width(widget),h=gtk_widget_get_allocated_height(widget);
    gboolean found;
    if (view_mode(m)>0) {s=host_chart_compare_lookup(m->comparison,m->end,m->hours,w,h,event->x,event->y,view_mode(m)==2,&p);found=s!=NULL;}
    else found=host_chart_lookup(s,m->end,m->hours,w,h,event->x,&p);
    if(found) {
        gchar *at=format_time(p.timestamp), *msg;
        if(p.interval_start) {
            gchar *from=format_time(p.interval_start);
            msg=g_strdup_printf("%s [%s] | %s to %s: %.6g count/s%s",s->host,s->collector,from,at,p.value,p.estimated?" (estimated rollover)":"");
            g_free(from);
        } else msg=g_strdup_printf("%s [%s] | %s: %.6g%s",s->host,s->collector,at,p.value,series_unit(s));
        gtk_label_set_text(GTK_LABEL(m->hover),msg);g_free(msg);g_free(at);
    } else gtk_label_set_text(GTK_LABEL(m->hover),"No sample or valid rate interval at this time.");
    return FALSE;
}

static gboolean on_leave(GtkWidget *widget,GdkEventCrossing *event,gpointer data)
{
    (void)event;AppContext *app=data;HostTrendsManager *m=app->manager.host_trends;
    if(m && widget==m->drawing)gtk_label_set_text(GTK_LABEL(m->hover),"Move over the plot to inspect a sample or interval.");
    return FALSE;
}

static void chart_result(AppContext *app,const HostChartResult *result,const char *error,gpointer data)
{
    HostTrendsManager *m=app->manager.host_trends;
    if(!m || GPOINTER_TO_UINT(data)!=app->manager.host_trends_generation)return;
    /* Keep previous selection on refresh if its identity still exists. */
    HostTrendSeries *old=selected(m);gchar *id=old?series_id(old):NULL;
    gchar *metric_id=g_strdup(gtk_combo_box_get_active_id(GTK_COMBO_BOX(m->metric)));
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(m->series));
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(m->metric));
    /* Destroy legend rows and borrowed comparison entries before replacing data. */
    GList *children=gtk_container_get_children(GTK_CONTAINER(m->legend));
    for (GList *l=children;l;l=l->next) gtk_widget_destroy(GTK_WIDGET(l->data));
    g_list_free(children);
    if (m->comparison) {g_array_unref(m->comparison);m->comparison=NULL;}
    if(m->data)g_ptr_array_unref(m->data);
    m->data=NULL;
    if(result) {
        m->data=g_ptr_array_ref(result->series);m->end=result->end;m->hours=result->hours;
        gint pick=0;
        GHashTable *metrics=g_hash_table_new(g_str_hash,g_str_equal);
        for(guint i=0;i<m->data->len;i++) {
            HostTrendSeries *s=g_ptr_array_index(m->data,i);
            if (s->points->len && !g_hash_table_contains(metrics,s->metric)) {
                g_hash_table_add(metrics,s->metric);
                gchar *title=!strcmp(s->collector,"snmp")?g_strdup_printf("OID %s",s->metric):g_strdup(metric_name(s));
                gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(m->metric),s->metric,title);g_free(title);
            }
            gchar *key=series_id(s);
            gchar *name=!strcmp(s->collector,"snmp")?g_strdup_printf("%s | %s | %s",s->host,metric_name(s),s->metric):
                g_strdup_printf("%s | %s | %s",s->host,s->collector,metric_name(s));
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(m->series),key,name);
            if(id && !strcmp(id,key))pick=(gint)i;
            g_free(key);g_free(name);
        }
        if(m->data->len)gtk_combo_box_set_active(GTK_COMBO_BOX(m->series),pick);
        if ((!metric_id || !gtk_combo_box_set_active_id(GTK_COMBO_BOX(m->metric),metric_id)) &&
            !gtk_combo_box_set_active_id(GTK_COMBO_BOX(m->metric),"uptime_days"))
            gtk_combo_box_set_active(GTK_COMBO_BOX(m->metric),0);
        g_hash_table_destroy(metrics);
        gchar *at=format_time(m->end);
        gchar *msg=g_strdup_printf("%u series | %u-hour window ending %s%s%s%s",m->data->len,m->hours,at,
            result->row_cap?" | Row cap reached (200,000); history incomplete.":"",
            result->series_cap?" | Series cap reached (256). Narrow filter.":"",
            !m->data->len?" | No matching valid samples.":"");
        gtk_label_set_text(GTK_LABEL(m->status),msg);g_free(msg);g_free(at);
    } else gtk_label_set_text(GTK_LABEL(m->status),error?error:"Historical query failed.");
    g_free(metric_id);g_free(id);m->loading=FALSE;gtk_widget_set_sensitive(m->refresh,TRUE);
    gtk_widget_set_sensitive(m->mode,TRUE);gtk_widget_set_sensitive(m->metric,TRUE);
    rebuild_comparison(m);
    gtk_widget_set_sensitive(m->series,m->data && m->data->len>0);
    update_summary(m);
}

static void load_data(AppContext *app)
{
    HostTrendsManager *m=app->manager.host_trends;if(!m)return;
    const char *pattern=gtk_entry_get_text(GTK_ENTRY(m->pattern));
    if(strlen(pattern)>=sizeof(((HostDetails *)0)->hostname)) {
        gtk_label_set_text(GTK_LABEL(m->status),"Host pattern too long.");return;
    }
    const guint hours[]={1,6,24,168,720};
    gint period=gtk_combo_box_get_active(GTK_COMBO_BOX(m->period));
    if(period<0 || period>=5)period=2;
    guint generation=++app->manager.host_trends_generation;
    if(!generation)generation=++app->manager.host_trends_generation;
    m->loading=TRUE;
    gtk_widget_set_sensitive(m->refresh,FALSE);gtk_widget_set_sensitive(m->series,FALSE);
    gtk_widget_set_sensitive(m->mode,FALSE);gtk_widget_set_sensitive(m->metric,FALSE);
    gtk_label_set_text(GTK_LABEL(m->status),"Loading history asynchronously... Previous chart remains visible until the query finishes.");
    host_db_query_chart(app,*pattern?pattern:"*",hours[period],gtk_combo_box_get_active(GTK_COMBO_BOX(m->kind))==1,chart_result,GUINT_TO_POINTER(generation));
}

static void on_load(GtkWidget *widget,gpointer data)
{
    (void)widget;AppContext *app=data;HostTrendsManager *m=app->manager.host_trends;
    if(m && !m->loading)load_data(app);
}

static void on_destroy(GtkWidget *widget,gpointer data)
{
    AppContext *app=data;HostTrendsManager *m=app->manager.host_trends;
    if(!m || widget!=m->window)return;
    app->manager.host_trends=NULL;++app->manager.host_trends_generation;
    if(m->comparison)g_array_unref(m->comparison);
    if(m->data)g_ptr_array_unref(m->data);
    g_free(m);
}

static GtkWidget *left_label(const char *text)
{
    GtkWidget *w=gtk_label_new(text);gtk_label_set_xalign(GTK_LABEL(w),0);
    gtk_label_set_line_wrap(GTK_LABEL(w),TRUE);return w;
}

void host_trends_manager_show_host(AppContext *app,const char *pattern)
{
    if(!app || !app->gui.window)return;
    HostTrendsManager *m=app->manager.host_trends;
    if(m) {
        gtk_window_present(GTK_WINDOW(m->window));
        if(pattern && *pattern) { gtk_entry_set_text(GTK_ENTRY(m->pattern),pattern);load_data(app); }
        return;
    }
    m=g_new0(HostTrendsManager,1);app->manager.host_trends=m;
    m->window=gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(m->window),"Host Trends Manager");
    gtk_window_set_default_size(GTK_WINDOW(m->window),1150,680);
    gtk_window_set_transient_for(GTK_WINDOW(m->window),GTK_WINDOW(app->gui.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(m->window),TRUE);
    gtk_style_context_add_class(gtk_widget_get_style_context(m->window),"session-dialog");
    g_signal_connect(m->window,"destroy",G_CALLBACK(on_destroy),app);
    GtkWidget *root=gtk_box_new(GTK_ORIENTATION_VERTICAL,10);
    gtk_container_set_border_width(GTK_CONTAINER(root),14);gtk_container_add(GTK_CONTAINER(m->window),root);
    GtkWidget *controls=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);
    gtk_box_pack_start(GTK_BOX(root),controls,FALSE,FALSE,0);
    gtk_box_pack_start(GTK_BOX(controls),gtk_label_new("Host / glob"),FALSE,FALSE,0);
    m->pattern=gtk_entry_new();gtk_entry_set_text(GTK_ENTRY(m->pattern),pattern&&*pattern?pattern:"*");
    gtk_entry_set_max_length(GTK_ENTRY(m->pattern),sizeof(((HostDetails *)0)->hostname)-1);
    gtk_box_pack_start(GTK_BOX(controls),m->pattern,TRUE,TRUE,0);
    m->kind=gtk_combo_box_text_new();gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m->kind),"Resources (local / SSH)");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m->kind),"SNMP counter rates");gtk_combo_box_set_active(GTK_COMBO_BOX(m->kind),0);
    gtk_box_pack_start(GTK_BOX(controls),m->kind,FALSE,FALSE,0);
    m->period=gtk_combo_box_text_new();const char *periods[]={"1 hour","6 hours","24 hours","7 days","30 days"};
    for(guint i=0;i<G_N_ELEMENTS(periods);i++)gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m->period),periods[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(m->period),2);gtk_box_pack_start(GTK_BOX(controls),m->period,FALSE,FALSE,0);
    m->refresh=gtk_button_new_with_label("Load / Refresh");gtk_box_pack_start(GTK_BOX(controls),m->refresh,FALSE,FALSE,0);
    g_signal_connect(m->refresh,"clicked",G_CALLBACK(on_load),app);g_signal_connect(m->pattern,"activate",G_CALLBACK(on_load),app);
    m->status=left_label("Historical telemetry, calculated locally.");gtk_box_pack_start(GTK_BOX(root),m->status,FALSE,FALSE,0);
    GtkWidget *views=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);gtk_box_pack_start(GTK_BOX(root),views,FALSE,FALSE,0);
    m->mode=gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m->mode),"Individual host");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m->mode),"Compare hosts: history");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m->mode),"Compare hosts: latest values");
    gtk_combo_box_set_active(GTK_COMBO_BOX(m->mode),0);gtk_box_pack_start(GTK_BOX(views),m->mode,FALSE,FALSE,0);
    m->metric=gtk_combo_box_text_new();gtk_widget_set_no_show_all(m->metric,TRUE);gtk_box_pack_start(GTK_BOX(views),m->metric,TRUE,TRUE,0);
    m->series=gtk_combo_box_text_new();gtk_widget_set_hexpand(m->series,TRUE);gtk_box_pack_start(GTK_BOX(views),m->series,TRUE,TRUE,0);
    g_signal_connect(m->series,"changed",G_CALLBACK(on_series_changed),app);
    m->drawing=gtk_drawing_area_new();gtk_widget_set_size_request(m->drawing,320,240);
    gtk_widget_add_events(m->drawing,GDK_POINTER_MOTION_MASK|GDK_LEAVE_NOTIFY_MASK);
    g_signal_connect(m->drawing,"draw",G_CALLBACK(on_draw),app);g_signal_connect(m->drawing,"motion-notify-event",G_CALLBACK(on_motion),app);g_signal_connect(m->drawing,"leave-notify-event",G_CALLBACK(on_leave),app);
    GtkWidget *chart_row=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);gtk_box_pack_start(GTK_BOX(root),chart_row,TRUE,TRUE,0);
    m->plot_scroll=gtk_scrolled_window_new(NULL,NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(m->plot_scroll),GTK_POLICY_AUTOMATIC,GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(m->plot_scroll),m->drawing);gtk_box_pack_start(GTK_BOX(chart_row),m->plot_scroll,TRUE,TRUE,0);
    m->legend_scroll=gtk_scrolled_window_new(NULL,NULL);gtk_widget_set_size_request(m->legend_scroll,235,-1);
    gtk_widget_set_no_show_all(m->legend_scroll,TRUE);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(m->legend_scroll),GTK_POLICY_AUTOMATIC,GTK_POLICY_AUTOMATIC);
    m->legend=gtk_box_new(GTK_ORIENTATION_VERTICAL,4);gtk_container_add(GTK_CONTAINER(m->legend_scroll),m->legend);
    gtk_box_pack_start(GTK_BOX(chart_row),m->legend_scroll,FALSE,TRUE,0);
    g_signal_connect(m->mode,"changed",G_CALLBACK(on_view_changed),app);
    g_signal_connect(m->metric,"changed",G_CALLBACK(on_view_changed),app);
    m->hover=left_label("");gtk_box_pack_start(GTK_BOX(root),m->hover,FALSE,FALSE,0);
    m->summary=left_label("");gtk_box_pack_start(GTK_BOX(root),m->summary,FALSE,FALSE,0);
    GtkWidget *footer=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);
    GtkWidget *note=left_label("Stored samples only. SNMP wraps are estimates; hidden wraps and unrecorded failures may be missed.");
    gtk_box_pack_start(GTK_BOX(footer),note,TRUE,TRUE,0);
    GtkWidget *close=gtk_button_new_with_label("Close");gtk_box_pack_end(GTK_BOX(footer),close,FALSE,FALSE,0);
    g_signal_connect_swapped(close,"clicked",G_CALLBACK(gtk_widget_destroy),m->window);
    gtk_box_pack_start(GTK_BOX(root),footer,FALSE,FALSE,0);
    gtk_widget_show_all(m->window);update_summary(m);load_data(app);
}

void host_trends_manager_show(AppContext *app){host_trends_manager_show_host(app,NULL);}
void host_trends_manager_shutdown(AppContext *app)
{
    if(app && app->manager.host_trends)gtk_widget_destroy(app->manager.host_trends->window);
}
