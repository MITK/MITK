# ============================================================================
#
# The Medical Imaging Interaction Toolkit (MITK)
#
# Copyright (c) German Cancer Research Center (DKFZ)
# All rights reserved.
#
# Use of this source code is governed by a 3-clause BSD license that can be
# found in the LICENSE file.
#
# ============================================================================

"""Tests for the validation rules.

`LayoutWindow.create` checks the per-window rules when a window is built;
`MxNLayoutDocument.validate()`, which `create`, `from_json` and `to_json` run,
checks them again together with the cross-document rules.
"""

from __future__ import annotations

import re

import pytest

from mitk.mxn.layout import (
    GLOBAL_GROUP_NAME,
    Group,
    LayoutWindow,
    Link,
    MxNLayoutDocument,
    Split,
    ViewDirection,
    grid,
)
from mitk.mxn.layout import _validation


class TestPerWindowRulesInCreate:
    @pytest.mark.parametrize(
        "bad_id",
        [
            "widget0",  # missing __ delimiter
            "__widget0",  # empty editor segment
            "_x__widget0",  # editor segment cannot start with `_`
            "mxn__",  # empty bare-id segment
            "1mxn__widget0",  # editor segment must start with a letter
        ],
    )
    def test_bad_ids_rejected(self, bad_id):
        with pytest.raises(ValueError, match="qualified-id pattern"):
            LayoutWindow.create(bad_id, "axial")

    def test_empty_name_rejected(self):
        with pytest.raises(ValueError, match="non-empty"):
            LayoutWindow.create("mxn__a", "axial", name="")

    def test_unknown_view_direction_rejected(self):
        with pytest.raises(ValueError):
            LayoutWindow.create("mxn__a", "diagonal")

    def test_size_must_be_positive(self):
        with pytest.raises(ValueError, match="size"):
            LayoutWindow.create("mxn__a", "axial", size=0)

    def test_invalid_group_name_in_links(self):
        with pytest.raises(ValueError, match="group name"):
            LayoutWindow.create("mxn__a", "axial", selection="bad name with spaces")

    def test_required_selection_dimension(self):
        with pytest.raises(ValueError, match="selection"):
            LayoutWindow.create("mxn__a", "axial", links={"zoom": "main"})


class TestCrossDocumentRules:
    def test_duplicate_ids_caught(self):
        a = LayoutWindow.create("mxn__a", "axial")
        b = LayoutWindow.create("mxn__a", "sagittal")
        with pytest.raises(ValueError, match="duplicate window id"):
            MxNLayoutDocument.create(root=Split.horizontal(a, b))

    def test_unknown_group_reference_caught(self):
        a = LayoutWindow.create("mxn__a", "axial", selection="ghost")
        with pytest.raises(ValueError, match="unknown group"):
            MxNLayoutDocument.create(
                root=Split.horizontal(a),
                groups={"main": Group("main")},
            )

    def test_invalid_group_name_in_groups(self):
        a = LayoutWindow.create("mxn__a", "axial")
        # The Group dataclass itself doesn't validate; the document does.
        with pytest.raises(ValueError, match="group name"):
            MxNLayoutDocument.create(
                root=Split.horizontal(a),
                groups={"bad name": Group("bad name")},
            )



class TestDeliberateNonChecks:
    """The DSL is editor-instance-agnostic. These cases pass DSL validation
    but the C++ engine's apply-time check rejects them. Documenting via test
    so a future reader doesn't accidentally tighten the surface.
    """

    def test_non_default_editor_prefix_accepted(self):
        # `other__widget0` matches the qualified pattern; the engine
        # rejects it at apply time when the editor's `multiWidgetName` is
        # `mxn`. The DSL has no editor instance to compare against.
        w = LayoutWindow.create("other__widget0", "axial")
        doc = MxNLayoutDocument.create(root=Split.horizontal(w))
        doc.validate()  # passes

    def test_mixed_editor_prefixes_in_one_doc_accepted(self):
        a = LayoutWindow.create("mxn__a", "axial")
        b = LayoutWindow.create("other__b", "axial")
        doc = MxNLayoutDocument.create(root=Split.horizontal(a, b))
        doc.validate()  # passes; engine would reject at apply time


_RESERVED_SPELLINGS = ["global", "Global", "GLOBAL"]


def _v2_document(selection="main", groups=None):
    """A one-window 2.0 document as raw JSON."""
    return {
        "version": "2.0",
        "root": {
            "type": "split",
            "orientation": "horizontal",
            "children": [
                {"type": "window", "id": "mxn__a", "view_direction": "axial", "links": {"selection": selection}}
            ],
        },
        "groups": groups if groups is not None else {selection: {"select_all": True}},
    }


def _plain_window():
    return LayoutWindow.create("mxn__a", "axial")


_ENTRY_POINTS = {
    "create selection": lambda name: LayoutWindow.create("mxn__a", "axial", selection=name),
    "create links": lambda name: LayoutWindow.create("mxn__a", "axial", links={"selection": "main", "zoom": name}),
    "with_link": lambda name: _plain_window().with_link("selection", name),
    "grid": lambda name: grid(1, 1, group=name),
    "groups mapping": lambda name: MxNLayoutDocument.create(
        root=Split.horizontal(_plain_window()), groups={"main": Group("main"), name: Group(name)}
    ),
    "groups iterable": lambda name: MxNLayoutDocument.create(
        root=Split.horizontal(_plain_window()), groups=[Group("main"), Group(name)]
    ),
    "from_json groups key": lambda name: MxNLayoutDocument.from_json(
        _v2_document(groups={"main": {"select_all": True}, name: {"select_all": True}})
    ),
    "from_json selection": lambda name: MxNLayoutDocument.from_json(_v2_document(selection=name)),
}


class TestReservedGroup:
    """The engine reserves the group id `global`, in every spelling, for the
    group that follows the application's value. It is no group name, so the
    DSL refuses it wherever a group name enters; it is a link target only on
    time, slice and crosshair.
    """

    @pytest.mark.parametrize("name", _RESERVED_SPELLINGS)
    @pytest.mark.parametrize("entry", list(_ENTRY_POINTS))
    def test_reserved_group_rejected(self, entry, name):
        with pytest.raises(ValueError, match="reserved"):
            _ENTRY_POINTS[entry](name)

    @pytest.mark.parametrize("name", _RESERVED_SPELLINGS)
    def test_link_to_rejects_reserved_group(self, fresh_doc, name):
        with pytest.raises(ValueError, match="reserved"):
            fresh_doc.select_windows.link_to(name)

    @pytest.mark.parametrize("name", ["globals", "global2", "g_global", "my.global"])
    def test_lookalikes_accepted(self, name):
        window = LayoutWindow.create("mxn__a", "axial", selection=name)
        MxNLayoutDocument.create(root=Split.horizontal(window)).validate()


_POSITION_ENTRY_POINTS = {
    "create keyword": lambda dim, name: LayoutWindow.create("mxn__a", "axial", **{dim: name}),
    "create links": lambda dim, name: LayoutWindow.create("mxn__a", "axial", links={"selection": "main", dim: name}),
    "with_link": lambda dim, name: _plain_window().with_link(dim, name),
    "link_to": lambda dim, name: MxNLayoutDocument.create(root=Split.horizontal(_plain_window()))
    .select_windows.link_to(name, dim=dim)
    .find_window("mxn__a"),
    "from_json": lambda dim, name: MxNLayoutDocument.from_json(
        _v3_document(links={"selection": "main", "time": "global", dim: name})
    ).find_window("mxn__a"),
    "from_json, object form": lambda dim, name: MxNLayoutDocument.from_json(
        _v3_document(links={"selection": "main", "time": "global", dim: {"target": name}})
    ).find_window("mxn__a"),
}


class TestReservedGroupOnPositionLinks:
    """Slice and crosshair links may follow the application's position, which
    the reserved group stands for; there and on time, any spelling is stored
    as `global`."""

    @pytest.mark.parametrize("name", _RESERVED_SPELLINGS)
    @pytest.mark.parametrize("dim", ["slice", "crosshair"])
    @pytest.mark.parametrize("entry", list(_POSITION_ENTRY_POINTS))
    def test_accepted_and_canonicalised(self, entry, dim, name):
        window = _POSITION_ENTRY_POINTS[entry](dim, name)
        assert window.links[dim] == GLOBAL_GROUP_NAME

    @pytest.mark.parametrize("name", _RESERVED_SPELLINGS)
    def test_time_accepted_and_canonicalised_from_json(self, name):
        doc = MxNLayoutDocument.from_json(_v3_document(links={"selection": "main", "time": name}))
        assert doc.find_window("mxn__a").links["time"] == GLOBAL_GROUP_NAME

    def test_never_a_groups_entry(self):
        window = LayoutWindow.create("mxn__a", "axial", slice="GLOBAL")
        doc = MxNLayoutDocument.create(root=Split.horizontal(window))
        assert set(doc.to_json()["groups"]) == {"main"}


def _v3_document(*, links=None, window=None, groups=None, split=None, top=None):
    """A one-window 3.0 document as raw JSON; the keyword arguments replace
    the window's links or add keys to the window, the root split, the groups
    and the top level."""
    window_node = {
        "type": "window",
        "id": "mxn__a",
        "view_direction": "axial",
        "links": links if links is not None else {"selection": "main", "time": "global"},
        **(window or {}),
    }
    return {
        "version": "3.0",
        "groups": groups if groups is not None else {"main": {"select_all": True}},
        "root": {"type": "split", "orientation": "horizontal", "children": [window_node], **(split or {})},
        **(top or {}),
    }


def _with_v2_links(links):
    document = _v2_document()
    document["root"]["children"][0]["links"] = links
    return document


def _with_v2_window(**fields):
    document = _v2_document()
    document["root"]["children"][0].update(fields)
    return document


def _window(*, view_direction="axial", render_mode="2d", **links):
    return LayoutWindow.create("mxn__a", view_direction, render_mode=render_mode, **links)


def _orientation_group(*members):
    windows = [
        LayoutWindow.create(f"mxn__w{i}", view, render_mode=mode, orientation="planes")
        for i, (view, mode) in enumerate(members)
    ]
    return MxNLayoutDocument.create(root=Split.horizontal(*windows))


def _direct_init_document(**window_fields):
    window = LayoutWindow(id="mxn__a", **window_fields)
    return MxNLayoutDocument(root=Split.horizontal(window), _groups=(("main", Group("main", select_all=True)),))


_RESERVED_BAND = r"\.color '.*' is too close to the colours of the reserved group"


def _refusal_cases():
    """(case id, action, pattern the message must match to name the offending element)."""
    cases = [
        ("unknown link key, 3.0", lambda: MxNLayoutDocument.from_json(
            _v3_document(links={"selection": "main", "time": "global", "slcie": "nav"})), "slcie"),
        ("unknown link key, 2.0", lambda: MxNLayoutDocument.from_json(
            _with_v2_links({"selection": "main", "slcie": "nav"})), "slcie"),
        ("unknown link key, create", lambda: LayoutWindow.create(
            "mxn__a", "axial", links={"selection": "main", "slcie": "nav"}), "slcie"),
        ("2.0 slice link", lambda: MxNLayoutDocument.from_json(
            _with_v2_links({"selection": "main", "slice": "main"})), "links.slice"),
        ("2.0 time link", lambda: MxNLayoutDocument.from_json(
            _with_v2_links({"selection": "main", "time": "global"})), "links.time"),
        ("2.0 selection object", lambda: MxNLayoutDocument.from_json(
            _with_v2_links({"selection": {"target": "main"}})), "links.selection"),
        ("2.0 render_mode", lambda: MxNLayoutDocument.from_json(_with_v2_window(render_mode="2d")), "render_mode"),
        ("2.0 free", lambda: MxNLayoutDocument.from_json(_with_v2_window(view_direction="free")), "free"),
        ("2.0 group color", lambda: MxNLayoutDocument.from_json(
            _v2_document(groups={"main": {"select_all": True, "color": "#336699"}})), "color"),
        ("unknown window key", lambda: MxNLayoutDocument.from_json(_v3_document(window={"zoomed": True})), "zoomed"),
        ("unknown split key", lambda: MxNLayoutDocument.from_json(_v3_document(split={"weight": 2})), "weight"),
        ("unknown group entry key", lambda: MxNLayoutDocument.from_json(
            _v3_document(groups={"main": {"select_all": True, "hue": "#336699"}})), "hue"),
        ("unknown top-level key", lambda: MxNLayoutDocument.from_json(_v3_document(top={"author": "x"})), "author"),
        ("3.0 without time", lambda: MxNLayoutDocument.from_json(
            _v3_document(links={"selection": "main"})), "links.time"),
        ("unknown modifier", lambda: MxNLayoutDocument.from_json(
            _v3_document(links={"selection": "main", "time": "global", "slice": {"target": "main", "scale": 2}})),
         "scale"),
    ]
    for dim, target in [("selection", "main"), ("time", "global"), ("crosshair", "main"),
                        ("orientation", "main"), ("windowing", "main"), ("lut", "main")]:
        cases.append((f"offset on {dim}", lambda dim=dim, target=target: LayoutWindow.create(
            "mxn__a", "axial", links={"selection": "main", dim: Link(target, offset=1)}), f"links.{dim}"))
        cases.append((f"offset on {dim}, from_json", lambda dim=dim, target=target: MxNLayoutDocument.from_json(
            _v3_document(links={"selection": "main", "time": "global", dim: {"target": target, "offset": 1}})),
            f"links.{dim}"))
    for offset in [2.0, True, "1", 2**31, -(2**31) - 1]:
        cases.append((f"slice offset {offset!r}", lambda offset=offset: _window(slice=Link("nav", offset=offset)),
                      "links.slice"))
    for offset in [0, -1, True, float("nan"), float("inf")]:
        cases.append((f"zoom offset {offset!r}", lambda offset=offset: _window(zoom=Link("nav", offset=offset)),
                      "links.zoom"))
    for offset in [(1.0,), (1.0, 2.0, 3.0), (True, 1.0), (float("nan"), 1.0), (1.0, float("inf")), "12"]:
        cases.append((f"pan offset {offset!r}", lambda offset=offset: _window(pan=Link("nav", offset=offset)),
                      "links.pan"))
    cases += [
        ("zoom offset 10**400", lambda: _window(zoom=Link("nav", offset=10**400)), "links.zoom"),
        ("pan offset (10**400, 0.0)", lambda: _window(pan=Link("nav", offset=(10**400, 0.0))), "links.pan"),
        ("zoom offset 10**400, from_json", lambda: MxNLayoutDocument.from_json(
            _v3_document(links={"selection": "main", "time": "global", "zoom": {"target": "main", "offset": 10**400}})),
         "links.zoom"),
        ("zoom offset 10**400, to_json of a direct init", lambda: _direct_init_document(
            view_direction=ViewDirection.AXIAL,
            _links=(("selection", "main"), ("time", "global"), ("zoom", Link("main", 10**400)))).to_json(),
         "links.zoom"),
    ]
    for size in [0, True, 2**31]:
        cases.append((f"size {size!r}", lambda size=size: LayoutWindow.create("mxn__a", "axial", size=size), "size"))
        cases.append((f"split size {size!r}", lambda size=size: Split.horizontal(_plain_window(), size=size), "size"))
    for dim in ["selection", "pan", "zoom", "orientation", "windowing", "lut"]:
        for name in _RESERVED_SPELLINGS:
            cases.append((f"{name} on {dim}", lambda dim=dim, name=name: LayoutWindow.create(
                "mxn__a", "axial", links={"selection": "main", dim: name} if dim != "selection" else {dim: name}),
                "reserved"))
    for target in ["main", "nav"]:
        cases.append((f"time on {target}", lambda target=target: LayoutWindow.create(
            "mxn__a", "axial", links={"selection": "main", "time": target}), "links.time"))
        cases.append((f"time on {target}, from_json", lambda target=target: MxNLayoutDocument.from_json(
            _v3_document(links={"selection": "main", "time": target})), "links.time"))
    for key in ["global", "Global"]:
        cases.append((f"groups key {key!r}", lambda key=key: MxNLayoutDocument.from_json(
            _v3_document(groups={"main": {"select_all": True}, key: {}})), "reserved"))
    for display_name in ["Global", " global ", ""]:
        cases.append((f"display name {display_name!r}", lambda display_name=display_name: MxNLayoutDocument.create(
            root=Split.horizontal(_plain_window()), groups=[Group("main", display_name=display_name)]), "name"))
        cases.append((f"display name {display_name!r}, from_json",
                      lambda display_name=display_name: MxNLayoutDocument.from_json(
                          _v3_document(groups={"main": {"name": display_name}})), "name"))
    for color in ["#12345", "red"]:
        cases.append((f"color {color!r}", lambda color=color: MxNLayoutDocument.create(
            root=Split.horizontal(_plain_window()), groups=[Group("main", color=color)]), "color"))
        cases.append((f"color {color!r}, from_json", lambda color=color: MxNLayoutDocument.from_json(
            _v3_document(groups={"main": {"color": color}})), "color"))
    for color in ["#c7c7c7", "#C7C7C7", "#c0c0c0", "#424242", "#303030"]:
        cases.append((f"color {color!r} in the reserved band", lambda color=color: MxNLayoutDocument.create(
            root=Split.horizontal(_plain_window()), groups=[Group("main", color=color)]), _RESERVED_BAND))
        cases.append((f"color {color!r} in the reserved band, from_json",
                      lambda color=color: MxNLayoutDocument.from_json(
                          _v3_document(groups={"main": {"color": color}})), _RESERVED_BAND))
    cases.append(("color in the reserved band, to_json of a direct init", lambda: MxNLayoutDocument(
        root=Split.horizontal(_plain_window()), _groups=(("main", Group("main", color="#c0c0c0")),)).to_json(),
        _RESERVED_BAND))
    for field in ["select_all", "color", "name"]:
        cases.append((f"null {field}", lambda field=field: MxNLayoutDocument.from_json(
            _v3_document(groups={"main": {field: None}})), field))
    cases += [
        ("free in 2D, create", lambda: LayoutWindow.create("mxn__a", "free"), "free"),
        ("free in 2D, selector", lambda: MxNLayoutDocument.create(root=Split.horizontal(_plain_window()))
         .select_windows.with_view_direction("free"), "free"),
        ("free in 2D, LayoutWindow.with_render_mode", lambda: LayoutWindow.create(
            "mxn__vol", "free", render_mode="3d").with_render_mode("2d"), "free"),
        ("free in 2D, selector with_render_mode", lambda: MxNLayoutDocument.create(
            root=Split.horizontal(_plain_window())).select_windows.with_render_mode("2d", view_direction="free"),
         "free"),
        ("free in 2D, from_json", lambda: MxNLayoutDocument.from_json(
            _v3_document(window={"view_direction": "free"})), "free"),
        ("free with 2D in an orientation group", lambda: _orientation_group(("free", "3d"), ("axial", "2d")),
         "orientation group"),
        ("free with a standard direction in an orientation group",
         lambda: _orientation_group(("free", "3d"), ("axial", "3d")), "orientation group"),
        ("to_json, direct init without time", lambda: _direct_init_document(
            view_direction=ViewDirection.AXIAL, _links=(("selection", "main"),)).to_json(), "links.time"),
        ("to_json, direct init free in 2D", lambda: _direct_init_document(
            view_direction=ViewDirection.FREE).to_json(), "free"),
    ]
    return cases


class TestRefusals:
    """Every input the v3 schema or the editor's loader refuses raises a
    ValueError of the DSL that names the offending element, except a window
    id without the loading editor's prefix (see `TestDeliberateNonChecks`)
    and the reserved group in another spelling on time, slice or crosshair,
    which only the schema refuses (see `TestReservedGroupOnPositionLinks`)."""

    @pytest.mark.parametrize("case", _refusal_cases(), ids=lambda case: case[0])
    def test_refused(self, case):
        _, action, pattern = case
        with pytest.raises(ValueError, match=pattern):
            action()

    def test_v3_document_accepted_as_a_control(self):
        # The refusal cases build on this document; it has to load.
        MxNLayoutDocument.from_json(_v3_document())


def _document_with_group_color(color):
    return MxNLayoutDocument.create(root=Split.horizontal(_plain_window()), groups=[Group("main", color=color)])


class TestReservedColorBand:
    """The editor ignores a group colour closer than a CIE76 distance of 15 to
    the reserved group's colours, so the DSL refuses it. The colours are the
    editor's own test table (`QmitkMxNSyncGroupApiTest`), the edge of the band
    included, so both sides pin the same boundary."""

    @pytest.mark.parametrize("color", [
        "#c7c7c7", "#e8e8e8", "#a0a0a0", "#c7c0c0", "#424242", "#303030", "#505050",
        "#f1f1f1", "#9f9f9f", "#656565", "#222222",
        # 14.99999 from #c7c7c7, the colour nearest the edge inside the band.
        "#d5c2db",
    ])
    def test_refused_inside_the_band(self, color):
        with pytest.raises(ValueError, match=_RESERVED_BAND):
            _document_with_group_color(color)

    @pytest.mark.parametrize("color", [
        "#ffffff", "#808080", "#000000", "#6FA8DC", "#93C47D", "#B08FD9", "#76C7C0",
        "#C9C97A", "#D08FB8", "#F0B26B", "#E1707A",
        "#f2f2f2", "#9e9e9e", "#666666", "#212121",
    ])
    def test_accepted_outside_the_band(self, color):
        assert _document_with_group_color(color).to_json()["groups"]["main"]["color"] == color

    def test_band_constants_match_the_loader(self, repo_root):
        if repo_root is None:
            pytest.skip("C++ sources not available; run from source tree")
        source = (repo_root / "Modules" / "QtWidgets" / "src" / "QmitkMxNMultiWidget.cpp").read_text(encoding="utf-8")

        def constant(pattern):
            match = re.search(pattern, source)
            assert match, f"{pattern!r} not found in QmitkMxNMultiWidget.cpp"
            return match.group(1)

        colors = (constant(r'GLOBAL_GROUP_OVERLAY_COLOR = "(#[0-9A-Fa-f]{6})"'),
                  constant(r'LIGHT_STYLE_ICON_COLOR = "(#[0-9A-Fa-f]{6})"'))
        assert _validation._RESERVED_GROUP_COLORS == tuple(c.lower() for c in colors)
        assert _validation._RESERVED_COLOR_DISTANCE == float(constant(r"ReservedBandDistance = ([0-9.]+);"))


class TestOrientationGroups:
    def test_free_windows_share_an_orientation_group(self):
        _orientation_group(("free", "3d"), ("free", "3d")).validate()

    def test_standard_direction_mixes_2d_and_3d(self):
        _orientation_group(("axial", "2d"), ("axial", "3d")).validate()
