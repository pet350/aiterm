# AITerm 0.9.15-alpha-1f-p1-r4

Appearance-only revision based on r3. Apply the existing `session-dialog`
CSS class to the file chooser and content area. Add a scoped
`file-upload-dialog` class for the GTK file browser, sidebar, toolbar,
header, selection and disabled states. No changes to button placement,
flat paperclip styling, event wiring, upload worker or AutoChunk logic.

The complete application stylesheet was parsed by the GTK3 runtime and a
standalone file chooser with the production style classes was mapped under
Xvfb; its dark background was verified. The existing chooser smoke test
now checks the style classes as well. Full application compilation and
native desktop appearance testing remain outstanding because the development
headers are unavailable in the packaging environment.
