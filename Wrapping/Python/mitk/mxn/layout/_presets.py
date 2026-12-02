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

"""Named preset registry.

Presets are *named, complete documents* registered for lookup. Builders
return :class:`Split`; presets wrap the result with
``MxNLayoutDocument.create(...)`` and are returned ready-to-use.

Named factories (rather than lambdas) so tracebacks point to a real
qualified name when a preset blows up.
"""

from __future__ import annotations

from collections.abc import Callable, Mapping

from ._builders import single_window, three_up, two_rows_each_direction
from ._model import DEFAULT_GROUP, Group, LayoutWindow, Link, MxNLayoutDocument, Split
from ._vocabulary import ViewDirection


def _preset_movie_frame() -> MxNLayoutDocument:
    """Three axial windows on one navigation group, at slice offsets
    -1 / 0 / +1: the previous, the current and the next slice."""
    navigation = Group("nav")

    def frame(index: int, offset: int) -> LayoutWindow:
        return LayoutWindow.create(
            f"mxn__widget{index}",
            ViewDirection.AXIAL,
            slice=Link(navigation.name, offset=offset),
            orientation=navigation,
        )

    return MxNLayoutDocument.create(
        root=Split.horizontal(frame(0, -1), frame(1, 0), frame(2, 1)),
        name="Movie Frame",
        groups=[DEFAULT_GROUP, navigation],
    )


def _preset_three_up() -> MxNLayoutDocument:
    return MxNLayoutDocument.create(root=three_up(), name="Three Views")


def _preset_two_rows_each_direction() -> MxNLayoutDocument:
    return MxNLayoutDocument.create(
        root=two_rows_each_direction(),
        name="Two Rows Each Direction",
    )


def _preset_single() -> MxNLayoutDocument:
    return MxNLayoutDocument.create(root=single_window())


PRESETS: Mapping[str, Callable[[], MxNLayoutDocument]] = {
    "movie-frame": _preset_movie_frame,
    "three-up": _preset_three_up,
    "two-rows-each-direction": _preset_two_rows_each_direction,
    "single": _preset_single,
}


def preset(name: str) -> MxNLayoutDocument:
    """Return a fresh ``MxNLayoutDocument`` for the named preset.

    Each call invokes the registered factory, so callers receive an
    independent, mutation-safe document.
    """
    try:
        factory = PRESETS[name]
    except KeyError:
        available = ", ".join(sorted(PRESETS.keys()))
        raise KeyError(
            f"unknown preset {name!r}; available presets: [{available}]"
        ) from None
    return factory()


def list_presets() -> list[str]:
    """Names of all registered presets, sorted lexicographically."""
    return sorted(PRESETS.keys())
