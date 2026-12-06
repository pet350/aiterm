# AITerm 0.9.15-alpha-1f-p1

Maintenance release based on tested alpha-1f. No charting, Host DB schema,
collector or host-trend algorithm changes. No additional build dependencies.

## Background file analysis

- `file_upload.c/h` owns a joinable worker and main-loop progress timer.
  The file chooser remains on GTK; file reading, planning and provider dispatch
  are on the worker. Completion joins the finished worker and frees the job;
  shutdown cancels and joins before AppContext or provider resources are freed.
- `FileUploadContext` / `FileUploadJob` are defined in `appcontext.h`.
  Atomic progress and cancellation; one reserved AI processing slot.
- `/upload status` and `/upload cancel`; clicking the paperclip during a job
  displays its status. Existing terminals, local commands and managers remain
  available. A second AI request is not run concurrently. Provider changes/tests
  and configuration reload are deferred until the upload has finished.
- Nonempty regular UTF-8 text files, maximum 1 MiB input. NUL-containing, empty,
  oversized and unreadable files are rejected. The provider budget may impose a
  substantially smaller accepted file size.
- Filename in a short instruction, contents in separate `TAG_FILE` context.
  No unrelated terminal capture or session history. Output is read-only, does
  not execute commands or navigate tabs, and is not automatically saved to the
  conversational DB. Re-upload for analysis of the original contents later.
- Cancellation checks file reads, libcurl transfer progress, rate-limit waits,
  retry backoff and chunk boundaries. Upload retries are capped at 3 attempts
  per HTTP call and backoff at 60 seconds. Cancellation is cooperative; DNS,
  filesystem or other blocking system calls may take time to return. Already
  submitted provider work may incur charges.

## Shared AutoChunk planning

- New `chunk_budget.c/h` supplies one conservative logical text-byte capacity
  calculation for the dispatcher and both provider implementations.
- Reserves 1536 bytes for protocol/markup and an additional 768 bytes when
  planning ingestion and synthesis instructions. No secondary splitting or
  silently discarded subchunks. Ordinary conversational history remains bounded.
- Plans all source chunks before any request; maximum 32 ingestion passes
  (plus one synthesis), minimum viable capacity, enough room for each digest.
  Contiguous non-overlapping chunks prefer UTF-8-safe near-end newlines.
- Each complete source range is dispatched once logically; HTTP retries or
  Gemini interaction fallback may cause additional network attempts. Synthesis
  uses bounded summaries, not full original file text. Truncated digests are
  labeled; failed ingestion stops rather than silently omitting bytes.
- Fix rapid-input path that could release a busy slot it did not own, and
  `/reset state` requests cancellation instead of clearing an active upload.
- Provider snapshot TLS now destroys replaced/cleared snapshots; retry success
  paths and legacy AutoChunk early returns release their debug allocations.
- Logical text-byte estimates are not exact serialized JSON size or model token
  counts. A live provider can still reject an otherwise planned request.

## Tests

```
make clean && make
make test-host-counter
make test-host-report
make test-host-chart
make test-auto-chunk
make test-file-upload
```

The pure C planner tests cover 1 KiB, 33 KB, 128 KiB and 1 MiB against all three
provider budgets, UTF-8 boundaries, complete source coverage, tiny budget
rejection, synthesis sizing and pass limits. The upload lifecycle test uses
real GLib threads/main loop and mocked provider/GUI callbacks. On the development
container it passed with ASan/UBSan using a minimal GLib declaration shim.
Full application compilation and live GTK/provider testing remain outstanding
in that container because GTK/GLib/VTE development headers are unavailable.

Next: alpha-1g multi-host comparative charts and historical uptime.
