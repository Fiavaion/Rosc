# Rosc

A camera department inside the Unreal Editor, for directors and DOPs. You choose a real camera
body, recording format and lens kit. You put the camera on a dolly, a crane or a Steadicam and
block a move. You check exposure and focus with monitor tools, then render a review file and a
VFX handoff. All of it happens in one panel, in film language: T-stops, shutter angle, ND,
sensor formats, marks and racks.

Rosc (said "rusk") is the Irish word for "eye". It is free and open source under the
[Apache License 2.0](LICENSE).

Status: beta, version 0.3.0. Built and tested on Unreal Engine 5.8 on Windows, and on a Mac with
Apple silicon.

## What it does

| Tab | What you can do |
|---|---|
| Camera | Pick a camera body and recording format, a lens kit and a lens; set ISO, shutter angle, ND and T-stop; choose frame lines and a delivery aspect |
| Grip | Put the camera on a tripod, slider, dolly, jib, telescoping crane, Steadicam, handheld or drone; block a move between marks; see when a move goes past what the gear can do; add operator movement; operate the head from the viewport, from an Android phone or tablet running RoscCam (Rosc's own app, in `RoscCam/`), or from an iPad or iPhone running Unreal VCam; record a take and smooth and stabilise it; bake it to Sequencer |
| Focus | Click a subject to focus on it; keep focus on a point as things move; store marks and rack between them; read near, far and hyperfocal distances |
| Monitor | Frame lines, safe areas, false colour, zebras, waveform, histogram, focus peaking and a camera data readout in the viewport |
| Shots | A shot list tied to Sequencer shots, storyboard frames, an overhead plan, and a shot list and camera report to export |
| Deliver | Draft, Review, VFX Passes, Master, YouTube and DCP Source renders through the Movie Render Graph, with a preflight check that catches common mistakes |
| AI (optional) | A depth map and a matte of a still or plate, a lens estimate from a picture, and a shot assistant that turns a description into an undoable camera move |

What Rosc makes is ordinary Unreal data: Cine Camera properties, Sequencer keys and Movie
Render Graph settings. Use "Bake for handoff" and a project opens without the plugin.

The user guide is `HostProject/Plugins/Rosc/Docs/UserGuide.html`. Open it in a browser, or
press the **?** button in the panel.

## Install

**Ready-built (Windows, Unreal Engine 5.8), no C++ toolchain needed:**

1. Download `Rosc-<version>-UE5.8-Win64.zip` from the
   [Releases page](https://github.com/Fiavaion/Rosc/releases).
2. Unzip it into your project's `Plugins` folder, so that you have
   `<YourProject>/Plugins/Rosc/Rosc.uplugin`. Make the `Plugins` folder if there is none.
3. Open the project, then the panel from **Window > Cinematics > Rosc**.

**Ready-built for a Mac (Apple silicon, Unreal Engine 5.8):** a release with a Mac build carries
`Rosc-<version>-UE5.8-Mac.dmg`. Open it and drag the `Rosc` folder into your project's `Plugins`
folder. The disk image is not signed with an Apple Developer ID yet, so macOS will not let the
editor open the libraries until the download mark is off them: run
`xattr -dr com.apple.quarantine <YourProject>/Plugins/Rosc` in Terminal, then open the project
(the read-me in the disk image says the same). The build does not run on an Intel Mac.

**From source:** copy `HostProject/Plugins/Rosc` into your project's `Plugins` folder and open
the project. The editor offers to build the plugin, which needs a C++ toolchain set up for
Unreal Engine 5.8.

The sample stage, a shallow-focus shot to try things on, is in the plugin's content at
`/Rosc/Sample/RoscSampleStage`.

## AI features

The AI tab is optional. Nothing in it runs until you choose to use it.

- Models are not shipped with Rosc. Each one is downloaded from its makers' page when you press
  Download, under its makers' licence. The models offered are under MIT or Apache-2.0. Some of
  the data they learnt from is published by its owners for non-commercial use only; before the
  first download the AI tab names it and its owners, and asks you to agree.
- The shot assistant uses the Claude API with your own key, billed to you. Nothing leaves your
  machine until you have entered a key and agreed in the AI tab.

[`THIRD_PARTY_NOTICES.md`](HostProject/Plugins/Rosc/THIRD_PARTY_NOTICES.md) lists each model,
package and service and the terms each one comes under.

## Building and testing

The repository holds a small host project (`HostProject/RoscHost.uproject`) that builds and
tests the plugin. The scripts read the engine's folder from `UE_ROOT` (default
`D:\Program Files\Epic Games\UE_5.8`, and `/Users/Shared/Epic Games/UE_5.8` on a Mac). The same
scripts run on both; on a Mac they need PowerShell 7 and Xcode, and are started with `pwsh` in
place of `powershell`. There `tools/package.ps1` makes the dmg where Windows makes the zip.

```powershell
powershell -File tools/build.ps1                                # build the editor and the plugin
powershell -File tools/test.ps1                                 # all Rosc tests, headless
powershell -File tools/test.ps1 -Filter Rosc.Core.Optics        # some of them
powershell -File tools/test.ps1 -Rendering                      # include the tests that read pixels
powershell -File tools/package.ps1 -Rendering                   # package it, install it in a new project, test it there
```

The RoscCam app (Android and iOS) is in [`RoscCam/`](RoscCam/); its
[README](RoscCam/README.md) says how to build it (`tools/build-rosccam.ps1`: the Android app on
Windows, the iOS app on a Mac) and test it against the editor on the Android emulator or the iOS
Simulator (`tools/test-rosccam.ps1`).

The design decisions are recorded in [`docs/adr/`](docs/adr/).

## Licence and names

Rosc is copyright 2026 Fiavaion, under the [Apache License 2.0](LICENSE). The licence gives no
rights to the name Rosc.

Camera, lens and equipment names in the database are trademarks of their owners. They are used
only to say which equipment a figure describes. Rosc is not made, endorsed or sponsored by any
camera or lens maker, or by Epic Games.
