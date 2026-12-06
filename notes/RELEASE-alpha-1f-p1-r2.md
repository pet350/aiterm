# AITerm 0.9.15-alpha-1f-p1-r2

Based on the user's modified r1 archive. The live upload trace confirms two
Gemini ingestion requests (30,315 and 1,372 bytes), followed by one synthesis.
The background analysis path remains unchanged.

## Changes
- Retain `/upload file` and route it directly to the chooser.
- Add File > Analyze File as an independent GUI entry point.
- Replace the icon-only flat upload button with an ordinary labeled GtkButton
  (with the same attachment icon), placed before the AI input box. Log signal
  connection, mapping/allocation/sensitivity, press and release. Preserve the
  user's callback and event-after trace.
- Bound the status label width and provide a full progress tooltip.
- Restore regression tests and release notes absent from the supplied archive.

## Validation and limits
- Pure C AutoChunk regression suite passed.
- The production button factory and chooser were exercised under GTK3/Xvfb
  with a minimal declaration shim, mocked application state and actual X11
  mouse press/release events; the chooser mapped and cancellation cleared it.
- The permanent chooser test also exercises the production button factory and
  clicked signal. Full application compilation and affected desktop testing
  remain outstanding. The underlying cause of the original missing mouse
  events has not been established. If the new button does not respond, use
  the menu or command and report the new mapping and event diagnostics.
