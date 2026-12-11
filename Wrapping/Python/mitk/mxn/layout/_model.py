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

"""Dataclass model for the `mitk.mxn.layout` DSL.

Mirrors the v3.0 schema (`Modules/QtWidgets/resource/mxn-layout-v3.schema.json`).
All dataclasses are frozen and hashable so callers can use documents as dict
keys, in sets, or memoise builder output.

Storage shapes:
- ``LayoutWindow._links`` is a ``tuple[tuple[str, LinkValue], ...]`` sorted
  by dimension key so the dataclass remains hashable and equality is
  order-insensitive.
- ``MxNLayoutDocument._groups`` is a sorted ``tuple[tuple[str, Group], ...]``
  for the same reason.

The friendly ``Mapping`` views are exposed via ``links`` / ``groups``
properties.
"""

from __future__ import annotations

import json
from collections.abc import Iterable, Iterator, Mapping
from dataclasses import dataclass, replace
from itertools import count
from types import MappingProxyType
from typing import (
    Any,
    Literal,
    TYPE_CHECKING,
    Union,
)

from . import _validation as _v
from ._vocabulary import (
    DEFAULT_EDITOR_NAME,
    DEFAULT_GROUP_NAME,
    GLOBAL_GROUP_NAME,
    LAYOUT_VERSION,
    NAMESPACE_DELIMITER,
    LinkDimension,
    RenderMode,
    ViewDirection,
)


if TYPE_CHECKING:
    from ._selector import MxNWindowSelector


_SELECTION = LinkDimension.SELECTION.value
_TIME = LinkDimension.TIME.value
_ORIENTATION = LinkDimension.ORIENTATION.value
_DIMENSION_RANK = {dimension.value: rank for rank, dimension in enumerate(LinkDimension)}


# --------------------------------------------------------------------------- #
# Group
# --------------------------------------------------------------------------- #


@dataclass(frozen=True)
class Group:
    """Synchronization group entry: state shared by the windows that link to
    the group.

    ``name`` is the group id, the key in a document's groups;
    ``display_name`` is the optional human-readable label, written as the
    entry's ``name``; ``color`` is an optional hex RGB hue
    (:data:`GROUP_COLOR_PATTERN`) at a CIE76 distance of at least 15 from the
    reserved group's colours, ``#c7c7c7`` and ``#424242``; the editor would ignore
    a closer one.

    ``select_all`` is ``None`` when the entry carries no ``select_all`` key.
    The editor then treats a group a selection link names as select-all, a
    group only navigation links name as link-only, and a group no window
    links as a registered, empty group. A link-only group exists only while
    a window links it; it is not one of the editor's groups, so it shows no
    group card and is never the default group. The editor fixes a group's
    role when it loads the document and keeps a registered group, so
    :meth:`MxNWindowSelector.link_to` gives an entry ``select_all=True``
    when a selection link starts or stops naming its group. A declared group
    no window links becomes link-only once only navigation links name it.
    Give a group ``select_all=True`` to keep it registered whatever links it
    gets.
    """

    name: str
    select_all: bool | None = None
    color: str | None = None
    display_name: str | None = None


DEFAULT_GROUP: Group = Group(DEFAULT_GROUP_NAME, select_all=True)


# --------------------------------------------------------------------------- #
# Link
# --------------------------------------------------------------------------- #


@dataclass(frozen=True)
class Link:
    """Link to a group on one dimension, with an optional offset.

    ``group`` is the target group, written as the link object's ``target``.
    ``offset`` is accepted on slice (an int, in displayed slices), zoom (a
    number > 0, a multiplicative factor) and pan (two numbers, in-plane world
    mm). ``None`` or the identity (slice 0, zoom 1.0, pan (0, 0)) means no
    offset; such a link is stored and written as the bare group name.
    """

    group: str
    offset: int | float | tuple[float, float] | None = None


# Stored shape of a link: the bare group name, or a `Link` that carries a
# non-identity offset.
LinkValue = Union[str, Link]

# Accepted at API boundaries (`LayoutWindow.create`, selectors): a bare
# group name, a `Link`, or a `Group` (whose `name` is used as the target).
# Normalised to `LinkValue` before storage.
LinkLike = Union[str, Link, Group]


def _link_target(value: LinkValue) -> str:
    return value if isinstance(value, str) else value.group


def _normalise_link_value(dimension: str, value: LinkLike) -> LinkValue:
    """The stored form of ``value`` as a link on ``dimension``: the target
    checked against the dimension (the reserved group, in any spelling, is
    stored as ``global`` where the dimension accepts it), the offset checked
    and made canonical."""
    if isinstance(value, Link):
        target, offset = value.group, value.offset
    elif isinstance(value, Group):
        target, offset = value.name, None
    elif isinstance(value, str):
        target, offset = value, None
    else:
        raise ValueError(
            f"'links.{dimension}' must be str, Link, or Group, got {type(value).__name__}"
        )
    target = _v.validate_link_target(dimension, target)
    offset = _v.validate_offset(dimension, offset)
    return target if offset is None else Link(target, offset)


def _in_dimension_order(
    links: Iterable[tuple[str, LinkValue]],
) -> list[tuple[str, LinkValue]]:
    return sorted(links, key=lambda item: (_DIMENSION_RANK.get(item[0], len(_DIMENSION_RANK)), item[0]))


# --------------------------------------------------------------------------- #
# LayoutWindow
# --------------------------------------------------------------------------- #


_DEFAULT_LINKS: tuple[tuple[str, LinkValue], ...] = (
    (_SELECTION, DEFAULT_GROUP_NAME),
    (_TIME, GLOBAL_GROUP_NAME),
)


def _coerce_view_direction(value: ViewDirection | str) -> ViewDirection:
    if isinstance(value, ViewDirection):
        return value
    if isinstance(value, str):
        return ViewDirection(value)
    raise ValueError(
        f"view_direction must be ViewDirection or str, got {type(value).__name__}"
    )


def _coerce_render_mode(value: RenderMode | str) -> RenderMode:
    if isinstance(value, RenderMode):
        return value
    if isinstance(value, str):
        return RenderMode(value)
    raise ValueError(
        f"render_mode must be RenderMode or str, got {type(value).__name__}"
    )


@dataclass(frozen=True)
class LayoutWindow:
    """A leaf render-window. Routing identity (``id``) is required and
    schema-pattern checked; ``name`` is an optional free-form display
    label and is omitted from JSON when ``None``.

    Direct dataclass init is the *private* form: it sorts ``_links`` to
    keep equality order-insensitive but does **not** check the values.
    :meth:`MxNLayoutDocument.validate` checks them before a document is
    written. Always go through :meth:`create` for input from user-controlled
    sources.
    """

    id: str
    view_direction: ViewDirection
    _links: tuple[tuple[str, LinkValue], ...] = _DEFAULT_LINKS
    name: str | None = None
    size: int = 1
    render_mode: RenderMode = RenderMode.TWO_D

    def __post_init__(self) -> None:
        # Structural normalisation only -- make storage canonical so that
        # equality and hashing are order-insensitive on the link map.
        # Use object.__setattr__ to write through the frozen dataclass.
        links = tuple(self._links)
        if any(links[i][0] > links[i + 1][0] for i in range(len(links) - 1)):
            links = tuple(sorted(links, key=lambda item: item[0]))
        object.__setattr__(self, "_links", links)
        if isinstance(self.view_direction, str) and not isinstance(
            self.view_direction, ViewDirection
        ):
            object.__setattr__(
                self, "view_direction", ViewDirection(self.view_direction)
            )
        if isinstance(self.render_mode, str) and not isinstance(self.render_mode, RenderMode):
            object.__setattr__(self, "render_mode", RenderMode(self.render_mode))

    # ---- friendly construction -------------------------------------------

    @classmethod
    def create(
        cls,
        id: str,
        view_direction: ViewDirection | str,
        *,
        name: str | None = None,
        render_mode: RenderMode | str = RenderMode.TWO_D,
        selection: LinkLike | None = None,
        slice: LinkLike | None = None,
        zoom: LinkLike | None = None,
        pan: LinkLike | None = None,
        crosshair: LinkLike | None = None,
        orientation: LinkLike | None = None,
        windowing: LinkLike | None = None,
        lut: LinkLike | None = None,
        links: Mapping[LinkDimension | str, LinkLike] | None = None,
        size: int = 1,
    ) -> LayoutWindow:
        """Primary, validating constructor.

        Args:
            id: Routing identity. Must match ``WINDOW_ID_PATTERN`` (qualified form).
            view_direction: ``ViewDirection`` enum or matching string.
                ``free`` requires ``render_mode`` 3D.
            name: Optional human-readable display label. Omitted from JSON
                when ``None``. Tools should pass ``None`` unless authoring
                for humans.
            render_mode: ``RenderMode`` enum or matching string; 2D by default.
            selection, slice, zoom, pan, crosshair, orientation, windowing, lut:
                The link on that dimension, as a group name, a ``Group``, or
                a ``Link`` with an offset (slice, zoom and pan). ``selection``
                defaults to the default group; an omitted navigation keyword
                leaves the window unlinked on that dimension. ``slice`` and
                ``crosshair`` accept :data:`GLOBAL_GROUP_NAME`, which follows
                the application's position.
            links: All links as one mapping from dimension to link. Exclusive
                with the per-dimension keywords; must contain ``selection``.
            size: Splitter weight; only ratios matter. Defaults to 1.

        Both forms add ``time`` linked to :data:`GLOBAL_GROUP_NAME` when it is
        absent. ``time`` has no keyword because that is its only legal value;
        a mapping may name it only with that target.
        """
        _v.validate_window_id(id)
        _v.validate_window_name(name)
        _v.validate_size(size)
        view_direction = _coerce_view_direction(view_direction)
        render_mode = _coerce_render_mode(render_mode)
        _v.validate_view_for_render_mode(id, view_direction, render_mode)

        keywords = {
            dimension: value
            for dimension, value in (
                (LinkDimension.SELECTION, selection),
                (LinkDimension.SLICE, slice),
                (LinkDimension.ZOOM, zoom),
                (LinkDimension.PAN, pan),
                (LinkDimension.CROSSHAIR, crosshair),
                (LinkDimension.ORIENTATION, orientation),
                (LinkDimension.WINDOWING, windowing),
                (LinkDimension.LUT, lut),
            )
            if value is not None
        }
        if links is not None and keywords:
            raise ValueError(
                f"pass either 'links' or the per-dimension keywords, not both; got 'links' and "
                f"{', '.join(repr(d.value) for d in keywords)}"
            )
        if links is None:
            keywords.setdefault(LinkDimension.SELECTION, DEFAULT_GROUP)
            links = keywords

        normalised: dict[str, LinkValue] = {}
        for raw_key, raw_value in links.items():
            key = _v.validate_dimension_key(raw_key)
            normalised[key] = _normalise_link_value(key, raw_value)
        if _SELECTION not in normalised:
            raise ValueError(
                "links must include the required 'selection' dimension "
                "(the format mandates it on every window)"
            )
        normalised.setdefault(_TIME, GLOBAL_GROUP_NAME)

        return cls(
            id=id,
            view_direction=view_direction,
            _links=tuple(sorted(normalised.items(), key=lambda item: item[0])),
            name=name,
            size=size,
            render_mode=render_mode,
        )

    # ---- introspection ---------------------------------------------------

    @property
    def links(self) -> dict[str, LinkValue]:
        """Fresh dict ``{dimension: link_value}`` in ``LinkDimension`` order.
        Mutations to the returned dict do not affect the window. A value is
        the bare group name, or a ``Link`` when the link carries an offset.
        """
        return dict(_in_dimension_order(self._links))

    @property
    def selection(self) -> str:
        """Group name linked on ``LinkDimension.SELECTION``.

        Raises ``KeyError`` if a malformed window somehow lacks the selection
        link (impossible for objects produced via :meth:`create`).
        """
        for dim, value in self._links:
            if dim == _SELECTION:
                return _link_target(value)
        raise KeyError("selection link is missing on this window")

    def linked_to(
        self,
        group: str | Group,
        *,
        dim: LinkDimension | str = LinkDimension.SELECTION,
    ) -> bool:
        """Whether this window is linked to the given group on the given
        dimension. Any spelling of :data:`GLOBAL_GROUP_NAME` names the
        reserved group."""
        target = group.name if isinstance(group, Group) else group
        if _v.names_global_group(target):
            target = GLOBAL_GROUP_NAME
        dim_key = _v.validate_dimension_key(dim)
        for d, value in self._links:
            if d == dim_key:
                return _link_target(value) == target
        return False

    # ---- transformations -------------------------------------------------

    def with_link(
        self,
        dimension: LinkDimension | str,
        link: LinkLike,
    ) -> LayoutWindow:
        """Return a copy with the given dimension linked to the given group."""
        dim_key = _v.validate_dimension_key(dimension)
        new_links = dict(self._links)
        new_links[dim_key] = _normalise_link_value(dim_key, link)
        return replace(self, _links=tuple(sorted(new_links.items(), key=lambda item: item[0])))

    def without_link(self, dimension: LinkDimension | str) -> LayoutWindow:
        """Return a copy without the link on ``dimension``, offset included;
        a window not linked there comes back equal. What an unlinked window
        shows is described at :meth:`MxNWindowSelector.unlink`.

        Raises ``ValueError`` for ``selection`` and ``time``, which every
        window links. A window does not know the document's groups: a group
        without ``select_all`` that loses its last link here keeps its
        entry, and the editor loads it as an empty group. On a document,
        unlink through :meth:`MxNWindowSelector.unlink`, which drops that
        entry.
        """
        dim_key = _v.validate_unlinkable_dimension(dimension)
        return replace(self, _links=tuple(item for item in self._links if item[0] != dim_key))

    def with_render_mode(
        self,
        mode: RenderMode | str,
        *,
        view_direction: ViewDirection | str | None = None,
    ) -> LayoutWindow:
        """Return a copy that renders ``mode`` and looks from
        ``view_direction``, or from its current direction when that is
        ``None``. Passing both turns a 2D window into a ``free`` 3D view, or
        a ``free`` one into a 2D window, in one step.

        The links stay as they are: a 3D window's links on slice, crosshair,
        windowing and lut have no effect until it renders 2D again.

        Raises ``ValueError`` if the copy would be ``free`` in 2D, so a
        ``free`` window turned 2D needs a ``view_direction``. A ``free``
        window shares an orientation group only with other ``free`` windows;
        that rule spans windows and :meth:`MxNLayoutDocument.validate`
        checks it, so change or unlink the orientation link along with the
        render mode where needed.
        """
        new_mode = _coerce_render_mode(mode)
        new_view = self.view_direction if view_direction is None else _coerce_view_direction(view_direction)
        _v.validate_view_for_render_mode(self.id, new_view, new_mode)
        return replace(self, render_mode=new_mode, view_direction=new_view)

    def with_id(self, new_id: str) -> LayoutWindow:
        """Return a copy with a new id.

        WARNING: ids are routing identities; renaming an id that has
        already been served via REST or saved to a session breaks every
        cached reference (persisted session state, REST URL bookmarks,
        per-renderer DataNode property context keys). Safe on in-memory
        documents that have not yet been published.
        """
        _v.validate_window_id(new_id)
        return replace(self, id=new_id)

    def with_name(self, new_name: str | None) -> LayoutWindow:
        """Return a copy with a new display name (None to clear it).

        Free of the caveats on :meth:`with_id` -- ``name`` is pure metadata.
        """
        _v.validate_window_name(new_name)
        return replace(self, name=new_name)

    # ---- repr -----------------------------------------------------------

    def __repr__(self) -> str:
        from ._repr import window_repr

        return window_repr(self)

    def _repr_html_(self) -> str:
        from ._repr import window_html

        return window_html(self)


# --------------------------------------------------------------------------- #
# Split
# --------------------------------------------------------------------------- #


SplitOrientation = Literal["horizontal", "vertical"]


@dataclass(frozen=True)
class Split:
    """An interior splitter dividing its area among children. Maps to QSplitter."""

    orientation: SplitOrientation
    children: tuple[Union["Split", LayoutWindow], ...]
    size: int = 1

    def __post_init__(self) -> None:
        if self.orientation not in ("horizontal", "vertical"):
            raise ValueError(
                f"orientation must be 'horizontal' or 'vertical', got {self.orientation!r}"
            )
        if not isinstance(self.children, tuple):
            object.__setattr__(self, "children", tuple(self.children))
        if not self.children:
            raise ValueError("split.children must contain at least one node (schema minItems: 1)")
        for child in self.children:
            if not isinstance(child, (Split, LayoutWindow)):
                raise ValueError(
                    f"split children must be Split or LayoutWindow, got {type(child).__name__}"
                )
        _v.validate_size(self.size)

    # ---- vararg builders -------------------------------------------------

    @classmethod
    def horizontal(
        cls,
        *children: "Split | LayoutWindow",
        size: int = 1,
    ) -> Split:
        """Build a left-to-right split from a vararg of child nodes."""
        return cls(orientation="horizontal", children=tuple(children), size=size)

    @classmethod
    def vertical(
        cls,
        *children: "Split | LayoutWindow",
        size: int = 1,
    ) -> Split:
        """Build a top-to-bottom split from a vararg of child nodes."""
        return cls(orientation="vertical", children=tuple(children), size=size)

    # ---- tree iteration (pre-order) -------------------------------------

    def windows(self) -> Iterator[LayoutWindow]:
        """Pre-order iterator over the leaf windows."""
        for child in self.children:
            if isinstance(child, LayoutWindow):
                yield child
            else:
                yield from child.windows()

    def window_ids(self) -> list[str]:
        """Pre-order list of window ids (routing identities)."""
        return [w.id for w in self.windows()]

    def splits(self) -> Iterator[Split]:
        """Pre-order iterator over the interior splits, including ``self``."""
        yield self
        for child in self.children:
            if isinstance(child, Split):
                yield from child.splits()

    def find_window(self, id: str) -> LayoutWindow | None:
        """Return the leaf window with the given id, or ``None`` if no
        such window exists in this subtree.
        """
        for window in self.windows():
            if window.id == id:
                return window
        return None

    # ---- selector entry point -------------------------------------------

    @property
    def select_windows(self) -> "MxNWindowSelector[Split]":
        """Entry point for the fluent
        :class:`MxNWindowSelector` filter and bulk-transform API rooted at
        this subtree.
        """
        from ._selector import MxNWindowSelector

        return MxNWindowSelector(self)

    # ---- repr -----------------------------------------------------------

    def __repr__(self) -> str:
        from ._repr import split_repr

        return split_repr(self)

    def _repr_html_(self) -> str:
        from ._repr import split_html

        return split_html(self)


# --------------------------------------------------------------------------- #
# MxNLayoutDocument
# --------------------------------------------------------------------------- #


def _referenced_groups(root: Split) -> dict[str, bool]:
    """The groups the windows' links name, in pre-order of first reference,
    each mapped to whether a selection link names it. The reserved group
    takes no entry in a document's groups and is left out."""
    referenced: dict[str, bool] = {}
    for window in root.windows():
        for dim, value in window._links:
            target = _link_target(value)
            if _v.names_global_group(target):
                continue
            referenced[target] = referenced.get(target, False) or dim == _SELECTION
    return referenced


def _link_only_groups(doc: MxNLayoutDocument) -> frozenset[str]:
    """The groups the editor's loader holds as link-only: an entry without
    ``select_all`` that only navigation links name. Such a group exists only
    while a window links it."""
    named = _referenced_groups(doc.root)
    return frozenset(
        name for name, group in doc._groups if group.select_all is None and named.get(name) is False
    )


def _default_group(name: str, *, named_by_selection: bool) -> Group:
    # The editor keeps a group whose entry has `select_all` after its last
    # link is removed, so a group only navigation links name gets no
    # `select_all` and stays link-only, as the editor writes it.
    return Group(name, select_all=True) if named_by_selection else Group(name)


def _materialise_groups(
    root: Split,
    raw: Mapping[str, Group] | Iterable[Group] | None,
) -> tuple[tuple[str, Group], ...]:
    """Resolve ``MxNLayoutDocument.create``'s ``groups`` argument to the
    sorted-tuple storage shape, validating consistency.

    ``None`` -> auto-materialise an entry for every group any window's links
    name (see ``_default_group``).
    """
    if raw is None:
        return tuple(
            sorted(
                (name, _default_group(name, named_by_selection=by_selection))
                for name, by_selection in _referenced_groups(root).items()
            )
        )

    # `str` / `bytes` are technically `Iterable`, but iterating them
    # yields characters and produces a confusing downstream error.
    # Reject early.
    if isinstance(raw, (str, bytes)):
        raise ValueError(
            f"groups must be Mapping[str, Group], Iterable[Group], or None; "
            f"got {type(raw).__name__}"
        )

    if isinstance(raw, Mapping):
        materialised = {}
        for key, group in raw.items():
            if not isinstance(group, Group):
                raise ValueError(
                    f"groups[{key!r}] must be a Group, got {type(group).__name__}"
                )
            if key != group.name:
                raise ValueError(
                    f"groups key {key!r} does not match Group.name {group.name!r}"
                )
            _v.validate_group_name(key)
            materialised[key] = group
        return tuple(sorted(materialised.items()))

    if isinstance(raw, Iterable):
        materialised = {}
        for group in raw:
            if not isinstance(group, Group):
                raise ValueError(
                    f"groups iterable must yield Group instances, got {type(group).__name__}"
                )
            _v.validate_group_name(group.name)
            if group.name in materialised:
                raise ValueError(f"duplicate group name {group.name!r} in iterable")
            materialised[group.name] = group
        return tuple(sorted(materialised.items()))

    raise ValueError(
        f"groups must be Mapping[str, Group], Iterable[Group], or None; "
        f"got {type(raw).__name__}"
    )


def _validate_window(window: LayoutWindow) -> None:
    """Every rule a single window has to meet."""
    _v.validate_window_id(window.id)
    _v.validate_window_name(window.name)
    _v.validate_size(window.size)
    if not isinstance(window.view_direction, ViewDirection):
        raise ValueError(f"window {window.id!r}: view_direction must be a ViewDirection")
    if not isinstance(window.render_mode, RenderMode):
        raise ValueError(f"window {window.id!r}: render_mode must be a RenderMode")
    _v.validate_view_for_render_mode(window.id, window.view_direction, window.render_mode)
    dimensions = set()
    for dim, value in window._links:
        try:
            key = _v.validate_dimension_key(dim)
            _normalise_link_value(key, value)
        except ValueError as error:
            raise ValueError(f"window {window.id!r}: {error}") from error
        dimensions.add(key)
    if _SELECTION not in dimensions:
        raise ValueError(f"window {window.id!r} is missing the required 'links.selection'")
    if _TIME not in dimensions:
        raise ValueError(
            f"window {window.id!r} is missing the required 'links.time'; every window "
            f"follows the application's time, linked as time: {GLOBAL_GROUP_NAME!r}"
        )


def _validate_orientation_groups(root: Split) -> None:
    """The members of an orientation group share one view direction, so a
    ``free`` window, whose rotation only a 3D camera has, shares an
    orientation group only with other ``free`` windows."""
    members: dict[str, list[LayoutWindow]] = {}
    for window in root.windows():
        for dim, value in window._links:
            if dim == _ORIENTATION:
                members.setdefault(_link_target(value), []).append(window)
    for group, windows in members.items():
        free = next((w for w in windows if w.view_direction is ViewDirection.FREE), None)
        if free is None:
            continue
        two_d = next((w for w in windows if w.render_mode is RenderMode.TWO_D), None)
        if two_d is not None:
            raise ValueError(
                f"window {free.id!r} has view_direction 'free' and window {two_d.id!r} renders "
                f"2D, but both link orientation group {group!r}; a 2D window cannot follow a "
                f"freely rotated 3D view"
            )
        standard = next((w for w in windows if w.view_direction is not ViewDirection.FREE), None)
        if standard is not None:
            raise ValueError(
                f"window {free.id!r} has view_direction 'free' and window {standard.id!r} has "
                f"{standard.view_direction.value!r}, but both link orientation group {group!r}; "
                f"the members of an orientation group share one view direction"
            )


@dataclass(frozen=True)
class MxNLayoutDocument:
    """A complete MxN layout document. In-memory documents are always
    strict: ``groups`` covers every group any window references, except the
    reserved group, which is never one of them.
    """

    root: Split
    name: str | None = None
    _groups: tuple[tuple[str, Group], ...] = ()

    def __post_init__(self) -> None:
        if not isinstance(self.root, Split):
            raise ValueError(
                f"root must be a Split, got {type(self.root).__name__}"
            )
        if not isinstance(self._groups, tuple):
            object.__setattr__(self, "_groups", tuple(self._groups))

    # ---- friendly construction -------------------------------------------

    @classmethod
    def create(
        cls,
        root: Split,
        *,
        name: str | None = None,
        groups: Mapping[str, Group] | Iterable[Group] | None = None,
    ) -> MxNLayoutDocument:
        """Primary constructor. Always materialises a strict-mode document.

        Args:
            root: Tree root. Always a Split (matches schema).
            name: Optional preset display label.
            groups: Group registry. ``Mapping[str, Group]`` (key must equal
                ``Group.name``), ``Iterable[Group]`` (uniqueness enforced),
                or ``None`` to auto-materialise: every group a window's
                links name becomes a ``Group``, with ``select_all=True``
                when a selection link names it and without ``select_all``
                when only navigation links do.
        """
        if name is not None and (not isinstance(name, str) or len(name) < 1):
            raise ValueError("document name must be a non-empty string when set; pass None to omit")
        groups_storage = _materialise_groups(root, groups)
        doc = cls(root=root, name=name, _groups=groups_storage)
        doc.validate()
        return doc

    # ---- introspection ---------------------------------------------------

    @property
    def version(self) -> str:
        """The layout version the document is written as:
        :data:`LAYOUT_VERSION`, whatever version it was read from."""
        return LAYOUT_VERSION

    @property
    def groups(self) -> Mapping[str, Group]:
        """Read-only ``Mapping`` view; mutations to the returned object do
        not affect the document.
        """
        return MappingProxyType(dict(self._groups))

    def windows(self) -> Iterator[LayoutWindow]:
        """Pre-order iterator over every leaf window in the document."""
        return self.root.windows()

    def window_ids(self) -> list[str]:
        """Pre-order list of window ids (the routing identities)."""
        return self.root.window_ids()

    def find_window(self, id: str) -> LayoutWindow | None:
        """Return the leaf window with the given id, or ``None`` if the
        document does not contain one.
        """
        return self.root.find_window(id)

    @property
    def select_windows(self) -> "MxNWindowSelector[MxNLayoutDocument]":
        """Entry point for the fluent
        :class:`MxNWindowSelector` filter and bulk-transform API. Selector
        terminals return a fresh :class:`MxNLayoutDocument` (the original
        is left untouched).
        """
        from ._selector import MxNWindowSelector

        return MxNWindowSelector(self)

    # ---- transformations -------------------------------------------------

    def with_default_ids(
        self,
        *,
        editor_name: str = DEFAULT_EDITOR_NAME,
        bare_id_stem: str = "widget",
        start_index: int = 0,
    ) -> MxNLayoutDocument:
        """Re-number all leaves in pre-order to qualified form.

        Produces ``f"{editor_name}__{bare_id_stem}{i}"`` for ``i`` starting
        at ``start_index``. Display names (``.name``) are preserved; only
        ids change.

        WARNING: same caveat as :meth:`LayoutWindow.with_id` -- re-numbering
        an already-published document invalidates persisted references.
        Intended for use on freshly-built or freshly-loaded documents
        prior to PUT.
        """
        if isinstance(start_index, bool) or not isinstance(start_index, int) or start_index < 0:
            raise ValueError(f"start_index must be a non-negative int, got {start_index!r}")

        counter = count(start_index)

        def renumber(node: Split | LayoutWindow) -> Split | LayoutWindow:
            if isinstance(node, LayoutWindow):
                new_id = f"{editor_name}{NAMESPACE_DELIMITER}{bare_id_stem}{next(counter)}"
                _v.validate_window_id(new_id)
                return replace(node, id=new_id)
            new_children = tuple(renumber(c) for c in node.children)
            return replace(node, children=new_children)

        new_root = renumber(self.root)
        assert isinstance(new_root, Split)
        return replace(self, root=new_root)

    # ---- JSON I/O -------------------------------------------------------

    @classmethod
    def from_json(cls, doc: Mapping[str, Any] | str) -> MxNLayoutDocument:
        """Parse a version 3.0 or 2.0 JSON document.

        Accepts either a parsed mapping or a JSON-string. The version is
        checked before anything else. Each version is held to its closed
        schema, except that a ``time``, ``slice`` or ``crosshair`` link may
        name the reserved group in any spelling, as the editor's loader
        allows, and is stored as ``global``. A 2.0 document is upgraded in
        memory (every window gains ``time`` linked to the reserved group)
        and written as 3.0. Lazy-mode
        input (no top-level ``groups``) is materialised to strict eagerly
        during parse -- the in-memory document never represents lazy state.
        """
        if isinstance(doc, str):
            try:
                doc = json.loads(doc)
            except json.JSONDecodeError as exc:
                raise ValueError(f"document is not valid JSON: {exc}") from exc
        if not isinstance(doc, Mapping):
            raise ValueError(
                f"document must be a Mapping or JSON string, got {type(doc).__name__}"
            )

        version = doc.get("version")
        if not isinstance(version, str):
            raise ValueError("document is missing a 'version' string field")
        _v.validate_layout_version(version)
        shape = _INPUT_SHAPES[version]

        # The raw shape is checked before any object is built, so that the
        # defaults of `LayoutWindow.create` cannot repair a refused input.
        _check_keys(doc, _TOP_LEVEL_KEYS, "document")
        if "root" not in doc:
            raise ValueError("document is missing the required 'root' field")
        root = _split_from_json(doc["root"], shape)

        if "groups" in doc:
            groups = _groups_from_json(doc["groups"], shape)
        else:
            groups = _materialise_groups(root, None)

        name = doc.get("name")
        if "name" in doc and (not isinstance(name, str) or len(name) < 1):
            raise ValueError("'name' must be a non-empty string when present")

        instance = cls(root=root, name=name, _groups=groups)
        instance.validate()
        return instance

    def to_json(self) -> dict[str, Any]:
        """Emit a strict-mode 3.0 JSON document with stable key ordering.

        Runs :meth:`validate` first, so a document the editor's loader would
        refuse is never written, except for window ids without the loading
        editor's prefix, which only that editor can check.

        Key order:
        - top-level: ``version``, ``name?``, ``groups``, ``root``
        - per window: ``type``, ``id``, ``name?``, ``view_direction``,
          ``render_mode?`` (only 3D), ``links``, ``size``
        - per split: ``type``, ``orientation``, ``children``, ``size?``
        - links in ``LinkDimension`` order
        ``size`` on the document root is always omitted (no parent splitter).
        """
        self.validate()
        out: dict[str, Any] = {"version": LAYOUT_VERSION}
        if self.name is not None:
            out["name"] = self.name
        out["groups"] = {name: _group_to_json(g) for name, g in self._groups}
        out["root"] = _split_to_json(self.root, is_root=True)
        return out

    # ---- validation -----------------------------------------------------

    def validate(self) -> None:
        """Check every rule for which the editor's loader refuses a
        document, except the window-id prefix.

        The loader also refuses window ids that do not start with its own
        editor name and ``__``; the DSL knows no editor and leaves that check
        to it.

        Raises ``ValueError`` with a message that names the offending
        element. Runs on construction through :meth:`create` and
        :meth:`from_json` and again in :meth:`to_json`, which catches what a
        selector update or direct dataclass init put together.
        """
        seen_ids: set[str] = set()
        for window in self.root.windows():
            _validate_window(window)
            if window.id in seen_ids:
                raise ValueError(f"duplicate window id {window.id!r} in document")
            seen_ids.add(window.id)

        group_names: set[str] = set()
        for key, group in self._groups:
            _v.validate_group_name(key)
            if not isinstance(group, Group) or group.name != key:
                raise ValueError(f"groups[{key!r}] must be a Group named {key!r}")
            _v.validate_group_entry(key, group.select_all, group.color, group.display_name)
            group_names.add(key)

        for window in self.root.windows():
            for dim, value in window._links:
                target = _link_target(value)
                if not _v.names_global_group(target) and target not in group_names:
                    raise ValueError(
                        f"window {window.id!r} links {dim!r} to unknown group {target!r}; "
                        f"declare it in groups or rely on auto-materialisation"
                    )

        _validate_orientation_groups(self.root)

    # ---- repr -----------------------------------------------------------

    def __repr__(self) -> str:
        from ._repr import document_repr

        return document_repr(self)

    def _repr_html_(self) -> str:
        from ._repr import document_html

        return document_html(self)


# --------------------------------------------------------------------------- #
# JSON helpers (free functions to keep parse/emit local to the model module)
# --------------------------------------------------------------------------- #


@dataclass(frozen=True)
class _InputShape:
    """What a document of one version may contain beyond the common parts."""

    is_v3: bool
    window_keys: frozenset[str]
    group_entry_keys: frozenset[str]


_TOP_LEVEL_KEYS = frozenset({"version", "name", "groups", "root"})
_SPLIT_KEYS = frozenset({"type", "orientation", "size", "children"})
_LINK_OBJECT_KEYS = frozenset({"target", "offset"})
_V2_WINDOW_KEYS = frozenset({"type", "id", "name", "size", "view_direction", "links"})
_INPUT_SHAPES = {
    "2.0": _InputShape(
        is_v3=False,
        window_keys=_V2_WINDOW_KEYS,
        group_entry_keys=frozenset({"select_all"}),
    ),
    "3.0": _InputShape(
        is_v3=True,
        window_keys=_V2_WINDOW_KEYS | {"render_mode"},
        group_entry_keys=frozenset({"select_all", "color", "name"}),
    ),
}


def _check_keys(node: Mapping[str, Any], allowed: frozenset[str], where: str) -> None:
    for key in node:
        if key not in allowed:
            raise ValueError(f"{where} has unknown key {key!r}")


def _node_from_json(node: Any, shape: _InputShape) -> Split | LayoutWindow:
    if not isinstance(node, Mapping):
        raise ValueError(f"node must be an object, got {type(node).__name__}")
    node_type = node.get("type")
    if node_type == "split":
        return _split_from_json(node, shape)
    if node_type == "window":
        return _window_from_json(node, shape)
    raise ValueError(f"unknown node type {node_type!r}; expected 'split' or 'window'")


def _split_from_json(node: Any, shape: _InputShape) -> Split:
    if not isinstance(node, Mapping):
        raise ValueError(f"split must be an object, got {type(node).__name__}")
    if node.get("type") != "split":
        raise ValueError(
            f"split node must have type='split', got type={node.get('type')!r}"
        )
    _check_keys(node, _SPLIT_KEYS, "split")
    orientation = node.get("orientation")
    if orientation not in ("horizontal", "vertical"):
        raise ValueError(
            f"split orientation must be 'horizontal' or 'vertical', got {orientation!r}"
        )
    raw_children = node.get("children")
    if not isinstance(raw_children, list) or not raw_children:
        raise ValueError("split must declare a non-empty 'children' array")
    children = tuple(_node_from_json(c, shape) for c in raw_children)
    size = node.get("size", 1)
    return Split(orientation=orientation, children=children, size=size)


def _links_from_json(window_id: str, raw_links: Mapping[str, Any], shape: _InputShape) -> dict[str, Any]:
    if not shape.is_v3:
        for key in raw_links:
            # The DSL of v2026.06 wrote such keys into 2.0 files. Relabelling
            # a file as 3.0 would switch on a link the editor ignores in 2.0,
            # so the message asks for deleting it instead.
            if key != _SELECTION:
                raise ValueError(
                    f"window {window_id!r}: a version '2.0' document links only 'selection', and "
                    f"the editor ignores 'links.{key}' in it; delete the link, and its group's "
                    f"entry if no other link names it"
                )
        if not isinstance(raw_links.get(_SELECTION), str):
            raise ValueError(
                f"window {window_id!r}: 'links.selection' of a version '2.0' document must be a "
                f"group-name string"
            )
        return dict(raw_links)

    parsed: dict[str, Any] = {}
    for key, raw in raw_links.items():
        try:
            _v.validate_dimension_key(key)
        except ValueError as error:
            raise ValueError(f"window {window_id!r}: {error}") from error
        if isinstance(raw, str):
            parsed[key] = raw
            continue
        if not isinstance(raw, Mapping):
            raise ValueError(
                f"window {window_id!r}: 'links.{key}' is neither a group-name string nor a link object"
            )
        for modifier in raw:
            if modifier not in _LINK_OBJECT_KEYS:
                raise ValueError(
                    f"window {window_id!r} has unknown modifier {modifier!r} on 'links.{key}'"
                )
        if "target" not in raw:
            raise ValueError(f"window {window_id!r}: 'links.{key}' object has no 'target'")
        if "offset" in raw and raw["offset"] is None:
            raise ValueError(f"window {window_id!r}: 'links.{key}' offset must not be null")
        parsed[key] = Link(raw["target"], raw.get("offset"))
    if _TIME not in parsed:
        raise ValueError(
            f"window {window_id!r} is missing the required 'links.time'; every window follows "
            f"the application's time, written as \"time\": {GLOBAL_GROUP_NAME!r}"
        )
    return parsed


def _window_from_json(node: Mapping[str, Any], shape: _InputShape) -> LayoutWindow:
    raw_id = node.get("id")
    if not isinstance(raw_id, str):
        raise ValueError("window must declare a string 'id'")
    if not shape.is_v3 and "render_mode" in node:
        raise ValueError(
            f"window {raw_id!r} has a 'render_mode', which requires a version '3.0' document"
        )
    _check_keys(node, shape.window_keys, f"window {raw_id!r}")
    raw_view = node.get("view_direction")
    if not isinstance(raw_view, str):
        raise ValueError(f"window {raw_id!r} must declare a string 'view_direction'")
    if not shape.is_v3 and raw_view == ViewDirection.FREE.value:
        raise ValueError(
            f"window {raw_id!r} has view_direction 'free', which requires a version '3.0' document"
        )
    for key in ("name", "render_mode"):
        if key in node and not isinstance(node[key], str):
            raise ValueError(f"window {raw_id!r}: {key!r} must be a string when present")
    raw_links = node.get("links")
    if not isinstance(raw_links, Mapping):
        raise ValueError(f"window {raw_id!r} must declare a 'links' object")
    links = _links_from_json(raw_id, raw_links, shape)
    try:
        return LayoutWindow.create(
            id=raw_id,
            view_direction=raw_view,
            name=node.get("name"),
            render_mode=node.get("render_mode", RenderMode.TWO_D),
            links=links,
            size=node.get("size", 1),
        )
    except ValueError as error:
        if f"window {raw_id!r}" in str(error):
            raise
        raise ValueError(f"window {raw_id!r}: {error}") from error


def _groups_from_json(raw_groups: Any, shape: _InputShape) -> tuple[tuple[str, Group], ...]:
    if not isinstance(raw_groups, Mapping):
        raise ValueError("'groups' must be an object/Mapping")
    parsed: dict[str, Group] = {}
    for key, entry in raw_groups.items():
        _v.validate_group_name(key)
        if not isinstance(entry, Mapping):
            raise ValueError(
                f"groups[{key!r}] must be an object, got {type(entry).__name__}"
            )
        _check_keys(entry, shape.group_entry_keys, f"groups[{key!r}]")
        for field, value in entry.items():
            # `None` stands for an absent key in `Group`, so an explicit null
            # would otherwise pass as absent.
            if value is None:
                raise ValueError(f"groups[{key!r}].{field} must not be null; omit it instead")
        group = Group(
            name=key,
            select_all=entry.get("select_all"),
            color=entry.get("color"),
            display_name=entry.get("name"),
        )
        _v.validate_group_entry(key, group.select_all, group.color, group.display_name)
        parsed[key] = group
    return tuple(sorted(parsed.items()))


def _group_to_json(group: Group) -> dict[str, Any]:
    out: dict[str, Any] = {}
    if group.select_all is not None:
        out["select_all"] = group.select_all
    if group.color is not None:
        out["color"] = group.color
    if group.display_name is not None:
        out["name"] = group.display_name
    return out


def _split_to_json(split: Split, *, is_root: bool) -> dict[str, Any]:
    out: dict[str, Any] = {
        "type": "split",
        "orientation": split.orientation,
        "children": [_node_to_json(c) for c in split.children],
    }
    if not is_root:
        out["size"] = split.size
    return out


def _node_to_json(node: Split | LayoutWindow) -> dict[str, Any]:
    if isinstance(node, Split):
        return _split_to_json(node, is_root=False)
    return _window_to_json(node)


def _link_to_json(dimension: str, value: LinkValue) -> str | dict[str, Any]:
    canonical = _normalise_link_value(dimension, value)
    if isinstance(canonical, str):
        return canonical
    offset = canonical.offset
    return {"target": canonical.group, "offset": list(offset) if isinstance(offset, tuple) else offset}


def _window_to_json(window: LayoutWindow) -> dict[str, Any]:
    out: dict[str, Any] = {"type": "window", "id": window.id}
    if window.name is not None:
        out["name"] = window.name
    out["view_direction"] = window.view_direction.value
    if window.render_mode is RenderMode.THREE_D:
        out["render_mode"] = window.render_mode.value
    out["links"] = {
        dim: _link_to_json(dim, value) for dim, value in _in_dimension_order(window._links)
    }
    out["size"] = window.size
    return out
