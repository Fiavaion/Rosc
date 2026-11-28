# Builds the host project's editor target, which compiles the Rosc plugin.
# Usage: powershell -File tools/build.ps1 [-Configuration Development]   (on a Mac: pwsh -File ...)
param([string]$Configuration = "Development")

. (Join-Path $PSScriptRoot "platform.ps1")
$uproject = Join-RepoPath "HostProject" "RoscHost.uproject"
$logDir = Join-RepoPath ".scratch" "logs"
New-Item -ItemType Directory -Force $logDir | Out-Null
$log = Join-Path $logDir "build.log"

# -NoHotReloadFromIDE: UnrealBuildTool otherwise refuses to build while any editor of this engine
# install has Live Coding on, even one running a different project (LESSON-BUILD-002). If the
# Rosc host project itself is open, the link step still fails because its DLLs are in use.
$code = Invoke-Logged $ueBuild "RoscHostEditor $uePlatform $Configuration -project=`"$uproject`" -waitmutex -NoHotReloadFromIDE" $log
# The Mac's Build.sh turns some of UnrealBuildTool's failures into success, so the log decides.
if ($code -eq 0 -and -not (Select-String -Path $log -Pattern "Result: Succeeded" -Quiet)) { $code = 1 }

# Show only compiler and linker diagnostics; the full log stays on disk.
Select-String -Path $log -Pattern "\): (error|warning) |: (fatal error|error|warning): |error LNK|^ERROR:|^ld: |Undefined symbols|Unhandled exception|Result: " |
	Select-Object -First 80 | ForEach-Object { $_.Line }

Write-Output "build exit code: $code   log: $log"
exit $code
