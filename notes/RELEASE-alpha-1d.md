# AITerm 0.9.15-alpha-1d

Baseline: official alpha-1c plus alpha-1c-p1 Host DB connection recovery.
This release adds historical SNMP counter rates; existing resource trends,
provider behavior, GUI and database recovery remain intact.

## Commands

- `/hosts trends snmp` (all hosts, 24 hours)
- `/hosts trends snmp ciscorouter* 1h`
- `/hosts trends snmp procurve* 7d`
- `/hosts trends snmp * 30d`

The existing `/hosts trends [hostname/glob] [window]` syntax still selects
resource trends, except that a first token of `snmp` selects counter mode.
Use a wildcard if a host is literally named `snmp`.

## Architecture and data

- `appcontext.h` holds `HostCounterTrend` and all new metadata fields. The
  accumulator is query-owned; it is not a singleton or a background thread.
- `host_trends.c/h` provide strict typed parsing and unsigned rate arithmetic.
  `HostTrendSeries` stores timestamped derived rates for future charts.
- `snmp_manager.c` captures Counter32/Counter64 wire values, with both halves
  of Counter64 combined as an exact unsigned integer. Normal display text is
  unchanged. Cache entries are cleared when identity changes on reload;
  in-flight responses check target ID, address, community and OID.
- `host_analysis.c` carries the metadata into snapshots. `host_db.c` stores
  width and an exact decimal string in existing JSON payloads. Failed polls
  cannot overwrite a prior valid timestamp. Old explicit Counter32/Counter64
  (or Counter) strings remain readable; untyped numbers are not guessed.
- `host_db.c` queries SNMP history asynchronously using the existing bounded
  worker queue, failure callbacks and recovery path. No schema migration.
- Reports include count/s, time-weighted average over included intervals,
  min/max/latest, freshness, rate coverage, and discontinuity counters.
  No AI request is sent. Existing collection cadence is unchanged.

## Rate policy and limits

The first valid sample establishes a baseline. Duplicate/out-of-order samples
are ignored. Invalid values and width changes break continuity; gaps over 900
seconds are excluded. A decrease from the upper 10% of the counter range to
its lower 10% is treated as a possible single wrap, with an estimated modular
delta; other decreases are reset/discontinuity candidates and excluded.
Neither is proof of a device reset or rollover. Multiple wraps, even with a
monotonically increasing value, can be invisible; prefer Counter64 for busy
interfaces. No link-speed bound, uptime or ifCounterDiscontinuityTime correlation
is implemented yet. Counter32 rates can undercount; candidate wraps can also
be misclassified. Raw counter units are retained (octets/s for octet counters).
The historical snapshot cadence is independent of raw SNMP polling; failed
polls are skipped rather than archived, so short unobserved failures can be
bridged. No pre-window baseline is fetched. Only the newest 200,000 matching
SNMP rows are considered; report shows at most 256 counter series and warns
when truncated. Old incorrect samples cannot be repaired from this patch.

## Validation

Deterministic rate tests are provided in `tests/test_host_counter.c`:
`make test-host-counter` on an AITerm development system. Tests cover exact
integer parsing above 2^53, both unsigned maxima, malformed/overflow values,
untyped values, normal deltas, time-weighted average, duplicate/out-of-order
samples, Counter32/64 possible wraps, reset candidates, invalid samples, long
gaps, width changes, zero rate and insufficient samples. The rate module and
these tests passed an isolated strict C11 build linked to the installed GLib
runtime with a minimal ABI declaration shim (full development headers absent).
Full application build, SQL query execution and live SNMP validation remain
outstanding. No GitHub changes made.

Next: alpha-1e historical intelligence in AI reports; alpha-1f native Cairo charts.
