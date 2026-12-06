# AITerm 0.9.15-alpha-1f-p1-r3

Based on the working r2 release. Restore the original icon-only paperclip
(`mail-attachment-symbolic`, `GTK_ICON_SIZE_BUTTON`) with the `flat` GTK
style class used by Send and Copy. Keep the r2 button position, signal
wiring, event diagnostics, bounded status label, File menu entry, and
`/upload file` command. No changes to the chooser or background worker.

Source diff and archive integrity checked. Full compilation and desktop
click/appearance testing remain outstanding (GTK3 development headers
are unavailable in the packaging environment). The exact cause of the
original mouse-event failure remains unknown.
