// Part of project: aiterm
// host_health_gui.c
// Native GTK infrastructure health dashboard
// By: Peter Talbott
// With assistance from OpenAI
// December 2026
#include "host_health.h"
#include "host_trends_gui.h"
#include "host_analysis_gui.h"
#include <string.h>

enum { C_HOST,C_STATE,C_ROLE,C_EXPECT,C_MAINT,C_MEM,C_DISK,C_SWAP,C_SERVICES,C_HELD,C_PENDING,C_INDEX,C_COUNT };
static gboolean selected(HostHealthManager *m,guint *index)
{
    GtkTreeModel *model;GtkTreeIter iter;
    GtkTreeSelection *sel=gtk_tree_view_get_selection(GTK_TREE_VIEW(m->tree));
    if(!gtk_tree_selection_get_selected(sel,&model,&iter))return FALSE;
    gtk_tree_model_get(model,&iter,C_INDEX,index,-1);
    return m->snapshot && *index<m->snapshot->rows->len;
}
static void details_changed(GtkTreeSelection *selection,gpointer data)
{
    (void)selection;AppContext *app=data;HostHealthManager *m=app->manager.host_health;guint index;
    if(!m)return;
    gchar *text=selected(m,&index)?host_health_row_text(&g_array_index(m->snapshot->rows,HostHealthRow,index),m->snapshot->at):g_strdup("Select a host to inspect its latest evidence.");
    gchar *valid=g_utf8_make_valid(text,-1);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(m->details)),valid,-1);
    gtk_widget_set_sensitive(m->trends,selected(m,&index));g_free(valid);g_free(text);
}
static void percentage(char out[24],double v){if(v<0)g_strlcpy(out,"n/a",24);else g_snprintf(out,24,"%.1f%%",v);}
static void populate(HostHealthManager *m,const char *keep)
{
    gtk_list_store_clear(m->store);
    if(!m->snapshot)return;
    gchar *query=g_ascii_strdown(gtk_entry_get_text(GTK_ENTRY(m->search)),-1);
    gint filter=gtk_combo_box_get_active(GTK_COMBO_BOX(m->filter));guint shown=0;
    GtkTreeIter chosen;gboolean found=FALSE;
    for(guint i=0;i<m->snapshot->rows->len;i++) {
        HostHealthRow *r=&g_array_index(m->snapshot->rows,HostHealthRow,i);
        gchar *name=g_ascii_strdown(r->hostname,-1);gboolean match=strstr(name,query)!=NULL;g_free(name);
        if(!match || (filter>=1 && filter<=HEALTH_COUNT && r->state!=(HostHealthState)(filter-1)) || (filter==HEALTH_COUNT+1 && !r->maintenance) || (filter==HEALTH_COUNT+2 && !r->snmp_held) || (filter==HEALTH_COUNT+3 && !r->pending))continue;
        char mem[24],disk[24],swap[24],services[24];
        if(r->failed_services<0)g_strlcpy(services,r->systemd_error?"Error":"n/a",sizeof(services));else g_snprintf(services,sizeof(services),"%d",r->failed_services);
        percentage(mem,r->memory);percentage(disk,r->disk);percentage(swap,r->swap);
        GtkTreeIter iter;gtk_list_store_append(m->store,&iter);
        gtk_list_store_set(m->store,&iter,C_HOST,r->hostname,C_STATE,host_health_name(r->state),C_ROLE,r->role,C_EXPECT,r->expectation,C_MAINT,r->maintenance?"Active":"No",C_MEM,mem,C_DISK,disk,C_SWAP,swap,C_SERVICES,services,C_HELD,r->snmp_held,C_PENDING,r->pending,C_INDEX,i,-1);
        if(keep && !g_ascii_strcasecmp(keep,r->hostname)){chosen=iter;found=TRUE;}
        shown++;
    }
    g_free(query);
    gchar *summary=host_health_summary(m->snapshot);
    gchar *text=g_strdup_printf("%s\nShowing %u of %u hosts | Freshness: host %us / SNMP %us | Observed does not guarantee service health",summary,shown,m->snapshot->rows->len,m->snapshot->host_window,m->snapshot->snmp_window);
    gtk_label_set_text(GTK_LABEL(m->summary),text);g_free(summary);g_free(text);
    GtkTreeSelection *sel=gtk_tree_view_get_selection(GTK_TREE_VIEW(m->tree));
    if(found)gtk_tree_selection_select_iter(sel,&chosen);
    else if(gtk_tree_model_get_iter_first(GTK_TREE_MODEL(m->store),&chosen))gtk_tree_selection_select_iter(sel,&chosen);
    details_changed(sel,m->app);
}
static gchar *selected_name(HostHealthManager *m)
{
    guint i;return selected(m,&i)?g_strdup(g_array_index(m->snapshot->rows,HostHealthRow,i).hostname):NULL;
}
static void refresh(HostHealthManager *m)
{
    gchar *keep=selected_name(m);
    gtk_list_store_clear(m->store);
    host_health_snapshot_free(m->snapshot);m->snapshot=host_health_snapshot(m->app);
    populate(m,keep);g_free(keep);
}
static void on_refresh(GtkWidget *w,gpointer data){(void)w;AppContext *app=data;if(app->manager.host_health)refresh(app->manager.host_health); }
static void on_filter(GtkWidget *w,gpointer data){(void)w;AppContext *app=data;HostHealthManager *m=app->manager.host_health;if(!m)return;gchar *keep=selected_name(m);populate(m,keep);g_free(keep);}
static gboolean tick(gpointer data)
{
    HostHealthManager *m=data;
    if(gtk_widget_get_mapped(m->window)&&gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(m->auto_refresh)))refresh(m);
    return G_SOURCE_CONTINUE;
}
static void on_trends(GtkButton *b,gpointer data){(void)b;AppContext *app=data;HostHealthManager *m=app->manager.host_health;if(!m)return;gchar *name=selected_name(m);if(name)host_trends_manager_show_host(m->app,name);g_free(name);}
static void on_manager(GtkButton *b,gpointer data){(void)b;host_analysis_manager_show(data);}
static void on_destroy(GtkWidget *w,gpointer data)
{
    AppContext *app=data;HostHealthManager *m=app->manager.host_health;
    if(!m||m->window!=w)return;
    app->manager.host_health=NULL;
    if(m->timer)g_source_remove(m->timer);
    host_health_snapshot_free(m->snapshot);g_free(m);
}
void host_health_manager_show(AppContext *app)
{
    if(!app||!app->gui.window)return;
    if(app->manager.host_health){gtk_window_present(GTK_WINDOW(app->manager.host_health->window));return;}
    HostHealthManager *m=g_new0(HostHealthManager,1);m->app=app;app->manager.host_health=m;
    m->window=gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(m->window),"Infrastructure Health Dashboard");
    gtk_window_set_default_size(GTK_WINDOW(m->window),1180,680);
    gtk_window_set_transient_for(GTK_WINDOW(m->window),GTK_WINDOW(app->gui.window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(m->window),TRUE);
    gtk_style_context_add_class(gtk_widget_get_style_context(m->window),"session-dialog");
    GtkWidget *root=gtk_box_new(GTK_ORIENTATION_VERTICAL,8);gtk_container_set_border_width(GTK_CONTAINER(root),10);gtk_container_add(GTK_CONTAINER(m->window),root);
    m->summary=gtk_label_new("");gtk_label_set_xalign(GTK_LABEL(m->summary),0);gtk_label_set_line_wrap(GTK_LABEL(m->summary),TRUE);gtk_box_pack_start(GTK_BOX(root),m->summary,FALSE,FALSE,0);
    GtkWidget *controls=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);gtk_box_pack_start(GTK_BOX(root),controls,FALSE,FALSE,0);
    m->search=gtk_search_entry_new();gtk_entry_set_placeholder_text(GTK_ENTRY(m->search),"Filter hostname");gtk_box_pack_start(GTK_BOX(controls),m->search,TRUE,TRUE,0);
    m->filter=gtk_combo_box_text_new();const char *choices[]={"All hosts","Attention","Observed","Unknown","Paused","Maintenance","Held SNMP","Pending events"};
    for(guint i=0;i<G_N_ELEMENTS(choices);i++)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(m->filter),choices[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(m->filter),0);gtk_box_pack_start(GTK_BOX(controls),m->filter,FALSE,FALSE,0);
    m->auto_refresh=gtk_check_button_new_with_label("Auto refresh (15s)");gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(m->auto_refresh),TRUE);gtk_box_pack_start(GTK_BOX(controls),m->auto_refresh,FALSE,FALSE,0);
    GtkWidget *button=gtk_button_new_with_label("Refresh Display");gtk_box_pack_start(GTK_BOX(controls),button,FALSE,FALSE,0);g_signal_connect(button,"clicked",G_CALLBACK(on_refresh),app);
    GtkWidget *paned=gtk_paned_new(GTK_ORIENTATION_VERTICAL);gtk_box_pack_start(GTK_BOX(root),paned,TRUE,TRUE,0);
    m->store=gtk_list_store_new(C_COUNT,G_TYPE_STRING,G_TYPE_STRING,G_TYPE_STRING,G_TYPE_STRING,G_TYPE_STRING,G_TYPE_STRING,G_TYPE_STRING,G_TYPE_STRING,G_TYPE_STRING,G_TYPE_UINT,G_TYPE_UINT,G_TYPE_UINT);
    m->tree=gtk_tree_view_new_with_model(GTK_TREE_MODEL(m->store));g_object_unref(m->store);
    const char *titles[]={"Hostname","Health","Role","Expected","Maintenance","Memory","Disk","Swap","Failed services","Held OIDs","Pending events"};
    for(guint i=0;i<G_N_ELEMENTS(titles);i++){
        GtkCellRenderer *cell=gtk_cell_renderer_text_new();GtkTreeViewColumn *col=gtk_tree_view_column_new_with_attributes(titles[i],cell,"text",i,NULL);
        if(i!=C_MEM&&i!=C_DISK&&i!=C_SWAP&&i!=C_SERVICES)gtk_tree_view_column_set_sort_column_id(col,i);
        gtk_tree_view_column_set_resizable(col,TRUE);gtk_tree_view_append_column(GTK_TREE_VIEW(m->tree),col);
    }
    gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(m->store),C_STATE,GTK_SORT_ASCENDING);
    GtkWidget *scroll=gtk_scrolled_window_new(NULL,NULL);gtk_container_add(GTK_CONTAINER(scroll),m->tree);gtk_paned_pack1(GTK_PANED(paned),scroll,TRUE,FALSE);
    m->details=gtk_text_view_new();gtk_text_view_set_editable(GTK_TEXT_VIEW(m->details),FALSE);gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(m->details),FALSE);gtk_text_view_set_monospace(GTK_TEXT_VIEW(m->details),TRUE);gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(m->details),GTK_WRAP_WORD_CHAR);
    scroll=gtk_scrolled_window_new(NULL,NULL);gtk_container_add(GTK_CONTAINER(scroll),m->details);gtk_paned_pack2(GTK_PANED(paned),scroll,TRUE,FALSE);gtk_paned_set_position(GTK_PANED(paned),350);
    GtkWidget *buttons=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);gtk_box_pack_start(GTK_BOX(root),buttons,FALSE,FALSE,0);
    m->trends=gtk_button_new_with_label("Selected Host Trends");gtk_box_pack_start(GTK_BOX(buttons),m->trends,FALSE,FALSE,0);g_signal_connect(m->trends,"clicked",G_CALLBACK(on_trends),app);
    button=gtk_button_new_with_label("Host Analysis Manager");gtk_box_pack_start(GTK_BOX(buttons),button,FALSE,FALSE,0);g_signal_connect(button,"clicked",G_CALLBACK(on_manager),app);
    button=gtk_button_new_with_label("Close");gtk_box_pack_end(GTK_BOX(buttons),button,FALSE,FALSE,0);g_signal_connect_swapped(button,"clicked",G_CALLBACK(gtk_widget_destroy),m->window);
    GtkTreeSelection *sel=gtk_tree_view_get_selection(GTK_TREE_VIEW(m->tree));gtk_tree_selection_set_mode(sel,GTK_SELECTION_SINGLE);
    g_signal_connect(sel,"changed",G_CALLBACK(details_changed),app);
    g_signal_connect(m->search,"search-changed",G_CALLBACK(on_filter),app);g_signal_connect(m->filter,"changed",G_CALLBACK(on_filter),app);
    g_signal_connect(m->window,"destroy",G_CALLBACK(on_destroy),app);
    refresh(m);gtk_widget_show_all(m->window);m->timer=g_timeout_add_seconds(15,tick,m);
}
void host_health_manager_shutdown(AppContext *app){if(app&&app->manager.host_health)gtk_widget_destroy(app->manager.host_health->window);}
