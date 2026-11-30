# Packages the plugin the way Fab does (RunUAT BuildPlugin), to catch errors that only show
# up outside the host project, then installs the package in a new Blueprint-only project and
# runs the Rosc tests there, as a user who has no C++ toolchain would have it. What passes is
# handed out as the ready-built download: on Windows a zip (Rosc-<version>-UE<major.minor>-Win64.zip),
# on a Mac a disk image (Rosc-<version>-UE<major.minor>-Mac.dmg), which is made first so that the
# copy that is installed and tested is the one taken out of it. On Windows it also makes the zip
# that goes to Fab (Rosc-<version>-UE<major.minor>-Fab.zip): the same folder without the libraries,
# checked against Fab's rules for names, path length and file types (ADR-016).
# Output goes to .scratch/Packaged and .scratch/InstallCheck (gitignored).
# Usage: powershell -File tools/package.ps1 [-Rendering]   (on a Mac: pwsh -File ... [-Sign])
#   -Rendering       run the installed copy's tests with a real GPU device, as tools/test.ps1 does.
#   -Sign            Mac only (ADR-015): sign the libraries and the disk image with the Developer ID
#                    Application certificate in this Mac's keychain, have Apple's notary service
#                    pass the disk image, and staple its ticket on. Nothing is sent to Apple unless
#                    the installed copy's tests have passed.
#   -NotaryProfile   the keychain profile with the notary login, made once on the Mac with
#                    xcrun notarytool store-credentials <name> (default: rosc-notary).
param(
	[switch]$Rendering,
	[switch]$Sign,
	[string]$NotaryProfile = "rosc-notary"
)

. (Join-Path $PSScriptRoot "platform.ps1")
$uplugin = Join-RepoPath "HostProject" "Plugins" "Rosc" "Rosc.uplugin"
$descriptor = Get-Content $uplugin -Raw | ConvertFrom-Json
$engine = ($descriptor.EngineVersion -split "\.")[0..1] -join "."
$stage = Join-RepoPath ".scratch" "Packaged"
$outDir = Join-Path $stage "Rosc"
$logDir = Join-RepoPath ".scratch" "logs"
New-Item -ItemType Directory -Force $logDir, $stage | Out-Null
if (Test-Path $outDir) { Remove-Item -Recurse -Force $outDir }
$log = Join-Path $logDir "package.log"

# A signed package needs its certificate and its notary login. Both are tried now, so that a
# missing one, or the keychain asking to let codesign use the key, is met before the long build.
if ($Sign) {
	if (-not $onMac) { Write-Output "-Sign is for the Mac's disk image: the Windows zip is not signed."; exit 1 }
	$identity = (security find-identity -v -p codesigning | Select-String '^\s*\d+\) ([0-9A-F]{40}) "Developer ID Application: ' | Select-Object -First 1).Matches.Groups[1].Value
	if (-not $identity) { Write-Output "No Developer ID Application certificate is in this Mac's keychain (security find-identity -v -p codesigning)."; exit 1 }
	$trial = Join-Path $stage "signing-trial"
	Set-Content -Path $trial -Value "Rosc"
	$said = codesign --force --sign $identity $trial 2>&1
	$signed = $LASTEXITCODE -eq 0
	Remove-Item -Force $trial
	if (-not $signed) { Write-Output "codesign could not use the Developer ID certificate: $said"; exit 1 }
	xcrun notarytool history --keychain-profile $NotaryProfile *> $null
	if ($LASTEXITCODE -ne 0) { Write-Output "The notary login is not usable: make the keychain profile with  xcrun notarytool store-credentials $NotaryProfile"; exit 1 }
}

# The compiler writes the path of each source file into the binaries. Building through a path of
# its own (a drive letter on Windows, a scratch disk image on a Mac) keeps the folders of this
# machine out of a package that is handed to others.
if ($onMac) {
	$buildRoot = "/Volumes/RoscBuild"
	$buildImage = Join-Path $stage "RoscBuild.sparseimage"
	# A run that was stopped part of the way leaves its image mounted.
	if (Test-Path $buildRoot) { hdiutil detach $buildRoot -force -quiet }
	if (Test-Path $buildImage) { Remove-Item -Force $buildImage }
	hdiutil create -quiet -size 16g -fs APFS -volname RoscBuild -type SPARSE $buildImage
	hdiutil attach -quiet -nobrowse $buildImage
	if (-not (Test-Path $buildRoot)) { Write-Output "the scratch disk image to build through could not be mounted at $buildRoot"; exit 1 }
	try {
		# Apple silicon only (ADR-015).
		$code = Invoke-Logged $ueRunUat "BuildPlugin -Plugin=`"$uplugin`" -Package=`"$buildRoot/Rosc`" -TargetPlatforms=Mac -Architecture_Mac=arm64 -Rocket" $log
		if ($code -eq 0) {
			Remove-Item -Recurse -Force (Join-Path $buildRoot "Rosc/Intermediate") -ErrorAction SilentlyContinue
			Copy-Item -Recurse (Join-Path $buildRoot "Rosc") $outDir
		}
	} finally {
		hdiutil detach $buildRoot -force -quiet
		Remove-Item -Force $buildImage
	}
} else {
	$drive = @("R", "S", "T", "U", "W", "X", "Y", "Z") | Where-Object { -not (Test-Path "${_}:\") } | Select-Object -First 1
	if (-not $drive) { Write-Output "no free drive letter to build through"; exit 1 }
	subst "${drive}:" $stage
	try {
		$code = Invoke-Logged $ueRunUat "BuildPlugin -Plugin=`"$uplugin`" -Package=`"${drive}:\Rosc`" -TargetPlatforms=Win64 -Rocket" $log
	} finally {
		subst "${drive}:" /D
	}
}

Select-String -Path $log -Pattern "\): (error|warning) |: (fatal error|error|warning): |error LNK|^ERROR:|^ld: |BUILD SUCCESSFUL|BUILD FAILED|AutomationTool exiting" |
	Select-Object -First 80 | ForEach-Object { $_.Line }

# A user needs neither the build's intermediate files nor its debug symbols, and nothing handed
# out may name a folder of this machine.
if ($code -eq 0) {
	Remove-Item -Recurse -Force (Join-Path $outDir "Intermediate") -ErrorAction SilentlyContinue
	Get-ChildItem -Recurse -File $outDir -Filter *.pdb | Remove-Item -Force
	Get-ChildItem -Recurse -Directory $outDir -Filter *.dSYM | Remove-Item -Recurse -Force
	# The home folder's path holds the user's name on both platforms.
	$private = @($repo, $env:USERPROFILE, $env:HOME) | Where-Object { $_ } | ForEach-Object { $_; $_.Replace("\", "/") } | Select-Object -Unique
	$latin1 = [System.Text.Encoding]::GetEncoding(28591)
	$named = @(Get-ChildItem -Recurse -File $outDir | Where-Object {
		$bytes = [System.IO.File]::ReadAllBytes($_.FullName)
		$texts = @($latin1.GetString($bytes), [System.Text.Encoding]::Unicode.GetString($bytes))
		if ($bytes.Length -gt 1) { $texts += [System.Text.Encoding]::Unicode.GetString($bytes, 1, $bytes.Length - 1) }
		@($texts | Where-Object { $t = $_; @($private | Where-Object { $t.IndexOf($_, [StringComparison]::OrdinalIgnoreCase) -ge 0 }).Count -gt 0 }).Count -gt 0
	})
	$named | ForEach-Object { Write-Output "NAMES A FOLDER OF THIS MACHINE: $($_.FullName)" }
	if ($named.Count -gt 0) { $code = 1 }
}

# What a user needs must be in the package, and every source file must say whose it is and its licence.
if ($code -eq 0) {
	$needed = @(
		"Rosc.uplugin", "LICENSE", "THIRD_PARTY_NOTICES.md", "Docs/UserGuide.html", "Docs/TrainingData.html", "Docs/guide.css", "Docs/images/panel_camera.png", "Docs/images/sample_stage_peaking.png",
		"Content/Sample/RoscSampleStage.umap", "Resources/Icon128.png", "Resources/Icons/Panel.svg",
		"Resources/Database/lenses.json", "Resources/AI/models.json", "Resources/AI/rosc_ai_server.py",
		"Shaders/Private/RoscMonitor.usf", "Config/Mac/MacEngine.ini", "Config/FilterPlugin.ini"
	)
	$needed += if ($onMac) { "Binaries/Mac/libUnrealEditor-RoscEditor.dylib", "Binaries/Mac/libUnrealEditor-RoscRenderMac.dylib" } else { "Binaries/Win64/UnrealEditor-RoscEditor.dll" }
	$missing = @($needed | Where-Object { -not (Test-Path (Join-Path $outDir $_)) })
	$unsigned = @(Get-ChildItem -Recurse -File (Join-Path $outDir "Source"), (Join-Path $outDir "Shaders") -Include *.h, *.cpp, *.cs, *.usf |
		Where-Object { ((Get-Content $_.FullName -TotalCount 2) -join "`n") -notmatch "^// Copyright \d{4} Fiavaion`n// SPDX-License-Identifier: Apache-2.0$" })
	# Fab's rules for what it is given (ADR-016): everything but the libraries, each folder and file
	# named in English letters, digits and underscores (dots only between the parts of a name),
	# paths of 170 characters or fewer counted from the plugin's folder, and no installers.
	$fabFiles = @(Get-ChildItem -Recurse -File $outDir | Where-Object { -not $_.FullName.StartsWith((Join-Path $outDir "Binaries") + [System.IO.Path]::DirectorySeparatorChar) })
	$offFab = @($fabFiles | ForEach-Object {
		$path = "Rosc/" + $_.FullName.Substring($outDir.Length + 1).Replace("\", "/")
		$badName = @($path -split "/" | Where-Object { $_ -notmatch '^[A-Za-z0-9_]+(\.[A-Za-z0-9_]+)*$' }).Count -gt 0
		if ($badName -or $path.Length -gt 170 -or $_.Extension -in ".exe", ".msi") { $path }
	})
	$missing | ForEach-Object { Write-Output "MISSING from the package: $_" }
	$unsigned | ForEach-Object { Write-Output "NO COPYRIGHT AND LICENCE NOTICE: $($_.FullName)" }
	$offFab | ForEach-Object { Write-Output "AGAINST FAB'S RULES FOR NAMES, PATH LENGTH OR FILE TYPES: $_" }
	$files = @(Get-ChildItem -Recurse -File $outDir).Count
	Write-Output ("package contents: {0} files, {1} missing, {2} source files without a copyright and licence notice, {3} against Fab's rules" -f $files, $missing.Count, $unsigned.Count, $offFab.Count)
	if ($missing.Count -gt 0 -or $unsigned.Count -gt 0 -or $offFab.Count -gt 0) { $code = 1 }
}

# The Mac download is for Apple silicon alone, and says so (ADR-015): no library may hold other code.
if ($code -eq 0 -and $onMac) {
	$otherCode = @(Get-ChildItem -File (Join-Path $outDir "Binaries/Mac") -Filter *.dylib | Where-Object { (lipo -archs $_.FullName).Trim() -ne "arm64" })
	if ($otherCode.Count -gt 0) {
		Write-Output "libraries that are not for Apple silicon alone:"
		$otherCode | ForEach-Object { Write-Output ("  " + $_.Name + ": " + (lipo -archs $_.FullName)) }
		$code = 1
	}
}

# A signed download: each library carries the Developer ID signature with Apple's timestamp,
# which the notary service asks for.
if ($code -eq 0 -and $Sign) {
	Get-ChildItem -File (Join-Path $outDir "Binaries/Mac") -Filter *.dylib | ForEach-Object {
		$said = codesign --force --timestamp --sign $identity $_.FullName 2>&1
		if ($LASTEXITCODE -ne 0) { Write-Output "NOT SIGNED: $($_.Name): $said"; $code = 1 }
	}
}

# On a Mac the download is a disk image holding the plugin's folder and a read-me. It is made
# now and opened, so that what is installed and tested below is what a user copies out of it.
$installFrom = $outDir
if ($code -eq 0 -and $onMac) {
	$dmg = Join-Path $stage ("Rosc-{0}-UE{1}-Mac.dmg" -f $descriptor.VersionName, $engine)
	$dmgStage = Join-Path $stage "dmg"
	$dmgMount = Join-Path $stage "dmg-mount"
	if (Test-Path $dmgMount) { hdiutil detach $dmgMount -force -quiet }
	if (Test-Path $dmgStage) { Remove-Item -Recurse -Force $dmgStage }
	New-Item -ItemType Directory -Force $dmgStage | Out-Null
	Copy-Item -Recurse $outDir (Join-Path $dmgStage "Rosc")
	Copy-Item (Join-Path $PSScriptRoot "dmg-read-me.txt") (Join-Path $dmgStage "Read Me.txt")
	hdiutil create -quiet -ov -format UDZO -volname ("Rosc {0}" -f $descriptor.VersionName) -srcfolder $dmgStage $dmg
	if ($LASTEXITCODE -eq 0) { hdiutil attach -quiet -nobrowse -readonly -mountpoint $dmgMount $dmg }
	Remove-Item -Recurse -Force $dmgStage
	$installFrom = Join-Path $dmgMount "Rosc"
	if (-not (Test-Path (Join-Path $installFrom "Rosc.uplugin"))) { Write-Output "the disk image could not be made or opened: $dmg"; $code = 1 }
}

# The package in a project of its own: nothing but a .uproject that turns Rosc on.
if ($code -eq 0) {
	$checkDir = Join-RepoPath ".scratch" "InstallCheck"
	if (Test-Path $checkDir) { Remove-Item -Recurse -Force $checkDir }
	New-Item -ItemType Directory -Force (Join-Path $checkDir "Plugins") | Out-Null
	Copy-Item -Recurse $installFrom (Join-Path (Join-Path $checkDir "Plugins") "Rosc")
	$checkProject = Join-Path $checkDir "RoscInstallCheck.uproject"
	Set-Content -Path $checkProject -Encoding utf8 -Value '{ "FileVersion": 3, "EngineAssociation": "5.8", "Plugins": [ { "Name": "Rosc", "Enabled": true } ] }'
	Write-Output "installed in a new project: $checkProject"
	& (Join-Path $PSScriptRoot "test.ps1") -Project $checkProject -Rendering:$Rendering
	if ($LASTEXITCODE -ne 0) { $code = 1 }
}

if ($onMac -and $dmg) {
	hdiutil detach $dmgMount -force -quiet
	# The disk image whose copy passed is signed, sent to Apple's notary service and given its
	# ticket; then macOS is asked what it makes of the image and of each library in it.
	if ($code -eq 0 -and $Sign) {
		$notaryLog = Join-Path $logDir "notary.log"
		$said = codesign --force --timestamp --sign $identity $dmg 2>&1
		if ($LASTEXITCODE -ne 0) { Write-Output "NOT SIGNED: the disk image: $said"; $code = 1 }
		if ($code -eq 0) {
			Write-Output "sending the disk image to Apple's notary service"
			$sent = Invoke-Logged "xcrun" "notarytool submit `"$dmg`" --keychain-profile `"$NotaryProfile`" --wait" $notaryLog
			if ($sent -ne 0 -or -not (Select-String -Path $notaryLog -Pattern "^\s*status: Accepted" -Quiet)) {
				Write-Output "the notary service did not pass the disk image   log: $notaryLog"
				$submission = (Select-String -Path $notaryLog -Pattern "^\s*id: (\S+)" | Select-Object -First 1).Matches.Groups[1].Value
				if ($submission) { xcrun notarytool log $submission --keychain-profile $NotaryProfile 2>&1 | Select-Object -First 60 }
				$code = 1
			}
		}
		if ($code -eq 0) {
			$checks = @(
				@{ Name = "the ticket stapled on"; Run = { xcrun stapler staple $dmg } },
				@{ Name = "the ticket read back"; Run = { xcrun stapler validate $dmg } },
				@{ Name = "macOS takes the disk image as a notarised download"; Run = { spctl -a -t open --context context:primary-signature $dmg } }
			)
			$checks += Get-ChildItem -File (Join-Path $outDir "Binaries/Mac") -Filter *.dylib | ForEach-Object {
				$library = $_.FullName
				@{ Name = "$($_.Name) signed and notarised"; Run = { codesign --verify --strict --check-notarization "-R=notarized" $library }.GetNewClosure() }
			}
			foreach ($check in $checks) {
				$said = & $check.Run 2>&1
				if ($LASTEXITCODE -ne 0) { Write-Output "FAILED: $($check.Name): $said"; $code = 1 }
			}
			if ($code -eq 0) { Write-Output ("signed and notarised: the disk image and {0} libraries" -f ($checks.Count - 3)) }
		}
	}
	# A disk image whose copy did not pass is not a download.
	if ($code -ne 0 -and (Test-Path $dmg)) { Remove-Item -Force $dmg }
	if ($code -eq 0) { Write-Output ("download: {0} ({1:N1} MB)" -f $dmg, ((Get-Item $dmg).Length / 1MB)) }
}

if ($code -eq 0 -and -not $onMac) {
	# Two zips: the ready-built download, and Fab's, which is the same folder without the
	# libraries, since Fab builds the plugin itself (ADR-016).
	# Entry names are written by hand with "/": Windows PowerShell's Compress-Archive and
	# ZipFile.CreateFromDirectory both write "\" into them, which unzip tools off Windows misread.
	Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
	$root = Split-Path -Parent $outDir
	$zips = @(
		@{ Label = "download"; Name = "Rosc-{0}-UE{1}-Win64.zip"; Files = @(Get-ChildItem -Recurse -File $outDir) },
		@{ Label = "for Fab"; Name = "Rosc-{0}-UE{1}-Fab.zip"; Files = $fabFiles }
	)
	foreach ($made in $zips) {
		$zip = Join-Path $stage ($made.Name -f $descriptor.VersionName, $engine)
		if (Test-Path $zip) { Remove-Item -Force $zip }
		$archive = [System.IO.Compression.ZipFile]::Open($zip, [System.IO.Compression.ZipArchiveMode]::Create)
		try {
			$made.Files | ForEach-Object {
				$name = $_.FullName.Substring($root.Length + 1).Replace("\", "/")
				[void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $_.FullName, $name, [System.IO.Compression.CompressionLevel]::Optimal)
			}
		} finally {
			$archive.Dispose()
		}
		Write-Output ("{0}: {1} ({2:N1} MB)" -f $made.Label, $zip, ((Get-Item $zip).Length / 1MB))
	}
}

Write-Output "package exit code: $code   log: $log"
exit $code
