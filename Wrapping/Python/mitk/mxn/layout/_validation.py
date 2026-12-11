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

"""Per-field validation rule helpers.

These helpers operate on primitive values; they have no knowledge of the
dataclass model. Cross-document rules (id uniqueness, group resolution, the
orientation-group rule) live on `MxNLayoutDocument.validate()` since they
need access to the whole tree.

The rules are the v3.0 schema's, but for one leniency taken from the C++
loader (`QmitkMxNMultiWidget::ApplyLayout`): a link target that names the
reserved group in any spelling is accepted where the dimension takes the
reserved group, and stored as `global`. Where the loader is stricter than
the schema, the rules are the loader's, so a document the DSL accepts is
one the editor loads, provided its window ids carry that editor's name as
prefix: the DSL knows no editor and cannot check that. Where the loader
would load a value but change it, the DSL refuses it: a slice offset
outside the C++ int range, which the loader wraps, and a group colour too
close to the reserved group's, which it ignores.
"""

from __future__ import annotations

import math
import numbers
import re
from collections.abc import Iterable, Mapping
from typing import Final

from ._vocabulary import (
    DEFAULT_GROUP_NAME,
    GLOBAL_GROUP_NAME,
    GROUP_COLOR_PATTERN,
    GROUP_NAME_PATTERN,
    LinkDimension,
    RenderMode,
    ViewDirection,
    WINDOW_ID_PATTERN,
)


_WINDOW_ID_RE: Final = re.compile(WINDOW_ID_PATTERN)
_GROUP_NAME_RE: Final = re.compile(GROUP_NAME_PATTERN)
_GROUP_COLOR_RE: Final = re.compile(GROUP_COLOR_PATTERN)
_VIEW_DIRECTION_VALUES: Final = frozenset(v.value for v in ViewDirection)
_DIMENSION_KEYS: Final = tuple(d.value for d in LinkDimension)

# The versions `MxNLayoutDocument.from_json` reads. It writes LAYOUT_VERSION.
ACCEPTED_INPUT_VERSIONS: Final = frozenset({"2.0", "3.0"})

# The loader reads a child's `size` and a slice offset into a C++ int. It
# refuses a size beyond that range but wraps an offset into it, which loads
# a different hanging, so the DSL refuses both although the schema's
# integer has no bound.
_INT_MIN: Final[int] = -(2**31)
_INT_MAX: Final[int] = 2**31 - 1

# The dimensions on the application's position, and time, accept the reserved
# group as a link target; time accepts nothing else.
DIMENSIONS_ACCEPTING_GLOBAL: Final = frozenset(
    {LinkDimension.TIME.value, LinkDimension.SLICE.value, LinkDimension.CROSSHAIR.value}
)

# The reserved group's colours, the Dark style's icon colour and the Light
# style's. The editor ignores a group colour closer (CIE76) than this to
# either, as it could not be told apart from the reserved group.
_RESERVED_GROUP_COLORS: Final = ("#c7c7c7", "#424242")
_RESERVED_COLOR_DISTANCE: Final = 15.0

# The offset each dimension accepts, in the schema's terms; the dimensions not
# listed accept none.
OFFSET_TYPES: Final[Mapping[str, str]] = {
    LinkDimension.SLICE.value: "integer",
    LinkDimension.ZOOM.value: "positive number",
    LinkDimension.PAN.value: "two numbers",
}


def validate_window_id(value: str) -> None:
    """Reject anything that does not match the qualified-id pattern."""
    if not isinstance(value, str):
        raise ValueError(f"window id must be a string, got {type(value).__name__}")
    if not _WINDOW_ID_RE.fullmatch(value):
        raise ValueError(
            f"window id {value!r} does not match qualified-id pattern "
            f"{WINDOW_ID_PATTERN!r}; expected '<editor_name>__<bare_id>'"
        )


def validate_window_name(value: str | None) -> None:
    """Display name: optional; when set, must be a non-empty string."""
    if value is None:
        return
    if not isinstance(value, str):
        raise ValueError(f"window name must be a string or None, got {type(value).__name__}")
    if len(value) < 1:
        raise ValueError("window name must be a non-empty string when set; pass None to omit")


def names_global_group(value: object) -> bool:
    """Whether ``value`` is the reserved group's id in any spelling."""
    return isinstance(value, str) and value.lower() == GLOBAL_GROUP_NAME


def validate_group_name(value: str) -> None:
    """Group name: must match the URL-segment-safe pattern and must not be
    the reserved group id in any spelling."""
    if not isinstance(value, str):
        raise ValueError(f"group name must be a string, got {type(value).__name__}")
    if not _GROUP_NAME_RE.fullmatch(value):
        raise ValueError(
            f"group name {value!r} does not match pattern {GROUP_NAME_PATTERN!r}"
        )
    if names_global_group(value):
        raise ValueError(
            f"group name {value!r} is the reserved group {GLOBAL_GROUP_NAME!r}, "
            f"which is reserved in every spelling; rename the group"
        )


def validate_view_direction(value: object) -> None:
    """Accept either a `ViewDirection` enum member or its string value."""
    if isinstance(value, ViewDirection):
        return
    if isinstance(value, str) and value in _VIEW_DIRECTION_VALUES:
        return
    raise ValueError(
        f"view_direction must be one of {sorted(_VIEW_DIRECTION_VALUES)}, "
        f"got {value!r}"
    )


def validate_view_for_render_mode(
    window_id: str, view_direction: ViewDirection, render_mode: RenderMode
) -> None:
    """``free`` keeps a rotation only a 3D camera has."""
    if view_direction is ViewDirection.FREE and render_mode is not RenderMode.THREE_D:
        raise ValueError(
            f"window {window_id!r} has view_direction 'free', which only "
            f"render_mode '3d' allows"
        )


def validate_size(value: int) -> None:
    """Splitter weight: integer in [1, 2**31 - 1]; bool is rejected."""
    # bool is a subclass of int -- rule that out explicitly so True/False
    # don't masquerade as a valid weight.
    if isinstance(value, bool) or not isinstance(value, int):
        raise ValueError(f"size must be an int, got {type(value).__name__}")
    if value < 1:
        raise ValueError(f"size must be >= 1, got {value}")
    if value > _INT_MAX:
        raise ValueError(f"size must be <= {_INT_MAX}, got {value}")


def validate_dimension_key(value: object) -> str:
    """Coerce a dimension key to its string form; reject anything that is
    not a `LinkDimension` value."""
    if isinstance(value, LinkDimension):
        return value.value
    if isinstance(value, str) and value in _DIMENSION_KEYS:
        return value
    raise ValueError(
        f"unknown link key {value!r}; the link keys are {', '.join(_DIMENSION_KEYS)}"
    )


def validate_unlinkable_dimension(value: object) -> str:
    """The key of a dimension a window may be unlinked on; ``selection`` and
    ``time`` are refused, since every window links them."""
    key = validate_dimension_key(value)
    if key == LinkDimension.SELECTION.value:
        raise ValueError(
            f"'links.selection' cannot be removed: every window links a selection group; "
            f"link it to another one, e.g. {DEFAULT_GROUP_NAME!r}"
        )
    if key == LinkDimension.TIME.value:
        raise ValueError(
            f"'links.time' cannot be removed: every window follows the application's time, "
            f"linked as time: {GLOBAL_GROUP_NAME!r}"
        )
    return key


def validate_link_target(dimension: str, target: object) -> str:
    """The target to store for a link on ``dimension``: a group name, or the
    reserved group, written ``global`` whatever its spelling, where the
    dimension accepts it."""
    if not isinstance(target, str):
        raise ValueError(
            f"'links.{dimension}' target must be a group name string, got {type(target).__name__}"
        )
    if names_global_group(target):
        if dimension not in DIMENSIONS_ACCEPTING_GLOBAL:
            accepting = ", ".join(f"'links.{d}'" for d in _DIMENSION_KEYS if d in DIMENSIONS_ACCEPTING_GLOBAL)
            raise ValueError(
                f"'links.{dimension}' targets the reserved group {target!r}, which is "
                f"accepted only on {accepting}"
            )
        return GLOBAL_GROUP_NAME
    if dimension == LinkDimension.TIME.value:
        raise ValueError(
            f"'links.time' targets group {target!r}, but time supports only the reserved "
            f"group {GLOBAL_GROUP_NAME!r}"
        )
    validate_group_name(target)
    return target


def _finite_number(dimension: str, value: object) -> float:
    if isinstance(value, bool) or not isinstance(value, numbers.Real):
        raise ValueError(
            f"'links.{dimension}' offset must be made of numbers, got {value!r}"
        )
    try:
        result = float(value)
    except OverflowError:
        raise ValueError(f"'links.{dimension}' offset is too large for a double") from None
    if not math.isfinite(result):
        raise ValueError(f"'links.{dimension}' offset must be finite, got {value!r}")
    return result


def validate_offset(
    dimension: str, offset: object
) -> int | float | tuple[float, float] | None:
    """The offset to store for a link on ``dimension``: a built-in ``int``,
    ``float`` or pair of floats, or ``None`` for no offset or the identity
    (slice 0, zoom 1, pan (0, 0)), which the format writes as the string
    shorthand."""
    if offset is None:
        return None
    offset_type = OFFSET_TYPES.get(dimension)
    if offset_type is None:
        accepting = ", ".join(f"'links.{d}'" for d in _DIMENSION_KEYS if d in OFFSET_TYPES)
        raise ValueError(
            f"'links.{dimension}' accepts no offset; offsets exist on {accepting}"
        )

    if offset_type == "integer":
        # The loader takes only JSON integers, so 2.0 is refused although it
        # names a whole slice.
        if isinstance(offset, bool) or not isinstance(offset, numbers.Integral):
            raise ValueError(
                f"'links.slice' offset must be an integer (displayed slices), got {offset!r}"
            )
        value = int(offset)
        if not _INT_MIN <= value <= _INT_MAX:
            raise ValueError(
                f"'links.slice' offset must lie in [{_INT_MIN}, {_INT_MAX}], got {value}"
            )
        return None if value == 0 else value

    if offset_type == "positive number":
        factor = _finite_number(dimension, offset)
        if factor <= 0.0:
            raise ValueError(
                f"'links.zoom' offset must be a number > 0 (multiplicative factor), got {offset!r}"
            )
        return None if factor == 1.0 else factor

    if isinstance(offset, (str, bytes, Mapping)) or not isinstance(offset, Iterable):
        raise ValueError(
            f"'links.pan' offset must be two numbers (in-plane world mm), got {offset!r}"
        )
    items = tuple(offset)
    if len(items) != 2:
        raise ValueError(
            f"'links.pan' offset must be two numbers (in-plane world mm), got {len(items)} values"
        )
    pan = (_finite_number(dimension, items[0]), _finite_number(dimension, items[1]))
    return None if pan == (0.0, 0.0) else pan


def _lab(color: str) -> tuple[float, float, float]:
    """CIELAB of ``#RRGGBB`` as ``vtkMath::RGBToLab`` computes it, with its
    rounded sRGB matrix and D65 white point, so that the band's edge is the
    editor's."""

    def linear(channel: int) -> float:
        c = channel / 255.0
        return ((c + 0.055) / 1.055) ** 2.4 if c > 0.04045 else c / 12.92

    def f(t: float) -> float:
        return t ** (1.0 / 3.0) if t > 0.008856 else 7.787 * t + 16.0 / 116.0

    r, g, b = (linear(int(color[i:i + 2], 16)) for i in (1, 3, 5))
    fx = f((0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.9505)
    fy = f(0.2126 * r + 0.7152 * g + 0.0722 * b)
    fz = f((0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.089)
    return 116.0 * fy - 16.0, 500.0 * (fx - fy), 200.0 * (fy - fz)


def _in_reserved_color_band(color: str) -> bool:
    lab = _lab(color)
    return any(math.dist(lab, _lab(reserved)) < _RESERVED_COLOR_DISTANCE for reserved in _RESERVED_GROUP_COLORS)


def validate_group_entry(
    name: str,
    select_all: object,
    color: object,
    display_name: object,
) -> None:
    """The properties of the group entry ``name``; ``None`` means absent."""
    if select_all is not None and not isinstance(select_all, bool):
        raise ValueError(
            f"groups[{name!r}].select_all must be a boolean, got {type(select_all).__name__}"
        )
    if color is not None and not (isinstance(color, str) and _GROUP_COLOR_RE.fullmatch(color)):
        raise ValueError(
            f"groups[{name!r}].color {color!r} does not match pattern {GROUP_COLOR_PATTERN!r}"
        )
    if color is not None and _in_reserved_color_band(color):
        raise ValueError(
            f"groups[{name!r}].color {color!r} is too close to the colours of the reserved group "
            f"{GLOBAL_GROUP_NAME!r} (CIE76 distance below {_RESERVED_COLOR_DISTANCE:g} to "
            f"{' or '.join(_RESERVED_GROUP_COLORS)}); the editor would ignore it"
        )
    if display_name is None:
        return
    if not isinstance(display_name, str) or len(display_name) < 1:
        raise ValueError(
            f"groups[{name!r}].name must be a non-empty string when set, got {display_name!r}"
        )
    if names_global_group(display_name.strip()):
        raise ValueError(
            f"groups[{name!r}].name {display_name!r} is the reserved group's display name"
        )


def validate_layout_version(value: object) -> None:
    """A version `MxNLayoutDocument.from_json` reads."""
    if not isinstance(value, str) or value not in ACCEPTED_INPUT_VERSIONS:
        raise ValueError(
            f"document is version {value!r}; the DSL reads versions "
            f"{', '.join(sorted(ACCEPTED_INPUT_VERSIONS))}"
        )
