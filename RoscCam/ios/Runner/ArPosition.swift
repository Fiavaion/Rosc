// Copyright 2026 Fiavaion
// SPDX-License-Identifier: Apache-2.0

import ARKit
import Flutter

/// Where the device is carried, from ARKit, for Steadicam, handheld and drone. Sent as
/// [x, y, z, tracked] in metres, in the world frame of the rotation (right-handed, z up), so that
/// walking where the device looks moves the camera where it looks. A device without ARKit's world
/// tracking, or without the camera allowed, sends [0, 0, 0, 0]: the support keeps its place.
///
/// ARKit needs the camera to track; nothing of the camera's picture is shown, kept or sent.
final class ArPosition: NSObject, FlutterStreamHandler, ARSessionDelegate {
  static let untracked: [Double] = [0, 0, 0, 0]

  private let rotation: RotationStream
  private var sink: FlutterEventSink?
  private var session: ARSession?
  private var wasTracked = false

  init(rotation: RotationStream) {
    self.rotation = rotation
  }

  func onListen(withArguments arguments: Any?, eventSink events: @escaping FlutterEventSink) -> FlutterError? {
    sink = events
    events(Self.untracked)
    guard ARWorldTrackingConfiguration.isSupported else {
      return nil
    }
    let configuration = ARWorldTrackingConfiguration()
    configuration.worldAlignment = .gravity
    configuration.isLightEstimationEnabled = false
    // Its updates come on the main queue. The first run asks for the camera; a refusal comes back
    // as a failure, and the rotation still works.
    let session = ARSession()
    session.delegate = self
    session.run(configuration)
    self.session = session
    return nil
  }

  func onCancel(withArguments arguments: Any?) -> FlutterError? {
    session?.pause()
    session = nil
    sink = nil
    wasTracked = false
    return nil
  }

  func session(_ session: ARSession, didUpdate frame: ARFrame) {
    var tracked = false
    if case .normal = frame.camera.trackingState {
      tracked = true
    }
    if tracked, let sensor = rotation.latest() {
      let transform = frame.camera.transform
      let turn = simd_quatf(transform)
      sink?(Self.toRotationWorld(
        x: Double(transform.columns.3.x), y: Double(transform.columns.3.y), z: Double(transform.columns.3.z),
        camera: [Double(turn.real), Double(turn.imag.x), Double(turn.imag.y), Double(turn.imag.z)], sensor: sensor))
    } else if wasTracked {
      sink?(Self.untracked)
    }
    wasTracked = tracked
  }

  func session(_ session: ARSession, didFailWithError error: Error) {
    // The camera refused or taken by another app: no position.
    sink?(Self.untracked)
    wasTracked = false
  }

  func sessionWasInterrupted(_ session: ARSession) {
    // The app put behind another, or the camera taken for a while: no position until ARKit tracks again.
    sink?(Self.untracked)
    wasTracked = false
  }

  /// ARKit's world is y up; the rotation's is z up, with a heading of its own. Both are level, so
  /// they differ by a quarter turn about x and a turn about the vertical, which is measured on
  /// every frame from the two rotations of the device. ARKit gives the rotation of its camera,
  /// whose x runs down the device's length from its top and whose y is the device's x, so the
  /// camera's rotation is taken to the device's first.
  static func toRotationWorld(x: Double, y: Double, z: Double, camera: [Double], sensor: [Double]) -> [Double] {
    let quarter = Double.pi / 4
    let deviceInCamera = [cos(quarter), 0, 0, sin(quarter)]
    let up = [cos(quarter), sin(quarter), 0, 0]
    let arZUp = Quaternion.times(up, Quaternion.times(camera, deviceInCamera))
    let between = Quaternion.times(sensor, Quaternion.conjugate(arZUp))
    let heading = 2 * atan2(between[3], between[0])
    // The position, z up, then turned to the rotation's heading.
    let px = x
    let py = -z
    let pz = y
    let c = cos(heading)
    let s = sin(heading)
    return [c * px - s * py, s * px + c * py, pz, 1]
  }
}
