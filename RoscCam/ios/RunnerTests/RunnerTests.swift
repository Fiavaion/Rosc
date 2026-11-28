// Copyright 2026 Fiavaion
// SPDX-License-Identifier: Apache-2.0

import Foundation
import Testing

@testable import Runner

/// The sums behind what the device sends: no sensor or camera is needed for them.
struct RunnerTests {
  /// A vector of the device's own frame, in the world a rotation turns it into.
  private func turned(_ rotation: [Double], _ x: Double, _ y: Double, _ z: Double) -> [Double] {
    Array(Quaternion.times(Quaternion.times(rotation, [0, x, y, z]), Quaternion.conjugate(rotation))[1...])
  }

  private func near(_ a: [Double], _ b: [Double], within: Double = 1e-9) -> Bool {
    a.count == b.count && zip(a, b).allSatisfy { abs($0 - $1) < within }
  }

  @Test func theTestHoldFacesNorthWithTheTopOfTheDeviceToTheLeft() {
    let level = TestHooks.held(right: 0, up: 0, roll: 0)
    // The back of the device (its -z) looks north (+y); its right side (+x) is up.
    #expect(near(turned(level, 0, 0, -1), [0, 1, 0]))
    #expect(near(turned(level, 1, 0, 0), [0, 0, 1]))
  }

  @Test func theTestHoldTurnsRightAndTipsUp() {
    let right = turned(TestHooks.held(right: 30, up: 0, roll: 0), 0, 0, -1)
    #expect(near(right, [sin(Double.pi / 6), cos(Double.pi / 6), 0]))
    let up = turned(TestHooks.held(right: 0, up: 10, roll: 0), 0, 0, -1)
    #expect(near(up, [0, cos(Double.pi / 18), sin(Double.pi / 18)]))
  }

  @Test func aTestHooksNumberIsReadBack() {
    #expect(TestHooks.address(2_130_706_433) == "127.0.0.1")
    let packed = UInt64(39000) | UInt64(37000) << 20 | UInt64(35950) << 40
    let angles = TestHooks.angles(packed)
    #expect(near([angles.right, angles.up, angles.roll], [30, 10, -0.5]))
  }

  /// ARKit's world is turned 40° about the vertical from the rotation's: a place in ARKit's world
  /// comes out turned by as much, whichever way the device is held.
  @Test func anArPositionIsTurnedToTheRotationsWorld() {
    let heading = 40.0
    let quarter = Double.pi / 4
    for sensor in [TestHooks.held(right: 0, up: 0, roll: 0), TestHooks.held(right: 70, up: 20, roll: -8)] {
      // The device's rotation as ARKit would give it: in its own level world, y up, and of its camera.
      let inArLevel = Quaternion.times(Quaternion.turn(0, 0, 1, degrees: -heading), sensor)
      let inAr = Quaternion.times([cos(quarter), -sin(quarter), 0, 0], inArLevel)
      let camera = Quaternion.times(inAr, [cos(quarter), 0, 0, -sin(quarter)])
      // One metre east, two north and three up in ARKit's level world; ARKit's y is up, its z south.
      let sent = ArPosition.toRotationWorld(x: 1, y: 3, z: -2, camera: camera, sensor: sensor)
      let c = cos(heading * Double.pi / 180)
      let s = sin(heading * Double.pi / 180)
      #expect(near(sent, [c * 1 - s * 2, s * 1 + c * 2, 3, 1]))
    }
  }
}
