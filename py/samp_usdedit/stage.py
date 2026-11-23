# Copyright (C) 2026 AlgoX2 Corp
#
# License: Apache
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# Target: samp_usdedit (custom) -- The samp_usdedit sample: carts and visitors edit one USD warehouse through X2
# Source: py/samp_usdedit/stage.py
#

"""The composed stage: the shared layers over the base asset, the fold of
one edit record into its layer, and the view rows that a fold changes.

The stage's root is an in-memory layer whose sublayers are the shared layers,
strongest first, and then the base file.  Each shared layer holds what the edit
events that name it set, so the stage composes to the same result in every
process that reads the same events in the same order.

The view holds one row per USD path, with the value that path composes to.  A
property path carries one attribute the browser draws: an xformOp or the
xformOpOrder of a component or of a prim above it, a visibility, a
displayColor that a shared layer sets on a gprim under a component, or the
x2:owner that names the writer holding a component.  A
component's prim path carries the asset it references, and its presence says
the component exists.  An edit that sets one attribute therefore moves one row.
"""

import bisect
import itertools
import os
import re

from pxr import Gf, Sdf, Tf, Usd, UsdGeom

import record

# The shared layers, strongest first.
LAYERS = ('layout', 'look', 'light')

# The name a shared layer may take, which a layer identifier and usda text carry as is.
LAYER_NAME = re.compile(r'[A-Za-z_]\w{0,31}\Z')


# The most prims a key's path may descend, since every level costs the layer text an
# indent and the stage a spec; the warehouse goes 3 deep.
MAX_DEPTH = 16

# Numbers each Stage of the process, since a layer identifier is unique per process.
_instance = itertools.count()


def type_name(v):
    """V, a prim's type name, or raise ValueError when it is no identifier, which
    usda writes unquoted and then refuses to read back."""
    if not (isinstance(v, str) and Tf.IsValidIdentifier(v)):
        raise ValueError('not a type name: %r' % (v,))
    return v


class Stage:
    """The stage composed from BASE, a USD file, under the shared layers."""

    def __init__(self, base):
        # in-memory layers named beside BASE, so a relative asset path in a shared
        # layer resolves as it does in the base file; nothing saves them
        fmt = Sdf.FileFormat.FindByExtension('usda')
        self.base = base
        self.here = os.path.dirname(os.path.abspath(base))
        self.n = next(_instance)
        self.layer = {name: Sdf.Layer.New(fmt, os.path.join(self.here, '_x2_%d_%s.usda' % (self.n, name)))
                      for name in LAYERS}
        self.root = Sdf.Layer.New(fmt, os.path.join(self.here, '_x2_%d_root.usda' % self.n))
        self.root.subLayerPaths = [self.layer[name].identifier for name in LAYERS] + [base]
        self.stage = Usd.Stage.Open(self.root)
        self.shared = set(self.layer.values())
        # component prims by path, the rows of the view, and their path texts sorted,
        # where the components under a prim are one range
        self.component = {}
        self.sorted = []
        self._scan(Sdf.Path.absoluteRootPath)
        # prim paths a fold changed since the last take_changed, those of them whose
        # subtree recomposed, which may add or remove components, and the property
        # paths whose value alone changed
        self.changed = set()
        self.resynced = set()
        self.valued = set()
        # the row last reported under each key, so a row goes out only when it moves,
        # and the keys with a row, sorted, where the keys of a prim are one range
        self.row = {}
        self.keys = []
        self._notice = Tf.Notice.Register(Usd.Notice.ObjectsChanged, self._on_change, self.stage)

    def _on_change(self, notice, _sender):
        """Note the prim of every path the stage reports changed, and each property
        whose value alone changed."""
        for path in notice.GetResyncedPaths():
            self.changed.add(path.GetPrimPath())
            self.resynced.add(path.GetPrimPath())
        for path in notice.GetChangedInfoOnlyPaths():
            if path.IsPropertyPath():
                self.valued.add(path)
            else:
                self.changed.add(path.GetPrimPath())

    def _scan(self, path):
        """Index the components at and under PATH, the way the stage now composes
        them, keeping the paths of those that went away so their rows report it."""
        for comp in self._under(path):
            self.component[comp] = None
        prim = self.stage.GetPrimAtPath(path)
        if prim:
            for p in Usd.PrimRange(prim):
                if Usd.ModelAPI(p).GetKind() == 'component':
                    if p.GetPath() not in self.component:
                        bisect.insort(self.sorted, str(p.GetPath()))
                    self.component[p.GetPath()] = p

    def _under(self, path):
        """The indexed components at and under PATH, found in the sorted path texts,
        where those under PATH run from PATH/ to the text just past it, PATH0."""
        if path == Sdf.Path.absoluteRootPath:
            return list(self.component)
        text = str(path)
        out = [path] if path in self.component else []
        lo = bisect.bisect_left(self.sorted, text + '/')
        hi = bisect.bisect_left(self.sorted, text + '0')
        return out + [Sdf.Path(t) for t in self.sorted[lo:hi]]

    def _near(self, path):
        """The indexed components that a change at PATH may reach: those at and
        under it, and the one that holds it."""
        out = self._under(path)
        p = path.GetParentPath()
        while not p.isEmpty and p != Sdf.Path.absoluteRootPath:
            if p in self.component:
                out.append(p)
            p = p.GetParentPath()
        return out

    def fold(self, layer_name, key, data):
        """Apply one edit of LAYER_NAME: the value text DATA under KEY, or a delete
        of KEY when DATA is None, as fold_value does."""
        self.fold_value(layer_name, key, None if data is None else record.parse_value(data))

    def fold_value(self, layer_name, key, value):
        """Apply one edit of LAYER_NAME: VALUE, a parsed value, under KEY, or a
        delete of KEY when VALUE is None.  Raise ValueError on a key or value that
        names no field this demo edits, or a path deeper than MAX_DEPTH."""
        path_text, field, item = record.parse_key(key)
        path = Sdf.Path(path_text)
        if path.GetPrimPath().pathElementCount > MAX_DEPTH:
            raise ValueError('the path goes deeper than %d prims' % MAX_DEPTH)
        layer = self.layer_for(layer_name)
        with Sdf.ChangeBlock():
            if field == record.SPEC:
                self._fold_spec(layer, path, value)
            elif path.IsPropertyPath():
                self._fold_property(layer, path, field, item, value)
            elif field == 'references':
                self._fold_reference(layer, path, item, value)
            else:
                self._fold_info(layer, path, field, value)
            if value is None:
                self._prune(layer, path.GetParentPath() if field == record.SPEC else path.GetPrimPath())

    def _prune(self, layer, path):
        """Remove the prim spec at PATH, and then each ancestor, while it is an over
        that holds nothing but its specifier.  Such an over changes nothing that
        the stage composes, so a layer whose every key was deleted ends empty."""
        spec = layer.GetPrimAtPath(path)
        while (spec and spec.path != Sdf.Path.absoluteRootPath and spec.specifier == Sdf.SpecifierOver
               and not spec.nameChildren and not spec.properties
               and set(spec.ListInfoKeys()) <= {'specifier'}):
            parent = spec.nameParent or layer.pseudoRoot
            del parent.nameChildren[spec.name]
            spec = parent

    def layer_for(self, name):
        """The shared layer NAME, made on first use for a name outside LAYERS.  An
        added layer is weaker than those of LAYERS and stronger than the base, and
        the added layers sort by name, so every composer orders them alike
        whatever order their first edits came in.  Raise ValueError on a name
        outside LAYER_NAME."""
        if name not in self.layer and not LAYER_NAME.match(name):
            raise ValueError('not a layer name: %r' % name)
        if name not in self.layer:
            fmt = Sdf.FileFormat.FindByExtension('usda')
            layer = Sdf.Layer.New(fmt, os.path.join(self.here, '_x2_%d_%s.usda' % (self.n, name)))
            self.layer[name] = layer
            self.shared.add(layer)
            added = sorted(n for n in self.layer if n not in LAYERS)
            order = list(LAYERS) + added
            self.root.subLayerPaths = [self.layer[n].identifier for n in order] + [self.base]
        return self.layer[name]

    def _fold_spec(self, layer, path, value):
        """Create the prim spec at PATH as VALUE describes, or remove it when VALUE
        is None.  A later edit under a removed prim authors an over again."""
        if value is None:
            spec = layer.GetPrimAtPath(path)
            if spec:
                parent = spec.nameParent or layer.pseudoRoot
                del parent.nameChildren[spec.name]
        else:
            spec = Sdf.CreatePrimInLayer(layer, path)
            spec.specifier = {'def': Sdf.SpecifierDef, 'over': Sdf.SpecifierOver,
                              'class': Sdf.SpecifierClass}[value.get('specifier', 'over')]
            if value.get('typeName'):
                spec.typeName = type_name(value['typeName'])

    def _fold_property(self, layer, path, field, item, value):
        """Set the default or a time sample of the attribute at PATH, or clear it
        when VALUE is None."""
        spec = layer.GetAttributeAtPath(path)
        if value is None:
            if spec and field == 'default':
                spec.ClearDefaultValue()
            elif spec and field == 'timeSamples':
                layer.EraseTimeSample(path, float(item))
            if spec and not spec.HasDefaultValue() and not layer.ListTimeSamplesForPath(path):
                spec.owner.RemoveProperty(spec)
            return
        v = record.to_usd(value)
        # a double too large for a float type narrows to inf, which no browser parses
        if record.narrows(value['type']) and not record.finite(value_json(v)):
            raise ValueError('the value is not finite as %s' % value['type'])
        if not spec:
            prim = Sdf.CreatePrimInLayer(layer, path.GetPrimPath())
            spec = Sdf.AttributeSpec(prim, path.name, Sdf.ValueTypeNames.Find(value['type']))
        if field == 'default':
            spec.default = v
        elif field == 'timeSamples':
            layer.SetTimeSample(path, float(item), v)
        else:
            raise ValueError('attribute field %s is not edited' % field)

    def _fold_reference(self, layer, path, item, value):
        """Prepend the reference ITEM names to the prim at PATH, or drop it when
        VALUE is None.  ITEM is an asset path, with the target prim in angle
        brackets when it is not the asset's default prim.  The items stand in the
        order of their newest set."""
        asset, _, target = item.partition('<')
        ref = Sdf.Reference(asset, Sdf.Path(target.rstrip('>')) if target else Sdf.Path())
        if value is None and not layer.GetPrimAtPath(path):
            return
        spec = Sdf.CreatePrimInLayer(layer, path)
        refs = spec.referenceList
        items = list(refs.prependedItems)
        if ref in items:
            items.remove(ref)
        if value is not None:
            items.append(ref)
        if items:
            refs.prependedItems = items
        else:
            refs.ClearEdits()

    def _fold_info(self, layer, path, field, value):
        """Set the metadata FIELD of the prim at PATH, such as active or kind, or
        clear it when VALUE is None.  A delete leaves a spec the layer lacks absent."""
        if value is None:
            spec = layer.GetPrimAtPath(path)
            if spec:
                spec.ClearInfo(field)
        else:
            v = record.to_usd(value)
            Sdf.CreatePrimInLayer(layer, path).SetInfo(field, type_name(v) if field == 'typeName' else v)

    def reset(self):
        """Clear every shared layer, so the stage composes to the base asset alone."""
        with Sdf.ChangeBlock():
            for layer in self.layer.values():
                layer.Clear()

    def holder(self, path):
        """The component at or above PATH, a prim or property path, and the writer
        that holds it, '' when it names none; (None, '') when PATH is in no component."""
        p = Sdf.Path(path).GetPrimPath()
        while not p.isEmpty and p != Sdf.Path.absoluteRootPath and p not in self.component:
            p = p.GetParentPath()
        prim = self.component.get(p) if not p.isEmpty else None
        if not prim:
            return None, ''
        owner = prim.GetAttribute(record.OWNER)
        return p, (owner.Get() or '') if owner else ''

    def take_changed(self):
        """The (key, row) of each view row that the folds since the last call moved,
        sorted by key, with row None for a key that is gone.  A change at a prim may
        reach the components under it and the component that holds it, and of the
        rows those components hold only one that differs from the one last reported
        is returned."""
        changed, valued = self.changed, self.valued
        self._settle()
        cand = set()
        for path in changed:
            cand.update(self._near(path))
        # a value edit inside one component moves that property's row alone, which
        # one read gives; any other change rebuilds every row of the components near it
        own = {}
        for path in valued:
            comp = self._sole(path.GetPrimPath())
            if comp is None:
                cand.update(self._near(path.GetPrimPath()))
            else:
                own[path] = comp
        out = self._moved(sorted(cand))
        for path in sorted(p for p, comp in own.items() if comp not in cand):
            key, row = str(path), self._prop_row(own[path], path)
            if self.row.get(key) != row:
                self._report(key, row)
                out.append((key, row))
        return sorted(out, key=lambda kv: kv[0])

    def all_rows(self):
        """The (key, row) of every view row that differs from the one last reported,
        which at the start is every row, and a None row for every reported key that
        the stage no longer composes."""
        self._settle()
        return self._moved(sorted(self.component), every=True)

    def _settle(self):
        """Index the components of every subtree that recomposed, and forget the
        changes noted so far.  A component the index lost stays in it, as None,
        until its rows report it gone."""
        for path in self.resynced:
            self._scan(path)
        self.resynced = set()
        self.changed = set()
        self.valued = set()

    def _sole(self, path):
        """The live component at or above the prim PATH when exactly one holds it,
        else None."""
        found = []
        p = path
        while not p.isEmpty and p != Sdf.Path.absoluteRootPath:
            if p in self.component:
                found.append(p)
            p = p.GetParentPath()
        return found[0] if len(found) == 1 and self.component[found[0]] else None

    def _prop_row(self, comp, path):
        """The row that _rows gives the property at PATH under the component COMP,
        or None when it gives none."""
        q = self.stage.GetPrimAtPath(path.GetPrimPath())
        attr = q.GetAttribute(path.name) if q else None
        name = path.name
        at_comp = bool(q) and q.GetPath() == comp
        row = None
        if not attr:
            pass
        elif at_comp and name.startswith('x2:'):
            v = attr.Get() if attr.HasAuthoredValue() else None
            row = {'v': value_json(v)} if v else None
        elif name == 'primvars:displayColor' and q.IsA(UsdGeom.Gprim):
            stack = attr.GetPropertyStack()
            row = {'v': value_json(attr.Get())} if stack and stack[0].layer in self.shared else None
        elif at_comp and q.IsA(UsdGeom.Xformable) and (name == 'xformOpOrder' or name.startswith('xformOp:')):
            row = {'v': value_json(attr.Get())} if attr.HasAuthoredValue() else None
        elif at_comp and name == 'visibility' and q.IsA(UsdGeom.Imageable):
            row = {'v': value_json(attr.Get())} if attr.HasAuthoredValue() else None
        return row

    def seed(self, key, row):
        """Record ROW as last reported under KEY, as a restart does from the view
        stream."""
        self._report(key, row)

    def _report(self, key, row):
        """Record ROW as last reported under KEY, and keep the sorted keys in step."""
        had = self.row.get(key) is not None
        self.row[key] = row
        if row is not None and not had:
            bisect.insort(self.keys, key)
        elif row is None and had:
            del self.keys[bisect.bisect_left(self.keys, key)]

    def _range(self, lo, hi):
        """The reported keys from LO up to HI."""
        return self.keys[bisect.bisect_left(self.keys, lo):bisect.bisect_left(self.keys, hi)]

    def _moved(self, paths, every=False):
        """The (key, row) of each row of the components at PATHS that differs from
        the one last reported, recorded as reported.  The rows of a component are
        its prim path, every key under it, and the own keys of each prim above it.
        A prim above keeps its keys while a component remains under it.  EVERY says
        PATHS are all the components, so a reported key that none of them holds is
        gone."""
        new = {}
        owned = []
        above = set()
        live_above = set()
        for path in paths:
            prim = self.stage.GetPrimAtPath(path)
            alive = prim and prim.IsActive() and Usd.ModelAPI(prim).GetKind() == 'component'
            text = str(path)
            # a component's keys are its path and those after it with . or /, which
            # sort before any other name that it begins, since a name has neither
            owned.append((text, text + '0'))
            if alive:
                new.update(self._rows(prim))
            else:
                self.component.pop(path, None)
                i = bisect.bisect_left(self.sorted, text)
                if i < len(self.sorted) and self.sorted[i] == text:
                    del self.sorted[i]
            p = path.GetParentPath()
            while not p.isEmpty and p != Sdf.Path.absoluteRootPath:
                above.add(p)
                if alive:
                    live_above.add(p)
                p = p.GetParentPath()
        for p in above:
            if p in live_above or not self._under(p):
                owned.append((str(p) + '.', str(p) + '/'))
        old = set(self.keys) if every else set()
        for lo, hi in owned:
            old.update(self._range(lo, hi))
        out = []
        for key in sorted(old | set(new)):
            row = new.get(key)
            if self.row.get(key) != row:
                self._report(key, row)
                out.append((key, row))
        return out

    def _rows(self, prim):
        """The rows of the component PRIM by key: its prim path with its asset, each
        x2: attribute it holds, such as the writer that holds it or a cart's task,
        the displayColor that a shared layer sets on each gprim under it, and the
        xformOpOrder, every xformOp attribute and the visibility of the component
        and of each prim above it.  The xformOpOrder says which xformOps apply.  An
        attribute nobody authored has no row."""
        out = {str(prim.GetPath()): {'v': {'asset': self._asset(prim)}}}
        for attr in prim.GetAttributes():
            if attr.GetName().startswith('x2:') and attr.HasAuthoredValue() and attr.Get():
                out[str(attr.GetPath())] = {'v': value_json(attr.Get())}
        for p in Usd.PrimRange(prim):
            attr = UsdGeom.Gprim(p).GetDisplayColorAttr() if p.IsA(UsdGeom.Gprim) else None
            stack = attr.GetPropertyStack() if attr else ()
            if stack and stack[0].layer in self.shared:
                out[str(attr.GetPath())] = {'v': value_json(attr.Get())}
        p = prim
        while p and p.GetPath() != Sdf.Path.absoluteRootPath:
            if p.IsA(UsdGeom.Xformable):
                xformable = UsdGeom.Xformable(p)
                order = xformable.GetXformOpOrderAttr()
                if order.HasAuthoredValue():
                    out[str(order.GetPath())] = {'v': value_json(order.Get())}
                for attr in p.GetAttributes():
                    if attr.GetName().startswith('xformOp:') and attr.HasAuthoredValue():
                        out[str(attr.GetPath())] = {'v': value_json(attr.Get())}
            if p.IsA(UsdGeom.Imageable):
                vis = UsdGeom.Imageable(p).GetVisibilityAttr()
                if vis.HasAuthoredValue():
                    out[str(vis.GetPath())] = {'v': value_json(vis.Get())}
            p = p.GetParent()
        return out

    def _asset(self, prim):
        """The asset of the strongest reference that PRIM's prim stack prepends, or
        an empty string."""
        for spec in prim.GetPrimStack():
            items = spec.referenceList.prependedItems
            if items:
                return items[0].assetPath
        return ''


def value_json(v):
    """V, a composed USD value, as JSON data: a matrix as its 16 numbers row by
    row, a quaternion as its real part then its imaginary ones, a vector or an
    array as a list, and a token as its text."""
    if isinstance(v, (bool, int, float, str)) or v is None:
        return v
    if isinstance(v, (Gf.Matrix4d, Gf.Matrix4f)):
        return [x for row in v for x in row]
    if isinstance(v, (Gf.Quatd, Gf.Quatf, Gf.Quath)):
        return [v.GetReal()] + list(v.GetImaginary())
    if hasattr(v, '__len__'):
        return [x if isinstance(x, float) else value_json(x) for x in v]
    return str(v)
