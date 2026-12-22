param([Parameter(Mandatory=$true)][string]$Fixture, [Parameter(Mandatory=$true)][string]$FailureFixture, [Parameter(Mandatory=$true)][string]$ProtectionFixture)
$ErrorActionPreference='Stop'
$json = & $Fixture --json-fixture
if ($LASTEXITCODE -ne 0) { throw 'Scan JSON fixture failed' }
$report = $json | ConvertFrom-Json
if ($report.mode -ne 'scan' -or $report.status -ne 'completed' -or $report.scan_write_bytes -ne '0') { throw 'Invalid scan report' }
if ($report.totals.bytes_successfully_read -ne '8192' -or $report.totals.coverage_percent -ne 100) { throw 'Invalid scan coverage' }
if ($report.slow_events.Count -ne 1 -or $report.slow_events[0].offset -ne '4096') { throw 'Missing slow offset' }
if ($report.latency.over_1_ms -ne '2' -or $report.latency.over_10_ms -ne '1') { throw 'Invalid thresholds' }
if ([Math]::Abs($report.totals.elapsed_seconds - 0.014) -gt 1e-12 -or [Math]::Abs($report.latency.mean_ms - 7.0) -gt 1e-12) { throw 'Invalid QPC timing or mean' }
if ([Math]::Abs($report.totals.mb_per_second - 0.5851428571428571) -gt 1e-12 -or [Math]::Abs($report.totals.mib_per_second - 0.5580357142857143) -gt 1e-12) { throw 'Invalid decimal/binary throughput' }
if ($report.latency.p50_upper_ms -ne 2 -or $report.latency.p999_upper_ms -ne 12) { throw 'Invalid latency percentile' }
if ($json -match 'SECRET_SECTOR') { throw 'Raw data leaked' }
$readUnits=@($report.health_comparison.fields | Where-Object name -eq 'data_units_read')[0]
$writtenUnits=@($report.health_comparison.fields | Where-Object name -eq 'data_units_written')[0]
if ($readUnits.before_raw -isnot [string] -or $readUnits.before_raw -ne '18446744073709551616' -or $readUnits.after_raw -ne '18446744073709551617' -or $readUnits.comparison -ne 'increased') { throw 'Data Units Read precision/comparison lost' }
if ($writtenUnits.after_raw -ne '340282366920938463463374607431768211455' -or $writtenUnits.comparison -ne 'maximum_counter_unchanged_saturation_possible') { throw 'Data Units Written saturation mishandled' }
$csv = & $Fixture --csv-fixture
if ($LASTEXITCODE -ne 0) { throw 'Scan CSV fixture failed' }
$rows=@($csv|ConvertFrom-Csv)
$coverage=@($rows|Where-Object { $_.section -eq 'totals' -and $_.field -eq 'coverage_percent' })
if ($coverage.Count -ne 1 -or $coverage[0].value -ne '100') { throw 'Invalid CSV coverage' }
if (@($rows|Where-Object section -eq 'logical_region_map').Count -eq 0) { throw 'Missing CSV map' }
if (@($rows|Where-Object { $_.section -eq 'health_fields' -and $_.index -eq '7' -and $_.field -eq 'after_raw' })[0].value -ne $writtenUnits.after_raw) { throw 'CSV counter precision lost' }
$thermal=(& $ProtectionFixture --json)|ConvertFrom-Json
if ($LASTEXITCODE -ne 0 -or $thermal.status -ne 'thermal_stop' -or $thermal.exit_code -ne '6' -or $thermal.totals.bytes_attempted -ne '0' -or $thermal.totals.unscanned_bytes -ne '8192') { throw 'Thermal stop report incorrect' }
if ($thermal.temperature_monitor.last_kelvin_raw -ne '339' -or [Math]::Abs($thermal.temperature_monitor.last_celsius-65.85) -gt 1e-10 -or $thermal.temperature_monitor.poll_count -ne '1') { throw 'Temperature conversion/query report incorrect' }
$thermalCsv=@((& $ProtectionFixture --csv)|ConvertFrom-Csv)
if ($LASTEXITCODE -ne 0 -or @($thermalCsv|Where-Object { $_.section -eq 'scan' -and $_.field -eq 'status' })[0].value -ne 'thermal_stop') { throw 'Thermal CSV incorrect' }
$thermalText=(& $ProtectionFixture --text)-join "`n"
if ($LASTEXITCODE -ne 0 -or $thermalText -notmatch 'thermal_stop' -or $thermalText -notmatch '65.85 C') { throw 'Thermal text incorrect' }
foreach ($scenario in @('denied','resolution','mismatch','topology','metadata','cleanup')) {
    $failure = (& $FailureFixture $scenario json) | ConvertFrom-Json
    if ($LASTEXITCODE -ne 0) { throw 'Failure JSON fixture failed' }
    $failureCsv = @((& $FailureFixture $scenario csv) | ConvertFrom-Csv)
    if ($LASTEXITCODE -ne 0) { throw 'Failure CSV fixture failed' }
    $failureText = (& $FailureFixture $scenario) -join "`n"
    if ($LASTEXITCODE -ne 0) { throw 'Failure text fixture failed' }
    foreach ($name in @('requested_disk_number','requested_drive','attempted_device_path','resolved_disk_number','verified_disk_number','disk_number','identity_verification_state','handle_cleanup_state','handles_opened','handle_close_successes','cleanup_windows_error')) {
        $row = @($failureCsv | Where-Object { $_.section -eq 'target' -and $_.field -eq $name })
        if ($row.Count -ne 1 -or $row[0].value -cne [string]$failure.target.$name) { throw "Inconsistent CSV/JSON target $scenario/$name" }
    }
    if ($failure.totals.bytes_attempted -ne '0' -or $failure.scan_write_bytes -ne '0') { throw 'Failure issued I/O' }
    if ($failure.target.read_gates_passed_before -or $failure.target.verified_before -or $failureText -notmatch 'initial read gates passed: no') { throw 'Partial initialization claimed scan readiness' }
    if ($scenario -eq 'denied') {
        if ($failure.target.requested_disk_number -ne '1' -or $null -ne $failure.target.disk_number -or $null -ne $failure.target.resolved_disk_number -or $null -ne $failure.target.verified_disk_number) { throw 'Unknown identity became disk zero' }
        if ($failure.target.attempted_device_path -cne '\\.\PhysicalDrive1' -or $failure.windows_error -ne '5') { throw 'Wrong attempted disk or error' }
        if ($failure.target.handle_cleanup_state -ne 'no_handle_opened' -or $null -ne $failure.target.handles_closed) { throw 'Misleading failed-open cleanup' }
        if ($failureText -notmatch 'Requested target: disk 1' -or $failureText -notmatch 'Resolved disk number: unknown' -or $failureText -match 'disk 0') { throw 'Misleading failed-open text' }
    }
    if ($scenario -eq 'resolution' -and ($failure.target.open_attempted -or $null -ne $failure.target.attempted_device_path)) { throw 'Resolution failure attempted open' }
    if ($scenario -eq 'mismatch' -and ($failure.target.resolved_disk_number -ne '99' -or $null -ne $failure.target.verified_disk_number -or $failure.target.identity_verification_state -ne 'mismatch')) { throw 'Mismatch was verified' }
    if ($scenario -eq 'cleanup' -and ($failure.target.handle_cleanup_state -ne 'cleanup_failed' -or $failure.target.cleanup_windows_error -ne '6')) { throw 'Close failure lost' }
    if ($failureText -notmatch [regex]::Escape($failure.target.handle_cleanup_state)) { throw 'Cleanup text differs' }
}
Write-Output 'SCAN_EXPORT_TEST_STORAGE_WRITES=0; RAW_DEVICE_READS=0 (synthetic fixtures)'
