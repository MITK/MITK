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

"""Tests for JSON round-trip, the written shape and the up-front version check."""

from __future__ import annotations

import json
from pathlib import Path

import pytest

from mitk.mxn.layout import (
    GLOBAL_GROUP_NAME,
    Group,
    LayoutWindow,
    Link,
    LinkDimension,
    MxNLayoutDocument,
    RenderMode,
    Split,
)


def _read_examples(v2_schema_path: Path) -> list[dict]:
    with open(v2_schema_path, encoding="utf-8") as f:
        return json.load(f)["examples"]


class TestJsonRoundTripFromSchemaExamples:
    def test_every_schema_example_round_trips(self, v2_schema_path):
        if v2_schema_path is None:
            pytest.skip("schema fixture not available; run from source tree")
        for example in _read_examples(v2_schema_path):
            doc = MxNLayoutDocument.from_json(example)
            re_emitted = doc.to_json()
            doc2 = MxNLayoutDocument.from_json(re_emitted)
            assert doc == doc2

    def test_lazy_input_materialises_to_strict_on_parse(self, v2_schema_path):
        if v2_schema_path is None:
            pytest.skip("schema fixture not available; run from source tree")
        examples = _read_examples(v2_schema_path)
        # Example index 2 in the in-tree schema has no top-level `groups`.
        lazy = next(ex for ex in examples if "groups" not in ex)
        parsed = MxNLayoutDocument.from_json(lazy)
        # In-memory always strict: every referenced label has a Group entry.
        for window in parsed.windows():
            assert window.selection in parsed.groups

    def test_strict_output_emits_groups_explicitly(self, v2_schema_path):
        if v2_schema_path is None:
            pytest.skip("schema fixture not available; run from source tree")
        examples = _read_examples(v2_schema_path)
        lazy = next(ex for ex in examples if "groups" not in ex)
        emitted = MxNLayoutDocument.from_json(lazy).to_json()
        assert "groups" in emitted


def _one_window_document(version, links):
    return {
        "version": version,
        "groups": {"main": {"select_all": True}},
        "root": {
            "type": "split",
            "orientation": "horizontal",
            "children": [
                {
                    "type": "window",
                    "id": "mxn__widget0",
                    "view_direction": "axial",
                    "links": links,
                }
            ],
        },
    }


class TestUpFrontVersionCheck:
    def test_v3_document_accepted(self):
        doc = MxNLayoutDocument.from_json(_one_window_document("3.0", {"selection": "main", "time": "global"}))
        assert doc.find_window("mxn__widget0").selection == "main"
        assert doc.to_json()["version"] == "3.0"

    def test_v2_document_upgraded(self):
        doc = MxNLayoutDocument.from_json(_one_window_document("2.0", {"selection": "main"}))
        emitted = doc.to_json()
        assert emitted["version"] == "3.0"
        assert emitted["root"]["children"][0]["links"] == {"time": "global", "selection": "main"}

    @pytest.mark.parametrize("key", ["zoom", "slcie"])
    def test_v2_link_refusal_says_the_editor_ignores_it(self, key):
        # The shape the released DSL wrote: a free-form link key, its target
        # declared like every other group. Relabelling such a file as 3.0
        # would switch on a link the editor ignores in 2.0.
        document = _one_window_document("2.0", {"selection": "main", key: "z"})
        document["groups"]["z"] = {"select_all": True}
        with pytest.raises(ValueError, match=rf"the editor ignores 'links\.{key}' in it; delete the link"):
            MxNLayoutDocument.from_json(document)

    @pytest.mark.parametrize("version", ["1.0", "3.1", "4.0", 3.0])
    def test_other_versions_rejected(self, version):
        with pytest.raises(ValueError, match="version"):
            MxNLayoutDocument.from_json(_one_window_document(version, {"selection": "main", "time": "global"}))

    def test_missing_version_field_rejected(self):
        with pytest.raises(ValueError, match="version"):
            MxNLayoutDocument.from_json({
                "root": {
                    "type": "split",
                    "orientation": "horizontal",
                    "children": [],
                }
            })


class TestKeyOrdering:
    def test_top_level_key_order(self, fresh_doc):
        keys = list(fresh_doc.to_json().keys())
        assert keys == ["version", "name", "groups", "root"]

    def test_window_key_order_with_name(self):
        w = LayoutWindow.create("mxn__a", "axial", name="Display")
        doc = MxNLayoutDocument.create(root=Split.horizontal(w))
        emitted = doc.to_json()
        window_dict = emitted["root"]["children"][0]
        assert list(window_dict.keys()) == [
            "type",
            "id",
            "name",
            "view_direction",
            "links",
            "size",
        ]

    def test_window_key_order_without_name(self):
        w = LayoutWindow.create("mxn__a", "axial")
        doc = MxNLayoutDocument.create(root=Split.horizontal(w))
        emitted = doc.to_json()
        window_dict = emitted["root"]["children"][0]
        assert list(window_dict.keys()) == [
            "type",
            "id",
            "view_direction",
            "links",
            "size",
        ]

    def test_window_key_order_of_a_3d_window(self):
        w = LayoutWindow.create("mxn__a", "free", name="Volume", render_mode=RenderMode.THREE_D)
        doc = MxNLayoutDocument.create(root=Split.horizontal(w))
        window_dict = doc.to_json()["root"]["children"][0]
        assert list(window_dict.keys()) == [
            "type",
            "id",
            "name",
            "view_direction",
            "render_mode",
            "links",
            "size",
        ]
        assert window_dict["render_mode"] == "3d"

    def test_2d_window_writes_no_render_mode(self, fresh_doc):
        for window in fresh_doc.to_json()["root"]["children"][0]["children"]:
            assert "render_mode" not in window

    def test_links_in_dimension_order(self):
        w = LayoutWindow.create(
            "mxn__a", "axial", lut="main", windowing="main", selection="main", crosshair="nav",
            slice="nav", zoom="nav", pan="nav", orientation="nav",
        )
        doc = MxNLayoutDocument.create(root=Split.horizontal(w))
        links = doc.to_json()["root"]["children"][0]["links"]
        assert list(links) == [d.value for d in LinkDimension]

    def test_root_split_omits_size(self, fresh_doc):
        emitted = fresh_doc.to_json()
        assert "size" not in emitted["root"]

    def test_inner_split_emits_size(self, fresh_doc):
        emitted = fresh_doc.to_json()
        # The fixture root is a vertical split with two horizontal children;
        # inner splits emit `size`.
        for child in emitted["root"]["children"]:
            if child["type"] == "split":
                assert "size" in child


def _written_links(window):
    doc = MxNLayoutDocument.create(root=Split.horizontal(window))
    return doc.to_json()["root"]["children"][0]["links"]


class TestLinkValues:
    def test_offsets_written_as_link_objects(self):
        links = _written_links(LayoutWindow.create(
            "mxn__a", "axial",
            slice=Link("nav", offset=-1), zoom=Link("nav", offset=2), pan=Link("nav", offset=(1, -2.5)),
        ))
        assert links["slice"] == {"target": "nav", "offset": -1}
        assert links["zoom"] == {"target": "nav", "offset": 2.0}
        assert links["pan"] == {"target": "nav", "offset": [1.0, -2.5]}

    def test_identity_offsets_written_as_the_string_shorthand(self):
        links = _written_links(LayoutWindow.create(
            "mxn__a", "axial",
            slice=Link("nav", offset=0), zoom=Link("nav", offset=1.0), pan=Link("nav", offset=(0, 0)),
            crosshair=Link("nav"),
        ))
        assert links == {
            "pan": "nav", "zoom": "nav", "slice": "nav", "time": GLOBAL_GROUP_NAME,
            "crosshair": "nav", "selection": "main",
        }

    @pytest.mark.parametrize(
        "dim, value",
        [
            ("slice", {"target": "nav"}),
            ("slice", {"target": "nav", "offset": 0}),
            ("zoom", {"target": "nav", "offset": 1.0}),
            ("pan", {"target": "nav", "offset": [0, 0]}),
            ("orientation", {"target": "nav"}),
        ],
    )
    def test_identity_link_objects_read_back_as_the_string_shorthand(self, dim, value):
        doc = MxNLayoutDocument.from_json(
            _one_window_document("3.0", {"selection": "main", "time": {"target": "global"}, dim: value})
            | {"groups": {"main": {"select_all": True}, "nav": {}}}
        )
        links = doc.to_json()["root"]["children"][0]["links"]
        assert links[dim] == "nav"
        assert links["time"] == GLOBAL_GROUP_NAME


class TestGroupEntries:
    def test_cosmetic_fields_written_only_when_set(self):
        w = LayoutWindow.create("mxn__a", "axial", slice="nav")
        doc = MxNLayoutDocument.create(
            root=Split.horizontal(w),
            groups=[Group("main", select_all=False, color="#336699", display_name="Look A"), Group("nav")],
        )
        assert doc.to_json()["groups"] == {
            "main": {"select_all": False, "color": "#336699", "name": "Look A"},
            "nav": {},
        }

    def test_group_only_navigation_links_name_is_written_empty(self):
        # The loader keeps a group with `select_all` after its last link is removed; a group that
        # only slice links name must stay a link-only group, as the editor writes it.
        window = LayoutWindow.create("mxn__a", "axial", links={"selection": "main", "slice": "nav"})
        doc = MxNLayoutDocument.create(root=Split.horizontal(window))
        assert doc.to_json()["groups"] == {"main": {"select_all": True}, "nav": {}}


class TestNameRoundTrip:
    def test_name_present_round_trips(self):
        w = LayoutWindow.create("mxn__a", "axial", name="Hello")
        doc = MxNLayoutDocument.create(root=Split.horizontal(w))
        recovered = MxNLayoutDocument.from_json(doc.to_json())
        assert recovered.find_window("mxn__a").name == "Hello"

    def test_name_absent_round_trips(self):
        w = LayoutWindow.create("mxn__a", "axial")
        doc = MxNLayoutDocument.create(root=Split.horizontal(w))
        recovered = MxNLayoutDocument.from_json(doc.to_json())
        assert recovered.find_window("mxn__a").name is None


class TestParseFromString:
    def test_from_json_accepts_string(self, fresh_doc):
        text = json.dumps(fresh_doc.to_json())
        recovered = MxNLayoutDocument.from_json(text)
        assert recovered == fresh_doc

    def test_invalid_json_string_rejected(self):
        with pytest.raises(ValueError, match="JSON"):
            MxNLayoutDocument.from_json("{not json")
