// Copyright 2026 Fiavaion
// SPDX-License-Identifier: Apache-2.0

import CoreMotion
import Flutter
import Foundation
#if DEBUG
import notify
#endif

/// Rotations as the protocol sends them: w, x, y, z.
enum Quaternion {
  static func times(_ a: [Double], _ b: [Double]) -> [Double] {
    [
      a[0] * b[0] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3],
      a[0] * b[1] + a[1] * b[0] + a[2] * b[3] - a[3] * b[2],
      a[0] * b[2] - a[1] * b[3] + a[2] * b[0] + a[3] * b[1],
      a[0] * b[3] + a[1] * b[2] - a[2] * b[1] + a[3] * b[0],
    ]
  }

  static func conjugate(_ q: [Double]) -> [Double] { [q[0], -q[1], -q[2], -q[3]] }

  /// A turn of the given degrees about an axis.
  static func turn(_ x: Double, _ y: Double, _ z: Double, degrees: Double) -> [Double] {
    let half = degrees * .pi / 360
    let s = sin(half)
    return [cos(half), x * s, y * s, z * s]
  }
}

/// The device's rotation for the Dart side: Core Motion's attitude with the vertical as its only
/// reference. It uses the gyroscope and the accelerometer but not the compass, so steel and cables
/// on a set do not swing it. The device's axes and the world's (z up) are the ones Android's game
/// rotation vector has, so the editor reads both alike.
final class RotationStream: NSObject, FlutterStreamHandler {
  private let motion = CMMotionManager()
  private var sink: FlutterEventSink?

  /// A rotation the test script holds the device at, in place of the sensor's.
  private var held: [Double]?

  /// The newest rotation from the sensor.
  private var newest: [Double]?

  /// The rotation now, for the AR position to be turned into its world.
  func latest() -> [Double]? { held ?? newest }

  func onListen(withArguments arguments: Any?, eventSink events: @escaping FlutterEventSink) -> FlutterError? {
    sink = events
    if let held {
      events(held)
    }
    guard motion.isDeviceMotionAvailable else {
      if held == nil {
        events(FlutterError(code: "no-sensor", message: "This device has no rotation sensor, so it cannot operate a support.", details: nil))
      }
      return nil
    }
    motion.deviceMotionUpdateInterval = 1.0 / 60.0
    motion.startDeviceMotionUpdates(using: .xArbitraryZVertical, to: .main) { [weak self] update, _ in
      guard let self, self.held == nil, let attitude = update?.attitude.quaternion else {
        return
      }
      let value = [attitude.w, attitude.x, attitude.y, attitude.z]
      self.newest = value
      self.sink?(value)
    }
    return nil
  }

  func onCancel(withArguments arguments: Any?) -> FlutterError? {
    motion.stopDeviceMotionUpdates()
    sink = nil
    return nil
  }

  func hold(_ rotation: [Double]) {
    held = rotation
    sink?(rotation)
  }
}

#if DEBUG
/// Debug builds only: the test script connects, pairs and turns the device by Darwin notification,
/// since the Simulator has no motion sensors. A notification carries one number, its state:
///
///     xcrun simctl spawn <device> notifyutil -s com.fiavaion.rosccam.TEST_CONNECT 2130706433 -p com.fiavaion.rosccam.TEST_CONNECT
///     xcrun simctl spawn <device> notifyutil -s com.fiavaion.rosccam.TEST_PAIR 1234 -p com.fiavaion.rosccam.TEST_PAIR
///     xcrun simctl spawn <device> notifyutil -s com.fiavaion.rosccam.TEST_ROTATION <packed> -p com.fiavaion.rosccam.TEST_ROTATION
///
/// TEST_CONNECT's number is the editor's IPv4 address (127.0.0.1 above: the Simulator is on the
/// Mac's own network). TEST_ROTATION holds the device in landscape, its top to the left, turned
/// right, tipped up and leaned clockwise from facing north; each angle is packed as hundredths of
/// a degree plus 36000, right in the lowest 20 bits, then up, then roll.
final class TestHooks: NSObject, FlutterStreamHandler {
  static let connect = "com.fiavaion.rosccam.TEST_CONNECT"
  static let pair = "com.fiavaion.rosccam.TEST_PAIR"
  static let rotation = "com.fiavaion.rosccam.TEST_ROTATION"

  private let stream: RotationStream
  private var tokens: [Int32] = []

  init(rotation: RotationStream) {
    stream = rotation
  }

  func onListen(withArguments arguments: Any?, eventSink events: @escaping FlutterEventSink) -> FlutterError? {
    hear(Self.connect) { state in events(["connect": Self.address(state)]) }
    hear(Self.pair) { state in events(["pair": String(format: "%04llu", state)]) }
    hear(Self.rotation) { [stream] state in
      let angles = Self.angles(state)
      stream.hold(Self.held(right: angles.right, up: angles.up, roll: angles.roll))
    }
    return nil
  }

  func onCancel(withArguments arguments: Any?) -> FlutterError? {
    tokens.forEach { notify_cancel($0) }
    tokens = []
    return nil
  }

  private func hear(_ name: String, _ heard: @escaping (UInt64) -> Void) {
    var token: Int32 = 0
    let status = notify_register_dispatch(name, &token, .main) { token in
      var state: UInt64 = 0
      notify_get_state(token, &state)
      heard(state)
    }
    if status == NOTIFY_STATUS_OK {
      tokens.append(token)
    }
  }

  /// The IPv4 address a number stands for, its first part in the highest byte.
  static func address(_ state: UInt64) -> String {
    "\(state >> 24 & 255).\(state >> 16 & 255).\(state >> 8 & 255).\(state & 255)"
  }

  /// The three angles packed in a TEST_ROTATION number, in degrees.
  static func angles(_ state: UInt64) -> (right: Double, up: Double, roll: Double) {
    let unpack = { (shift: UInt64) in Double(state >> shift & 0xFFFFF) / 100 - 360 }
    return (unpack(0), unpack(20), unpack(40))
  }

  /// The device held in landscape, top to the left, facing north (+y), then turned so.
  static func held(right: Double, up: Double, roll: Double) -> [Double] {
    // Its x up, its y west and its z south.
    let north = [0.5, 0.5, -0.5, 0.5]
    let leaned = Quaternion.times(Quaternion.turn(0, 1, 0, degrees: roll), north)
    let tipped = Quaternion.times(Quaternion.turn(1, 0, 0, degrees: up), leaned)
    return Quaternion.times(Quaternion.turn(0, 0, 1, degrees: -right), tipped)
  }
}
#endif
