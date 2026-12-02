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

"""Tests for the dataclass model: construction, normalisation, and the
hashable / equality contract.
"""

from __future__ import annotations

import json

import pytest

from mitk.mxn.layout import (
    DEFAULT_GROUP,
    GLOBAL_GROUP_NAME,
    Group,
    LayoutWindow,
    Link,
    LinkDimension,
    MxNLayoutDocument,
    RenderMode,
    Split,
    ViewDirection,
)


class TestLayoutWindowCreate:
    def test_minimum_args_uses_defaults(self):
        w = LayoutWindow.create("mxn__widget0", ViewDirection.AXIAL)
        assert w.id == "mxn__widget0"
        assert w.view_direction is ViewDirection.AXIAL
        assert w.name is None
        assert w.size == 1
        assert w.selection == "main"
        assert w.render_mode is RenderMode.TWO_D
        assert w.links == {"time": "global", "selection": "main"}

    def test_string_view_direction_coerced(self):
        w = LayoutWindow.create("mxn__a", "axial")
        assert w.view_direction is ViewDirection.AXIAL

    def test_selection_accepts_group(self):
        g = Group("custom")
        w = LayoutWindow.create("mxn__a", "axial", selection=g)
        assert w.selection == "custom"

    def test_selection_accepts_link(self):
        w = LayoutWindow.create("mxn__a", "axial", selection=Link(group="custom"))
        # A link without an offset is stored as the bare group name.
        assert w.links == {"time": "global", "selection": "custom"}

    def test_selection_and_links_mutually_exclusive(self):
        with pytest.raises(ValueError, match="not both"):
            LayoutWindow.create(
                "mxn__a",
                "axial",
                selection="main",
                links={"selection": "main"},
            )

    def test_links_must_include_selection(self):
        with pytest.raises(ValueError, match="selection"):
            LayoutWindow.create("mxn__a", "axial", links={"zoom": "main"})

    def test_bad_id_rejected_by_create(self):
        with pytest.raises(ValueError, match="qualified-id pattern"):
            LayoutWindow.create("widget0", "axial")

    def test_empty_display_name_rejected(self):
        with pytest.raises(ValueError, match="non-empty"):
            LayoutWindow.create("mxn__a", "axial", name="")

    def test_size_must_be_positive(self):
        with pytest.raises(ValueError, match="size"):
            LayoutWindow.create("mxn__a", "axial", size=0)

    def test_bool_size_rejected(self):
        with pytest.raises(ValueError, match="size"):
            LayoutWindow.create("mxn__a", "axial", size=True)


class TestLayoutWindowDirectInit:
    """The bare dataclass init is the *private* form: it only normalises
    storage, not validates input. Documents this contract explicitly so
    we notice if it changes.
    """

    def test_direct_init_skips_id_validation(self):
        # Direct construction does NOT raise on a bad id; this is by
        # design. `create()` checks at construction, and
        # MxNLayoutDocument.validate checks every window again when a
        # document is built or written.
        bad = LayoutWindow(
            id="this-is-not-qualified",
            view_direction=ViewDirection.AXIAL,
            _links=(("selection", "main"),),
        )
        assert bad.id == "this-is-not-qualified"

    def test_direct_init_sorts_links(self):
        unsorted = LayoutWindow(
            id="mxn__a",
            view_direction=ViewDirection.AXIAL,
            _links=(("zoom", "z"), ("selection", "main")),
        )
        # Sorted by dimension name for hashability and equality stability.
        assert unsorted._links == (("selection", "main"), ("zoom", "z"))


class TestLayoutWindowTransformations:
    def test_with_link_replaces_existing_dimension(self):
        w = LayoutWindow.create("mxn__a", "axial")
        w2 = w.with_link("selection", "row2")
        assert w2.selection == "row2"
        assert w.selection == "main"  # original untouched

    def test_with_id_validates_new_id(self):
        w = LayoutWindow.create("mxn__a", "axial")
        with pytest.raises(ValueError, match="qualified-id pattern"):
            w.with_id("bare")

    def test_with_name_clears_when_none(self):
        w = LayoutWindow.create("mxn__a", "axial", name="Hello")
        cleared = w.with_name(None)
        assert cleared.name is None

    def test_linked_to_accepts_str_and_group(self):
        w = LayoutWindow.create("mxn__a", "axial", selection="main")
        assert w.linked_to("main")
        assert w.linked_to(Group("main"))
        assert not w.linked_to("row2")


class TestWithoutLink:
    def test_removes_only_that_dimension(self):
        w = LayoutWindow.create("mxn__a", "axial", slice=GLOBAL_GROUP_NAME, crosshair=GLOBAL_GROUP_NAME)
        assert w.without_link("slice").links == {
            "time": GLOBAL_GROUP_NAME, "crosshair": GLOBAL_GROUP_NAME, "selection": "main",
        }

    def test_removes_a_link_with_an_offset(self):
        w = LayoutWindow.create("mxn__a", "axial", slice=Link("nav", offset=-1))
        assert "slice" not in w.without_link(LinkDimension.SLICE).links

    def test_unlinked_dimension_is_a_no_op(self):
        w = LayoutWindow.create("mxn__a", "axial")
        assert w.without_link("zoom") == w

    @pytest.mark.parametrize("dimension", ["selection", "time", LinkDimension.SELECTION, LinkDimension.TIME])
    def test_selection_and_time_refused(self, dimension):
        key = dimension.value if isinstance(dimension, LinkDimension) else dimension
        with pytest.raises(ValueError, match=rf"'links\.{key}' cannot be removed"):
            LayoutWindow.create("mxn__a", "axial").without_link(dimension)

    def test_unknown_dimension_refused(self):
        with pytest.raises(ValueError, match="slcie"):
            LayoutWindow.create("mxn__a", "axial").without_link("slcie")

    def test_allowed_on_a_3d_window(self):
        w = LayoutWindow.create("mxn__vol", "axial", render_mode=RenderMode.THREE_D, slice=GLOBAL_GROUP_NAME)
        assert "slice" not in w.without_link("slice").links


class TestWithRenderMode:
    def test_2d_window_becomes_a_free_3d_view_in_one_step(self):
        w = LayoutWindow.create(
            "mxn__a", "axial", name="Detail", size=2,
            slice=GLOBAL_GROUP_NAME, crosshair=GLOBAL_GROUP_NAME, windowing="main", lut="main",
        )
        turned = w.with_render_mode(RenderMode.THREE_D, view_direction=ViewDirection.FREE)
        assert turned.render_mode is RenderMode.THREE_D
        assert turned.view_direction is ViewDirection.FREE
        assert (turned.id, turned.name, turned.size, turned.links) == (w.id, w.name, w.size, w.links)
        assert w.render_mode is RenderMode.TWO_D  # the original stays as it was

    def test_without_a_direction_the_window_keeps_its_own(self):
        to_3d = LayoutWindow.create("mxn__a", "axial").with_render_mode("3d")
        assert (to_3d.render_mode, to_3d.view_direction) == (RenderMode.THREE_D, ViewDirection.AXIAL)
        to_2d = LayoutWindow.create("mxn__vol", "coronal", render_mode="3d").with_render_mode("2d")
        assert (to_2d.render_mode, to_2d.view_direction) == (RenderMode.TWO_D, ViewDirection.CORONAL)

    def test_same_mode_without_a_direction_is_a_no_op(self):
        w = LayoutWindow.create("mxn__a", "axial")
        assert w.with_render_mode(RenderMode.TWO_D) == w

    def test_free_window_turned_2d_with_a_direction(self):
        volume = LayoutWindow.create("mxn__vol", "free", render_mode=RenderMode.THREE_D)
        turned = volume.with_render_mode("2d", view_direction="coronal")
        assert (turned.render_mode, turned.view_direction) == (RenderMode.TWO_D, ViewDirection.CORONAL)

    def test_free_window_turned_2d_without_a_direction_refused(self):
        volume = LayoutWindow.create("mxn__vol", "free", render_mode=RenderMode.THREE_D)
        with pytest.raises(ValueError, match="free"):
            volume.with_render_mode("2d")

    def test_free_in_2d_refused(self):
        with pytest.raises(ValueError, match="free"):
            LayoutWindow.create("mxn__a", "axial").with_render_mode("2d", view_direction="free")

    def test_original_direction_allowed_in_3d(self):
        turned = LayoutWindow.create("mxn__a", "axial").with_render_mode("3d", view_direction="original")
        assert turned.view_direction is ViewDirection.ORIGINAL

    @pytest.mark.parametrize("mode", ["4d", 3])
    def test_unknown_mode_refused(self, mode):
        with pytest.raises(ValueError):
            LayoutWindow.create("mxn__a", "axial").with_render_mode(mode)


class TestSplit:
    def test_horizontal_vararg(self):
        a = LayoutWindow.create("mxn__a", "axial")
        b = LayoutWindow.create("mxn__b", "sagittal")
        split = Split.horizontal(a, b)
        assert split.orientation == "horizontal"
        assert split.children == (a, b)

    def test_empty_children_rejected(self):
        with pytest.raises(ValueError, match="at least one"):
            Split(orientation="horizontal", children=())

    def test_bad_orientation_rejected(self):
        a = LayoutWindow.create("mxn__a", "axial")
        with pytest.raises(ValueError, match="orientation"):
            Split(orientation="diagonal", children=(a,))  # type: ignore[arg-type]

    def test_pre_order_iteration(self):
        a = LayoutWindow.create("mxn__a", "axial")
        b = LayoutWindow.create("mxn__b", "sagittal")
        c = LayoutWindow.create("mxn__c", "coronal")
        split = Split.vertical(Split.horizontal(a, b), c)
        # Pre-order: a, b, c.
        assert split.window_ids() == ["mxn__a", "mxn__b", "mxn__c"]

    def test_find_window(self):
        a = LayoutWindow.create("mxn__a", "axial")
        b = LayoutWindow.create("mxn__b", "sagittal")
        split = Split.horizontal(a, b)
        assert split.find_window("mxn__a") is a
        assert split.find_window("nope") is None


class TestMxNLayoutDocumentCreate:
    def test_groups_auto_materialised_when_omitted(self):
        a = LayoutWindow.create("mxn__a", "axial", selection="custom")
        doc = MxNLayoutDocument.create(root=Split.horizontal(a))
        assert "custom" in doc.groups
        assert doc.groups["custom"].select_all is True

    def test_groups_mapping_key_must_match(self):
        a = LayoutWindow.create("mxn__a", "axial", selection="main")
        with pytest.raises(ValueError, match="does not match"):
            MxNLayoutDocument.create(
                root=Split.horizontal(a),
                groups={"renamed": Group("main")},
            )

    def test_groups_iterable_uniqueness(self):
        a = LayoutWindow.create("mxn__a", "axial", selection="main")
        with pytest.raises(ValueError, match="duplicate"):
            MxNLayoutDocument.create(
                root=Split.horizontal(a),
                groups=[Group("main"), Group("main", select_all=False)],
            )

    def test_groups_string_rejected(self):
        # `str` is technically Iterable; iterating it yields characters and
        # produces a confusing downstream error. Caught at the boundary.
        a = LayoutWindow.create("mxn__a", "axial", selection="main")
        with pytest.raises(ValueError, match="Mapping"):
            MxNLayoutDocument.create(
                root=Split.horizontal(a),
                groups="main",  # type: ignore[arg-type]
            )

    def test_unknown_group_in_window_raises(self):
        a = LayoutWindow.create("mxn__a", "axial", selection="ghost")
        with pytest.raises(ValueError, match="unknown group"):
            MxNLayoutDocument.create(
                root=Split.horizontal(a),
                groups={"main": Group("main")},
            )

    def test_duplicate_window_ids_rejected(self):
        a = LayoutWindow.create("mxn__a", "axial")
        b = LayoutWindow.create("mxn__a", "sagittal")  # same id
        with pytest.raises(ValueError, match="duplicate"):
            MxNLayoutDocument.create(root=Split.horizontal(a, b))

    def test_groups_property_is_read_only_view(self, fresh_doc):
        view = fresh_doc.groups
        with pytest.raises(TypeError):
            view["new"] = Group("new")  # type: ignore[index]


class TestMxNLayoutDocumentRenumber:
    def test_with_default_ids_preorder(self):
        a = LayoutWindow.create("mxn__alpha", "axial", name="A")
        b = LayoutWindow.create("mxn__beta", "sagittal")
        c = LayoutWindow.create("mxn__gamma", "coronal", name="C")
        doc = MxNLayoutDocument.create(
            root=Split.vertical(Split.horizontal(a, b), c)
        )
        renumbered = doc.with_default_ids()
        assert renumbered.window_ids() == [
            "mxn__widget0",
            "mxn__widget1",
            "mxn__widget2",
        ]
        # Display names preserved.
        assert renumbered.find_window("mxn__widget0").name == "A"
        assert renumbered.find_window("mxn__widget1").name is None
        assert renumbered.find_window("mxn__widget2").name == "C"

    def test_with_default_ids_custom_editor_and_stem(self):
        a = LayoutWindow.create("mxn__alpha", "axial")
        doc = MxNLayoutDocument.create(root=Split.horizontal(a))
        renumbered = doc.with_default_ids(editor_name="other", bare_id_stem="cell")
        assert renumbered.window_ids() == ["other__cell0"]

    def test_with_default_ids_start_index(self):
        a = LayoutWindow.create("mxn__alpha", "axial")
        b = LayoutWindow.create("mxn__beta", "sagittal")
        doc = MxNLayoutDocument.create(root=Split.horizontal(a, b))
        renumbered = doc.with_default_ids(start_index=10)
        assert renumbered.window_ids() == ["mxn__widget10", "mxn__widget11"]


class TestEqualityAndHashing:
    def test_equality_across_construction_routes(self, fresh_doc):
        round_trip = MxNLayoutDocument.from_json(fresh_doc.to_json())
        assert round_trip == fresh_doc

    def test_doc_hashable_as_dict_key(self, fresh_doc):
        d = {fresh_doc: "value"}
        assert d[fresh_doc] == "value"
        assert len({fresh_doc, fresh_doc}) == 1

    def test_window_hashable(self):
        w = LayoutWindow.create("mxn__a", "axial")
        s = {w, w}
        assert len(s) == 1

    def test_split_hashable(self):
        a = LayoutWindow.create("mxn__a", "axial")
        s = Split.horizontal(a)
        assert len({s, s}) == 1

    def test_link_hashable(self):
        assert len({Link(group="main"), Link(group="main")}) == 1

    def test_group_hashable(self):
        assert len({Group("main"), Group("main")}) == 1

    def test_link_storage_order_insensitive_equality(self):
        a = LayoutWindow(
            id="mxn__a",
            view_direction=ViewDirection.AXIAL,
            _links=(("selection", "main"), ("zoom", "z")),
        )
        b = LayoutWindow(
            id="mxn__a",
            view_direction=ViewDirection.AXIAL,
            _links=(("zoom", "z"), ("selection", "main")),
        )
        assert a == b
        assert hash(a) == hash(b)


class TestLinks:
    def test_links_returns_fresh_dict(self):
        w = LayoutWindow.create("mxn__a", "axial")
        d = w.links
        d["selection"] = "ghost"  # mutate the returned dict
        # Original is unchanged because the property returns a copy.
        assert w.selection == "main"

    def test_selection_property_for_v3_link_value(self):
        # Force-store a Link object via direct init (private path) and
        # verify the selection property unwraps it correctly; `create`
        # stores a selection link as the bare group name.
        w = LayoutWindow(
            id="mxn__a",
            view_direction=ViewDirection.AXIAL,
            _links=(("selection", Link(group="main")),),
        )
        assert w.selection == "main"


class TestDefaultGroup:
    def test_default_group_is_main_with_select_all(self):
        assert DEFAULT_GROUP.name == "main"
        assert DEFAULT_GROUP.select_all is True


class TestNavigationLinks:
    def test_keywords_link_each_dimension(self):
        w = LayoutWindow.create(
            "mxn__a",
            "axial",
            selection="main",
            slice="nav",
            zoom="nav",
            pan="nav",
            crosshair="nav",
            orientation="nav",
            windowing="main",
            lut="main",
        )
        assert w.links == {
            "orientation": "nav",
            "pan": "nav",
            "zoom": "nav",
            "slice": "nav",
            "time": GLOBAL_GROUP_NAME,
            "crosshair": "nav",
            "selection": "main",
            "windowing": "main",
            "lut": "main",
        }

    def test_links_are_listed_in_dimension_order(self):
        w = LayoutWindow.create("mxn__a", "axial", links={"lut": "main", "selection": "main", "pan": "nav"})
        assert list(w.links) == ["pan", "time", "selection", "lut"]

    def test_omitted_navigation_keyword_leaves_the_dimension_unlinked(self):
        w = LayoutWindow.create("mxn__a", "axial", slice="nav")
        assert set(w.links) == {"selection", "time", "slice"}

    def test_offsets_are_stored_canonically(self):
        w = LayoutWindow.create(
            "mxn__a",
            "axial",
            slice=Link("nav", offset=-1),
            zoom=Link("nav", offset=2),
            pan=Link("nav", offset=[1, -2.5]),
        )
        assert w.links["slice"] == Link("nav", offset=-1)
        assert w.links["zoom"] == Link("nav", offset=2.0)
        assert isinstance(w.links["zoom"].offset, float)
        assert w.links["pan"] == Link("nav", offset=(1.0, -2.5))

    @pytest.mark.parametrize(
        "dim, offset",
        [("slice", 0), ("zoom", 1), ("zoom", 1.0), ("pan", (0, 0)), ("pan", [0.0, 0.0])],
    )
    def test_identity_offset_is_stored_as_the_group_name(self, dim, offset):
        w = LayoutWindow.create("mxn__a", "axial", links={"selection": "main", dim: Link("nav", offset=offset)})
        assert w.links[dim] == "nav"

    def test_numpy_offsets_are_cast_to_builtin_numbers(self):
        np = pytest.importorskip("numpy")
        w = LayoutWindow.create(
            "mxn__a",
            "axial",
            slice=Link("nav", offset=np.int64(-2)),
            zoom=Link("nav", offset=np.float64(2.5)),
            pan=Link("nav", offset=np.array([1.0, 2.0])),
        )
        assert type(w.links["slice"].offset) is int
        assert type(w.links["zoom"].offset) is float
        assert all(type(v) is float for v in w.links["pan"].offset)
        doc = MxNLayoutDocument.create(root=Split.horizontal(w))
        json.dumps(doc.to_json())

    @pytest.mark.parametrize("spelling", ["global", "Global", "GLOBAL"])
    @pytest.mark.parametrize("dim", ["slice", "crosshair"])
    def test_global_on_a_position_link_is_stored_canonically(self, dim, spelling):
        w = LayoutWindow.create("mxn__a", "axial", links={"selection": "main", dim: spelling})
        assert w.links[dim] == GLOBAL_GROUP_NAME

    def test_slice_on_global_takes_an_offset(self):
        w = LayoutWindow.create("mxn__a", "axial", slice=Link("Global", offset=2))
        assert w.links["slice"] == Link(GLOBAL_GROUP_NAME, offset=2)

    def test_with_link_normalises_for_the_dimension(self):
        w = LayoutWindow.create("mxn__a", "axial").with_link(LinkDimension.SLICE, Link("nav", offset=0))
        assert w.links["slice"] == "nav"


class TestTimeLink:
    def test_keyword_form_adds_time(self):
        w = LayoutWindow.create("mxn__a", "axial", selection="row2")
        assert w.links["time"] == GLOBAL_GROUP_NAME

    def test_mapping_form_adds_time(self):
        w = LayoutWindow.create("mxn__a", "axial", links={"selection": "main"})
        assert w.links["time"] == GLOBAL_GROUP_NAME

    @pytest.mark.parametrize("time", ["global", "Global", Link("global")])
    def test_mapping_may_name_time_with_its_one_target(self, time):
        w = LayoutWindow.create("mxn__a", "axial", links={"selection": "main", "time": time})
        assert w.links["time"] == GLOBAL_GROUP_NAME

    def test_create_has_no_time_keyword(self):
        with pytest.raises(TypeError):
            LayoutWindow.create("mxn__a", "axial", time=GLOBAL_GROUP_NAME)  # type: ignore[call-arg]


class TestKeywordsAndMapping:
    @pytest.mark.parametrize("keyword", ["selection", "slice", "zoom", "pan", "crosshair", "orientation", "windowing", "lut"])
    def test_every_keyword_is_exclusive_with_links(self, keyword):
        with pytest.raises(ValueError, match="not both"):
            LayoutWindow.create("mxn__a", "axial", links={"selection": "main"}, **{keyword: "nav"})

    def test_mapping_accepts_enum_keys(self):
        w = LayoutWindow.create(
            "mxn__a", "axial", links={LinkDimension.SELECTION: "main", LinkDimension.ZOOM: "nav"}
        )
        assert w.links["zoom"] == "nav"


class TestRenderMode:
    def test_three_d_window(self):
        w = LayoutWindow.create("mxn__vol", ViewDirection.FREE, render_mode=RenderMode.THREE_D)
        assert w.render_mode is RenderMode.THREE_D
        assert w.view_direction is ViewDirection.FREE

    def test_render_mode_string_coerced(self):
        w = LayoutWindow.create("mxn__vol", "coronal", render_mode="3d")
        assert w.render_mode is RenderMode.THREE_D

    def test_unknown_render_mode_rejected(self):
        with pytest.raises(ValueError):
            LayoutWindow.create("mxn__vol", "coronal", render_mode="4d")


class TestGroupMaterialisation:
    def test_group_a_selection_link_names_gets_select_all(self):
        a = LayoutWindow.create("mxn__a", "axial", selection="custom", slice="custom")
        doc = MxNLayoutDocument.create(root=Split.horizontal(a))
        assert doc.groups["custom"] == Group("custom", select_all=True)

    def test_group_only_navigation_links_name_gets_no_select_all(self):
        a = LayoutWindow.create("mxn__a", "axial", slice="nav", orientation="nav")
        doc = MxNLayoutDocument.create(root=Split.horizontal(a))
        assert doc.groups["nav"] == Group("nav")
        assert doc.groups["nav"].select_all is None

    def test_global_takes_no_entry(self):
        a = LayoutWindow.create("mxn__a", "axial", slice=GLOBAL_GROUP_NAME, crosshair=GLOBAL_GROUP_NAME)
        doc = MxNLayoutDocument.create(root=Split.horizontal(a))
        assert set(doc.groups) == {"main"}

    def test_group_defaults(self):
        assert Group("x") == Group("x", select_all=None, color=None, display_name=None)


class TestDocumentVersion:
    def test_version_is_the_written_version(self, fresh_doc):
        assert fresh_doc.version == "3.0"

    def test_version_is_read_only(self, fresh_doc):
        with pytest.raises(AttributeError):
            fresh_doc.version = "2.0"  # type: ignore[misc]

    def test_create_has_no_version_parameter(self):
        a = LayoutWindow.create("mxn__a", "axial")
        with pytest.raises(TypeError):
            MxNLayoutDocument.create(root=Split.horizontal(a), version="3.0")  # type: ignore[call-arg]
