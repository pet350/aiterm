# AITerm 0.9.15-alpha-1e

Historical intelligence in read-only AI reports, based on the user's modified
`aiterm-0.9.15-alpha-1d.tar(1).gz` source archive.

## Report preparation

- Reuses the existing asynchronous `host_db_query_trends` and
  `host_db_query_snmp_trends` interfaces. No new SQL schema, workers, libraries
  or AI requests for trend arithmetic.
- Manual reports use the requested pattern; periodic reports use all hosts;
  event reports query the affected hosts from the existing two-event batch.
- Resource history covers seven days; SNMP counter history covers 24 hours.
  Current observations are captured when preparation starts.
- At most four serial history queries per report. The existing 45-second
  preparation deadline (checked by the 5-second report scheduler) allows
  incomplete-history reports. Query failures are passed through as evidence
  limitations. Late query callbacks are ignored via a generation token.
  Already queued SQL reads are not cancelled. A preparation older than 120
  seconds is discarded and reconsidered on the next scheduler cycle.
- Report preparation does not claim `sys.is_processing`. The provider slot is
  reserved only at dispatch. Existing manual/periodic/event report semantics,
  successful event acknowledgement and read-only provider callback remain.
- The provider context reserves 4096 bytes for other request overhead, capped
  at 48000 context bytes; 50% is assigned to snapshots/events, 30% to resource
  trends and 20% to SNMP trends. Sections and event host shares are bounded
  independently, shortened at complete line boundaries with an omission marker.
  This is not a severity-ranked summary. For a wide inventory or a small
  provider context budget, use narrower manual patterns to inspect omitted
  evidence. Existing case-sensitive historical filtering and query caps apply.
- `HostReportPreparation` is defined in `appcontext.h`, with preparation state
  owned by `HostReportContext`. Per-report data is independently allocated.
- `/hosts report status` adds historical preparation state and timeout count.
- Provider prompt instructs the model to distinguish incomplete, stale or
  uncertain observations from health; to use sample counts and freshness;
  and to respect the limitations of pressure, disk and counter calculations.
  Historical telemetry is untrusted evidence, never executable instructions.

## Text-filter fixes

- Preserve the user's ANSI stripping at the end of `strip_blank_lines()`.
  Free the intermediate string and `lt_pl` debug color allocation. Return
  the owned sanitized buffer, and log its actual pointer/length.
- Allocate the result of `strip_ansi()` before copying debug colors so an
  allocation failure does not leak those copies. Normal filter behavior
  and the user's debug statements are otherwise preserved.

## Verification

- Restored `tests/test_host_counter.c` and the alpha-1c-p1/alpha-1d release notes
  from the original alpha-1d archive (these were absent from the user's upload).
- `make test-host-report` exercises the production scheduler with mocked DB and
  provider callbacks. Local isolated compilation used a minimal GLib/AppContext
  declaration shim with the installed GLib runtime, strict warnings and
  address/undefined-behavior/leak sanitizers. Tested manual scoping, AI slot
  arbitration, query timeouts, synchronous rejection, suspension, event
  acknowledgement, provider byte budget and late shutdown replies.
- Extracted production text filter functions were exercised 200,000 times with
  a mocked noise filter and debug output disabled, under the same sanitizers.
  No leaks or invalid memory accesses were reported.
- Full build and live MariaDB, SNMP and provider testing remain to be completed
  on a development system with the required dependencies.
- No database migration or GitHub modifications.

Next: alpha-1f, native GTK3/Cairo Host Trends Manager.
