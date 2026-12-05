# Builds the RoscCam app from RoscCam/: checks and tests its code, then makes the app. On Windows
# that is the APK for Android; on a Mac it is the app for iOS.
# Usage: powershell -File tools/build-rosccam.ps1 [-Debug]     (on a Mac: pwsh -File ...)
#   -Debug  a debug build, with the hooks the end-to-end test drives (tools/test-rosccam.ps1).
#           On a Mac it is built for the iOS Simulator.
# Needs Flutter (on PATH, or FLUTTER_ROOT set), and the Android SDK (ANDROID_HOME) on Windows or
# Xcode on a Mac. The iOS app this makes is not signed: it goes on a phone through Xcode, with the
# owner's Apple ID (RoscCam/README.md).
param([switch]$Debug)

. (Join-Path $PSScriptRoot "platform.ps1")
$app = Join-RepoPath "RoscCam"
$logDir = Join-RepoPath ".scratch" "logs"
New-Item -ItemType Directory -Force $logDir | Out-Null
$log = Join-Path $logDir "rosccam-build.log"

$flutterName = if ($onMac) { "flutter" } else { "flutter.bat" }
$flutter = if ($env:FLUTTER_ROOT) { Join-Path (Join-Path $env:FLUTTER_ROOT "bin") $flutterName } else { (Get-Command flutter -ErrorAction SilentlyContinue).Source }
if (-not $flutter -or -not (Test-Path $flutter)) {
	Write-Output "Flutter not found: put it on PATH or set FLUTTER_ROOT to the Flutter SDK's folder."
	exit 1
}
if (-not $onMac -and -not $env:ANDROID_HOME) {
	Write-Output "ANDROID_HOME is not set: set it to the Android SDK's folder."
	exit 1
}

# Runs one Flutter command with its output added to the log; returns its exit code.
function Invoke-Flutter([string]$Arguments) {
	Add-Content -Path $log -Value "== flutter $Arguments" -Encoding utf8
	$line = "`"$flutter`" $Arguments >> `"$log`" 2>&1"
	if ($onMac) { /bin/sh -c $line } else { cmd /c $line }
	return $LASTEXITCODE
}

Push-Location $app
try {
	Set-Content -Path $log -Value "RoscCam build" -Encoding utf8
	if ((Invoke-Flutter "pub get") -ne 0) { Write-Output "pub get failed   log: $log"; exit 1 }

	if ((Invoke-Flutter "analyze") -ne 0) {
		Select-String -Path $log -Pattern "^\s*(error|warning|info) - " | Select-Object -First 40 | ForEach-Object { $_.Line }
		Write-Output "analyze found problems   log: $log"
		exit 1
	}

	if ((Invoke-Flutter "test") -ne 0) {
		Select-String -Path $log -Pattern "\[E\]|Expected:|Actual:" | Select-Object -First 40 | ForEach-Object { $_.Line }
		Write-Output "app tests failed   log: $log"
		exit 1
	}
	$tests = Select-String -Path $log -Pattern "All tests passed" | Select-Object -Last 1
	Write-Output "app tests: $(if ($tests) { $tests.Line.Trim() } else { 'passed' })"

	$mode = if ($Debug) { "debug" } else { "release" }
	if ($onMac) {
		$code = if ($Debug) { Invoke-Flutter "build ios --simulator --debug" } else { Invoke-Flutter "build ios --release --no-codesign" }
		$built = Join-Path $app (Join-Path "build" (Join-Path "ios" (Join-Path $(if ($Debug) { "iphonesimulator" } else { "iphoneos" }) "Runner.app")))
		$kind = if ($Debug) { "app for the iOS Simulator" } else { "app for iOS, not signed" }
	} else {
		$code = Invoke-Flutter "build apk --$mode"
		$built = Join-Path $app "build\app\outputs\flutter-apk\app-$mode.apk"
		$kind = if ($Debug) { "apk" }
			elseif (Test-Path (Join-Path $app "android\key.properties")) { "apk, signed with the release key" }
			else { "apk, signed with this computer's debug key (no RoscCam/android/key.properties): not for release" }
	}
	if ($code -ne 0 -or -not (Test-Path $built)) {
		Select-String -Path $log -Pattern "error|FAILURE|What went wrong" | Select-Object -First 30 | ForEach-Object { $_.Line }
		Write-Output "build failed   log: $log"
		exit 1
	}
	$size = [Math]::Round(((Get-ChildItem $built -Recurse -File | Measure-Object Length -Sum).Sum) / 1MB, 1)
	Write-Output "${kind}: $built ($size MB)   log: $log"
	exit 0
}
finally {
	Pop-Location
}
