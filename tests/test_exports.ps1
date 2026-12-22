param([Parameter(Mandatory=$true)][string]$DiskPulse)
$ErrorActionPreference = 'Stop'
$script:bytesWritten = [uint64]0
$drive = (Get-Location).Path.Substring(0, 1)

function Invoke-Benchmark([string]$arguments, [int]$expectedExit = 0) {
    $start = New-Object System.Diagnostics.ProcessStartInfo
    $start.FileName = $DiskPulse
    $start.Arguments = $arguments
    $start.WorkingDirectory = (Get-Location).Path
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    $process = New-Object System.Diagnostics.Process
    $process.StartInfo = $start
    try {
        [void]$process.Start()
        $stdoutTask = $process.StandardOutput.ReadToEndAsync()
        $stderrTask = $process.StandardError.ReadToEndAsync()
        $process.WaitForExit()
        $stdout = $stdoutTask.GetAwaiter().GetResult()
        $stderr = $stderrTask.GetAwaiter().GetResult()
        if ($stderr -match 'Writes completed: ([0-9]+) bytes') {
            $script:bytesWritten += [uint64]$Matches[1]
        } else { throw "Missing write accounting: $stderr" }
        if ($process.ExitCode -ne $expectedExit) { throw "Unexpected exit $($process.ExitCode): $stderr" }
        if ($stderr -notmatch 'Cleanup: verified' -or $stderr -notmatch 'Temporary file:') {
            throw 'Missing safety diagnostics on stderr'
        }
        if ($stdout -match 'Temporary file:|E:\\Projects|PRIVATE_USER|C:\\Users') {
            throw 'Progress or personal paths leaked into export'
        }
        return $stdout
    } finally { $process.Dispose() }
}

try {
    $jsonText = Invoke-Benchmark "--drive $drive --profile all --size 1M --duration 1 --warmup 0 --read-only --write-budget 1M --confirm-writes --json"
    $report = $jsonText | ConvertFrom-Json
    if ($report.version -ne '0.8.0-phase8' -or $report.results.Count -ne 4 -or !$report.complete -or $report.outcome -ne 'complete') { throw 'Invalid JSON suite' }
    if ($report.writes.completed_bytes -ne 1048576 -or !$report.cleanup.verified -or !$report.volume.target_verified) { throw 'Invalid JSON accounting' }
    if ($report.parameters.profile -ne 'all' -or $report.parameters.threads -ne 1) { throw 'Invalid JSON parameters' }
    foreach ($row in $report.results) {
        if ($row.status -ne 'complete' -or $row.measurement_samples -le 0 -or !$row.measurement_drained) { throw 'Invalid JSON result' }
        if ($row.measurement_submitted -ne $row.measurement_completion_packets) { throw 'JSON completion mismatch' }
    }
    foreach ($aggregate in $report.aggregates) {
        if ($null -ne $aggregate.p50_latency_us -or $aggregate.included_repetitions -ne 1) { throw 'Misleading aggregate percentile' }
    }
    $csvText = Invoke-Benchmark "--drive $drive --profile all --repetitions 2 --block-size 4K --queue-depth 2 --size 1M --duration 1 --warmup 0 --write-only --write-budget 1056768 --confirm-writes --require-complete --csv" 6
    $rows = @($csvText | ConvertFrom-Csv)
    $outcome = @($rows | Where-Object { $_.record_type -eq 'run' -and $_.field -eq 'outcome' })
    if ($outcome.Count -ne 1 -or $outcome[0].value -ne 'incomplete') { throw 'Missing incomplete outcome' }
    $statuses = @($rows | Where-Object { $_.record_type -eq 'result' -and $_.field -eq 'status' })
    if ($statuses.Count -ne 8 -or $statuses[0].value -ne 'incomplete_budget') { throw 'Invalid CSV results' }
    if (@($statuses | Where-Object { $_.value -eq 'skipped_budget' }).Count -ne 7) { throw 'CSV skipped profiles missing' }
    $completed = @($rows | Where-Object { $_.record_type -eq 'writes' -and $_.field -eq 'completed_bytes' })
    if ($completed.Count -ne 1 -or $completed[0].value -ne '1056768') { throw 'Invalid CSV write accounting' }
    $cleanup = @($rows | Where-Object { $_.record_type -eq 'cleanup' -and $_.field -eq 'verified' })
    if ($cleanup.Count -ne 1 -or $cleanup[0].value -ne 'true') { throw 'Invalid CSV cleanup' }
    if ($script:bytesWritten -ne 2105344) { throw 'Unexpected export test write volume' }
} finally {
    Write-Output "EXPORT_TEST_BYTES_WRITTEN=$script:bytesWritten"
}
