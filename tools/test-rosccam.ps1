# Runs RoscCam end to end against a headless editor: on Windows the app on the Android emulator, on
# a Mac the app on the iOS Simulator. The app connects and pairs, the device is turned 30 degrees
# right and the support has to pan by as much, and the device's screen has to show the camera's
# picture (the editor test Rosc.Editor.RoscCam.Device). On a Mac the app's own iOS tests run first.
# Usage: powershell -File tools/test-rosccam.ps1 [-Avd name] [-KeepEmulator]     (on a Mac: pwsh -File ...)
#   -Avd           the emulator to start when none is running (default: the first one listed); on a
#                  Mac, the Simulator to use (default: "RoscCam Tests", made here if it is not there)
#   -KeepEmulator  leave an emulator or Simulator this script started running afterwards
# Needs what tools/build-rosccam.ps1 needs, an Android emulator or an iOS Simulator runtime, and
# what tools/test.ps1 needs.
param([string]$Avd = "", [switch]$KeepEmulator)

. (Join-Path $PSScriptRoot "platform.ps1")
$package = "com.fiavaion.rosccam"
$folder = Join-RepoPath ".scratch" "rosccam-e2e"
$logDir = Join-RepoPath ".scratch" "logs"
New-Item -ItemType Directory -Force $logDir | Out-Null
$shell = if ($onMac) { "pwsh" } else { "powershell" }
function Test-Ready([string]$Name) { Test-Path (Join-Path $folder $Name) }

if ($onMac) {
	# The debug build's hooks are Darwin notifications, each carrying one number (ios/Runner/Motion.swift).
	function Send-Hook([string]$Action, [uint64]$Number) {
		& xcrun simctl spawn $device notifyutil -s "$package.$Action" $Number -p "$package.$Action" | Out-Null
	}
	# The Simulator is on the Mac's own network: the editor is at 127.0.0.1.
	function Send-Connect { Send-Hook "TEST_CONNECT" 2130706433 }
	function Send-Pair([string]$Code) { Send-Hook "TEST_PAIR" ([uint64]$Code) }
	function Send-Rotation([double]$Right) {
		$pack = { param($degrees) [uint64][Math]::Round(($degrees + 360) * 100) }
		Send-Hook "TEST_ROTATION" ((& $pack $Right) -bor ((& $pack 0) -shl 20) -bor ((& $pack 0) -shl 40))
	}
	function Save-Screen {
		& xcrun simctl io $device screenshot (Join-Path $folder "screen.png") 2>&1 | Out-Null
		# The editor's test reads the screen's density as Android gives it: 160 for each pixel of a point.
		Set-Content (Join-Path $folder "density.txt") (160 * $screenScale)
	}
} else {
	if (-not $env:ANDROID_HOME) { Write-Output "ANDROID_HOME is not set: set it to the Android SDK's folder."; exit 1 }
	$adb = Join-Path $env:ANDROID_HOME "platform-tools\adb.exe"
	$emulatorExe = Join-Path $env:ANDROID_HOME "emulator\emulator.exe"
	# The debug build's hooks are Android broadcasts (MainActivity.kt).
	function Send-Hook([string]$Action, [string]$Extras) {
		& $adb shell am broadcast -p $package -a "$package.$Action" $Extras.Split(" ") | Out-Null
	}
	# The emulator reaches the PC at 10.0.2.2.
	function Send-Connect { Send-Hook "TEST_CONNECT" "--es address 10.0.2.2" }
	function Send-Pair([string]$Code) { Send-Hook "TEST_PAIR" "--es code $Code" }
	function Send-Rotation([double]$Right) { Send-Hook "TEST_ROTATION" "--ef right $Right --ef up 0 --ef roll 0" }
	function Save-Screen {
		cmd /c "`"$adb`" exec-out screencap -p > `"$(Join-Path $folder 'screen.png')`""
		((& $adb shell wm density) | Select-Object -Last 1) -replace "\D", "" | Set-Content (Join-Path $folder "density.txt")
	}
}

# 1. The app, as a debug build: only that has the hooks this script drives.
& $shell -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "build-rosccam.ps1") -Debug
if ($LASTEXITCODE -ne 0) { exit 1 }

# 2. A device with the app started on it: the running emulator or Simulator, or one started here.
$started = $false
if ($onMac) {
	$name = if ($Avd) { $Avd } else { "RoscCam Tests" }
	$find = { (& xcrun simctl list devices available -j | ConvertFrom-Json).devices.PSObject.Properties.Value | ForEach-Object { $_ } | Where-Object { $_.name -eq $name } | Select-Object -First 1 }
	$simulator = & $find
	if (-not $simulator) {
		# A Simulator of this project's own, so that another project's tests do not meet its state:
		# the smallest iPhone, where the controls have least room.
		$model = "com.apple.CoreSimulator.SimDeviceType.iPhone-SE-3rd-generation"
		$runtime = (& xcrun simctl list runtimes available -j | ConvertFrom-Json).runtimes |
			Where-Object { $_.platform -eq "iOS" -and ($_.supportedDeviceTypes.identifier -contains $model) } |
			Sort-Object { [version]$_.version } | Select-Object -Last 1
		if (-not $runtime) { Write-Output "No iOS Simulator runtime here takes an iPhone SE: add one in Xcode's Settings, Components."; exit 1 }
		& xcrun simctl create $name $model $runtime.identifier | Out-Null
		$simulator = & $find
	}
	$device = $simulator.udid
	$capabilities = Join-Path ((& xcrun simctl list devicetypes -j | ConvertFrom-Json).devicetypes | Where-Object { $_.identifier -eq $simulator.deviceTypeIdentifier }).bundlePath "Contents/Resources/capabilities.plist"
	$screenScale = [double](& plutil -convert json -o - $capabilities | ConvertFrom-Json).capabilities.ScreenDimensionsCapability.'main-screen-scale'
	if ($simulator.state -ne "Booted") {
		Write-Output "starting Simulator $name"
		& xcrun simctl boot $device
		$started = $true
	}
	& xcrun simctl bootstatus $device | Out-Null

	# The app's own iOS tests: the sums behind the rotation and the position it sends.
	$nativeLog = Join-Path $logDir "rosccam-ios-tests.log"
	$workspace = Join-RepoPath "RoscCam" "ios" "Runner.xcworkspace"
	$derived = Join-RepoPath "RoscCam" "build" "ios-tests"
	$nativeCode = Invoke-Logged "xcodebuild" "test -workspace `"$workspace`" -scheme Runner -configuration Debug -destination id=$device -parallel-testing-enabled NO -derivedDataPath `"$derived`"" $nativeLog
	$passed = @(Select-String -Path $nativeLog -Pattern "Test \S+\(\) passed after").Count
	$failed = @(Select-String -Path $nativeLog -Pattern "Test \S+\(\) (failed after|recorded an issue)")
	Write-Output ("iOS tests: {0} passed, {1} failed   log: {2}" -f $passed, $failed.Count, $nativeLog)
	if ($nativeCode -ne 0 -or $passed -eq 0) {
		$failed | ForEach-Object { $_.Line }
		Select-String -Path $nativeLog -Pattern "error:|Expectation failed" | Select-Object -First 20 | ForEach-Object { $_.Line }
		if ($started -and -not $KeepEmulator) { & xcrun simctl shutdown $device }
		exit 1
	}

	& xcrun simctl install $device (Join-RepoPath "RoscCam" "build" "ios" "iphonesimulator" "Runner.app")
	if ($LASTEXITCODE -ne 0) { Write-Output "The app did not install on the Simulator."; exit 1 }
	& xcrun simctl terminate $device $package 2>&1 | Out-Null
	& xcrun simctl launch $device $package | Out-Null
} else {
	$apk = Join-RepoPath "RoscCam" "build\app\outputs\flutter-apk\app-debug.apk"
	if (-not ((& $adb devices) -match "^emulator-\d+\s+device")) {
		if (-not $Avd) { $Avd = (& $emulatorExe -list-avds | Select-Object -First 1) }
		if (-not $Avd) { Write-Output "No emulator is set up: make one in Android Studio's Device Manager."; exit 1 }
		Write-Output "starting emulator $Avd"
		Start-Process -FilePath $emulatorExe -ArgumentList "-avd $Avd -no-window -no-audio -no-snapshot-save -gpu swiftshader_indirect -no-boot-anim" -WindowStyle Hidden
		$started = $true
		& $adb wait-for-device
		$deadline = (Get-Date).AddMinutes(3)
		while ((& $adb shell getprop sys.boot_completed 2>$null) -notmatch "1") {
			if ((Get-Date) -gt $deadline) { Write-Output "The emulator did not finish starting."; exit 1 }
			Start-Sleep -Seconds 2
		}
	}
	# Android tells a new full-screen app how to leave full screen, over the picture; say it was seen.
	& $adb shell settings put secure immersive_mode_confirmations confirmed
	# A copy signed with the release key would refuse this debug build over it, so the emulator's goes first.
	& $adb uninstall $package 2>&1 | Out-Null
	& $adb install -t $apk | Out-Null
	if ($LASTEXITCODE -ne 0) { Write-Output "The app did not install on the emulator."; exit 1 }
	& $adb shell am force-stop $package
	& $adb shell am start -n "$package/.MainActivity" | Out-Null
}

# 3. The editor's side, in the background; the two take turns through the files in $folder.
if (Test-Path $folder) { Remove-Item -Recurse -Force $folder }
New-Item -ItemType Directory -Force $folder | Out-Null
$testOut = Join-Path $logDir "rosccam-e2e.txt"
$editorArguments = @(
	"-ExecutionPolicy", "Bypass", "-File", (Join-Path $PSScriptRoot "test.ps1"),
	"-Filter", "Rosc.Editor.RoscCam.Device", "-Rendering", "-EditorArgs", "`"-RoscCamDevice=$folder`"")
$editor = if ($onMac) {
	Start-Process -FilePath $shell -PassThru -RedirectStandardOutput $testOut -ArgumentList $editorArguments
} else {
	Start-Process -FilePath $shell -PassThru -WindowStyle Hidden -RedirectStandardOutput $testOut -ArgumentList $editorArguments
}
# Without a look at the handle now, PowerShell does not keep the exit code of a process started so.
$null = $editor.Handle

# 4. The app: connect, pair, hold level, turn, grab.
$connectSent = [DateTime]::MinValue
$paired = $false
$turned = $false
$grabbed = $false
$deadline = (Get-Date).AddMinutes(6)
while (-not $editor.HasExited) {
	if ((Get-Date) -gt $deadline) { Write-Output "The run took too long."; Stop-Process -Id $editor.Id -Force; break }
	if ((Test-Ready "running.txt") -and -not (Test-Ready "code.txt") -and ((Get-Date) - $connectSent).TotalSeconds -gt 5) {
		Send-Connect
		$connectSent = Get-Date
	}
	if ((Test-Ready "code.txt") -and -not $paired) {
		Send-Rotation 0
		Send-Pair (Get-Content (Join-Path $folder "code.txt") -Raw).Trim()
		$paired = $true
	}
	if ((Test-Ready "operating.txt") -and -not $turned) {
		Send-Rotation 30
		$turned = $true
	}
	if ((Test-Ready "panned.txt") -and -not $grabbed) {
		# A moment for the turned picture to reach the device.
		Start-Sleep -Seconds 2
		Save-Screen
		Set-Content (Join-Path $folder "grabbed.txt") "The screen is grabbed."
		$grabbed = $true
	}
	Start-Sleep -Milliseconds 250
}
$editor.WaitForExit()
Get-Content $testOut | ForEach-Object { $_ }
Select-String -Path (Join-Path $logDir "test.log") -Pattern "asks to pair|tripod panned|Screen \d+ x|differs from the camera" | ForEach-Object { $_.Line -replace "^.*LogAutomationController: ", "  " }
$code = $editor.ExitCode

if ($started -and -not $KeepEmulator) {
	if ($onMac) { & xcrun simctl shutdown $device } else { & $adb emu kill | Out-Null }
}
Write-Output "screen grab: $(Join-Path $folder 'screen.png')"
exit $code
