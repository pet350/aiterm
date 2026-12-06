AITerm 0.9.14-zeta-3a: cached SSH snapshot restoration

- The dedicated Host DB worker loads saved SSH measurements from host_analysis_latest.
- Results are copied into owned HostDetails snapshots before the MariaDB result is freed.
- The GTK main-context callback merges snapshots under host_analysis.mutex, without holding the lock during SQL.
- A newer live SSH sample wins over an older cached sample.
- Restored SSH data is marked with HOST_COLLECTOR_DATABASE in source_flags, retaining its original collection timestamp.
- No schema migration is necessary.

Test: restart AITerm and inspect /hosts dump before the first scheduled SSH poll. Check that cached SSH measurements and their saved timestamps appear. Collect live SSH data and verify that newer data replaces cached values.

Note: no GUI cache-age label was added; the existing source flags expose database provenance in host source listings. SNMP persistence remains outside this patch.
