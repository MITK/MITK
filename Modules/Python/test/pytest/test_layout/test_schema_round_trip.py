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

"""Integration-style schema and preset round-trip tests.

These tests are skipped in environments where the source tree is not on
disk (the wheel-test setup, for example) -- see ``conftest.py``. The
schema and preset paths are derived from the source layout so the DSL
stays in lockstep with the C++-side schema and presets.

The 2.0 inputs validate against the v2 schema as they are; what the DSL
writes from them is the same document upgraded to 3.0, which validates
against the v3 schema.
"""

from __future__ import annotations

import copy
import json

import pytest

from mitk.mxn.layout import (
    GLOBAL_GROUP_NAME,
    Group,
    LayoutWindow,
    Link,
    MxNLayoutDocument,
    RenderMode,
    Split,
    ViewDirection,
    load_preset,
)


def _load(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def _validator(schema_path):
    if schema_path is None:
        pytest.skip("schema fixture not available; run from source tree")
    jsonschema = pytest.importorskip("jsonschema")
    return jsonschema.Draft202012Validator(_load(schema_path))


def _upgraded(document):
    """The 2.0 ``document`` as the DSL writes it: version 3.0, every window
    linked to the reserved group on time, every child node with its `size`
    (1 when absent), none on the root, and one select-all entry per
    referenced group when the input had no `groups`."""
    expected = copy.deepcopy(document)
    expected["version"] = "3.0"
    expected["root"].pop("size", None)
    selection_groups = []

    def walk(node):
        for child in node["children"]:
            child.setdefault("size", 1)
            if child["type"] == "window":
                child["links"]["time"] = GLOBAL_GROUP_NAME
                selection_groups.append(child["links"]["selection"])
            else:
                walk(child)

    walk(expected["root"])
    expected.setdefault("groups", {group: {"select_all": True} for group in selection_groups})
    return expected


def _assert_upgrade(document, v3_validator):
    written = MxNLayoutDocument.from_json(document).to_json()
    assert written == _upgraded(document)
    v3_validator.validate(written)


class TestSchemaExamples:
    def test_every_example_validates_against_v2_schema(self, v2_schema_path):
        validator = _validator(v2_schema_path)
        for example in _load(v2_schema_path)["examples"]:
            validator.validate(example)

    def test_every_example_is_upgraded_to_v3(self, v2_schema_path, v3_schema_path):
        v3_validator = _validator(v3_schema_path)
        if v2_schema_path is None:
            pytest.skip("schema fixture not available; run from source tree")
        for example in _load(v2_schema_path)["examples"]:
            _assert_upgrade(example, v3_validator)


class TestInTreePreset:
    def test_two_rows_preset_validates_against_v2_schema(self, two_rows_preset_path, v2_schema_path):
        if two_rows_preset_path is None:
            pytest.skip("preset fixture not available; run from source tree")
        _validator(v2_schema_path).validate(_load(two_rows_preset_path))

    def test_two_rows_preset_is_upgraded_to_v3(self, two_rows_preset_path, v3_schema_path):
        if two_rows_preset_path is None:
            pytest.skip("preset fixture not available; run from source tree")
        v3_validator = _validator(v3_schema_path)
        written = load_preset(two_rows_preset_path).to_json()
        assert written == _upgraded(_load(two_rows_preset_path))
        v3_validator.validate(written)


_LOADABLE_V2_FIXTURES = [
    "mxn_v2_lazy_mode.json",
    "mxn_v2_seed_widget0_first.json",
    "mxn_v2_seed_widget1_first.json",
]

# The loader refuses these on purpose; the v2 schema cannot see why.
_REFUSED_V2_FIXTURES = [
    ("mxn_v2_strict_missing_reference.json", "unknown group 'phantom'"),
    ("mxn_v2_duplicate_ids.json", "duplicate window id 'mxn__widget0'"),
]


class TestMitkDataFixtures:
    """The test-only v2 fixtures shipped in MITK-Data/MxNEditor.

    Intentionally schema-invalid fixtures (the view-direction typo, the
    v1.x migration-script inputs) are deliberately omitted -- they are
    exercised at the C++ / migration-script layer.
    """

    @staticmethod
    def _fixture(data_dir, fixture_name):
        fixture_path = data_dir / "MxNEditor" / fixture_name
        if not fixture_path.is_file():
            pytest.skip(f"MITK-Data fixture not available: {fixture_path}")
        return _load(fixture_path)

    @pytest.mark.parametrize(
        "fixture_name",
        _LOADABLE_V2_FIXTURES + [name for name, _ in _REFUSED_V2_FIXTURES],
    )
    def test_fixture_validates_against_v2_schema(self, data_dir, v2_schema_path, fixture_name):
        _validator(v2_schema_path).validate(self._fixture(data_dir, fixture_name))

    @pytest.mark.parametrize("fixture_name", _LOADABLE_V2_FIXTURES)
    def test_fixture_is_upgraded_to_v3(self, data_dir, v3_schema_path, fixture_name):
        _assert_upgrade(self._fixture(data_dir, fixture_name), _validator(v3_schema_path))

    @pytest.mark.parametrize("fixture_name, reason", _REFUSED_V2_FIXTURES)
    def test_fixture_the_loader_refuses_is_refused(self, data_dir, fixture_name, reason):
        with pytest.raises(ValueError, match=reason):
            MxNLayoutDocument.from_json(self._fixture(data_dir, fixture_name))


def _every_link_form() -> MxNLayoutDocument:
    """A document that uses each link form, the reserved group on each
    dimension that takes it, 3D windows, group cosmetics and a group only
    navigation links name."""
    shorthand = LayoutWindow.create(
        "mxn__shorthand",
        ViewDirection.AXIAL,
        selection="main",
        slice="nav",
        zoom="nav",
        pan="nav",
        crosshair="nav",
        orientation="nav",
        windowing="main",
        lut="main",
    )
    offsets = LayoutWindow.create(
        "mxn__offsets",
        ViewDirection.AXIAL,
        slice=Link("nav", offset=-1),
        zoom=Link("nav", offset=2.0),
        pan=Link("nav", offset=(1.5, -2)),
        crosshair="nav",
        orientation="nav",
    )
    on_global = LayoutWindow.create(
        "mxn__global",
        ViewDirection.SAGITTAL,
        slice=Link(GLOBAL_GROUP_NAME, offset=3),
        crosshair=GLOBAL_GROUP_NAME,
    )
    on_global_plain = LayoutWindow.create(
        "mxn__global_plain",
        ViewDirection.CORONAL,
        slice=GLOBAL_GROUP_NAME,
        crosshair=GLOBAL_GROUP_NAME,
    )
    volume = LayoutWindow.create(
        "mxn__volume", ViewDirection.AXIAL, render_mode=RenderMode.THREE_D, zoom="nav", orientation="nav"
    )
    free = LayoutWindow.create("mxn__free", ViewDirection.FREE, render_mode=RenderMode.THREE_D)
    return MxNLayoutDocument.create(
        root=Split.vertical(
            Split.horizontal(shorthand, offsets, on_global),
            Split.horizontal(on_global_plain, volume, free),
        ),
        name="Every link form",
        groups=[
            Group("main", select_all=True, color="#6FA8DC", display_name="Main look"),
            Group("nav"),
        ],
    )


class TestDslWrittenDocuments:
    def test_every_link_form_validates_against_v3_schema(self, v3_schema_path):
        _validator(v3_schema_path).validate(_every_link_form().to_json())

    def test_every_link_form_is_written_as_the_format_spells_it(self):
        written = _every_link_form().to_json()
        windows = {
            window["id"]: window
            for row in written["root"]["children"]
            for window in row["children"]
        }
        assert windows["mxn__shorthand"]["links"] == {
            "orientation": "nav", "pan": "nav", "zoom": "nav", "slice": "nav", "time": GLOBAL_GROUP_NAME,
            "crosshair": "nav", "selection": "main", "windowing": "main", "lut": "main",
        }
        assert windows["mxn__offsets"]["links"]["slice"] == {"target": "nav", "offset": -1}
        assert windows["mxn__offsets"]["links"]["zoom"] == {"target": "nav", "offset": 2.0}
        assert windows["mxn__offsets"]["links"]["pan"] == {"target": "nav", "offset": [1.5, -2.0]}
        assert windows["mxn__global"]["links"]["slice"] == {"target": GLOBAL_GROUP_NAME, "offset": 3}
        assert windows["mxn__global_plain"]["links"]["slice"] == GLOBAL_GROUP_NAME
        assert windows["mxn__volume"]["render_mode"] == "3d"
        assert windows["mxn__free"]["view_direction"] == "free"
        assert written["groups"] == {
            "main": {"select_all": True, "color": "#6FA8DC", "name": "Main look"},
            "nav": {},
        }

    def test_written_document_reads_back_equal(self):
        doc = _every_link_form()
        assert MxNLayoutDocument.from_json(doc.to_json()) == doc
