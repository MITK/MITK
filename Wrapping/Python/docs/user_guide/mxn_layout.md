# MxN layout DSL

`mitk.mxn.layout` is a typed Python DSL for constructing, inspecting,
transforming, and round-tripping the **multi-widget layout documents**
that drive `QmitkMxNMultiWidget`, the workbench's configurable multi-window
view.

The DSL writes layout version 3.0 (`mxn-layout-v3.schema.json`, see the MxN
layout format page of the developer manual), the version
`QmitkMxNMultiWidget::SerializeLayout` and the presets that ship with MITK
write, and `QmitkMxNMultiWidget::ApplyLayout` loads every document it writes
whose window ids carry the editor's name as prefix (`mxn__` for the standard
MxN editor). It reads 3.0 and 2.0 documents, each held to its schema, and
upgrades a 2.0 document to 3.0 on the way in. The one exception comes from
the editor: a time, slice or crosshair link may name the reserved group
`global` in any spelling, such as `Global`, and is written as `global`. A
2.0 document that links
anything but `selection` is refused; the editor ignores such links, and the
DSL of MITK v2026.06 wrote them, so delete them from such a file before
loading it, together with the group entry that no other link names. The package is pure Python and has no Qt or MITK-runtime dependency, so
it is usable in scripts and notebooks without a built workbench.

## Mental model

A layout document is a tree:

- `Split` nodes (horizontal or vertical) subdivide the available area.
- `LayoutWindow` leaves are individual render windows, each with a
  `view_direction` (axial / sagittal / coronal / original, and `free` for
  3D windows), a `render_mode` (2D by default, or 3D), and an `id` that
  doubles as the routing identity used by REST URL paths and persisted
  state keys.

Cross-window synchronization is encoded through **groups** and **links**.
Each window links, per dimension (`LinkDimension`), to a named group.
Windows linked to the same group on a dimension are synchronized on that
dimension only. Every window links `selection` (which data it shows) and
`time`; the navigation dimensions (orientation, pan, zoom, slice,
crosshair) and the look (windowing, lut) are optional, and a window
without such a link navigates on its own on that dimension.

Group names follow `GROUP_NAME_PATTERN`. `GLOBAL_GROUP_NAME` (`global`) is
reserved in every spelling, so compare names to it ignoring letter case.
It names the group that follows the application's value: its time, and on
slice and crosshair the application's position, which the Standard
Display, the Image Navigator and the windows of other editors share. It is
the only target of `time`, which every window links to it; slice and
crosshair accept it besides group names; no group may be named like it.
See [Navigation links](#navigation-links).

Every public name (the vocabulary, the dataclasses, the builders, the
selector, the preset registry, and the file-I/O helpers) is re-exported
from `mitk.mxn.layout` itself, so a single import covers the typical
script.

## Build a layout

The fastest path is a built-in builder. Builders return a `Split` tree
that you wrap in an `MxNLayoutDocument`:

```python
from mitk.mxn.layout import MxNLayoutDocument, grid

doc = MxNLayoutDocument.create(
    root=grid(2, 3),
    name="2 x 3 grid",
)
print(doc.window_ids())
# ['mxn__widget0', 'mxn__widget1', ..., 'mxn__widget5']
```

Builders cover the common cases: `grid`, `three_up`,
`two_rows_each_direction`, `single_window`. They synthesise qualified
ids of the form `mxn__widget<i>`, matching the convention the engine
emits. Their windows link like a 2D window of the shipped presets: slice
and crosshair to `GLOBAL_GROUP_NAME`, so they follow the application's
position, and windowing and lut to their selection group;
`two_rows_each_direction(shared_look=True)` gives both rows the top row's
level/window and colormap. To let a window navigate on its own, `unlink`
its slice and crosshair together.

For named, registered layouts, use `preset`:

```python
from mitk.mxn.layout import list_presets, preset

print(list_presets())
# ['movie-frame', 'single', 'three-up', 'two-rows-each-direction']
doc = preset("three-up")
```

The presets `three-up`, `two-rows-each-direction` and `single` are the
builders' layouts; `movie-frame` is shown under
[Navigation links](#navigation-links).

## Custom layouts

For anything the builders do not cover, compose `Split` and
`LayoutWindow` manually. Both validate their input on construction, so
malformed values are rejected immediately:

```python
from mitk.mxn.layout import (
    LayoutWindow,
    MxNLayoutDocument,
    Split,
    ViewDirection,
)

custom = Split.vertical(
    Split.horizontal(
        LayoutWindow.create(id="mxn__alpha", view_direction=ViewDirection.AXIAL),
        LayoutWindow.create(id="mxn__beta", view_direction="sagittal"),
    ),
    LayoutWindow.create(id="mxn__gamma", view_direction="coronal"),
)
doc = MxNLayoutDocument.create(root=custom, name="Hand-stitched")
```

Window ids must match the qualified form `<editor_name>__<bare_id>` (for
example `mxn__alpha`); a bare id like `alpha` raises `ValueError`. If
you stitched a tree with ad-hoc ids and want canonical, contiguous
numbering, call `with_default_ids()`:

```python
renumbered = doc.with_default_ids()
print(renumbered.window_ids())
# ['mxn__widget0', 'mxn__widget1', 'mxn__widget2']
```

```{warning}
Renaming an id that has already been served via REST or saved to a
session breaks every cached reference (persisted state, REST URL
bookmarks, per-renderer DataNode property keys). Use `with_default_ids`
on freshly built or freshly loaded documents, before they leave the
process.
```

## File I/O

Documents serialize to version 3.0 JSON, the format the workbench writes
and loads. `to_json()` first checks the document against every rule for
which the editor's loader refuses a document, except one only the editor
can check: window ids carry its name as prefix (`mxn__` for the standard
MxN editor). If a check fails, it raises `ValueError` and nothing is
written. `save_preset` calls `to_json()` when given a document and writes a
mapping as given:

```python
from mitk.mxn.layout import load_preset, save_preset

save_preset("layout.json", doc)
restored = load_preset("layout.json")
assert restored == doc
```

For programmatic access to the JSON dict (for example to compose a
larger payload), call `to_json()` / `from_json()` directly:

```python
import json

payload = doc.to_json()
print(json.dumps(payload, indent=2))

doc_again = MxNLayoutDocument.from_json(payload)
```

## Inspecting and transforming layouts

`MxNWindowSelector` provides a pandas-style filter and bulk-transform
over a document's windows. Access it via `select_windows`:

```python
from mitk.mxn.layout import ViewDirection

# Read: collect every axial window.
axials = doc.select_windows.where(view_direction=ViewDirection.AXIAL).to_list()

# Update: rename every axial cell.
relabelled = doc.select_windows.where(view_direction="axial").with_display_name(
    lambda w: f"Axial ({w.id.split('__', 1)[1]})"
)

# Update: re-group every axial cell to a different selection group.
regrouped = doc.select_windows.where(view_direction="axial").link_to("row2")
```

The selector is immutable: every terminal returns a new document and
leaves the original untouched. On document sources, `link_to` keeps the
groups in step with the links, as the editor does: a group name new to the
document gets the entry `groups=None` would materialise (see below), a
group a selection link names gets `select_all` and keeps it when its last
selection link moves away, and the entry of a link-only group goes with its
last link.

Filters compose AND-style with `where(...)`. Convenience shortcuts
(`by_id`, `by_display_name`, `by_view`) cover the common single-keyword
filters.

## Groups and links

For documents with multiple synchronization groups, declare them up
front so their properties survive the round trip: `select_all`, and the
cosmetic `color` (a hex RGB string, `GROUP_COLOR_PATTERN`) and
`display_name` that the editor shows on its window plates and barcodes. A
`color` too close to the grays `#c7c7c7` or `#424242` of the reserved group
`global`, a CIE76 distance below 15, is refused, since the editor would
ignore it:

```python
from mitk.mxn.layout import Group, MxNLayoutDocument, two_rows_each_direction

doc = MxNLayoutDocument.create(
    root=two_rows_each_direction(),
    groups=[
        Group("main", select_all=True, display_name="Upper row"),
        Group("row2", select_all=False, color="#93C47D"),
    ],
    name="Two synchronized rows",
)
```

Passing `groups=None` (the default) auto-materialises one `Group` for
every group any window's links name: with `select_all=True` when a
selection link names it, and without `select_all` when only navigation
links do. An entry without `select_all` that only navigation links name is
a link-only group: it is not one of the editor's groups (no group card,
never the default group) and exists only while windows link it, so
`link_to` and `unlink` drop its entry with its last link; that includes a
declared entry no window linked yet, once only navigation links name it.
Every other entry stays a group of the editor: one a selection link names
or named, and one no window links. The explicit
form is only needed when you want other group properties, want to declare
a group up front even though no window links to it yet, or want a group
that only navigation links name to stay a group of its own: give it
`select_all=True`.

## Navigation links

Pass a navigation link as a keyword of `LayoutWindow.create`, or link
selected windows with `select_windows...link_to(group, dim=...)`. A
`Link` adds an offset on slice (an int, in displayed slices), zoom (a
factor > 0) and pan (two numbers, in-plane world mm); a window shows the
group's value combined with its own offset. A movie frame shows the
previous, the current and the next slice side by side:

```python
from mitk.mxn.layout import LayoutWindow, Link, MxNLayoutDocument, Split

def frame(index, offset):
    return LayoutWindow.create(
        f"mxn__widget{index}", "axial",
        slice=Link("nav", offset=offset),
        orientation="nav",
    )

doc = MxNLayoutDocument.create(root=Split.horizontal(frame(0, -1), frame(1, 0), frame(2, 1)))
```

The preset `movie-frame` is this layout. An offset of 0 (zoom 1.0, pan
`(0, 0)`) is no offset and is written as the bare group name.

To follow the application's position instead of a group of the layout,
link slice and crosshair to `GLOBAL_GROUP_NAME`; slice accepts an offset
there too. A window that should zoom twice as far in as its neighbours,
on the same slice as the rest of the application:

```python
from mitk.mxn.layout import GLOBAL_GROUP_NAME

detail = LayoutWindow.create(
    "mxn__detail", "axial",
    zoom=Link("nav", offset=2.0), pan="nav",
    slice=GLOBAL_GROUP_NAME, crosshair=GLOBAL_GROUP_NAME,
)
```

A click in a 2D window sets the cursor of its crosshair group and the cut
point of its slice group. A window that links `crosshair` therefore links
`slice` to the same group, or a click in it moves its partners' cursor
without showing it in their slices; relink or unlink its `slice` only
together with its `crosshair`.

To unlink windows on a dimension, call `unlink(dim=...)` on selected
windows, or `without_link(dim)` on a single window; selection and time
stay linked. An unlinked window keeps its own orientation, pan, zoom,
slice and crosshair, and shows the data node's own level/window and
colormap. On a document, `unlink` also drops the entry of a link-only
group that loses its last link; `without_link` knows no document.

A 3D window takes `render_mode=RenderMode.THREE_D`. Its `view_direction`
is the direction its camera looks from; `free` keeps the rotation the
user gives it and is allowed only in 3D. An orientation group shares one
direction, so a `free` window shares one only with other `free` windows:

```python
from mitk.mxn.layout import RenderMode, ViewDirection

volume = LayoutWindow.create("mxn__volume", ViewDirection.FREE, render_mode=RenderMode.THREE_D)
```

To turn an existing window into a 3D view, or back into a 2D one, call
`with_render_mode` on selected windows, or on a single window. The window
keeps its view direction unless you pass `view_direction` as well, which a
2D window that is to become `free`, and a `free` window that is to become
2D, need. Its links stay as they are: those on slice, crosshair, windowing
and lut have no effect in 3D and take effect again in 2D. `to_json()`
refuses an orientation group in which a `free` window meets one that is not
`free`, so change or unlink the orientation link along with the render mode
where that happens:

```python
changed = doc.select_windows.by_id("mxn__widget2").with_render_mode(
    RenderMode.THREE_D, view_direction=ViewDirection.FREE
)
```

Every window links `time` to `GLOBAL_GROUP_NAME`; `create` adds it, so
there is no keyword for it.

## Change a live hanging

The DSL does no network I/O, but the documents it reads and writes are the
bodies of the Workbench's REST endpoint
`/api/v1/rendering/editors/mxn/layout`. To change the hanging of a running
MxN editor, GET its layout, change the document with the DSL, and PUT it
back whole:

```python
import json
import urllib.request

from mitk.mxn.layout import MxNLayoutDocument

BASE = "http://localhost:8080/api/v1"
HEADERS = {"Content-Type": "application/json"}  # add "Authorization": "Bearer <token>" if the server requires it

def call(method, path, body=None):
    data = None if body is None else json.dumps(body).encode("utf-8")
    request = urllib.request.Request(BASE + path, data=data, headers=HEADERS, method=method)
    with urllib.request.urlopen(request) as response:
        return json.load(response)

live = MxNLayoutDocument.from_json(call("GET", "/rendering/editors/mxn/layout"))

# Let the axial windows zoom, pan and turn together; windows that share pan
# share the orientation too, or turning one alone would send the shared pan
# in another direction.
changed = live.select_windows.by_view("axial").link_to("axial_view", dim="zoom")
changed = changed.select_windows.by_view("axial").link_to("axial_view", dim="pan")
changed = changed.select_windows.by_view("axial").link_to("axial_view", dim="orientation")

# Let one window keep its own slice and cursor instead of following the
# application's position; unlink the two together.
changed = changed.select_windows.by_id("mxn__widget0").unlink(dim="slice")
changed = changed.select_windows.by_id("mxn__widget0").unlink(dim="crosshair")

applied = MxNLayoutDocument.from_json(call("PUT", "/rendering/editors/mxn/layout", changed.to_json()))
```

- `to_json()` raises `ValueError` before anything is sent if the document
  breaks a rule of the format, so a refused PUT does not cost a round trip.
  The one rule only the editor can check: window ids carry its name as
  prefix (`mxn__` for the standard MxN editor).
- The PUT rebuilds every window, so window ids cached before it are
  invalid after it. It answers the layout as applied; `applied` is that
  document, and needs no second GET.
- While the editor is closed, both requests answer 503 `EDITOR_NOT_ACTIVE`;
  `urllib` raises `HTTPError`, and the JSON in its body names the problem.

## See also

- The runnable script `mitk.mxn.layout.examples.01_getting_started`
  (next to the package source) walks through the same surface, end to
  end. The companion notebook of the same name renders the HTML repr.
- Schema reference: `Modules/QtWidgets/resource/mxn-layout-v3.schema.json`
  in the MITK source tree, the format the DSL writes; the 2.0 documents it
  reads are described by `mxn-layout-v2.schema.json` next to it.
- {doc}`../api/index` (MxN layout DSL section) for the complete API.
