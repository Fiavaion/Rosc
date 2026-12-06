# RoscCam

RoscCam makes a phone or tablet the camera of a Rosc shot. It shows the camera's picture, turns the
camera's support as you turn the device, and carries the controls for a take: Operate, Zero, Record,
Bake Take, the next and previous lens of the kit, and a rack to a focus mark. Its panels carry the
Rosc panel's controls for the camera and its support, the lens, the motion, and the positions a
move goes through. How it talks to the
editor is in [docs/rosccam-protocol.md](../docs/rosccam-protocol.md); why it is built this way is in
[ADR-014](../docs/adr/ADR-014-rosccam-app.md). How to use it is in the Rosc user guide.

It is a Flutter app: one codebase for Android and iOS. Both are built and tested against the editor,
Android on its emulator and iOS on its Simulator. Neither is in a store: the Android app installs
from its APK, and the iOS app goes on a device from Xcode.

## Build for Android (Windows)

You need [Flutter](https://docs.flutter.dev/get-started/install) (on `PATH`, or `FLUTTER_ROOT` set to
its folder) and the Android SDK (`ANDROID_HOME` set to its folder). From the repository's root:

```powershell
powershell -File tools/build-rosccam.ps1            # checks, tests and builds the APK
powershell -File tools/build-rosccam.ps1 -Debug     # a debug build, with the test hooks
```

The APK is in `RoscCam/build/app/outputs/flutter-apk/`. Install it on a phone with
`adb install app-release.apk`, or copy it to the phone and open it there (allow installing from
that source when Android asks).

A release build is signed with the key that `android/key.properties` names (`storeFile`,
`storePassword`, `keyAlias`, `keyPassword`; the file and the key are never committed). Without
that file it is signed with the computer's Android debug key. Android installs an update only
over an app signed with the same key, so moving to another key means uninstalling the app first.

## Build for iOS (Mac)

You need [Flutter](https://docs.flutter.dev/get-started/install), Xcode with an iOS platform, and
PowerShell 7 (`brew install powershell`). From the repository's root:

```sh
pwsh -File tools/build-rosccam.ps1            # checks, tests and builds the app, not signed
pwsh -File tools/build-rosccam.ps1 -Debug     # a debug build for the Simulator, with the test hooks
```

The app that makes is in `RoscCam/build/ios/`. It is not signed, so it cannot be copied to a device
as it is. To put RoscCam on your own iPhone or iPad:

1. Open `RoscCam/ios/Runner.xcworkspace` in Xcode.
2. Choose the Runner target, then Signing & Capabilities, and choose your team. An Apple ID without
   the paid developer programme works; an app signed that way runs for seven days before it has to be
   put on again. If Xcode says the bundle identifier is taken, change it to one of your own.
3. Connect the device, choose it at the top of the window, and press Run. The first time, the device
   asks you to trust the developer, under Settings > General > VPN & Device Management.

The app asks for the local network (to reach the editor) and, when it first pairs, for the camera
(ARKit tracks where the device is carried, which a Steadicam, handheld rig or drone follows; nothing
the camera sees is shown, kept or sent). It does not list the editors on the network on a real device: iOS lets an app hear their
announcements only with Apple's multicast networking entitlement, which Apple gives on request to a
paid developer account and which this project does not have. Type the address the Grip tab shows.

## Test

- `flutter test` in this folder runs the app's own tests (the protocol, the link, the screens).
- `powershell -File tools/test-rosccam.ps1` runs the app on the Android emulator against a headless
  editor: it pairs, turns the device 30° and checks that the support pans 30°, and checks that the
  device's screen shows the camera's picture. A debug build takes the turn from the script by an
  Android broadcast, because the emulator's own rotation cannot be turned from a script
  (`MainActivity.kt` lists the broadcasts). A release build has no such hooks.
- `pwsh -File tools/test-rosccam.ps1` on a Mac does the same with the app on the iOS Simulator,
  after running the iOS side's own tests (`ios/RunnerTests`). The Simulator has no motion sensors,
  so a debug build takes the turn from the script by a Darwin notification (`ios/Runner/Motion.swift`
  lists them). The script makes a Simulator of its own, "RoscCam Tests", the first time.
- The editor's test looks for the picture left of the controls at each inset a screen's cut-out or
  round corners could give, so either script can use a device with a cut-out.
- What only a real device shows is not covered by either: the rotation from its sensors, the
  position from ARCore or ARKit, and the network prompts.

## Code

| File | What it does |
|---|---|
| `lib/protocol.dart` | The messages, as the protocol document lays them out |
| `lib/link.dart` | The connection to an editor: hello, pairing, then motion and controls out, picture and state in |
| `lib/finder.dart` | Hears the editors' announcements on the network |
| `lib/device.dart` | What the device's own code gives: rotation, AR position, name |
| `lib/screens.dart` | Find an editor, pair, and the camera screen |
| `lib/panels.dart` | The panels that take the control rail's place: camera, lens, motion, positions, warnings |
| `android/.../MainActivity.kt`, `ArPosition.kt` | Android's side of `lib/device.dart` |
| `ios/Runner/AppDelegate.swift`, `Motion.swift`, `ArPosition.swift` | iOS's side of `lib/device.dart` |

## The iOS side

The same three channels as on Android:

- `rosccam/rotation` (event channel): Core Motion's attitude in the `xArbitraryZVertical` frame,
  as `[w, x, y, z]`, 60 times a second.
- `rosccam/position` (event channel): ARKit's position as `[x, y, z, tracked]` in metres, in the
  same frame as the rotation (z up), with `tracked` 1 while ARKit tracks.
- `rosccam/device` (method channel): `name` gives the device's name.

The app is held in landscape with the top of the device to the left, as on Android. Flutter calls
that hold `landscapeLeft` on Android and `landscapeRight` on iOS (`cameraHold` in `lib/main.dart`),
and `Info.plist` allows that one way round. An iPhone keeps to it. An iPad on iPadOS 26 or later does
not (seen on the iPadOS 26.5 Simulator): it shows an app whichever way it is held, so the operator
holds it so.
