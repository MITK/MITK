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

"""The layout documents in the tree validate against the v3 schema, and both
schemas refuse what the loader refuses about `links.time` and the reserved
group `global`. The v3 schema also refuses a group named like the reserved
group, which the loader ignores with a warning.

The documents are the editor's own format, so the DSL reading each and
writing it back unchanged, up to key order and the default `size` of child
nodes, is the check that the two agree.
"""

from __future__ import annotations

import copy
import json

import pytest

from mitk.mxn.layout import MxNLayoutDocument


def _load(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def _validator(schema_path):
    if schema_path is None:
        pytest.skip("schema not available; run from source tree")
    jsonschema = pytest.importorskip("jsonschema")
    return jsonschema.Draft202012Validator(_load(schema_path))


def _window_doc(version, **links):
    """A one-window document whose window links `selection` to "main" plus `links`."""
    return {
        "version": version,
        "root": {
            "type": "split",
            "orientation": "horizontal",
            "children": [
                {
                    "type": "window",
                    "id": "mxn__w0",
                    "view_direction": "axial",
                    "links": {"selection": "main", **links},
                }
            ],
        },
    }


def _in_tree_v3_documents(repo_root, v3_schema_path):
    """(name, document) of every 3.0 layout document in the tree."""
    if v3_schema_path is None:
        pytest.skip("schema not available; run from source tree")

    documents = []
    for preset in sorted(v3_schema_path.parent.glob("mxnLayout_*.json")):
        documents.append((preset.name, _load(preset)))
    demo_dir = repo_root / "Examples" / "Plugins" / "org.mitk.example.gui.mxneditor" / "resources"
    for demo in sorted(demo_dir.glob("MxNDemoLayout*.json")):
        documents.append((demo.name, _load(demo)))
    for example in _load(v3_schema_path)["examples"]:
        documents.append((f"schema example '{example.get('name', '')}'", example))
    openapi = _load(repo_root / "Modules" / "RESTAPI" / "resource" / "openapi.json")
    layout_path = openapi["paths"]["/rendering/editors/mxn/layout"]
    get_example = layout_path["get"]["responses"]["200"]["content"]["application/json"]["example"]
    put_example = layout_path["put"]["requestBody"]["content"]["application/json"]["example"]
    documents.append(("openapi.json GET layout example", get_example))
    documents.append(("openapi.json PUT layout example", put_example))

    # Eight presets, two demo layouts, three schema examples, two REST examples.
    assert len(documents) == 15, [name for name, _ in documents]
    return documents


def test_every_in_tree_v3_document_validates_against_v3_schema(repo_root, v3_schema_path):
    validator = _validator(v3_schema_path)

    failures = []
    for name, document in _in_tree_v3_documents(repo_root, v3_schema_path):
        for error in validator.iter_errors(document):
            failures.append(f"{name}: {error.message} at {list(error.absolute_path)}")
    assert not failures, "\n".join(failures)


def _as_the_dsl_writes_it(document):
    """`document` as the DSL writes it, up to key order: every child node carries its `size`
    (1 when absent), the root none."""
    expected = copy.deepcopy(document)
    expected["root"].pop("size", None)

    def add_sizes(node):
        for child in node.get("children", []):
            child.setdefault("size", 1)
            add_sizes(child)

    add_sizes(expected["root"])
    return expected


def test_every_in_tree_v3_document_round_trips_through_the_dsl(repo_root, v3_schema_path):
    validator = _validator(v3_schema_path)

    failures = []
    for name, document in _in_tree_v3_documents(repo_root, v3_schema_path):
        try:
            written = MxNLayoutDocument.from_json(document).to_json()
        except ValueError as error:
            failures.append(f"{name}: refused: {error}")
            continue
        if written != _as_the_dsl_writes_it(document):
            failures.append(f"{name}: written back differently:\n{json.dumps(written, indent=1)}")
        for error in validator.iter_errors(written):
            failures.append(f"{name}: written document: {error.message} at {list(error.absolute_path)}")
    assert not failures, "\n".join(failures)


def _windows(node):
    if "window" == node.get("type"):
        yield node
    for child in node.get("children", []):
        yield from _windows(child)


def _link_target(link):
    return link["target"] if isinstance(link, dict) else link


def test_in_tree_documents_link_the_slice_wherever_they_link_the_crosshair(repo_root, v3_schema_path):
    """A click moves the other windows only through their slice group, so a 2D window that shares
    the cursor with others shares the slice with the same group."""
    failures = []
    for name, document in _in_tree_v3_documents(repo_root, v3_schema_path):
        for window in _windows(document["root"]):
            links = window.get("links", {})
            if "3d" == window.get("render_mode") or "crosshair" not in links:
                continue
            if "slice" not in links or _link_target(links["slice"]) != _link_target(links["crosshair"]):
                failures.append(f"{name}: window {window.get('id')}")
    assert not failures, "\n".join(failures)


@pytest.mark.parametrize(
    "time",
    ["global", {"target": "global"}],
    ids=["string", "object"],
)
def test_v3_accepts_time_global(v3_schema_path, time):
    validator = _validator(v3_schema_path)
    assert validator.is_valid(_window_doc("3.0", time=time))


def test_v3_strict_mode_needs_no_groups_entry_for_global(v3_schema_path):
    validator = _validator(v3_schema_path)
    document = _window_doc("3.0", time="global")
    document["groups"] = {"main": {"select_all": True}}
    assert validator.is_valid(document)


# Links on the application's position may target `global`; the others may not.
_LINK_KEYS_ACCEPTING_GLOBAL = ["slice", "crosshair"]
_LINK_KEYS_REFUSING_GLOBAL = ["selection", "pan", "zoom", "orientation", "windowing", "lut"]


@pytest.mark.parametrize(
    "key, target",
    [(key, target) for key in _LINK_KEYS_ACCEPTING_GLOBAL for target in ["global", {"target": "global"}]]
    + [("slice", {"target": "global", "offset": -2})],
)
def test_v3_accepts_global_on_position_links(v3_schema_path, key, target):
    validator = _validator(v3_schema_path)
    # Strict mode, and `global` takes no entry in `groups`.
    document = _with_groups(_window_doc("3.0", **{"time": "global", key: target}), {"main": {"select_all": True}})
    assert validator.is_valid(document)


def _with_groups(document, groups):
    document["groups"] = groups
    return document


def _v3_refused():
    """(name, refused document, the same document repaired) triples."""
    repaired = _window_doc("3.0", time="global")
    cases = [("missing time", _window_doc("3.0"), repaired)]
    for target in ["main", {"target": "nav"}, "Global"]:
        cases.append((f"time targets {target!r}", _window_doc("3.0", time=target), repaired))
    cases.append(("time with an offset", _window_doc("3.0", time={"target": "global", "offset": 1}), repaired))
    for key in _LINK_KEYS_REFUSING_GLOBAL:
        for target in ["global", {"target": "global"}, "Global"]:
            cases.append(
                (
                    f"{key} targets {target!r}",
                    _window_doc("3.0", **{"time": "global", key: target}),
                    _window_doc("3.0", **{"time": "global", key: "main"}),
                )
            )
    # The schema takes the reserved group only in its canonical spelling; the loader stores any
    # spelling as `global`.
    for key in _LINK_KEYS_ACCEPTING_GLOBAL:
        for target in ["Global", {"target": "GLOBAL"}]:
            cases.append(
                (
                    f"{key} targets {target!r}",
                    _window_doc("3.0", **{"time": "global", key: target}),
                    _window_doc("3.0", **{"time": "global", key: "global"}),
                )
            )
    for group in ["global", "GLOBAL"]:
        cases.append(
            (
                f"groups declares {group!r}",
                _with_groups(_window_doc("3.0", time="global"), {"main": {"select_all": True}, group: {}}),
                _with_groups(_window_doc("3.0", time="global"), {"main": {"select_all": True}}),
            )
        )
    # The reserved group's display name; the loader ignores it with a warning.
    for name in ["Global", "GLOBAL", " global "]:
        cases.append(
            (
                f"a group named {name!r}",
                _with_groups(_window_doc("3.0", time="global"), {"main": {"select_all": True, "name": name}}),
                _with_groups(_window_doc("3.0", time="global"), {"main": {"select_all": True, "name": "Main"}}),
            )
        )
    return cases


@pytest.mark.parametrize("case", _v3_refused(), ids=lambda case: case[0])
def test_v3_refuses(v3_schema_path, case):
    validator = _validator(v3_schema_path)
    _, document, repaired = case
    assert validator.is_valid(repaired), "the repaired document must validate, or the refusal proves nothing"
    assert not validator.is_valid(document)


def _v2_refused():
    """(name, refused document, the same document repaired) triples."""
    cases = []
    for group in ["global", "GLOBAL"]:
        document = _window_doc("2.0")
        document["root"]["children"][0]["links"]["selection"] = group
        cases.append((f"selection targets {group!r}", document, _window_doc("2.0")))
    for group in ["global", "Global"]:
        cases.append(
            (
                f"groups declares {group!r}",
                _with_groups(_window_doc("2.0"), {"main": {"select_all": True}, group: {"select_all": True}}),
                _with_groups(_window_doc("2.0"), {"main": {"select_all": True}}),
            )
        )
    return cases


@pytest.mark.parametrize("case", _v2_refused(), ids=lambda case: case[0])
def test_v2_refuses(v2_schema_path, case):
    validator = _validator(v2_schema_path)
    _, document, repaired = case
    assert validator.is_valid(repaired), "the repaired document must validate, or the refusal proves nothing"
    assert not validator.is_valid(document)
