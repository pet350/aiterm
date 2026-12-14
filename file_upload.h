// Part of project: aiterm
// file_upload.h
// Header file for uploading files to AI to be examined
// By: Peter Talbott
// With assistance from OpenAI
// December 2026

#ifndef FILE_UPLOAD_H
#define FILE_UPLOAD_H

#include "appcontext.h"

GtkWidget *file_upload_create_button(AppContext *app, GCallback clicked);

void upload_button_mapped(GtkWidget *widget, gpointer data);
void file_upload_show_chooser(AppContext *app);
void file_upload_close_chooser(AppContext *app);
void file_upload_start(AppContext *app, const char *filename);
void file_upload_status(AppContext *app, const char *args);
void file_upload_cancel(AppContext *app, const char *args);
void file_upload_shutdown(AppContext *app);

gboolean file_upload_worker_active(void);
gboolean file_upload_cancelled(void);

void file_upload_progress(guint completed, guint total);

int file_upload_curl_progress(void *data, curl_off_t dt, curl_off_t dn, curl_off_t ut, curl_off_t un);

#endif
