# ADR-015: Rosc on macOS, handed out as a dmg

**Date:** 2026-11-28
**Status:** Accepted by the owner 2026-11-28. Spike #6 was run the same day; its results, and
what building the phase changed in points 4, 7 and 8, are under "Spike #6 — results" and "Changed while building"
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
   private paths also looks for the Mac home folder.
5. **Apple silicon only, for now.** The dmg's libraries are built for Apple silicon, and the
   download says so. Intel code can be built, but there is no Intel Mac to see it working on.
6. **The dmg is not signed with a Developer ID or notarised in this phase.** Both need a paid Apple
   Developer account, which is the owner's decision and still open. What a user has to do because
   of that is measured (Spike #6) and written in the guide. Signing is added to the package script
   when the owner has an account, not before. (It was added on 2026-11-29: see "Changed while
   building".)
7. **MP4 on a Mac: Rosc writes it.** A module of its own, `RoscRenderMac`, built for the Mac only,
   holds a Movie Render Graph video writer
   that writes H.264 in an MP4 file through Apple's AVFoundation, which is part of macOS. Draft and
   YouTube then give the same kind of file on both platforms. It is used on a Mac only; Windows
   keeps the engine's writer. (The owner chose this over leaving Draft and YouTube out on a Mac
   and over giving them a ProRes movie there.)
8. **The helper on a Mac** is started as `python3` when no Python is chosen and runs the models on
   the processor, and the words in the settings and messages name what is true on the machine (no
   `python.exe`, no DirectX 12, Finder not Explorer). As first written this point had the helper
   ask ONNX Runtime for its Core ML provider; that was measured and left out (see "Changed while
   building").
9. **Models in the editor on a Mac** run on the processor, through the engine's `NNERuntimeORTCpu`
   (Spike #6 (b): all four rules held).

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

## Spike #6 — results (2026-11-28, Apple M5 Pro, macOS 26.6, UE 5.8.4)
- **(a) held.** The editor started with `-RenderOffscreen` gets a Metal device with no window, and
  the tests that read pixels pass. `-Rendering` means the same on both platforms.
- **(b) all four rules held,** so the editor backend uses the CPU runtime on a Mac. One 1920 x 1080
  still, end to end, once warm: Depth Anything V2 Small 0.70 to 0.76 s, MoGe-2 Small 1.26 to
  1.31 s, BiRefNet Lite 3.95 to 5.75 s. Longest pause on the game thread 0.022 s. Ten depth runs
  without a crash; memory after a forced collection rose 14 MB from the first run to the eleventh.
- **(c) macOS stops it.** A copy of the plugin taken out of a disk image that carries the download
  mark loads when the editor is started from a terminal, but not when it is started as a user
  starts it (through Finder or the launcher): Gatekeeper finds the first Rosc library unsigned
  ("Code did not match any currently allowed policy"), holds the editor and shows its "not
  opened" message. With the mark taken off the plugin folder
  (`xattr -dr com.apple.quarantine <project>/Plugins/Rosc`) the same start loads all seven
  libraries and the tests pass. That one command is in the dmg's read-me, the user guide and the
  README, each saying that a signed download waits on the owner's Apple Developer account.

## Changed while building
- **Point 8, Core ML.** Measured in the helper (ONNX Runtime 1.32.0): on the processor depth takes
  0.35 to 0.41 s, the lens estimate 0.62 to 0.68 s and the matte 2.6 to 3.7 s. Through the Core ML
  provider in its default form none of the three ended in 100 s; in its ML Program form depth took
  1.1 s after a 3.2 s load, and the other two models did not load. The helper therefore asks for
  the processor only on a Mac. This departs from the point as the owner signed it; the owner
  accepted it on 2026-11-29.
- **Point 6, signing (2026-11-29).** The owner has an Apple Developer account, so the package script
  signs when it is asked to. `tools/package.ps1 -Sign` signs each library in `Binaries/Mac` with the
  Developer ID Application certificate it finds in the keychain of the Mac it runs on, with Apple's
  timestamp; makes the dmg and tests the copy taken out of it, as before; and only when that has
  passed signs the dmg, sends it to Apple's notary service through a keychain profile
  (`xcrun notarytool store-credentials`), staples the ticket to it and checks what macOS makes of the
  result. Nothing goes to Apple that has not passed the tests. No name, team or login is written in
  the repository: the certificate and the profile are the keychain's own. Without `-Sign` the script
  does what it did, so that someone with no account can still package. The rule, written before the
  first signed run: Spike #6 (c) is run again on the signed dmg. If a copy that carries the download
  mark loads in an editor started the Finder way with no Terminal step, the read-me, the guide and
  the README drop that step and a release carries the signed dmg. If macOS still stops it, the step
  stays in all three and the result is written here.
  **Result (2026-11-29, macOS 26.6): it loads.** The notary service accepted the dmg. A copy out of
  it that carried the download mark on every library was opened in an editor started with `open`:
  Gatekeeper looked at each of the seven libraries and passed it, all seven loaded, the whole suite
  passed in that editor (103 of 103), and no Terminal step was needed. The step is out of the read-me's and the guide's instructions and out of the
  README; the read-me and the guide's list of faults keep it for a copy somebody packaged without a
  certificate. A signature shows the name on the certificate to anyone who looks at it.
- **Point 4, the scan for private paths** looks for the repository's folder and the home folder,
  not the user's short name by itself: a short name is too common a run of letters to scan for.
- **Layered EXR.** The engine's writer of an OpenEXR file in parts brings the editor down on a Mac
  once a file has more than four layers (it moves the parts' headers in memory, which the Mac's
  C++ library does not allow). On a Mac the VFX Passes file is written as one part: the same
  layers, named by their channels, and the picture's own channels have no layer name there
  (`FinalImage` on Windows). If a later engine version mends its writer, the Mac goes back to parts.

## Consequences
- Every change to shared source and to the scripts has to pass the Windows gate again. The Mac
  cannot run it: it is run on the Windows PC from the same commit before anything is released.
- Picture tests now run on two renderers (DirectX 12 and Metal). Where Metal gives a different
  picture, the difference is measured and the test says what it allows on each, with the reason.
- The MP4 writer is Rosc's own code to keep, in Objective-C++, for the Mac only. If a later engine
  version writes MP4 on a Mac, it is removed in favour of the engine's.
- A release's dmg has to be made with `tools/package.ps1 -Sign` on a Mac that holds the certificate
  and the notary login. The Developer ID certificate runs out and has to be renewed; a dmg signed
  while it was good keeps working. A dmg packaged without `-Sign` still needs the one Terminal
  command on the plugin folder (Spike #6 (c)).
- A VFX Passes file made on a Mac is laid out differently from one made on Windows (one part, and
  the picture's channels unnamed). A pipeline that reads layers by name has to allow for both.
- On a Mac the engine's one HTTP timeout is the idle time of every request, and its default of
  30 s ends the wait for the shot assistant's answer and a model download that pauses. The
  plugin's `Config/Mac/MacEngine.ini` sets it to 600 s there (the assistant's longest wait), for every HTTP request the editor
  makes while Rosc is on.
- The RoscCam server takes its port back at once after a stop: macOS holds a closed port for
  about 30 s, so when the plain bind fails and nothing answers on the port, it binds again shared.
- The test script starts a Mac editor with unattended crash reports off, because the engine's
  crash reporter is handed the crashed editor's network ports and keeps them.
- Found on the Mac and true on both platforms: the editor moves a render's play session on only
  while Slate is not holding work back for its own smoothness (a notification fading in, a held
  mouse button, an open menu), and the render writes frames meanwhile that the sequence was never
  played into. The engine turns that hold off during a render, with the rest of what a render needs,
  only where the render graph has its Global Game Overrides node. Rosc's graph did not; it has it
  now. With it every delivery is rendered in the engine's render game mode, so the pawn a level puts
  at its player start is not in the picture, and at a quality level of its own whatever the viewport's
  is: Epic for a Draft, Cinematic for the rest (the owner's choice, 2026-11-29).
- The monitor tools are drawn before the editor enlarges a viewport it has drawn small, which
  softens their lines there. It is so on both platforms and is logged as debt, not mended here.
- Rosc on an Intel Mac and on Linux stay deferred.
