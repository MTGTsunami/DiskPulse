param([Parameter(Mandatory=$true)][string]$Fixture)
$ErrorActionPreference = 'Stop'
$json = & $Fixture --json-fixture
if ($LASTEXITCODE -ne 0) { throw 'JSON fixture failed' }
$report = $json | ConvertFrom-Json
if ($report.mode -ne 'health' -or $report.query_write_bytes -ne 0 -or $report.benchmark_file_created) { throw 'Invalid health mode report' }
if ($report.devices[0].capabilities.elpe_raw -ne 7 -or $report.devices[0].capabilities.supported_error_log_entries -ne 8 -or $report.devices[0].capabilities.error_log_capacity -ne 8) { throw 'ELPE raw/decoded mismatch' }
$fields = $report.devices[0].fields
$raw = @($fields | Where-Object { $_.name -eq 'data_units_read' })[0]
$converted = @($fields | Where-Object { $_.name -eq 'data_read_bytes_upper_quantized' })[0]
if ($raw.raw -isnot [string] -or $raw.raw -ne '340282366920938463463374607431768211455') { throw '128-bit JSON precision lost' }
if ($converted.value -isnot [string] -or $converted.value -ne '174224571863520493293247799005065324264960000') { throw 'Data unit product lost' }
if ($json -match 'PRIVATE_SERIAL_DATA|C:\\Users|E:\\Projects') { throw 'Privacy leak in JSON' }
$csv = & $Fixture --csv-fixture
if ($LASTEXITCODE -ne 0) { throw 'CSV fixture failed' }
$rows = @($csv | ConvertFrom-Csv)
if (@($rows | Where-Object field -eq 'elpe_raw')[0].raw -ne '7' -or @($rows | Where-Object field -eq 'supported_error_log_entries')[0].value -ne '8') { throw 'CSV ELPE raw/decoded mismatch' }
$temperature = @($rows | Where-Object { $_.field -eq 'composite_temperature' })[0]
if ($temperature.raw -ne '250' -or $temperature.value -ne '-23.15' -or $temperature.state -ne 'available') { throw 'CSV temperature conversion invalid' }
$large = @($rows | Where-Object { $_.field -eq 'data_read_bytes_upper_quantized' })[0]
if ($large.value -ne '174224571863520493293247799005065324264960000') { throw 'CSV large integer truncated' }
$model = @($rows | Where-Object { $_.field -eq 'model' })[0]
if (!$model.value.StartsWith("'  =model")) { throw 'CSV formula hardening missing' }
Write-Output 'HEALTH_EXPORT_TEST_WRITES=0 (synthetic fixtures only)'
