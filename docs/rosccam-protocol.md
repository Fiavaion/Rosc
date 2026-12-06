# RoscCam protocol, version 2

How the RoscCam app and the Rosc editor plugin talk to each other (ADR-014). Both ends follow this
file; a change to it raises the version.

Version 2 adds the Catalogue message, more of the camera in the State message, and the controls for
the camera, the lens, the support, the motion and the positions. Nothing of version 1 is taken away.

## Finding the editor
While its RoscCam server runs, the editor sends a UDP broadcast to port **47820** once a second.
The body is UTF-8 JSON:

```json
{ "rosccam": 2, "name": "EDIT-PC", "port": 47821 }
```

`rosccam` is the protocol version, `name` the computer's name, `port` the TCP port to connect to.
The app lists what it hears, and can also be given an address by hand.

## Messages
One TCP connection, to port **47821**, carries everything. Each message is:

| Bytes | What |
|---|---|
| 4 | Length of what follows (type and body), unsigned, little-endian |
| 1 | Type |
| Length − 1 | Body |

A message longer than 8 MB closes the connection. All JSON is UTF-8. Numbers in binary bodies
are little-endian.

| Type | Name | From | Body |
|---|---|---|---|
| 0x01 | Hello | app | JSON `{ "protocol": 2, "device": "Pixel 8", "app": "0.1.0" }` |
| 0x02 | Welcome | editor | JSON `{ "protocol": 2, "editor": "Rosc 0.1.0" }`. The editor shows a pairing code |
| 0x03 | Pair | app | JSON `{ "code": "4821" }`, the code the user read in the editor |
| 0x04 | Paired | editor | JSON `{ "paired": true }`, or `{ "paired": false, "reason": "..." }` |
| 0x10 | Picture | editor | A JPEG of the camera's view. Only to a paired app |
| 0x20 | Motion | app | Binary, 40 bytes, below. Ignored until paired |
| 0x30 | Control | app | JSON `{ "action": "...", ... }`, below. Ignored until paired |
| 0x31 | State | editor | JSON, below. Only to a paired app |
| 0x32 | Result | editor | JSON `{ "action": "...", "ok": true, "message": "..." }`, the answer to a control |
| 0x33 | Catalogue | editor | JSON, below. Only to a paired app |

A Hello with a protocol version the editor does not speak is answered with a Welcome of its own
version, and the connection is closed; the app says which side to update.

### Connections and pairing
- The editor takes one device at a time. While a device is paired, a second one that connects is
  sent a Paired message with `"paired": false` and the reason, and the connection is closed. A
  device that has connected but not paired gives way to the next one that connects.
- The pairing code is new for each connection. After three wrong codes the editor closes the
  connection; connecting again gives a new code.
- A paired app sends its motion 60 times a second. The editor closes a paired connection it has
  heard nothing from for 5 seconds, and one waiting to be paired after 2 minutes.
- Unpairing closes the connection.

### Motion (0x20)
| Offset | Type | What |
|---|---|---|
| 0 | f64 | The device's clock, in seconds |
| 8 | f32 × 4 | The device's rotation as a quaternion w, x, y, z |
| 24 | f32 × 3 | The device's position in metres, x, y, z |
| 36 | u32 | Flags: bit 0, the position is tracked |

The rotation and position are in the device's world frame: right-handed, z up, the way Android's
rotation vector and iOS Core Motion (`xArbitraryZVertical`) give them. The device frame is the
screen's: x to the right of the screen held upright, y to its top, z out of the screen. The app is
held in landscape with the top of the device to the left, and the camera looks out of its back.
The editor turns this into a camera rotation; only changes from the way the device was held when
Operate began are used, so the world frame's heading does not matter.

### Picture (0x10)
The camera's view as the camera sees it, without the monitor tools, at 24 frames a second. It has
the shape of the camera's view: 960 pixels across and taller for a sensor squarer than 16:9 (a 3:2
sensor gives 960 x 640), 540 pixels high and wider for one wider than that. A frame is sent only
when the one before it has gone, so a slow network gets fewer frames, never older ones.

### Position
Where AR tracks it (ARCore, ARKit), the app turns the AR position into the rotation's world frame
before it sends it: AR's world is y up with a heading of its own, so the app measures the turn
between the two from the device's two rotations on every frame. Without AR tracking, bit 0 of
the flags is clear and the position is not used.

### Catalogue (0x33)
What the app can choose from. Sent once when the device is paired, before the first State, and
again whenever any of it changes (a camera is added to the level, the camera's lens kit changes).

```json
{
  "cameras": ["A Cam", "B Cam"],
  "bodies": [{ "id": "arri-alexa-35", "name": "ARRI ALEXA 35" }],
  "kits": [{ "id": "arri-signature-primes", "name": "ARRI Signature Primes" }],
  "lenses": ["18 mm T1.8", "25 mm T1.8", "35 mm T1.8"],
  "supports": [{ "id": "", "name": "No support" }, { "id": "tripod-fluid-head", "name": "Tripod with fluid head" }],
  "smoothings": ["Off", "Light", "Medium", "Heavy"],
  "styles": ["Locked off", "Fluid head", "Remote head", "Steadicam", "Handheld", "Drone"]
}
```

- `cameras`: the cine cameras of the level, by the names the panel's camera picker shows, in its order.
- `bodies`, `kits`: the camera bodies and lens kits of the editor's database.
- `lenses`: the lenses of the kit that is on the camera now; empty when the camera has no kit.
- `supports`: what the camera can be put on, in the Grip tab's order. The first, with the empty id,
  takes the camera off its support.
- `smoothings`, `styles`: the take's smoothing levels and the operator styles, in the panel's order.

The ids are the editor's own and mean nothing to the app; it sends back the one chosen. Names are
in the user's language, ready to show.

### Controls (0x30)
Each control does what the same control in the panel does, as one step in the editor's undo
history, and is answered with a Result. For a value set by dragging (a slider), the app sends the
control once, when the drag ends. A control with a field missing or out of range is answered with
`"ok": false` and changes nothing.

The take:

| `action` | Other fields | Does what the panel's control does |
|---|---|---|
| `operate` | | Operate on (the device drives the support) |
| `release` | | Operate off |
| `zero` | | Zero |
| `record` | | Record |
| `stop` | | Stop recording |
| `bake` | | Bake Take |
| `discard` | | Discard Take |
| `rack` | `mark`: index | Rack the focus to that focus mark |

The camera, the lens and the support:

| `action` | Other fields | Does what the panel's control does |
|---|---|---|
| `camera` | `index` into `cameras` | Makes that camera RoscCam's camera, and the panel's. Operate is turned off first, as a step of its own |
| `body` | `id` | Changes the camera body |
| `kit` | `id` | Changes the lens kit |
| `lens` | `step`: 1 or −1, or `index` into `lenses` | The next or previous lens of the kit, or that lens |
| `zoom` | `mm`: from the State's `zoom.widest` to its `zoom.longest` | Sets the focal length of a zoom lens |
| `support` | `id` | Puts the camera on that support; the empty id takes it off. Operate is turned off first, as a step of its own |

The motion:

| `action` | Other fields | Does what the panel's control does |
|---|---|---|
| `damping` | `percent`: 0 to 100 | Damping, below |
| `scale` | `factor`: 0.1 to 10 | Scale, below |
| `smoothing` | `level`: index into `smoothings` | The take's Smoothing |
| `stabilise` | `percent`: 0 to 100 | The take's Stabilise |
| `lock` | `axis`: `pan`, `tilt`, `roll` or `position`; `on` | One of the take's locks |
| `style` | `index` into `styles` | The operator's Style |
| `intensity` | `percent`: 0 to 200 | The operator's Intensity |
| `take` | `number`: 1 to 999, whole | The operator's Take |

Damping acts while the device drives the support, not on the take afterwards: the support follows the device more softly, a little behind it. At 0 it follows at
once, as in version 1. A take records what the support did, so it records the damped motion.

Scale acts while the device drives the support too. It multiplies the device's movement, not its
turn: at 3, carrying the device 1 m moves a free-moving support 3 m. At 1 the support moves as far
as the device, as in version 1. Changing it while operating does not move the support; the new
scale is used for the movement from then on.

The positions (the Grip tab's Marks):

| `action` | Other fields | Does what the panel's control does |
|---|---|---|
| `markPosition` | | Mark Position: stores where the support is now, which while operating is where the device holds it |
| `remarkPosition` | `index` | Re-mark: moves that mark to where the support is now |
| `removePosition` | `index` | Removes that mark |
| `goToPosition` | `index` | Puts the support on that mark. While operating, the device is zeroed there, so it carries on from the mark |
| `moveTiming` | `index`: 1 or more; `seconds`: 0.1 to 600; `easeIn` and `easeOut` in percent, 100 together at most | How the support arrives at that mark from the one before: Move time, Ease in, Ease out |
| `bakeMove` | | Bake to Sequencer: the move through the marks |

### State (0x31)
Sent when it changes, and at least twice a second.

```json
{
  "camera": "A Cam", "support": "Steadicam",
  "operating": true, "live": true, "recording": false, "takeSeconds": 0, "hasTake": false,
  "lens": "35 mm", "tStop": "T2.8", "focus": "2.4 m", "aspect": 2.39,
  "marks": ["Anna", "Door"], "warnings": ["Pan peaks at 389.8°/s; this steadicam manages 120°/s."],
  "cameraIndex": 0, "bodyId": "arri-alexa-35", "kitId": "arri-signature-primes", "lensIndex": 2,
  "zoom": { "widest": 24, "longest": 70, "now": 35 },
  "supportId": "steadicam",
  "damping": 0, "scale": 1, "smoothing": 2, "stabilise": 25,
  "locks": { "pan": false, "tilt": false, "roll": false, "position": false },
  "style": 3, "intensity": 100, "take": 1,
  "positions": [
    { "label": "Mark 1", "seconds": 4, "easeIn": 25, "easeOut": 25 },
    { "label": "Mark 2", "seconds": 6, "easeIn": 25, "easeOut": 50 }
  ]
}
```

- `aspect` is the delivery aspect the app draws frame lines for.
- `cameraIndex`, `lensIndex`, `smoothing` and `style` are indices into the Catalogue's lists; `bodyId`,
  `kitId` and `supportId` are ids from it. `lensIndex` is −1 and the ids are empty when the camera
  has no camera package or no support.
- `zoom` is there only while the lens on the camera is a zoom; its numbers are focal lengths in mm.
- `damping`, `stabilise`, `intensity`, `easeIn` and `easeOut` are in percent.
- `scale` is a factor: 1 moves the support as far as the device moves.
- `positions` are the support's marks in order. The first mark's timing is not used: a move starts
  from it.

Text is in the user's units and language, ready to show.
