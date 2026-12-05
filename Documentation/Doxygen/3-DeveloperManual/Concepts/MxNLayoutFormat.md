MxN Layout File Format (v3.0) {#MxNLayoutFormatPage}
=============================

[TOC]

This page is the human-friendly walkthrough of the JSON layout file format used
by the MxN multi-widget editor. The on-disk preset files
(`Modules/QtWidgets/resource/mxnLayout_*.json`), the documents accepted by
`QmitkMxNMultiWidget::ApplyLayout`, and the documents emitted by
`QmitkMxNMultiWidget::SerializeLayout` all share this single format.

The closed, normative reference is the JSON Schema
`Modules/QtWidgets/resource/mxn-layout-v3.schema.json` (Draft 2020-12); v2.0
documents, which remain loadable, are described by
`Modules/QtWidgets/resource/mxn-layout-v2.schema.json`. When
something below is ambiguous or contradicts the schema, the schema wins. This
page focuses on intent, examples, and the everyday parts of the format; the
schema covers the closed list of accepted enum values, exact regex patterns,
and the `additionalProperties: false` closure rules.

Related runtime concepts are not duplicated here; see the @ref MxNConceptPage
"MxN Multi-Widget concept page" for `QmitkMxNMultiWidget`,
`QmitkSynchronizedNodeSelectionWidget`, and `QmitkSynchronizedWidgetConnector`,
which together implement the runtime side of the synchronization the layout
document describes.

## What the format describes, and what it does not

A layout document captures:

- The **splitter tree** that arranges render windows on screen (rows, columns,
  nesting, splitter weights).
- Per-window **placement state** (window id, optional display name, view
  direction, links into synchronization groups).
- Per-group **persisted state**: the `select_all` UX-mode of the selection
  bundle, and an optional display name and color.

A layout document does **not** capture global rendering state (selected
position, current time step, camera) or the loaded data set. Those are owned
by other parts of the system. Loading a layout into a session that already has
data nodes simply applies the new geometry; the data stays.

## Top-level shape

```json
{
  "version": "3.0",
  "name": "Optional preset name",
  "groups": {
    "main": { "select_all": true }
  },
  "root": {
    "type": "split",
    "orientation": "horizontal",
    "children": [
      {
        "type": "window",
        "id": "mxn__widget0",
        "name": "Tumor axial",
        "view_direction": "axial",
        "links": { "selection": "main", "time": "global",
                   "slice": "global", "crosshair": "global" },
        "size": 1
      }
    ]
  }
}
```

- `version`: the exact string `"3.0"` or `"2.0"`. The C++ loader rejects any
  other value, and `SerializeLayout` always writes `"3.0"`. A v2.0 document
  uses only the selection dimension and loads as it always did, unless it
  names a group `global` (see "Versions and closure" below). Relabeled as
  `"3.0"`, it additionally needs `links.time` in every window. v1.x files are
  upgraded out-of-band (see "Migrating from v1.x" below).
- `name`: optional human-readable preset name. Pure metadata; ignored by the
  loader and not used for routing. (The window leaves carry an optional
  `name` of their own, used the same way; see "Window identity and display
  label" below.)
- `groups`: optional. When present, authoritative. See "Lazy vs. strict mode"
  below.
- `root`: required. The root of the splitter tree. Always a `split`, even for
  a single window (which is then a one-child split).

## Tree nodes: `split` and `window`

A node in the tree is one of two kinds, distinguished by `type`:

```json
{
  "type": "split",
  "orientation": "horizontal" | "vertical",
  "size": 1,              // omitted on the document root; optional elsewhere
  "children": [ <node>, ... ]
}
```

```json
{
  "type": "window",
  "id": "mxn__widget0",
  "name": "Tumor axial",  // optional display label; omit if absent
  "view_direction": "axial",
  "render_mode": "3d",    // optional (v3.0); "2d" when omitted
  "links": { "selection": "<groupName>", "time": "global" },
  "size": 1               // optional; defaults to 1 when omitted
}
```

A `split` divides its area among its children along one axis. `horizontal`
arranges children left-to-right; `vertical` arranges them top-to-bottom. (Same
semantics as Qt's `QSplitter::Horizontal` / `QSplitter::Vertical`.) Children
must be a non-empty array. The document root has no parent and therefore no
`size`.

A `window` is a leaf render-window. Every window must declare:

- `id`: the window's identity. A unique identifier within the document, in
  the canonical fully-qualified form `<editor_name>__<bare_id>`. The same
  string is used verbatim as the engine-side render-window name registered
  with the rendering manager, as the URL path segment in REST sub-resources,
  as the per-renderer DataNode property context key, and in persisted
  session state. The loader does not prepend or strip a prefix at any
  boundary. Schema-enforced shape:
  `^[A-Za-z][A-Za-z0-9.-]*__[A-Za-z0-9_.-]+$`. The editor-name segment
  contains no `_`, the namespace delimiter is the literal `__`, and the
  bare-id segment uses the existing URL-segment-safe alphabet.
- `view_direction`: the direction the window looks from. The closed enum is
  `"axial"`, `"sagittal"`, `"coronal"`, `"original"` and, from v3.0 on,
  `"free"` (lowercase). A 2D window shows that anatomical plane; for 3D
  windows see "3D windows" below. `"original"` slices the reference geometry
  as it is stacked (axial when the geometry carries no slicing of its own);
  it can only come from a document, the editor's direction picker offers the
  three standard planes. Unknown strings throw at load time; there is no
  silent fallback.
- `links`: per-dimension synchronization references. v2.0 has one dimension,
  `selection`; v3.0 adds the navigation and appearance dimensions and
  `time` (see "Navigation and appearance links" below). Every window must
  declare `links.selection` and, in v3.0, `links.time` explicitly -- there are
  no implicit singletons. Every other key is optional; a window without one is
  unsynchronized on it.

A window may additionally declare:

- `name`: optional human-readable display label. Free-form (no pattern
  constraint, not required to be unique within the document). Pure metadata;
  the loader does not use it for routing, addressing, persisted-state
  keying, or REST URL construction (those all use `id`). Omit the field
  entirely if the cell has no display name: empty strings are rejected.
- `render_mode` (v3.0): `"2d"` (the default) or `"3d"`. Writers emit it only
  for 3D windows, so a layout without 3D windows is written exactly as
  before.

### `size` is a ratio, not pixels

`size` on a child is a splitter weight. Only the **ratio between siblings**
matters; Qt redistributes weights proportionally on resize. Absolute values
are NOT pixel measurements -- prefer small numbers (e.g. `1`, `2`, `3`) over
screenshot-derived pixel counts. `[size: 1, size: 1, size: 1]` and
`[size: 100, size: 100, size: 100]` produce the exact same layout.

`size` is **optional**. When omitted, the cell takes a default weight of `1`.
Mixed-defined siblings compute as ratios:

- `[size: 3, default, default]` -> `3:1:1` (first cell is 3/5 of the row)
- `[size: 2, size: 1]`          -> `2:1` (first cell is 2/3 of the row)
- `[default, default, default]` -> `1:1:1` (equal split)

`size` must be `>= 1` if present (the schema rejects `0` and the C++ loader
throws on `< 1`). The format has no first-class way to hide a cell while
keeping it in the tree; `size: 0` is not a valid stand-in.

## Sync groups: cells reference, properties live in `groups`

Cells share runtime state by linking to a group name:

```json
"links": { "selection": "main" }
```

Two cells with the same `links.selection` value are mutually linked: they
share the connector that mediates selection list, visibility, and stack
order. Group names are arbitrary URL-segment-safe strings (alphanumeric,
underscore, dot, hyphen). The same group name can be used across multiple
dimensions in v3 (e.g. `"selection": "main", "zoom": "main"`); group names
live in a single namespace and dimensions are orthogonal. The id `global` is
reserved in that namespace (see "The reserved group `global`" below).

One selection group is the *default group*: the one every fresh cell joins
and an unlinked selection reverts to. A selection group named `main`
becomes the default when the document declares one; otherwise the
alphabetically first selection group referenced by any cell takes that role.
A fresh cell also links `windowing` and `lut` to the default group, and a tie
on these dimensions that the cell drops (it leaves a group, or the group is
deleted) falls back there. In a document, a window without one of these keys
is independent on that dimension.

Per-group persisted state lives once at the top level:

```json
"groups": {
  "main": { "select_all": true },
  "row2": { "select_all": false }
}
```

The properties of a group entry:

- `select_all` (the selection bundle's UX mode: whether the group displays
  every data node or a curated subset). Optional, defaults to `true`. It
  applies to every window whose `links.selection` names the group, including
  windows that join it later. A curated group (`false`) selects no node when
  the layout is applied: the document cannot name the nodes it curates, so
  the user or the code that owns the layout adds them.
- `color` (v3.0): optional hue as `"#RRGGBB"`, shown verbatim by the sync
  furniture. Without it the editor assigns a default hue by group creation
  order. A malformed value, or one too close to the reserved group's colors
  (see below), is ignored with a warning, never rejected.
- `name` (v3.0): optional display name, shown instead of the group id on
  every surface. The id (the dict key) stays the URL-safe identity. The
  reserved group's display name "Global" is ignored with a warning (see
  below).

Groups referenced only by navigation dimensions may use an empty entry `{}`;
such a group exists while some window links it and goes with its last link.
A declared group is kept as a group of its own (shown by the layout editor
even while empty and written back by `SerializeLayout` with its
`select_all`) when no window references it or when its entry carries
`select_all`.

There is no per-cell `select_all`. The setting belongs to the group, not to
any one of its members.

## Navigation and appearance links

Beside `selection`, v3.0 knows the navigation and appearance dimensions
below, each linking a window into a group independently of the others, and
the `time` key:

| Key | What the group shares | Offset |
| --- | --- | --- |
| `slice` | the cut point: a world point; each member shows the slice of its own orientation through it | integer, in displayed slices |
| `zoom` | the visible height | number > 0, a multiplicative factor |
| `pan` | the camera position on the plane | `[x, y]`, in world mm along the window's own plane axes |
| `crosshair` | the cursor: a world point, which moves no slice | none |
| `orientation` | the view direction | none |
| `windowing` | level/window | none |
| `lut` | the colormap | none |
| `time` | the application's time; only the reserved group `global` | none |

A slice group of orthogonal windows is plain MPR: scrolling the axial member
moves the cut point along the axial normal, which the sagittal and coronal
members contain, so they stay. A click in a window sets the cursor of its
crosshair group and the cut point of its slice group, so that the window
shows the clicked point; no other group moves. A 2D window that links
`crosshair` therefore links `slice` to the same group, or a click in it moves
its partners' cursor without showing it in their slices; every in-tree
document follows this rule. A slice step drags the cursor
along when it lay in the slice of a member whose slice is not locked: by the
slice step when that slice moves along with the sender's, so the cursor
stays on it, and with the cut point when it lay only in slices across it.

Every key accepts the bare group name. `slice`, `zoom` and `pan` also
accept an object form carrying an offset:

```json
"links": {
  "selection": "main",
  "time": "global",
  "slice": { "target": "global", "offset": -1 },
  "crosshair": "global",
  "zoom": "nav",
  "orientation": "nav"
}
```

The editor presents the nine synchronization axes - these keys and
`selection` - in three families, in this order on the barcodes, the group
cards, the advanced matrix and the sync peek plates: View (`orientation`,
`pan`, `zoom`), Position (`slice`, `time`, `crosshair`) and Content
(`selection`, `windowing`, `lut`). The order is presentation only; the
document addresses links by key, in any order.

Every window follows the application's time, which the reserved group
`global` stands for, so `time` takes `"global"` or `{"target": "global"}` and
no modifier. It is required in every window of a `"3.0"` document while
`global` is the only time group, and `SerializeLayout` always writes it. Once
time groups ship, `time` becomes optional under the rule every other key
follows - a window without the key is independent on it - so no document
written now changes its meaning.

Every member's offset, the first member's included, is relative to the
group's value, so only the differences between the offsets carry
meaning: offsets of `-1`, `0` and `+1` and offsets of `0`, `+1` and `+2`
describe the same layout. The group's *seed* is its first member in document
order. When the layout is applied, a named group's seed stays where it is
and gives the group its value (the value it would show without its own
offset), while the slice group `global` keeps the application's position;
every member shows the value combined with its own offset. From then on a gesture in any
member changes the group's value, which every member shows. A member that
cannot show the value at the end of its slice range or camera bounds shows
the nearest it can; the group's value stays, and the member returns to its
offset once the value is back within its reach.

A slice offset counts displayed slices: the index the navigator shows, which
follows the slice axis of the window's reference (slice navigation input)
geometry and can run opposite to the slice stepper. Offsets of `-1`, `0` and `+1` on three members
therefore show the previous, the same and the next slice, whatever the
view's stepping direction.

A pan offset and every shared pan move are applied in the axes of each
window's own plane. They therefore point the same way in the patient only
across windows that show the same plane; across planes the in-plane vector is
applied as is.

Both make a rule for authoring: 2D windows that share a `pan` group, or that
show one plane at different offsets of one `slice` group (a stack of
neighbouring slices, `global` included), share an `orientation` group too.
They assume one plane, which stays one only while they turn together; turning
one of them alone would break the stack or send the shared pan in another
direction. The "Lightbox 3x3" preset is the example: nine axial windows at
slice offsets `-4` to `+4` of `global` that share pan, zoom and orientation.
Every shipped preset and dynamic layout follows the rule.

`orientation` aligns a joining window to its group's view direction; a 3D
member turns its camera to that direction, and in a `"free"` group (see "3D
windows") takes the group's camera direction.
`windowing` and `lut` relay changes to every member but do not converge a
joining window, which keeps its own value until the group's next change.

## The reserved group `global`

`global` names the group whose members follow the application's value
instead of a value of their own - on `time`, the application's time point; on
`slice` and `crosshair`, the application's global position: a cut point and a
cursor shared with the StdMultiWidget, the windows of every other editor, the
Image Navigator and REST's `/rendering/selected-position`. The views that read
the selected position (Pixel Value and others) follow it too.

- It always exists and takes no entry in `groups`; a `groups` key `global` is
  rejected.
- A link may target it only under a key that accepts it: `time`, `slice`
  (with an `offset` too) and `crosshair`. Every other key that targets
  `global` is rejected. The keys that accept it may grow without a format
  change.
- A window joining `global` never moves the global position: it shows it, on
  its edge slice if its stack does not reach it.
- It shares a world point, not a grid. A named `slice` or `orientation`
  group ties its members to one reference geometry: a member showing data of
  another geometry is re-initialized onto it. `global` ties no geometry; each
  member shows the global position on its own geometry. Windows of unaligned
  data therefore keep their own geometry in `global`, and share one in a
  named slice group.
- Every window starts in `global` on `slice` and `crosshair`; a window
  without the key in a document is independent on it.
- It is never a user group: the id is reserved in every spelling (`Global`,
  `GLOBAL`, ...), in `"2.0"` documents as well. As a link target it is
  written `global`, the only spelling the v3.0 schema accepts there; the
  loader also reads any other spelling as `global`, and a save writes it
  canonically.
- Its display name is "Global". Its color is the gray `#c7c7c7` (the Dark
  style's icon color) on the barcodes, plates and arrange-mode frames, which
  are dark in every style, and the current style's icon color on the
  surfaces that follow the style, such as the layout editor.
- No user group can take either: a group `name` "Global" (in any case,
  ignoring surrounding blanks) or a `color` at a CIE76 distance below 15 to
  `#c7c7c7` or to `#424242` (the Light style's icon color) is ignored with
  a warning when a layout is loaded, like a malformed one. The band is the
  same in every style, so a layout loads the same in each. The v3.0 schema
  refuses such a `name`.

## 3D windows

A window with `render_mode: "3d"` shows the 3D representations of its data:
segmentations, surfaces and volume renderings. Plain images are not shown as
slice planes in 3D.

Its `view_direction` keeps the meaning it has for a 2D window: the 3D camera
looks along the normal of exactly the plane a 2D window with the same
direction and the same reference geometry shows, from the same side and with
the same view-up. A 2D and a 3D window with the same direction therefore
look at the data the same way, also for data acquired at an oblique angle,
and an orientation group may mix 2D and 3D windows.

`"free"` means a 3D camera the user rotated away from the standard
directions. The rotation itself is not persisted (no camera is), so a loaded
`"free"` window starts from the anterior view. A 2D window cannot be
`"free"`; switching a `"free"` window to 2D gives it the standard plane its
camera looks at most directly and takes it out of its orientation group.

A 3D window synchronizes only what has a meaning for it:

| Dimension | 2D window | 3D window |
| --- | --- | --- |
| `selection` | yes | yes |
| `time` | yes | yes |
| `orientation` | yes | yes, including `"free"` |
| `pan` | yes | yes, relative |
| `zoom` | yes | yes |
| `crosshair` | yes | not applicable |
| `slice` | yes | not applicable |
| `windowing`, `lut` | yes | not applicable |

A 3D camera decomposes into the point it looks at (`pan`), the visible
extent there (`zoom`) and its direction with view-up (`orientation`):

- `pan` is relative for 3D windows: a pan gesture moves every member by the
  same world vector (a 2D member by its part in the window's plane), but a
  3D window never takes or defines a pan group's value, so joining a pan
  group moves no 3D camera. An absolute value would pull the 3D view onto a
  2D slice plane.
- `zoom` compares the visible half-height at the camera's focal point (a
  2D window's view height): a 3D window shows its zoom group's value and
  carries zoom offsets like a 2D window.
- `orientation` with a standard direction locks the rotation of the 3D
  members. All members of an orientation group whose direction is `"free"`
  are 3D windows; rotating one turns the others alike.

A link on a dimension that is not applicable is kept, written back and shown
as not applicable, but it has no effect: the window neither follows the
group, nor drives it, nor gives it its value. Switching the window back to 2D
makes the link take effect again, and the window shows its groups' values
like a window that just joined them; alone in its slice group, it shows the
slice through its cursor.

The loader rejects what a layout cannot honour:

- `"free"` on a window that is not `"3d"`;
- a `"free"` window sharing an orientation group with a 2D window (a 2D
  window cannot follow a freely rotated camera);
- a `"free"` window sharing an orientation group with a window that has a
  standard direction (the members of an orientation group share one
  direction).

A `"pan"` offset on a 3D window is kept and written back; the loader logs
that it has no effect while the window renders 3D.

## Lazy vs. strict mode

The top-level `groups` dict is optional:

- **Strict (recommended for tool output and REST GET responses).** `groups`
  is present. Every label appearing in any cell's `links` must be a key in
  `groups`, except the reserved group `global`, which never is; missing
  labels throw at load time. This catches typos and tool drift early.
- **Lazy (for hand-authoring).** `groups` is omitted. Every referenced label
  becomes an implicit group with property defaults (`select_all: true`).
  Cells still declare `links.selection` explicitly.

Per-cell `links` is **always** required: laziness applies only to the
group-properties block at the top, never to per-cell linking.

`QmitkMxNMultiWidget::SerializeLayout` always emits strict mode (a full
`groups` dict: every registered group with its `select_all`, a group that only
navigation links name as `{}`), so a serialize → apply round trip
is stable and reviewer-friendly.

## A worked two-row example

```json
{
  "version": "3.0",
  "name": "Two rows; row 2 is its own selection group",
  "groups": {
    "main": { "select_all": true  },
    "row2": { "select_all": false }
  },
  "root": {
    "type": "split",
    "orientation": "vertical",
    "children": [
      {
        "type": "split",
        "orientation": "horizontal",
        "size": 1,
        "children": [
          { "type": "window", "id": "mxn__widget0", "name": "Row 1 - Axial",    "view_direction": "axial",    "links": { "selection": "main", "time": "global" }, "size": 1 },
          { "type": "window", "id": "mxn__widget1", "view_direction": "sagittal", "links": { "selection": "main", "time": "global" }, "size": 1 },
          { "type": "window", "id": "mxn__widget2", "view_direction": "coronal",  "links": { "selection": "main", "time": "global" }, "size": 1 }
        ]
      },
      {
        "type": "split",
        "orientation": "horizontal",
        "size": 1,
        "children": [
          { "type": "window", "id": "mxn__widget3", "view_direction": "axial",    "links": { "selection": "row2", "time": "global" }, "size": 1 },
          { "type": "window", "id": "mxn__widget4", "view_direction": "sagittal", "links": { "selection": "row2", "time": "global" }, "size": 1 },
          { "type": "window", "id": "mxn__widget5", "view_direction": "coronal",  "links": { "selection": "row2", "time": "global" }, "size": 1 }
        ]
      }
    ]
  }
}
```

The result is a 2x3 grid with equal weights everywhere. Row 1
(`mxn__widget0..mxn__widget2`) shares the selection bundle named `main`;
row 2 (`mxn__widget3..mxn__widget5`) shares its own bundle named `row2`.
Changing the selection in any row-1 cell propagates only to the other two
row-1 cells; row 2 is independent.

The example links only `selection` and `time`, so all six windows navigate on
their own: a scroll or a click moves no other window. Add
`"slice": "global", "crosshair": "global"` to a window's `links` to make it
follow the application's position, as a new window in the editor and every
2D window of the shipped presets does.

To make the top row twice as tall as the bottom row, change the outer
children's sizes to `2` and `1` (or omit one and leave the other at `2`,
since the omitted child defaults to `1`).

## Group seeding at load

When a layout is applied, each selection group's runtime synchronized state
for per-renderer node properties (per-node `visible` and `layer`) is seeded
from the cell that appears first in document order whose `links.selection`
names that group. After seeding, every other group member is normalised to
the seed cell's values for those keys. The navigation dimensions use the
same seed rule to decide which window's state gives a named group its
initial value; `global` takes no seed and keeps the application's position
(see "Navigation and appearance links" above).

- **Document order** = pre-order traversal of the splitter tree (splits'
  `children` arrays in array order).
- **Group-scoped persisted properties** stored in the top-level `groups`
  dict (e.g. `select_all`) are not seeded from cells: the value declared
  there wins outright.
- **Selection-list membership** is a runtime concept not encoded in the
  layout. A select-all group is seeded from the data storage's non-helper,
  non-hidden nodes; a curated group starts empty.

If a hand-author wants a specific cell to be the seed, they list that cell
first among the group's members in the layout document. In the worked
example above, `mxn__widget0` is the seed for `main` and `mxn__widget3` is
the seed for `row2`.

## Window identity and display label

Each window leaf carries a required identity (`id`) and an optional display
label (`name`). The two are deliberately separate fields so that renaming
the human-facing label never invalidates persisted references.

**`id` (identity).** The `id` is the **single canonical string** for a
window across every artifact in the system: the layout JSON, the REST URL,
the engine's render-window registration with the rendering manager, the
per-renderer DataNode property context key, and any persisted session-state
reference. The loader does not prepend or strip a prefix at any boundary;
what the document holds is what every other surface sees.

The qualified-id form is `<editor_name>__<bare_id>`:

- `<editor_name>` matches `^[A-Za-z][A-Za-z0-9.-]*$` (no `_`, so the
  first-`__` split is unambiguous).
- `__` is the literal namespace delimiter.
- `<bare_id>` matches `^[A-Za-z0-9_.-]+$` (URL-segment-safe; may itself
  contain further `__` substrings, since split is by *first* occurrence).

The combined regex is
`^[A-Za-z][A-Za-z0-9.-]*__[A-Za-z0-9_.-]+$`. Within a document, ids must
be unique.

The schema enforces structural shape only. The C++ loader additionally
enforces that `<editor_name>` matches the loading editor's `multiWidgetName`
(default `mxn`); a layout written for a different editor instance is
rejected up-front with a message naming the offending id. Editor-name
constructor inputs that contain `_` or otherwise violate the editor-name
regex are rejected at editor construction time, not at load time.

`SerializeLayout` writes each window's id verbatim. `SetLayout` and the grid
operations name new windows `<editor_name>__widget<i>`, but `<i>` carries no
positional meaning: after a row or column is added, the ids are no longer in
reading order. Tools that generate layouts may use `<editor_name>__widget<i>` with
`<i>` the leaf's pre-order index (0-based, contiguous) as a readable default.
Hand-authored presets may use any unique bare-id segment (e.g. `mxn__alpha`, `mxn__upper_left`) as long as
the qualified id is URL-segment-safe and unique within the document.
The presets shipped with MITK are written for the `mxn` widget and take the
target widget's name when applied from the Layout Editor; the loader itself
still never rewrites ids.

Renaming an id breaks every cached reference to it (persisted sessions,
REST clients holding URLs, scene-file context keys); treat it as
permanent.

**`name` (display label).** Optional, free-form, not required to be unique.
Holds whatever string a user-facing surface should show for the cell, such as
"Tumor axial", "Reference T1", "Comparison view 2". Pure metadata: the
loader does not use it for routing, addressing, persisted-state keying, or
REST URL construction. The schema rejects an empty `name`; tools should omit
the field entirely instead of emitting `""`. Tools that auto-generate
layouts (`SerializeLayout`, the migration script) leave `name` unset by
default; hand-authors and UIs that surface a "rename window" action populate
it.

The convention is symmetric across the document: the top-level optional
`name` is the display label of the *preset*, and a per-window optional
`name` is the display label of *that window*. Both are pure metadata; both
can be safely renamed at any time.

## Migrating from v1.x

Files written by older MITK releases use a different shape (top-level
`content` array, integer `synchGroup`, capitalised view directions, per-cell
`selectAll`). The current loader **does not** read v1.x documents directly;
attempting to load one surfaces an error message that points at a one-shot
conversion tool.

To upgrade a v1.x file:

```bash
python3 Modules/QtWidgets/resource/migrate-mxn-layout-v1-to-v2.py <file.json>
```

The script writes a v2.0 document to standard output (or to the path given
via `-o`) that the editor's "Load layout" action accepts unchanged. It is a
pure stdlib Python 3 script with no required external dependencies; if
`jsonschema` is importable in the running interpreter, the script also
validates its own output against the v2 schema before writing.

The migration is intentionally one-shot. There is no in-memory v1.x
translation in the C++ loader: the rationale is that custom MxN presets
are rare and an out-of-band script is cheaper to maintain than a permanent
in-process compatibility shim.

## Versions and closure

The schemas are closed: `additionalProperties: false` everywhere, including
inside `links`, link objects and `groups` entries. This is deliberate: a
loader that cannot honour a synchronization should not silently load the
file and drop part of the contract.

v2.0 to v3.0 is additive but for one required key: more dimension keys
inside `links`, the object form for offsets, the cosmetic `color` / `name`
group properties, and `render_mode` with the `"free"` view direction for 3D
windows - and `links.time`, which every v3.0 window must carry. The
selection link and `select_all` keep their v2 shape, so tooling that learned
the v2 shape keeps working. The loader reads both versions in one code path;
there is no mandatory migration. A v2-only loader refuses a `"3.0"` document
at its version check, correctly, since it cannot honour the extra
dimensions.

The C++ loader runs no JSON-schema validator. It enforces the closure of
windows and of `links` at runtime, and only for `"3.0"` documents: an unknown
window key, an unknown link key, an unknown modifier, or an offset on a
dimension that does not take one (or of the wrong type) throws. `"2.0"`
documents keep their historical leniency, so unknown window and link keys in
them are ignored (`time` among them). There are two exceptions. A `"2.0"`
document with `render_mode` or a `"free"` view direction is rejected,
because ignoring it would load a 3D window as 2D. And a `"2.0"` document that
names a group `global`, as a `links.selection` target or a `groups` key, is
rejected: `global` is meant to follow the application's value on selection
as well, and a file that loaded it as an ordinary group would then silently
change its meaning. Unknown keys at the top level, on a split and inside a
group entry are tolerated in both versions.

The format grows by version, for the same reason the schemas are closed:
an editor must not load a document and silently drop a part it cannot
honour. A new property of the document, a split, a window or a group, a
new link modifier or a new synchronization dimension is additive for the
documents that exist: an optional key whose absence means what a document
without it meant before. Still, every such extension comes with a new
version (for example "3.1"), which older editors refuse at their version
check. The 3.0 loader refuses an unknown key in a window, in `links` or in
a link object, but ignores one at the top level, on a split or in a group
entry; there, only the version check keeps an older editor from loading
the document without the new key. The new reader keeps reading the earlier
3.x versions, as the 3.0 loader reads 2.0. Once such a version exists,
writers are to write the lowest 3.x version that can express the document,
so that a layout using none of the new features stays readable by older
editors. Version 2.0 is read, and written only by the v1.x migration
script (see "Migrating from v1.x" above): its output loads in editors from
before 3.0 as well, and the editor saves it as "3.0". Every other writer
writes "3.0" today.

## Where to look in the source

- Normative schema: `Modules/QtWidgets/resource/mxn-layout-v3.schema.json`
  (v2.0 documents: `Modules/QtWidgets/resource/mxn-layout-v2.schema.json`)
- In-tree presets: `Modules/QtWidgets/resource/mxnLayout_*.json`
- Migration script: `Modules/QtWidgets/resource/migrate-mxn-layout-v1-to-v2.py`
- Loader / serializer: `QmitkMxNMultiWidget::ApplyLayout` and
  `QmitkMxNMultiWidget::SerializeLayout`
- Runtime synchronization: see @ref MxNConceptPage
