// part of aiterm project
// snmp_forward.h
// SNMP forwarding public interface
// By: Peter Talbott
// Assisted by: OpenAI
// December 2026

#ifndef SNMP_FORWARD_H
#define SNMP_FORWARD_H

#include "gui.h"
#include "snmp_forward_logic.h"

void snmp_forward_start(AppContext *app);
void snmp_forward_shutdown(AppContext *app);
void snmp_forward_set_enabled(AppContext *app, gboolean enabled);
void snmp_forward_set_auto(AppContext *app, gboolean automatic);
void snmp_forward_set_interval(AppContext *app, int seconds);
void snmp_forward_publish(AppContext *app, guint64 target_revision);
void snmp_forward_request(AppContext *app);
void snmp_forward_command(AppContext *app, const char *args);
void snmp_forward_settings(AppContext *app, GtkWindow *parent);

char *snmp_forward_status(AppContext *app);

#endif
