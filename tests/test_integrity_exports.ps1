param([Parameter(Mandatory=$true)][string]$Fixture)
$ErrorActionPreference='Stop'
$json=& $Fixture --json-fixture
if ($LASTEXITCODE -ne 0) { throw 'Verification JSON fixture failed' }
$r=$json | ConvertFrom-Json
if ($r.mode -ne 'verify' -or $r.outcome -ne 'data_mismatch' -or $r.success -or $r.exit_code -ne '7' -or !$r.cleanup_verified) { throw 'Invalid integrity failure result' }
if ($r.parameters.seed -isnot [string] -or $r.parameters.seed -ne '18446744073709551615' -or $r.parameters.pattern_version -ne '1') { throw 'Seed precision/version lost' }
if ($r.write_ledger.reserved -ne '8192' -or $r.write_ledger.attempted -ne '8192' -or $r.write_ledger.successful -ne '8192') { throw 'Invalid write ledger' }
if ($r.totals.compared_bytes -ne '4096' -or $r.totals.matching_bytes -ne '4095' -or $r.totals.mismatched_bytes -ne '1' -or $r.totals.unverified_bytes -ne '4096') { throw 'Invalid verified-byte accounting' }
if ($r.mismatch_records.Count -ne 1 -or $r.mismatch_records[0].first_offset -ne '17' -or $r.mismatch_records[0].bit_differences -ne '1') { throw 'Mismatch localization lost' }
if ($r.passes[0].reread_matching -ne '4096' -or $r.passes[0].reread_requests -ne '1' -or $r.passes[0].outcome -ne 'data_mismatch') { throw 'Diagnostic reread erased failure' }
if ($r.passes[0].write_latency.mean_us -ne 11000 -or $r.passes[0].write_latency.p50_upper_us -ne 11000) { throw 'QPC latency calculation incorrect' }
$units=@($r.health.fields|Where-Object name -eq 'data_units_read')[0]
if ($units.before_raw -ne '18446744073709551616' -or $units.after_raw -ne '18446744073709551617' -or $units.comparison -ne 'increased') { throw 'SMART precision lost' }
if ($null -ne $r.passes[0].owned_path_if_cleanup_unverified -or $json -match 'C:\\Users|PRIVATE_SERIAL') { throw 'Unnecessary path/serial exposure' }
$csv=& $Fixture --csv-fixture
if ($LASTEXITCODE -ne 0) { throw 'Verification CSV fixture failed' }
$rows=@($csv|ConvertFrom-Csv)
foreach ($field in @('budget','planned','reserved','attempted','reported_transferred','successful')) {
    $row=@($rows|Where-Object { $_.section -eq 'write_ledger' -and $_.field -eq $field })
    if ($row.Count -ne 1 -or $row[0].value -ne [string]$r.write_ledger.$field) { throw "Ledger disagreement $field" }
}
$model=@($rows|Where-Object { $_.section -eq 'target' -and $_.field -eq 'model' })[0]
if (!$model.value.StartsWith("'  =model")) { throw 'CSV formula defense missing' }
Write-Output 'VERIFY_EXPORT_FIXTURE_DATA_WRITES=0 (mock storage only)'
