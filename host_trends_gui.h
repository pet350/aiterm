// part of the aiterm project
// host_trends_gui.h
// Header file for AI Host Trend analysis
// By: Peter Talbott
// Assisted by: OpenAI
// aiterm The terminal emulator with an AI Pane
// October 2026, November 2026
// AITerm alpha-1f: native Host Trends Manager.

#ifndef HOST_TRENDS_GUI_H
#define HOST_TRENDS_GUI_H

#include "appcontext.h"

// Function Prototypes
void host_trends_manager_show(AppContext *);
void host_trends_manager_show_host(AppContext *,const char *);
void host_trends_manager_shutdown(AppContext *);

#endif
