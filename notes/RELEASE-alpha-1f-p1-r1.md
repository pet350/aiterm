# AITerm 0.9.15-alpha-1f-p1-r1

File chooser revision of alpha-1f-p1. Reported symptom: paperclip click did not
open the file chooser. Source comparison confirmed the signal was still wired
and the constructor unchanged from 1f; exact cause on the user's desktop is
not established.

- `file_upload_dialog.c` creates and explicitly shows/presents a nonmodal
  GTK3 chooser, handles its response without a nested GTK event loop, and
  dispatches the selected path to the existing background worker only after
  destroying the chooser. Repeated clicks present the existing chooser.
- The chooser pointer lives in `FileUploadContext`; destroy and shutdown clear
  it. Active upload clicks still report progress instead of starting a second job.
- Debug logs distinguish click, active-job guard, constructor, map, response
  and dispatch. No file content is logged by this change.
- Makefile generates and includes header dependencies (-MMD -MP); clean removes
  .d files. A clean rebuild is required for the changed AppContext layout.
- Added `make test-file-upload-dialog` (requires a GTK display).

The chooser smoke test passed under Xvfb with actual GTK3/GLib runtime libraries,
minimal declaration shims and mocked worker dispatch. Full application build and
live desktop/provider tests remain outstanding. No worker, chunk planner, chart,
SQL schema or provider implementation changes.

If the chooser still does not appear, enable debug and collect the `[UPLOAD]`
lines immediately after one paperclip click. `mapped=1` means GTK mapped the
widget, not necessarily that the desktop window manager made it visible.
