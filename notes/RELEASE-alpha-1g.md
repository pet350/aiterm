# AITerm 0.9.15-alpha-1g

Baseline: 0.9.15-alpha-1f-p1-r4, including the working upload controls, bounded
AutoChunk, nonblocking chooser and manager-window CSS. Those files are unchanged.

## Comparative Host Trends Manager

- Individual host (existing), Compare hosts: history (shared time/value axes),
  and Compare hosts: latest values (scrollable horizontal bars).
- Metric menu derived from valid returned series. Historical uptime in days is
  available for local and successful SSH history, including previously stored
  observations. Local zero uptime is conservatively omitted because older local
  samples cannot distinguish zero from a failed /proc/uptime read.
- Color-coded scrollable host checkboxes, per-host latest value and stale marker,
  source identity, timestamp tooltip and mouse inspection of lines/bars.
- A metric group includes one series per exact hostname; the most recent valid
  source is selected (local on ties). No cross-source interpolation or merging.
  SNMP comparison uses exact OID identity and raw increments per second; interface
  meaning may differ between devices. Load is not CPU-normalized.
- Missing samples are not treated as zeros. Gaps over 900 seconds break resource
  lines; counter intervals remain independent, with dashed estimated wraps.
  Latest bars use stored samples within the selected time window, not simultaneous
  measurements. Dim bars and stale labels indicate >900 seconds at query time.
- Count denominator is distinct hosts with at least one chartable returned series
  in the selected category. Database row/series caps remain 200,000/256. Aliases
  are not resolved. Host toggles persist across view styles, but reset on a new
  metric or query. Manual refresh only.

## Implementation

- `host_db.c`: retrieve uptime from existing SSH and local history for graphical
  results. CLI and historical AI report metrics remain unchanged.
- `host_chart.c/h`: reusable comparison grouping, axis scaling, palette, bar
  renderer and hit testing, using existing structured trend data.
- `host_trends_gui.c`: comparison views, metric selection, legend and scrolling.
- `appcontext.h`: selection entries and widget references under HostTrendsManager.
  Comparison entries borrow query-owned series; released before replacing data.
- Existing asynchronous DB worker and stale-response generation checks retained.
- No additional dependencies, schema changes, background workers or AI requests.

## Validation

`make clean && make`, followed by `make test-host-chart`, `make test-host-counter`,
`make test-host-report`, `make test-auto-chunk`, `make test-file-upload` and
`make test-file-upload-dialog` (the last requires a graphical session).

In the development container the chart/counter tests passed against installed
GLib and Cairo runtimes with a minimal declaration shim; the pure C AutoChunk
suite passed normally. A GTK3/Xvfb smoke test with mocked chart results exercised
individual/comparison modes, eight of ten hosts with uptime, visibility toggles,
metric switching, and closing/reopening with a pending reply. Full application
build was blocked by missing development headers, glib-compile-resources and
uuidgen. Live MariaDB and desktop integration remain to be tested.
