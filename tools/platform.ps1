# What differs between Windows and a Mac for the build, test and package scripts: where the
# engine is, which of its programs to call, and the shell that runs them. Dot-sourced by them.
# On a Mac the scripts need PowerShell 7 (pwsh).

# Windows PowerShell 5.1 has no $IsMacOS; it reads as false there.
$onMac = [bool]$IsMacOS
$repo = Split-Path -Parent $PSScriptRoot

if ($onMac) {
	$ueRoot = if ($env:UE_ROOT) { $env:UE_ROOT } else { "/Users/Shared/Epic Games/UE_5.8" }
	$uePlatform = "Mac"
	$ueBuild = Join-Path $ueRoot "Engine/Build/BatchFiles/Mac/Build.sh"
	$ueEditorCmd = Join-Path $ueRoot "Engine/Binaries/Mac/UnrealEditor-Cmd"
	$ueRunUat = Join-Path $ueRoot "Engine/Build/BatchFiles/RunUAT.sh"
} else {
	$ueRoot = if ($env:UE_ROOT) { $env:UE_ROOT } else { "D:\Program Files\Epic Games\UE_5.8" }
	$uePlatform = "Win64"
	$ueBuild = Join-Path $ueRoot "Engine\Build\BatchFiles\Build.bat"
	$ueEditorCmd = Join-Path $ueRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
	$ueRunUat = Join-Path $ueRoot "Engine\Build\BatchFiles\RunUAT.bat"
}

# A path under the repo, from its parts: Join-RepoPath "HostProject" "RoscHost.uproject".
function Join-RepoPath {
	$path = $repo
	foreach ($part in $args) { $path = Join-Path $path $part }
	$path
}

# Runs a program with everything it prints going to a log file, and returns its exit code.
# $Arguments is one string, with "double quotes" round anything that holds a space.
function Invoke-Logged([string]$Program, [string]$Arguments, [string]$Log) {
	$line = "`"$Program`" $Arguments > `"$Log`" 2>&1"
	if ($onMac) { /bin/sh -c $line } else { cmd /c $line }
	$LASTEXITCODE
}
