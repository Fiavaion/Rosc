# Runs Rosc automation tests in a headless editor and prints pass/fail counts.
# Usage: powershell -File tools/test.ps1 [-Filter Rosc.Core.Optics] [-Rendering] [-EditorArgs "..."] [-Project path\to.uproject]
#        (on a Mac: pwsh -File ...)
#   -Rendering   start the editor with a real GPU device (needed by tests that render frames).
#   -EditorArgs  more arguments for the editor's command line.
#   -Project     run in another project than the host project (tools/package.ps1 uses this).
param(
	# LESSON-TOOL-006: with its dot. The engine matches a filter anywhere in a test's name, and "Rosc" alone is
	# also in "SuperOscillator".
	[string]$Filter = "Rosc.",
	[switch]$Rendering,
	[string]$EditorArgs = "",
	[string]$Project = ""
)

. (Join-Path $PSScriptRoot "platform.ps1")
$uproject = if ($Project) { $Project } else { Join-RepoPath "HostProject" "RoscHost.uproject" }
$logDir = Join-RepoPath ".scratch" "logs"
$reportDir = Join-RepoPath ".scratch" "test-report"
New-Item -ItemType Directory -Force $logDir | Out-Null
if (Test-Path $reportDir) { Remove-Item -Recurse -Force $reportDir }
$log = Join-Path $logDir "test.log"

$rhi = if ($Rendering) { "-RenderOffscreen" } else { "-nullrhi" }
$execCmds = "Automation RunTests $Filter; Quit"
# On a Mac an editor that crashes starts the engine's crash reporter, which is handed the editor's open
# network ports and can keep them (and a processor core) for good: the next run then cannot serve its
# test files. A test editor sends no crash report; the crash is in the log.
$noCrashReporter = if ($onMac) { "`"-ini:EditorSettings:[/Script/UnrealEd.CrashReportsPrivacySettings]:bSendUnattendedBugReports=False`"" } else { "" }
Invoke-Logged $ueEditorCmd "`"$uproject`" -ExecCmds=`"$execCmds`" -TestExit=`"Automation Test Queue Empty`" -ReportExportPath=`"$reportDir`" -unattended -nopause -nosplash -nosound $rhi $noCrashReporter $EditorArgs -stdout -FullStdOutLogOutput" $log | Out-Null

$reportFile = Join-Path $reportDir "index.json"
if (-not (Test-Path $reportFile)) {
	Write-Output "FAIL: no test report was written (the editor may have failed to start). Log: $log"
	Select-String -Path $log -Pattern "Error:|Fatal error|No automation tests matched" | Select-Object -First 20 | ForEach-Object { $_.Line }
	exit 2
}

$report = Get-Content $reportFile -Raw | ConvertFrom-Json
# Show what went wrong, but only the first few lines per test: one broken thing often fails
# on every frame it is checked, and the full list is in the report file.
$maxLines = 12
foreach ($test in $report.tests) {
	$problems = @($test.entries | Where-Object { $_.event.type -ne "Info" })
	if ($test.state -ne "Success" -or $problems.Count -gt 0) {
		$label = if ($test.state -ne "Success") { "FAILED  " } else { "WARNING " }
		Write-Output ($label + $test.fullTestPath)
		$problems | Select-Object -First $maxLines | ForEach-Object { Write-Output ("        " + $_.event.type + ": " + $_.event.message) }
		if ($problems.Count -gt $maxLines) { Write-Output ("        ... and {0} more in {1}" -f ($problems.Count - $maxLines), $reportFile) }
	}
}

$total = @($report.tests).Count
Write-Output ("tests: {0}   passed: {1}   warnings: {2}   failed: {3}   not run: {4}   filter: {5}" -f $total, $report.succeeded, $report.succeededWithWarnings, $report.failed, $report.notRun, $Filter)
if ($total -eq 0 -or $report.failed -gt 0 -or $report.notRun -gt 0) { exit 1 }
exit 0
