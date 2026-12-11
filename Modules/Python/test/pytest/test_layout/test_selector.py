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

"""Tests for ``MxNWindowSelector``."""

from __future__ import annotations

import pytest

from mitk.mxn.layout import (
    DEFAULT_GROUP,
    GLOBAL_GROUP_NAME,
    Group,
    LayoutWindow,
    Link,
    LinkDimension,
    MxNLayoutDocument,
    MxNWindowSelector,
    RenderMode,
    Split,
    ViewDirection,
    grid,
)


class TestFiltering:
    def test_where_view_direction(self, fresh_doc):
        sel = fresh_doc.select_windows.where(view_direction=ViewDirection.AXIAL)
        assert sel.ids() == ["mxn__widget0", "mxn__widget3"]

    def test_where_view_direction_string(self, fresh_doc):
        sel = fresh_doc.select_windows.where(view_direction="axial")
        assert sel.ids() == ["mxn__widget0", "mxn__widget3"]

    def test_where_ids(self, fresh_doc):
        sel = fresh_doc.select_windows.where(ids=["mxn__widget1", "mxn__widget3"])
        assert sel.ids() == ["mxn__widget1", "mxn__widget3"]

    def test_where_display_names(self, fresh_doc):
        # Two of the four cells in the fixture have display labels.
        sel = fresh_doc.select_windows.where(display_names=["Top - Axial"])
        assert sel.ids() == ["mxn__widget0"]

    def test_where_display_names_none_matches_unset(self, fresh_doc):
        sel = fresh_doc.select_windows.where(display_names=[None])
        assert sel.ids() == ["mxn__widget2", "mxn__widget3"]

    def test_where_predicate(self, fresh_doc):
        sel = fresh_doc.select_windows.where(predicate=lambda w: w.id.endswith("0"))
        assert sel.ids() == ["mxn__widget0"]

    def test_where_group(self, fresh_doc):
        sel = fresh_doc.select_windows.where(group="row2")
        assert sel.ids() == ["mxn__widget2", "mxn__widget3"]

    def test_where_group_object(self, fresh_doc):
        sel = fresh_doc.select_windows.where(group=Group("row2"))
        assert sel.ids() == ["mxn__widget2", "mxn__widget3"]

    def test_chaining_is_and(self, fresh_doc):
        sel = (
            fresh_doc.select_windows
            .where(view_direction=ViewDirection.AXIAL)
            .where(group="row2")
        )
        assert sel.ids() == ["mxn__widget3"]

    def test_by_id_shorthand(self, fresh_doc):
        sel = fresh_doc.select_windows.by_id("mxn__widget0", "mxn__widget2")
        assert sel.ids() == ["mxn__widget0", "mxn__widget2"]

    def test_by_view_shorthand(self, fresh_doc):
        sel = fresh_doc.select_windows.by_view("axial")
        assert sel.ids() == ["mxn__widget0", "mxn__widget3"]


class TestLen:
    def test_len_iter(self, fresh_doc):
        sel = fresh_doc.select_windows.where(view_direction=ViewDirection.AXIAL)
        assert len(sel) == 2
        assert [w.id for w in sel] == ["mxn__widget0", "mxn__widget3"]


class TestUpdates:
    def test_link_to_string_group(self, fresh_doc):
        new_doc = (
            fresh_doc.select_windows
            .where(view_direction=ViewDirection.AXIAL)
            .link_to("row2")
        )
        # All axial cells now in row2; non-axial cells unchanged.
        for w in new_doc.windows():
            if w.view_direction is ViewDirection.AXIAL:
                assert w.selection == "row2"

    def test_link_to_unknown_group_materialises_default(self):
        a = LayoutWindow.create("mxn__a", "axial", selection="main")
        doc = MxNLayoutDocument.create(root=Split.horizontal(a))
        new_doc = doc.select_windows.by_id("mxn__a").link_to("brand_new")
        assert "brand_new" in new_doc.groups
        assert new_doc.groups["brand_new"].select_all is True

    def test_link_to_existing_group_preserves_select_all(self, fresh_doc):
        # row2 has select_all=False in the fixture; re-linking does not
        # overwrite the existing entry.
        new_doc = (
            fresh_doc.select_windows
            .by_id("mxn__widget0")
            .link_to("row2")
        )
        assert new_doc.groups["row2"].select_all is False

    def test_with_view_direction(self, fresh_doc):
        new_doc = (
            fresh_doc.select_windows
            .by_id("mxn__widget1")
            .with_view_direction(ViewDirection.AXIAL)
        )
        assert new_doc.find_window("mxn__widget1").view_direction is ViewDirection.AXIAL

    def test_with_display_name_string(self, fresh_doc):
        new_doc = (
            fresh_doc.select_windows
            .by_id("mxn__widget2")
            .with_display_name("Hello")
        )
        assert new_doc.find_window("mxn__widget2").name == "Hello"

    def test_with_display_name_callable(self, fresh_doc):
        new_doc = (
            fresh_doc.select_windows
            .where(view_direction=ViewDirection.AXIAL)
            .with_display_name(lambda w: f"Axial: {w.id}")
        )
        assert new_doc.find_window("mxn__widget0").name == "Axial: mxn__widget0"
        assert new_doc.find_window("mxn__widget3").name == "Axial: mxn__widget3"

    def test_with_display_name_none_clears(self, fresh_doc):
        new_doc = fresh_doc.select_windows.by_id("mxn__widget0").with_display_name(None)
        assert new_doc.find_window("mxn__widget0").name is None

    def test_map_escape_hatch(self, fresh_doc):
        from dataclasses import replace

        new_doc = fresh_doc.select_windows.by_id("mxn__widget0").map(
            lambda w: replace(w, size=5)
        )
        assert new_doc.find_window("mxn__widget0").size == 5

    def test_immutability_source_unchanged(self, fresh_doc):
        before_ids = fresh_doc.window_ids()
        before_groups = sorted(fresh_doc.groups.keys())
        _ = fresh_doc.select_windows.where(view_direction="axial").link_to("brand_new")
        # Source untouched.
        assert fresh_doc.window_ids() == before_ids
        assert sorted(fresh_doc.groups.keys()) == before_groups


class TestSplitSource:
    def test_split_select_windows_returns_split(self):
        s = grid(2, 2)
        relinked = s.select_windows.by_view("axial").link_to("row2")
        # No document -- return type matches input type.
        assert isinstance(relinked, Split)

    def test_split_source_no_group_materialisation(self):
        # On a Split source there is no group registry; link_to should still
        # work, it just doesn't have anywhere to materialise a Group.
        s = grid(1, 2)
        relinked = s.select_windows.by_id("mxn__widget0").link_to("brand_new")
        assert relinked.find_window("mxn__widget0").selection == "brand_new"


class TestNavigationDimensions:
    def test_link_to_with_an_offset(self, fresh_doc):
        new_doc = fresh_doc.select_windows.by_id("mxn__widget0").link_to(Link("nav", offset=-1), dim="slice")
        assert new_doc.find_window("mxn__widget0").links["slice"] == Link("nav", offset=-1)

    def test_link_to_a_new_navigation_group_adds_a_link_only_entry(self, fresh_doc):
        new_doc = fresh_doc.select_windows.where(view_direction="axial").link_to("nav", dim=LinkDimension.ZOOM)
        assert new_doc.groups["nav"] == Group("nav")
        assert new_doc.to_json()["groups"]["nav"] == {}

    @pytest.mark.parametrize("spelling", ["global", "Global"])
    def test_link_to_global_adds_no_entry(self, fresh_doc, spelling):
        new_doc = fresh_doc.select_windows.link_to(spelling, dim="crosshair")
        assert GLOBAL_GROUP_NAME not in new_doc.groups
        assert all(w.links["crosshair"] == GLOBAL_GROUP_NAME for w in new_doc.windows())

    def test_link_to_global_refused_where_the_dimension_does_not_accept_it(self, fresh_doc):
        with pytest.raises(ValueError, match="reserved"):
            fresh_doc.select_windows.link_to(GLOBAL_GROUP_NAME, dim="zoom")

    def test_where_on_a_navigation_dimension(self, fresh_doc):
        new_doc = fresh_doc.select_windows.by_id("mxn__widget1", "mxn__widget2").link_to("nav", dim="slice")
        sel = new_doc.select_windows.where(group="nav", dim="slice")
        assert sel.ids() == ["mxn__widget1", "mxn__widget2"]

    @pytest.mark.parametrize("spelling", ["global", "GLOBAL"])
    def test_where_global_reads_any_spelling(self, fresh_doc, spelling):
        new_doc = fresh_doc.select_windows.by_id("mxn__widget3").link_to(GLOBAL_GROUP_NAME, dim="slice")
        assert new_doc.select_windows.where(group=spelling, dim="slice").ids() == ["mxn__widget3"]
        assert new_doc.select_windows.where(group=spelling, dim="time").ids() == new_doc.window_ids()

    def test_where_rejects_an_unknown_dimension(self, fresh_doc):
        with pytest.raises(ValueError, match="slcie"):
            fresh_doc.select_windows.where(group="nav", dim="slcie")


def _slice_context_document():
    """Three axial windows sharing zoom, pan and orientation through the
    link-only group `ctx`, as in the shipped "Slice context" preset."""
    windows = [
        LayoutWindow.create(f"mxn__w{i}", "axial", zoom="ctx", pan="ctx", orientation="ctx")
        for i in range(3)
    ]
    return MxNLayoutDocument.create(
        root=Split.horizontal(*windows),
        groups=[DEFAULT_GROUP, Group("ctx", display_name="Slice context")],
    )


def _look_linked_document(groups):
    """Two windows that link selection, windowing and lut to `main`."""
    windows = [
        LayoutWindow.create(f"mxn__w{i}", "axial", selection="main", windowing="main", lut="main")
        for i in range(2)
    ]
    return MxNLayoutDocument.create(root=Split.horizontal(*windows), groups=groups)


class TestGroupEntriesFollowTheLinks:
    """The editor drops a link-only group with its last link, holds a group a
    selection link names as select-all, and keeps it registered when its
    last selection link moves away; `link_to` keeps the entries in step with
    that."""

    def test_relinking_the_last_link_of_a_link_only_group_drops_its_entry(self):
        doc = _slice_context_document()
        changed = doc.select_windows.where(group="ctx", dim="zoom").link_to("axial_view", dim="zoom")
        changed = changed.select_windows.where(group="ctx", dim="pan").link_to("axial_view", dim="pan")
        assert "ctx" in changed.groups  # orientation still links it
        changed = changed.select_windows.where(group="ctx", dim="orientation").link_to(
            "axial_view", dim="orientation")
        assert "ctx" not in changed.groups
        assert "ctx" not in changed.to_json()["groups"]

    def test_relinking_keeps_a_declared_group_no_link_named(self):
        window = LayoutWindow.create("mxn__a", "axial", zoom="nav")
        doc = MxNLayoutDocument.create(
            root=Split.horizontal(window), groups=[DEFAULT_GROUP, Group("nav"), Group("spare")])
        changed = doc.select_windows.link_to("other", dim="zoom")
        assert changed.groups["spare"] == Group("spare")

    def test_moving_every_window_off_a_selection_group_keeps_it(self):
        windows = [LayoutWindow.create(f"mxn__w{i}", "axial") for i in range(2)]
        doc = MxNLayoutDocument.create(root=Split.horizontal(*windows), groups=[Group("main"), Group("row2")])
        changed = doc.select_windows.link_to("row2")
        assert changed.groups["main"] == Group("main", select_all=True)

    def test_moving_every_selection_link_off_a_group_its_look_links_name_keeps_it(self):
        doc = _look_linked_document([Group("main", color="#6FA8DC"), Group("row2")])
        changed = doc.select_windows.link_to("row2")
        assert changed.groups["main"] == Group("main", select_all=True, color="#6FA8DC")
        assert changed.to_json()["groups"]["main"] == {"select_all": True, "color": "#6FA8DC"}

    def test_a_former_selection_group_stays_registered_when_navigation_links_it_later(self):
        windows = [LayoutWindow.create(f"mxn__w{i}", "axial") for i in range(2)]
        doc = MxNLayoutDocument.create(root=Split.horizontal(*windows), groups=[Group("main"), Group("row2")])
        moved = doc.select_windows.link_to("row2")
        changed = moved.select_windows.by_id("mxn__w0").link_to("main", dim="zoom")
        assert changed.groups["main"] == Group("main", select_all=True)

    def test_explicit_and_auto_materialised_groups_agree_after_the_move(self):
        explicit = _look_linked_document([Group("main"), Group("row2")]).select_windows.link_to("row2")
        auto = _look_linked_document(None).select_windows.link_to("row2")
        assert explicit.to_json() == auto.to_json()

    def test_declaring_then_linking_navigation_equals_creating_with_the_link(self):
        spare = Group("spare", color="#336699", display_name="Spare")
        window = LayoutWindow.create("mxn__a", "axial")
        declared_first = MxNLayoutDocument.create(
            root=Split.horizontal(window), groups=[DEFAULT_GROUP, spare]
        ).select_windows.link_to("spare", dim="zoom")
        created_with_the_link = MxNLayoutDocument.create(
            root=Split.horizontal(window.with_link("zoom", "spare")), groups=[DEFAULT_GROUP, spare])
        assert declared_first == created_with_the_link
        assert declared_first.groups["spare"] == spare

    def test_link_order_does_not_change_the_group_entry(self):
        doc = MxNLayoutDocument.create(root=Split.horizontal(LayoutWindow.create("mxn__a", "axial")))
        navigation_first = doc.select_windows.link_to("g", dim="slice").select_windows.link_to("g")
        selection_first = doc.select_windows.link_to("g").select_windows.link_to("g", dim="slice")
        assert navigation_first.groups["g"] == Group("g", select_all=True)
        assert navigation_first == selection_first

    def test_a_selection_link_gives_a_declared_group_select_all(self):
        doc = MxNLayoutDocument.create(
            root=Split.horizontal(LayoutWindow.create("mxn__a", "axial")),
            groups=[DEFAULT_GROUP, Group("g", color="#336699")],
        )
        changed = doc.select_windows.link_to("g")
        assert changed.groups["g"] == Group("g", select_all=True, color="#336699")


class TestUnlink:
    def test_unlinks_only_the_selected_windows(self, fresh_doc):
        linked = fresh_doc.select_windows.link_to(GLOBAL_GROUP_NAME, dim="slice")
        changed = linked.select_windows.by_id("mxn__widget0").unlink(dim="slice")
        assert "slice" not in changed.find_window("mxn__widget0").links
        assert all(w.links["slice"] == GLOBAL_GROUP_NAME for w in changed.windows() if w.id != "mxn__widget0")
        assert MxNLayoutDocument.from_json(changed.to_json()) == changed

    @pytest.mark.parametrize("dim", ["selection", "time", LinkDimension.TIME])
    def test_selection_and_time_refused_even_on_an_empty_selection(self, fresh_doc, dim):
        key = dim.value if isinstance(dim, LinkDimension) else dim
        with pytest.raises(ValueError, match=rf"'links\.{key}' cannot be removed"):
            fresh_doc.select_windows.by_id("mxn__nope").unlink(dim=dim)

    def test_dim_is_required(self, fresh_doc):
        with pytest.raises(TypeError):
            fresh_doc.select_windows.unlink()

    def test_on_2d_and_3d_windows(self):
        windows = [
            LayoutWindow.create("mxn__a", "axial", slice=GLOBAL_GROUP_NAME),
            LayoutWindow.create("mxn__vol", "axial", render_mode=RenderMode.THREE_D, slice=GLOBAL_GROUP_NAME),
        ]
        doc = MxNLayoutDocument.create(root=Split.horizontal(*windows))
        assert all("slice" not in w.links for w in doc.select_windows.unlink(dim="slice").windows())

    def test_on_a_split_source_returns_a_split(self):
        linked = grid(1, 2).select_windows.link_to("nav", dim="zoom")
        unlinked = linked.select_windows.unlink(dim="zoom")
        assert isinstance(unlinked, Split)
        assert all("zoom" not in w.links for w in unlinked.windows())

    def test_drops_a_link_only_group_no_link_names_any_more(self):
        changed = _slice_context_document().select_windows.unlink(dim="zoom").select_windows.unlink(dim="pan")
        assert "ctx" in changed.groups  # orientation still links it
        changed = changed.select_windows.unlink(dim="orientation")
        assert "ctx" not in changed.groups

    def test_keeps_a_group_other_windows_link(self):
        changed = _slice_context_document()
        for dim in ["zoom", "pan", "orientation"]:
            changed = changed.select_windows.by_id("mxn__w0").unlink(dim=dim)
        assert changed.groups["ctx"] == Group("ctx", display_name="Slice context")

    def test_keeps_a_group_with_select_all(self):
        window = LayoutWindow.create("mxn__a", "axial", zoom="row2")
        doc = MxNLayoutDocument.create(
            root=Split.horizontal(window), groups=[DEFAULT_GROUP, Group("row2", select_all=False)])
        assert doc.select_windows.unlink(dim="zoom").groups["row2"] == Group("row2", select_all=False)

    def test_keeps_a_declared_group_no_link_named(self):
        window = LayoutWindow.create("mxn__a", "axial", zoom="nav")
        doc = MxNLayoutDocument.create(
            root=Split.horizontal(window), groups=[DEFAULT_GROUP, Group("nav"), Group("spare")])
        changed = doc.select_windows.unlink(dim="zoom")
        assert changed.groups["spare"] == Group("spare")
        assert "nav" not in changed.groups

    def test_unlinking_the_look_links_of_a_former_selection_group_keeps_it(self):
        doc = _look_linked_document([Group("main", color="#6FA8DC"), Group("row2")])
        changed = doc.select_windows.link_to("row2")
        changed = changed.select_windows.unlink(dim="windowing").select_windows.unlink(dim="lut")
        assert changed.groups["main"] == Group("main", select_all=True, color="#6FA8DC")


class TestViewDirectionOfThreeDWindows:
    def test_free_on_a_3d_window(self):
        volume = LayoutWindow.create("mxn__vol", "axial", render_mode=RenderMode.THREE_D)
        doc = MxNLayoutDocument.create(root=Split.horizontal(volume))
        new_doc = doc.select_windows.with_view_direction(ViewDirection.FREE)
        assert new_doc.find_window("mxn__vol").view_direction is ViewDirection.FREE

    def test_free_refused_on_a_2d_window(self, fresh_doc):
        with pytest.raises(ValueError, match="free"):
            fresh_doc.select_windows.by_id("mxn__widget0").with_view_direction("free")


class TestWithRenderMode:
    def test_one_window_becomes_a_free_3d_view(self, fresh_doc):
        changed = fresh_doc.select_windows.by_id("mxn__widget0").with_render_mode(
            "3d", view_direction="free")
        window = changed.find_window("mxn__widget0")
        assert window.render_mode is RenderMode.THREE_D
        assert window.view_direction is ViewDirection.FREE
        assert all(w == fresh_doc.find_window(w.id) for w in changed.windows() if w.id != "mxn__widget0")
        assert changed.groups == fresh_doc.groups
        assert MxNLayoutDocument.from_json(changed.to_json()) == changed

    def test_each_window_keeps_its_own_direction(self, fresh_doc):
        changed = fresh_doc.select_windows.with_render_mode(RenderMode.THREE_D)
        assert all(w.render_mode is RenderMode.THREE_D for w in changed.windows())
        assert [w.view_direction for w in changed.windows()] == [
            w.view_direction for w in fresh_doc.windows()]

    def test_free_window_turned_2d_needs_a_direction(self):
        volume = LayoutWindow.create("mxn__vol", "free", render_mode=RenderMode.THREE_D)
        doc = MxNLayoutDocument.create(root=Split.horizontal(volume))
        with pytest.raises(ValueError, match="free"):
            doc.select_windows.with_render_mode("2d")
        changed = doc.select_windows.with_render_mode("2d", view_direction="coronal")
        assert changed.find_window("mxn__vol").view_direction is ViewDirection.CORONAL

    @pytest.mark.parametrize(("mode", "view_direction"), [("2d", "free"), ("4d", None)])
    def test_contradicting_arguments_refused_even_on_an_empty_selection(self, fresh_doc, mode, view_direction):
        with pytest.raises(ValueError):
            fresh_doc.select_windows.by_id("mxn__nope").with_render_mode(mode, view_direction=view_direction)

    def test_on_a_split_source_returns_a_split(self):
        changed = grid(1, 2).select_windows.with_render_mode("3d")
        assert isinstance(changed, Split)
        assert all(w.render_mode is RenderMode.THREE_D for w in changed.windows())

    def test_source_unchanged(self, fresh_doc):
        before = fresh_doc.to_json()
        fresh_doc.select_windows.with_render_mode("3d", view_direction="free")
        assert fresh_doc.to_json() == before

    def test_orientation_group_rule_left_to_to_json(self):
        windows = [
            LayoutWindow.create("mxn__a", "axial", orientation="planes"),
            LayoutWindow.create("mxn__vol", "axial", render_mode=RenderMode.THREE_D, orientation="planes"),
        ]
        doc = MxNLayoutDocument.create(root=Split.horizontal(*windows))
        changed = doc.select_windows.by_id("mxn__vol").with_render_mode("3d", view_direction="free")
        with pytest.raises(ValueError, match="orientation group 'planes'"):
            changed.to_json()
