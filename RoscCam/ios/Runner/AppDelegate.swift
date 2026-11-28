// Copyright 2026 Fiavaion
// SPDX-License-Identifier: Apache-2.0

import Flutter
import UIKit

/// What the app needs from iOS itself: the device's rotation, its position where AR tracks it, its
/// name, and in debug builds the test script's hooks.
@main
@objc class AppDelegate: FlutterAppDelegate, FlutterImplicitEngineDelegate {
  private let rotation = RotationStream()
  private lazy var position = ArPosition(rotation: rotation)
  #if DEBUG
  private lazy var testHooks = TestHooks(rotation: rotation)
  #endif

  override func application(
    _ application: UIApplication,
    didFinishLaunchingWithOptions launchOptions: [UIApplication.LaunchOptionsKey: Any]?
  ) -> Bool {
    // An operator holds the device still for minutes at a time; the screen must not go dark.
    application.isIdleTimerDisabled = true
    return super.application(application, didFinishLaunchingWithOptions: launchOptions)
  }

  func didInitializeImplicitFlutterEngine(_ engineBridge: FlutterImplicitEngineBridge) {
    GeneratedPluginRegistrant.register(with: engineBridge.pluginRegistry)
    let messenger = engineBridge.applicationRegistrar.messenger()
    FlutterEventChannel(name: "rosccam/rotation", binaryMessenger: messenger).setStreamHandler(rotation)
    FlutterEventChannel(name: "rosccam/position", binaryMessenger: messenger).setStreamHandler(position)
    FlutterMethodChannel(name: "rosccam/device", binaryMessenger: messenger).setMethodCallHandler { call, result in
      switch call.method {
      case "name":
        result(UIDevice.current.name)
      case "broadcasts":
        // iOS has nothing to turn on: an app hears the editors' announcements when Apple has
        // given it the multicast entitlement, and not otherwise.
        result(nil)
      default:
        result(FlutterMethodNotImplemented)
      }
    }
    #if DEBUG
    FlutterEventChannel(name: "rosccam/test", binaryMessenger: messenger).setStreamHandler(testHooks)
    #endif
  }
}
