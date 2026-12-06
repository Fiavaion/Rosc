// Copyright 2026 Fiavaion
// SPDX-License-Identifier: Apache-2.0

/// The departments' panels, each in the place of the control rail while it is open.
library;

import 'dart:async';
import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';

import 'link.dart';
import 'protocol.dart';
import 'screens.dart';

enum Department {
  camera('Camera', Icons.videocam_outlined),
  lens('Lens', Icons.camera_outlined),
  motion('Motion', Icons.tune),
  positions('Positions', Icons.place_outlined),
  warnings('Warnings', Icons.warning_amber, onRail: false);

  const Department(this.label, this.icon, {this.onRail = true});
  final String label;
  final IconData icon;

  /// Whether the control rail has a button for it; the warnings open from the picture.
  final bool onRail;
}

/// A department's controls, with a title and the way back to the control rail. It scrolls inside
/// itself.
class DepartmentPanel extends StatelessWidget {
  const DepartmentPanel({super.key, required this.department, required this.link, required this.onBack});
  final Department department;
  final EditorLink link;
  final VoidCallback onBack;

  @override
  Widget build(BuildContext context) {
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Padding(
          padding: const EdgeInsets.fromLTRB(4, 4, 12, 0),
          child: Row(
            children: [
              IconButton(onPressed: onBack, icon: const Icon(Icons.arrow_back), tooltip: 'Back'),
              Expanded(child: Text(department.label, style: Theme.of(context).textTheme.titleMedium)),
            ],
          ),
        ),
        Expanded(
          child: ListView(
            padding: const EdgeInsets.fromLTRB(12, 0, 12, 10),
            children: switch (department) {
              Department.camera => _camera(),
              Department.lens => _lens(),
              Department.motion => _motion(context),
              Department.positions => _positions(context),
              Department.warnings => _warnings(),
            },
          ),
        ),
      ],
    );
  }

  List<Widget> _camera() {
    final state = link.state;
    final catalogue = link.catalogue;
    return [
      const _Heading('Camera'),
      if (catalogue.cameras.isEmpty) const _None('No cine camera in the level.'),
      for (var index = 0; index < catalogue.cameras.length; index++)
        _ChoiceTile(catalogue.cameras[index], index == state.cameraIndex, () => link.control('camera', {'index': index})),
      const _Heading('Body'),
      for (final body in catalogue.bodies) _ChoiceTile(body.name, body.id == state.bodyId, () => link.control('body', {'id': body.id})),
      const _Heading('Camera on'),
      for (final support in catalogue.supports)
        _ChoiceTile(support.name, support.id == state.supportId, () => link.control('support', {'id': support.id})),
    ];
  }

  List<Widget> _lens() {
    final state = link.state;
    final catalogue = link.catalogue;
    final zoom = state.zoom;
    return [
      const _Heading('Lens kit'),
      for (final kit in catalogue.kits) _ChoiceTile(kit.name, kit.id == state.kitId, () => link.control('kit', {'id': kit.id})),
      const _Heading('Lens'),
      if (catalogue.lenses.isEmpty) const _None('The camera has no lens kit.'),
      for (var index = 0; index < catalogue.lenses.length; index++)
        _ChoiceTile(catalogue.lenses[index], index == state.lensIndex, () => link.control('lens', {'index': index})),
      if (zoom != null)
        ValueSlider(
          label: 'Zoom',
          value: zoom.now,
          min: zoom.widest,
          max: zoom.longest,
          step: 0.5,
          format: (mm) => '${_tenth(mm)} mm',
          // Kept inside the lens's range, whose ends need not be round numbers.
          onEnd: (mm) => link.control('zoom', {'mm': _tenth(mm).clamp(zoom.widest, zoom.longest)}),
        ),
    ];
  }

  List<Widget> _positions(BuildContext context) {
    final positions = link.state.positions;
    return [
      const SizedBox(height: 4),
      FilledButton.tonal(style: _targetStyle, onPressed: () => link.control('markPosition'), child: const Text('Mark Position')),
      if (positions.isEmpty) const _None('No position marked yet.'),
      for (var index = 0; index < positions.length; index++) _PositionControls(link: link, index: index, position: positions[index]),
      const SizedBox(height: 12),
      FilledButton(style: _targetStyle, onPressed: positions.length >= 2 ? () => link.control('bakeMove') : null, child: const Text('Bake Move')),
    ];
  }

  List<Widget> _warnings() {
    final warnings = link.state.warnings;
    return [
      if (warnings.isEmpty) const _None('No warnings.'),
      for (final warning in warnings)
        Padding(
          padding: const EdgeInsets.symmetric(vertical: 6),
          child: Row(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              const Icon(Icons.warning_amber, color: Colors.amber, size: 20, semanticLabel: 'Warning'),
              const SizedBox(width: 8),
              Expanded(child: Text(warning)),
            ],
          ),
        ),
    ];
  }

  List<Widget> _motion(BuildContext context) {
    final state = link.state;
    final catalogue = link.catalogue;
    String percent(double value) => '${value.round()} %';
    // The scale's slider is in powers of ten, so 1× is in the middle; two figures give round factors.
    String factor(double power) => math.pow(10, power).toStringAsPrecision(2);
    return [
      Padding(
        padding: const EdgeInsets.only(top: 4),
        child: Text("Damping and Scale act while operating; the take's settings act when the take is baked.", style: Theme.of(context).textTheme.bodySmall),
      ),
      ValueSlider(
        label: 'Damping',
        value: state.damping,
        min: 0,
        max: 100,
        format: percent,
        onEnd: (value) => link.control('damping', {'percent': value.round()}),
      ),
      ValueSlider(
        label: 'Scale',
        value: math.log(state.scale.clamp(0.1, 10)) / math.ln10,
        min: -1,
        max: 1,
        step: 0.01,
        format: (power) => '${factor(power)}×',
        onEnd: (power) => link.control('scale', {'factor': double.parse(factor(power))}),
      ),
      _Pick('Smoothing', catalogue.smoothings, state.smoothing, (level) => link.control('smoothing', {'level': level})),
      ValueSlider(
        label: 'Stabilise',
        value: state.stabilise,
        min: 0,
        max: 100,
        format: percent,
        onEnd: (value) => link.control('stabilise', {'percent': value.round()}),
      ),
      const _Heading('Locks'),
      for (final (axis, label) in const [('pan', 'Pan'), ('tilt', 'Tilt'), ('roll', 'Roll'), ('position', 'Position')])
        SwitchListTile(
          contentPadding: const EdgeInsets.symmetric(horizontal: 4),
          title: Text(label),
          value: state.locks[axis] ?? false,
          onChanged: (on) => link.control('lock', {'axis': axis, 'on': on}),
        ),
      const _Heading('Operator'),
      _Pick('Style', catalogue.styles, state.style, (index) => link.control('style', {'index': index})),
      ValueSlider(
        label: 'Intensity',
        value: state.intensity,
        min: 0,
        max: 200,
        format: percent,
        onEnd: (value) => link.control('intensity', {'percent': value.round()}),
      ),
      Row(
        children: [
          Expanded(child: Padding(padding: const EdgeInsets.only(left: 4), child: Text('Take ${state.take}'))),
          IconButton(
            onPressed: state.take > 1 ? () => link.control('take', {'number': state.take - 1}) : null,
            icon: const Icon(Icons.remove),
            tooltip: 'Previous take',
          ),
          IconButton(onPressed: state.take < 999 ? () => link.control('take', {'number': state.take + 1}) : null, icon: const Icon(Icons.add), tooltip: 'Next take'),
        ],
      ),
      const SizedBox(height: 6),
      FilledButton.tonal(
        style: _targetStyle,
        onPressed: state.hasTake && !state.recording ? () => link.control('discard') : null,
        child: const Text('Discard Take'),
      ),
    ];
  }
}

final ButtonStyle _targetStyle = ButtonStyle(minimumSize: WidgetStateProperty.all(const Size(minTarget, minTarget)));

/// Narrower side padding, so three buttons share a row.
final ButtonStyle _compactStyle = _targetStyle.copyWith(padding: WidgetStateProperty.all(const EdgeInsets.symmetric(horizontal: 4)));

/// A marked position: go to it, mark it again or remove it, and, for all but the first, how the
/// support arrives at it from the one before.
class _PositionControls extends StatelessWidget {
  const _PositionControls({required this.link, required this.index, required this.position});
  final EditorLink link;
  final int index;
  final Position position;

  Widget _button(String label, String action) => Expanded(
        child: OutlinedButton(
          style: _compactStyle,
          onPressed: () => link.control(action, {'index': index}),
          child: FittedBox(fit: BoxFit.scaleDown, child: Text(label, maxLines: 1)),
        ),
      );

  /// The move's timing, all three together, with one of them changed.
  void _time({double? seconds, double? easeIn, double? easeOut}) => link.control('moveTiming', {
        'index': index,
        'seconds': seconds ?? position.seconds,
        'easeIn': easeIn ?? position.easeIn,
        'easeOut': easeOut ?? position.easeOut,
      });

  @override
  Widget build(BuildContext context) {
    String percent(double value) => '${value.round()} %';
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Padding(
          padding: const EdgeInsets.fromLTRB(4, 14, 4, 4),
          child: Text(position.label, style: Theme.of(context).textTheme.titleSmall),
        ),
        Row(
          children: [
            _button('Go', 'goToPosition'),
            const SizedBox(width: 4),
            _button('Re-mark', 'remarkPosition'),
            const SizedBox(width: 4),
            _button('Remove', 'removePosition'),
          ],
        ),
        // The first position's timing is not used: a move starts from it.
        if (index > 0) ...[
          ValueSlider(
            label: 'Move time',
            value: position.seconds,
            min: 0.1,
            max: position.seconds > 30 ? position.seconds : 30,
            step: 0.1,
            format: (seconds) => '${seconds.toStringAsFixed(1)} s',
            onEnd: (seconds) => _time(seconds: (seconds * 10).round() / 10),
          ),
          // The two eases share the move, so each can take only what the other leaves.
          ValueSlider(
            label: 'Ease in',
            value: position.easeIn,
            min: 0,
            max: 100 - position.easeOut,
            format: percent,
            onEnd: (value) => _time(easeIn: value.roundToDouble()),
          ),
          ValueSlider(
            label: 'Ease out',
            value: position.easeOut,
            min: 0,
            max: 100 - position.easeIn,
            format: percent,
            onEnd: (value) => _time(easeOut: value.roundToDouble()),
          ),
        ],
      ],
    );
  }
}

/// A focal length to a tenth of a millimetre, as a whole number where it is one.
num _tenth(double mm) {
  final tenths = (mm * 10).round();
  return tenths % 10 == 0 ? tenths ~/ 10 : tenths / 10;
}

/// One of a list chosen from a menu, by its index.
class _Pick extends StatelessWidget {
  const _Pick(this.label, this.names, this.index, this.onPick);
  final String label;
  final List<String> names;
  final int index;
  final void Function(int) onPick;

  @override
  Widget build(BuildContext context) {
    return Padding(
      padding: const EdgeInsets.only(left: 4),
      child: Row(
        children: [
          Text(label),
          const SizedBox(width: 12),
          Expanded(
            child: Semantics(
              label: label,
              child: DropdownButton<int>(
                isExpanded: true,
                value: index >= 0 && index < names.length ? index : null,
                items: [
                  for (var item = 0; item < names.length; item++)
                    DropdownMenuItem(value: item, child: Text(names[item], overflow: TextOverflow.ellipsis)),
                ],
                onChanged: (chosen) {
                  if (chosen != null && chosen != index) {
                    onPick(chosen);
                  }
                },
              ),
            ),
          ),
        ],
      ),
    );
  }
}

class _Heading extends StatelessWidget {
  const _Heading(this.text);
  final String text;

  @override
  Widget build(BuildContext context) {
    return Padding(
      padding: const EdgeInsets.only(top: 12, bottom: 2),
      child: Text(text, style: Theme.of(context).textTheme.titleSmall),
    );
  }
}

class _None extends StatelessWidget {
  const _None(this.text);
  final String text;

  @override
  Widget build(BuildContext context) => Padding(padding: const EdgeInsets.symmetric(vertical: 8), child: Text(text, style: Theme.of(context).textTheme.bodySmall));
}

/// One of a list to choose from, marked when it is the one chosen.
class _ChoiceTile extends StatelessWidget {
  const _ChoiceTile(this.label, this.chosen, this.onChoose);
  final String label;
  final bool chosen;
  final VoidCallback onChoose;

  @override
  Widget build(BuildContext context) {
    return ListTile(
      minTileHeight: minTarget,
      contentPadding: const EdgeInsets.symmetric(horizontal: 4),
      minLeadingWidth: 24,
      horizontalTitleGap: 8,
      selected: chosen,
      leading: Icon(chosen ? Icons.radio_button_checked : Icons.radio_button_unchecked),
      title: Text(label),
      onTap: chosen ? null : onChoose,
    );
  }
}

/// A value set by dragging. While the drag lasts it shows the value dragged to; the value is sent
/// once, when the drag ends, and afterwards it shows what the editor says.
class ValueSlider extends StatefulWidget {
  const ValueSlider({
    super.key,
    required this.label,
    required this.value,
    required this.min,
    required this.max,
    required this.format,
    required this.onEnd,
    this.step = 1,
  });

  final String label;
  final double value;
  final double min;
  final double max;
  final double step;
  final String Function(double) format;
  final void Function(double) onEnd;

  @override
  State<ValueSlider> createState() => _ValueSliderState();
}

class _ValueSliderState extends State<ValueSlider> {
  /// The value under the finger. It is kept after the drag ends until the editor's state has it,
  /// or for a second when the editor does not take it, so the slider does not jump back between.
  double? _dragging;
  Timer? _letGo;

  void _release() {
    _letGo?.cancel();
    _letGo = null;
    _dragging = null;
  }

  @override
  void didUpdateWidget(ValueSlider old) {
    super.didUpdateWidget(old);
    if (_letGo != null && widget.value != old.value) _release();
  }

  @override
  void dispose() {
    _letGo?.cancel();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final canMove = widget.max > widget.min;
    final max = canMove ? widget.max : widget.min;
    final value = (_dragging ?? widget.value).clamp(widget.min, max);
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Padding(
          padding: const EdgeInsets.fromLTRB(4, 8, 4, 0),
          child: Row(children: [Expanded(child: Text(widget.label)), Text(widget.format(value))]),
        ),
        Semantics(
          label: widget.label,
          child: Slider(
            value: value,
            min: widget.min,
            max: max,
            divisions: canMove ? ((max - widget.min) / widget.step).round() : null,
            semanticFormatterCallback: widget.format,
            onChanged: canMove
                ? (dragged) => setState(() {
                    _release();
                    _dragging = dragged;
                  })
                : null,
            onChangeEnd: (dragged) {
              setState(() => _letGo = Timer(const Duration(seconds: 1), () => setState(_release)));
              widget.onEnd(dragged);
            },
          ),
        ),
      ],
    );
  }
}
