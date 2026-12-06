# AITerm 0.9.15-alpha-1f

Native GTK3/Cairo Host Trends Manager, based on the tested alpha-1e source.

- Managers > Host Trends Manager, Host Analysis Manager > Trends (selected host
  or all hosts), or `/hosts charts [hostname/glob]`.
- Resources (local/SSH load, memory, swap, root disk) and SNMP counter rates;
  host glob, 1h/6h/24h/7d/30d windows, series selection, manual refresh, and
  mouse inspection. The time axis is local time, anchored to the database
  statement timestamp. Utilization axes are fixed to 0–100%; the other axes
  scale to the selected series. Display sample counts, min/max/mean/latest,
  freshness and counter quality/coverage. One series at a time.
- Rate series retain interval start and estimated-wrap metadata from the same
  exact counter arithmetic used by CLI and AI reports. Resource lines break at
  gaps over 15 minutes. Rate intervals are independent horizontal segments;
  estimated wraps use dashed amber. No fabricated samples or extrapolation.
- Existing Host DB worker transfers owned numerical series using main-context
  replies. The GUI references returned arrays and ignores stale generations;
  no widget pointers in database jobs. Queue rejection/disconnection produces
  a visible error. Closing the manager invalidates pending callbacks (SQL may
  still complete). Chart queries are read-only even if collectors are paused.
- Existing 200,000-row query cap; chart selection limited to 256 series, with
  explicit warnings. Refresh is manual; no overlays, zoom, export or live ticker
  in this first graphical release. Missed/hidden counter wraps remain ambiguous.
- AppContext retains all shared structures, including window state and callback
  types. Existing database schema, collector threads, AI reports and text filter
  fixes remain unchanged. Cairo is an explicit pkg-config module, already part
  of the GTK3 development stack; libm is linked explicitly.

Validation on a full development system:

```
make clean && make
make test-host-counter
make test-host-report
make test-host-chart
```

Open charts, load a resource and a counter series, check missing intervals,
refresh, close/reopen while a query is pending, test a disconnected DB and exit
with a pending query. The graphical manager never sends telemetry to an AI.
