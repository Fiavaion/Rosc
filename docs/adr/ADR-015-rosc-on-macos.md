# ADR-015: Rosc on macOS, handed out as a dmg

**Date:** 2026-11-28
**Status:** Accepted by the owner 2026-11-28 — point 9 pending Spike #6
**Deciders:** The owner (asked for the plugin on macOS, as a dmg beside the Windows zip)

## Context
Rosc is built and tested on Windows only: every module in `Rosc.uplugin` allows `Win64` alone, and
the build, test and package scripts call the engine's Windows programs. macOS builds were listed as
deferred. The owner now wants Rosc for Unreal Engine on a Mac, as a disk image.

What was read in the engine's 5.8.4 Mac install before writing this:
- Every engine plugin Rosc depends on has Mac modules: Movie Render Pipeline, Apple ProRes Media,
  the object-ID pass, Live Link, Sequencer Scripting and NNERuntimeORT.
- **MP4.** The engine's MP4 writer is written for Windows only (Media Foundation). Its own source
  says the stand-in used on a Mac fails when a render starts. Rosc's Draft and YouTube kinds are
  H.264 in an MP4 file.
- **Models in the editor.** On Windows Rosc runs picture models through `NNERuntimeORTDml`
  (DirectX 12). On a Mac, NNERuntimeORT offers its CPU runtime only. The engine's Core ML runtime
  is an Experimental plugin, which Rosc does not depend on.
- **The helper.** It is started as `python`, which a Mac does not have (`python3`), and it asks
  ONNX Runtime for the CUDA and DirectML providers, neither of which a Mac has.
- The editor from the Epic Games Launcher holds both Apple silicon and Intel code and is signed
  ad hoc, so it loads a plugin's libraries without a check of who signed them. Whether macOS's
  Gatekeeper stops libraries copied out of a downloaded dmg has to be measured.
- A plugin's libraries hold the path of each source file they were built from. On Windows the
  package is built through a drive letter of its own to keep this machine's folders out of them.

## Decision
1. **One plugin for both platforms.** `Mac` joins `Win64` in every module's `PlatformAllowList`.
   What differs on a Mac is kept behind the engine's own platform layer where it has one
   (`FPlatformProcess`, `FPlatformMisc`), and otherwise in one small place per difference. No
   feature gets a second copy of its code.
2. **One set of scripts.** `tools/build.ps1`, `test.ps1` and `package.ps1` run on both platforms
   (PowerShell 7 on a Mac). They differ only in which engine program they call (`Build.sh`,
   `UnrealEditor-Cmd`, `RunUAT.sh`), how the package's build path is hidden, and what the download
   is (zip on Windows, dmg on a Mac).
3. **The download is `Rosc-<version>-UE<major.minor>-Mac.dmg`**, made by `tools/package.ps1` with
   macOS's own `hdiutil`. It holds the `Rosc` plugin folder, ready-built, and a short read-me that
   says where to put it. It is made only after the package has passed the same checks as the
   Windows zip, and the install check is run on a copy taken out of the dmg itself.
4. **The package is built on a scratch disk image** mounted at a fixed name, as the Windows build
   uses a drive letter, so no file names a folder of the machine it was built on. The scan for
   private paths also looks for the Mac home folder and the user's short name.
5. **Apple silicon only, for now.** The dmg's libraries are built for Apple silicon, and the
   download says so. Intel code can be built, but there is no Intel Mac to see it working on.
6. **The dmg is not signed with a Developer ID or notarised in this phase.** Both need a paid Apple
   Developer account, which is the owner's decision and still open. What a user has to do because
   of that is measured (Spike #6) and written in the guide. Signing is added to the package script
   when the owner has an account, not before.
7. **MP4 on a Mac: Rosc writes it.** RoscRender gets a Movie Render Graph video writer for the Mac
   that writes H.264 in an MP4 file through Apple's AVFoundation, which is part of macOS. Draft and
   YouTube then give the same kind of file on both platforms. It is used on a Mac only; Windows
   keeps the engine's writer. (The owner chose this over leaving Draft and YouTube out on a Mac
   and over giving them a ProRes movie there.)
8. **The helper on a Mac** is started as `python3` when no Python is chosen, asks ONNX Runtime for
   its Core ML provider and falls back to the CPU, and the words in the settings and messages name
   what is true on the machine (no `python.exe`, no DirectX 12, Finder not Explorer).
9. **Models in the editor on a Mac:** decided by Spike #6.

## Spike #6 — decision rules (written before running)
Run on the owner's Mac (Apple silicon), UE 5.8.4, after `Mac` is added to the allow lists and the
plugin compiles.

- **(a) Pictures without a window.** Start the editor as the test script does with `-Rendering`
  and run one test that reads pixels. If it gets a Metal device and the test passes, `-Rendering`
  means the same on both platforms. If not, on a Mac `-Rendering` starts the editor with a window,
  the gate needs a signed-in desktop, and the build notes say so.
- **(b) Models in the editor.** Run Depth Anything V2 Small on a 1920 x 1080 still through
  `NNERuntimeORTCpu`, with ADR-006's four rules: it loads and runs without engine changes; one
  picture takes under 2 seconds once warm; no hitch over 250 ms on the game thread; ten runs
  without a crash or a leak over 200 MB. If all four hold, the editor backend uses the CPU runtime
  on a Mac and each of Rosc's models is timed and the times written here. If any fails, on a Mac
  the editor backend says it cannot run models and the helper is the local backend; the CPU path
  is not shipped as a second one.
- **(c) Gatekeeper.** Give the dmg the mark a browser download carries
  (`com.apple.quarantine`), open it, copy `Rosc` into a new project and start the editor. If the
  plugin loads, the guide needs nothing more. If macOS stops it, the read-me in the dmg and the
  guide give the one step that clears it, and say that a signed download waits on the owner's
  Apple Developer account.

## Consequences
- Every change to shared source and to the scripts has to pass the Windows gate again. The Mac
  cannot run it: it is run on the Windows PC from the same commit before anything is released.
- Picture tests now run on two renderers (DirectX 12 and Metal). Where Metal gives a different
  picture, the difference is measured and the test says what it allows on each, with the reason.
- The MP4 writer is Rosc's own code to keep, in Objective-C++, for the Mac only. If a later engine
  version writes MP4 on a Mac, it is removed in favour of the engine's.
- Users of the dmg may meet a Gatekeeper step until the download is signed and notarised.
- Rosc on an Intel Mac and on Linux stay deferred.
