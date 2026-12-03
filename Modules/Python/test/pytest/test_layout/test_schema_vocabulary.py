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

"""The DSL's vocabulary equals the v3 schema's: link keys, which of them take
an offset and of which type, which accept the reserved group, the enums and
the patterns. A change on one side only fails here."""

from __future__ import annotations

import json

import pytest

from mitk.mxn.layout import (
    GLOBAL_GROUP_NAME,
    GROUP_COLOR_PATTERN,
    GROUP_NAME_PATTERN,
    WINDOW_ID_PATTERN,
    LinkDimension,
    RenderMode,
    ViewDirection,
)
from mitk.mxn.layout import _validation


@pytest.fixture(scope="module")
def schema(v3_schema_path):
    if v3_schema_path is None:
        pytest.skip("schema not available; run from source tree")
    with open(v3_schema_path, encoding="utf-8") as f:
        return json.load(f)


def _link_defs(schema):
    """Link key -> the name of the `$defs` entry its value follows."""
    prefix = "#/$defs/"
    return {
        key: value["$ref"][len(prefix):]
        for key, value in schema["$defs"]["links"]["properties"].items()
    }


def _offset_type(offset):
    """The schema's type of an `offset`, in the terms of the DSL's table."""
    if offset.get("type") == "integer":
        return "integer"
    if offset.get("type") == "number" and offset.get("exclusiveMinimum") == 0:
        return "positive number"
    if (
        offset.get("type") == "array"
        and offset.get("items") == {"type": "number"}
        and offset.get("minItems") == offset.get("maxItems") == 2
    ):
        return "two numbers"
    raise AssertionError(f"offset type the DSL does not know: {offset}")


def test_link_keys(schema):
    assert set(_link_defs(schema)) == {d.value for d in LinkDimension}


def test_offset_dimensions_and_types(schema):
    offsets = {}
    for key, def_name in _link_defs(schema).items():
        for branch in schema["$defs"][def_name].get("oneOf", []):
            offset = branch.get("properties", {}).get("offset")
            if offset is not None:
                offsets[key] = _offset_type(offset)
    assert offsets == dict(_validation.OFFSET_TYPES)


def test_dimensions_accepting_the_reserved_group(schema):
    accepting = {
        key
        for key, def_name in _link_defs(schema).items()
        if def_name == "link_time" or "#/$defs/position_target" in json.dumps(schema["$defs"][def_name])
    }
    assert accepting == set(_validation.DIMENSIONS_ACCEPTING_GLOBAL)


def test_reserved_group_name(schema):
    position_target = schema["$defs"]["position_target"]["oneOf"]
    assert {"const": GLOBAL_GROUP_NAME} in position_target
    assert {"const": GLOBAL_GROUP_NAME} in schema["$defs"]["link_time"]["oneOf"]


def test_enums(schema):
    window = schema["$defs"]["window"]["properties"]
    assert [v.value for v in ViewDirection] == window["view_direction"]["enum"]
    assert [m.value for m in RenderMode] == window["render_mode"]["enum"]


def test_patterns(schema):
    defs = schema["$defs"]
    assert WINDOW_ID_PATTERN == defs["window"]["properties"]["id"]["pattern"]
    assert GROUP_NAME_PATTERN == defs["group_name"]["pattern"]
    assert GROUP_COLOR_PATTERN == defs["group_entry"]["properties"]["color"]["pattern"]
