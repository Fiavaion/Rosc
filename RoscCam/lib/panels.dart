// Copyright 2026 Fiavaion
// SPDX-License-Identifier: Apache-2.0

/// The departments' panels, each in the place of the control rail while it is open.
library;

import 'package:material_ui/material_ui.dart';

import 'link.dart';
import 'screens.dart';

enum Department {
  camera('Camera', Icons.videocam_outlined),
  lens('Lens', Icons.camera_outlined);

  const Department(this.label, this.icon);
  final String label;
  final IconData icon;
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
          format: (mm) => '${mm.round()} mm',
          onEnd: (mm) => link.control('zoom', {'mm': mm.round()}),
        ),
    ];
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
  double? _dragging;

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
            onChanged: canMove ? (dragged) => setState(() => _dragging = dragged) : null,
            onChangeEnd: (dragged) {
              setState(() => _dragging = null);
              widget.onEnd(dragged);
            },
          ),
        ),
      ],
    );
  }
}
