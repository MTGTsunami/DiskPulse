param([Parameter(Mandatory=$true)][string]$DiskPulse)
$ErrorActionPreference='Stop'
$directory=(Get-Location).Path
$drive=$directory.Substring(0,1)
$script:actualWritten=[uint64]0
$arguments='--verify --drive '+$drive+' --directory "'+$directory+'" --size 64K --block-size 4K --max-write 64K --seed 12345 --confirm-write --no-health'
function Invoke-Verification([string]$format) {
    $start=New-Object System.Diagnostics.ProcessStartInfo
    $start.FileName=$DiskPulse; $start.Arguments=$arguments+' '+$format; $start.WorkingDirectory=$directory
    $start.UseShellExecute=$false; $start.CreateNoWindow=$true; $start.RedirectStandardOutput=$true; $start.RedirectStandardError=$true
    $process=New-Object System.Diagnostics.Process; $process.StartInfo=$start
    try {
        [void]$process.Start()
        $outTask=$process.StandardOutput.ReadToEndAsync(); $errorTask=$process.StandardError.ReadToEndAsync()
        $process.WaitForExit(); $stdout=$outTask.GetAwaiter().GetResult(); $stderr=$errorTask.GetAwaiter().GetResult()
        if ($stderr -notmatch 'Verify data writes: reserved=([0-9]+) attempted=([0-9]+) transferred=([0-9]+) successful=([0-9]+)') { throw "Missing verification accounting: $stderr" }
        $script:actualWritten += [uint64]$Matches[3]
        if ($process.ExitCode -ne 0 -or $stderr -notmatch 'cleanup=verified' -or $stderr -notmatch 'Verification temporary file:') { throw "Verification failed: $stderr" }
        if ($stdout -match 'E:\\Projects|C:\\Users|Verification temporary file:') { throw 'Private path/progress leaked into success export' }
        return $stdout
    } finally { $process.Dispose() }
}
try {
$json=Invoke-Verification '--json'
$r=$json|ConvertFrom-Json
if ($r.version -ne '0.8.0-phase8' -or $r.mode -ne 'verify' -or !$r.success -or !$r.cleanup_verified -or $r.write_ledger.reported_transferred -ne '65536' -or $r.totals.matching_bytes -ne '65536' -or !$r.passes[0].readonly_reopen_succeeded) { throw 'Invalid owned JSON verification result' }
$csv=Invoke-Verification '--csv'
$rows=@($csv|ConvertFrom-Csv)
$written=@($rows|Where-Object { $_.section -eq 'write_ledger' -and $_.field -eq 'reported_transferred' })[0].value
$outcome=@($rows|Where-Object { $_.section -eq 'verify' -and $_.field -eq 'outcome' })[0].value
if ($written -ne '65536' -or $outcome -ne 'verified') { throw 'Invalid owned CSV verification result' }
if ($script:actualWritten -ne 131072) { throw 'Unexpected verification CLI write volume' }
} finally { Write-Output "VERIFY_CLI_BYTES_WRITTEN=$script:actualWritten" }
