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

"""Vocabulary for the `mitk.mxn.layout` DSL.

Enums, constants, and regex patterns mirroring the v3.0 schema
(`Modules/QtWidgets/resource/mxn-layout-v3.schema.json`), the version the DSL
writes. The whole package imports from here so the schema-derived strings
live in exactly one place.
"""

from __future__ import annotations

from enum import Enum
from typing import Final


#: The layout version the DSL writes. It also reads "2.0" documents, which it
#: upgrades to this version.
LAYOUT_VERSION: Final[str] = "3.0"

#: The selection group a window links to unless told otherwise.
DEFAULT_GROUP_NAME: Final[str] = "main"

#: The editor-name segment of the window ids the builders synthesise.
DEFAULT_EDITOR_NAME: Final[str] = "mxn"

#: Separates the editor name from the bare id in a qualified window id.
NAMESPACE_DELIMITER: Final[str] = "__"

#: The schema's `window.id` pattern: the qualified form
#: ``<editor_name>__<bare_id>``.
WINDOW_ID_PATTERN: Final[str] = r"^[A-Za-z][A-Za-z0-9.-]*__[A-Za-z0-9_.-]+$"

#: The schema's group-name pattern. Necessary but not sufficient: the schema
#: also excludes :data:`GLOBAL_GROUP_NAME` in every spelling.
GROUP_NAME_PATTERN: Final[str] = r"^[A-Za-z0-9_.-]+$"

#: The schema's pattern for the ``color`` of a group entry: a hex RGB string.
GROUP_COLOR_PATTERN: Final[str] = r"^#[0-9A-Fa-f]{6}$"

#: The reserved group, whose members follow the application's value instead
#: of a value of their own. It is reserved in every spelling, is never a key
#: of a document's groups, and is the only target of a ``time`` link; ``slice``
#: and ``crosshair`` links accept it besides group names.
GLOBAL_GROUP_NAME: Final[str] = "global"


class LinkDimension(str, Enum):
    """Synchronization dimension keys of a window's ``links``.

    Every window links ``selection`` and ``time``; any other dimension is
    optional, and a window without it is unlinked on that dimension. The set
    is closed: no other key is accepted. APIs that take a dimension accept a
    ``LinkDimension`` or its string value.
    """

    # Declared in the slot order of the MxN synchronization surfaces (the
    # window plates and barcodes, QmitkMxNSyncAxis): how the window looks at
    # its data, where in the data, what is shown. The DSL writes links in
    # this order; a document may list them in any order.
    ORIENTATION = "orientation"
    PAN = "pan"
    ZOOM = "zoom"
    SLICE = "slice"
    TIME = "time"
    CROSSHAIR = "crosshair"
    SELECTION = "selection"
    WINDOWING = "windowing"
    LUT = "lut"


class ViewDirection(str, Enum):
    """The direction a render window looks from. Lowercase string values
    matching the schema's `view_direction` enum and the rest of the
    rendering REST surface.
    """

    AXIAL = "axial"
    SAGITTAL = "sagittal"
    CORONAL = "coronal"
    ORIGINAL = "original"
    #: Only for 3D windows: the camera keeps the rotation the user gives it.
    FREE = "free"


class RenderMode(str, Enum):
    """Whether a render window shows a 2D slice or a 3D view of the data."""

    TWO_D = "2d"
    THREE_D = "3d"
