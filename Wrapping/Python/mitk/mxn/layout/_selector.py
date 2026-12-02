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

"""``MxNWindowSelector`` -- pandas-style filter + bulk transform over a layout tree.

A selector is bound to a *source* tree (``MxNLayoutDocument`` or ``Split``).
Filters return a new selector; terminals return either a value (read) or a
new instance of the source type (update). All immutable -- the source tree
is never mutated.

The selector is local-only: it knows nothing about HTTP, transports, or
workbench state. It operates on layout *documents* as values.
"""

from __future__ import annotations

from collections.abc import Callable, Iterable, Iterator
from dataclasses import replace
from typing import Generic, TypeVar, Union

from . import _validation as _v
from ._model import (
    Group,
    LayoutWindow,
    LinkLike,
    MxNLayoutDocument,
    Split,
    _coerce_render_mode,
    _default_group,
    _link_only_groups,
    _link_target,
    _normalise_link_value,
    _referenced_groups,
)
from ._vocabulary import LinkDimension, RenderMode, ViewDirection


_Source = TypeVar("_Source", MxNLayoutDocument, Split)


def _coerce_view_direction(value: ViewDirection | str) -> ViewDirection:
    if isinstance(value, ViewDirection):
        return value
    if isinstance(value, str):
        return ViewDirection(value)
    raise ValueError(f"view direction must be ViewDirection or str, got {type(value).__name__}")


def _root_of(source: _Source) -> Split:
    return source.root if isinstance(source, MxNLayoutDocument) else source


def _rewrap(source: _Source, new_root: Split) -> _Source:
    """Rebuild the source with a new root, preserving document metadata."""
    if isinstance(source, MxNLayoutDocument):
        return replace(source, root=new_root)  # type: ignore[return-value]
    return new_root  # type: ignore[return-value]


def _rewrite_tree(
    node: Split | LayoutWindow,
    transform: Callable[[LayoutWindow], LayoutWindow],
    keep: Callable[[LayoutWindow], bool],
) -> Split | LayoutWindow:
    """Walk the tree and replace each leaf for which ``keep`` returns True
    with ``transform(leaf)``; pass through other leaves. Splits are
    rebuilt structurally (size/orientation preserved).
    """
    if isinstance(node, LayoutWindow):
        return transform(node) if keep(node) else node
    new_children = tuple(_rewrite_tree(c, transform, keep) for c in node.children)
    if new_children == node.children:
        return node
    return replace(node, children=new_children)


def _ensure_group(source: _Source, group_name: str, *, named_by_selection: bool) -> _Source:
    """When the source is a document and ``group_name`` is new to it, give
    it the entry ``groups=None`` would materialise. On ``Split`` sources
    this is a no-op (groups live on the document). The reserved group never
    takes an entry.
    """
    if not isinstance(source, MxNLayoutDocument) or _v.names_global_group(group_name):
        return source
    if group_name in source.groups:
        return source
    new_groups = dict(source.groups)
    new_groups[group_name] = _default_group(group_name, named_by_selection=named_by_selection)
    new_storage = tuple(sorted(new_groups.items()))
    return replace(source, _groups=new_storage)  # type: ignore[return-value]


def _keep_group_roles(before: _Source, after: _Source) -> _Source:
    """``after`` with the group entries the editor holds after it loaded
    ``before`` and made the same edit. The editor fixes a group's role at
    load: it registers a group a selection link names, keeps it registered
    when its last selection link moves away, and writes ``select_all`` for
    it, so an entry without ``select_all`` gets it when a selection link
    starts or stops naming its group. It drops a link-only group with its
    last link, so the entry of a group that was link-only in ``before`` and
    that no link of ``after`` names goes. A ``Split`` has no groups."""
    if not isinstance(before, MxNLayoutDocument) or not isinstance(after, MxNLayoutDocument):
        return after
    link_only_before = _link_only_groups(before)
    named_before = _referenced_groups(before.root)
    named_after = _referenced_groups(after.root)
    entries = []
    for name, group in after._groups:
        if name in link_only_before and name not in named_after:
            continue
        by_selection_before = named_before.get(name) is True
        by_selection_after = named_after.get(name) is True
        if group.select_all is None and by_selection_before != by_selection_after:
            group = replace(group, select_all=True)
        entries.append((name, group))
    return replace(after, _groups=tuple(entries))  # type: ignore[return-value]


class MxNWindowSelector(Generic[_Source]):
    """Filter + bulk-transform over a tree's windows.

    Each filter call returns a new selector; each terminal call returns
    a value (read) or a new ``T`` (update). All operations are immutable.
    """

    __slots__ = ("_source", "_predicate")

    def __init__(
        self,
        source: _Source,
        predicate: Callable[[LayoutWindow], bool] | None = None,
    ) -> None:
        self._source = source
        self._predicate: Callable[[LayoutWindow], bool] = predicate or (lambda _w: True)

    # ---- internals ------------------------------------------------------

    def _and(
        self, extra: Callable[[LayoutWindow], bool]
    ) -> "MxNWindowSelector[_Source]":
        prior = self._predicate
        return MxNWindowSelector(self._source, lambda w: prior(w) and extra(w))

    def _selected_windows(self) -> list[LayoutWindow]:
        return [w for w in _root_of(self._source).windows() if self._predicate(w)]

    # ---- filtering ------------------------------------------------------

    def where(
        self,
        *,
        view_direction: ViewDirection | str | None = None,
        ids: Iterable[str] | None = None,
        display_names: Iterable[str | None] | None = None,
        predicate: Callable[[LayoutWindow], bool] | None = None,
        group: str | Group | None = None,
        dim: LinkDimension | str = LinkDimension.SELECTION,
    ) -> "MxNWindowSelector[_Source]":
        """Compose multiple filter predicates AND-style.

        All keyword arguments are optional; the resulting selector keeps
        only windows that satisfy every supplied predicate.
        """
        result: MxNWindowSelector[_Source] = self
        if view_direction is not None:
            target_view = _coerce_view_direction(view_direction)
            result = result._and(lambda w, v=target_view: w.view_direction == v)
        if ids is not None:
            id_set = set(ids)
            result = result._and(lambda w, s=id_set: w.id in s)
        if display_names is not None:
            name_set = set(display_names)
            result = result._and(lambda w, s=name_set: w.name in s)
        if group is not None:
            target_group = group.name if isinstance(group, Group) else group
            dim_key = _v.validate_dimension_key(dim)
            result = result._and(
                lambda w, g=target_group, d=dim_key: w.linked_to(g, dim=d)
            )
        if predicate is not None:
            result = result._and(predicate)
        return result

    def by_id(self, *ids: str) -> "MxNWindowSelector[_Source]":
        """Keep only windows whose ids match any of ``ids``."""
        return self.where(ids=ids)

    def by_display_name(
        self, *names: str | None
    ) -> "MxNWindowSelector[_Source]":
        """Keep only windows whose display names match any of ``names``.

        ``None`` matches windows that have no display label set.
        """
        return self.where(display_names=names)

    def by_view(
        self, *view_directions: ViewDirection | str
    ) -> "MxNWindowSelector[_Source]":
        """Keep only windows in any of the supplied view directions."""
        coerced = [_coerce_view_direction(v) for v in view_directions]
        coerced_set = set(coerced)
        return self._and(lambda w, s=coerced_set: w.view_direction in s)

    # ---- terminals: read ------------------------------------------------

    def to_list(self) -> list[LayoutWindow]:
        return self._selected_windows()

    def ids(self) -> list[str]:
        return [w.id for w in self._selected_windows()]

    def __iter__(self) -> Iterator[LayoutWindow]:
        return iter(self._selected_windows())

    def __len__(self) -> int:
        return len(self._selected_windows())

    # ---- terminals: bulk update ----------------------------------------

    def link_to(
        self,
        link: LinkLike,
        *,
        dim: LinkDimension | str = LinkDimension.SELECTION,
    ) -> _Source:
        """Re-link every selected window to ``link`` on dimension ``dim``.

        ``link`` may carry an offset (``Link``) on slice, zoom and pan, and
        may be the reserved group :data:`GLOBAL_GROUP_NAME` on slice and
        crosshair. On a document source, keeps the groups in step with the
        links, as the editor does: a group name new to the document gets a
        default ``Group`` entry, a group a selection link names gets
        ``select_all`` and keeps it when its last selection link moves away,
        and the entry of a link-only group goes with its last link. A
        declared group without ``select_all`` that no window links becomes
        link-only once only navigation links name it. On a ``Split`` source
        there is no group registry to update.
        """
        dim_key = _v.validate_dimension_key(dim)
        new_value = _normalise_link_value(dim_key, link)

        ids = {w.id for w in self._selected_windows()}

        def transform(window: LayoutWindow) -> LayoutWindow:
            return window.with_link(dim_key, new_value)

        new_root = _rewrite_tree(_root_of(self._source), transform, lambda w: w.id in ids)
        assert isinstance(new_root, Split)
        new_source = _ensure_group(
            _rewrap(self._source, new_root),
            _link_target(new_value),
            named_by_selection=dim_key == LinkDimension.SELECTION.value,
        )
        return _keep_group_roles(self._source, new_source)

    def unlink(self, *, dim: LinkDimension | str) -> _Source:
        """Unlink every selected window on dimension ``dim``, offset
        included; a window not linked on ``dim`` stays as it is.

        Unlinked, a window keeps its own value on orientation, pan, zoom,
        slice and crosshair; on slice and crosshair it then no longer
        follows the application's position, as a link to
        :data:`GLOBAL_GROUP_NAME` does. On windowing and lut it shows the
        data node's own level/window and colormap, which the application's
        controls change. Raises ``ValueError`` for ``selection`` and
        ``time``, which every window links, also when nothing is selected.

        On a document source, the entry of a link-only group goes with its
        last link, as the editor drops such a group. On a ``Split`` source
        there is no group registry to update.
        """
        dim_key = _v.validate_unlinkable_dimension(dim)
        ids = {w.id for w in self._selected_windows()}
        new_root = _rewrite_tree(
            _root_of(self._source), lambda w: w.without_link(dim_key), lambda w: w.id in ids
        )
        assert isinstance(new_root, Split)
        return _keep_group_roles(self._source, _rewrap(self._source, new_root))

    def with_view_direction(self, vd: ViewDirection | str) -> _Source:
        """Give every selected window the view direction ``vd``; ``free``
        only on 3D windows. To turn a 2D window into a ``free`` 3D view in
        one step, use :meth:`with_render_mode`."""
        target = _coerce_view_direction(vd)
        ids = {w.id for w in self._selected_windows()}

        def transform(window: LayoutWindow) -> LayoutWindow:
            _v.validate_view_for_render_mode(window.id, target, window.render_mode)
            return replace(window, view_direction=target)

        new_root = _rewrite_tree(_root_of(self._source), transform, lambda w: w.id in ids)
        assert isinstance(new_root, Split)
        return _rewrap(self._source, new_root)

    def with_render_mode(
        self,
        mode: RenderMode | str,
        *,
        view_direction: ViewDirection | str | None = None,
    ) -> _Source:
        """Turn every selected window into a 3D view, or back into a 2D one,
        as :meth:`LayoutWindow.with_render_mode` does; without
        ``view_direction`` each window keeps its own direction. Raises
        ``ValueError`` for ``free`` in 2D, also when nothing is selected."""
        target_mode = _coerce_render_mode(mode)
        target_view = None if view_direction is None else _coerce_view_direction(view_direction)
        if target_view is ViewDirection.FREE and target_mode is not RenderMode.THREE_D:
            raise ValueError("view_direction 'free' needs render_mode '3d'")
        ids = {w.id for w in self._selected_windows()}
        new_root = _rewrite_tree(
            _root_of(self._source),
            lambda w: w.with_render_mode(target_mode, view_direction=target_view),
            lambda w: w.id in ids,
        )
        assert isinstance(new_root, Split)
        return _rewrap(self._source, new_root)

    def with_display_name(
        self,
        name: Union[str, None, Callable[[LayoutWindow], str | None]],
    ) -> _Source:
        ids = {w.id for w in self._selected_windows()}

        if callable(name):
            fn = name

            def transform(window: LayoutWindow) -> LayoutWindow:
                return window.with_name(fn(window))

        else:
            value: str | None = name

            def transform(window: LayoutWindow) -> LayoutWindow:
                return window.with_name(value)

        new_root = _rewrite_tree(_root_of(self._source), transform, lambda w: w.id in ids)
        assert isinstance(new_root, Split)
        return _rewrap(self._source, new_root)

    def map(
        self, fn: Callable[[LayoutWindow], LayoutWindow]
    ) -> _Source:
        """Escape hatch -- replace each selected window with ``fn(window)``.

        The selector preserves no invariants beyond what
        ``MxNLayoutDocument.create`` enforces on construction; if the
        caller introduces a duplicate id, ``MxNLayoutDocument.validate()``
        catches it on the next ``validate()`` or ``to_json()`` call.
        """
        ids = {w.id for w in self._selected_windows()}
        new_root = _rewrite_tree(_root_of(self._source), fn, lambda w: w.id in ids)
        assert isinstance(new_root, Split)
        return _rewrap(self._source, new_root)
