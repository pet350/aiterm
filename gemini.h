// Part of project: aiterm
// gemini.h
// C Program header file for gemini  functions
// By: Peter Talbott
// With assistance from Gemini and OpenAI
// April, May 2026

#ifndef GEMINI_H
#define GEMINI_H

#include "gui.h"
#include "xml_tagging.h"

//typedef struct AppContext AppContext;

// Function prototypes
char* perform_gemini_request(AppContext *app, const char *prompt, const char *terminal_context);
char* perform_gemini_request_ex(AppContext *app, const char *prompt, const char *terminal_context, gboolean include_history);
char* perform_gemini_request_ex_types(AppContext *app, const char *prompt, const char *terminal_context, gboolean include_history, TagType prompt_type, TagType context_type);
char* perform_gemini_send_directives(AppContext *app);
char* send_to_gemini(AppContext *app, const char *prompt);
char* gemini_list_models(AppContext *app);

void gemini_directive_invalidate(AppContext *app);

gpointer ai_thread_func(gpointer data);

#endif


