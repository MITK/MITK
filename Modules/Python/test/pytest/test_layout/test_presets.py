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

"""Tests for the named preset registry."""

from __future__ import annotations

import json

import pytest

from mitk.mxn.layout import PRESETS, MxNLayoutDocument, list_presets, preset


class TestRegistry:
    def test_known_presets_listed(self):
        names = list_presets()
        assert "three-up" in names
        assert "two-rows-each-direction" in names
        assert "single" in names
        assert "movie-frame" in names

    def test_lookup_returns_validated_document(self):
        for name in list_presets():
            doc = preset(name)
            assert isinstance(doc, MxNLayoutDocument)
            doc.validate()  # already validated by `create`; defensive double-check.

    def test_unknown_preset_raises_keyerror_listing_available(self):
        with pytest.raises(KeyError) as excinfo:
            preset("nonexistent")
        message = str(excinfo.value)
        for known in list_presets():
            assert known in message

    def test_each_call_returns_independent_document(self):
        a = preset("three-up")
        b = preset("three-up")
        # Equal but not the same object (factory invocation per call).
        assert a == b
        assert a is not b

    def test_PRESETS_keys_match_list_presets(self):
        assert sorted(PRESETS.keys()) == list_presets()


def _windows(node):
    if node.get("type") == "window":
        yield node
    for child in node.get("children", []):
        yield from _windows(child)


class TestReadyMadePresets:
    @pytest.mark.parametrize("name", ["three-up", "single"])
    def test_link_like_the_2d_windows_of_the_shipped_mpr_preset(self, repo_root, name):
        if repo_root is None:
            pytest.skip("shipped presets not available; run from source tree")
        shipped_file = repo_root / "Modules" / "QtWidgets" / "resource" / "mxnLayout_01_mprAnd3d.json"
        shipped = json.loads(shipped_file.read_text(encoding="utf-8"))
        shipped_2d = [w["links"] for w in _windows(shipped["root"]) if "render_mode" not in w]
        assert shipped_2d and all(links == shipped_2d[0] for links in shipped_2d)
        assert all(w["links"] == shipped_2d[0] for w in _windows(preset(name).to_json()["root"]))


class TestMovieFrame:
    def test_writes_slice_offsets_around_the_middle_window(self):
        written = preset("movie-frame").to_json()
        windows = written["root"]["children"]
        assert [w["links"]["slice"] for w in windows] == [
            {"target": "nav", "offset": -1},
            "nav",
            {"target": "nav", "offset": 1},
        ]
        assert all(w["links"]["orientation"] == "nav" for w in windows)
        assert all(w["view_direction"] == "axial" for w in windows)
        assert written["groups"] == {"main": {"select_all": True}, "nav": {}}

    def test_validates_against_v3_schema(self, v3_schema_path):
        if v3_schema_path is None:
            pytest.skip("schema fixture not available; run from source tree")
        jsonschema = pytest.importorskip("jsonschema")
        with open(v3_schema_path, encoding="utf-8") as f:
            schema = json.load(f)
        jsonschema.Draft202012Validator(schema).validate(preset("movie-frame").to_json())
