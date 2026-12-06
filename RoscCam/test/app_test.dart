// Copyright 2026 Fiavaion
// SPDX-License-Identifier: Apache-2.0

import 'dart:async';
import 'dart:io';

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';
import 'package:rosccam/link.dart';
import 'package:rosccam/main.dart';
import 'package:rosccam/panels.dart';
import 'package:rosccam/protocol.dart';
import 'package:rosccam/screens.dart';

/// An editor at the other end of a link, as far as the app can tell.
class FakeEditor {
  final StreamController<List<int>> incoming = StreamController();
  final MessageReader _reader = MessageReader();
  final List<Message> sent = [];

  EditorLink link() => EditorLink(incoming.stream, _receive, deviceName: 'Test phone', appVersion: '0.1.0');

  void _receive(List<int> bytes) {
    _reader.add(bytes);
    for (var message = _reader.next(); message != null; message = _reader.next()) {
      sent.add(message);
    }
  }

  void say(int type, Map<String, Object?> json) => incoming.add(encodeJson(type, json));

  /// The JSON of the controls the app has sent.
  List<Map<String, Object?>?> get controls => sent.where((m) => m.type == MessageType.control).map((m) => m.json).toList();
}

/// What the editor offers, as the protocol's example has it, with a second body and kit.
const Map<String, Object?> catalogueJson = {
  'cameras': ['A Cam', 'B Cam'],
  'bodies': [
    {'id': 'arri-alexa-35', 'name': 'ARRI ALEXA 35'},
    {'id': 'red-v-raptor', 'name': 'RED V-RAPTOR'},
  ],
  'kits': [
    {'id': 'arri-signature-primes', 'name': 'ARRI Signature Primes'},
    {'id': 'cooke-s4', 'name': 'Cooke S4/i'},
  ],
  'lenses': ['18 mm T1.8', '25 mm T1.8', '35 mm T1.8'],
  'supports': [
    {'id': '', 'name': 'No support'},
    {'id': 'tripod-fluid-head', 'name': 'Tripod with fluid head'},
  ],
  'smoothings': ['Off', 'Light', 'Medium', 'Heavy'],
  'styles': ['Locked off', 'Fluid head', 'Remote head', 'Steadicam', 'Handheld', 'Drone'],
};

/// Lays text out in Roboto, a phone's own font, from the Flutter SDK, so a test sees where a
/// phone's text wraps: the test font's letters are as wide as they are high.
Future<void> loadRoboto() async {
  final artifacts = Platform.resolvedExecutable.substring(0, Platform.resolvedExecutable.indexOf('${Platform.pathSeparator}engine'));
  final loader = FontLoader('Roboto');
  for (final weight in ['regular', 'medium']) {
    loader.addFont(File('$artifacts/material_fonts/roboto-$weight.ttf').readAsBytes().then(ByteData.sublistView));
  }
  await loader.load();
}

/// A device with a rotation sensor, as a phone has, and no AR position.
void stubDevice(WidgetTester tester) {
  final messenger = tester.binding.defaultBinaryMessenger;
  messenger.setMockStreamHandler(
      const EventChannel('rosccam/rotation'), MockStreamHandler.inline(onListen: (_, sink) => sink.success([0.0, 0.0, 0.0, 1.0])));
  messenger.setMockStreamHandler(const EventChannel('rosccam/position'), MockStreamHandler.inline(onListen: (_, _) {}));
}

/// The camera screen of a small phone held sideways, paired with an editor that has sent the
/// catalogue and [state].
Future<(FakeEditor, RoscCamController)> pairedCamera(WidgetTester tester, Map<String, Object?> state, {Size size = const Size(640, 360)}) async {
  await tester.runAsync(loadRoboto);
  await tester.binding.setSurfaceSize(size);
  stubDevice(tester);
  final editor = FakeEditor();
  final controller = RoscCamController();
  await tester.pumpWidget(RoscCamApp(controller: controller));
  controller.use(editor.link());
  editor.say(MessageType.welcome, {'protocol': 2, 'editor': 'Rosc 0.1.0'});
  editor.say(MessageType.paired, {'paired': true});
  editor.say(MessageType.catalogue, catalogueJson);
  editor.say(MessageType.state, state);
  await tester.pumpAndSettle();
  return (editor, controller);
}

Future<void> openPanel(WidgetTester tester, String department) async {
  await tester.tap(find.widgetWithText(OutlinedButton, department));
  await tester.pumpAndSettle();
}

/// Every control of the open panel is a target of 48 or more each way.
void expectTargets(WidgetTester tester) {
  final panel = find.byType(DepartmentPanel);
  for (final control in [
    ...find.descendant(of: panel, matching: find.bySubtype<ButtonStyleButton>()).evaluate(),
    ...find.descendant(of: panel, matching: find.byType(IconButton)).evaluate(),
    ...find.descendant(of: panel, matching: find.byType(ListTile)).evaluate(),
  ]) {
    final size = control.size!;
    expect(size.width >= minTarget && size.height >= minTarget, isTrue, reason: '${control.widget} is $size');
  }
}

/// Scrolls the open panel down, or [up], until [finder] is in view.
Future<void> scrollTo(WidgetTester tester, Finder finder, {bool up = false}) async {
  await tester.scrollUntilVisible(finder, up ? -80 : 80, scrollable: find.descendant(of: find.byType(DepartmentPanel), matching: find.byType(Scrollable)));
  await tester.ensureVisible(finder);
  await tester.pumpAndSettle();
}

/// The slider of the [ValueSlider] with this label.
Finder sliderOf(String label) => find.descendant(of: find.widgetWithText(ValueSlider, label), matching: find.byType(Slider));

/// The positions panel's controls for the position with this label.
Finder position(String label) =>
    find.ancestor(of: find.text(label), matching: find.byWidgetPredicate((widget) => '${widget.runtimeType}' == '_PositionControls'));

/// Disconnects, as the operator would, and tidies up.
Future<void> finish(WidgetTester tester, FakeEditor editor, RoscCamController controller) async {
  controller.disconnect();
  await tester.pumpAndSettle();
  controller.dispose();
  unawaited(editor.incoming.close());
}

void main() {
  test('the link says hello, pairs, and only then sends motion and controls', () async {
    final editor = FakeEditor();
    final link = editor.link();
    expect(editor.sent.single.type, MessageType.hello);
    expect(editor.sent.single.json, {'protocol': 2, 'device': 'Test phone', 'app': '0.1.0'});

    editor.say(MessageType.welcome, {'protocol': 2, 'editor': 'Rosc 0.1.0'});
    await pumpEventQueue();
    expect(link.editor, 'Rosc 0.1.0');
    expect(link.phase, LinkPhase.pairing);

    link.control('operate');
    link.sendMotion(const Motion(seconds: 0, rotation: [1, 0, 0, 0]));
    expect(editor.sent.length, 1, reason: 'nothing but the hello goes before pairing');

    link.pair('1234');
    expect(editor.sent.last.json, {'code': '1234'});
    editor.say(MessageType.paired, {'paired': false, 'reason': 'That is not the code the editor shows.'});
    await pumpEventQueue();
    expect(link.isPaired, isFalse);
    expect(link.problem, startsWith('That is not the code'));

    editor.say(MessageType.paired, {'paired': true});
    editor.say(MessageType.state, {'camera': 'A Cam', 'operating': false, 'marks': ['Mark 1: 2 m']});
    await pumpEventQueue();
    expect(link.isPaired, isTrue);
    expect(link.state.camera, 'A Cam');
    editor.say(MessageType.catalogue, catalogueJson);
    await pumpEventQueue();
    expect(link.catalogue.cameras, ['A Cam', 'B Cam']);

    link.control('lens', {'step': 1});
    expect(editor.controls.single, {'action': 'lens', 'step': 1});
    link.sendMotion(const Motion(seconds: 1, rotation: [1, 0, 0, 0]));
    expect(editor.sent.last.type, MessageType.motion);
    expect(editor.sent.last.body.length, motionBytes);

    editor.say(MessageType.result, {'action': 'lens', 'ok': false, 'message': 'This is the last lens of the kit.'});
    await pumpEventQueue();
    expect(link.result.value?.ok, isFalse);
    expect(link.result.value?.message, 'This is the last lens of the kit.');

    await editor.incoming.close();
    await pumpEventQueue();
    expect(link.phase, LinkPhase.closed);
    expect(link.problem, contains('ended the connection'));
    link.dispose();
  });

  test('an editor of another protocol is let go, saying which to update', () async {
    final editor = FakeEditor();
    final link = editor.link();
    editor.say(MessageType.welcome, {'protocol': 3, 'editor': 'Rosc 0.4.0'});
    await pumpEventQueue();
    expect(link.phase, LinkPhase.closed);
    expect(link.problem, contains('Update the older'));
    link.dispose();
  });

  test("the version sent to the editor is pubspec.yaml's", () {
    final version = RegExp(r'^version: (\S+)\+', multiLine: true).firstMatch(File('pubspec.yaml').readAsStringSync())!.group(1);
    expect(appVersion, version);
  });

  test('frame lines are round the delivered part of the picture', () {
    const picture = Size(960, 540);
    expect(FrameLines.frameIn(picture, 0), Offset.zero & picture, reason: 'no delivery aspect: the whole picture');
    final scope = FrameLines.frameIn(picture, 2.39);
    expect(scope.width, 960);
    expect(scope.height, closeTo(960 / 2.39, 1e-9));
    expect(scope.center, picture.center(Offset.zero));
    final square = FrameLines.frameIn(picture, 1);
    expect(square.size, const Size(540, 540));
  });

  testWidgets('the operator pairs, then works the camera from the controls', (tester) async {
    await tester.binding.setSurfaceSize(const Size(915, 412));
    stubDevice(tester);
    final editor = FakeEditor();
    final controller = RoscCamController();
    await tester.pumpWidget(RoscCamApp(controller: controller));
    expect(find.text('Editors on this network'), findsOneWidget);

    controller.use(editor.link());
    editor.say(MessageType.welcome, {'protocol': 2, 'editor': 'Rosc 0.1.0'});
    await tester.pumpAndSettle();
    expect(find.text('Pair with Rosc 0.1.0'), findsOneWidget);
    await tester.enterText(find.byType(TextField), '48a21x9');
    expect(editor.sent.last.json, {'code': '4821'}, reason: 'the code takes four digits and nothing else, and goes at the fourth');
    expect(tester.widget<TextField>(find.byType(TextField)).controller!.text, isEmpty, reason: 'ready for another try if it was wrong');

    editor.say(MessageType.paired, {'paired': true});
    editor.say(MessageType.state, {
      'camera': 'A Cam', 'support': 'Tripod', 'operating': false, 'lens': '35 mm', 'tStop': 'T2.8', 'focus': '2.4 m',
      'marks': ['Mark 1: 4.5 m'], 'warnings': [],
    });
    await tester.pumpAndSettle();
    expect(find.text('A Cam'), findsOneWidget);
    expect(find.text('35 mm · T2.8 · 2.4 m'), findsOneWidget);
    expect(find.text('Waiting for the picture…'), findsOneWidget);

    // Every control is a target of 48 or more each way.
    for (final button in tester.widgetList<ButtonStyleButton>(find.bySubtype<ButtonStyleButton>())) {
      final size = tester.getSize(find.byWidget(button));
      expect(size.width >= minTarget && size.height >= minTarget, isTrue, reason: '${button.child} is $size');
    }

    await tester.tap(find.text('Operate'));
    await tester.tap(find.text('Lens +'));
    await tester.tap(find.text('Rack to Mark'));
    await tester.pumpAndSettle();
    await tester.tap(find.text('Mark 1: 4.5 m'));
    await tester.pumpAndSettle();
    expect(editor.controls, [
      {'action': 'operate'},
      {'action': 'lens', 'step': 1},
      {'action': 'rack', 'mark': 0},
    ]);

    editor.say(MessageType.state, {'camera': 'A Cam', 'operating': true, 'live': true, 'recording': true, 'takeSeconds': 3.2, 'warnings': ['Pan peaks at 200°/s; this tripod manages 120°/s.']});
    editor.say(MessageType.result, {'action': 'bake', 'ok': false, 'message': 'Stop recording first.'});
    await tester.pumpAndSettle();
    expect(find.text('Recording 3.2 s'), findsOneWidget);
    expect(find.text('Stop'), findsOneWidget);
    expect(find.textContaining('Pan peaks'), findsOneWidget, reason: 'on the picture, in view');
    expect(find.text('Stop recording first.'), findsOneWidget, reason: 'a refused control says why');
    await tester.tap(find.text('Stop'));
    expect(editor.controls.last, {'action': 'stop'});

    // On a small phone held sideways, Disconnect is at the top of the rail, in view.
    await tester.binding.setSurfaceSize(const Size(640, 360));
    await tester.pumpAndSettle();
    expect(tester.takeException(), isNull);
    // With a phone's font and the longest status, the rail's controls fit without scrolling.
    await tester.runAsync(loadRoboto);
    editor.say(MessageType.state, {'camera': 'A Cam', 'support': 'Tripod with fluid head', 'operating': true, 'lens': '35 mm', 'tStop': 'T2.8', 'focus': '2.4 m'});
    await tester.pumpAndSettle();
    expect(find.text('Operating, but the editor hears no motion'), findsOneWidget);
    expect(tester.getRect(find.byType(OutlinedButton).last).bottom, lessThanOrEqualTo(360));
    await tester.tap(find.byTooltip('Disconnect'));
    await tester.pumpAndSettle();
    expect(find.text('Editors on this network'), findsOneWidget);
    controller.dispose();
    // The link let go of the stream at Disconnect; closing it only tidies up.
    unawaited(editor.incoming.close());
  }, timeout: const Timeout(Duration(seconds: 60)));

  testWidgets('the camera panel takes the place of the rail and chooses the camera, the body and the support', (tester) async {
    final (editor, controller) = await pairedCamera(tester, {'cameraIndex': 0, 'bodyId': 'arri-alexa-35', 'supportId': ''});
    await openPanel(tester, 'Camera');
    expect(find.text('Operate'), findsNothing, reason: 'the panel is in the place of the rail');
    expect(find.text('Waiting for the picture…'), findsOneWidget, reason: 'and the picture is still there');
    expectTargets(tester);
    expect(tester.widget<ListTile>(find.widgetWithText(ListTile, 'A Cam')).selected, isTrue);
    expect(tester.widget<ListTile>(find.widgetWithText(ListTile, 'ARRI ALEXA 35')).selected, isTrue);

    await tester.tap(find.text('A Cam'));
    await tester.tap(find.text('B Cam'));
    await tester.tap(find.text('RED V-RAPTOR'));
    await scrollTo(tester, find.text('Tripod with fluid head'));
    expect(tester.widget<ListTile>(find.widgetWithText(ListTile, 'No support')).selected, isTrue, reason: 'the empty id is no support');
    await tester.tap(find.text('Tripod with fluid head'));
    expect(editor.controls, [
      {'action': 'camera', 'index': 1},
      {'action': 'body', 'id': 'red-v-raptor'},
      {'action': 'support', 'id': 'tripod-fluid-head'},
    ], reason: 'the camera already chosen is not sent again');

    await tester.tap(find.byTooltip('Back'));
    await tester.pumpAndSettle();
    expect(find.text('Operate'), findsOneWidget);
    await finish(tester, editor, controller);
  });

  testWidgets('the lens panel chooses the kit and the lens, and sets a zoom once, when the drag ends', (tester) async {
    final (editor, controller) = await pairedCamera(tester, {'kitId': 'arri-signature-primes', 'lensIndex': 2});
    await openPanel(tester, 'Lens');
    expectTargets(tester);
    expect(find.byType(Slider), findsNothing, reason: 'a prime has no zoom');
    await tester.tap(find.text('Cooke S4/i'));
    await tester.tap(find.text('18 mm T1.8'));
    expect(editor.controls, [
      {'action': 'kit', 'id': 'cooke-s4'},
      {'action': 'lens', 'index': 0},
    ]);

    final zoom = {
      'kitId': 'arri-signature-primes', 'lensIndex': 2,
      'zoom': {'widest': 24, 'longest': 70, 'now': 35},
    };
    editor.say(MessageType.state, zoom);
    await tester.pumpAndSettle();
    await scrollTo(tester, find.byType(Slider));
    expect(find.text('35 mm'), findsOneWidget);
    final drag = await tester.startGesture(tester.getCenter(find.byType(Slider)));
    await tester.pump();
    await drag.moveBy(const Offset(30, 0));
    await tester.pump();
    expect(editor.controls.where((c) => c?['action'] == 'zoom'), isEmpty, reason: 'nothing goes while the drag lasts');
    expect(find.text('35 mm'), findsNothing, reason: 'the value dragged to shows');
    await drag.up();
    await tester.pumpAndSettle();
    final sent = editor.controls.where((c) => c?['action'] == 'zoom').single!;
    expect(sent['mm']! as num, allOf(greaterThan(35), lessThanOrEqualTo(70)));
    expect(find.text('${sent['mm']} mm'), findsOneWidget, reason: 'the value dragged to stays until the editor answers');
    await tester.pump(const Duration(seconds: 1));
    expect(find.text('35 mm'), findsOneWidget, reason: 'an editor that did not take it is believed after a second');
    editor.say(MessageType.state, {...zoom, 'zoom': {'widest': 24, 'longest': 70, 'now': sent['mm']}});
    await tester.pumpAndSettle();
    expect(find.text('${sent['mm']} mm'), findsOneWidget);
    await finish(tester, editor, controller);
  });

  testWidgets('the motion panel sets damping, the scale, the take and the operator, each slider once when its drag ends', (tester) async {
    final state = {
      'damping': 0, 'scale': 1, 'smoothing': 2, 'stabilise': 25, 'style': 3, 'intensity': 100, 'take': 1, 'hasTake': false,
      'locks': {'pan': true, 'tilt': false, 'roll': false, 'position': false},
    };
    final (editor, controller) = await pairedCamera(tester, state);
    await openPanel(tester, 'Motion');
    expectTargets(tester);
    expect(find.textContaining('Damping and Scale act while operating'), findsOneWidget);

    for (final (label, action) in [('Damping', 'damping'), ('Stabilise', 'stabilise'), ('Intensity', 'intensity')]) {
      await scrollTo(tester, sliderOf(label));
      await tester.drag(sliderOf(label), const Offset(40, 0));
      await tester.pumpAndSettle();
      final sent = editor.controls.where((c) => c?['action'] == action).toList();
      expect(sent, hasLength(1), reason: '$label is sent once, when the drag ends');
      expect(sent.single!['percent'], isA<int>());
    }
    expect(editor.controls.map((c) => c!['percent']).toList(), everyElement(allOf(greaterThan(0), lessThanOrEqualTo(200))));

    await scrollTo(tester, sliderOf('Scale'), up: true);
    expect(find.text('1.0×'), findsOneWidget, reason: 'a scale of 1 is the middle of its slider');
    await tester.drag(sliderOf('Scale'), const Offset(40, 0));
    await tester.pumpAndSettle();
    final scaled = editor.controls.where((c) => c?['action'] == 'scale').toList();
    expect(scaled, hasLength(1), reason: 'Scale is sent once, when the drag ends');
    expect(scaled.single!['factor'], allOf(greaterThan(1), lessThanOrEqualTo(10)));

    editor.sent.clear();
    await scrollTo(tester, find.text('Medium'), up: true);
    await tester.tap(find.text('Medium'));
    await tester.pumpAndSettle();
    await tester.tap(find.text('Heavy').last);
    await tester.pumpAndSettle();
    await scrollTo(tester, find.text('Pan'));
    await tester.tap(find.text('Pan'));
    await scrollTo(tester, find.text('Tilt'));
    await tester.tap(find.text('Tilt'));
    await scrollTo(tester, find.text('Steadicam'));
    await tester.tap(find.text('Steadicam'));
    await tester.pumpAndSettle();
    await tester.tap(find.text('Handheld').last);
    await tester.pumpAndSettle();
    await scrollTo(tester, find.text('Discard Take'));
    expect(tester.widget<IconButton>(find.widgetWithIcon(IconButton, Icons.remove)).onPressed, isNull, reason: 'no take before the first');
    await tester.tap(find.byTooltip('Next take'));
    expect(tester.widget<ButtonStyleButton>(find.widgetWithText(FilledButton, 'Discard Take')).enabled, isFalse, reason: 'no take yet');
    expect(editor.controls, [
      {'action': 'smoothing', 'level': 3},
      {'action': 'lock', 'axis': 'pan', 'on': false},
      {'action': 'lock', 'axis': 'tilt', 'on': true},
      {'action': 'style', 'index': 4},
      {'action': 'take', 'number': 2},
    ]);

    editor.sent.clear();
    editor.say(MessageType.state, {...state, 'take': 2, 'hasTake': true});
    await tester.pumpAndSettle();
    expect(find.text('Take 2'), findsOneWidget);
    await tester.tap(find.byTooltip('Previous take'));
    await tester.tap(find.text('Discard Take'));
    expect(editor.controls, [
      {'action': 'take', 'number': 1},
      {'action': 'discard'},
    ]);
    editor.say(MessageType.state, {...state, 'hasTake': true, 'recording': true});
    await tester.pumpAndSettle();
    expect(tester.widget<ButtonStyleButton>(find.widgetWithText(FilledButton, 'Discard Take')).enabled, isFalse, reason: 'not while recording');
    await finish(tester, editor, controller);
  });

  testWidgets('a keyboard still closing after pairing does not squeeze the picture', (tester) async {
    final (editor, controller) = await pairedCamera(tester, {});
    final picture = tester.getRect(find.byType(PictureView));
    tester.view.viewInsets = const FakeViewPadding(bottom: 200);
    addTearDown(tester.view.resetViewInsets);
    await tester.pump();
    expect(tester.getRect(find.byType(PictureView)), picture);
    await finish(tester, editor, controller);
  });

  testWidgets('warnings keep to a strip of the picture, and the whole list opens in the place of the rail', (tester) async {
    final warnings = [
      for (final axis in ['Pan', 'Tilt', 'Roll', 'Height'])
        for (final kind in ['peaks at', 'accelerates at', 'jerks at'])
          '$axis $kind 389.8 a second; this steadicam manages 120 a second, so the take is not one it could make.',
    ];
    final (editor, controller) = await pairedCamera(tester, {'warnings': warnings}, size: const Size(800, 360));
    final strip = tester.getRect(find.byType(WarningList));
    expect(strip.height, lessThanOrEqualTo(100), reason: 'the operator frames with the picture: $strip');
    expect(find.text('10 more'), findsOneWidget);
    expect(strip.height, greaterThanOrEqualTo(minTarget));
    expect(find.bySemanticsLabel(RegExp('12 warnings')), findsOneWidget);

    await tester.tap(find.byType(WarningList));
    await tester.pumpAndSettle();
    expect(find.text('Operate'), findsNothing, reason: 'the list is in the place of the rail');
    expect(find.byType(WarningList), findsOneWidget, reason: 'and the picture keeps its strip');
    await scrollTo(tester, find.text(warnings.last));
    expect(find.text(warnings.last), findsOneWidget);
    await tester.tap(find.byTooltip('Back'));
    await tester.pumpAndSettle();
    expect(find.text('Operate'), findsOneWidget);

    editor.say(MessageType.state, {'warnings': warnings.sublist(0, 2)});
    await tester.pumpAndSettle();
    expect(find.textContaining('more'), findsNothing, reason: 'two warnings show as they are');
    expect(tester.getRect(find.byType(WarningList)).height, lessThanOrEqualTo(100), reason: 'one line each');
    await finish(tester, editor, controller);
  });

  testWidgets('the positions panel marks, goes to and times the positions, and bakes the move through them', (tester) async {
    final positions = [
      {'label': 'Mark 1', 'seconds': 4, 'easeIn': 25, 'easeOut': 25},
      {'label': 'Mark 2', 'seconds': 6, 'easeIn': 25, 'easeOut': 50},
      {'label': 'Mark 3', 'seconds': 3, 'easeIn': 0, 'easeOut': 0},
    ];
    final (editor, controller) = await pairedCamera(tester, {'positions': positions});
    await openPanel(tester, 'Positions');
    expectTargets(tester);
    await tester.tap(find.text('Mark Position'));
    expect(find.descendant(of: position('Mark 1'), matching: find.text('Go')), findsOneWidget);

    final mark2 = position('Mark 2');
    Finder inMark2(Finder finder) => find.descendant(of: mark2, matching: finder);
    await scrollTo(tester, inMark2(find.text('Go')));
    await tester.tap(inMark2(find.text('Go')));
    await tester.tap(inMark2(find.text('Re-mark')));
    await tester.tap(inMark2(find.text('Remove')));
    expect(editor.controls, [
      {'action': 'markPosition'},
      {'action': 'goToPosition', 'index': 1},
      {'action': 'remarkPosition', 'index': 1},
      {'action': 'removePosition', 'index': 1},
    ]);
    expect(find.descendant(of: position('Mark 1'), matching: find.byType(Slider)), findsNothing,
        reason: 'a move starts from the first position');

    editor.sent.clear();
    final easeIn = inMark2(sliderOf('Ease in'));
    await scrollTo(tester, easeIn);
    await tester.drag(easeIn, const Offset(400, 0));
    await tester.pumpAndSettle();
    expect(editor.controls, [
      {'action': 'moveTiming', 'index': 1, 'seconds': 6, 'easeIn': 50, 'easeOut': 50},
    ], reason: 'all three at once, when the drag ends, and the ease in no more than the ease out leaves');
    final moveTime = inMark2(sliderOf('Move time'));
    await scrollTo(tester, moveTime, up: true);
    await tester.drag(moveTime, const Offset(-30, 0));
    await tester.pumpAndSettle();
    final timing = editor.controls.last!;
    expect([timing['index'], timing['easeIn'], timing['easeOut']], [1, 25, 50]);
    final seconds = timing['seconds']! as num;
    expect(seconds, isNot(6));
    expect(seconds * 10, closeTo((seconds * 10).round(), 1e-9), reason: 'in tenths of a second, as the panel has it');
    expect(editor.controls, hasLength(2));

    await scrollTo(tester, find.text('Bake Move'));
    await tester.tap(find.text('Bake Move'));
    expect(editor.controls.last, {'action': 'bakeMove'});
    editor.say(MessageType.state, {'positions': positions.sublist(0, 1)});
    await tester.pumpAndSettle();
    expect(tester.widget<ButtonStyleButton>(find.widgetWithText(FilledButton, 'Bake Move')).enabled, isFalse, reason: 'a move needs two positions');
    await finish(tester, editor, controller);
  });
}
